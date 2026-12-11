# Setup

Everything you need before the first push can arrive: requirements, the Microsoft
Entra app registration, the WNS mapping request, and the remote ID.

## 1. Requirements

| | |
|---|---|
| Windows | Windows 10 1809 or later, or Windows 11. x64 and ARM64 |
| Windows App SDK | 1.8 (the plugin builds against NuGet `Microsoft.WindowsAppSDK.Foundation` 1.8) |
| Runtime on the user's PC | Windows App Runtime 1.8 |
| Build machine | Visual Studio 2022 with "Desktop development with C++" and a Windows 10/11 SDK (10.0.19041 or later) |
| Internet on the first build | CMake downloads `Microsoft.WindowsAppSDK.Foundation` (about 6 MB) from nuget.org into the build folder |

For an offline build, extract the `.nupkg` (it is a zip) and pass
`-DWNS_WINAPPSDK_FOUNDATION_DIR=<folder>` to CMake, or set the variable in the app's
`windows/CMakeLists.txt` before the plugins are added.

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
- If the runtime is missing, the app still starts. `isSupported()` returns `false` and
  `getStatus().bootstrapResult` holds the HRESULT (see
  [troubleshooting](troubleshooting.md)).

### Unpackaged and packaged apps

The plugin works in both and detects the mode at startup. Details and manifests:
[packaging](packaging.md).

- **Unpackaged** (a plain `.exe` from any installer, no MSIX): the plugin loads the runtime
  through the bootstrapper API. Install the runtime and ship the bootstrapper DLL as above.
  A raw push reaches the app only while it runs.
- **Packaged (MSIX) or sparse package** (package identity): the plugin does not call the
  bootstrapper. The manifest declares the Windows App Runtime 1.8 dependency and the push and
  toast activators, which also lets a push or a toast click start a closed app.

Other requirements:

- Do not run the app elevated: toast registration fails for elevated processes.
- The runner must call `CoInitializeEx(COINIT_APARTMENTTHREADED)` (the Flutter template does).
- If your app already calls `MddBootstrapInitialize2` for 1.8 itself, that is fine.

## 2. Microsoft Entra app registration

WNS for Windows App SDK apps is authorised through a Microsoft Entra ID (Azure AD) app
registration, not through Partner Center.

1. Open the Azure portal, then **Microsoft Entra ID**, then **App registrations**, then
   **New registration**.
2. Enter any name. For **Supported account types** choose **Accounts in this organizational
   directory only** (single tenant). Leave **Redirect URI** empty. Select **Register**.
3. On the app's **Overview** page, copy three values:
   - **Application (client) ID**: the server's `client_id`.
   - **Directory (tenant) ID**: part of the server's token URL.
   - **Object ID**: the registration's object ID. It sits on the same page; it is not the
     Object ID of the "Managed application in local directory" under Enterprise applications.
4. Open **Certificates & secrets**, then **New client secret**. Pick a lifetime and select
   **Add**. Copy the **Value** right away: it is shown once.
   - Copy the **Value**, not the **Secret ID**. Using the Secret ID gives `AADSTS7000215`.
   - Keep the value in a secret store (a key vault, your CI secret store). Never put it in the
     app, in source control or in logs.
   - Secrets expire. Put the expiry date in your calendar. To rotate: create a second secret,
     deploy it to the server, check that sends still work, then delete the old one.

## 3. The WNS mapping request

Creating the registration is not enough. WNS must also map your tenant and app to the push
service. Until Microsoft does that, the token request for the WNS scope fails:

```
AADSTS500011: The resource principal named https://wns.notify.windows.com was not found in the
tenant '<tenant-id>'.
```

Important: **channel creation succeeds with any GUID**, so a working `createChannel` does not
prove that the setup is complete. Only a token request and a real send do.

The fix is a mapping request to the Windows App SDK push team. Send an email to
`Win_App_SDK_Push@microsoft.com` with the subject
`Windows App SDK Push Notifications Mapping Request` and the tenant ID, the client ID and the
object ID. The answer can take days, so ask early. Template:

```
To: Win_App_SDK_Push@microsoft.com
Subject: Windows App SDK Push Notifications Mapping Request

Hello,

Please enable Windows App SDK push notifications (WNS) for this app registration.

Tenant ID (Directory ID):   <tenant-id>
Application (client) ID:    <client-id>
Object ID:                  <object-id>
Supported account types:    Single tenant
App name:                   <display name>

When requesting a token for https://wns.notify.windows.com/.default we get
AADSTS500011 (resource principal not found in the tenant).

Thank you,
<name>, <organization>
```

Notes:

- A registration whose account type is **Personal Microsoft accounts** (this is often what a
  Microsoft Store listing creates automatically) may not be usable for this. If that is your
  only registration, say so in the email and ask Microsoft what to do; a new single-tenant
  registration is the usual route.
- After Microsoft confirms, request a token again (see [server](server.md)). A token
  response with `access_token` means the mapping works.

## 4. Which remote ID to pass to `createChannel`

`createChannel(remoteId)` takes a GUID. Microsoft's push quickstart uses the Entra **Object ID**
there; other libraries use the **Application (client) ID**.

**This is not yet verified with this package.** Try the **Object ID** first. WNS returns a
channel for any GUID, so the choice only shows when the server sends: create a channel with a
candidate ID, send a test push to its URI, and keep the ID whose URI accepts the push. The
server always uses the **client ID** to get its token.

In a **packaged** app the remote ID is also the class id of the push activator in the manifest
([packaging](packaging.md)); use the same GUID in both places.
