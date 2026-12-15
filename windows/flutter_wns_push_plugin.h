#ifndef FLUTTER_PLUGIN_FLUTTER_WNS_PUSH_PLUGIN_H_
#define FLUTTER_PLUGIN_FLUTTER_WNS_PUSH_PLUGIN_H_

#include <flutter/encodable_value.h>
#include <flutter/event_channel.h>
#include <flutter/method_channel.h>
#include <flutter/plugin_registrar_windows.h>

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "main_thread_dispatcher.h"
#include "plugin_utils.h"

namespace flutter_wns_push {

// Forwards events of one kind to a Dart EventChannel. Events that arrive
// before Dart listens are kept and sent once a listener attaches, so a toast
// click that started the app is not lost. Used on the platform thread only.
class EventForwarder {
 public:
  void Attach(std::unique_ptr<flutter::EventSink<flutter::EncodableValue>> sink);
  void Detach();
  void Send(flutter::EncodableValue event);

 private:
  static constexpr size_t kMaxPending = 64;
  std::unique_ptr<flutter::EventSink<flutter::EncodableValue>> sink_;
  std::vector<flutter::EncodableValue> pending_;
};

class FlutterWnsPushPlugin : public flutter::Plugin {
 public:
  static void RegisterWithRegistrar(flutter::PluginRegistrarWindows* registrar);

  FlutterWnsPushPlugin();
  virtual ~FlutterWnsPushPlugin();

  FlutterWnsPushPlugin(const FlutterWnsPushPlugin&) = delete;
  FlutterWnsPushPlugin& operator=(const FlutterWnsPushPlugin&) = delete;

  void HandleMethodCall(
      const flutter::MethodCall<flutter::EncodableValue>& method_call,
      std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>> result);

  // Top-level window procedure delegate. While the window is held (a toast
  // cold start until the click is known, and after a background one), it
  // drops SWP_SHOWWINDOW from WM_WINDOWPOSCHANGING so that the runner's
  // Show() leaves the window hidden. Never handles a message itself.
  std::optional<LRESULT> OnTopLevelWindowMessage(HWND hwnd, UINT message,
                                                 WPARAM wparam, LPARAM lparam);

 private:
  struct Impl;

  // Ends the window hold and, if a show was blocked during it, shows the
  // window. Returns whether a hold was in effect. On the platform thread.
  bool ReleaseWindowHold();
  // getToastSetting: {"setting", "quiet", "error"}.
  flutter::EncodableMap ToastSettingMap() const;

  void Initialize();
  // Toast identity (AppUserModelID, registry) and the COM toast activator.
  void InitializeToasts();
  // Windows App Runtime bootstrap and push registration.
  void InitializePush();
  // What started the process when it was not a toast click: launch or push.
  flutter::EncodableMap ReadPushActivation();
  // A toast click, on the platform thread.
  // `bring_to_front` (bringToFront, bringToFrontError, foregroundApp) is
  // added to the click event.
  void OnToastActivated(const std::wstring& arguments,
                        const UserInput& user_input,
                        const flutter::EncodableMap& bring_to_front);
  // Puts a refused SetForegroundWindow of a toast click into lastError, once
  // until a later click succeeds. On the platform thread.
  void NoteBringToFront(BringToFrontResult outcome, unsigned long error,
                        const std::string& foreground_app);
  // Sets the initial activation and answers waiting getInitialActivation
  // calls. Only the first call has an effect.
  void ResolveInitialActivation(flutter::EncodableMap activation);
  // Records a failed push Register() or channel request. Returns true (and
  // makes push unsupported) when the runtime's packages are missing.
  bool NotePushRegisterFailure(const std::string& where, HRESULT hr,
                               const std::string& error_text);
  // Attaches PushReceived (once) and calls Register() when push is not
  // registered yet, for example after the Windows App Runtime was installed
  // while the app ran. A success clears the "unsupported" state. Throws
  // winrt::hresult_error on failure. Needs a bootstrapped runtime.
  void EnsurePushRegistered();
  // Replies "unsupported" and returns false when no toast backend is usable.
  bool ToastsAvailable(
      std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>>& result);
  void CreateChannel(
      const std::string& remote_id,
      std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>> result);
  void ShowToast(
      const flutter::EncodableMap& args,
      std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>> result);
  void SetToastIdentity(
      const flutter::EncodableMap& args,
      std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>> result);
  // removeToast, removeToastGroup and removeAllToasts.
  void RemoveToasts(
      const std::string& method, const flutter::EncodableMap& args,
      std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>> result);
  void UpdateToastProgress(
      const flutter::EncodableMap& args,
      std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>> result);
  // setBadge and clearBadge.
  void Badge(
      const std::string& method, const flutter::EncodableMap& args,
      std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>> result);
  // scheduleToast, cancelScheduledToasts and getScheduledToasts.
  void ScheduledToasts(
      const std::string& method, const flutter::EncodableMap& args,
      std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>> result);
  void CleanUpToastRegistrations(
      const flutter::EncodableMap& args,
      std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>> result);
  flutter::EncodableMap ToastClickSupportMap() const;
  // Removes this exe's toast activators left by plugin 0.3.x (Windows App
  // SDK) that no AppUserModelID names any more.
  void RemoveOrphanLegacyActivators();
  flutter::EncodableMap Status() const;

  std::unique_ptr<flutter::MethodChannel<flutter::EncodableValue>>
      method_channel_;
  std::unique_ptr<flutter::EventChannel<flutter::EncodableValue>> raw_channel_;
  std::unique_ptr<flutter::EventChannel<flutter::EncodableValue>>
      toast_channel_;
  std::shared_ptr<MainThreadDispatcher> dispatcher_;
  std::unique_ptr<Impl> impl_;
  EventForwarder raw_events_;
  EventForwarder toast_events_;
};

}  // namespace flutter_wns_push

#endif  // FLUTTER_PLUGIN_FLUTTER_WNS_PUSH_PLUGIN_H_
