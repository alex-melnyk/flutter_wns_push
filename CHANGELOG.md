## 0.5.0

* **New: background toast buttons.** `WnsToastButton.background(content, arguments:, inputId:,
  image:)` writes `activationType="background"`. A press reports its arguments and input values
  like a click, but never brings the window forward, even with
  `setBringToFrontOnToastClick(true)`. Windows calls the same toast activator for background
  and foreground activations, so the plugin marks a background button's arguments with a
  reserved prefix, `__wns_background:` (`FlutterWnsPush.backgroundArgumentsPrefix`), in the
  toast XML and removes it before reporting. Hand-written toast XML (also from a `wns/toast`
  push) can use the same prefix. The press arrives with the new
  `WnsToastActivation.background == true` and `bringToFront == 'skipped'` (a new
  `bringToFrontResult` value).
* **New: a background press that starts the closed app keeps the window hidden.** When the
  process was started for a toast click, the plugin holds the top-level window from the moment
  it loads: it drops `SWP_SHOWWINDOW` from `WM_WINDOWPOSCHANGING` (a top-level window procedure
  delegate), so the runner's `Show()` on the first frame does not show it. A normal click (or
  no click within 10 seconds) ends the hold and shows the window; a background press keeps it.
  `getInitialActivation()` then reports `toast.background == true`: the app handles the press
  and exits. `FlutterWnsPush.showHeldWindow()` shows the window after all, and a later normal
  click also ends the hold. `getStatus()` reports `windowHeld`. This needs the runner of current
  Flutter templates (window shown on the first frame).
* **New: `getToastSetting()`** returns a `WnsToastSetting`: `setting`
  (`WnsToastNotificationSetting`, from `ToastNotifier.Setting`: `enabled`,
  `disabledForApplication`, `disabledForUser`, `disabledByGroupPolicy`, `disabledByManifest`,
  `unknown`), `quiet` (`WnsQuietState`, from `SHQueryUserNotificationState`: `none`, `busy`,
  `fullScreen`, `presentation`, `quietTime`, `unknown`) and `error`. Read on each call; no
  polling, no events. `getStatus()` reports the same values as `toastSetting` and
  `userNotificationState`.
  * Before the app has shown its first toast, `ToastNotifier.Setting` fails with `0x80070490`
    (Windows has no per-app entry yet). The plugin then reports `enabled` (the per-app
    default), or `disabledForUser` when notifications are off for all apps (`ToastEnabled` = 0
    under `HKCU\Software\Microsoft\Windows\CurrentVersion\PushNotifications`) and
    `disabledByGroupPolicy` under the "Turn off toast notifications" policy.
  * **`quiet` does not reflect Do Not Disturb or Focus on Windows 11** (or Windows Server
    2025): with Do Not Disturb on, it reports `none`. Windows has no documented API for the Do
    Not Disturb state (`FocusSessionManager` covers Focus sessions only), and the plugin does
    not use undocumented ones. `quiet` covers full-screen apps, presentation mode and a locked
    PC.
* Example: a "Background button toast" (Accept in the foreground, Decline in the background,
  both logged; a Decline that starts the closed app is handled without a window and logged on
  the next start) and a "Toast setting" button; the setting is also read on resume.
* Tested on a Windows Server 2025 VM (unpackaged): background presses with the app running and
  closed (the closed app started hidden, handled the press and exited, with no window or
  taskbar button), Accept with the app running and closed, and `disabledForApplication` /
  `disabledForUser`.

## 0.4.2

* Docs only; no code change. The docs now match 0.4.1:
  * The basic flow listens to toast clicks and reads `getInitialActivation()` whether or not push is supported. Only `createChannel` and `onRawMessage` need the runtime.
  * The error codes are documented: `bad_args` (the remote ID is not a GUID), `unsupported`, `channel_failed`, `toast_failed`, `badge_failed`, `unregister_failed` and `cleanup_failed`.
  * The docs say which setups were tested live (Windows 11 and Windows Server 2025) and which were not (Windows 10, a PC with no runtime, packaged and sparse modes, elevated processes).
  * The troubleshooting page adds banners over Remote Desktop, scheduled toasts, and `refused` on Windows Server 2025.
  * New "Status fields" section, plus dartdoc for the status and registration members.

