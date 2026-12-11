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
| Windows App SDK | 1.8 (NuGet `Microsoft.WindowsAppSDK.Foundation` 1.8.260803002) |
| Runtime needed on the user's PC | Windows App Runtime 1.8 |

## Features

- `isSupported()`: the runtime was found and push is supported in this process.
- `createChannel(remoteId)`: returns the channel URI and its expiry.
- `onRawMessage`: raw (`wns/raw`) payloads while the app runs.
- `onToastActivated` / `onToastActivatedDetails`: toast clicks (arguments, input fields).
- `showToast(...)`: local toast (title/body or full toast XML).
- `unregister()`: closes the channel and unregisters the process.
- `getInitialActivation()`: what started the process (launch, toast click, push).
- `getStatus()`: diagnostics (bootstrap HRESULT, registration state, last error).

## Usage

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
HRESULT in `details['hresult']`.

## Setup

### Build machine

- Visual Studio 2022 with "Desktop development with C++" and a Windows 10/11 SDK
  (10.0.19041 or later). The plugin uses that SDK's `cppwinrt.exe`.
- Internet access on the first build: CMake downloads
  `Microsoft.WindowsAppSDK.Foundation` (about 6 MB) from nuget.org into the build folder.
  For offline builds, extract the `.nupkg` (a zip) somewhere and pass
  `-DWNS_WINAPPSDK_FOUNDATION_DIR=<folder>` to CMake (or set it in the app's
  `windows/CMakeLists.txt` before `add_subdirectory` of the plugins).

The build copies `Microsoft.WindowsAppRuntime.Bootstrap.dll` next to the app's exe. Ship it with
the app.

### Unpackaged app requirements

- **Windows App Runtime 1.8** must be installed on the user's PC. Install it with the app
  (silent: `WindowsAppRuntimeInstall-x64.exe --quiet`, from
  <https://learn.microsoft.com/windows/apps/windows-app-sdk/downloads>). The bootstrapper accepts
  any installed 1.8 runtime. When it is missing, `isSupported()` returns `false` and
  `getStatus().bootstrapResult` holds the HRESULT.
- Do not run the app elevated: toast registration fails for elevated processes.
- The plugin bootstraps the runtime when it is registered (at engine start). If the app already
  calls `MddBootstrapInitialize2` itself for 1.8, that is fine.
- The runner calls `CoInitializeEx(COINIT_APARTMENTTHREADED)` (the Flutter template does).
- Toasts in an unpackaged app show the exe's display name and icon.
  `AppNotificationManager.Register()` writes per-user registry entries for toast clicks.
- While the app is closed, a raw push is not delivered (see phase 2).

### Microsoft Entra app registration

WNS for Windows App SDK apps is authorised through a Microsoft Entra ID (Azure AD) app
registration, not Partner Center.

1. Azure portal > **Microsoft Entra ID** > **App registrations** > **New registration**.
   Any name; "Accounts in this organizational directory only"; no redirect URI.
2. On the app's **Overview** page note:
   - **Directory (tenant) ID**: the server's token endpoint uses it.
   - **Application (client) ID**: the server's `client_id`.
   - **Object ID**: of the app registration.
3. **Certificates & secrets** > **New client secret**. Copy the **Value** (shown once). This is
   the server's `client_secret`. Store it as a secret.
4. Request WNS access for the app: the Windows App SDK push quickstart asks you to send the
   tenant ID and the app's ID to Microsoft before WNS accepts
   tokens of the registration (follow the request-access step there). See
   <https://learn.microsoft.com/windows/apps/windows-app-sdk/notifications/push-notifications/push-quickstart>.

**Which ID goes to `createChannel`?** The quickstart passes the Entra **Object ID** as the
`remoteId`; other implementations pass the **Application (client) ID**. The plugin takes the GUID
as a plain parameter. WNS returns a channel for any GUID (it is not checked at that point); the
ID only matters when the server sends. So create a channel with each ID and send a test push to
each URI: keep the ID whose URI accepts the push. The server always uses the **client ID** to get
its token.

## Server side: sending a notification

### 1. Get an access token (client credentials)

```http
POST https://login.microsoftonline.com/<tenant-id>/oauth2/v2.0/token
Content-Type: application/x-www-form-urlencoded

grant_type=client_credentials
&client_id=<client-id>
&client_secret=<client-secret>
&scope=https://wns.notify.windows.com/.default
```

The response JSON has `access_token` and `expires_in` (seconds). Cache the token until shortly
before it expires.

### 2. POST to the channel URI

Raw notification (delivered to `onRawMessage`):

```http
POST <channel-uri>
Authorization: Bearer <access_token>
X-WNS-Type: wns/raw
Content-Type: application/octet-stream

{"any":"payload, up to 5 KB"}
```

Toast notification (shown by Windows; a click comes to `onToastActivated` with the `launch` value):

```http
POST <channel-uri>
Authorization: Bearer <access_token>
X-WNS-Type: wns/toast
Content-Type: text/xml

<toast launch="conversation=42"><visual><binding template="ToastGeneric">
  <text>New message</text><text>Hello</text>
</binding></visual></toast>
```

Response: `200` with `X-WNS-Status: received`. `401`/`403`: token or app registration problem.
`404`/`410`: the channel is invalid or expired; the client must create a new one.
`X-WNS-Error-Description` and `X-WNS-Debug-Trace` help with support cases.

### Test sender script

[`tool/send-wns.ps1`](tool/send-wns.ps1) does both steps. It reads the client secret from the
`WNS_CLIENT_SECRET` environment variable, prints neither the secret nor the token, and refuses
channel URIs whose host is not `*.notify.windows.com`.

```powershell
$env:WNS_CLIENT_SECRET = '<client secret value>'
.\tool\send-wns.ps1 -TenantId <tenant-id> -ClientId <client-id> `
    -ChannelUri '<channel uri>' -Type raw -Message '{"hello":"world"}'
.\tool\send-wns.ps1 -TenantId <tenant-id> -ClientId <client-id> `
    -ChannelUri '<channel uri>' -Type toast -Message 'Hello from WNS'
Remove-Item Env:WNS_CLIENT_SECRET
```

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
# Dart unit tests (method channel, platform interface, models)
flutter test

# Static analysis
flutter analyze

# Native C++ unit tests (argument validation, toast XML, main-thread dispatcher).
# Building the example also builds the test runner.
cd example
flutter build windows --debug
.uildwindowsdpluginslutter_wns_pushDebuglutter_wns_push_test.exe

# Integration test on a real Windows machine
flutter test integration_test -d windows
```

The integration test (`example/integration_test`) calls the real Windows App SDK: it
needs Windows App Runtime 1.8 and internet access (WNS issues a channel URI for a dummy
GUID, so no Entra app registration or secret is needed). It shows one local toast. It is
not part of the CI workflow (`.github/workflows/ci.yml`) because the hosted runner may lack
the Windows App Runtime 1.8; the CI runs analyze, the Dart tests, `dart pub publish
--dry-run`, and builds the example and runs the native tests.

## Phase 2: wake a closed app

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
6. **Remote ID**: with identity the channel is tied to the package family; re-test which Entra ID
   `createChannel` needs.

## License

MIT
