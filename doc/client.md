# Client integration

## Basic flow

```dart
import 'package:flutter_wns_push/flutter_wns_push.dart';

Future<void> startPush() async {
  // 1. Is the runtime there and is push supported in this process?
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
| `isSupported()` | `true` when the runtime was found and push works in this process. Returns `false` (no exception) on other platforms. |
| `getStatus()` | Diagnostics: bootstrap HRESULT, registration state, last error. Log it when something fails. |
| `createChannel(remoteId)` | Returns `WnsChannel` with `uri` and `expiresAt`. Fails with `PlatformException` code `channel_failed`; the HRESULT is in `details['hresult']`. |
| `onRawMessage` | Stream of raw payloads (decoded as UTF-8; invalid bytes become U+FFFD) while the app runs. |
| `onToastActivated` | Stream of toast click `arguments` strings. |
| `onToastActivatedDetails` | The same with `userInput` (values of input fields). |
| `showToast(...)` | Shows a local toast from `title`, `body` and `arguments`, or from full toast `xml`. Optional `tag` and `group` name it, so it can be replaced or removed later. See [below](#replacing-and-removing-toasts). |
| `removeToast(tag:, group:)` | Removes this app's toasts with `tag` (in `group`, when given) from the notification center. |
| `removeToastGroup(group)` | Removes this app's toasts in `group`. |
| `removeAllToasts()` | Removes all of this app's toasts. |
| `setToastIdentity(displayName:, iconPath:)` | Unpackaged apps only: sets the app name and icon shown on toasts. Returns `true` when applied, `false` in a packaged app (no-op). See [below](#toast-name-and-icon-unpackaged-apps). |
| `getInitialActivation()` | What started the process: `launch`, `push` (with `payload`), `toast` (with `toast`), or `unknown`. |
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
- The remove calls run in the background in Windows; the `Future` completes when Windows has
  removed the toasts.
- Errors come back as `PlatformException`: `bad_args` (empty or too long `tag` or `group`),
  `unsupported` (no Windows App Runtime, or the process runs elevated: Windows does not show or
  remove toasts for an elevated app), `toast_remove_failed` (Windows refused; the HRESULT is in
  `details['hresult']`). The message is also in `getStatus().lastError`.

## Toast name and icon (unpackaged apps)

Every toast shows the name and icon of the app that sent it. A packaged app takes both from its
manifest. An unpackaged app has no manifest, so when the plugin loads, the Windows App SDK takes
them from:

1. a Start menu shortcut to the exe, if Windows finds one (many installers create one), or
2. the exe itself: the name is the exe's file name without `.exe`, with the first letter in
   upper case (`my_app.exe` shows "My_app"), and the icon is the exe's icon resource
   (`windows/runner/resources/app_icon.ico` in a Flutter app).

If that is good enough, do nothing. A nicer exe file name (`BINARY_NAME` in
`windows/CMakeLists.txt`) or an installer shortcut may already give the name you want. The
`FileDescription` and `ProductName` in `Runner.rc` are **not** used for the toast name.

Otherwise call `setToastIdentity` early, on every start, before the app shows a toast or
receives a toast push:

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
- The call replaces the registration that the plugin made at startup (`Unregister()`, then
  `Register(displayName, iconUri)` of the Windows App SDK). Toast clicks keep arriving on
  `onToastActivated`.
- It lasts for this run only: at the next start the plugin registers the default identity
  again, so call it on every start. Toasts already in the notification center keep the name
  they were shown with.
- In a packaged app it does nothing and returns `false`: the name and icon come from the
  manifest (`uap:VisualElements`).
- Errors come back as `PlatformException`: `bad_args` (empty name, relative path, missing
  file, unsupported format), `unsupported` (no Windows App Runtime, or the process runs
  elevated), `toast_identity_failed` (Windows refused; the plugin then registers the default
  identity again, so toasts keep working). The message is also in `getStatus().lastError`, and
  `getStatus().toastDisplayName` shows the name in use (empty for the default).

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

All calls and streams are used from the Dart main isolate. Native callbacks arrive on a
WinRT thread-pool thread; the plugin forwards them to the platform thread before they reach
Dart, so you do not need to do anything. Events that arrive before the first listener is
attached are kept (a small number) and delivered when you listen, so a toast click that
started the app is not lost.
