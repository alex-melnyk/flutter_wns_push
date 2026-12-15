#ifndef FLUTTER_PLUGIN_FLUTTER_WNS_PUSH_PLUGIN_UTILS_H_
#define FLUTTER_PLUGIN_FLUTTER_WNS_PUSH_PLUGIN_UTILS_H_

#include <windows.h>
#include <objbase.h>
#include <notificationactivationcallback.h>

#include <flutter/encodable_value.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Pure helpers of the plugin. They do not touch the Windows App SDK or the
// registry, so they can be unit tested without WNS.
namespace flutter_wns_push {

// Formats an HRESULT as "0x%08X".
std::string HResultToString(HRESULT hr);

// Whether `hr` from PushNotificationManager::Register() means that this process
// is already registered: HRESULT_FROM_WIN32(ERROR_ALREADY_REGISTERED),
// 0x800704DA, "The service is already registered". The Windows App SDK throws
// it while an earlier Register() of this process is still in effect, including
// after Unregister() (which keeps part of the registration). That registration
// is usable as is.
bool IsAlreadyRegisteredResult(HRESULT hr);

// How a failed PushNotificationManager::Register() (or channel request) is
// treated.
// - kRuntimeMissing: REGDB_E_CLASSNOTREG (0x80040154). The Windows App Runtime
//   framework package is there (the bootstrapper succeeded), but the classes
//   that the runtime's Main and Singleton packages register are not: push
//   cannot work until the runtime is installed with its installer. isSupported()
//   is false and createChannel answers "unsupported".
// - kTransient: anything else, for example 0x8007139F right after the PC
//   starts. createChannel retries Register().
enum class PushRegisterFailure { kTransient, kRuntimeMissing };
PushRegisterFailure ClassifyPushRegisterFailure(HRESULT hr);

// Why push is unsupported for a kRuntimeMissing failure, for example
// "Windows App Runtime Singleton package missing (0x80040154)".
std::string PushRuntimeMissingReason(HRESULT hr);

// PlatformException code for a failed channel request (CreateChannelAsync or
// its result): "unsupported" for a kRuntimeMissing HRESULT, as for a failed
// Register(), otherwise "channel_failed".
const char* ChannelFailureCode(HRESULT hr);

// ---------------------------------------------------------------------------
// Bringing the app window forward on a toast click.

// What happened to the app window on the latest toast click, reported in
// getStatus() as "bringToFrontResult".
// - kNone: no toast click yet in this process.
// - kBrought: the window is shown and is the foreground window.
// - kRefused: the window is shown, but Windows did not make it the
//   foreground window (it only flashed the taskbar button).
// - kNotShown: the window did not become visible and restored in time.
// - kDisabled: turned off with setBringToFrontOnToastClick(false).
// - kColdStart: the click started the process; the runner shows the window.
// - kNoWindow: no top-level window (headless engine), or it was destroyed
//   while the click was handled.
// - kSkipped: a background activation (a WnsToastButton.background button,
//   or arguments that start with kBackgroundArgumentsPrefix); the window is
//   left as it is.
enum class BringToFrontResult {
  kNone,
  kBrought,
  kRefused,
  kDisabled,
  kColdStart,
  kNoWindow,
  kNotShown,
  kSkipped,
};
const char* BringToFrontResultName(BringToFrontResult result);

// The result of an attempt, from the window's state after it: kNoWindow
// when the window no longer exists, kNotShown when it is not visible or
// still minimized, kBrought when it is the foreground window, otherwise
// kRefused.
BringToFrontResult BringToFrontOutcome(bool exists, bool shown,
                                       bool is_foreground);

// How long a toast click waits, inside Activate(), for the window to become
// visible and restored after the asynchronous ShowWindow, and how often it
// checks.
constexpr unsigned kWindowShowWaitMs = 300;
constexpr unsigned kWindowShowPollMs = 10;

// How long a toast click waits, after SetForegroundWindow, for the window to
// become the foreground window. The switch is applied on the window's own
// thread, so GetForegroundWindow() read at once can still be the old window.
constexpr unsigned kForegroundWaitMs = 100;

// How long to sleep before the next check of a wait that ends at
// `deadline_ms`, at `now_ms` (GetTickCount64 values): `poll_ms`, or less so
// that the wait does not pass the deadline; 0 when the deadline has passed.
unsigned WaitSleepMs(uint64_t now_ms, uint64_t deadline_ms, unsigned poll_ms);

// Shortest time between two Register() retries made by isSupported() while
// push is unsupported for missing runtime packages.
constexpr int64_t kPushRegisterRetryIntervalMs = 5000;

// Whether isSupported() may call Register() again at `now_ms`, after the
// last attempt at `last_attempt_ms` (negative: none yet). Time in ms from
// any monotonic clock.
bool ShouldRetryPushRegister(int64_t now_ms, int64_t last_attempt_ms,
                             int64_t interval_ms);

// Whether a toast click brings the app window forward: never for a
// background activation (kSkipped); otherwise only when the option is on,
// the click did not start the process (the cold-start click is left to the
// runner, as before) and there is a window. Returns kBrought for "go ahead",
// otherwise why not.
BringToFrontResult DecideBringToFront(bool enabled, bool cold_start_pending,
                                      bool has_window, bool background = false);

// ---------------------------------------------------------------------------
// Background activations.

// The prefix that marks the arguments of a background activation. The plugin
// writes it in front of the arguments of a WnsToastButton.background button
// (activationType="background"); hand-written toast XML (also in a wns/toast
// push) can use it the same way. Windows calls the toast activator for a
// background activation exactly as for a click, so this prefix is the only
// way to tell them apart. It is removed before the arguments reach Dart.
constexpr wchar_t kBackgroundArgumentsPrefix[] = L"__wns_background:";
constexpr char kBackgroundArgumentsPrefixUtf8[] = "__wns_background:";

// Removes kBackgroundArgumentsPrefix from the start of `arguments` (exact
// case). Returns true when it was there: the activation is a background one.
bool StripBackgroundMarker(std::wstring* arguments);

// ---------------------------------------------------------------------------
// Toast setting and the user's notification state (getToastSetting).

// ToastNotifier.Setting (Windows.UI.Notifications.NotificationSetting) as
// sent to Dart: 0 "enabled", 1 "disabledForApplication", 2 "disabledForUser",
// 3 "disabledByGroupPolicy", 4 "disabledByManifest", anything else "unknown".
const char* ToastSettingName(int setting);

// ToastNotifier.Setting throws HRESULT_FROM_WIN32(ERROR_NOT_FOUND)
// (0x80070490) when Windows has no per-app notification entry yet: an
// unpackaged app that has not shown a toast since it was installed. The
// per-app setting is then the default (on).
bool IsToastSettingNotFound(HRESULT hr);

// The setting to report in that case, from the user's and the policy's
// switches for all apps (absent values are std::nullopt):
// - `no_toast_policy`: NoToastApplicationNotification under
//   Software\Policies\Microsoft\Windows\CurrentVersion\PushNotifications
//   (HKCU or HKLM, the "Turn off toast notifications" policy); 1 gives
//   "disabledByGroupPolicy";
// - `toast_enabled`: ToastEnabled under
//   HKCU\Software\Microsoft\Windows\CurrentVersion\PushNotifications, which
//   Settings > System > Notifications writes; 0 gives "disabledForUser".
// Otherwise "enabled".
const char* DefaultToastSettingName(std::optional<unsigned long> no_toast_policy,
                                    std::optional<unsigned long> toast_enabled);

// SHQueryUserNotificationState (QUERY_USER_NOTIFICATION_STATE) as sent to
// Dart: QUNS_ACCEPTS_NOTIFICATIONS (5) "none"; QUNS_NOT_PRESENT (1: locked,
// screen saver, inactive user session) and QUNS_BUSY (2) "busy";
// QUNS_RUNNING_D3D_FULL_SCREEN (3) and QUNS_APP (7, a full-screen Store app)
// "fullScreen"; QUNS_PRESENTATION_MODE (4) "presentation"; QUNS_QUIET_TIME
// (6) "quietTime"; anything else "unknown".
const char* UserNotificationStateName(int state);

// The ShowWindow command that makes a top-level window visible before it is
// brought forward: SW_RESTORE when minimized, SW_SHOW when hidden, and -1
// when it is already shown.
int WindowShowCommand(bool iconic, bool visible);

// When a toast click did not bring the window forward, the ShowWindow
// command that at least shows it without activation: SW_SHOWNOACTIVATE
// (restores a minimized window, shows a hidden one), or -1 when it is
// already shown.
int WindowShowInactiveCommand(bool iconic, bool visible);

// The state of the app window for the click event's windowBefore and
// windowAfter: "none" (no window), "hidden", "minimized" or "shown".
const char* WindowStateName(bool exists, bool visible, bool iconic);

// How long a toast click waits for the window to be shown after the
// fallback SW_SHOWNOACTIVATE (when the foreground was refused).
constexpr unsigned kWindowShowInactiveWaitMs = 200;

// Returns the string stored under `key`, or nullptr when the key is missing or
// the value is not a string.
const std::string* GetString(const flutter::EncodableMap& map, const char* key);

// Accepts "xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx" with or without braces and
// with surrounding white space. Returns false for anything else.
bool ParseGuid(const std::string& text, GUID* guid);

// Escapes the five XML special characters and drops the control characters
// that XML 1.0 does not allow (below U+0020, except tab, LF and CR).
std::string XmlEscape(const std::string& text);

// Toast XML for showToast: the "xml" argument as is, or a generic toast built
// from "title", "body" and "arguments" (all XML-escaped).
std::string BuildToastXml(const flutter::EncodableMap& args);

// UTF-16 to UTF-8, as sent to Dart. Unpaired surrogates become U+FFFD; empty
// input gives an empty string.
std::string WideToUtf8(std::wstring_view text);

// UTF-8 (from Dart) to UTF-16. Returns an empty string for empty or invalid
// UTF-8 input.
std::wstring Utf8ToWide(std::string_view text);

// Whether `path` ends in an extension that the Windows App SDK accepts for a
// toast icon: .png, .ico, .jpg or .bmp, in any case.
bool IsSupportedToastIconExtension(std::wstring_view path);

// Checks the arguments of setToastIdentity. Returns an empty string when they
// are valid and stores the icon path, normalised with backslashes, in
// `icon_path`. Otherwise returns why they are not valid:
// - the display name is empty or only white space;
// - the icon path is empty, not valid UTF-8, not absolute (a drive letter or a
//   UNC path), has an unsupported extension or is not an existing file.
std::string ValidateToastIdentity(const std::string& display_name,
                                  const std::string& icon_path_utf8,
                                  std::wstring* icon_path);

// Longest toast tag or group, in UTF-16 code units, that Windows accepts
// (Windows 10 version 1703 and later).
constexpr size_t kMaxToastTagLength = 64;

// Checks a toast tag or group sent from Dart. `value` is nullptr when the key
// is missing, which is valid only when `required` is false (then `out` is left
// unchanged). Returns an empty string when valid and stores the UTF-16 text in
// `out`; otherwise returns why it is not valid: missing, empty, not valid UTF-8
// or longer than kMaxToastTagLength. `name` ("tag" or "group") is used in the
// message.
std::string ValidateToastTag(const std::string* value, const char* name,
                             bool required, std::wstring* out);

// Push payload bytes as sent to Dart (a Uint8List): the bytes unchanged, with
// no encoding assumed. Dart decodes them as UTF-8.
flutter::EncodableValue PayloadToValue(const uint8_t* data, size_t size);

// A toast click as sent to Dart: {"arguments": String, "userInput":
// {String: String}}. With `kind` set, also {"kind": kind}.
using UserInput = std::vector<std::pair<std::wstring, std::wstring>>;
flutter::EncodableMap MakeToastActivation(std::wstring_view arguments,
                                          const UserInput& user_input,
                                          const char* kind = nullptr);

// What started the process: {"kind": "launch" | "push" | "toast" | "unknown"}.
enum class ActivationKind { kLaunch, kPush, kToast };
const char* ActivationKindName(ActivationKind kind);

// {"kind": "launch"}, or any other kind name, without a payload.
flutter::EncodableMap MakeActivation(const char* kind);

// {"kind": "push", "payload": bytes}.
flutter::EncodableMap MakePushActivation(const uint8_t* data, size_t size);

// Whether GetCurrentPackageFullName's result means the process has package
// identity. It answers ERROR_INSUFFICIENT_BUFFER (when asked with no buffer) or
// ERROR_SUCCESS for a packaged or sparse-packaged process and
// APPMODEL_ERROR_NO_PACKAGE (15700) for an unpackaged one. Any other result is
// treated as unpackaged.
bool IsPackagedResult(long result);

// "packaged" (the manifest declares the Windows App Runtime dependency, no
// bootstrapper) or "bootstrapper" (unpackaged, MddBootstrapInitialize2).
const char* RuntimeModeName(bool packaged);

// ---------------------------------------------------------------------------
// Classic toasts (Windows.UI.Notifications).

// Command-line argument that the plugin writes into the toast activator's
// LocalServer32 entry. COM starts the exe with it (and "-Embedding") when the
// user clicks a toast while the app is closed.
constexpr wchar_t kToastActivatedArgument[] = L"-WnsToastActivated";

// Whether `command_line` is that of a process that COM started for a toast
// click. Its arguments (compared without regard to case) include:
// - kToastActivatedArgument, or
// - "----AppNotificationActivated:", the argument of the Windows App SDK's
//   toast activator (plugin 0.3.x and earlier, and MSIX manifests written for
//   them), or
// - "-Embedding" or "/Embedding" (added by COM), unless the process was
//   started by the Windows App SDK push activator
//   ("----WindowsAppRuntimePushServer:").
bool IsToastActivationCommandLine(std::wstring_view command_line);

// Whether AppInstance::GetActivatedEventArgs() may be called. In a process
// started with "----AppNotificationActivated:" the Windows App SDK (1.8) waits
// there for an AppNotificationManager registration that the plugin no longer
// makes, and fail-fasts the process (0xC0000409). The plugin reads toast
// clicks itself, so the call is made only when the process was not started for
// a toast click.
bool CanReadActivatedEventArgs(std::wstring_view command_line);

// LocalServer32 command of the toast activator: "<exe>" -WnsToastActivated,
// with the exe path in double quotes.
std::wstring MakeToastActivatorCommand(std::wstring_view exe_path);

// The key name that the Windows App SDK uses for an unpackaged exe under
// HKCU\Software\Classes\AppUserModelId: the full exe path in lower case with
// every backslash replaced by a dot ("c:.apps.my_app.exe"). Its "NotificationGUID"
// value holds the AppUserModelID that the SDK gives the exe when the process
// has no explicit one.
std::wstring ExePathToAppIdKeyName(std::wstring_view exe_path);

// Default toast display name for an exe: the file name up to its first dot,
// with the first letter in upper case ("my_app.exe" gives "My_app"), as the
// Windows App SDK names an unpackaged app.
std::wstring DefaultToastDisplayName(std::wstring_view exe_path);

// Name-based (version 5, SHA-1) UUID of `name` in `name_space`, per RFC 4122
// section 4.3. `name` is hashed as given (bytes).
GUID MakeNameBasedUuid(const GUID& name_space, std::string_view name);

// The toast activator CLSID for an AppUserModelID: a version 5 UUID of the
// AppUserModelID (in upper case, as UTF-8; AppUserModelIDs ignore case) in a
// fixed namespace of this plugin. The same AppUserModelID always gives the
// same CLSID; different apps get different ones.
GUID ToastActivatorClsid(std::wstring_view app_user_model_id);

// "{XXXXXXXX-XXXX-XXXX-XXXX-XXXXXXXXXXXX}", upper case.
std::wstring GuidToString(const GUID& guid);

// The values the plugin manages under HKCU\Software\Classes, as read from the
// registry. An absent value is std::nullopt.
struct ToastRegistryState {
  // AppUserModelId\<AUMID> values.
  std::optional<std::wstring> display_name;
  std::optional<std::wstring> icon_uri;
  // Whether icon_uri names an existing file.
  bool icon_exists = false;
  std::optional<std::wstring> custom_activator;
  // CLSID\{clsid}\LocalServer32 default value.
  std::optional<std::wstring> local_server;
};

// What the plugin wants registered.
struct ToastRegistryTarget {
  std::wstring display_name;
  // Empty: leave IconUri as it is.
  std::wstring icon_uri;
  std::wstring custom_activator;  // "{CLSID}"
  std::wstring local_server;      // MakeToastActivatorCommand()
  // true for setToastIdentity: replace the name and icon. At start-up (false)
  // an existing name, and an icon that names an existing file, are kept: they
  // come from an earlier setToastIdentity, an installer or an earlier plugin
  // version.
  bool replace_identity = false;
};

enum class ToastRegistryValue {
  kDisplayName,      // AppUserModelId\<AUMID>\DisplayName (REG_EXPAND_SZ)
  kIconUri,          // AppUserModelId\<AUMID>\IconUri (REG_EXPAND_SZ)
  kCustomActivator,  // AppUserModelId\<AUMID>\CustomActivator (REG_SZ)
  kLocalServer,      // CLSID\{clsid}\LocalServer32 default value (REG_SZ)
};

struct ToastRegistryWrite {
  ToastRegistryValue value;
  std::wstring data;
};

// The registry writes that bring `current` to `target`, only for values that
// differ. CustomActivator and LocalServer32 are always enforced, so that a
// CustomActivator left by the Windows App SDK (plugin 0.3.x and earlier)
// is replaced by the plugin's own activator. Those two compare without regard
// to case; the name and icon compare exactly.
std::vector<ToastRegistryWrite> PlanToastRegistryWrites(
    const ToastRegistryState& current, const ToastRegistryTarget& target);

// The ToastActivatorCLSID attribute of an MSIX manifest (the
// desktop:ToastNotificationActivation element), braced and in upper case, or
// an empty string when the manifest has none or it is not a GUID.
std::wstring FindToastActivatorClsid(std::string_view manifest_xml);

// The user input of a toast click (INotificationActivationCallback::Activate)
// as key/value pairs. Entries with a null key are skipped; a null value
// becomes an empty string.
UserInput UserInputFromActivation(const NOTIFICATION_USER_INPUT_DATA* data,
                                  unsigned long count);

// Which API shows and removes toasts. Only the classic WinRT API
// (Windows.UI.Notifications) is implemented; kNone when it cannot be used in
// this process: no AppUserModelID, or registering it failed.
enum class ToastBackend { kNone, kClassic };
const char* ToastBackendName(ToastBackend backend);
ToastBackend SelectToastBackend(bool has_app_user_model_id,
                                bool identity_registered);

// How long getInitialActivation() waits, after the plugin loaded in a process
// started for a toast click, for COM to deliver that click. After that it
// reports a toast start without arguments.
constexpr unsigned kToastColdStartTimeoutMs = 10000;

}  // namespace flutter_wns_push

#endif  // FLUTTER_PLUGIN_FLUTTER_WNS_PUSH_PLUGIN_UTILS_H_
