# flutter_wns_push example

Shows the WNS channel URI, takes the remote ID (Entra app GUID), logs raw pushes and toast
clicks, and shows a local test toast.

```powershell
flutter run -d windows --dart-define=WNS_REMOTE_ID=<guid>
```

See the plugin README for the server side and `tool/send-wns.ps1`.
