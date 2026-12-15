# Client integration

## Basic flow

```dart
import 'package:flutter_wns_push/flutter_wns_push.dart';

Future<void> startPush() async {
  // 1. Is the runtime there and is push supported in this process? (Toasts
  //    work without it: showToast does not need this check.)
  if (!await FlutterWnsPush.isSupported()) {
    final status = await FlutterWnsPush.getStatus();
    debugPrint('Push not available: ${status.values}');
    return;
  }

  // 2. Listen before creating the channel, so nothing is missed.
  FlutterWnsPush.onRawMessage.listen((payload) => handlePush(payload));
  FlutterWnsPush.onToastActivated.listen((args) => openFromToast(args));

  // 3. What started the process?
  final start = await FlutterWnsPush.getInitialActivation();
  switch (start.kind) {
    case WnsActivationKind.push:
      handlePush(start.payload!);
    case WnsActivationKind.toast:
      openFromToast(start.toast!.arguments);
    case WnsActivationKind.launch || WnsActivationKind.unknown:
      break;
  }

  // 4. Create the channel and give the URI to your server.
  final channel = await FlutterWnsPush.createChannel('<remote id GUID>');
  await myServer.saveChannel(channel.uri, channel.expiresAt);
}
```

`<remote id GUID>` is the Application (client) ID of your Entra app registration; see [setup](setup.md). The
Object ID on the registration's Overview page gives 403.

## API

| Member | What it does |
|---|---|
| `isSupported()` | `true` when the runtime was found and push works in this process. Returns `false` (no exception) on other platforms. Toasts do not depend on it. |
| `getStatus()` | Diagnostics: bootstrap HRESULT, push registration, `toastBackend` (`classic` or `none`), `appUserModelId`, `toastActivatorClsid`, `toastActivatorRegistered`, last error. Log it when something fails. |
| `createChannel(remoteId)` | Returns `WnsChannel` with `uri` and `expiresAt`. Fails with `PlatformException` code `channel_failed`; the HRESULT is in `details['hresult']`. |
| `onRawMessage` | Stream of raw payloads (decoded as UTF-8; invalid bytes become U+FFFD) while the app runs. |
| `onToastActivated` | Stream of toast click `arguments` strings. |
| `onToastActivatedDetails` | The same with `userInput` (values of input fields). |
| `showToast(...)` | Shows a local toast from `title`, `body` and `arguments`, or from full toast `xml`. Optional `tag` and `group` name it, so it can be replaced or removed later. See [below](#replacing-and-removing-toasts). |
| `removeToast(tag:, group:)` | Removes this app's toasts with `tag` (in `group`, when given) from the notification center. |
| `removeToastGroup(group)` | Removes this app's toasts in `group`. |
| `removeAllToasts()` | Removes all of this app's toasts. |
| `setToastIdentity(displayName:, iconPath:)` | Unpackaged apps only: sets the app name and icon shown on toasts. Returns `true` when applied, `false` in a packaged app (no-op). See [below](#toast-name-and-icon-unpackaged-apps). |
| `getInitialActivation()` | What started the process: `launch`, `push` (with `payload`), `toast` (with `toast`), or `unknown`. After a toast click on a closed app it completes when the click arrives (at most about 10 seconds). |
| `unregister()` | Closes the current channel (WNS stops accepting pushes for its URI). The app stays registered for push, so `createChannel` works again in the same process. |

Errors come back as `PlatformException`. Error events on the streams are delivered as stream
errors; add `onError` or `handleError` to the listeners so that they do not go uncaught.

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
`REGCLS_MULTIPLEUSE`) and revokes it when the plugin is destroyed. A click arrives on a COM
thread and is passed to the Flutter platform thread:

- **The app is running**: `onToastActivated` / `onToastActivatedDetails` get the toast's
  `launch` arguments (or the button's `arguments`) and any input values.
- **The app is closed**: Windows starts the exe with `-WnsToastActivated -Embedding` and then
  delivers the click to the activator. `getInitialActivation()` waits for it (without blocking
  the UI) and returns `WnsActivationKind.toast` with the arguments. If no click arrives within
  10 seconds, it returns `toast` with empty arguments and the reason in `lastError`; a click
  that comes later goes to `onToastActivated`. The runner passes the flag on to Dart's `main`
  arguments; ignore it there.

This holds for local toasts and for toasts sent by a `wns/toast` push.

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
  `getStatus().lastError`, and `getStatus().toastDisplayName` shows the name set in this run.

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
