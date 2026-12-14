#include "flutter_wns_push_plugin.h"

#include "plugin_utils.h"

#include <windows.h>

#include <appmodel.h>
#include <MddBootstrap.h>
#include <shobjidl_core.h>

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Microsoft.Windows.AppLifecycle.h>
#include <winrt/Microsoft.Windows.AppNotifications.h>
#include <winrt/Microsoft.Windows.PushNotifications.h>

#include <flutter/event_stream_handler_functions.h>
#include <flutter/standard_method_codec.h>

#include <chrono>
#include <memory>
#include <string>
#include <utility>

namespace flutter_wns_push {

namespace {

using flutter::EncodableList;
using flutter::EncodableMap;
using flutter::EncodableValue;

namespace wf = winrt::Windows::Foundation;
namespace lifecycle = winrt::Microsoft::Windows::AppLifecycle;
namespace appnot = winrt::Microsoft::Windows::AppNotifications;
namespace push = winrt::Microsoft::Windows::PushNotifications;

constexpr char kMethodChannel[] = "flutter_wns_push";
constexpr char kRawEventChannel[] = "flutter_wns_push/raw";
constexpr char kToastEventChannel[] = "flutter_wns_push/toast";

std::string ErrorText(const winrt::hresult_error& error) {
  return HResultToString(error.code()) + " " + winrt::to_string(error.message());
}

int64_t ToUnixMillis(const wf::DateTime& time) {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             winrt::clock::to_sys(time).time_since_epoch())
      .count();
}

EncodableValue PayloadToValue(const winrt::com_array<uint8_t>& payload) {
  return flutter_wns_push::PayloadToValue(payload.data(), payload.size());
}

EncodableMap ToastActivationToMap(
    const appnot::AppNotificationActivatedEventArgs& args,
    const char* kind = nullptr) {
  UserInput user_input;
  for (const auto& pair : args.UserInput()) {
    user_input.emplace_back(std::wstring(pair.Key()),
                            std::wstring(pair.Value()));
  }
  return MakeToastActivation(args.Argument(), user_input, kind);
}

const char* ChannelStatusName(push::PushNotificationChannelStatus status) {
  switch (status) {
    case push::PushNotificationChannelStatus::InProgress:
      return "inProgress";
    case push::PushNotificationChannelStatus::InProgressRetry:
      return "inProgressRetry";
    case push::PushNotificationChannelStatus::CompletedSuccess:
      return "completedSuccess";
    case push::PushNotificationChannelStatus::CompletedFailure:
      return "completedFailure";
  }
  return "unknown";
}

// PushNotificationManager::Register(), where "already registered" counts as
// success: the earlier registration of this process is still in effect and
// keeps the PushReceived handler attached. Other errors are thrown.
void RegisterPush() {
  try {
    push::PushNotificationManager::Default().Register();
  } catch (const winrt::hresult_error& e) {
    if (!IsAlreadyRegisteredResult(e.code())) {
      throw;
    }
  }
}

// The process's explicit AppUserModelID, empty when none is set. The Windows
// App SDK uses it, when set, as the toast identity of an unpackaged app.
std::wstring ExplicitAppUserModelId() {
  PWSTR id = nullptr;
  if (FAILED(::GetCurrentProcessExplicitAppUserModelID(&id)) || !id) {
    return {};
  }
  std::wstring result(id);
  ::CoTaskMemFree(id);
  return result;
}

std::string AppUserModelIdText(const std::wstring& id) {
  return id.empty() ? std::string("(none)") : "'" + WideToUtf8(id) + "'";
}

}  // namespace

// ---------------------------------------------------------------------------
// EventForwarder

void EventForwarder::Attach(
    std::unique_ptr<flutter::EventSink<EncodableValue>> sink) {
  sink_ = std::move(sink);
  std::vector<EncodableValue> pending;
  pending.swap(pending_);
  for (auto& event : pending) {
    sink_->Success(event);
  }
}

void EventForwarder::Detach() { sink_.reset(); }

void EventForwarder::Send(EncodableValue event) {
  if (sink_) {
    sink_->Success(event);
    return;
  }
  if (pending_.size() >= kMaxPending) {
    pending_.erase(pending_.begin());
  }
  pending_.push_back(std::move(event));
}

// ---------------------------------------------------------------------------
// Plugin state that touches the Windows App SDK.

