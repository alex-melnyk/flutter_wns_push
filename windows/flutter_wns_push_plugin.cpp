#include "flutter_wns_push_plugin.h"

#include "classic_toast.h"
#include "plugin_utils.h"
#include "toast_content.h"
#include "toast_registry.h"

#include <windows.h>

#include <appmodel.h>
#include <shellapi.h>
#include <MddBootstrap.h>

#include <winrt/Windows.Data.Xml.Dom.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.UI.Notifications.h>
#include <winrt/Microsoft.Windows.AppLifecycle.h>
#include <winrt/Microsoft.Windows.PushNotifications.h>

#include <flutter/event_stream_handler_functions.h>
#include <flutter/standard_method_codec.h>

#include <atomic>
#include <chrono>
#include <iterator>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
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

// HKCU\Software\Classes, closed when it goes out of scope.
class UserClassesKey {
 public:
  explicit UserClassesKey(REGSAM access) {
    if (::RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Classes", 0, access,
                        &key_) != ERROR_SUCCESS) {
      key_ = nullptr;
    }
  }
  ~UserClassesKey() {
    if (key_) ::RegCloseKey(key_);
  }
  UserClassesKey(const UserClassesKey&) = delete;
  UserClassesKey& operator=(const UserClassesKey&) = delete;
  HKEY get() const { return key_; }

 private:
  HKEY key_ = nullptr;
};

// The AppUserModelID an unpackaged process would get now, read only: the
// explicit one when the app set one, otherwise the exe's NotificationGUID.
// It differs from the one used since start-up when the app (or a library)
// changed its explicit AppUserModelID after the plugin loaded. A packaged
// process keeps `at_load`.
std::wstring CurrentToastAppId(bool packaged, const std::wstring& exe_path,
                               const std::wstring& at_load) {
  if (packaged) {
    return at_load;
  }
  std::wstring explicit_id = ProcessExplicitAppUserModelId();
  if (!explicit_id.empty()) {
    return explicit_id;
  }
  UserClassesKey classes(KEY_READ);
  return classes.get() ? ReadDefaultToastAppId(classes.get(), exe_path)
                       : std::wstring();
}

// Whether the process token is elevated (run as administrator).
bool IsProcessElevated() {
  HANDLE token = nullptr;
  if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &token)) {
    return false;
  }
  TOKEN_ELEVATION elevation{};
  DWORD size = 0;
  const bool elevated =
      ::GetTokenInformation(token, TokenElevation, &elevation,
                            sizeof(elevation), &size) &&
      elevation.TokenIsElevated != 0;
  ::CloseHandle(token);
  return elevated;
}

// The Windows build number, 0 when unknown.
uint32_t WindowsBuildNumber() {
  using RtlGetVersionFn = LONG(WINAPI*)(PRTL_OSVERSIONINFOW);
  HMODULE ntdll = ::GetModuleHandleW(L"ntdll.dll");
  if (!ntdll) return 0;
  auto rtl_get_version = reinterpret_cast<RtlGetVersionFn>(
      reinterpret_cast<void*>(::GetProcAddress(ntdll, "RtlGetVersion")));
  if (!rtl_get_version) return 0;
  RTL_OSVERSIONINFOW info{};
  info.dwOSVersionInfoSize = sizeof(info);
  return rtl_get_version(&info) == 0 ? info.dwBuildNumber : 0;
}

int64_t NowUnixMillis() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

wf::DateTime FromUnixMillis(int64_t ms) {
  return winrt::clock::from_sys(std::chrono::system_clock::time_point(
      std::chrono::duration_cast<std::chrono::system_clock::duration>(
          std::chrono::milliseconds(ms))));
}

// Toast XML for showToast and scheduleToast: from the "toast" map (a
// WnsToast), or as before from "xml" or "title"/"body"/"arguments". Returns
// an empty string when valid.
std::string ToastXmlFromArgs(const EncodableMap& args, ProgressMode mode,
                             RichToast* rich) {
  if (const EncodableMap* toast = GetMap(args, "toast")) {
    return BuildRichToast(*toast, mode, rich);
  }
  rich->xml = BuildToastXml(args);
  return {};
}

// Why a toast with the "urgent" scenario cannot be shown on this Windows, or
// an empty string.
std::string UrgentScenarioProblem(const RichToast& rich) {
  if (rich.urgent && !IsUrgentScenarioSupported(WindowsBuildNumber())) {
    return "scenario 'urgent' needs Windows 11 (build " +
           std::to_string(kFirstUrgentScenarioBuild) + " or later)";
  }
  return {};
}

toasts::NotificationData MakeProgressData(const ToastProgressValues& progress,
                                          uint32_t sequence) {
  toasts::NotificationData data;
  for (const auto& [key, value] : ProgressDataValues(progress)) {
    data.Values().Insert(winrt::hstring(key), winrt::hstring(value));
  }
  data.SequenceNumber(sequence);
  return data;
}

// A REG_DWORD value, or std::nullopt when the key or value is missing or of
// another type.
std::optional<unsigned long> ReadRegistryDword(HKEY root, const wchar_t* key,
                                               const wchar_t* name) {
  DWORD data = 0;
  DWORD size = sizeof(data);
  if (::RegGetValueW(root, key, name, RRF_RT_REG_DWORD, nullptr, &data,
                     &size) != ERROR_SUCCESS) {
    return std::nullopt;
  }
  return data;
}

// The "Turn off toast notifications" policy (user, then machine).
std::optional<unsigned long> ReadNoToastPolicy() {
  constexpr wchar_t kKey[] =
      L"Software\\Policies\\Microsoft\\Windows\\CurrentVersion\\PushNotifications";
  if (auto user = ReadRegistryDword(HKEY_CURRENT_USER, kKey,
                                    L"NoToastApplicationNotification")) {
    return user;
  }
  return ReadRegistryDword(HKEY_LOCAL_MACHINE, kKey,
                           L"NoToastApplicationNotification");
}

// The user's switch for all apps' notifications (Settings > System >
// Notifications).
std::optional<unsigned long> ReadUserToastEnabled() {
  return ReadRegistryDword(
      HKEY_CURRENT_USER,
      L"Software\\Microsoft\\Windows\\CurrentVersion\\PushNotifications",
      L"ToastEnabled");
}

EncodableValue HResultDetails(HRESULT hr) {
  return EncodableValue(EncodableMap{
      {EncodableValue("hresult"), EncodableValue(HResultToString(hr))},
  });
}

