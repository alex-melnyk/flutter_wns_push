# flutter_wns_push

Windows push notifications (WNS) for Flutter desktop apps.

The plugin uses the Windows App SDK `Microsoft.Windows.PushNotifications.PushNotificationManager`
for the push channel and `Microsoft.Windows.AppNotifications.AppNotificationManager` for toasts.
It works in a plain, **unpackaged** Win32 app (an `.exe` installed by any installer, no MSIX):
it loads the Windows App Runtime through the bootstrapper API at startup.

It has no dependency on other notification plugins.

| | |
|---|---|
| Platform | Windows 10 1809+ / Windows 11, x64 and ARM64 |
| Windows App SDK | 1.8 (NuGet `Microsoft.WindowsAppSDK.Foundation` 1.8) |
| Runtime needed on the user's PC | Windows App Runtime 1.8 |

## Status and limitations

- Verified on Windows 11: runtime bootstrap, channel creation, local toasts and toast clicks.
- **Delivery from a real WNS sender has not been verified end to end yet.** Channel creation
  succeeds for any GUID, so it does not prove that pushes arrive. The receive path is covered
  by unit tests (native and Dart) with simulated events only.
- Which ID `createChannel` needs (Entra Object ID or client ID) is not yet verified with this
  package. Try the Object ID first. See [setup](doc/setup.md).
- In an unpackaged app a raw push reaches the app **only while it runs**. Waking a closed app
  needs package identity (see "Phase 2" below). This is not built yet.
- The Entra app must be mapped to WNS by Microsoft before a server can send. See
  [setup](doc/setup.md).

## Documentation

- [Setup](doc/setup.md): requirements, runtime install and shipping, Microsoft Entra app
  registration, the WNS mapping request, the remote ID.
- [Client integration](doc/client.md): API, renewal, logout, threading.
- [Server side](doc/server.md): token, sending raw and toast pushes, response codes, privacy.
- [Troubleshooting](doc/troubleshooting.md): symptoms, causes, fixes.

## Features

- `isSupported()`: the runtime was found and push is supported in this process.
- `createChannel(remoteId)`: returns the channel URI and its expiry.
- `onRawMessage`: raw (`wns/raw`) payloads while the app runs.
- `onToastActivated` / `onToastActivatedDetails`: toast clicks (arguments, input fields).
- `showToast(...)`: local toast (title/body or full toast XML).
- `unregister()`: closes the channel and unregisters the process.
- `getInitialActivation()`: what started the process (launch, toast click, push).
- `getStatus()`: diagnostics (bootstrap HRESULT, registration state, last error).

## Quick start

1. Install the Windows App Runtime 1.8 and create the Entra app registration
   ([setup](doc/setup.md)).
2. Add the dependency:

   ```yaml
   dependencies:
     flutter_wns_push: ^0.1.0
   ```

3. Use it:

```dart
import 'package:flutter_wns_push/flutter_wns_push.dart';

if (await FlutterWnsPush.isSupported()) {
  FlutterWnsPush.onRawMessage.listen((payload) => print('push: $payload'));
  FlutterWnsPush.onToastActivated.listen((args) => print('toast: $args'));

  final channel = await FlutterWnsPush.createChannel('<Entra app GUID>');
  // Send channel.uri to your server. Request a new channel on every start:
  // the URI can change and expires after about 30 days (channel.expiresAt).
}
```

Errors come back as `PlatformException`. `createChannel` fails with code `channel_failed` and the
HRESULT in `details['hresult']`. More in [Client integration](doc/client.md).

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
"Create channel" button (the URI can be copied), a "Show local test toast" button, and a log of
raw messages and toast clicks.

## Testing

```powershell
# Dart unit tests (method channel, platform interface, models, receive path)
flutter test

# Static analysis
flutter analyze

# Native C++ unit tests (argument validation, toast XML, payload and activation
# mapping, main-thread dispatcher). Building the example also builds the test runner.
cd example
flutter build windows --debug
.\build\windows\x64\plugins\flutter_wns_push\Debug\flutter_wns_push_test.exe

# Integration test on a real Windows machine
flutter test integration_test -d windows
```

The integration test (`example/integration_test`) calls the real Windows App SDK: it
needs Windows App Runtime 1.8 and internet access (WNS issues a channel URI for a dummy
GUID, so no Entra app registration or secret is needed). It shows one local toast. It is
not part of the CI workflow (`.github/workflows/ci.yml`) because the hosted runner may lack
the Windows App Runtime 1.8; the CI runs analyze, the Dart tests, `dart pub publish
--dry-run`, and builds the example and runs the native tests.

## FAQ

**Why not FCM on Windows?** FCM has no delivery path to Windows desktop apps that wakes the
process or shows system toasts. WNS is the push service of Windows, and the Windows App SDK is
its supported client API for desktop apps.

**Do I need MSIX?** No. This plugin works in an unpackaged app. MSIX (or a sparse package) gives
package identity, which is needed to wake a closed app on a push; that part is not built yet.

**Can the client secret be in the app?** No. Keep it on your server.

## Phase 2: wake a closed app (not built yet)

Not built yet. In an unpackaged app, a raw push reaches the app only while it runs. To start a
closed app on a push (and to have a stable app identity for toasts), the app needs package
identity and a COM activator:

1. **Sparse package ("package with external location")**: an `AppxManifest.xml` with
   `<uap10:AllowExternalContent>true`, `<Application ... uap10:TrustLevel="mediumIL"
   uap10:RuntimeBehavior="win32App">`, a publisher matching the app's code-signing certificate,
   and a dependency on `Microsoft.WindowsAppRuntime.1.8`. Packed with `makeappx` and signed with
   the same certificate as the exe.
2. **Installer**: the MSI registers the sparse package per user with the install folder as the
   external location (`Add-AppxPackage -ExternalLocation <install dir>` /
   `PackageManager.AddPackageByUriAsync` with `ExternalLocationUri`), and removes it on
   uninstall.
3. **Exe manifest**: the app's `.manifest` gets `<msix xmlns="urn:schemas-microsoft-com:msix.v1"
   publisher="..." packageName="..." applicationId="..."/>` matching the sparse package, so the
   process runs with identity.
4. **COM activators** in the package manifest, as in the Windows App SDK push quickstart for
   packaged apps:
   - push: `<com:Extension Category="windows.comServer">` with an `ExeServer` for the exe,
     `Arguments="----WindowsAppRuntimePushServer:"`, and a `com:Class` whose `Id` is the Entra
     app GUID used as the remote ID;
   - toast clicks: `<desktop:Extension Category="windows.toastNotificationActivation">` with a
     `ToastActivatorCLSID`, plus the matching `windows.comServer` class with
     `Arguments="----AppNotificationActivated:"`.
5. **Plugin**: on start, read `AppInstance.GetActivatedEventArgs()`; for
   `ExtendedActivationKind.Push` return the payload from `getInitialActivation()` (already wired)
   and take a deferral while Dart handles it. With identity, the bootstrap call becomes a no-op
   (`OnPackageIdentity_NOOP` is already set).
6. **Mapping and remote ID**: with identity, WNS maps the app by its Package Family Name (ask Microsoft to map it, as in the mapping request in [setup](doc/setup.md)); re-test which Entra ID
   `createChannel` needs.

## License

MIT