struct FlutterWnsPushPlugin::Impl {
  HRESULT bootstrap_hr = E_PENDING;
  bool bootstrapped = false;
  bool runtime_dll_loaded = false;
  // Process has package identity (MSIX or sparse package).
  bool packaged = false;
  std::string package_family_name;
  bool push_supported = false;
  bool push_registered = false;
  bool toast_registered = false;
  // Display name set by setToastIdentity, empty while the default identity
  // (from the exe) is registered.
  std::string toast_display_name;
  // The process's explicit AppUserModelID when the AppNotificationManager was
  // created (empty when none was set). Toasts are shown under it.
  std::wstring toast_app_user_model_id;
  std::string last_error;

  winrt::event_token push_token{};
  winrt::event_token toast_token{};
  push::PushNotificationChannel channel{nullptr};

  // What started the process (launch, push or toast click).
  EncodableMap initial_activation;

  void RecordError(const std::string& where, const std::string& what) {
    last_error = where + ": " + what;
  }
};

// static
void FlutterWnsPushPlugin::RegisterWithRegistrar(
    flutter::PluginRegistrarWindows* registrar) {
  auto plugin = std::make_unique<FlutterWnsPushPlugin>();
  auto* plugin_ptr = plugin.get();

  auto channel = std::make_unique<flutter::MethodChannel<EncodableValue>>(
      registrar->messenger(), kMethodChannel,
      &flutter::StandardMethodCodec::GetInstance());
  channel->SetMethodCallHandler([plugin_ptr](const auto& call, auto result) {
    plugin_ptr->HandleMethodCall(call, std::move(result));
  });

  auto make_events = [registrar](const char* name, EventForwarder* forwarder) {
    auto events = std::make_unique<flutter::EventChannel<EncodableValue>>(
        registrar->messenger(), name,
        &flutter::StandardMethodCodec::GetInstance());
    events->SetStreamHandler(
        std::make_unique<flutter::StreamHandlerFunctions<EncodableValue>>(
            [forwarder](const EncodableValue*,
                        std::unique_ptr<flutter::EventSink<EncodableValue>>&&
                            sink)
                -> std::unique_ptr<flutter::StreamHandlerError<EncodableValue>> {
              forwarder->Attach(std::move(sink));
              return nullptr;
            },
            [forwarder](const EncodableValue*)
                -> std::unique_ptr<flutter::StreamHandlerError<EncodableValue>> {
              forwarder->Detach();
              return nullptr;
            }));
    return events;
  };

  plugin->method_channel_ = std::move(channel);
  plugin->raw_channel_ = make_events(kRawEventChannel, &plugin_ptr->raw_events_);
  plugin->toast_channel_ =
      make_events(kToastEventChannel, &plugin_ptr->toast_events_);

  registrar->AddPlugin(std::move(plugin));
}

FlutterWnsPushPlugin::FlutterWnsPushPlugin()
    : dispatcher_(MainThreadDispatcher::Create()),
      impl_(std::make_unique<Impl>()) {
  Initialize();
}

FlutterWnsPushPlugin::~FlutterWnsPushPlugin() {
  // Stop delivering callbacks first: anything posted after this is dropped.
  dispatcher_->Shutdown();

  if (impl_->bootstrapped) {
    try {
      if (impl_->push_supported && impl_->push_token.value != 0) {
        push::PushNotificationManager::Default().PushReceived(
            impl_->push_token);
      }
      if (impl_->toast_token.value != 0) {
        appnot::AppNotificationManager::Default().NotificationInvoked(
            impl_->toast_token);
      }
    } catch (...) {
    }
    impl_->channel = nullptr;
    // The Windows App Runtime stays loaded until the process exits; calling
    // MddBootstrapShutdown() here could unload code that the runtime's own
    // thread-pool callbacks still run.
  }
}

