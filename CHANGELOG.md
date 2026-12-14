## 0.1.1

* Fix: the docs and `tool/send-wns.ps1` used the wrong token scope. Use
  `https://wns.windows.com/.default`. `AADSTS500011` means the wrong scope.
* Fix: the remote ID for `createChannel` is the Application (client) ID. The Object ID on the
  app registration's Overview page gives 403.
* No mapping request to Microsoft is needed when the same Entra app requests the channel and
  sends the push. The request instructions are removed.
* Raw push delivery is verified live, end to end, in unpackaged mode.
* Troubleshooting: a toast push that WNS accepts but that shows no banner (Remote Desktop,
  Do Not Disturb).

## 0.1.0

* First release.
* Windows push notifications (WNS) through the Windows App SDK 1.8
  `PushNotificationManager`, for any Flutter Windows app: unpackaged (bootstrapper API) and
  packaged (MSIX or sparse package, framework dependency and COM activators in the manifest).
  The plugin detects package identity at startup; `getStatus()` reports `packaged`,
  `packageFamilyName` and `runtimeMode`.
* `isSupported`, `createChannel`, `unregister`, `getInitialActivation`,
  `showToast`, `onRawMessage`, `onToastActivated`, `getStatus`.
* Local toasts and toast clicks through `AppNotificationManager`.
* Example app with an MSIX packaging script and manifest.
* Dart and native (gtest) unit tests, a Windows CI workflow, a test sender script and
  setup, packaging, client, server and troubleshooting documentation.
* Known limitations: delivery from a real WNS sender is not verified end to end yet, in either
  mode; the correct remote ID (Entra Object ID or client ID) is not verified with this package;
  in an unpackaged app a raw push reaches the app only while it runs (waking a closed app needs
  package identity); the packaged manifests follow Microsoft's documentation but are not
  verified with a real push.