// What the toast activator reads on its COM thread to bring the app window
// forward. Shared with the activator's callback, so it outlives the plugin
// while a click is being handled.
struct ToastForeground {
  // setBringToFrontOnToastClick; on by default.
  std::atomic<bool> enabled{true};
  // The process was started for a toast click that has not been resolved
  // yet: that click is left to the runner, which shows the window itself.
  std::atomic<bool> cold_start_pending{false};
  // The Flutter view's window. Its top-level window is looked up on each
  // click: when the plugin registers, the runner has not yet put the view
  // into its frame window.
  std::atomic<HWND> view{nullptr};
  std::atomic<BringToFrontResult> last_result{BringToFrontResult::kNone};
  // The plugin keeps the top-level window hidden: set at a toast cold start
  // until the click is known, and kept after a background one (see
  // FlutterWnsPushPlugin::OnTopLevelWindowMessage). A click that brings the
  // window forward ends it.
  std::atomic<bool> hold_window{false};
};

// What a toast click did to the app window, for the click event, getStatus()
// and lastError.
struct BringToFrontReport {
  BringToFrontResult result = BringToFrontResult::kNone;
  // GetLastError() after a SetForegroundWindow that returned FALSE, else 0.
  DWORD error = 0;
  // Exe file name of the process that owned the foreground window when the
  // click arrived (who Windows would have to take the foreground from).
  std::string foreground_app;
  // WindowStateName of the app window when the click arrived and after it
  // was handled, for diagnostics.
  std::string window_before;
  std::string window_after;
};

// Exe file name of the process that owns `window`, empty when unknown.
std::string WindowProcessName(HWND window) {
  DWORD pid = 0;
  if (!window || !::GetWindowThreadProcessId(window, &pid) || pid == 0) {
    return {};
  }
  HANDLE process =
      ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (!process) {
    return {};
  }
  wchar_t path[MAX_PATH * 2] = {};
  DWORD size = static_cast<DWORD>(std::size(path));
  const bool ok = ::QueryFullProcessImageNameW(process, 0, path, &size) != 0;
  ::CloseHandle(process);
  if (!ok) {
    return {};
  }
  std::wstring_view full(path, size);
  const size_t slash = full.find_last_of(L"\\/");
  return WideToUtf8(slash == std::wstring_view::npos ? full
                                                     : full.substr(slash + 1));
}

// Calls `done` until it returns true or `wait_ms` has passed, measured with
// GetTickCount64 (Sleep() rounds up to the timer tick, about 15.6 ms, so
// counting sleeps would overshoot). Returns the last answer of `done`.
template <typename Done>
bool WaitUntil(Done done, unsigned wait_ms) {
  const uint64_t deadline = ::GetTickCount64() + wait_ms;
  while (!done()) {
    const unsigned sleep_ms =
        WaitSleepMs(::GetTickCount64(), deadline, kWindowShowPollMs);
    if (sleep_ms == 0) {
      return done();
    }
    ::Sleep(sleep_ms);
  }
  return true;
}