void FlutterWnsPushPlugin::Initialize() {
  Impl& s = *impl_;

  // 0. Does the process have package identity (MSIX, or a sparse package with
  //    external location)? GetCurrentPackageFullName answers
  //    APPMODEL_ERROR_NO_PACKAGE for an unpackaged process.
  UINT32 name_length = 0;
  s.packaged = IsPackagedResult(::GetCurrentPackageFullName(&name_length, nullptr));
  if (s.packaged) {
    UINT32 family_length = 0;
    ::GetCurrentPackageFamilyName(&family_length, nullptr);
    if (family_length > 1) {
      std::wstring family(family_length, L'\0');
      if (::GetCurrentPackageFamilyName(&family_length, family.data()) ==
          ERROR_SUCCESS) {
        family.resize(family_length > 0 ? family_length - 1 : 0);
        s.package_family_name = WideToUtf8(family);
      }
    }
  }

  if (s.packaged) {
    // Packaged: the app's manifest declares the Windows App Runtime framework
    // dependency, so the runtime is already in the package graph. Do not call
    // the bootstrapper.
    s.bootstrap_hr = S_OK;
    s.bootstrapped = true;
  } else {
    // 1. Unpackaged: bootstrap the Windows App Runtime for this process. Any
    //    installed runtime of the same major.minor release is accepted
    //    (minVersion 0).
    PACKAGE_VERSION min_version{};
    s.bootstrap_hr = ::MddBootstrapInitialize2(
        WNS_WINAPPSDK_MAJOR_MINOR, L"", min_version,
        MddBootstrapInitializeOptions_OnPackageIdentity_NOOP);
    if (FAILED(s.bootstrap_hr)) {
      s.RecordError("MddBootstrapInitialize2", HResultToString(s.bootstrap_hr));
      return;
    }
    s.bootstrapped = true;

    // 2. Load the runtime DLL from the framework package. This is what the
    //    SDK's UndockedRegFreeWinRT auto-initializer does: it enables
    //    activation of the Microsoft.Windows.* runtime classes in an
    //    unpackaged process.
    s.runtime_dll_loaded =
        ::LoadLibraryExW(L"Microsoft.WindowsAppRuntime.dll", nullptr, 0) !=
        nullptr;
    if (!s.runtime_dll_loaded) {
      s.RecordError("LoadLibrary(Microsoft.WindowsAppRuntime.dll)",
                    HResultToString(HRESULT_FROM_WIN32(::GetLastError())));
    }
  }

  std::weak_ptr<MainThreadDispatcher> weak_dispatcher = dispatcher_;

  // 3. App notifications (toasts). The handler must be attached before
  //    Register(). For an unpackaged app Register() adds the COM activator
  //    and the per-user registry entries for toast clicks. In an elevated
  //    process Register() returns without registering anything.
  try {
    if (!appnot::AppNotificationManager::IsSupported()) {
      throw winrt::hresult_error(
          E_ACCESSDENIED,
          L"App notifications are not supported in this process (for example, elevated)");
    }
    // The AppNotificationManager reads the AppUserModelID once, when the
    // first Default() below creates it.
    s.toast_app_user_model_id = ExplicitAppUserModelId();
    s.toast_token = appnot::AppNotificationManager::Default().NotificationInvoked(
        [this, weak_dispatcher](
            const auto&, const appnot::AppNotificationActivatedEventArgs& args) {
          EncodableMap event = ToastActivationToMap(args);
          if (auto dispatcher = weak_dispatcher.lock()) {
            dispatcher->Post([this, event = std::move(event)]() mutable {
              toast_events_.Send(EncodableValue(std::move(event)));
            });
          }
        });
    appnot::AppNotificationManager::Default().Register();
    s.toast_registered = true;
  } catch (const winrt::hresult_error& e) {
    s.RecordError("AppNotificationManager.Register", ErrorText(e));
  }

  // 4. Push notifications. PushReceived must be attached before Register().
  try {
    s.push_supported = push::PushNotificationManager::IsSupported();
    if (s.push_supported) {
      s.push_token = push::PushNotificationManager::Default().PushReceived(
          [this, weak_dispatcher](
              const auto&, const push::PushNotificationReceivedEventArgs& args) {
            EncodableValue payload = PayloadToValue(args.Payload());
            if (auto dispatcher = weak_dispatcher.lock()) {
              dispatcher->Post([this, payload = std::move(payload)]() mutable {
                raw_events_.Send(std::move(payload));
              });
            }
          });
      RegisterPush();
      s.push_registered = true;
    }
  } catch (const winrt::hresult_error& e) {
    s.RecordError("PushNotificationManager.Register", ErrorText(e));
  }

  // 5. Record what started the process. For a packaged app a push or a toast
  //    click can start a closed app (COM activators in the manifest); for an
  //    unpackaged app only a toast click on a closed app arrives here ("toast").
  //    In a process started for a toast click, GetActivatedEventArgs() waits
  //    for the click on an event that only a successful Register() creates;
  //    without it the Windows App SDK fail-fasts the process (0xC0000409).
  //    Register() fails, for example, with 0x80040154 when the Windows App
  //    Runtime's Singleton package is not installed. The click cannot be read
  //    then: report a toast start without arguments.
  if (!CanReadActivatedEventArgs(s.toast_registered, ::GetCommandLineW())) {
    s.RecordError("AppInstance.GetActivatedEventArgs",
                  "not read: started by a toast click, but toasts are not "
                  "registered (" +
                      s.last_error + ")");
    s.initial_activation = MakeToastActivation(
        L"", UserInput{}, ActivationKindName(ActivationKind::kToast));
    return;
  }
  try {
    auto activated = lifecycle::AppInstance::GetCurrent().GetActivatedEventArgs();
    switch (activated.Kind()) {
      case lifecycle::ExtendedActivationKind::Push: {
        auto args = activated.Data().as<push::PushNotificationReceivedEventArgs>();
        auto payload = args.Payload();
        s.initial_activation =
            MakePushActivation(payload.data(), payload.size());
        break;
      }
      case lifecycle::ExtendedActivationKind::AppNotification: {
        auto args =
            activated.Data().as<appnot::AppNotificationActivatedEventArgs>();
        s.initial_activation = ToastActivationToMap(
            args, ActivationKindName(ActivationKind::kToast));
        break;
      }
      default:
        s.initial_activation =
            MakeActivation(ActivationKindName(ActivationKind::kLaunch));
        break;
    }
  } catch (const winrt::hresult_error& e) {
    s.RecordError("AppInstance.GetActivatedEventArgs", ErrorText(e));
    s.initial_activation = MakeActivation("unknown");
  }
}

