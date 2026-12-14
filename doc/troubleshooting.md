# Troubleshooting

First call `FlutterWnsPush.getStatus()` and look at `runtimeMode` (`packaged` or `bootstrapper`), `packaged`, `bootstrapResult`, the registration state
and the last error. HRESULT values are shown as `0x%08X`.

| Symptom | Cause | Fix |
|---|---|---|
| `isSupported()` is `false`, `bootstrapResult` is a failure HRESULT from `MddBootstrapInitialize2` | Windows App Runtime 1.8 is not installed, or the bootstrapper DLL is not next to the exe | Install the runtime (`WindowsAppRuntimeInstall-x64.exe --quiet`). Ship `Microsoft.WindowsAppRuntime.Bootstrap.dll` in the exe's folder. |
| `bootstrapResult` is OK but `isSupported()` is `false` | Push is not supported for this process (old Windows, or the runtime is too old) | Use Windows 10 1809 or later and runtime 1.8. Read `getStatus()` for the last error. |
| Packaged app: `getStatus().packaged` is `false` | The exe runs outside the package (started from the build folder, not the installed app) | Start the installed package from the Start menu or by its AUMID. |
| Packaged app does not start, or "dependency not found" on install | The Windows App Runtime 1.8 framework package is not installed (side-loaded MSIX) | Install the Windows App Runtime 1.8 first, or install through the Store or App Installer. |
| Packaged app: a push does not start the closed app | The push activator is missing or its class id is not the remote ID; the package identity differs from the one you expect | Check the `com:ExeServer` with `----WindowsAppRuntimePushServer:` and its class id. Compare the Package Family Name from `getStatus().packageFamilyName`. A different signing certificate changes it. |
| Packaged app: a toast click does not start the closed app | The toast activator CLSID in the manifest does not match, or the `----AppNotificationActivated:` server is missing | Compare `ToastActivatorCLSID` and the `com:Class` id. |
| MSIX install fails: "publisher does not match" or certificate not trusted | A self-signed test certificate is not trusted on this PC | Import the certificate into `LocalMachine\TrustedPeople` (elevated), then install again. |
| Registration fails for toasts (`AppNotificationManager.Register` in the last error) | The app runs elevated, or the exe has no display name or icon | Run the app as a normal user. Give the exe a name and an icon. |
| `createChannel` fails with `channel_failed` | No internet or WNS is not reachable; the remote ID is not a GUID; a proxy blocks the request | Check the connection. Pass a GUID. Read `details['hresult']`. Try again later: the call can fail while the PC is offline. |
| `createChannel` fails with `0x8007139F` (`ERROR_INVALID_STATE`) right after the PC starts or wakes | The WNS connection of Windows is not up yet | Try again after a short delay. |
| `createChannel` hangs for minutes and never completes | The user signed in before the Windows App Runtime was installed for them (seen with a reconnected or long-running session) | Sign out and sign in again, then start the app. A fresh sign-in got a channel in under a second. |
| `createChannel` works but no push ever arrives | Channel creation accepts any GUID, so it does not prove the setup. The remote ID is wrong | Use the Application (client) ID ([setup](setup.md)). The Object ID of the app registration gives 403 when you send. |
| Token request fails with `AADSTS500011` ("resource principal named https://wns.notify.windows.com was not found in the tenant") | The wrong scope was used | Use the scope `https://wns.windows.com/.default`. |
| Token request fails with `AADSTS7000215` ("Invalid client secret provided") | The wrong secret: usually the **Secret ID** was copied, or the secret expired, or it is from another registration | Create a new secret and copy its **Value**. Use the client ID of the same registration. |
| Token request fails with `AADSTS700016` | Wrong client ID or tenant ID | Copy both from the registration's Overview page. |
| WNS answers 401 | The token expired | Fetch a new token and retry once. |
| WNS answers 403 | The channel was made with the app registration's Object ID, or the token is from another app than the channel | Create the channel with the Application (client) ID. Get the token for the same app. |
| WNS answers 404 or 410 | The channel expired or was closed | Delete it on the server. The app creates a new one at next start. |
| WNS answers 200 but nothing shows | Toast is blocked by Focus assist / Do not disturb or by the app's notification settings; for a raw push the app was closed | Check Settings > System > Notifications for the app and Focus assist. Raw pushes reach only a running app (unpackaged). |
| A local toast does not show | Same notification settings; the app identity (AUMID) was not registered | Check the notification settings. Call `showToast` after `isSupported()` is `true`. |
| WNS answers 200 `received` for a toast, but no banner appears | Windows got the toast but showed no banner. Seen on a PC used over Remote Desktop with the console session locked; Do Not Disturb has the same effect | Check the Event Viewer log Microsoft-Windows-PushNotification-Platform/Operational: "Toast ... is delivered to <AUMID> on session N" means Windows got it. Test on the console session, and check Do Not Disturb. A local toast from any app (for example PowerShell) behaves the same way. |
| Unpackaged app: toasts show the exe's file name (for example "My_app") or the default icon | The Windows App SDK takes the name from the exe file name, or from a Start menu shortcut, not from `Runner.rc` | Rename the exe (`BINARY_NAME`), install a Start menu shortcut, or call `setToastIdentity` on every start ([client](client.md#toast-name-and-icon-unpackaged-apps)). |
| `setToastIdentity` fails with `bad_args` | The name is empty, or the icon path is relative, missing, a folder, or not `.png`/`.ico`/`.jpg`/`.bmp` | Pass an absolute path to an existing file, for example built from `Platform.resolvedExecutable`. |
| `setToastIdentity` fails with `toast_identity_failed` | Windows refused the registration; the plugin registered the default identity again | Read the HRESULT in the message or `getStatus().lastError`. |
| `setToastIdentity` returns `false` | The app is packaged; the name and icon come from the manifest | Change `DisplayName` and the logos in the manifest. |
| A toast shows the old name or icon after `setToastIdentity` | It was shown before the call, or Windows cached the icon | Call it before the first toast. Toasts already shown keep their name. |
| `onRawMessage` shows garbled text | The payload is not UTF-8 | Send UTF-8 text such as JSON. |
| The integration test does not run in CI | It needs Windows App Runtime 1.8 and a WNS connection, which the hosted runner may lack | Run `flutter test integration_test -d windows` in `example/` on a PC with the runtime. |
| `flutter build windows` fails to download the SDK | No internet on the first build | Pass `-DWNS_WINAPPSDK_FOUNDATION_DIR=<folder>` (see [setup](setup.md)). |