## 0.4.1

* **Fix: a toast click in the running app brings its window to the front.** Before, the window
  stayed behind other apps (or minimized) and Windows only flashed its taskbar button: Windows
  lets the clicked app take the foreground for the toast activator's `Activate()` call, and
  `show()`/`focus()` from Dart after `onToastActivated` comes too late. The plugin now, inside
  `Activate()` and before the click is passed to Dart, restores the app's top-level window when
  it is minimized or shows it when hidden (for example in the tray), waits up to 300 ms until it
  is shown, and calls `SetForegroundWindow`. A click that starts the closed app is unchanged (the
  runner shows the window).
* Fix: the bring-to-front result is accurate. `SetForegroundWindow` switches the foreground on
  the window's own thread, so the plugin now waits up to 100 ms (on the COM thread, never the UI
  thread) for the window to be in front before it reports `refused`; before, a window that did
  come to the front could be reported as `refused`. The 300 ms wait for the window to be shown
  now uses a deadline and no longer runs long (`Sleep` rounds up to the timer tick), and a
  window closed during the wait is reported as `noWindow`, not `notShown`.
* Fix: when Windows refuses the foreground, the window is still restored and shown without
  activation (`SW_SHOWNOACTIVATE`) and its taskbar button flashes (`FlashWindowEx`); before, a
  minimized window could stay minimized. Windows can refuse the foreground (Focus Assist, a
  full-screen app, recent input in another app; on Windows Server 2025 banner and Action Center
  clicks were refused); the click then reports `refused`. Each click event also carries
  `windowBefore` and `windowAfter` (`shown`, `minimized`, `hidden`, `none`).
* **New: `setBringToFrontOnToastClick(bool)`** turns that off (it is on by default), for apps
  that decide themselves what a click shows. Per process, not stored. `getStatus()` reports
  `bringToFrontOnToastClick` and `bringToFrontResult` (`none`, `brought`, `refused`,
  `notShown`, `disabled`, `coldStart`, `noWindow`); `brought` means the window really is the
  foreground window afterwards. Each click event also carries it:
  `WnsToastActivation.bringToFront`, `bringToFrontError` (the error of a refused
  `SetForegroundWindow`) and `foregroundApp` (the exe that was in front when the click came).
  When the window is not brought forward, `lastError` says so (once, until a later click
  succeeds). Toasts with `activationType="background"` in hand-written XML also reach the
  activator and cannot be told apart from a normal click; `WnsToast` has no such buttons, and
  dismiss and snooze do not call the activator.
* Fix: when the channel request itself (the `CreateChannelAsync` result) fails with
  `0x80040154`, `createChannel` now fails with `unsupported` and "Windows App Runtime Singleton
  package missing (0x80040154)", as for a failed `Register()`. Push counts as not registered
  again, so the next `isSupported()` or `createChannel` calls `Register()` again. Other channel
  errors are still `channel_failed` and are now also kept in `lastError`.
* Fix: after the Windows App Runtime is installed while the app runs, push works without a
  restart. `createChannel` used to answer `unsupported` at once once `Register()` had failed
  with `0x80040154`; now it calls `Register()` again, and so does `isSupported()` (on the
  platform thread, at most once every 5 seconds). When it succeeds, `pushRegistered` is `true`,
  `pushUnsupportedReason` is empty and `isSupported()` is `true`. When the bootstrapper itself
  failed at start-up (no runtime at all), the app still has to be restarted after installing
  the runtime; the `unsupported` message says so.
* Example: the window opens at 1024x768, the remote ID field has a placeholder GUID, and each
  toast click logs its bring-to-front result and refreshes the status line.

## 0.4.0

Toasts now work on any Windows 10/11 PC, even when the Windows App Runtime is not installed.
WNS push still needs the runtime.

* **Changed: toasts no longer use the Windows App SDK `AppNotificationManager`.** `showToast`,
  `removeToast`, `removeToastGroup` and `removeAllToasts` use the toast API of Windows
  (`Windows.UI.Notifications`: `ToastNotificationManager.CreateToastNotifier(aumid)` and the
  toast history). Toast clicks arrive through the plugin's own COM toast activator
  (`INotificationActivationCallback`), registered when the plugin loads. The Dart API is the
  same.
