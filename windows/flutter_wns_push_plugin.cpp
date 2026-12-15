#include "flutter_wns_push_plugin.h"

#include "classic_toast.h"
#include "plugin_utils.h"

#include <windows.h>

#include <appmodel.h>
#include <MddBootstrap.h>

#include <winrt/Windows.Data.Xml.Dom.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.UI.Notifications.h>
#include <winrt/Microsoft.Windows.AppLifecycle.h>
#include <winrt/Microsoft.Windows.PushNotifications.h>

#include <flutter/event_stream_handler_functions.h>
#include <flutter/standard_method_codec.h>

#include <chrono>
#include <memory>
#include <string>
#include <thread>
#include <utility>

namespace flutter_wns_push {

namespace {

using flutter::EncodableList;
using flutter::EncodableMap;
using flutter::EncodableValue;

namespace wf = winrt::Windows::Foundation;
namespace xml = winrt::Windows::Data::Xml::Dom;
namespace toasts = winrt::Windows::UI::Notifications;
namespace lifecycle = winrt::Microsoft::Windows::AppLifecycle;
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
// Plugin state.

struct FlutterWnsPushPlugin::Impl {
  // --- Windows App SDK (push) ---
  HRESULT bootstrap_hr = E_PENDING;
  bool bootstrapped = false;
  bool runtime_dll_loaded = false;
  // Process has package identity (MSIX or sparse package).
  bool packaged = false;
  std::string package_family_name;
  bool push_supported = false;
  bool push_registered = false;
  winrt::event_token push_token{};
  push::PushNotificationChannel channel{nullptr};

  // --- Toasts (classic Windows.UI.Notifications, no runtime needed) ---
  ToastBackend toast_backend = ToastBackend::kNone;
  // The AppUserModelID that toasts are shown and removed under.
  std::wstring app_user_model_id;
  // "{...}" of the toast activator, empty when unknown.
  std::wstring toast_activator_clsid;
  ToastActivator toast_activator;
  // Display name set by setToastIdentity in this run, empty otherwise.
  std::string toast_display_name;

  // --- What started the process ---
  EncodableMap initial_activation;
  // COM started the process for a toast click; until the click arrives (or
  // the timeout), getInitialActivation() replies later.
  bool toast_cold_start = false;
  bool initial_activation_ready = false;
  std::vector<std::unique_ptr<flutter::MethodResult<EncodableValue>>>
      pending_initial_results;

  std::string last_error;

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
  impl_->toast_activator.Revoke();

