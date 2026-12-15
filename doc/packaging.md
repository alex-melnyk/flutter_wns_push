# Packaging and manifests

The plugin checks at startup whether the process has package identity
(`GetCurrentPackageFullName`), and picks the mode. `getStatus()` shows `packaged`,
`packageFamilyName` and `runtimeMode` (`packaged` or `bootstrapper`).
Tested live: unpackaged apps on Windows 11 and Windows Server 2025. Not tested: the packaged
(MSIX) and sparse package modes (the manifests below follow Microsoft's documentation), Windows
10, and elevated processes.

| | Unpackaged | Packaged (MSIX) | Sparse package |
|---|---|---|---|
| Runtime (push only) | Bootstrapper (the plugin calls it) | Framework dependency in the manifest | Framework dependency in the manifest |
| Identity | None | Yes | Yes |
| Push while running | Yes | Yes | Yes |
| Push starts a closed app | No | Yes | Yes |
| Toast click starts a closed app | Yes | Yes | Yes |

## Unpackaged

No manifest changes. Toasts need no runtime: at start-up the plugin registers the app's toast
identity and its toast activator per user (see [client](client.md#toast-identity-registry-and-clicks)).
For push the plugin calls `MddBootstrapInitialize2` for Windows App Runtime 1.8, so:

- Install the runtime on the user's PC ([setup](setup.md)).
- Ship `Microsoft.WindowsAppRuntime.Bootstrap.dll` next to the exe (the build copies it).
- A raw push reaches the app only while it runs.

## Packaged (MSIX)

The plugin does **not** call the bootstrapper. The manifest declares the framework dependency
and the activators. The example app has a complete manifest:
[`example/packaging/AppxManifest.xml`](https://github.com/alex-melnyk/flutter_wns_push/blob/main/example/packaging/AppxManifest.xml).

### 1. Framework dependency

```xml
<Dependencies>
  <TargetDeviceFamily Name="Windows.Desktop" MinVersion="10.0.17763.0" MaxVersionTested="10.0.26100.0" />
  <PackageDependency Name="Microsoft.WindowsAppRuntime.1.8" MinVersion="8000.0.0.0"
                     Publisher="CN=Microsoft Corporation, O=Microsoft Corporation, L=Redmond, S=Washington, C=US" />
</Dependencies>
```

Windows installs the framework package from the Store when the MSIX is installed through the
Store or App Installer. For a side-loaded MSIX, install the Windows App Runtime 1.8 first.

### 2. Push activator (starts a closed app on a push)

The class id is the **remote ID** you pass to `createChannel` (an Entra app GUID).

```xml
<com:Extension Category="windows.comServer">
  <com:ComServer>
    <com:ExeServer Executable="MyApp.exe" Arguments="----WindowsAppRuntimePushServer:"
                   DisplayName="Push activator">
      <!-- Replace the GUID with your remote ID (the Entra app's Application (client) ID). -->
      <com:Class Id="00000000-0000-0000-0000-000000000000" DisplayName="Push activator" />
    </com:ExeServer>
  </com:ComServer>
</com:Extension>
```

### 3. Toast activator (starts a closed app on a toast click)

The plugin shows toasts with the classic `Windows.UI.Notifications` API and registers its own
toast activator (`INotificationActivationCallback`) for the CLSID it reads from
`ToastActivatorCLSID` in the installed `AppxManifest.xml`. The `com:ExeServer` arguments can be
anything; the plugin treats `-WnsToastActivated`, `----AppNotificationActivated:` (manifests
written for 0.3.x keep working) and `-Embedding` as a toast start. Any fixed GUID of your own
works as the CLSID; `getStatus().toastActivatorClsid` shows the one found.

```xml
<desktop:Extension Category="windows.toastNotificationActivation">
  <!-- Replace the GUID with your own fixed GUID; use the same one in both places. -->
  <desktop:ToastNotificationActivation ToastActivatorCLSID="11111111-1111-1111-1111-111111111111" />
</desktop:Extension>
<com:Extension Category="windows.comServer">
  <com:ComServer>
    <com:ExeServer Executable="MyApp.exe" Arguments="-WnsToastActivated"
                   DisplayName="Toast activator">
      <com:Class Id="11111111-1111-1111-1111-111111111111" DisplayName="Toast activator" />
    </com:ExeServer>
  </com:ComServer>
</com:Extension>
```

Declare the namespaces `com` and `desktop` on `<Package>` and add them to `IgnorableNamespaces`;
also the `runFullTrust` capability for a full-trust desktop app. If you use a tool that
generates the manifest (for example the `msix` pub package), check that the result has these
entries, and add them if not.

### 4. Package Family Name

Read the Package Family Name from `getStatus().packageFamilyName` or `Get-AppxPackage <name>`.
It depends on the identity name and the publisher, so a different signing certificate gives a
different name. Per Microsoft, no mapping request is needed when the same Entra app requests the
channel and sends the push. This was not tested live in packaged mode.

### 5. What the app sees

When a push or a toast click starts the closed app, `getInitialActivation()` returns
`WnsActivationKind.push` (with `payload`) or `WnsActivationKind.toast` (with `toast`). If the app
is already running, the same events arrive on `onRawMessage` and `onToastActivated`.

### Build the example as MSIX

```powershell
cd example
flutter build windows --release
# Pack only (CI does this with the Debug build):
.\packaging\build-msix.ps1
# Pack, sign with a self-signed test certificate, trust it and install (elevated PowerShell):
.\packaging\build-msix.ps1 -PushClsid '<remote id GUID>' -Sign -Install
```

The script needs the Windows 10/11 SDK (`makeappx.exe`, `signtool.exe`). `-PushClsid` sets the push
activator class id; use the same GUID as `createChannel` (the example's remote ID field).
Remove the test package with `Get-AppxPackage Example.FlutterWnsPush | Remove-AppxPackage`.

## Sparse package (an MSI app that gets identity)

A sparse package gives an installed exe package identity without moving the files into an MSIX.

1. Write `AppxManifest.xml` with `<uap10:AllowExternalContent>true` in `Properties`, an
   `Application` with `uap10:TrustLevel="mediumIL"` and `uap10:RuntimeBehavior="win32App"`, the
   framework dependency, and the activators above. The `Publisher` must match the code-signing
   certificate.
2. Pack it with `makeappx pack /nv /d <folder> /p app.msix` (the folder holds the manifest and
   its assets only) and sign it with the same certificate as the exe.
3. In the exe's manifest add
   `<msix xmlns="urn:schemas-microsoft-com:msix.v1" publisher="..." packageName="..." applicationId="..."/>`
   matching the package, so the process runs with identity.
4. The installer registers the package per user with the install folder as external location
   (`Add-AppxPackage -Path app.msix -ExternalLocation <install dir>`, or
   `PackageManager.AddPackageByUriAsync` with `ExternalLocationUri`) and removes it on uninstall.

The plugin then sees identity and skips the bootstrapper; the runtime comes from the dependency.

Not verified end to end in this package: the manifests follow Microsoft's documentation for the
Windows App SDK push and app notifications.