// Brings the app's top-level window forward for a toast click, on the COM
// thread that runs INotificationActivationCallback::Activate, before the
// click is posted to the platform thread. The notification platform lets
// the activated COM server set the foreground window
// (CoAllowSetForegroundWindow) for this click; the right is the process's,
// so it is used here, synchronously, while the shell's click is still the
// latest input. The waits below block this COM thread only, never the
// platform (UI) thread. A background activation leaves the window alone
// (kSkipped).
BringToFrontReport BringWindowToFront(ToastForeground& state, bool background) {
  BringToFrontReport report;
  report.foreground_app = WindowProcessName(::GetForegroundWindow());
  const HWND view = state.view.load();
  HWND root = (view && ::IsWindow(view)) ? ::GetAncestor(view, GA_ROOT) : nullptr;
  if (root && !::IsWindow(root)) {
    root = nullptr;
  }
  auto exists = [root]() { return root && ::IsWindow(root) != FALSE; };
  auto is_shown = [root]() {
    return ::IsWindowVisible(root) != FALSE && ::IsIconic(root) == FALSE;
  };
  auto is_foreground = [root]() { return ::GetForegroundWindow() == root; };
  auto window_state = [&]() {
    const bool alive = exists();
    return std::string(WindowStateName(alive,
                                       alive && ::IsWindowVisible(root),
                                       alive && ::IsIconic(root)));
  };
  report.window_before = window_state();
  report.result =
      DecideBringToFront(state.enabled.load(), state.cold_start_pending.load(),
                         root != nullptr, background);
  if (report.result != BringToFrontResult::kBrought) {
    report.window_after = window_state();
    return report;
  }
  // A click that brings the window forward ends a hold left by a background
  // cold start, so that the show below is not blocked.
  state.hold_window.store(false);
  // Show it first: restore it when minimized, show it when hidden (for
  // example in the tray). ShowWindowAsync: the window belongs to the
  // platform thread, and a synchronous ShowWindow from this thread would
  // wait for a busy (or hung) UI thread, and with it the shell's call.
  // Then wait briefly, still inside Activate(), until the window is shown
  // (or destroyed).
  const int show = WindowShowCommand(::IsIconic(root) != FALSE,
                                     ::IsWindowVisible(root) != FALSE);
  if (show >= 0) {
    ::ShowWindowAsync(root, show);
    WaitUntil([&]() { return !exists() || is_shown(); }, kWindowShowWaitMs);
  }
  if (!exists()) {
    report.result = BringToFrontResult::kNoWindow;
    report.window_after = window_state();
    return report;
  }
  ::SetLastError(ERROR_SUCCESS);
  if (!::SetForegroundWindow(root)) {
    report.error = ::GetLastError();
  } else {
    // The switch is applied on the window's own thread, so the foreground
    // window read at once can still be the old one: wait briefly for it.
    WaitUntil([&]() { return !exists() || is_foreground(); },
              kForegroundWaitMs);
  }
  if (exists() && !is_foreground()) {
    // Refused: Windows did not let the app take the foreground. Make sure
    // the window is at least restored and visible, without activation,
    // and flash its taskbar button until the user switches to it.
    const int inactive = WindowShowInactiveCommand(
        ::IsIconic(root) != FALSE, ::IsWindowVisible(root) != FALSE);
    if (inactive >= 0) {
      ::ShowWindowAsync(root, inactive);
      WaitUntil([&]() { return !exists() || is_shown(); },
                kWindowShowInactiveWaitMs);
    }
    if (exists()) {
      FLASHWINFO flash{};
      flash.cbSize = sizeof(flash);
      flash.hwnd = root;
      flash.dwFlags = FLASHW_TRAY | FLASHW_TIMERNOFG;
      ::FlashWindowEx(&flash);
    }
  }
  // The real outcome: SetForegroundWindow can answer TRUE and still leave
  // another window in front.
  const bool alive = exists();
  report.result = BringToFrontOutcome(alive, alive && is_shown(),
                                      alive && is_foreground());
  report.window_after = window_state();
  return report;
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
  // Set when Register() failed because the runtime's Main and Singleton
  // packages are missing (0x80040154): push stays unsupported in this process.
  std::string push_unsupported_reason;
  // GetTickCount64() of the last Register() retry made by isSupported(),
  // -1 before the first.
  int64_t last_push_register_retry_ms = -1;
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
  // IconUri registered for the AppUserModelID (unpackaged), empty otherwise.
  std::string toast_icon_uri;
  // This process's exe path.
  std::wstring exe_path;
  // Why the toast identity or activator could not be registered, if so.
  std::string toast_setup_error;
  // Sequence number of the progress data of toasts (NotificationData).
  uint32_t progress_sequence = 1;
  // Bringing the window forward on a toast click (read on the COM thread).
  std::shared_ptr<ToastForeground> foreground =
      std::make_shared<ToastForeground>();
  // A refused SetForegroundWindow was put in last_error; set again only
  // after a click that did bring the window forward, so that repeated
  // refusals do not keep overwriting other errors.
  bool foreground_refusal_recorded = false;
  // A show of the top-level window was blocked while the window was held
  // (ToastForeground::hold_window), and which window it was. On the platform
  // thread only.
  bool show_held = false;
  HWND held_window = nullptr;
  // The top-level window procedure delegate (OnTopLevelWindowMessage).
  flutter::PluginRegistrarWindows* registrar = nullptr;
  int window_proc_id = -1;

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

  // The window that a toast click brings forward. No view in a headless
  // engine: clicks are then still reported, without the window part.
  if (flutter::FlutterView* view = registrar->GetView()) {
    plugin->impl_->foreground->view.store(view->GetNativeWindow());
  }
  // Keeps the window hidden during a toast cold start until the click is
  // known, and after a background one. The runner shows its window on the
  // first frame, after the plugins are registered, so the delegate sees
  // that show.
  plugin->impl_->registrar = registrar;
  plugin->impl_->window_proc_id = registrar->RegisterTopLevelWindowProcDelegate(
      [plugin_ptr](HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
        return plugin_ptr->OnTopLevelWindowMessage(hwnd, message, wparam,
                                                   lparam);
      });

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
  if (impl_->registrar && impl_->window_proc_id >= 0) {
    impl_->registrar->UnregisterTopLevelWindowProcDelegate(
        impl_->window_proc_id);
  }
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
  s.foreground->cold_start_pending.store(s.toast_cold_start);
  // Until the click is known it may be a background one, which must not
  // show the window (see OnTopLevelWindowMessage).
  s.foreground->hold_window.store(s.toast_cold_start);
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
  s.exe_path = exe_path;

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
      // The name and icon in effect, for example from setToastIdentity in an
      // earlier run.
      const ToastRegistryState now =
          ReadToastRegistry(s.app_user_model_id, s.toast_activator_clsid);
      s.toast_display_name = WideToUtf8(now.display_name.value_or(L""));
      s.toast_icon_uri = WideToUtf8(now.icon_uri.value_or(L""));
    }
  }
  if (!error.empty()) {
    s.toast_setup_error = error;
    s.RecordError("toast identity", error);
  }

  // Classic toasts work wherever Windows.UI.Notifications does.
  s.toast_backend =
      SelectToastBackend(!s.app_user_model_id.empty(), identity_registered);

  GUID clsid{};
  if (!s.toast_activator_clsid.empty() &&
      ParseGuid(WideToUtf8(s.toast_activator_clsid), &clsid)) {
    std::weak_ptr<MainThreadDispatcher> weak_dispatcher = dispatcher_;
    std::shared_ptr<ToastForeground> foreground = s.foreground;
    const HRESULT hr = s.toast_activator.Register(
        clsid, [this, weak_dispatcher, foreground](std::wstring arguments,
                                                   UserInput user_input) {
          // A COM thread, inside Activate(): bring the window forward now,
          // while Windows allows it, then hand the click to the platform
          // thread. A background activation (marked by the plugin in the
          // button's arguments) leaves the window alone.
          const bool background = StripBackgroundMarker(&arguments);
          const BringToFrontReport report =
              BringWindowToFront(*foreground, background);
          foreground->last_result.store(report.result);
          EncodableMap details{
              {EncodableValue("background"), EncodableValue(background)},
              {EncodableValue("bringToFront"),
               EncodableValue(BringToFrontResultName(report.result))},
              {EncodableValue("bringToFrontError"),
               EncodableValue(report.error
                                  ? HResultToString(HRESULT_FROM_WIN32(report.error))
                                  : std::string())},
              {EncodableValue("foregroundApp"),
               EncodableValue(report.foreground_app)},
              {EncodableValue("windowBefore"),
               EncodableValue(report.window_before)},
              {EncodableValue("windowAfter"),
               EncodableValue(report.window_after)},
          };
          if (auto dispatcher = weak_dispatcher.lock()) {
            dispatcher->Post([this, report, details = std::move(details),
                              arguments = std::move(arguments),
                              user_input = std::move(user_input)]() {
              NoteBringToFront(report.result, report.error,
                               report.foreground_app);
              OnToastActivated(arguments, user_input, details);
            });
          }
        });
    if (FAILED(hr)) {
      s.toast_setup_error =
          "CoRegisterClassObject(toast activator): " + HResultToString(hr);
      s.RecordError("CoRegisterClassObject(toast activator)",
                    HResultToString(hr));
    }
  }

  if (!s.packaged && identity_registered) {
    RemoveOrphanLegacyActivators();
  }
}