* **Changed: the plugin writes per-user registry entries** (no admin rights) at every start of
  an unpackaged app, only for values that differ:
  `HKCU\Software\Classes\AppUserModelId\<AUMID>` (`DisplayName` and `IconUri` when missing,
  `CustomActivator` always) and `HKCU\Software\Classes\CLSID\{clsid}\LocalServer32`
  (`"<exe>" -WnsToastActivated`). The default icon is a PNG of the exe's icon in
  `%LOCALAPPDATA%\flutter_wns_push`. `CustomActivator` replaces the Windows App SDK's activator
  that 0.3.x registered for the same AUMID.
* The AUMID is the process's explicit one when the app sets it, otherwise the per-exe ID that
  the Windows App SDK uses (and 0.3.x used): the `NotificationGUID` under
  `HKCU\Software\Classes\AppUserModelId\<exe path with dots>`, created the same way when
  missing. The plugin never sets the process AUMID. Pushed (`wns/toast`) and local toasts share
  the AUMID, and clicks on both reach the activator.
* **Changed: `setToastIdentity`** writes `DisplayName` and `IconUri` for the app's AUMID instead
  of re-registering with the Windows App SDK. It works without the runtime, and the name stays
  registered across runs (also for toasts pushed while the app is closed). It no longer fails
  when the process AUMID changed after start-up.
* **Changed: a toast click that starts the closed app** is delivered by COM shortly after
  start-up. `getInitialActivation()` waits for it, without blocking the platform thread, for at
  most 10 seconds; then it reports `toast` with empty arguments and the reason in
  `getStatus().lastError`. The plugin no longer calls `AppInstance.GetActivatedEventArgs()` in a
  process started for a toast click (`-WnsToastActivated`, `----AppNotificationActivated:` or
  `-Embedding`), so the 0.3.0 crash (`0xC0000409`) cannot happen.
* New in `getStatus()`: `toastBackend` (`classic` or `none`), `appUserModelId`,
  `toastActivatorClsid` and `toastActivatorRegistered`. `toastRegistered` now means that the
  classic toast backend is ready.
* Packaged apps: the plugin registers the activator for the manifest's `ToastActivatorCLSID`.
  Manifests written for 0.3.x keep working; the example manifest now uses the
  `-WnsToastActivated` argument.
* Push without the runtime: `isSupported()` is `false`, `createChannel` fails with
  `unsupported`, and the reason is in `getStatus().lastError`; toasts keep working.
* Fix: with only the Windows App Runtime framework package installed (Main, Singleton and DDLM
  missing; on some PCs the framework cannot be removed because the App Installer depends on
  it), `isSupported()` returned `true` and `createChannel` failed with `channel_failed`
  `0x80040154`. When `PushNotificationManager.Register()` fails with `0x80040154`
  (REGDB_E_CLASSNOTREG), at start-up or in the retry inside `createChannel`, push is now
  unsupported: `isSupported()` is `false`, `createChannel` fails with `unsupported`, and
  `getStatus().pushUnsupportedReason` and `lastError` say "Windows App Runtime Singleton package
  missing (0x80040154)". Other `Register()` errors stay transient and `createChannel` retries
  them.
* `getStatus().toastDisplayName` now reports the display name registered for the app's
  AppUserModelID from start-up on (also one set by `setToastIdentity` in an earlier run), and
  the new `toastIconUri` reports the registered icon file.
  `AppNotificationManager.Register()` is no longer called anywhere, so setting up push cannot
  replace the toast activator.
* **New: rich toasts from Dart, no hand-written XML.** `showRichToast(WnsToast, tag:, group:)`
  takes text lines, an attribution line, an app logo (optionally round), a hero image, inline
  images, text boxes (inline reply), selection boxes, buttons (foreground with arguments, and
  system dismiss and snooze), a progress bar, a scenario (`reminder`, `alarm`, `incomingCall`,
  `urgent` on Windows 11) and audio (silent, a system sound, looping). The plugin builds the
  toast XML and XML-escapes every value; invalid content fails with `bad_args`. Clicks, button
  arguments and input values arrive as before on `onToastActivatedDetails` and in
  `getInitialActivation()`. `showToast(xml:)` and `showToast(title:, body:)` work as before.
