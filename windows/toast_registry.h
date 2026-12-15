#ifndef FLUTTER_PLUGIN_FLUTTER_WNS_PUSH_TOAST_REGISTRY_H_
#define FLUTTER_PLUGIN_FLUTTER_WNS_PUSH_TOAST_REGISTRY_H_

#include <windows.h>

#include <string>
#include <string_view>
#include <vector>

// Checks and clean-up of the per-user toast registrations of an unpackaged
// app, and the "will a toast click reach this process" evaluation.
//
// Under HKCU\Software\Classes a toast identity is:
//   AppUserModelId\<AUMID>         DisplayName, IconUri, CustomActivator={CLSID}
//   CLSID\{CLSID}\LocalServer32    (default) = "<exe path>" <argument>
// Windows shows a toast under the AUMID and, on a click, activates the CLSID
// named by that AUMID's CustomActivator: the running process when it serves
// the CLSID (CoRegisterClassObject), otherwise a new process started from
// LocalServer32.
//
// The plugin writes the argument -WnsToastActivated (kToastActivatedArgument).
// Plugin 0.3.x let the Windows App SDK register the toasts; its activators
// have the argument ----AppNotificationActivated: (kLegacyToastActivatedArgument).
//
// The functions below take `classes`, an open key that stands for
// HKCU\Software\Classes, so that tests can use a scratch key instead.
namespace flutter_wns_push {

// The argument of the Windows App SDK's toast activator (plugin 0.3.x).
constexpr wchar_t kLegacyToastActivatedArgument[] =
    L"----AppNotificationActivated:";

// A LocalServer32 command line split into the exe path and the rest:
// `"C:\a b\app.exe" -x` gives {L"C:\a b\app.exe", L"-x"}; without quotes the
// path ends at the first space. Surrounding white space is trimmed.
struct LocalServerCommand {
  std::wstring path;
  std::wstring arguments;
};
LocalServerCommand ParseLocalServerCommand(std::wstring_view command);

// Whether two exe paths name the same file: compared without regard to case,
// after normalising slashes and "." / ".." parts. Empty paths never match.
bool IsSameExePath(std::wstring_view a, std::wstring_view b);

// Whose toast activator a LocalServer32 command is, for `exe_path`.
enum class ActivatorCommandKind {
  kOther,   // another exe, or other arguments
  kPlugin,  // "<exe_path>" -WnsToastActivated
  kLegacy,  // "<exe_path>" ----AppNotificationActivated: (Windows App SDK)
};
ActivatorCommandKind ClassifyActivatorCommand(std::wstring_view command,
                                              std::wstring_view exe_path);

// Whether two CLSID strings are the same GUID, without regard to case and
// braces. Empty strings never match.
bool IsSameClsid(std::wstring_view a, std::wstring_view b);

// Whether two AppUserModelIDs are the same, without regard to case. Two empty
// IDs are the same.
bool IsSameAppId(std::wstring_view a, std::wstring_view b);

// --- Registry reads ----------------------------------------------------------

// A REG_SZ / REG_EXPAND_SZ value (not expanded), or empty when missing.
std::wstring ReadRegistryString(HKEY root, const std::wstring& subkey,
                                const wchar_t* value_name);

// The NotificationGUID stored for `exe_path` (see ExePathToAppIdKeyName),
// read only: the AUMID of the exe's toasts when the process sets no explicit
// AppUserModelID. Empty when none.
std::wstring ReadDefaultToastAppId(HKEY classes, std::wstring_view exe_path);

// CustomActivator of AppUserModelId\<app_id>, or empty.
std::wstring ReadToastActivatorClsid(HKEY classes, const std::wstring& app_id);

// (default) of CLSID\<clsid>\LocalServer32, or empty.
std::wstring ReadLocalServerCommandOf(HKEY classes, const std::wstring& clsid);

// --- Stale registrations -----------------------------------------------------

// A toast registration of this exe that the process does not use: an
// AppUserModelId key with its activator, or (app_id empty) an activator CLSID
// that no AppUserModelId key names any more.
struct ToastRegistration {
  std::wstring app_id;
  std::wstring clsid;
  std::wstring display_name;
  // Whether the activator was written by the Windows App SDK (plugin 0.3.x).
  bool legacy = false;
  // Whether CLSID\<clsid> is removed too: only when no kept or other
  // AppUserModelId key names that CLSID and it is not the served one.
  bool remove_clsid = false;
  bool removed = false;
  std::string error;
};

// Lists, under `classes`:
// 1. AppUserModelId\<id> keys whose CustomActivator's LocalServer32 is a
//    toast activator command of `exe_path` (plugin or legacy), except the ids
//    in `keep_app_ids` (without regard to case) and keys that name
//    `served_clsid`;
// 2. when `include_orphans` is set, CLSID\<clsid> keys whose LocalServer32 is
//    a toast activator command of `exe_path`, that no AppUserModelId key
//    names, and that are not `served_clsid`. With `legacy_orphans_only`, only
//    those with the legacy command.
// Keys of other exes and keys with any other command are never listed.
std::vector<ToastRegistration> FindStaleToastRegistrations(
    HKEY classes, std::wstring_view exe_path,
    const std::vector<std::wstring>& keep_app_ids,
    std::wstring_view served_clsid, bool include_orphans,
    bool legacy_orphans_only = false);

// Removes one registration found by FindStaleToastRegistrations: the
// AppUserModelId\<id> key (only if it has no subkeys), then, when
// `remove_clsid` is set and its LocalServer32 still is a toast activator
// command of `exe_path`, CLSID\<clsid>\LocalServer32 and CLSID\<clsid> (only
// if it has no other subkeys). Sets `removed` or `error`.
void RemoveToastRegistration(HKEY classes, std::wstring_view exe_path,
                             ToastRegistration* registration);

// --- Toast click readiness ---------------------------------------------------

struct ToastClickInputs {
  bool packaged = false;
  // The process runs elevated: Windows does not connect a toast click to it.
  bool elevated = false;
  // A toast identity is registered (toastBackend is not none).
  bool identity_registered = false;
  // CoRegisterClassObject of the toast activator succeeded.
  bool activator_served = false;
  // Why the identity or activator registration failed, when it did.
  std::string error;
  // The toast AUMID used since start-up, and the one the process would get
  // now (it differs once the app changes its explicit AppUserModelID).
  std::wstring app_id_at_load;
  std::wstring app_id_now;
  // The CLSID this process serves.
  std::wstring served_clsid;
  // Unpackaged: CustomActivator of app_id_now and its LocalServer32 command.
  std::wstring registry_clsid;
  std::wstring local_server_command;
  std::wstring exe_path;
};

struct ToastClickSupport {
  bool ready = false;
  // ok, elevated, notRegistered, activatorNotServed, appUserModelIdChanged,
  // activatorMissing, activatorMismatch, activatorPathMismatch.
  std::string code;
  std::string reason;
};

// Whether a click on this app's toasts reaches this process, and if not, why.
ToastClickSupport EvaluateToastClickSupport(const ToastClickInputs& inputs);

}  // namespace flutter_wns_push

#endif  // FLUTTER_PLUGIN_FLUTTER_WNS_PUSH_TOAST_REGISTRY_H_