EncodableMap FlutterWnsPushPlugin::Status() const {
  const Impl& s = *impl_;
  return EncodableMap{
      {EncodableValue("windowsAppSdk"),
       EncodableValue(WNS_WINAPPSDK_FOUNDATION_VERSION)},
      {EncodableValue("bootstrapResult"),
       EncodableValue(HResultToString(s.bootstrap_hr))},
      {EncodableValue("bootstrapped"), EncodableValue(s.bootstrapped)},
      {EncodableValue("packaged"), EncodableValue(s.packaged)},
      {EncodableValue("packageFamilyName"),
       EncodableValue(s.package_family_name)},
      {EncodableValue("runtimeMode"),
       EncodableValue(RuntimeModeName(s.packaged))},
      {EncodableValue("runtimeLoaded"), EncodableValue(s.runtime_dll_loaded)},
      {EncodableValue("pushSupported"), EncodableValue(s.push_supported)},
      {EncodableValue("pushRegistered"), EncodableValue(s.push_registered)},
      {EncodableValue("toastRegistered"), EncodableValue(s.toast_registered)},
      {EncodableValue("toastDisplayName"),
       EncodableValue(s.toast_display_name)},
      {EncodableValue("hasChannel"), EncodableValue(s.channel != nullptr)},
      {EncodableValue("lastError"), EncodableValue(s.last_error)},
  };
}

void FlutterWnsPushPlugin::HandleMethodCall(
    const flutter::MethodCall<EncodableValue>& method_call,
    std::unique_ptr<flutter::MethodResult<EncodableValue>> result) {
  const std::string& method = method_call.method_name();
  const auto* args = std::get_if<EncodableMap>(method_call.arguments());
  Impl& s = *impl_;

  if (method == "isSupported") {
    result->Success(EncodableValue(s.bootstrapped && s.push_supported));
  } else if (method == "getStatus") {
    result->Success(EncodableValue(Status()));
  } else if (method == "createChannel") {
    const std::string* remote_id = args ? GetString(*args, "remoteId") : nullptr;
    if (!remote_id) {
      result->Error("bad_args", "remoteId (GUID string) is required");
      return;
    }
    CreateChannel(*remote_id, std::move(result));
  } else if (method == "unregister") {
    // Closes the channel only. The process-level Register() made at startup
    // stays in effect until the process exits, as the Windows App SDK expects:
    // in its PushNotificationManager (1.8), Unregister() removes only the
    // foreground sink (unpackaged) or the COM activator (packaged) and keeps
    // the long-running-process registration or the push trigger, so the next
    // Register() in the same process throws ERROR_ALREADY_REGISTERED
    // (0x800704DA). Only UnregisterAll() clears that state, and it also drops
    // the app's background activation. A closed channel no longer receives
    // pushes; createChannel() makes a new one on the same registration.
    try {
      if (s.channel) {
        s.channel.Close();
        s.channel = nullptr;
      }
      result->Success();
    } catch (const winrt::hresult_error& e) {
      result->Error("unregister_failed", ErrorText(e));
    }
  } else if (method == "getInitialActivation") {
    result->Success(EncodableValue(s.initial_activation));
  } else if (method == "showToast") {
    if (!args) {
      result->Error("bad_args", "arguments map is required");
      return;
    }
    ShowToast(*args, std::move(result));
  } else if (method == "setToastIdentity") {
    SetToastIdentity(args ? *args : EncodableMap{}, std::move(result));
  } else if (method == "removeToast" || method == "removeToastGroup" ||
             method == "removeAllToasts") {
    RemoveToasts(method, args ? *args : EncodableMap{}, std::move(result));
  } else {
    result->NotImplemented();
  }
}