  if (impl_->bootstrapped) {
    try {
      if (impl_->push_supported && impl_->push_token.value != 0) {
        push::PushNotificationManager::Default().PushReceived(
            impl_->push_token);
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

  // 1. Toasts first: the toast activator must be registered as early as
  //    possible, because in a process that COM started for a toast click,
  //    COM waits for it to deliver the click.
  s.toast_cold_start = IsToastActivationCommandLine(::GetCommandLineW());
  InitializeToasts();

  // 2. What started the process. A toast click arrives through the activator
  //    (see OnToastActivated); a timer bounds the wait for it.
  if (s.toast_cold_start) {
    std::weak_ptr<MainThreadDispatcher> weak_dispatcher = dispatcher_;
    std::thread([this, weak_dispatcher]() {
      ::Sleep(kToastColdStartTimeoutMs);
      if (auto dispatcher = weak_dispatcher.lock()) {
        dispatcher->Post([this]() {
          if (!impl_->initial_activation_ready) {
            impl_->RecordError(
                "getInitialActivation",
                "started for a toast click, but Windows did not deliver the "
                "click within " +
                    std::to_string(kToastColdStartTimeoutMs) +
                    " ms (toast activator: " +
                    (impl_->toast_activator.registered() ? "registered"
                                                         : "not registered") +
                    ")");
            ResolveInitialActivation(MakeToastActivation(
                L"", UserInput{}, ActivationKindName(ActivationKind::kToast)));
          }
        });
      }
    }).detach();
  }

  // 3. Push: Windows App SDK. Toasts above do not depend on it.
  InitializePush();

  if (!s.toast_cold_start) {
    ResolveInitialActivation(ReadPushActivation());
  }
}

void FlutterWnsPushPlugin::InitializeToasts() {
  Impl& s = *impl_;
  std::string error;
  bool identity_registered = false;
  const std::wstring exe_path = CurrentExePath();

  if (s.packaged) {
    // Name, icon and the toast activator come from the package manifest.
    s.app_user_model_id = PackagedAppUserModelId();
    s.toast_activator_clsid = PackagedToastActivatorClsid();
    identity_registered = !s.app_user_model_id.empty();
    if (!identity_registered) {
      error = "GetCurrentApplicationUserModelId failed";
    } else if (s.toast_activator_clsid.empty()) {
      s.RecordError("toast activator",
                    "the package manifest has no ToastActivatorCLSID: toast "
                    "clicks do not reach the app");
    }
  } else {
    s.app_user_model_id = ResolveUnpackagedAppUserModelId(exe_path, &error);
    if (!s.app_user_model_id.empty()) {
      s.toast_activator_clsid =
          GuidToString(ToastActivatorClsid(s.app_user_model_id));
      ToastRegistryState current =
          ReadToastRegistry(s.app_user_model_id, s.toast_activator_clsid);
      ToastRegistryTarget target;
      target.display_name = DefaultToastDisplayName(exe_path);
      if (!(current.icon_uri && current.icon_exists)) {
        target.icon_uri = EnsureDefaultToastIcon(exe_path, s.app_user_model_id);
      }
      target.custom_activator = s.toast_activator_clsid;
      target.local_server = MakeToastActivatorCommand(exe_path);
      error = WriteToastRegistry(s.app_user_model_id, s.toast_activator_clsid,
                                 PlanToastRegistryWrites(current, target));
      identity_registered = error.empty();
    }
  }
  if (!error.empty()) {
    s.RecordError("toast identity", error);
  }

  // Classic toasts work wherever Windows.UI.Notifications does.
  s.toast_backend =
      SelectToastBackend(!s.app_user_model_id.empty(), identity_registered);

  GUID clsid{};
  if (!s.toast_activator_clsid.empty() &&
      ParseGuid(WideToUtf8(s.toast_activator_clsid), &clsid)) {
    std::weak_ptr<MainThreadDispatcher> weak_dispatcher = dispatcher_;
    const HRESULT hr = s.toast_activator.Register(
        clsid, [this, weak_dispatcher](std::wstring arguments,
                                       UserInput user_input) {
          // A COM thread: hand the click to the platform thread.
          if (auto dispatcher = weak_dispatcher.lock()) {
            dispatcher->Post([this, arguments = std::move(arguments),
                              user_input = std::move(user_input)]() {
              OnToastActivated(arguments, user_input);
            });
          }
        });
    if (FAILED(hr)) {
      s.RecordError("CoRegisterClassObject(toast activator)",
                    HResultToString(hr));
    }
  }
}

void FlutterWnsPushPlugin::OnToastActivated(const std::wstring& arguments,
                                            const UserInput& user_input) {
  Impl& s = *impl_;
  if (s.toast_cold_start && !s.initial_activation_ready) {
    // The click that started the process.
    ResolveInitialActivation(MakeToastActivation(
        arguments, user_input, ActivationKindName(ActivationKind::kToast)));
    return;
  }
  toast_events_.Send(EncodableValue(MakeToastActivation(arguments, user_input)));
}

void FlutterWnsPushPlugin::ResolveInitialActivation(EncodableMap activation) {
  Impl& s = *impl_;
  if (s.initial_activation_ready) {
    return;
  }
  s.initial_activation = std::move(activation);
  s.initial_activation_ready = true;
  auto pending = std::move(s.pending_initial_results);
  s.pending_initial_results.clear();
  for (auto& result : pending) {
    result->Success(EncodableValue(s.initial_activation));
  }
}

void FlutterWnsPushPlugin::InitializePush() {
  Impl& s = *impl_;

  if (s.packaged) {
    // Packaged: the app's manifest declares the Windows App Runtime framework
    // dependency, so the runtime is already in the package graph. Do not call
    // the bootstrapper.
    s.bootstrap_hr = S_OK;
    s.bootstrapped = true;
  } else {
    // Unpackaged: bootstrap the Windows App Runtime for this process. Any
    // installed runtime of the same major.minor release is accepted
    // (minVersion 0). Without it push is unsupported; toasts still work.
    PACKAGE_VERSION min_version{};
    s.bootstrap_hr = ::MddBootstrapInitialize2(
        WNS_WINAPPSDK_MAJOR_MINOR, L"", min_version,
        MddBootstrapInitializeOptions_OnPackageIdentity_NOOP);
    if (FAILED(s.bootstrap_hr)) {
      s.RecordError("MddBootstrapInitialize2", HResultToString(s.bootstrap_hr));
      return;
    }
    s.bootstrapped = true;

    // Load the runtime DLL from the framework package. This is what the SDK's
    // UndockedRegFreeWinRT auto-initializer does: it enables activation of
    // the Microsoft.Windows.* runtime classes in an unpackaged process.
    s.runtime_dll_loaded =
        ::LoadLibraryExW(L"Microsoft.WindowsAppRuntime.dll", nullptr, 0) !=
        nullptr;
    if (!s.runtime_dll_loaded) {
      s.RecordError("LoadLibrary(Microsoft.WindowsAppRuntime.dll)",
                    HResultToString(HRESULT_FROM_WIN32(::GetLastError())));
    }
  }

  // PushReceived must be attached before Register(). AppNotificationManager
  // is not used: its Register() would replace the toast activator
  // (CustomActivator) with the Windows App SDK's own.
  std::weak_ptr<MainThreadDispatcher> weak_dispatcher = dispatcher_;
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
    } else {
      s.RecordError("PushNotificationManager.IsSupported",
                    "push notifications are not supported in this process");
    }
  } catch (const winrt::hresult_error& e) {
    s.RecordError("PushNotificationManager.Register", ErrorText(e));
  }
}

EncodableMap FlutterWnsPushPlugin::ReadPushActivation() {
  Impl& s = *impl_;
  // Only a packaged app can be started by a push (COM activator in the
  // manifest). Toast starts never get here (see CanReadActivatedEventArgs).
  if (!s.bootstrapped ||
      !CanReadActivatedEventArgs(::GetCommandLineW())) {
    return MakeActivation(ActivationKindName(ActivationKind::kLaunch));
  }
  try {
    auto activated = lifecycle::AppInstance::GetCurrent().GetActivatedEventArgs();
    if (activated.Kind() == lifecycle::ExtendedActivationKind::Push) {
      auto args = activated.Data().as<push::PushNotificationReceivedEventArgs>();
      auto payload = args.Payload();
      return MakePushActivation(payload.data(), payload.size());
    }
    return MakeActivation(ActivationKindName(ActivationKind::kLaunch));
  } catch (const winrt::hresult_error& e) {
    s.RecordError("AppInstance.GetActivatedEventArgs", ErrorText(e));
    return MakeActivation("unknown");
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
      {EncodableValue("toastBackend"),
       EncodableValue(ToastBackendName(s.toast_backend))},
      {EncodableValue("toastRegistered"),
       EncodableValue(s.toast_backend != ToastBackend::kNone)},
      {EncodableValue("appUserModelId"),
       EncodableValue(WideToUtf8(s.app_user_model_id))},
      {EncodableValue("toastActivatorClsid"),
       EncodableValue(WideToUtf8(s.toast_activator_clsid))},
      {EncodableValue("toastActivatorRegistered"),
       EncodableValue(s.toast_activator.registered())},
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
    if (s.initial_activation_ready) {
      result->Success(EncodableValue(s.initial_activation));
    } else {
      // Started for a toast click that COM has not delivered yet: reply when
      // it arrives or when the timeout set at start-up fires.
      s.pending_initial_results.push_back(std::move(result));
    }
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

bool FlutterWnsPushPlugin::ToastsAvailable(
    std::unique_ptr<flutter::MethodResult<EncodableValue>>& result) {
  Impl& s = *impl_;
  if (s.toast_backend != ToastBackend::kNone) {
    return true;
  }
  const std::string message =
      "Toasts are not available in this process (toastBackend none): " +
      s.last_error;
  result->Error("unsupported", message);
  return false;
}

void FlutterWnsPushPlugin::ShowToast(
    const EncodableMap& args,
    std::unique_ptr<flutter::MethodResult<EncodableValue>> result) {
  Impl& s = *impl_;
  if (!ToastsAvailable(result)) {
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
    s.RecordError("showToast", problem);
    result->Error("bad_args", problem);
    return;
  }
  const std::string toast_xml = BuildToastXml(args);
  try {
    xml::XmlDocument document;
    document.LoadXml(winrt::to_hstring(toast_xml));
    toasts::ToastNotification notification(document);
    // A toast with the same tag and group as one already shown replaces it.
    if (!tag.empty()) {
      notification.Tag(winrt::hstring(tag));
    }
    if (!group.empty()) {
      notification.Group(winrt::hstring(group));
    }
    toasts::ToastNotificationManager::CreateToastNotifier(
        winrt::hstring(s.app_user_model_id))
        .Show(notification);
    result->Success();
  } catch (const winrt::hresult_error& e) {
    s.RecordError("showToast", ErrorText(e));
    result->Error("toast_failed", ErrorText(e));
  }
}

void FlutterWnsPushPlugin::SetToastIdentity(
    const EncodableMap& args,
    std::unique_ptr<flutter::MethodResult<EncodableValue>> result) {
  Impl& s = *impl_;
  // A packaged app takes its toast name and icon from the package manifest:
  // nothing to do.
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
  if (s.app_user_model_id.empty()) {
    const std::string message =
        "No AppUserModelID to register the name under: " + s.last_error;
    result->Error("unsupported", message);
    return;
  }

  // Writes DisplayName and IconUri under the AppUserModelID the toasts use,
  // when they differ. CustomActivator and LocalServer32 are checked again.
  ToastRegistryState current =
      ReadToastRegistry(s.app_user_model_id, s.toast_activator_clsid);
  ToastRegistryTarget target;
  target.display_name = Utf8ToWide(*display_name);
  target.icon_uri = icon_path;
  target.custom_activator = s.toast_activator_clsid;
  target.local_server = MakeToastActivatorCommand(CurrentExePath());
  target.replace_identity = true;
  const std::string error =
      WriteToastRegistry(s.app_user_model_id, s.toast_activator_clsid,
                         PlanToastRegistryWrites(current, target));
  if (!error.empty()) {
    s.RecordError("setToastIdentity", error);
    result->Error("toast_identity_failed", error);
    return;
  }
  s.toast_display_name = *display_name;
  if (s.toast_backend == ToastBackend::kNone) {
    s.toast_backend = SelectToastBackend(true, true);
  }
  result->Success(EncodableValue(true));
}

void FlutterWnsPushPlugin::RemoveToasts(
    const std::string& method, const EncodableMap& args,
    std::unique_ptr<flutter::MethodResult<EncodableValue>> result) {
  Impl& s = *impl_;
  if (!ToastsAvailable(result)) {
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
    const winrt::hstring app_id(s.app_user_model_id);
    auto history = toasts::ToastNotificationManager::History();
    if (method == "removeToast") {
      if (!group.empty()) {
        history.Remove(winrt::hstring(tag), winrt::hstring(group), app_id);
      } else {
        // The classic API removes by tag only together with a group (or for
        // a packaged app's own toasts): remove each shown toast with this tag,
        // whatever its group.
        for (const auto& shown : history.GetHistory(app_id)) {
          if (std::wstring_view(shown.Tag()) == tag) {
            history.Remove(shown.Tag(), shown.Group(), app_id);
          }
        }
      }
    } else if (method == "removeToastGroup") {
      history.RemoveGroup(winrt::hstring(group), app_id);
    } else {
      history.Clear(app_id);
    }
    result->Success();
  } catch (const winrt::hresult_error& e) {
    const std::string message = method + " failed: " + ErrorText(e);
    s.RecordError(method, message);
    result->Error("toast_remove_failed", message,
                  EncodableValue(EncodableMap{
                      {EncodableValue("hresult"),
                       EncodableValue(HResultToString(e.code()))},
                  }));
  }
}

}  // namespace flutter_wns_push
