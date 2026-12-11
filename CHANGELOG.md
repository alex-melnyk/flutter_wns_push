## 0.1.0

* First release.
* Windows push notifications (WNS) through the Windows App SDK 1.8
  `PushNotificationManager`, for unpackaged Win32 apps (bootstrapper API).
* `isSupported`, `createChannel`, `unregister`, `getInitialActivation`,
  `showToast`, `onRawMessage`, `onToastActivated`, `getStatus`.
* Local toasts and toast clicks through `AppNotificationManager`.
* Dart and native (gtest) unit tests, a Windows CI workflow, a test sender script and
  setup, server and troubleshooting documentation.
* Known limitations: delivery from a real WNS sender is not verified end to end yet; the
  correct remote ID (Entra Object ID or client ID) is not verified with this package; raw
  pushes reach an unpackaged app only while it runs (waking a closed app needs package
  identity, not built yet).