* **New: `updateToastProgress(tag:, group:, progress:)`** updates the progress bar of a shown
  toast (`NotificationData`, `ToastNotifier.Update`); it returns `false` when the toast is gone.
* **New: scheduled toasts.** `scheduleToast(id:, deliveryTime:, toast: / xml: / title:, ...)`,
  `cancelScheduledToasts(id:, tag:, group:)`, `cancelAllScheduledToasts()` and
  `getScheduledToasts()` (`ScheduledToastNotification`). They use the same AUMID as other
  toasts, so a click reaches the toast activator and starts the app if it is closed.
* **New: taskbar badges** for packaged apps: `setBadgeCount`, `setBadgeGlyph` (`WnsBadgeGlyph`)
  and `clearBadge` (`BadgeUpdateManager`). In an unpackaged app they fail with `unsupported`:
  Windows shows badges only for apps with package identity.
* **New: `getToastClickSupport()`** says whether toast clicks reach the running app
  (`ready`), and if not why, as a `code` (`elevated`, `notRegistered`, `activatorNotServed`,
  `appUserModelIdChanged`, `activatorMissing`, `activatorMismatch`, `activatorPathMismatch`)
  and a `reason` to log.
* **New: `cleanUpToastRegistrations(dryRun:)`** lists, and with `dryRun: false` removes, this
  exe's leftover per-user toast registrations: `AppUserModelId` keys whose activator starts this
  exe but that the app no longer uses (for example an older AUMID), and activator CLSIDs of this
  exe that no AUMID names. It never touches other programs' keys or the AUMID in use. At start-up
  the plugin also removes, in the background, the 0.3.x Windows App SDK activators of this exe
  (`----AppNotificationActivated:`) that no AUMID names any more.
* **New: a warning when the process AUMID changes after start-up.** `createChannel` still
  creates the channel but puts a warning in `getStatus().lastError`, and `getStatus()` reports
  `currentAppUserModelId` and `appUserModelIdChanged`. Toasts that Windows shows under the new
  AUMID (for example pushed toasts) have another name, and their clicks do not reach the app.
* Toast text: control characters that XML does not allow are dropped instead of making the
  toast fail.
* Example app: buttons for all of the above.
* Docs: toast identity, registry and clicks ([client](doc/client.md)), what needs the runtime
  and why a self-contained Windows App SDK cannot do push in an unpackaged app
  ([setup](doc/setup.md)), new troubleshooting entries.
* Integration test: the toast tests run without the runtime and check the registry and the
  toast history; the push tests check `unsupported` when the runtime is missing.

## 0.3.1

* Fix: an unpackaged app crashed at once (`0xC0000409` in `Microsoft.WindowsAppRuntime.dll`)
  when a toast click started it while toast registration failed. When
  `AppNotificationManager.Register()` fails, the Windows App SDK never creates the event that
  `AppInstance.GetActivatedEventArgs()` waits on in a process started for a toast click, and
  it fail-fasts. The plugin now skips that call in this case: the app starts,
  `getInitialActivation()` reports a toast start with empty arguments, and the reason is in
  `getStatus().lastError`.
* Fix: `setToastIdentity` no longer re-registers when the process AppUserModelID was changed
  after the plugin loaded (`SetCurrentProcessExplicitAppUserModelID`, for example by another
  notification plugin). The registration then went to the new ID while the toasts stayed
  under the old one: the toasts kept the old name, and clicks on them no longer reached the
  running app. The call now fails with `toast_identity_failed` and leaves the start-up
  registration in place.
* Fix: in an elevated process the plugin no longer reports toasts as registered
  (`toastRegistered`). `Register()` does nothing there.
* Troubleshooting: `0x80040154` ("Class not registered") from `createChannel` and from toast
  registration means that the Windows App Runtime's Singleton package is missing. Install the
  runtime with its redistributable installer.

## 0.3.0

* New: `showToast` takes an optional `tag` and `group`
  (`AppNotification.Tag` / `Group`). A new toast with the same tag and group replaces the one
  shown. Each must not be empty and can be at most 64 UTF-16 code units; otherwise the call
  fails with `bad_args`. Calls without them work as before.