void FlutterWnsPushPlugin::CreateChannel(
    const std::string& remote_id,
    std::unique_ptr<flutter::MethodResult<EncodableValue>> result) {
  Impl& s = *impl_;
  if (!s.bootstrapped || !s.push_supported) {
    result->Error("unsupported",
                  "Push notifications are not available: " + s.last_error);
    return;
  }
  GUID guid{};
  if (!ParseGuid(remote_id, &guid)) {
    result->Error("bad_args", "remoteId is not a GUID: " + remote_id);
    return;
  }

  try {
    // Normally registered since startup; retry if that Register() failed.
    // "Already registered" means the registration is in effect: go on.
    if (!s.push_registered) {
      RegisterPush();
      s.push_registered = true;
    }

    auto operation =
        push::PushNotificationManager::Default().CreateChannelAsync(
            winrt::guid(guid));

    std::shared_ptr<flutter::MethodResult<EncodableValue>> shared_result =
        std::move(result);
    std::weak_ptr<MainThreadDispatcher> weak_dispatcher = dispatcher_;

    // Runs on a thread-pool thread: read everything there, reply on the
    // platform thread.
    operation.Completed([this, shared_result, weak_dispatcher](
                            const auto& op, wf::AsyncStatus status) {
      std::function<void()> reply;
      if (status == wf::AsyncStatus::Completed) {
        try {
          auto channel_result = op.GetResults();
          if (channel_result.Status() ==
              push::PushNotificationChannelStatus::CompletedSuccess) {
            auto channel = channel_result.Channel();
            EncodableMap map{
                {EncodableValue("uri"),
                 EncodableValue(winrt::to_string(channel.Uri().AbsoluteUri()))},
                {EncodableValue("expiresAtMs"),
                 EncodableValue(ToUnixMillis(channel.ExpirationTime()))},
            };
            reply = [this, shared_result, channel, map]() {
              impl_->channel = channel;
              shared_result->Success(EncodableValue(map));
            };
          } else {
            const HRESULT hr = channel_result.ExtendedError();
            std::string message =
                std::string("Channel request ended with status ") +
                ChannelStatusName(channel_result.Status()) + ", error " +
                HResultToString(hr);
            reply = [shared_result, message, hr]() {
              shared_result->Error(
                  "channel_failed", message,
                  EncodableValue(EncodableMap{
                      {EncodableValue("hresult"),
                       EncodableValue(HResultToString(hr))},
                  }));
            };
          }
        } catch (const winrt::hresult_error& e) {
          std::string message = ErrorText(e);
          reply = [shared_result, message]() {
            shared_result->Error("channel_failed", message);
          };
        }
      } else {
        std::string message = "CreateChannelAsync did not complete";
        try {
          message += ": " + HResultToString(op.ErrorCode());
        } catch (...) {
        }
        reply = [shared_result, message]() {
          shared_result->Error("channel_failed", message);
        };
      }
      if (auto dispatcher = weak_dispatcher.lock()) {
        dispatcher->Post(std::move(reply));
      }
    });
  } catch (const winrt::hresult_error& e) {
    if (result) {
      result->Error("channel_failed", ErrorText(e));
    }
  }
}

