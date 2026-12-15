# Client integration

## Basic flow

```dart
import 'package:flutter_wns_push/flutter_wns_push.dart';

Future<void> startPush() async {
  // 1. Toast clicks need no runtime, so listen to them always.
  FlutterWnsPush.onToastActivated.listen((args) => openFromToast(args));

  // 2. What started the process? This also works without the runtime.
  final start = await FlutterWnsPush.getInitialActivation();
  switch (start.kind) {
    case WnsActivationKind.push:
      handlePush(start.payload!);
    case WnsActivationKind.toast:
      openFromToast(start.toast!.arguments);
    case WnsActivationKind.launch || WnsActivationKind.unknown:
      break;
  }

  // 3. Only push needs the runtime: is it there and is push supported in
  //    this process? Gate only the channel and the raw stream on it.
  if (!await FlutterWnsPush.isSupported()) {
    final status = await FlutterWnsPush.getStatus();
    debugPrint('Push not available: ${status.values}');
    return;
  }

  // 4. Listen before creating the channel, so nothing is missed.
  FlutterWnsPush.onRawMessage.listen((payload) => handlePush(payload));

  // 5. Create the channel and give the URI to your server.
  final channel = await FlutterWnsPush.createChannel('<remote id GUID>');
  await myServer.saveChannel(channel.uri, channel.expiresAt);
}
```

`<remote id GUID>` is the Application (client) ID of your Entra app registration; see [setup](setup.md). The
Object ID on the registration's Overview page gives 403.

## API

