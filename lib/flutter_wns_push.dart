/// Windows push notifications (WNS) for Flutter desktop apps: the WNS channel
/// and raw pushes through the Windows App SDK `PushNotificationManager`, and
/// local toasts through the `Windows.UI.Notifications` API of Windows, which
/// needs no Windows App Runtime.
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
  ///
  /// Toasts do not depend on it: [showToast] and the other toast calls work
  /// without the Windows App Runtime. Check [WnsStatus.toastBackend] for them.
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

  /// What started this process: a normal launch, a toast click or (packaged
  /// apps) a push.
  ///
  /// When a toast click started the closed app, Windows delivers the click
  /// to the plugin's toast activator shortly after start-up; until then this
  /// call waits (without blocking the UI). If the click does not arrive
  /// within 10 seconds, the kind is [WnsActivationKind.toast] with empty
  /// arguments, and the reason is in [WnsStatus.lastError].
  static Future<WnsActivation> getInitialActivation() =>
      _platform.getInitialActivation();

  /// Shows a local toast. Pass [xml] for a full toast payload, or
  /// [title]/[body]; [arguments] comes back in [onToastActivated] when the
  /// user clicks it.
  ///
  /// [tag] and [group] name the toast so that it can be replaced or removed
  /// later ([removeToast], [removeToastGroup]). A new toast with the same tag
  /// and group as one already shown replaces it. Each is optional, but must
  /// not be empty when given and must be at most 64 UTF-16 code units
  /// (`String.length`); otherwise the call throws a `PlatformException` with
  /// code `bad_args`.
  static Future<void> showToast({
    String? title,
    String? body,
    String? arguments,
    String? xml,
    String? tag,
    String? group,
  }) => _platform.showToast(
    title: title,
    body: body,
    arguments: arguments,
    xml: xml,
    tag: tag,
    group: group,
  );

  /// Removes this app's toasts with [tag] from the notification center (and
  /// from the screen). With [group], only the toast with that tag in that
  /// group; without it, toasts with that tag in any group.
  ///
  /// Completes normally when no toast matches. Throws a `PlatformException`
  /// with code `bad_args` when [tag] or [group] is empty or longer than 64
  /// UTF-16 code units, `unsupported` when toasts are not available in this
  /// process ([WnsStatus.toastBackend] is `none`), and `toast_remove_failed` when
  /// Windows refuses (the HRESULT is in `details['hresult']`). The error is
  /// also kept in [WnsStatus.lastError].
  static Future<void> removeToast({required String tag, String? group}) =>
      _platform.removeToast(tag: tag, group: group);

  /// Removes this app's toasts in [group]. Errors as for [removeToast].
  static Future<void> removeToastGroup(String group) =>
      _platform.removeToastGroup(group);

  /// Removes all of this app's toasts, for example when the user signs out.
  /// Errors as for [removeToast] (no `bad_args`).
  static Future<void> removeAllToasts() => _platform.removeAllToasts();

  /// Sets the app name and icon that Windows shows on this app's toasts, for
  /// an unpackaged app.
  ///
  /// By default an unpackaged app's toasts show the exe's file name and icon
  /// (or a name and icon registered by an earlier version of the app). This
  /// call writes [displayName] and [iconPath] into the per-user registration
  /// of the app's toast identity
  /// (`HKCU\Software\Classes\AppUserModelId\<AppUserModelID>`), only when
  /// they differ. The registration stays until it is changed again, so it
  /// also applies to toasts shown by a push while the app is closed. Calling
  /// it on every start is cheap and keeps it current.
  ///
  /// [displayName] must not be empty. [iconPath] must be the absolute path of
  /// an existing `.png`, `.ico`, `.jpg` or `.bmp` file that stays in place
  /// while the app is installed, for example a file next to the exe.
  ///
  /// Returns `true` when the identity was applied, and `false` in a packaged
  /// app (MSIX or sparse package), where the name and icon come from the
  /// package manifest and this call does nothing. Throws a
  /// `PlatformException` with code `bad_args` for invalid arguments,
  /// `unsupported` when the app has no toast identity, and
  /// `toast_identity_failed` when the registry cannot be written. The error
  /// is also kept in [WnsStatus.lastError]. No Windows App Runtime is needed.
  static Future<bool> setToastIdentity({
    required String displayName,
    required String iconPath,
  }) =>
      _platform.setToastIdentity(displayName: displayName, iconPath: iconPath);

  /// Raw (`wns/raw`) payloads received while the app runs, decoded as UTF-8.
  static Stream<String> get onRawMessage => _platform.onRawMessage;

  /// Toast click arguments, while the app runs. The click arrives through the
  /// plugin's COM toast activator, for local toasts and for toasts sent by
  /// a `wns/toast` push. A click that starts a closed app is reported by
  /// [getInitialActivation] instead.
  static Stream<String> get onToastActivated =>
      _platform.onToastActivatedDetails.map((a) => a.arguments);

  /// Toast clicks with the values of any input fields.
  static Stream<WnsToastActivation> get onToastActivatedDetails =>
      _platform.onToastActivatedDetails;
}
