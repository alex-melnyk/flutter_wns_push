# flutter_wns_push

A general-purpose, standalone Flutter plugin for Windows push notifications (WNS). It works in
**any Flutter Windows app**, packaged (MSIX or sparse package) or unpackaged (a plain `.exe`
from any installer). Open source, MIT license.

It uses the Windows App SDK `Microsoft.Windows.PushNotifications.PushNotificationManager` for the
push channel, and the toast API of Windows itself (`Windows.UI.Notifications`) for local toasts.
**Toasts work on any Windows 10/11 PC, even without the Windows App Runtime** (tested on
Windows 11 and Windows Server 2025); only WNS push needs the runtime.

**Why this package:** it is lightweight, has no dependency on other notification packages, and
works for both MSIX and unpackaged apps with the same Dart API.

## What you need

- Your own **Microsoft Entra app registration** and client secret:
  [setup, section 2](doc/setup.md).
- The **remote ID** for `createChannel`: the Application (client) ID of that registration,
  [setup, section 3](doc/setup.md).
- For **push** only: **Windows App Runtime 1.8** on your users' PCs, or the MSIX framework
  dependency: [setup, section 1](doc/setup.md) and [packaging](doc/packaging.md). Local toasts
  need no runtime.
- Your own **server or backend** that sends the pushes: [server side](doc/server.md).
- For packaged apps, the **manifest entries**: [packaging](doc/packaging.md).

| | |
|---|---|
| Platform | Windows 10 1809+ / Windows 11, x64 and ARM64 |
| Windows App SDK | 1.8 (NuGet `Microsoft.WindowsAppSDK.Foundation` 1.8) |
| Runtime needed on the user's PC | Push: Windows App Runtime 1.8 (unpackaged: install it; packaged: the manifest dependency). Toasts: none |

## Packaged and unpackaged apps

The plugin detects at startup whether the process has package identity and picks the mode.
`getStatus()` reports it (`packaged`, `packageFamilyName`, `runtimeMode`). The Dart API is the
same in both modes.

| | Unpackaged (plain exe) | Packaged (MSIX) | Sparse package (exe + identity) |
|---|---|---|---|
| Windows App Runtime (push only) | Installed separately; the plugin calls the bootstrapper | Manifest framework dependency; no bootstrapper | Manifest framework dependency |
| Toasts without the runtime | Yes | Yes (the manifest still declares the runtime for push) | Yes |
| Package identity | No | Yes | Yes (external location) |
| Raw push while the app runs | Yes | Yes | Yes |
| Raw push starts a closed app | No | Yes (COM activator in the manifest) | Yes (COM activator in the manifest) |
| Toast click starts a closed app | Yes, through the plugin's toast activator (per-user registry) | Yes (activator in the manifest) | Yes (activator in the manifest) |
| Toast name and icon | From the exe; `setToastIdentity` can set them | From the manifest | From the manifest |
| Remote ID | Application (client) ID of the Entra app | Application (client) ID of the Entra app | Application (client) ID of the Entra app |
| Installer | Any (MSI, Inno Setup, zip) | MSIX, App Installer, Store | MSI plus a registration step |
| Extra setup | For push: ship the bootstrapper DLL and the runtime installer | Manifest entries | Manifest entries and the package registration |

Details: [Packaging and manifests](doc/packaging.md).

## Status and limitations

- Tested live on Windows 11 (unpackaged app, Windows App SDK 1.8, plugin 0.2.x) with a real WNS
  sender: runtime bootstrap, channel creation, **raw push delivery** to `onRawMessage`, a
  **toast push** shown as a banner, a toast click while the app runs (`onToastActivated`), a
  toast click that **starts the closed app** (`getInitialActivation`), and the toast name set by
  `setToastIdentity`.
- Tested live on Windows Server 2025 (plugin 0.4.x): local toasts, toast clicks (the app running
  and closed), push with the runtime, and the state with only the runtime's framework package
  (no Singleton package).
- 0.4.0 moved toasts from the Windows App SDK to the classic `Windows.UI.Notifications` API
  with the plugin's own toast activator. See the [changelog](CHANGELOG.md) for what this changes.
- 0.5.0 (background buttons, the window hold at a toast cold start, `getToastSetting`) is
  covered by unit tests and builds; check the [changelog](CHANGELOG.md) for what was tested
  live.
- Not tested: Windows 10, a PC with no Windows App Runtime at all, the packaged (MSIX) and
  sparse package modes, and elevated processes. The packaged mode follows Microsoft's
  documentation and is packed in CI.
- The remote ID for `createChannel` is the Application (client) ID. The Object ID on the app
  registration's Overview page gives 403. See [setup](doc/setup.md).
- In an unpackaged app a raw push reaches the app **only while it runs**. A toast click starts
  a closed app; waking it with a raw push needs package identity
  ([packaging](doc/packaging.md)).

## Documentation

- [Setup](doc/setup.md): requirements, runtime install and shipping, Microsoft Entra app
  registration, the remote ID.
