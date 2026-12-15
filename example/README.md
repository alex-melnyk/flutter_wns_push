# flutter_wns_push example

Shows the WNS channel URI, takes the remote ID (Entra app GUID), logs raw pushes and toast
clicks, and shows a local test toast. It also has buttons for tagged and rich toasts, a progress
toast, a scheduled toast, the badge, the toast click check and the stale registration clean-up.
The full list is in the
[README, "Example app"](../README.md#example-app).

```powershell
flutter run -d windows --dart-define=WNS_REMOTE_ID=<guid>
```

Toasts work without the Windows App Runtime. For push, install the runtime and create the Entra
app registration first ([setup](../doc/setup.md)).

To send a test push to the channel URI that the example shows, see
[server side](../doc/server.md) and `tool/send-wns.ps1`.

The example also builds as MSIX (packaged mode): see
[packaging, "Build the example as MSIX"](../doc/packaging.md#build-the-example-as-msix).