void FlutterWnsPushPlugin::ShowToast(
    const EncodableMap& args,
    std::unique_ptr<flutter::MethodResult<EncodableValue>> result) {
  if (!impl_->bootstrapped) {
    result->Error("unsupported", "Windows App Runtime is not available: " +
                                     impl_->last_error);
    return;
  }
  std::wstring tag;
  std::wstring group;
  std::string problem =
      ValidateToastTag(GetString(args, "tag"), "tag", false, &tag);
  if (problem.empty()) {
    problem =
        ValidateToastTag(GetString(args, "group"), "group", false, &group);
  }
  if (!problem.empty()) {
    impl_->RecordError("showToast", problem);
    result->Error("bad_args", problem);
    return;
  }
  const std::string xml = BuildToastXml(args);
  try {
    appnot::AppNotification notification(winrt::to_hstring(xml));
    // A toast with the same tag and group as one already shown replaces it.
    if (!tag.empty()) {
      notification.Tag(winrt::hstring(tag));
    }
    if (!group.empty()) {
      notification.Group(winrt::hstring(group));
    }
    appnot::AppNotificationManager::Default().Show(notification);
    result->Success();
  } catch (const winrt::hresult_error& e) {
    result->Error("toast_failed", ErrorText(e));
  }
}

void FlutterWnsPushPlugin::SetToastIdentity(
    const EncodableMap& args,
    std::unique_ptr<flutter::MethodResult<EncodableValue>> result) {
  Impl& s = *impl_;
  if (!s.bootstrapped) {
    result->Error("unsupported",
                  "Windows App Runtime is not available: " + s.last_error);
    return;
  }
  // A packaged app takes its toast name and icon from the package manifest,
  // and Register(displayName, iconUri) throws for it: nothing to do.
  if (s.packaged) {
    result->Success(EncodableValue(false));
    return;
  }

  const std::string* display_name = GetString(args, "displayName");
  const std::string* icon_utf8 = GetString(args, "iconPath");
  std::wstring icon_path;
  const std::string problem = ValidateToastIdentity(
      display_name ? *display_name : std::string(),
      icon_utf8 ? *icon_utf8 : std::string(), &icon_path);
  if (!problem.empty()) {
    s.RecordError("setToastIdentity", problem);
    result->Error("bad_args", problem);
    return;
  }

  try {
    if (!appnot::AppNotificationManager::IsSupported()) {
      // Register() does nothing in an elevated process.
      const std::string message =
          "App notifications are not supported in this process (for example, elevated)";
      s.RecordError("setToastIdentity", message);
      result->Error("unsupported", message);
      return;
    }
  } catch (const winrt::hresult_error& e) {
    s.RecordError("AppNotificationManager.IsSupported", ErrorText(e));
    result->Error("unsupported", ErrorText(e));
    return;
  }

  // Toasts are shown under the AppUserModelID read when the plugin loaded. If
  // the process has set another one since (SetCurrentProcessExplicitAppUserModelID,
  // for example by another notification plugin), Register() would write the
  // name, icon and toast activator under the new ID: the toasts would keep
  // the old name, and clicks on them would no longer reach this process.
  const std::wstring app_user_model_id = ExplicitAppUserModelId();
  if (!IsSameAppUserModelId(s.toast_app_user_model_id, app_user_model_id)) {
    const std::string message =
        "The process AppUserModelID changed after the plugin registered for "
        "toasts (from " +
        AppUserModelIdText(s.toast_app_user_model_id) + " to " +
        AppUserModelIdText(app_user_model_id) +
        ", by SetCurrentProcessExplicitAppUserModelID). Toasts keep the "
        "identity registered at start-up. Call setToastIdentity before the "
        "AppUserModelID changes, or do not change it";
    s.RecordError("setToastIdentity", message);
    result->Error("toast_identity_failed", message);
    return;
  }

  auto manager = appnot::AppNotificationManager::Default();
  try {
    // Register() a second time throws: drop the registration made at startup
    // (or by an earlier call) first. The NotificationInvoked handler stays
    // attached, so toast clicks still reach this process.
    if (s.toast_registered) {
      manager.Unregister();
      s.toast_registered = false;
    }
    // The SDK reads the icon from Uri.RawUri as a file path, so the Uri is
    // built from the plain path, not from a file:/// URI.
    manager.Register(winrt::to_hstring(*display_name),
                     wf::Uri(winrt::hstring(icon_path)));
    s.toast_registered = true;
    s.toast_display_name = *display_name;
    result->Success(EncodableValue(true));
  } catch (const winrt::hresult_error& e) {
    std::string message = ErrorText(e);
    if (!s.toast_registered) {
      // Keep toasts working with the default identity.
      try {
        manager.Register();
        s.toast_registered = true;
        s.toast_display_name.clear();
      } catch (const winrt::hresult_error& restore) {
        message += "; default Register() also failed: " + ErrorText(restore);
      }
    }
    s.RecordError("AppNotificationManager.Register(displayName, iconUri)",
                  message);
    result->Error("toast_identity_failed", message);
  }
}

