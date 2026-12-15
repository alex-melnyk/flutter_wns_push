# Setup

Everything you need before the first push can arrive: requirements, the Microsoft
Entra app registration and the remote ID.

## 1. Requirements

| | |
|---|---|
| Windows | Windows 10 1809 or later, or Windows 11. x64 and ARM64. Tested live on Windows 11 and Windows Server 2025; Windows 10 was not tested |
| Windows App SDK | 1.8 (the plugin builds against NuGet `Microsoft.WindowsAppSDK.Foundation` 1.8) |
| Runtime on the user's PC | Windows App Runtime 1.8 for push. Toasts need none |
| Build machine | Visual Studio 2022 with "Desktop development with C++" and a Windows 10/11 SDK (10.0.19041 or later) |
| Internet on the first build | CMake downloads `Microsoft.WindowsAppSDK.Foundation` (about 6 MB) from nuget.org into the build folder |

For an offline build, extract the `.nupkg` (it is a zip) and pass
`-DWNS_WINAPPSDK_FOUNDATION_DIR=<folder>` to CMake, or set the variable in the app's
`windows/CMakeLists.txt` before the plugins are added.

### What needs the Windows App Runtime

| Feature | Needs the runtime |
|---|---|
| `showToast`, `removeToast`, `removeToastGroup`, `removeAllToasts`, `setToastIdentity`, toast clicks (`onToastActivated`, `getInitialActivation`) | No. They use the toast API of Windows. |
| `createChannel`, `onRawMessage`, toasts sent by a `wns/toast` push | Yes: Windows App Runtime 1.8, including its Singleton package (the redistributable installer installs it). |

An app that only shows local toasts can skip the runtime. An app that uses push should still
install it; without it `isSupported()` is `false` and `createChannel` fails with `unsupported`,
while toasts keep working.

A **self-contained** Windows App SDK (`WindowsAppSDKSelfContained`) is not an option for push in
an unpackaged app: `PushNotificationManager.IsSupported()` returns `false` there. See the
[self-contained deployment guide](https://learn.microsoft.com/windows/apps/package-and-deploy/self-contained-deploy/deploy-self-contained-apps).
The plugin uses the framework-dependent runtime through the bootstrapper.

### Install the Windows App Runtime 1.8 (development)

Download the Windows App Runtime 1.8 installer for your architecture from the Windows App SDK
downloads page (<https://learn.microsoft.com/windows/apps/windows-app-sdk/downloads>) and run it
once. Silent install:

```powershell
.\WindowsAppRuntimeInstall-x64.exe --quiet
```

The bootstrapper accepts any installed 1.8.x runtime. The runtime is shared between apps.

### Ship the runtime with your app

- Run the same redistributable installer (`WindowsAppRuntimeInstall-x64.exe` or the
  `-arm64` one) silently from your installer, or add it as a prerequisite or a chained package
  in your MSI or setup bundle. It is safe to run when the runtime is already installed.
- The build copies `Microsoft.WindowsAppRuntime.Bootstrap.dll` next to the app's exe. Ship that
  DLL in the same folder as the exe. Without it the app cannot find the runtime.
- If the runtime is missing, the app still starts and toasts work (tested on Windows 11 and
  Windows Server 2025; a PC with no runtime at all was not tested). `isSupported()` returns
  `false` and `getStatus().bootstrapResult` holds the HRESULT (see
  [troubleshooting](troubleshooting.md)).
- If you install the runtime while the app runs, push works without a restart (0.4.1 and later):
  the next `isSupported()` or `createChannel` registers again. The exception is a bootstrap
  that failed at start-up (`getStatus().bootstrapped` is `false`): then restart the app.

### Unpackaged and packaged apps

The plugin works in both and detects the mode at startup. Details and manifests:
[packaging](packaging.md).

- **Unpackaged** (a plain `.exe` from any installer, no MSIX): the plugin loads the runtime
  through the bootstrapper API for push. For toasts it registers the app per user in
  `HKCU\Software\Classes` ([client](client.md#toast-identity-registry-and-clicks)). Install
  the runtime and ship the bootstrapper DLL as above. A raw push reaches the app only while it
  runs.
- **Packaged (MSIX) or sparse package** (package identity): the plugin does not call the
  bootstrapper. The manifest declares the Windows App Runtime 1.8 dependency and the push and
  toast activators, which also lets a push or a toast click start a closed app.

Other requirements:

- Do not run the app elevated: Windows App SDK push does not support elevated processes, and
  toast clicks are expected not to work for an elevated process (not tested).
- The runner must call `CoInitializeEx(COINIT_APARTMENTTHREADED)` (the Flutter template does).
- If your app already calls `MddBootstrapInitialize2` for 1.8 itself, that is fine.

## 2. Microsoft Entra app registration

WNS for Windows App SDK apps is authorised through a Microsoft Entra ID (Azure AD) app
registration, not through Partner Center.

1. Open the Azure portal, then **Microsoft Entra ID**, then **App registrations**, then
   **New registration**.
2. Enter any name. For **Supported account types** choose **Accounts in this organizational
   directory only** (single tenant). Leave **Redirect URI** empty. Select **Register**.
3. On the app's **Overview** page, copy two values:
   - **Application (client) ID**: the server's `client_id`.
   - **Directory (tenant) ID**: part of the server's token URL.

   Do not use the **Object ID** from this page as the remote ID. WNS answers 403 for it (see
   section 3).

4. Open **Certificates & secrets**, then **New client secret**. Pick a lifetime and select
   **Add**. Copy the **Value** right away: it is shown once.
   - Copy the **Value**, not the **Secret ID**. Using the Secret ID gives `AADSTS7000215`.
   - Keep the value in a secret store (a key vault, your CI secret store). Never put it in the
     app, in source control or in logs.
   - Secrets expire. Put the expiry date in your calendar. To rotate: create a second secret,
     deploy it to the server, check that sends still work, then delete the old one.

## 3. Which remote ID to pass to `createChannel`

`createChannel(remoteId)` takes a GUID. Use the **Application (client) ID** of the Entra app
registration. This was tested live: WNS accepts a push for the channel and the app receives it.

- **Works:** the Application (client) ID.
- **Also works:** the Object ID of the app's **Enterprise application** (the service principal).
  It is the `oid` claim of the token the server gets.
- **Does not work:** the **Object ID** shown on the **App registration Overview** page. WNS
  answers 403 Forbidden when you send to a channel made with it.

Use the same Entra app registration to create the channel and to get the server's token. No
request to Microsoft is needed in that case. Per Microsoft this also holds for packaged (MSIX)
apps; that was not tested live in packaged mode.

Channel creation succeeds with any GUID, so a working `createChannel` does not prove that the
setup is complete. Only a real send does: create a channel, send a test push to its URI, and
check that WNS answers 200 with `X-WNS-Status: received`.

In a **packaged** app the remote ID is also the class id of the push activator in the manifest
([packaging](packaging.md)); use the same GUID in both places.