void FlutterWnsPushPlugin::OnToastActivated(
    const std::wstring& arguments, const UserInput& user_input,
    const EncodableMap& bring_to_front) {
  Impl& s = *impl_;
  if (s.toast_cold_start && !s.initial_activation_ready) {
    // The click that started the process.
    EncodableMap activation = MakeToastActivation(
        arguments, user_input, ActivationKindName(ActivationKind::kToast));
    activation.insert(bring_to_front.begin(), bring_to_front.end());
    ResolveInitialActivation(std::move(activation));
    return;
  }
  EncodableMap activation = MakeToastActivation(arguments, user_input);
  activation.insert(bring_to_front.begin(), bring_to_front.end());
  toast_events_.Send(EncodableValue(std::move(activation)));
}

void FlutterWnsPushPlugin::NoteBringToFront(BringToFrontResult outcome,
                                            unsigned long error,
                                            const std::string& foreground_app) {
  Impl& s = *impl_;
  if (outcome == BringToFrontResult::kBrought) {
    s.foreground_refusal_recorded = false;
  } else if ((outcome == BringToFrontResult::kRefused ||
              outcome == BringToFrontResult::kNotShown) &&
             !s.foreground_refusal_recorded) {
    s.foreground_refusal_recorded = true;
    std::string what =
        outcome == BringToFrontResult::kRefused
            ? std::string("the window did not become the foreground window: "
                          "Windows did not let the app take the foreground, "
                          "and may only flash its taskbar button")
            : "the window did not become visible and restored within " +
                  std::to_string(kWindowShowWaitMs) + " ms";
    if (error != 0) {
      what += " (SetForegroundWindow: " +
              HResultToString(HRESULT_FROM_WIN32(error)) + ")";
    }
    if (!foreground_app.empty()) {
      what += "; foreground app at the click: " + foreground_app;
    }
    s.RecordError("toast click", what);
  }
}

void FlutterWnsPushPlugin::ResolveInitialActivation(EncodableMap activation) {
  Impl& s = *impl_;
  if (s.initial_activation_ready) {
    return;
  }
  // Later clicks bring the window forward.
  s.foreground->cold_start_pending.store(false);
  s.initial_activation = std::move(activation);
  s.initial_activation_ready = true;
  // A background cold start keeps the window hidden (until a click brings it
  // forward or the app calls showHeldWindow); anything else shows it now if
  // the runner already tried to.
  const auto background = s.initial_activation.find(EncodableValue("background"));
  const bool is_background =
      background != s.initial_activation.end() &&
      std::get_if<bool>(&background->second) != nullptr &&
      std::get<bool>(background->second);
  if (!is_background) {
    ReleaseWindowHold();
  }
  auto pending = std::move(s.pending_initial_results);
  s.pending_initial_results.clear();
  for (auto& result : pending) {
    result->Success(EncodableValue(s.initial_activation));
  }
}

std::optional<LRESULT> FlutterWnsPushPlugin::OnTopLevelWindowMessage(
    HWND hwnd, UINT message, WPARAM /*wparam*/, LPARAM lparam) {
  Impl& s = *impl_;
  if (message != WM_WINDOWPOSCHANGING || !s.foreground->hold_window.load()) {
    return std::nullopt;
  }
  auto* pos = reinterpret_cast<WINDOWPOS*>(lparam);
  if (pos != nullptr && (pos->flags & SWP_SHOWWINDOW) != 0) {
    // Keep the window hidden: ShowWindow (the runner's Show() on the first
    // frame) goes through SetWindowPos with SWP_SHOWWINDOW, and a window
    // procedure may drop that flag here. Do not activate or reorder the
    // hidden window either, so that it does not take the keyboard focus.
    pos->flags &= ~static_cast<UINT>(SWP_SHOWWINDOW);
    pos->flags |= SWP_NOACTIVATE | SWP_NOZORDER;
    s.show_held = true;
    s.held_window = hwnd;
  }
  // Let the runner and Windows handle the (changed) message as usual.
  return std::nullopt;
}

bool FlutterWnsPushPlugin::ReleaseWindowHold() {
  Impl& s = *impl_;
  const bool was_held = s.foreground->hold_window.exchange(false);
  const HWND window = s.held_window;
  const bool replay = was_held && s.show_held && window && ::IsWindow(window);
  s.show_held = false;
  s.held_window = nullptr;
  if (replay) {
    // The show that was blocked: the runner's Show() is
    // ShowWindow(SW_SHOWNORMAL).
    ::ShowWindow(window, SW_SHOWNORMAL);
    ::SetForegroundWindow(window);
  }
  return was_held;
}

EncodableMap FlutterWnsPushPlugin::ToastSettingMap() const {
  const Impl& s = *impl_;
  std::string setting = "unknown";
  std::string quiet = "unknown";
  std::string error;
  if (s.app_user_model_id.empty()) {
    error = "ToastNotifier.Setting: no AppUserModelID" +
            (s.toast_setup_error.empty() ? std::string()
                                         : " (" + s.toast_setup_error + ")");
  } else {
    try {
      const auto notifier = toasts::ToastNotificationManager::CreateToastNotifier(
          winrt::hstring(s.app_user_model_id));
      setting = ToastSettingName(static_cast<int>(notifier.Setting()));
    } catch (const winrt::hresult_error& e) {
      if (IsToastSettingNotFound(e.code())) {
        // No per-app entry yet (no toast shown since install): the app's own
        // switch is at its default (on), so only the switches for all apps
        // apply.
        setting = DefaultToastSettingName(ReadNoToastPolicy(),
                                          ReadUserToastEnabled());
      } else {
        error = "ToastNotifier.Setting: " + ErrorText(e);
      }
    }
  }
  QUERY_USER_NOTIFICATION_STATE state{};
  const HRESULT hr = ::SHQueryUserNotificationState(&state);
  if (SUCCEEDED(hr)) {
    quiet = UserNotificationStateName(static_cast<int>(state));
  } else {
    if (!error.empty()) error += "; ";
    error += "SHQueryUserNotificationState: " + HResultToString(hr);
  }
  return EncodableMap{
      {EncodableValue("setting"), EncodableValue(setting)},
      {EncodableValue("quiet"), EncodableValue(quiet)},
      {EncodableValue("error"), EncodableValue(error)},
  };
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
  try {
    s.push_supported = push::PushNotificationManager::IsSupported();
    if (s.push_supported) {
      EnsurePushRegistered();
    } else {
      s.RecordError("PushNotificationManager.IsSupported",
                    "push notifications are not supported in this process");
    }
  } catch (const winrt::hresult_error& e) {
    NotePushRegisterFailure("PushNotificationManager.Register", e.code(),
                            ErrorText(e));
  }
}

