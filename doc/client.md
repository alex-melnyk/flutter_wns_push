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
| `showToast(...)` | Shows a local toast from `title`, `body` and `arguments`, or from full toast `xml`. |
| `getInitialActivation()` | What started the process: `launch`, `push` (with `payload`), `toast` (with `toast`), or `unknown`. |
| `unregister()` | Closes the channel and unregisters the process. |

Errors come back as `PlatformException`. Error events on the streams are delivered as stream
errors; add `onError` or `handleError` to the listeners so that they do not go uncaught.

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

## Threading

All calls and streams are used from the Dart main isolate. Native callbacks arrive on a
WinRT thread-pool thread; the plugin forwards them to the platform thread before they reach
Dart, so you do not need to do anything. Events that arrive before the first listener is
attached are kept (a small number) and delivered when you listen, so a toast click that
started the app is not lost.
