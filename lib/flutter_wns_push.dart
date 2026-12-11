/// Windows push notifications (WNS) for Flutter desktop apps, built on the
/// Windows App SDK `PushNotificationManager` and `AppNotificationManager`.
library;

import 'flutter_wns_push_platform_interface.dart';
import 'src/models.dart';

export 'src/models.dart';

/// Entry point of the plugin. All members are static.
class FlutterWnsPush {
  FlutterWnsPush._();

  static FlutterWnsPushPlatform get _platform =>
      FlutterWnsPushPlatform.instance;

  /// Whether the Windows App Runtime was found and push is supported in this
  /// process. `false` on other platforms.
  static Future<bool> isSupported() => _platform.isSupported();

  /// Native diagnostics: bootstrap result, registration state, last error.
  static Future<WnsStatus> getStatus() => _platform.getStatus();

  /// Requests a WNS channel.
  ///
  /// [remoteId] is the GUID of the Microsoft Entra app registration that the
  /// server uses to get its WNS token (see the README for which of the two
  /// IDs to pass). Throws a `PlatformException` with code `channel_failed`
  /// and the HRESULT in `details` when WNS refuses.
  static Future<WnsChannel> createChannel(String remoteId) =>
      _platform.createChannel(remoteId);

  /// Closes the current channel and unregisters this process from push.
  static Future<void> unregister() => _platform.unregister();

  /// What started this process: a normal launch, a toast click or (phase 2)
  /// a push.
  static Future<WnsActivation> getInitialActivation() =>
      _platform.getInitialActivation();

  /// Shows a local toast. Pass [xml] for a full toast payload, or
  /// [title]/[body]; [arguments] comes back in [onToastActivated] when the
  /// user clicks it.
  static Future<void> showToast({
    String? title,
    String? body,
    String? arguments,
    String? xml,
  }) => _platform.showToast(
    title: title,
    body: body,
    arguments: arguments,
    xml: xml,
  );

  /// Raw (`wns/raw`) payloads received while the app runs, decoded as UTF-8.
  static Stream<String> get onRawMessage => _platform.onRawMessage;

  /// Toast click arguments.
  static Stream<String> get onToastActivated =>
      _platform.onToastActivatedDetails.map((a) => a.arguments);

  /// Toast clicks with the values of any input fields.
  static Stream<WnsToastActivation> get onToastActivatedDetails =>
      _platform.onToastActivatedDetails;
}
