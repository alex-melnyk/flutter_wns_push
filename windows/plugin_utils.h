#ifndef FLUTTER_PLUGIN_FLUTTER_WNS_PUSH_PLUGIN_UTILS_H_
#define FLUTTER_PLUGIN_FLUTTER_WNS_PUSH_PLUGIN_UTILS_H_

#include <windows.h>
#include <objbase.h>

#include <flutter/encodable_value.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Pure helpers of the plugin. They do not touch the Windows App SDK, so they
// can be unit tested without WNS.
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

// Returns the string stored under `key`, or nullptr when the key is missing or
// the value is not a string.
const std::string* GetString(const flutter::EncodableMap& map, const char* key);

// Accepts "xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx" with or without braces and
// with surrounding white space. Returns false for anything else.
bool ParseGuid(const std::string& text, GUID* guid);

// Escapes the five XML special characters.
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

// Whether `command_line` is that of a process that COM started for a toast
// click: it contains "----AppNotificationActivated:", the argument that the
// Windows App SDK writes into the toast activator's LocalServer32 entry and
// looks for in AppNotificationManager (1.8).
bool IsToastActivationCommandLine(std::wstring_view command_line);

// Whether AppInstance::GetActivatedEventArgs() can be called. In a process
// started for a toast click it waits for the click on an event that only a
// successful AppNotificationManager::Register() creates; without one the
// Windows App SDK (1.8) waits on a null handle and fail-fasts the process
// (0xC0000409 in Microsoft.WindowsAppRuntime.dll). So: always for any other
// command line, and for a toast click only when Register() succeeded.
bool CanReadActivatedEventArgs(bool toast_registered,
                               std::wstring_view command_line);

// Whether the process's explicit AppUserModelID (from
// GetCurrentProcessExplicitAppUserModelID, empty when none is set) is the
// same as when the plugin registered for toasts. AppUserModelIDs are compared
// without regard to case.
//
// The Windows App SDK (1.8) reads the AppUserModelID once, when the
// AppNotificationManager is created, and shows every toast under it. A later
// Register() reads it again. If the app (or another plugin) has called
// SetCurrentProcessExplicitAppUserModelID in between, Register() writes the
// name, icon and toast activator under the new ID, while the toasts and their
// clicks stay with the old one.
bool IsSameAppUserModelId(std::wstring_view at_registration,
                          std::wstring_view now);

}  // namespace flutter_wns_push

#endif  // FLUTTER_PLUGIN_FLUTTER_WNS_PUSH_PLUGIN_UTILS_H_
