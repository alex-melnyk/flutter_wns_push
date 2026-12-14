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

  /// Closes the current channel, for example when the user signs out.
  ///
  /// WNS stops accepting pushes for the channel's URI. The process stays
  /// registered for push, so [onRawMessage] keeps its listeners and a later
  /// [createChannel] in the same process returns a new channel. Your server
  /// must also delete the old channel URI it stored.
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

  /// Sets the app name and icon that Windows shows on this app's toasts, for
  /// an unpackaged app.
  ///
  /// By default an unpackaged app's toasts show a name and icon that Windows
  /// takes from the exe (or from a Start menu shortcut to it). Call this early,
  /// on every start, before the app shows a toast or receives a toast push:
  /// the plugin registers the default identity when it loads, and this call
  /// replaces it for this run only.
  ///
  /// [displayName] must not be empty. [iconPath] must be the absolute path of
  /// an existing `.png`, `.ico`, `.jpg` or `.bmp` file that stays in place
  /// while the app is installed, for example a file next to the exe.
  ///
  /// Returns `true` when the identity was applied, and `false` in a packaged
  /// app (MSIX or sparse package), where the name and icon come from the
  /// package manifest and this call does nothing. Throws a
  /// `PlatformException` with code `bad_args` for invalid arguments,
  /// `unsupported` when the Windows App Runtime is not available or the
  /// process runs elevated, and `toast_identity_failed` when Windows refuses
  /// the registration (the default identity is then registered again). The
  /// error is also kept in [WnsStatus.lastError].
  static Future<bool> setToastIdentity({
    required String displayName,
    required String iconPath,
  }) =>
      _platform.setToastIdentity(displayName: displayName, iconPath: iconPath);

  /// Raw (`wns/raw`) payloads received while the app runs, decoded as UTF-8.
  static Stream<String> get onRawMessage => _platform.onRawMessage;

  /// Toast click arguments.
  static Stream<String> get onToastActivated =>
      _platform.onToastActivatedDetails.map((a) => a.arguments);

  /// Toast clicks with the values of any input fields.
  static Stream<WnsToastActivation> get onToastActivatedDetails =>
      _platform.onToastActivatedDetails;
}