void FlutterWnsPushPlugin::EnsurePushRegistered() {
  Impl& s = *impl_;
  if (s.push_registered) {
    return;
  }
  if (s.push_token.value == 0) {
    std::weak_ptr<MainThreadDispatcher> weak_dispatcher = dispatcher_;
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
  }
  RegisterPush();
  s.push_registered = true;
  // The runtime's packages are there now (installed while the app ran).
  s.push_unsupported_reason.clear();
}

bool FlutterWnsPushPlugin::NotePushRegisterFailure(
    const std::string& where, HRESULT hr, const std::string& error_text) {
  Impl& s = *impl_;
  if (ClassifyPushRegisterFailure(hr) == PushRegisterFailure::kRuntimeMissing) {
    s.push_unsupported_reason = PushRuntimeMissingReason(hr);
    s.RecordError(where, s.push_unsupported_reason +
                             ": install the Windows App Runtime with its "
                             "installer (" + error_text + ")");
    return true;
  }
  // Another error means the runtime's classes are there (for example a
  // transient failure after the runtime was installed while the app ran):
  // push is supported again and createChannel retries.
  s.push_unsupported_reason.clear();
  s.RecordError(where, error_text);
  return false;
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
  const std::wstring current_app_id =
      CurrentToastAppId(s.packaged, s.exe_path, s.app_user_model_id);
  EncodableMap status{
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
      {EncodableValue("pushUnsupportedReason"),
       EncodableValue(s.push_unsupported_reason)},
      {EncodableValue("toastIconUri"), EncodableValue(s.toast_icon_uri)},
      {EncodableValue("toastBackend"),
       EncodableValue(ToastBackendName(s.toast_backend))},
      {EncodableValue("toastRegistered"),
       EncodableValue(s.toast_backend != ToastBackend::kNone)},
      {EncodableValue("appUserModelId"),
       EncodableValue(WideToUtf8(s.app_user_model_id))},
      {EncodableValue("currentAppUserModelId"),
       EncodableValue(WideToUtf8(current_app_id))},
      {EncodableValue("appUserModelIdChanged"),
       EncodableValue(!IsSameAppId(s.app_user_model_id, current_app_id))},
      {EncodableValue("toastActivatorClsid"),
       EncodableValue(WideToUtf8(s.toast_activator_clsid))},
      {EncodableValue("toastActivatorRegistered"),
       EncodableValue(s.toast_activator.registered())},
      {EncodableValue("toastDisplayName"),
       EncodableValue(s.toast_display_name)},
      {EncodableValue("hasChannel"), EncodableValue(s.channel != nullptr)},
      {EncodableValue("bringToFrontOnToastClick"),
       EncodableValue(s.foreground->enabled.load())},
      {EncodableValue("bringToFrontResult"),
       EncodableValue(BringToFrontResultName(s.foreground->last_result.load()))},
      {EncodableValue("windowHeld"),
       EncodableValue(s.foreground->hold_window.load())},
      {EncodableValue("lastError"), EncodableValue(s.last_error)},
  };
  // The current toast setting and notification state (read now).
  const EncodableMap setting = ToastSettingMap();
  status[EncodableValue("toastSetting")] =
      setting.at(EncodableValue("setting"));
  status[EncodableValue("userNotificationState")] =
      setting.at(EncodableValue("quiet"));
  return status;
}

void FlutterWnsPushPlugin::HandleMethodCall(
    const flutter::MethodCall<EncodableValue>& method_call,
    std::unique_ptr<flutter::MethodResult<EncodableValue>> result) {
  const std::string& method = method_call.method_name();
  const auto* args = std::get_if<EncodableMap>(method_call.arguments());
  Impl& s = *impl_;

  if (method == "isSupported") {
    const int64_t now_ms = static_cast<int64_t>(::GetTickCount64());
    if (s.bootstrapped && s.push_supported && !s.push_registered &&
        !s.push_unsupported_reason.empty() &&
        ShouldRetryPushRegister(now_ms, s.last_push_register_retry_ms,
                                kPushRegisterRetryIntervalMs)) {
      // Register() failed for missing runtime packages: try again, in case
      // the runtime was installed while the app ran. It runs on the
      // platform thread, so at most once per kPushRegisterRetryIntervalMs;
      // calls in between answer from the last state.
      s.last_push_register_retry_ms = now_ms;
      try {
        EnsurePushRegistered();
      } catch (const winrt::hresult_error& e) {
        NotePushRegisterFailure("isSupported", e.code(), ErrorText(e));
      }
    }
    result->Success(EncodableValue(s.bootstrapped && s.push_supported &&
                                    s.push_unsupported_reason.empty()));
  } else if (method == "setBringToFrontOnToastClick") {
    const bool* enabled = nullptr;
    if (args) {
      auto it = args->find(EncodableValue("enabled"));
      if (it != args->end()) enabled = std::get_if<bool>(&it->second);
    }
    if (!enabled) {
      result->Error("bad_args", "enabled (bool) is required");
      return;
    }
    s.foreground->enabled.store(*enabled);
    result->Success();
  } else if (method == "getStatus") {
    result->Success(EncodableValue(Status()));
  } else if (method == "getToastSetting") {
    EncodableMap setting = ToastSettingMap();
    const std::string* error = GetString(setting, "error");
    if (error && !error->empty()) {
      s.RecordError("getToastSetting", *error);
    }
    result->Success(EncodableValue(std::move(setting)));
  } else if (method == "showHeldWindow") {
    result->Success(EncodableValue(ReleaseWindowHold()));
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
  } else if (method == "updateToastProgress") {
    UpdateToastProgress(args ? *args : EncodableMap{}, std::move(result));
  } else if (method == "setBadge" || method == "clearBadge") {
    Badge(method, args ? *args : EncodableMap{}, std::move(result));
  } else if (method == "scheduleToast" || method == "cancelScheduledToasts" ||
             method == "getScheduledToasts") {
    ScheduledToasts(method, args ? *args : EncodableMap{}, std::move(result));
  } else if (method == "getToastClickSupport") {
    result->Success(EncodableValue(ToastClickSupportMap()));
  } else if (method == "cleanUpToastRegistrations") {
    CleanUpToastRegistrations(args ? *args : EncodableMap{}, std::move(result));
  } else {
    result->NotImplemented();
  }
}