* New: `removeToast(tag:, group:)`, `removeToastGroup(group)` and `removeAllToasts()` remove
  this app's toasts from the notification center (`AppNotificationManager.RemoveByTagAsync`,
  `RemoveByTagAndGroupAsync`, `RemoveByGroupAsync`, `RemoveAllAsync`), for example once the
  user has read the content in the app, or on sign-out. They fail with `bad_args`,
  `unsupported` (no runtime, or an elevated process) or `toast_remove_failed` (HRESULT in
  `details['hresult']`); the error is also kept in `getStatus().lastError`. The platform
  thread is not blocked while Windows removes the toasts.
* Example app: buttons that show a tagged toast, remove it and remove all toasts.

## 0.2.2

* Fix: `createChannel` after `unregister()` in the same process failed with `0x800704DA`
  ("The service is already registered"). `unregister()` now only closes the channel and keeps
  the push registration made at startup, so the raw push handler stays attached and
  `createChannel` works again (for example after sign-out and the next sign-in). If
  `Register()` still reports "already registered", `createChannel` goes on with the existing
  registration. The server must still delete the old channel URI.

## 0.2.1

* Docs: toast pushes, toast clicks (app running and app closed) and `setToastIdentity` are
  now verified live on Windows 11 (unpackaged app, console session).
* Troubleshooting: `createChannel` failing with `0x8007139F` right after the PC starts or
  wakes, and hanging until a fresh sign-in when the Windows App Runtime was installed after
  the user signed in.

## 0.2.0

* New: `FlutterWnsPush.setToastIdentity(displayName:, iconPath:)` sets the app name and icon
  shown on toasts in an unpackaged app. By default the Windows App SDK takes them from the exe
  (its file name and icon) or from a Start menu shortcut. The call re-registers with
  `AppNotificationManager.Register(displayName, iconUri)`; toast clicks keep working. Call it
  on every start, before the first toast. It returns `false` and does nothing in a packaged
  app, where the manifest sets the name and icon. The icon must be an absolute path to an
  existing `.png`, `.ico`, `.jpg` or `.bmp` file. Optional: without the call nothing changes.
* `getStatus()` reports `toastDisplayName` (empty while the default identity is used).
* Example app: a "Set toast name and icon" button.
* Not verified live yet: the toast banner with the new name and icon.

## 0.1.1

* Fix: the docs and `tool/send-wns.ps1` used the wrong token scope. Use
  `https://wns.windows.com/.default`. `AADSTS500011` means the wrong scope.
* Fix: the remote ID for `createChannel` is the Application (client) ID. The Object ID on the
  app registration's Overview page gives 403.
* No mapping request to Microsoft is needed when the same Entra app requests the channel and
  sends the push. The request instructions are removed.
* Raw push delivery is verified live, end to end, in unpackaged mode.
* Troubleshooting: a toast push that WNS accepts but that shows no banner (Remote Desktop,
  Do Not Disturb).

## 0.1.0

* First release.
* Windows push notifications (WNS) through the Windows App SDK 1.8
  `PushNotificationManager`, for any Flutter Windows app: unpackaged (bootstrapper API) and
  packaged (MSIX or sparse package, framework dependency and COM activators in the manifest).
  The plugin detects package identity at startup; `getStatus()` reports `packaged`,
  `packageFamilyName` and `runtimeMode`.
* `isSupported`, `createChannel`, `unregister`, `getInitialActivation`,
  `showToast`, `onRawMessage`, `onToastActivated`, `getStatus`.
* Local toasts and toast clicks through `AppNotificationManager`.
* Example app with an MSIX packaging script and manifest.
* Dart and native (gtest) unit tests, a Windows CI workflow, a test sender script and
  setup, packaging, client, server and troubleshooting documentation.
* Known limitations: delivery from a real WNS sender is not verified end to end yet, in either
  mode; the correct remote ID (Entra Object ID or client ID) is not verified with this package;
  in an unpackaged app a raw push reaches the app only while it runs (waking a closed app needs
  package identity); the packaged manifests follow Microsoft's documentation but are not
  verified with a real push.