void FlutterWnsPushPlugin::RemoveToasts(
    const std::string& method, const EncodableMap& args,
    std::unique_ptr<flutter::MethodResult<EncodableValue>> result) {
  Impl& s = *impl_;
  if (!s.bootstrapped) {
    result->Error("unsupported",
                  "Windows App Runtime is not available: " + s.last_error);
    return;
  }

  std::wstring tag;
  std::wstring group;
  std::string problem;
  if (method == "removeToast") {
    problem = ValidateToastTag(GetString(args, "tag"), "tag", true, &tag);
    if (problem.empty()) {
      problem =
          ValidateToastTag(GetString(args, "group"), "group", false, &group);
    }
  } else if (method == "removeToastGroup") {
    problem =
        ValidateToastTag(GetString(args, "group"), "group", true, &group);
  }
  if (!problem.empty()) {
    s.RecordError(method, problem);
    result->Error("bad_args", problem);
    return;
  }

  try {
    if (!appnot::AppNotificationManager::IsSupported()) {
      // The Remove*Async calls do nothing in an elevated process.
      const std::string message =
          "App notifications are not supported in this process (for example, elevated)";
      s.RecordError(method, message);
      result->Error("unsupported", message);
      return;
    }
  } catch (const winrt::hresult_error& e) {
    s.RecordError("AppNotificationManager.IsSupported", ErrorText(e));
    result->Error("unsupported", ErrorText(e));
    return;
  }

  try {
    auto manager = appnot::AppNotificationManager::Default();
    wf::IAsyncAction operation{nullptr};
    if (method == "removeToast") {
      operation = group.empty()
                      ? manager.RemoveByTagAsync(winrt::hstring(tag))
                      : manager.RemoveByTagAndGroupAsync(winrt::hstring(tag),
                                                         winrt::hstring(group));
    } else if (method == "removeToastGroup") {
      operation = manager.RemoveByGroupAsync(winrt::hstring(group));
    } else {
      operation = manager.RemoveAllAsync();
    }

    std::shared_ptr<flutter::MethodResult<EncodableValue>> shared_result =
        std::move(result);
    std::weak_ptr<MainThreadDispatcher> weak_dispatcher = dispatcher_;

    // Runs on a thread-pool thread: read the outcome there, reply (and touch
    // the plugin state) on the platform thread.
    operation.Completed([this, method, shared_result, weak_dispatcher](
                            const wf::IAsyncAction& op,
                            wf::AsyncStatus status) {
      std::function<void()> reply;
      if (status == wf::AsyncStatus::Completed) {
        reply = [shared_result]() { shared_result->Success(); };
      } else {
        HRESULT hr = E_FAIL;
        try {
          hr = op.ErrorCode();
        } catch (...) {
        }
        if (status == wf::AsyncStatus::Canceled && SUCCEEDED(hr)) {
          hr = HRESULT_FROM_WIN32(ERROR_CANCELLED);
        }
        std::string message = method + " failed: " + HResultToString(hr);
        reply = [this, method, shared_result, message, hr]() {
          impl_->RecordError(method, message);
          shared_result->Error("toast_remove_failed", message,
                               EncodableValue(EncodableMap{
                                   {EncodableValue("hresult"),
                                    EncodableValue(HResultToString(hr))},
                               }));
        };
      }
      if (auto dispatcher = weak_dispatcher.lock()) {
        dispatcher->Post(std::move(reply));
      }
    });
  } catch (const winrt::hresult_error& e) {
    const std::string message = ErrorText(e);
    s.RecordError(method, message);
    if (result) {
      result->Error("toast_remove_failed", message,
                    EncodableValue(EncodableMap{
                        {EncodableValue("hresult"),
                         EncodableValue(HResultToString(e.code()))},
                    }));
    }
  }
}

}  // namespace flutter_wns_push
