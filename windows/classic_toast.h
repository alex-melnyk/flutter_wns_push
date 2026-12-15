#ifndef FLUTTER_PLUGIN_FLUTTER_WNS_PUSH_CLASSIC_TOAST_H_
#define FLUTTER_PLUGIN_FLUTTER_WNS_PUSH_CLASSIC_TOAST_H_

#include <windows.h>
#include <unknwn.h>

#include <functional>
#include <memory>
#include <string>

#include "plugin_utils.h"

// The parts of the classic toast backend that touch Windows: the
// AppUserModelID, the per-user registry entries and the COM toast activator.
// None of them needs the Windows App Runtime.
namespace flutter_wns_push {

// Full path of the process's exe.
std::wstring CurrentExePath();

// The process's explicit AppUserModelID (SetCurrentProcessExplicitAppUserModelID),
// empty when none is set.
std::wstring ProcessExplicitAppUserModelId();

// The AppUserModelID of a packaged process, empty on failure.
std::wstring PackagedAppUserModelId();

// The AppUserModelID under which an unpackaged app shows its toasts:
// - the process's explicit AppUserModelID, if the app set one;
// - otherwise the per-exe ID of the Windows App SDK: the "NotificationGUID"
//   value under HKCU\Software\Classes\AppUserModelId\<exe path with dots>,
//   created (a new random GUID) when missing. The Windows App SDK reads the
//   same value when it routes a wns/toast push of this exe, so pushed and
//   local toasts share one identity, and so did plugin 0.3.x.
// The plugin never sets the process AppUserModelID itself. Returns an empty
// string and sets `error` on failure.
std::wstring ResolveUnpackagedAppUserModelId(const std::wstring& exe_path,
                                             std::string* error);

// Reads the toast values of `app_user_model_id` and the LocalServer32 command
// of `clsid` ("{...}") from HKCU\Software\Classes.
ToastRegistryState ReadToastRegistry(const std::wstring& app_user_model_id,
                                     const std::wstring& clsid);

// Applies `writes` under HKCU\Software\Classes. Returns an empty string on
// success, otherwise what failed.
std::string WriteToastRegistry(const std::wstring& app_user_model_id,
                               const std::wstring& clsid,
                               const std::vector<ToastRegistryWrite>& writes);

// A PNG of the exe's icon in %LOCALAPPDATA%\flutter_wns_push, made once (and
// again when the file is missing). Returns its path, or an empty string when
// the exe has no icon or the file cannot be written.
std::wstring EnsureDefaultToastIcon(const std::wstring& exe_path,
                                    const std::wstring& app_user_model_id);

// ToastActivatorCLSID from the package manifest (AppxManifest.xml) of a
// packaged process, empty when it has none.
std::wstring PackagedToastActivatorClsid();

// The COM class object that Windows calls when the user clicks a toast
// (INotificationActivationCallback). Activate() runs on a COM thread; the
// callback must be thread-safe.
class ToastActivator {
 public:
  using Callback =
      std::function<void(std::wstring arguments, UserInput user_input)>;

  ToastActivator() = default;
  ~ToastActivator();

  ToastActivator(const ToastActivator&) = delete;
  ToastActivator& operator=(const ToastActivator&) = delete;

  // CoRegisterClassObject(clsid, CLSCTX_LOCAL_SERVER, REGCLS_MULTIPLEUSE |
  // REGCLS_AGILE). Returns the HRESULT.
  HRESULT Register(const GUID& clsid, Callback callback);
  void Revoke();
  bool registered() const { return cookie_ != 0; }

 private:
  DWORD cookie_ = 0;
};

}  // namespace flutter_wns_push

#endif  // FLUTTER_PLUGIN_FLUTTER_WNS_PUSH_CLASSIC_TOAST_H_