void FlutterWnsPushPlugin::CreateChannel(
    const std::string& remote_id,
    std::unique_ptr<flutter::MethodResult<EncodableValue>> result) {
  Impl& s = *impl_;
  if (!s.bootstrapped || !s.push_supported) {
    // The bootstrapper is not called again in this process: when the
    // runtime was missing at start-up, the app must be restarted after it is
    // installed.
    result->Error("unsupported",
                  "Push notifications are not available: " + s.last_error +
                      (s.bootstrapped ? std::string()
                                      : std::string(" (restart the app after "
                                                    "installing the Windows "
                                                    "App Runtime)")));
    return;
  }
  // When Register() failed for missing runtime packages, it is tried again
  // below: the runtime may have been installed while the app ran.
  GUID guid{};
  if (!ParseGuid(remote_id, &guid)) {
    result->Error("bad_args", "remoteId is not a GUID: " + remote_id);
    return;
  }

  // The channel is still created, but warn when the process AppUserModelID
  // changed after the plugin registered its toast identity: the Windows App
  // SDK then shows the channel's toast pushes under the new ID, which has no
  // toast activator of this process.
  const std::wstring current_app_id =
      CurrentToastAppId(s.packaged, s.exe_path, s.app_user_model_id);
  if (!IsSameAppId(s.app_user_model_id, current_app_id)) {
    s.RecordError(
        "createChannel",
        "warning: the process AppUserModelID changed after the plugin "
        "registered its toast identity (from '" +
            WideToUtf8(s.app_user_model_id) + "' to '" +
            WideToUtf8(current_app_id) +
            "', by SetCurrentProcessExplicitAppUserModelID). Toast pushes on "
            "this channel can show under the new ID, with another name, and "
            "clicks on them do not reach this process (they start another "
            "instance or lose their arguments). Do not change the "
            "AppUserModelID after start-up, or set it before the plugin "
            "loads");
  }

  try {
    // Normally registered since startup; retry if that Register() failed.
    // "Already registered" means the registration is in effect: go on.
    EnsurePushRegistered();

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
      // A failed request, on the platform thread. 0x80040154 means that the
      // runtime's packages are missing: "unsupported", as for Register().
      auto fail = [this, shared_result](HRESULT hr, std::string message,
                                        bool with_details) {
        return [this, shared_result, hr, message = std::move(message),
                with_details]() {
          const bool runtime_missing =
              NotePushRegisterFailure("createChannel", hr, message);
          if (runtime_missing) {
            // Register() is retried by the next isSupported() or
            // createChannel, in case the runtime is installed meanwhile.
            impl_->push_registered = false;
            shared_result->Error("unsupported",
                                 "Push notifications are not available: " +
                                     impl_->push_unsupported_reason,
                                 HResultDetails(hr));
          } else if (with_details) {
            shared_result->Error(ChannelFailureCode(hr), message,
                                 HResultDetails(hr));
          } else {
            shared_result->Error(ChannelFailureCode(hr), message);
          }
        };
      };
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
              // Push works: clear a "runtime missing" state left by an
              // earlier request.
              impl_->push_unsupported_reason.clear();
              shared_result->Success(EncodableValue(map));
            };
          } else {
            const HRESULT hr = channel_result.ExtendedError();
            reply = fail(hr,
                         std::string("Channel request ended with status ") +
                             ChannelStatusName(channel_result.Status()) +
                             ", error " + HResultToString(hr),
                         true);
          }
        } catch (const winrt::hresult_error& e) {
          reply = fail(e.code(), ErrorText(e), false);
        }
      } else {
        std::string message = "CreateChannelAsync did not complete";
        HRESULT hr = E_FAIL;
        try {
          hr = op.ErrorCode();
          message += ": " + HResultToString(hr);
        } catch (...) {
        }
        reply = fail(hr, message, false);
      }
      if (auto dispatcher = weak_dispatcher.lock()) {
        dispatcher->Post(std::move(reply));
      }
    });
  } catch (const winrt::hresult_error& e) {
    // Register() retried above, or CreateChannelAsync() itself.
    const bool runtime_missing =
        NotePushRegisterFailure("createChannel", e.code(), ErrorText(e));
    if (result) {
      if (runtime_missing) {
        result->Error("unsupported", "Push notifications are not available: " +
                                         s.push_unsupported_reason);
      } else {
        result->Error("channel_failed", ErrorText(e));
      }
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
  RichToast rich;
  problem = ToastXmlFromArgs(args, ProgressMode::kBound, &rich);
  if (problem.empty() && rich.progress && tag.empty()) {
    problem = "a toast with a progress bar needs a tag, to update it later";
  }
  if (!problem.empty()) {
    s.RecordError("showToast", problem);
    result->Error("bad_args", problem);
    return;
  }
  problem = UrgentScenarioProblem(rich);
  if (!problem.empty()) {
    s.RecordError("showToast", problem);
    result->Error("unsupported", problem);
    return;
  }
  try {
    xml::XmlDocument document;
    document.LoadXml(winrt::to_hstring(rich.xml));
    toasts::ToastNotification notification(document);
    if (rich.progress) {
      // The first values of the bound progress bar.
      notification.Data(MakeProgressData(*rich.progress, 1));
    }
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
  s.toast_icon_uri = WideToUtf8(icon_path);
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

void FlutterWnsPushPlugin::UpdateToastProgress(
    const EncodableMap& args,
    std::unique_ptr<flutter::MethodResult<EncodableValue>> result) {
  Impl& s = *impl_;
  if (!ToastsAvailable(result)) {
    return;
  }
  std::wstring tag;
  std::wstring group;
  ToastProgressValues progress;
  std::string problem =
      ValidateToastTag(GetString(args, "tag"), "tag", true, &tag);
  if (problem.empty()) {
    problem = ValidateToastTag(GetString(args, "group"), "group", false, &group);
  }
  if (problem.empty()) {
    const EncodableMap* map = GetMap(args, "progress");
    problem = map ? ParseToastProgress(*map, "progress", &progress)
                  : std::string("progress is required");
  }
  if (!problem.empty()) {
    s.RecordError("updateToastProgress", problem);
    result->Error("bad_args", problem);
    return;
  }
  try {
    auto notifier = toasts::ToastNotificationManager::CreateToastNotifier(
        winrt::hstring(s.app_user_model_id));
    auto data = MakeProgressData(progress, ++s.progress_sequence);
    const auto outcome =
        group.empty() ? notifier.Update(data, winrt::hstring(tag))
                      : notifier.Update(data, winrt::hstring(tag),
                                        winrt::hstring(group));
    if (outcome == toasts::NotificationUpdateResult::Failed) {
      const std::string message = "updateToastProgress: Windows refused the update";
      s.RecordError("updateToastProgress", message);
      result->Error("toast_failed", message);
      return;
    }
    // NotificationNotFound: the toast is gone (dismissed or removed).
    result->Success(
        EncodableValue(outcome == toasts::NotificationUpdateResult::Succeeded));
  } catch (const winrt::hresult_error& e) {
    s.RecordError("updateToastProgress", ErrorText(e));
    result->Error("toast_failed", ErrorText(e), HResultDetails(e.code()));
  }
}

void FlutterWnsPushPlugin::Badge(
    const std::string& method, const EncodableMap& args,
    std::unique_ptr<flutter::MethodResult<EncodableValue>> result) {
  Impl& s = *impl_;
  if (!s.packaged) {
    // Windows shows taskbar badges only for apps with package identity; for
    // an unpackaged app, badge updates are not shown.
    const std::string message =
        "Taskbar badges need package identity (MSIX or a sparse package). "
        "Windows does not show badges for an unpackaged app";
    s.RecordError(method, message);
    result->Error("unsupported", message);
    return;
  }

  std::string value = "none";
  if (method == "setBadge") {
    std::string problem;
    int64_t count = 0;
    if (const std::string* glyph = GetString(args, "glyph")) {
      if (ParseBadgeGlyph(*glyph) < 0) {
        problem = "glyph is not a known badge glyph: " + *glyph;
      }
      value = *glyph;
    } else if (GetInt64(args, "count", &count)) {
      problem = ValidateBadgeCount(count);
      value = std::to_string(count);
    } else {
      problem = "count (int) or glyph (String) is required";
    }
    if (!problem.empty()) {
      s.RecordError(method, problem);
      result->Error("bad_args", problem);
      return;
    }
  }

  try {
    auto updater = toasts::BadgeUpdateManager::CreateBadgeUpdaterForApplication();
    if (method == "clearBadge" || value == "0" || value == "none") {
      updater.Clear();
    } else {
      xml::XmlDocument document;
      document.LoadXml(winrt::to_hstring(BuildBadgeXml(value)));
      updater.Update(toasts::BadgeNotification(document));
    }
    result->Success();
  } catch (const winrt::hresult_error& e) {
    s.RecordError(method, ErrorText(e));
    result->Error("badge_failed", ErrorText(e), HResultDetails(e.code()));
  }
}

void FlutterWnsPushPlugin::ScheduledToasts(
    const std::string& method, const EncodableMap& args,
    std::unique_ptr<flutter::MethodResult<EncodableValue>> result) {
  Impl& s = *impl_;
  if (!ToastsAvailable(result)) {
    return;
  }
  // Scheduled toasts use the same AppUserModelID as shown toasts, so a click
  // reaches the same toast activator.
  auto notifier = [&s]() {
    return toasts::ToastNotificationManager::CreateToastNotifier(
        winrt::hstring(s.app_user_model_id));
  };
  std::string problem;

  if (method == "scheduleToast") {
    std::wstring id;
    std::wstring tag;
    std::wstring group;
    int64_t delivery_ms = 0;
    RichToast rich;
    problem = ValidateScheduledToastId(GetString(args, "id"), true, &id);
    if (problem.empty()) {
      problem = ValidateToastTag(GetString(args, "tag"), "tag", false, &tag);
    }
    if (problem.empty()) {
      problem =
          ValidateToastTag(GetString(args, "group"), "group", false, &group);
    }
    if (problem.empty()) {
      problem = GetInt64(args, "deliveryTimeMs", &delivery_ms)
                    ? ValidateDeliveryTime(delivery_ms, NowUnixMillis())
                    : std::string("deliveryTimeMs is required");
    }
    if (problem.empty()) {
      // A scheduled toast has no notification data: progress values are
      // written into the XML.
      problem = ToastXmlFromArgs(args, ProgressMode::kLiteral, &rich);
    }
    if (!problem.empty()) {
      s.RecordError(method, problem);
      result->Error("bad_args", problem);
      return;
    }
    problem = UrgentScenarioProblem(rich);
    if (!problem.empty()) {
      s.RecordError(method, problem);
      result->Error("unsupported", problem);
      return;
    }
    try {
      xml::XmlDocument document;
      document.LoadXml(winrt::to_hstring(rich.xml));
      toasts::ScheduledToastNotification toast(document,
                                               FromUnixMillis(delivery_ms));
      toast.Id(winrt::hstring(id));
      if (!tag.empty()) toast.Tag(winrt::hstring(tag));
      if (!group.empty()) toast.Group(winrt::hstring(group));
      auto toast_notifier = notifier();
      // A new toast with the id of a pending one replaces it.
      for (const auto& pending :
           toast_notifier.GetScheduledToastNotifications()) {
        if (std::wstring_view(pending.Id()) == id) {
          toast_notifier.RemoveFromSchedule(pending);
        }
      }
      toast_notifier.AddToSchedule(toast);
      result->Success();
    } catch (const winrt::hresult_error& e) {
      s.RecordError(method, ErrorText(e));
      result->Error("toast_failed", ErrorText(e), HResultDetails(e.code()));
    }
    return;
  }

  std::wstring id;
  std::wstring tag;
  std::wstring group;
  const std::string* id_value = GetString(args, "id");
  const std::string* tag_value = GetString(args, "tag");
  const std::string* group_value = GetString(args, "group");
  const bool all = GetBool(args, "all", false);
  if (method == "cancelScheduledToasts") {
    problem = ValidateScheduledToastId(id_value, false, &id);
    if (problem.empty()) {
      problem = ValidateToastTag(tag_value, "tag", false, &tag);
    }
    if (problem.empty()) {
      problem = ValidateToastTag(group_value, "group", false, &group);
    }
    if (problem.empty() && !all && !id_value && !tag_value && !group_value) {
      problem = "id, tag or group is required (or all: true)";
    }
    if (!problem.empty()) {
      s.RecordError(method, problem);
      result->Error("bad_args", problem);
      return;
    }
  }

  try {
    auto toast_notifier = notifier();
    EncodableList list;
    int32_t removed = 0;
    for (const auto& pending : toast_notifier.GetScheduledToastNotifications()) {
      if (method == "getScheduledToasts") {
        list.push_back(EncodableValue(EncodableMap{
            {EncodableValue("id"),
             EncodableValue(winrt::to_string(pending.Id()))},
            {EncodableValue("tag"),
             EncodableValue(winrt::to_string(pending.Tag()))},
            {EncodableValue("group"),
             EncodableValue(winrt::to_string(pending.Group()))},
            {EncodableValue("deliveryTimeMs"),
             EncodableValue(ToUnixMillis(pending.DeliveryTime()))},
        }));
        continue;
      }
      const bool matches =
          all || ((!id_value || std::wstring_view(pending.Id()) == id) &&
                  (!tag_value || std::wstring_view(pending.Tag()) == tag) &&
                  (!group_value || std::wstring_view(pending.Group()) == group));
      if (matches) {
        toast_notifier.RemoveFromSchedule(pending);
        ++removed;
      }
    }
    if (method == "getScheduledToasts") {
      result->Success(EncodableValue(std::move(list)));
    } else {
      result->Success(EncodableValue(removed));
    }
  } catch (const winrt::hresult_error& e) {
    s.RecordError(method, ErrorText(e));
    result->Error("toast_failed", ErrorText(e), HResultDetails(e.code()));
  }
}

EncodableMap FlutterWnsPushPlugin::ToastClickSupportMap() const {
  const Impl& s = *impl_;
  ToastClickInputs in;
  in.packaged = s.packaged;
  in.elevated = IsProcessElevated();
  in.identity_registered = s.toast_backend != ToastBackend::kNone;
  in.activator_served = s.toast_activator.registered();
  in.error = s.toast_setup_error;
  in.app_id_at_load = s.app_user_model_id;
  in.app_id_now =
      CurrentToastAppId(s.packaged, s.exe_path, s.app_user_model_id);
  in.served_clsid = s.toast_activator_clsid;
  in.exe_path = s.exe_path;
  if (!s.packaged) {
    UserClassesKey classes(KEY_READ);
    if (classes.get()) {
      in.registry_clsid = ReadToastActivatorClsid(classes.get(), in.app_id_now);
      in.local_server_command =
          ReadLocalServerCommandOf(classes.get(), in.registry_clsid);
    }
  }
  const ToastClickSupport support = EvaluateToastClickSupport(in);
  return EncodableMap{
      {EncodableValue("ready"), EncodableValue(support.ready)},
      {EncodableValue("code"), EncodableValue(support.code)},
      {EncodableValue("reason"), EncodableValue(support.reason)},
      {EncodableValue("appUserModelId"),
       EncodableValue(WideToUtf8(in.app_id_at_load))},
      {EncodableValue("currentAppUserModelId"),
       EncodableValue(WideToUtf8(in.app_id_now))},
      {EncodableValue("servedClsid"),
       EncodableValue(WideToUtf8(in.served_clsid))},
      {EncodableValue("registeredClsid"),
       EncodableValue(WideToUtf8(in.registry_clsid))},
  };
}

void FlutterWnsPushPlugin::RemoveOrphanLegacyActivators() {
  const Impl& s = *impl_;
  // On a background thread: it reads every per-user CLSID key once, which
  // must not slow the start-up down. It only uses copies.
  std::thread([exe_path = s.exe_path,
               served = s.toast_activator_clsid]() {
    UserClassesKey classes(KEY_READ | KEY_WRITE | DELETE);
    if (!classes.get()) return;
    auto orphans = FindStaleToastRegistrations(classes.get(), exe_path, {},
                                               served, true, true);
    for (auto& registration : orphans) {
      // Only the CLSID keys that no AppUserModelID names (see above).
      if (registration.app_id.empty()) {
        RemoveToastRegistration(classes.get(), exe_path, &registration);
      }
    }
  }).detach();
}

void FlutterWnsPushPlugin::CleanUpToastRegistrations(
    const EncodableMap& args,
    std::unique_ptr<flutter::MethodResult<EncodableValue>> result) {
  Impl& s = *impl_;
  const bool dry_run = GetBool(args, "dryRun", true);
  std::string problem;
  if (s.packaged) {
    problem = "A packaged app does not use per-user toast registrations";
  } else if (s.toast_backend == ToastBackend::kNone ||
             s.toast_activator_clsid.empty() || s.exe_path.empty()) {
    // Without the live registration it cannot be told apart from stale ones.
    problem = "The toast identity of this process is not registered: " +
              s.toast_setup_error;
  }
  if (!problem.empty()) {
    s.RecordError("cleanUpToastRegistrations", problem);
    result->Error("unsupported", problem);
    return;
  }

  UserClassesKey classes(dry_run ? KEY_READ : (KEY_READ | KEY_WRITE | DELETE));
  if (!classes.get()) {
    const std::string message = "Cannot open HKCU\\Software\\Classes";
    s.RecordError("cleanUpToastRegistrations", message);
    result->Error("cleanup_failed", message);
    return;
  }
  // Never the registration the process uses, the one it would get now, or
  // the exe's default one (no explicit AppUserModelID).
  const std::vector<std::wstring> keep = {
      s.app_user_model_id,
      CurrentToastAppId(s.packaged, s.exe_path, s.app_user_model_id),
      ProcessExplicitAppUserModelId(),
      ReadDefaultToastAppId(classes.get(), s.exe_path),
  };
  std::vector<ToastRegistration> stale = FindStaleToastRegistrations(
      classes.get(), s.exe_path, keep, s.toast_activator_clsid, true);

  EncodableList list;
  for (auto& registration : stale) {
    if (!dry_run) {
      RemoveToastRegistration(classes.get(), s.exe_path, &registration);
    }
    list.push_back(EncodableValue(EncodableMap{
        {EncodableValue("appUserModelId"),
         EncodableValue(WideToUtf8(registration.app_id))},
        {EncodableValue("clsid"),
         EncodableValue(WideToUtf8(registration.clsid))},
        {EncodableValue("displayName"),
         EncodableValue(WideToUtf8(registration.display_name))},
        {EncodableValue("legacy"), EncodableValue(registration.legacy)},
        {EncodableValue("removesClsid"),
         EncodableValue(registration.remove_clsid)},
        {EncodableValue("removed"), EncodableValue(registration.removed)},
        {EncodableValue("error"), EncodableValue(registration.error)},
    }));
  }
  result->Success(EncodableValue(std::move(list)));
}

}  // namespace flutter_wns_push