| Member | What it does |
|---|---|
| `isSupported()` | `true` when the runtime was found and push works in this process. Returns `false` (no exception) on other platforms. While the runtime's packages are missing it calls `Register()` again, at most once every 5 seconds, so it turns `true` once the runtime is installed. Toasts do not depend on it. |
| `getStatus()` | Diagnostics: bootstrap HRESULT, push registration, `toastBackend` (`classic` or `none`), `appUserModelId`, `currentAppUserModelId` and `appUserModelIdChanged` (see [below](#when-the-appusermodelid-changes)), `toastActivatorClsid`, `toastActivatorRegistered`, `bringToFrontOnToastClick` and `bringToFrontResult`, last error. Log it when something fails. The other fields are listed [below](#status-fields). |
| `createChannel(remoteId)` | Returns `WnsChannel` with `uri` and `expiresAt`. Fails with `PlatformException` code `bad_args` (`remoteId` is not a GUID), `unsupported` (push is not available in this process; when the bootstrap failed at start-up, the message says to restart the app after installing the runtime) or `channel_failed` (WNS refused; the HRESULT is in `details['hresult']`). |
| `onRawMessage` | Stream of raw payloads (decoded as UTF-8; invalid bytes become U+FFFD) while the app runs. |
| `onToastActivated` | Stream of toast click `arguments` strings. |
| `onToastActivatedDetails` | The same with `userInput` (values of input fields). |
| `setBringToFrontOnToastClick(enabled)` | Whether a toast click brings the running app's window to the front. On by default. See [below](#bringing-the-window-to-the-front). |
| `showToast(...)` | Shows a local toast from `title`, `body` and `arguments`, or from full toast `xml`. Optional `tag` and `group` name it, so it can be replaced or removed later. See [below](#replacing-and-removing-toasts). |
| `removeToast(tag:, group:)` | Removes this app's toasts with `tag` (in `group`, when given) from the notification center. |
| `removeToastGroup(group)` | Removes this app's toasts in `group`. |
| `removeAllToasts()` | Removes all of this app's toasts. |
| `setToastIdentity(displayName:, iconPath:)` | Unpackaged apps only: sets the app name and icon shown on toasts. Returns `true` when applied, `false` in a packaged app (no-op). See [below](#toast-name-and-icon-unpackaged-apps). |
| `showRichToast(toast, tag:, group:)` | Shows a rich toast built from a `WnsToast` (images, inputs, buttons, progress bar, scenario, audio). See [below](#rich-toasts). |
| `updateToastProgress(tag:, group:, progress:)` | Updates the progress bar of a shown rich toast. Returns `false` when the toast is gone. |
| `scheduleToast(...)` | Shows a toast at a given time, also while the app is closed. See [below](#scheduled-toasts). |
| `cancelScheduledToasts(id:, tag:, group:)`, `cancelAllScheduledToasts()` | Cancels pending scheduled toasts; returns how many. |
| `getScheduledToasts()` | This app's pending scheduled toasts (`id`, `tag`, `group`, `deliveryTime`). |
| `setBadgeCount(n)`, `setBadgeGlyph(glyph)`, `clearBadge()` | Taskbar badge. Packaged apps only. See [below](#taskbar-badge). |
| `getToastClickSupport()` | Whether toast clicks reach the running app, and why not. See [below](#checking-that-toast-clicks-work). |
| `cleanUpToastRegistrations(dryRun:)` | Lists or removes this exe's leftover toast registrations. See [below](#cleaning-up-stale-toast-registrations). |
| `getInitialActivation()` | What started the process: `launch`, `push` (with `payload`), `toast` (with `toast`), or `unknown`. After a toast click on a closed app it completes when the click arrives (at most about 10 seconds). `toast.background` is `true` when a background button started the app; see [below](#background-buttons). |
| `showHeldWindow()` | Shows the window that the plugin keeps hidden after a background button started the app, and ends that hold. Returns `false` (no-op) when nothing is held. See [below](#background-buttons). |
| `getToastSetting()` | Whether Windows shows the app's toasts (`setting`) and whether it shows banners now (`quiet`). Read on each call. See [below](#toast-setting-and-quiet-state). |
| `backgroundArgumentsPrefix` | The marker (`__wns_background:`) that makes a press in hand-written toast XML a background one. See [below](#background-buttons). |
| `unregister()` | Closes the current channel (WNS stops accepting pushes for its URI). The app stays registered for push, so `createChannel` works again in the same process. Fails with `unregister_failed` when Windows refuses to close the channel (the message has the HRESULT). |

Errors come back as `PlatformException`. Error events on the streams are delivered as stream
errors; add `onError` or `handleError` to the listeners so that they do not go uncaught.

## Status fields

`getStatus()` returns a `WnsStatus`. `status.values` has every field as a map. These fields are about push:

| Field | Meaning |
|---|---|
| `windowsAppSdk` | The Windows App SDK version the plugin was built with (1.8). It is not the version of the runtime on the PC. |
| `bootstrapResult`, `bootstrapped` | The HRESULT of the bootstrapper call, and whether it succeeded. A packaged app does not call the bootstrapper and reports `0x00000000` and `true`. When `bootstrapped` is `false`, push stays unavailable until the app restarts. |
| `runtimeLoaded` | `true` when the plugin loaded `Microsoft.WindowsAppRuntime.dll` from the framework package after a successful bootstrap. Always `false` in a packaged app, which does not load it itself. |
| `pushSupported` | The runtime reports that push works in this process. |
| `pushRegistered` | The plugin registered for push (`Register()` succeeded). |
| `hasChannel` | `true` while a channel from `createChannel` is open. `unregister()` sets it to `false`. |

These fields are about toasts and the window (0.5.0):

| Field | Meaning |
|---|---|
| `toastSetting` | `WnsStatus.toastSetting`: the same value as `getToastSetting().setting`, read when the status is taken. See [Toast setting](#toast-setting-and-quiet-state). |
| `userNotificationState` | `WnsStatus.userNotificationState`: the same value as `getToastSetting().quiet`. |
| `windowHeld` | `true` while the plugin keeps the window hidden after a toast cold start (see [Background buttons](#background-buttons)). |
| `bringToFrontResult` | Also `skipped` after a background press. |

## Replacing and removing toasts

A toast stays in the notification center until the user dismisses it. An app that shows its
own local toasts often wants to take one back, for example once the user has read its content
in the app, or to clear all of them when the user signs out. Give the toast a `tag`, and
optionally a `group`, when you show it:

```dart
// One toast per conversation: a new message replaces the previous toast.
await FlutterWnsPush.showToast(
  title: 'Anna',
  body: 'See you at 5',
  arguments: 'conversation=42',
  tag: 'conversation-42',
  group: 'messages',
);

// The user opened the conversation in the app.
await FlutterWnsPush.removeToast(tag: 'conversation-42', group: 'messages');

// Remove every toast in a group, or all of this app's toasts (for example on sign-out).
await FlutterWnsPush.removeToastGroup('messages');
await FlutterWnsPush.removeAllToasts();
```

- A new toast with the same `tag` and `group` as one already shown replaces it.
- `removeToast` without `group` removes the toasts with that tag in any group.
- Clicks on a tagged toast arrive as usual: on `onToastActivated` while the app runs, and in
  `getInitialActivation()` when the click started the app.
- `tag` and `group` must not be empty and can be at most 64 characters each (UTF-16 code
  units, that is `String.length` in Dart). Longer values fail with `bad_args` instead of being
  cut, so that a later `removeToast` with the same value still matches.
- The calls only remove this app's own toasts. A call that matches no toast completes
  normally.
- The `Future` completes when Windows has removed the toasts.
- Errors come back as `PlatformException`: `bad_args` (empty or too long `tag` or `group`),
  `unsupported` (`getStatus().toastBackend` is `none`: the app has no toast identity, see
  `lastError`), `toast_remove_failed` (Windows refused; the HRESULT is in
  `details['hresult']`). The message is also in `getStatus().lastError`.

## Toast identity, registry and clicks

Since 0.4.0 the plugin shows and removes toasts with the toast API of Windows itself
(`Windows.UI.Notifications`: `ToastNotificationManager.CreateToastNotifier(aumid)`, the toast
history) and handles clicks with its own COM toast activator. The Windows App SDK
`AppNotificationManager` is no longer used. So toasts work on any Windows 10/11 PC, also when
the Windows App Runtime is not installed; only push needs the runtime.
`getStatus().toastBackend` is `classic` when toasts are available and `none` when not (the
reason is in `lastError`).

### The AppUserModelID

Windows files every toast under an AppUserModelID (AUMID). `getStatus().appUserModelId` shows
the one in use.

- **Packaged app**: the package's AUMID (`<family name>!<app id>`).
- **Unpackaged app that sets its own AUMID**: if the runner calls
  `SetCurrentProcessExplicitAppUserModelID` before the plugins load (in `main.cpp`, before the
  Flutter window is created), the plugin uses that ID.
- **Unpackaged app without one** (the Flutter template): the plugin uses the per-exe ID of the
  Windows App SDK. It is a GUID stored in the `NotificationGUID` value of
  `HKCU\Software\Classes\AppUserModelId\<exe path in lower case, backslashes as dots>`, for
  example `...\AppUserModelId\c:.program files.my app.my_app.exe`. If that value does not exist
  yet (a fresh PC, or no runtime), the plugin creates it the same way the Windows App SDK does
  (a new GUID, `{...}` in upper case, `REG_SZ`), so a later push setup reads the same ID.
  Plugin 0.3.x used the same ID, so toasts shown before an update stay removable.

The plugin never calls `SetCurrentProcessExplicitAppUserModelID` itself. Doing so would change
how the taskbar groups the app's windows and pinned shortcuts. The toasts do not need it: the
plugin passes the AUMID to Windows on every call, and Windows needs only the registry entries
below, no Start menu shortcut.

Why the Windows App SDK's ID: when a **`wns/toast` push** arrives for an unpackaged app, the
Windows App SDK shows it under the AUMID it reads at `createChannel` time: the process's
explicit AUMID if set, otherwise that same `NotificationGUID`. Using the same ID keeps pushed
and local toasts under one name, and their clicks reach the plugin's activator. If the app
changes its explicit AUMID between start-up and `createChannel`, the two split; set it once in
`main.cpp`.

### What the plugin writes (per user, no admin rights)

At every start of an unpackaged app, only values that differ are written:

| Key under `HKCU\Software\Classes` | Value | Written |
|---|---|---|
| `AppUserModelId\<AUMID>` | `DisplayName` | When missing: the exe file name up to the first dot, first letter in upper case (`my_app.exe` gives "My_app"). `setToastIdentity` replaces it. |
| `AppUserModelId\<AUMID>` | `IconUri` | When missing or the file is gone: a PNG of the exe's icon, saved as `%LOCALAPPDATA%\flutter_wns_push\<AUMID>.png`. `setToastIdentity` replaces it. |
| `AppUserModelId\<AUMID>` | `CustomActivator` | Always the plugin's CLSID, replacing any other value (for example the Windows App SDK's activator written by 0.3.x). |
| `CLSID\{clsid}\LocalServer32` | (default) | `"<exe path>" -WnsToastActivated`. |

The CLSID is fixed per app: a name-based (version 5) UUID of the AUMID in upper case, so
re-runs give the same CLSID and different apps do not collide. `getStatus().toastActivatorClsid`
shows it. A packaged app writes nothing: the name, icon and `ToastActivatorCLSID` come from its
manifest ([packaging](packaging.md)).

An uninstaller may delete these keys and the icon file. The plugin writes them again at the
next start.

### Clicks

At load, the plugin registers its activator (`CoRegisterClassObject`, `CLSCTX_LOCAL_SERVER`,
`REGCLS_MULTIPLEUSE | REGCLS_AGILE`) and revokes it when the plugin is destroyed. `REGCLS_AGILE`
lets COM call the activator on its own threads, so a click does not wait for the UI thread. A
click arrives on a COM thread and is passed to the Flutter platform thread:

- **The app is running**: `onToastActivated` / `onToastActivatedDetails` get the toast's
  `launch` arguments (or the button's `arguments`) and any input values.
- **The app is closed**: Windows starts the exe with `-WnsToastActivated -Embedding` and then
  delivers the click to the activator. `getInitialActivation()` waits for it (without blocking
  the UI) and returns `WnsActivationKind.toast` with the arguments. If no click arrives within
  10 seconds, it returns `toast` with empty arguments and the reason in `lastError`; a click
  that comes later goes to `onToastActivated`. The runner passes the flag on to Dart's `main`
  arguments; ignore it there.

This holds for local toasts and for toasts sent by a `wns/toast` push.

### Bringing the window to the front

The notification platform lets the clicked app take the foreground for the activator's
`Activate()` call (`CoAllowSetForegroundWindow` on the COM server). A `show()` or `focus()` from
Dart after `onToastActivated` can come too late: Windows then only flashes the taskbar button.
So, for a click in the running app, the plugin brings the window forward itself, on the COM
thread, inside `Activate()` and before the click is passed to Dart:

1. it takes the top-level window of the Flutter view (`GetAncestor(view, GA_ROOT)`);
2. restores it when minimized, or shows it when hidden (for example in the tray), with
   `ShowWindowAsync`, so that the COM thread never waits for a busy UI thread;
3. waits up to 300 ms until the window is visible and not minimized;
4. calls `SetForegroundWindow` and waits up to 100 ms until the window really is in front (the
   switch is applied on the window's own thread, so it can take a moment);
5. when Windows refused the foreground, still restores and shows the window without activating
   it (`SW_SHOWNOACTIVATE`) and flashes its taskbar button (`FlashWindowEx`) until the user
   switches to it.

These waits run on the COM thread, never on the UI thread.

A click that starts the closed app is not brought forward by the plugin: the app starts in
front, and the runner shows the window. Since 0.5.0 the plugin holds that show back until the
click arrives (usually before the first frame), so that a background press can keep the window
hidden; see [Background buttons](#background-buttons).

This is on by default. Turn it off when the app decides itself what a click shows, for example
when it opens a separate window or only updates state:

```dart
await FlutterWnsPush.setBringToFrontOnToastClick(false);
```

The value applies to this process and is not stored; set it on every start, before the first
click. `getStatus()` reports it as `bringToFrontOnToastClick`, and the outcome of the latest
click as `bringToFrontResult`:

| Value | Meaning |
|---|---|
| `none` | No click yet. |
| `brought` | The window is shown and is the foreground window. |
| `refused` | The window is shown, but Windows did not let it take the foreground (it flashes the taskbar button). `lastError` says so once, with the error of `SetForegroundWindow` and the app that was in front. |
| `notShown` | The window did not become visible and restored within 300 ms. |
| `disabled` | Turned off with `setBringToFrontOnToastClick(false)`. |
| `coldStart` | The click started the app. |
| `noWindow` | No window (headless engine), or it was closed while the click was handled. |
| `skipped` | A background press ([below](#background-buttons)): the window was left as it was. |

Each click event carries the same value, so a log line per click shows what happened:
`WnsToastActivation.bringToFront`, `bringToFrontError` (the HRESULT of a refused
`SetForegroundWindow`, like `0x80070005`, empty otherwise) and `foregroundApp` (exe name of the app that was in
front when the click came).

`windowBefore` and `windowAfter` give the window's state (`shown`, `minimized`, `hidden`,
`none`) when the click came and after it was handled.

Windows can refuse the foreground, for example under Focus Assist, with a full-screen app or
after recent input in another app. On a Windows Server 2025 VM, every click on a toast in the
running app, from the banner and from the Action Center, was refused (`foregroundApp` was
`ShellExperienceHost.exe`); a desktop Windows 10/11 shell may behave differently. The window is
then restored and shown behind the active app, its taskbar button flashes, and the click event
reports `refused`. The plugin does not work around this with input or topmost tricks.

A press on a background button (`WnsToastButton.background`, or hand-written XML marked with
`backgroundArgumentsPrefix`) never brings the window forward, whatever this option says; see
[Background buttons](#background-buttons). The dismiss and snooze buttons do not call the
activator at all.

Sources: [App notifications from UWP to WinUI migration](https://learn.microsoft.com/windows/apps/windows-app-sdk/migrate-to-windows-app-sdk/guides/toast-notifications)
("You must bring your window to the foreground if desired"; its sample restores the window and
calls `SetForegroundWindow`), and the toast activators of
[Chromium](https://chromium.googlesource.com/chromium/src/+/main/chrome/notification_helper/notification_activator.cc)
and [Firefox](https://searchfox.org/firefox-main/source/toolkit/mozapps/notificationserver/NotificationCallback.cpp)
(the notification center grants the activator's process the right to set the foreground
window).

## Background buttons

A toast button that does its work without UI, such as "Decline" on a call or "Mark as read",
is a background button:

```dart
await FlutterWnsPush.showRichToast(
  WnsToast(
    texts: ['Incoming call', 'Anna'],
    buttons: [
      WnsToastButton('Accept', arguments: 'action=accept&call=7'),
      WnsToastButton.background('Decline', arguments: 'action=decline&call=7'),
    ],
  ),
  tag: 'call-7',
);
```

It reports its `arguments` and the input values like any button, but the window is not brought
forward, even with `setBringToFrontOnToastClick(true)`.

**How the plugin tells it apart.** On a desktop app, Windows calls the same toast activator
for `activationType="background"` as for a click, with nothing else to tell them apart. So the
plugin writes a marker in front of the button's arguments in the toast XML:
`arguments="__wns_background:action=decline&call=7"`. The activator removes the marker, skips
the bring-to-front step and reports the press with `WnsToastActivation.background == true` and
`bringToFront == 'skipped'`. The app never sees the marker. Do not start other arguments with
`__wns_background:`.

Toast XML that you write yourself (with `showToast(xml:)`, `scheduleToast(xml:)` or a
`wns/toast` push from your server) can use the same marker, `FlutterWnsPush.backgroundArgumentsPrefix`:

```xml
<action content="Decline" activationType="background"
        arguments="__wns_background:action=decline&amp;call=7"/>
```

Without the marker, such a button is reported as a normal click and brings the window forward.

### The app is running

The press arrives on `onToastActivatedDetails` (and `onToastActivated`) with `background`
set. The window stays as it was: minimized, hidden in the tray or behind other apps.

```dart
FlutterWnsPush.onToastActivatedDetails.listen((press) {
  if (press.background) {
    declineCall(press.arguments); // no UI
  } else {
    openFromToast(press.arguments);
  }
});
```

### The app is closed (cold start)

Windows starts the exe with `-WnsToastActivated -Embedding` for a background button too, as for
any toast click. The app must handle the press without showing its window, and then exit.

The plugin keeps the window hidden for you:

1. When the process was started for a toast click, the plugin holds the window from the
   moment it loads: a show of the top-level window (the runner's `Show()` on the first frame)
   is blocked. It drops `SWP_SHOWWINDOW` from `WM_WINDOWPOSCHANGING` through a top-level
   window procedure delegate, so the window stays hidden and does not take the focus.
2. When the click arrives and it is a normal one (or no click comes within 10 seconds), the
   hold ends and the window is shown as the runner asked. Usually the click arrives before the
   first frame, so nothing changes for the user.
3. When it is a background press, the hold stays. `getInitialActivation()` returns
   `WnsActivationKind.toast` with `toast.background == true` and `bringToFront == 'skipped'`.
   `getStatus().windowHeld` is `true`.

The pattern for the app: check `getInitialActivation()` **before** `runApp`, handle the press,
and exit.

```dart
import 'dart:io';

Future<void> main() async {
  WidgetsFlutterBinding.ensureInitialized();
  final start = await FlutterWnsPush.getInitialActivation();
  final toast = start.toast;
  if (toast != null && toast.background) {
    await declineCall(toast.arguments); // network call, local database, ...
    exit(0);
  }
  runApp(const MyApp());
}
```

- Do not show the window yourself before this check (for example with a window manager
  package's `show()` in `main`): while the plugin holds the window that show is blocked, but a
  show after `runApp` in a background start would show UI the user did not ask for.
- To show the window after all (for example the background action failed and needs the user),
  call `FlutterWnsPush.showHeldWindow()`. It ends the hold and shows the window. A later normal
  toast click in the same process also ends the hold and brings the window forward.
- If the app neither exits nor calls `showHeldWindow()`, it keeps running without a window
  (no taskbar button). Raw pushes and later toast presses still arrive.
- Keep the work short and do not wait for user input: the user is not looking at the app.
- This needs the runner of current Flutter templates, which creates the window hidden and shows
  it on the first frame (`SetNextFrameCallback` in `flutter_window.cpp`). A runner that creates
  the window with `WS_VISIBLE`, or shows it before the plugins are registered, shows it before
  the plugin can hold it. Such a runner can check the command line itself: the process was
  started for a toast click when it contains `-WnsToastActivated` (or `-Embedding`), and
  should then not show the window before Dart calls `showHeldWindow()` or decides otherwise.
- In a packaged app the activator comes from the manifest; the cold start works the same way.

## Toast setting and quiet state

`getToastSetting()` tells whether the user will see the app's toasts:

```dart
final toastSetting = await FlutterWnsPush.getToastSetting();
if (!toastSetting.enabled) {
  showBanner('Notifications are off for this app in Windows Settings.');
}
```

Windows sends no event when these values change, so read them when the app starts and when it
comes back (for example in `AppLifecycleListener(onResume: ...)`), not in a loop.
`getStatus()` reports the same values as `toastSetting` and `userNotificationState`.

`setting` (`WnsToastNotificationSetting`) is `ToastNotifier.Setting` for the app's
AppUserModelID (`Windows.UI.Notifications`):

| Value | Meaning |
|---|---|
| `enabled` | Windows shows the app's toasts. Banners may still be held back; see `quiet`. |
| `disabledForApplication` | The user turned off notifications for this app (Settings > System > Notifications, or "Turn off all notifications" on a toast). Toasts are dropped. |
| `disabledForUser` | The user turned off notifications for all apps. |
| `disabledByGroupPolicy` | An administrator turned off notifications by group policy. |
| `disabledByManifest` | A packaged app's manifest turned off toasts. |
| `unknown` | The setting could not be read; the reason is in `error` (and `lastError`). |

Before the app has shown its first toast, Windows has no per-app entry for it and
`ToastNotifier.Setting` fails with `0x80070490` (element not found). The app's own switch is
then at its default (on), so the plugin reports `enabled`, unless notifications are off for all
apps: `disabledForUser` when `ToastEnabled` is 0 under
`HKCU\Software\Microsoft\Windows\CurrentVersion\PushNotifications` (the switch in Settings >
System > Notifications), and `disabledByGroupPolicy` when the "Turn off toast notifications"
policy is set (`NoToastApplicationNotification` = 1 under
`Software\Policies\Microsoft\Windows\CurrentVersion\PushNotifications`, user or machine).

`quiet` (`WnsQuietState`) is `SHQueryUserNotificationState`, the user's state for the whole
session, not per app:

| Value | `QUNS_*` | Meaning |
|---|---|---|
| `none` | `ACCEPTS_NOTIFICATIONS` | Windows reports no reason to hold notifications back. Also reported with Do Not Disturb on (see below). |
| `busy` | `BUSY`, `NOT_PRESENT` | A full-screen app or presentation settings (`BUSY`), or the user is away: the PC is locked, the screen saver runs or another user session is active (`NOT_PRESENT`). |
| `fullScreen` | `RUNNING_D3D_FULL_SCREEN`, `APP` | A full-screen Direct3D game, or a full-screen Store app. |
| `presentation` | `PRESENTATION_MODE` | Presentation mode is on. |
| `quietTime` | `QUIET_TIME` | Quiet time. Older Windows used it for the first hour after the user first signs in, and some Windows 10 builds for Focus Assist. Windows 11 Do Not Disturb does not report it. |
| `unknown` | other | The state could not be read; the reason is in `error`. |

Limits:

- Neither value says whether one given toast was shown. With `enabled` and `none`, Windows can
  still put a toast into the notification center without a banner, for example when the user
  turned off banners for the app only, or set the app's priority.
- **`quiet` does not reflect Do Not Disturb or Focus on Windows 11** (tested on Windows
  Server 2025: Do Not Disturb on in Settings > System > Notifications, `quiet` was `none`).
  `SHQueryUserNotificationState` does not report it, and Windows has no documented API that
  reads the Do Not Disturb state: `Windows.UI.Shell.FocusSessionManager` reports Focus
  sessions only, and
  [Microsoft notes](https://learn.microsoft.com/windows/apps/windows-app-sdk/applifecycle/focus-session)
  that Do Not Disturb can be on without one. The plugin does not use undocumented APIs (WNF,
  CloudStore) for it. Treat `quiet` as covering full-screen apps, presentation mode and a
  locked PC only. A toast with the `urgent` scenario (Windows 11) can still break through Do
  Not Disturb.
- `quiet` is about the session: it is the same for every app.

## Toast name and icon (unpackaged apps)

Every toast shows the name and icon of the app that sent it. A packaged app takes both from its
manifest. An unpackaged app gets the defaults above. To set your own, call `setToastIdentity`
early, before the app shows a toast:

```dart
import 'dart:io';

Future<void> setToastName() async {
  // An icon shipped as a Flutter asset sits next to the exe, under data\flutter_assets.
  final exeDir = File(Platform.resolvedExecutable).parent.path;
  final icon = '$exeDir\\data\\flutter_assets\\assets\\toast_icon.png';
  await FlutterWnsPush.setToastIdentity(displayName: 'My App', iconPath: icon);
}
```

- `displayName` must not be empty.
- `iconPath` must be the **absolute** path of an existing `.png`, `.ico`, `.jpg` or `.bmp`
  file. Windows reads the file when it shows a toast, so it must stay in place while the app is
  installed: use a file in the app's install folder, not a temporary file. A square PNG (for
  example 256 x 256) gives the sharpest result.
- The call writes `DisplayName` and `IconUri` of the app's AUMID when they differ. The values
  stay in the registry, so they also apply to toasts pushed while the app is closed and after
  the next start. Calling it on every start is cheap and keeps them current.
- No Windows App Runtime is needed, and toast clicks keep arriving on `onToastActivated`.
- Toasts already in the notification center may keep the name they were shown with, and
  Windows may cache the icon for a while.
- In a packaged app it does nothing and returns `false`: the name and icon come from the
  manifest (`uap:VisualElements`).
- Errors come back as `PlatformException`: `bad_args` (empty name, relative path, missing
  file, unsupported format), `unsupported` (no AUMID could be determined),
  `toast_identity_failed` (the registry could not be written). The message is also in
  `getStatus().lastError`. `getStatus().toastDisplayName` and `toastIconUri` show the name and
  icon registered for the app, also after a restart.

## Rich toasts

`showRichToast` takes a `WnsToast` built from typed parts. The plugin turns it into toast XML
and XML-escapes every value, so text from users or the server can go in as is.

```dart
await FlutterWnsPush.showRichToast(
  WnsToast(
    texts: ['Anna', 'See you at 5?'],          // 1 to 3 lines; the first is the title
    arguments: 'conversation=42',              // comes back when the toast is clicked
    attribution: 'via My App',
    appLogo: WnsToastImage(r'C:\Program Files\My App\avatar.png', circle: true),
    inputs: [
      WnsToastTextBox('reply', placeholder: 'Type a reply'),
    ],
    buttons: [
      WnsToastButton('Send', arguments: 'action=reply&conversation=42', inputId: 'reply'),
      WnsToastButton('Open', arguments: 'conversation=42'),
    ],
  ),
  tag: 'conversation-42',
  group: 'messages',
);

FlutterWnsPush.onToastActivatedDetails.listen((click) {
  // click.arguments: 'action=reply&conversation=42'
  // click.userInput: {'reply': 'On my way'}
});
```

| Part | Notes |
|---|---|
| `texts` | 1 to 3 lines. |
| `attribution` | A small line under the texts. |
| `appLogo`, `heroImage`, `inlineImages` (at most 3) | `WnsToastImage(source, alt:, circle:)`. `source` is an absolute file path or a `file:///`, `ms-appx:///`, `ms-appdata:///`, `http(s)://` URI. Windows shows web images only for packaged apps with the internet capability: an unpackaged app should use local files, which must still exist when the toast is shown. |
| `inputs` (at most 5) | `WnsToastTextBox(id, placeholder:, title:, defaultValue:)` and `WnsToastSelectionBox(id, items:, defaultId:, title:)`. `items` is a list of `WnsToastSelection(id, content)`: `id` is what arrives in `userInput`, `content` is the text the user sees. The values arrive in `userInput`, keyed by `id`. |
| `buttons` (at most 5) | `WnsToastButton(content, arguments:, inputId:, image:)` brings the app to the foreground (starting it if needed) and reports its `arguments` and the input values. `inputId` puts the button next to a text box. `WnsToastButton.background(content, arguments:, inputId:, image:)` reports the same, but never brings the window forward; a press that starts the closed app keeps the window hidden ([Background buttons](#background-buttons)). `WnsToastButton.dismiss()` and `WnsToastButton.snooze(selectionId:)` are handled by Windows and report nothing. |
| `progress` | `WnsToastProgress(status:, value:, indeterminate:, title:, valueLabel:)`; needs a `tag`. See below. |
| `scenario` | `reminder`, `alarm` and `incomingCall` stay on screen until the user acts (Windows applies them only when the toast has a button). `urgent` breaks through Do Not Disturb on Windows 11 (the call fails with `unsupported` on older Windows), if the user allows important notifications for the app. |
| `audio` | `WnsToastAudio.silent()`, or `WnsToastAudio('ms-winsoundevent:Notification.Reminder', loop: true)`. Windows plays `ms-winsoundevent:` sounds for every app; other sources may be ignored for an unpackaged app. Looping makes the toast long. |
| `longDuration` | About 25 seconds on screen instead of about 7. |

Invalid content (no text, too many lines, buttons or inputs, a button pointing at an unknown
input, duplicate input ids, a progress value outside 0..1, a relative image path) fails with
`bad_args` and a message that names the field. `showToast(xml:)` still takes full toast XML for
anything the builder does not cover.

### Progress bar

```dart
await FlutterWnsPush.showRichToast(
  WnsToast(
    texts: ['Downloading'],
    progress: WnsToastProgress(status: 'Starting', value: 0, title: 'file.zip', valueLabel: '0 / 4 MB'),
    audio: WnsToastAudio.silent(),
  ),
  tag: 'download-1',
);

// Later, as often as needed:
final stillShown = await FlutterWnsPush.updateToastProgress(
  tag: 'download-1',
  progress: WnsToastProgress(status: 'Downloading', value: 0.5, title: 'file.zip', valueLabel: '2 / 4 MB'),
);
```

- The progress bar is bound to data (`NotificationData`), so updates change it in place, also
  in the notification center, without showing a new banner.
- `updateToastProgress` returns `false` when the toast is no longer there (dismissed or
  removed).
- Pass every field again on each update. `title` and `valueLabel` can be updated only if the
  first toast had them. `value` can switch to `indeterminate: true` and back.

## Scheduled toasts

```dart
await FlutterWnsPush.scheduleToast(
  id: 'meeting-17',                               // 1 to 16 characters
  deliveryTime: DateTime.now().add(const Duration(minutes: 30)),
  toast: WnsToast(texts: ['Meeting', 'Starts in 10 minutes'], arguments: 'meeting=17'),
);

final pending = await FlutterWnsPush.getScheduledToasts();
await FlutterWnsPush.cancelScheduledToasts(id: 'meeting-17');
await FlutterWnsPush.cancelAllScheduledToasts();  // for example on sign-out
```

- Windows keeps the schedule and shows the toast even when the app is closed then. It uses
  `ScheduledToastNotification` under the same AppUserModelID as other toasts, so a click goes
  to the same toast activator: `onToastActivated` while the app runs, `getInitialActivation()`
  when the click starts it.
- `deliveryTime` must be in the future. Windows can show it a little late (it batches
  scheduled toasts), and drops it if the user turned the app's notifications off.
- The content is `toast`, `xml`, or `title`/`body`/`arguments`. A progress bar shows its first
  values and cannot be updated.
- Scheduling again with the `id` of a pending toast replaces it. `tag` and `group` apply once
  the toast is shown, as for `showToast`.
- Pending toasts belong to the AppUserModelID: they survive app restarts, and an app that
  changes its AppUserModelID no longer sees the old ones.

## Taskbar badge

```dart
await FlutterWnsPush.setBadgeCount(3);                    // 99+ above 99; 0 clears
await FlutterWnsPush.setBadgeGlyph(WnsBadgeGlyph.newMessage);
await FlutterWnsPush.clearBadge();
```

`WnsBadgeGlyph` has these values: `none` (clears the badge), `activity`, `alarm`, `alert`, `attention`, `available`, `away`, `busy`, `error`, `newMessage`, `paused`, `playing` and `unavailable`.

Badges need **package identity** (MSIX or a sparse package). Microsoft documents taskbar badges
for packaged apps only, and the Windows App SDK's `BadgeNotificationManager` throws for an
unpackaged app. The plugin uses `BadgeUpdateManager` for packaged apps. In an unpackaged app
the calls fail with `unsupported` instead of seeming to work while no badge appears. A packaged
app's taskbar button shows the badge, also while the app is closed if it is pinned.

## Checking that toast clicks work

```dart
final support = await FlutterWnsPush.getToastClickSupport();
if (!support.ready) {
  log('Toast clicks will not reach the app: ${support.code} ${support.reason}');
}
```

| `code` | Meaning |
|---|---|
| `ok` | Clicks reach this process (and start the exe when it is closed). |
| `elevated` | The app runs as administrator: toast clicks are expected not to work for it (not tested). |
| `notRegistered` | No toast identity (`toastBackend` is `none`); the reason says why. |
| `activatorMissing` | No toast activator: no `CustomActivator` for the current AppUserModelID, or a packaged app's manifest has no `ToastActivatorCLSID`. |
| `activatorNotServed` | Registering the activator in this process failed. |
| `appUserModelIdChanged` | The process AppUserModelID changed after start-up; see below. |
| `activatorMismatch` | Another program or library replaced the `CustomActivator` of the current AppUserModelID. |
| `activatorPathMismatch` | The activator starts another exe (for example an older install path), so a click while the app is closed does not start this one. |

Call it after start-up and log it; it is cheap. It also returns the AppUserModelIDs and CLSIDs
it compared.

## When the AppUserModelID changes

The plugin uses the AppUserModelID that the process has when the plugin loads. If the app, or a
library it uses (for example another notification package), then calls
`SetCurrentProcessExplicitAppUserModelID`:

- local toasts still show under the start-up AppUserModelID and their clicks still work;
- but toasts that Windows shows under the new ID, for example `wns/toast` pushes, show another
  name, and clicks on them do not reach the app: there is no toast activator of this process
  under the new ID, so a click starts another instance or loses its arguments.

The plugin does not fail in that case, but it tells you: `getStatus()` has
`appUserModelIdChanged: true` and `currentAppUserModelId`, `createChannel` puts a warning in
`lastError`, and `getToastClickSupport()` answers `appUserModelIdChanged`. Fix it by setting the
AppUserModelID before the plugin loads (for example in the runner's `main.cpp`), or by not
changing it.

## Cleaning up stale toast registrations

Toast registrations are per-user registry entries (see above). When an app changes its
AppUserModelID between versions, the old `AppUserModelId\<old ID>` key and its activator stay
behind. They do no harm, but a toast still in the notification center under the old ID, or an
old activator, can start the app without its arguments.

```dart
// First see what would be removed.
final found = await FlutterWnsPush.cleanUpToastRegistrations();       // dryRun: true
for (final r in found) log('stale: $r');

// Then remove.
final removed = await FlutterWnsPush.cleanUpToastRegistrations(dryRun: false);
```

What it lists, under `HKCU\Software\Classes` only:

- `AppUserModelId\<id>` keys whose `CustomActivator` names a `CLSID\{...}\LocalServer32`
  command that starts **this exact exe** with the plugin's toast argument (`-WnsToastActivated`)
  or the 0.3.x Windows App SDK one (`----AppNotificationActivated:`);
- `CLSID\{...}` keys with such a command that no `AppUserModelId` key names any more.

What it never touches: keys whose command starts another exe or has other arguments (other
apps, other libraries), the AppUserModelID in use, the one the process would get now, the exe's
default AppUserModelID, the CLSID this process serves, keys with unexpected subkeys, and a CLSID
that a kept AppUserModelID still names. Each entry reports `removed`, or in `error` why it was
kept.

Risks:

- **Several copies of the same exe with different AppUserModelIDs** (for example one per
  profile) look stale to each other. Do not remove while another copy runs with another ID, or
  that copy's toast clicks stop working until it restarts and registers again.
- Toasts already in the notification center under a removed ID can no longer be clicked into
  the app.
- The same exe path is compared, so a reinstall to another folder leaves the old folder's
  registrations alone (they start another exe).

Each entry is a `WnsToastRegistration`: `appUserModelId` (empty for an orphan activator CLSID), `clsid`, `displayName`, `removed` and `error`, and two flags. `legacy` is `true` for an activator that the Windows App SDK wrote for plugin 0.3.x and earlier (a command with `----AppNotificationActivated:`). `removesClsid` is `true` when the `CLSID\{...}` key goes too, because no kept registration names it. `removed` is always `false` in a dry run.

Packaged apps do not use these entries: the call fails with `unsupported`. If `HKCU\Software\Classes` cannot be opened, it fails with `cleanup_failed`. At start-up the
plugin removes, in the background, only 0.3.x Windows App SDK activators of this exe that no
AppUserModelID names any more (0.4.0 replaced them with its own `CustomActivator`).

## Renewal

A channel expires after about 30 days (`channel.expiresAt`). WNS can also give a new URI for the
same app. So:

1. Call `createChannel` on every app start, and send the URI to your server if it differs from
   the one you stored.
2. If the app runs for a long time, check again from a timer (for example once a day), and
   renew when fewer than about 7 days remain.
3. The server deletes a channel when WNS answers 404 or 410, and waits for the app to
   send a new one.

## Logout and account change

Call `unregister()` when the user logs out, and tell your server to delete the stored channel
URI for that user. Otherwise the next user on the PC can see toasts that belong to the first.

`unregister()` closes the current channel: WNS stops accepting pushes for its URI. It does not
undo the process-level push registration that the plugin made at startup, so `onRawMessage`
stays attached and the next sign-in in the same process can call `createChannel` again and
gets a new URI. Send that URI to the server for the new user.

The server must still delete the old URI itself: closing the channel on the PC does not tell
the server, and a push to a closed channel fails with 404 or 410.

Before 0.2.2, `unregister()` also called `PushNotificationManager.Unregister()`, and
`createChannel` after it failed in the same process with `0x800704DA` ("The service is already
registered").

## Threading

All calls and streams are used from the Dart main isolate. Native callbacks (pushes, toast clicks) arrive
on a WinRT thread-pool or COM thread; the plugin forwards them to the platform thread before they reach
Dart, so you do not need to do anything. Events that arrive before the first listener is
attached are kept (a small number) and delivered when you listen, so a toast click that
started the app is not lost.