- [Packaging and manifests](doc/packaging.md): MSIX, sparse package, unpackaged, activation.
- [Client integration](doc/client.md): API, renewal, logout, threading.
- [Server side](doc/server.md): token, sending raw and toast pushes, response codes, privacy.
- [Troubleshooting](doc/troubleshooting.md): symptoms, causes, fixes.

## Features

- `isSupported()`: the runtime was found and push is supported in this process (toasts do not
  need it).
- `createChannel(remoteId)`: returns the channel URI and its expiry.
- `onRawMessage`: raw (`wns/raw`) payloads while the app runs.
- `onToastActivated` / `onToastActivatedDetails`: toast clicks (arguments, input fields).
- `setBringToFrontOnToastClick(enabled)`: a toast click brings the running app's window to
  the front (on by default); turn it off when the app decides itself what a click shows.
  Windows can refuse the foreground (Focus Assist, a full-screen app, recent input in another
  app; on Windows Server 2025 banner and Action Center clicks were refused); the window is then
  shown behind the active app, its taskbar button flashes and the click event's `bringToFront`
  is `refused`.
- `WnsToastButton.background(...)`: a toast button that does its work without UI ("Decline",
  "Mark as read"). A press never brings the window forward; it arrives with
  `WnsToastActivation.background == true`. When it starts the closed app, the plugin keeps the
  window hidden, so the app can handle it and exit. See
  [Background buttons](doc/client.md#background-buttons).
- `getToastSetting()`: whether Windows shows the app's toasts (`enabled`,
  `disabledForApplication`, `disabledForUser`, `disabledByGroupPolicy`, `disabledByManifest`)
  and whether it shows banners now (`none`, `busy`, `fullScreen`, `presentation`,
  `quietTime`). Read it on start and on resume. See
  [Toast setting](doc/client.md#toast-setting-and-quiet-state).
- `showToast(...)`: local toast (title/body or full toast XML), with an optional `tag` and
  `group` to replace or remove it later.
- `removeToast(tag:, group:)`, `removeToastGroup(group)`, `removeAllToasts()`: remove this
  app's toasts from the notification center, for example when their content was read or the
  user signs out.
- `setToastIdentity(displayName:, iconPath:)`: optional, unpackaged apps only: the app name and
  icon shown on toasts, instead of the ones Windows takes from the exe. See
  [Client integration](doc/client.md#toast-name-and-icon-unpackaged-apps).
- `showRichToast(WnsToast, tag:, group:)`: a rich toast from typed parts (images, reply box,
  selection box, buttons, progress bar, scenario, audio), no hand-written XML;
  `updateToastProgress(...)` updates its progress bar.
- `scheduleToast(...)`, `cancelScheduledToasts(...)`, `cancelAllScheduledToasts()`,
  `getScheduledToasts()`: toasts shown at a given time, also while the app is closed.
- `setBadgeCount(n)`, `setBadgeGlyph(glyph)`, `clearBadge()`: taskbar badge, packaged apps only
  (Windows shows no badges for unpackaged apps).
- `getToastClickSupport()`: whether toast clicks reach the app, and why not.
- `cleanUpToastRegistrations(dryRun:)`: lists or removes this exe's leftover toast
  registrations (for example an AppUserModelID the app used before).
- `unregister()`: closes the current channel; `createChannel` works again afterwards.
- `getInitialActivation()`: what started the process (launch, toast click, push).
- `getStatus()`: diagnostics (bootstrap HRESULT, registration state, AppUserModelID and whether
  it changed after start-up, last error).

## Quick start

1. For push: install the Windows App Runtime 1.8 and create the Entra app registration
   ([setup](doc/setup.md)). Toasts alone need neither.
2. Add the dependency:

   ```yaml
   dependencies:
     flutter_wns_push: ^0.5.0
   ```

3. Use it:

```dart
import 'package:flutter_wns_push/flutter_wns_push.dart';

// Toasts need no runtime: listen and read the start-up activation always.
FlutterWnsPush.onToastActivated.listen((args) => print('toast: $args'));
final start = await FlutterWnsPush.getInitialActivation();
// If start.kind is WnsActivationKind.toast, a click started the app: use start.toast.

// Only push needs the runtime.
if (await FlutterWnsPush.isSupported()) {
  FlutterWnsPush.onRawMessage.listen((payload) => print('push: $payload'));

  final channel = await FlutterWnsPush.createChannel('<Entra app GUID>');
  // Send channel.uri to your server. Request a new channel on every start:
  // the URI can change and expires after about 30 days (channel.expiresAt).
}
```

Errors come back as `PlatformException`. `createChannel` fails with code `bad_args` (the remote ID
is not a GUID), `unsupported` (push is not available; the message says to restart the app when
the bootstrap failed at start-up) or `channel_failed` (with the HRESULT in `details['hresult']`).
More in [Client integration](doc/client.md).

### Background buttons and the cold start

A `WnsToastButton.background` press that starts the closed app must not show UI. Windows
starts the exe as for any toast click; the plugin keeps the window hidden until the press is
known, and keeps it hidden for a background press. Check the start-up activation **before**
`runApp`, handle it, and exit:

```dart
Future<void> main() async {
  WidgetsFlutterBinding.ensureInitialized();
  final start = await FlutterWnsPush.getInitialActivation();
  if (start.toast?.background == true) {
    await handleInBackground(start.toast!.arguments); // e.g. decline the call
    exit(0); // dart:io; or FlutterWnsPush.showHeldWindow() to show the window after all
  }
  runApp(const MyApp());
}
```

This needs the runner of current Flutter templates (the window is shown on the first frame).
Details and limits: [Background buttons](doc/client.md#background-buttons).

### Toast setting

`getToastSetting()` returns `setting` (`ToastNotifier.Setting`: `enabled`,
`disabledForApplication`, `disabledForUser`, `disabledByGroupPolicy`, `disabledByManifest`,
`unknown`) and `quiet` (`SHQueryUserNotificationState`: `none`, `busy`, `fullScreen`,
`presentation`, `quietTime`, `unknown`). Windows sends no event when they change: call it on
start and on resume. It also works before the app has shown its first toast (Windows has no
per-app entry yet; the plugin then reports `enabled`, or `disabledForUser` /
`disabledByGroupPolicy` when notifications are off for all apps). **`quiet` does not reflect Do
Not Disturb or Focus on Windows 11** (or Windows Server 2025): with Do Not Disturb on it still
reports `none`. Windows has no documented API for that state, and the plugin does not use
undocumented ones. Details: [Toast setting](doc/client.md#toast-setting-and-quiet-state).

## Build machine

- Visual Studio 2022 with "Desktop development with C++" and a Windows 10/11 SDK
  (10.0.19041 or later). The plugin uses that SDK's `cppwinrt.exe`.
- Internet access on the first build: CMake downloads `Microsoft.WindowsAppSDK.Foundation`
  from nuget.org. Offline builds: see [setup](doc/setup.md).

The build copies `Microsoft.WindowsAppRuntime.Bootstrap.dll` next to the app's exe. Ship it with
the app.

## Example app

```powershell
cd example
flutter run -d windows
# or prefill the remote ID:
flutter run -d windows --dart-define=WNS_REMOTE_ID=<guid>
```

The example shows `isSupported` and the bootstrap result, has a field for the remote ID, a
"Create channel" button (the URI can be copied), a "Show local test toast" button, buttons that
show a tagged toast, remove it and remove all toasts, buttons for a rich toast with a reply box,
a progress toast and its updates, a reminder, a toast scheduled in 10 seconds, a "Background
button toast" (Accept brings the app forward, Decline is a background button: with the app
closed it is handled without a window and logged on the next start), a "Toast setting" button
(also read on resume and shown in the status line), the badge, the toast click check and the
stale registration clean-up, and a log of raw messages and toast clicks. It also builds as MSIX (packaged mode): see [packaging](doc/packaging.md).

## Testing

```powershell
# Dart unit tests (method channel, platform interface, models, receive path)
flutter test

# Static analysis
flutter analyze

# Native C++ unit tests (argument validation, toast XML, payload and activation
# mapping, toast identity and registry planning, main-thread dispatcher). Building the example also builds the test runner.
cd example
flutter build windows --debug
.\build\windows\x64\plugins\flutter_wns_push\Debug\flutter_wns_push_test.exe

# Integration test on a real Windows machine
flutter test integration_test -d windows
```

The integration test (`example/integration_test`) calls the real Windows APIs. Its toast
tests run on any PC. Its push tests need Windows App Runtime 1.8 and internet access (WNS issues a channel URI for a dummy
GUID, so no Entra app registration or secret is needed). It shows one local toast. It is
not part of the CI workflow (`.github/workflows/ci.yml`) because the hosted runner may lack
the Windows App Runtime 1.8; the CI runs analyze, the Dart tests, `dart pub publish
--dry-run`, and builds the example and runs the native tests.

## FAQ

**Why not FCM on Windows?** FCM has no delivery path to Windows desktop apps that wakes the
process or shows system toasts. WNS is the push service of Windows, and the Windows App SDK is
its supported client API for desktop apps.

**Do I need MSIX?** No. The plugin works in unpackaged and packaged apps. MSIX (or a sparse package) gives
package identity, which is needed to wake a closed app on a push.

**Can the client secret be in the app?** No. Keep it on your server.

## Waking a closed app

See [Packaging and manifests](doc/packaging.md).

## Releasing

Releases are published to pub.dev by GitHub Actions
([`publish.yml`](https://github.com/alex-melnyk/flutter_wns_push/blob/main/.github/workflows/publish.yml)),
with OIDC and no stored secrets.

One-time setup: publish the first version by hand (`dart pub publish`), then on the package's
Admin page on pub.dev enable automated publishing from GitHub Actions for this repository with
the tag pattern `v{{version}}`.

For each release:

1. Bump `version` in `pubspec.yaml` and add the entry to `CHANGELOG.md`.
2. Commit to `main` and wait for the CI to pass.
3. Tag and push: `git tag vX.Y.Z && git push origin vX.Y.Z`.

The workflow checks that the tag equals `v` plus the pubspec version, then runs
`flutter pub publish --force`. It runs in the `pub.dev` environment, which only accepts tags
that match `v*`.

## License

MIT
