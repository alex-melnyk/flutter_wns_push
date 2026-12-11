#include "flutter_wns_push_plugin.h"

#include <windows.h>

#include <MddBootstrap.h>

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Microsoft.Windows.AppLifecycle.h>
#include <winrt/Microsoft.Windows.AppNotifications.h>
#include <winrt/Microsoft.Windows.PushNotifications.h>

#include <flutter/event_stream_handler_functions.h>
#include <flutter/standard_method_codec.h>

#include <chrono>
#include <cstdio>
#include <memory>
#include <sstream>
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

std::string HResultToString(HRESULT hr) {
  char buffer[16];
  std::snprintf(buffer, sizeof(buffer), "0x%08X", static_cast<unsigned>(hr));
  return buffer;
}

std::string ErrorText(const winrt::hresult_error& error) {
  return HResultToString(error.code()) + " " + winrt::to_string(error.message());
}

const std::string* GetString(const EncodableMap& map, const char* key) {
  auto it = map.find(EncodableValue(key));
  if (it == map.end()) {
    return nullptr;
  }
  return std::get_if<std::string>(&it->second);
}

// Accepts "xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx" with or without braces.
bool ParseGuid(const std::string& text, GUID* guid) {
  std::wstring wide = winrt::to_hstring(text).c_str();
  while (!wide.empty() && iswspace(wide.back())) wide.pop_back();
  while (!wide.empty() && iswspace(wide.front())) wide.erase(wide.begin());
  if (!wide.empty() && wide.front() != L'{') {
    wide = L"{" + wide + L"}";
  }
  return SUCCEEDED(::CLSIDFromString(wide.c_str(), guid));
}

std::string XmlEscape(const std::string& text) {
  std::string out;
  out.reserve(text.size());
  for (char c : text) {
    switch (c) {
      case '&': out += "&amp;"; break;
      case '<': out += "&lt;"; break;
      case '>': out += "&gt;"; break;
      case '"': out += "&quot;"; break;
      case '\'': out += "&apos;"; break;
      default: out += c;
    }
  }
  return out;
}

int64_t ToUnixMillis(const wf::DateTime& time) {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             winrt::clock::to_sys(time).time_since_epoch())
      .count();
}

EncodableValue PayloadToValue(const winrt::com_array<uint8_t>& payload) {
  return EncodableValue(std::vector<uint8_t>(payload.begin(), payload.end()));
}

EncodableMap ToastActivationToMap(
    const appnot::AppNotificationActivatedEventArgs& args) {
  EncodableMap user_input;
  for (const auto& pair : args.UserInput()) {
    user_input[EncodableValue(winrt::to_string(pair.Key()))] =
        EncodableValue(winrt::to_string(pair.Value()));
  }
  return EncodableMap{
      {EncodableValue("arguments"),
       EncodableValue(winrt::to_string(args.Argument()))},
      {EncodableValue("userInput"), EncodableValue(std::move(user_input))},
  };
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
  bool push_supported = false;
  bool push_registered = false;
  bool toast_registered = false;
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

  // 1. Bootstrap the Windows App Runtime for this unpackaged process. Any
  //    installed runtime of the same major.minor release is accepted
  //    (minVersion 0). If the process already has package identity (packaged
  //    or sparse-packaged app), this is a no-op.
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

  std::weak_ptr<MainThreadDispatcher> weak_dispatcher = dispatcher_;

  // 3. App notifications (toasts). The handler must be attached before
  //    Register(). For an unpackaged app Register() adds the COM activator
  //    and the per-user registry entries for toast clicks.
  try {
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
      push::PushNotificationManager::Default().Register();
      s.push_registered = true;
    }
  } catch (const winrt::hresult_error& e) {
    s.RecordError("PushNotificationManager.Register", ErrorText(e));
  }

  // 5. Record what started the process. Phase 2 (package identity + COM
  //    activator) makes the "push" and "toast" kinds reachable for a closed
  //    app; today a toast click on a closed unpackaged app already arrives
  //    here as "toast".
  try {
    auto activated = lifecycle::AppInstance::GetCurrent().GetActivatedEventArgs();
    switch (activated.Kind()) {
      case lifecycle::ExtendedActivationKind::Push: {
        auto args = activated.Data().as<push::PushNotificationReceivedEventArgs>();
        s.initial_activation = EncodableMap{
            {EncodableValue("kind"), EncodableValue("push")},
            {EncodableValue("payload"), PayloadToValue(args.Payload())},
        };
        break;
      }
      case lifecycle::ExtendedActivationKind::AppNotification: {
        auto args =
            activated.Data().as<appnot::AppNotificationActivatedEventArgs>();
        s.initial_activation = ToastActivationToMap(args);
        s.initial_activation[EncodableValue("kind")] = EncodableValue("toast");
        break;
      }
      default:
        s.initial_activation = EncodableMap{
            {EncodableValue("kind"), EncodableValue("launch")},
        };
        break;
    }
  } catch (const winrt::hresult_error& e) {
    s.RecordError("AppInstance.GetActivatedEventArgs", ErrorText(e));
    s.initial_activation = EncodableMap{
        {EncodableValue("kind"), EncodableValue("unknown")},
    };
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
      {EncodableValue("runtimeLoaded"), EncodableValue(s.runtime_dll_loaded)},
      {EncodableValue("pushSupported"), EncodableValue(s.push_supported)},
      {EncodableValue("pushRegistered"), EncodableValue(s.push_registered)},
      {EncodableValue("toastRegistered"), EncodableValue(s.toast_registered)},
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
    try {
      if (s.channel) {
        s.channel.Close();
        s.channel = nullptr;
      }
      if (s.push_registered) {
        push::PushNotificationManager::Default().Unregister();
        s.push_registered = false;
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
    // Register() again after unregister().
    if (!s.push_registered) {
      push::PushNotificationManager::Default().Register();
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
  std::string xml;
  if (const std::string* raw_xml = GetString(args, "xml")) {
    xml = *raw_xml;
  } else {
    const std::string* title = GetString(args, "title");
    const std::string* body = GetString(args, "body");
    const std::string* arguments = GetString(args, "arguments");
    std::ostringstream out;
    out << "<toast launch=\"" << XmlEscape(arguments ? *arguments : "")
        << "\"><visual><binding template=\"ToastGeneric\">"
        << "<text>" << XmlEscape(title ? *title : "") << "</text>"
        << "<text>" << XmlEscape(body ? *body : "") << "</text>"
        << "</binding></visual></toast>";
    xml = out.str();
  }
  try {
    appnot::AppNotification notification(winrt::to_hstring(xml));
    appnot::AppNotificationManager::Default().Show(notification);
    result->Success();
  } catch (const winrt::hresult_error& e) {
    result->Error("toast_failed", ErrorText(e));
  }
}

}  // namespace flutter_wns_push
