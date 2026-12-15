/// Windows push notifications (WNS) for Flutter desktop apps: the WNS channel
/// and raw pushes through the Windows App SDK `PushNotificationManager`, and
/// local toasts through the `Windows.UI.Notifications` API of Windows, which
/// needs no Windows App Runtime.
library;

import 'flutter_wns_push_platform_interface.dart';
import 'src/models.dart';
import 'src/toast.dart';

export 'src/models.dart';
export 'src/toast.dart';

/// Entry point of the plugin. All members are static.
class FlutterWnsPush {
  FlutterWnsPush._();

  static FlutterWnsPushPlatform get _platform =>
      FlutterWnsPushPlatform.instance;

  /// The prefix that marks a background activation in toast `arguments`.
  ///
  /// [WnsToastButton.background] writes it for you. In hand-written toast
  /// XML (local or sent by a `wns/toast` push), put it in front of the
  /// `arguments` of an `<action activationType="background">` (or the
  /// `launch` of a `<toast activationType="background">`) so that the plugin
  /// treats the press as a background one: the window is not brought
  /// forward, [WnsToastActivation.background] is `true`, and the prefix is
  /// removed from [WnsToastActivation.arguments]. Do not start other
  /// arguments with it.
  static const String backgroundArgumentsPrefix = '__wns_background:';

  /// Whether the Windows App Runtime was found and push is supported in this
  /// process. `false` on other platforms, and when the runtime's Singleton
  /// package is missing ([WnsStatus.pushUnsupportedReason]).
  ///
  /// While push is unsupported because the runtime's packages are missing,
  /// this call tries `PushNotificationManager.Register()` again, so it turns
  /// `true` once the runtime is installed while the app runs. The retry runs
  /// on the platform thread, at most once every 5 seconds; calls in between
  /// answer from the last result. When the bootstrapper failed at start-up
  /// (no runtime at all), the app must be restarted after installing it.
  ///
  /// Toasts do not depend on it: [showToast] and the other toast calls work
  /// without the Windows App Runtime. Check [WnsStatus.toastBackend] for them.
  static Future<bool> isSupported() => _platform.isSupported();

  /// Native diagnostics: bootstrap result, registration state, last error.
  static Future<WnsStatus> getStatus() => _platform.getStatus();

  /// Requests a WNS channel.
  ///
  /// [remoteId] is the GUID of the Microsoft Entra app registration that the
  /// server uses to get its WNS token (see section 3 of doc/setup.md for
  /// which of the IDs to pass). Throws a `PlatformException` with code
  /// `bad_args` when [remoteId] is not a GUID, `channel_failed` and the
  /// HRESULT in `details` when WNS refuses, and `unsupported` when push is
  /// not available in this process (see [isSupported] and
  /// [WnsStatus.pushUnsupportedReason]). When the bootstrapper failed at
  /// start-up, the `unsupported` message says to restart the app after
  /// installing the Windows App Runtime.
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
  ///
  /// When a [WnsToastButton.background] button started the app,
  /// `toast.background` is `true` and the plugin keeps the window hidden:
  /// handle the press and exit, or call [showHeldWindow] to show the window
  /// after all. See "Background buttons" in doc/client.md.
  static Future<WnsActivation> getInitialActivation() =>
      _platform.getInitialActivation();

  /// Shows the app window that the plugin keeps hidden after a background
  /// button started the app ([WnsStatus.windowHeld]), and ends that hold.
  ///
  /// The plugin hides the window only during a toast cold start: until the
  /// click is known, and after a background one. Call this when the app
  /// decides to show UI after all, for example when the background action
  /// failed and needs the user. Later shows (by the runner or a window
  /// package) are no longer blocked. Windows may refuse to bring it to the
  /// foreground; it then still shows the window.
  ///
  /// Returns `true` when the window was held, `false` (and does nothing)
  /// otherwise.
  static Future<bool> showHeldWindow() => _platform.showHeldWindow();

  /// Whether Windows shows this app's toasts ([WnsToastSetting.setting]),
  /// and whether it shows banners now or only puts toasts in the
  /// notification center ([WnsToastSetting.quiet]).
  ///
  /// The values are read on each call; Windows sends no event when they
  /// change, so call it when the app starts and when it resumes (for
  /// example from `AppLifecycleListener.onResume`), not in a loop. A value
  /// that cannot be read is `unknown`, with the reason in
  /// [WnsToastSetting.error] (also kept in [WnsStatus.lastError]).
  /// [getStatus] reports the same values in [WnsStatus.toastSetting] and
  /// [WnsStatus.userNotificationState]. No Windows App Runtime is needed.
  ///
  /// It also works before the app has shown its first toast (see
  /// [WnsToastNotificationSetting]). [WnsToastSetting.quiet] does not reflect
  /// Do Not Disturb or Focus on Windows 11: Windows has no documented API
  /// for that state (see [WnsQuietState]).
  static Future<WnsToastSetting> getToastSetting() =>
      _platform.getToastSetting();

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

  /// Shows a rich toast built from typed parts (text lines, images, buttons,
  /// text and selection boxes, a progress bar, scenario, audio); see
  /// [WnsToast]. [tag] and [group] work as for [showToast]; a toast with a
  /// progress bar needs a [tag].
  ///
  /// Clicks and input values arrive on [onToastActivatedDetails] (and in
  /// [getInitialActivation] when the click starts the app): the toast's or
  /// the button's `arguments`, and `userInput` keyed by input id.
  ///
  /// Throws a `PlatformException` with code `bad_args` for invalid content,
  /// `unsupported` when toasts are not available or for
  /// [WnsToastScenario.urgent] before Windows 11, and `toast_failed` when
  /// Windows refuses the toast.
  static Future<void> showRichToast(
    WnsToast toast, {
    String? tag,
    String? group,
  }) => _platform.showRichToast(toast, tag: tag, group: group);

  /// Updates the progress bar of a toast shown by [showRichToast] with the
  /// same [tag] (and [group]). Returns `false` when no such toast is shown
  /// any more (the user dismissed it, or it was removed).
  ///
  /// Pass every field again: a field left out keeps its old value or goes
  /// blank, depending on Windows. A `title` or `valueLabel` that the first
  /// toast did not have is not shown. Throws `bad_args` for an invalid tag,
  /// group or value, and `toast_failed` when Windows refuses the update.
  static Future<bool> updateToastProgress({
    required String tag,
    String? group,
    required WnsToastProgress progress,
  }) =>
      _platform.updateToastProgress(tag: tag, group: group, progress: progress);

  /// Schedules a toast for [deliveryTime], which must be in the future.
  ///
  /// The content is [toast], or [xml], or [title]/[body]/[arguments] as for
  /// [showToast]. A progress bar in a scheduled toast shows its first values
  /// only (it cannot be updated). [id] (1 to 16 characters) names it for
  /// [cancelScheduledToasts]; scheduling again with the id of a pending toast
  /// replaces it. [tag] and [group] apply once it is shown.
  ///
  /// Windows shows it even when the app is closed then, under the same app
  /// identity as other toasts, and a click on it reaches the app like any
  /// other toast click (starting it if needed). Windows may show it up to a
  /// few minutes late, and drops it if the user turned the app's
  /// notifications off. Errors: `bad_args`, `unsupported`, `toast_failed`.
  static Future<void> scheduleToast({
    required String id,
    required DateTime deliveryTime,
    WnsToast? toast,
    String? title,
    String? body,
    String? arguments,
    String? xml,
    String? tag,
    String? group,
  }) => _platform.scheduleToast(
    id: id,
    deliveryTime: deliveryTime,
    toast: toast,
    title: title,
    body: body,
    arguments: arguments,
    xml: xml,
    tag: tag,
    group: group,
  );

  /// Cancels pending scheduled toasts that match all of [id], [tag] and
  /// [group] that are given (at least one is needed). Returns how many were
  /// cancelled.
  static Future<int> cancelScheduledToasts({
    String? id,
    String? tag,
    String? group,
  }) => _platform.cancelScheduledToasts(id: id, tag: tag, group: group);

  /// Cancels all of this app's pending scheduled toasts. Returns how many.
  static Future<int> cancelAllScheduledToasts() =>
      _platform.cancelScheduledToasts(all: true);

  /// This app's pending scheduled toasts.
  static Future<List<WnsScheduledToast>> getScheduledToasts() =>
      _platform.getScheduledToasts();

  /// Shows [count] on the app's taskbar button (`99+` above 99); 0 clears
  /// it. Packaged apps (MSIX or sparse package) only: Windows shows badges
  /// only for apps with package identity, so in an unpackaged app this
  /// throws a `PlatformException` with code `unsupported`. Other errors:
  /// `bad_args` (negative count), `badge_failed`.
  static Future<void> setBadgeCount(int count) =>
      _platform.setBadgeCount(count);

  /// Shows [glyph] on the app's taskbar button; [WnsBadgeGlyph.none] clears
  /// it. Packaged apps only, as for [setBadgeCount].
  static Future<void> setBadgeGlyph(WnsBadgeGlyph glyph) =>
      _platform.setBadgeGlyph(glyph);

  /// Removes the taskbar badge. Packaged apps only, as for [setBadgeCount].
  static Future<void> clearBadge() => _platform.clearBadge();

  /// Whether a click on this app's toasts reaches the running app, and if
  /// not, why ([WnsToastClickSupport.code] and [WnsToastClickSupport.reason],
  /// for logs or a support screen).
  ///
  /// It checks that the process is not elevated, that the toast identity and
  /// the toast activator are registered, that the process AppUserModelID has
  /// not changed since start-up, and (unpackaged) that the registry entries
  /// of the current AppUserModelID point at the activator of this exe.
  static Future<WnsToastClickSupport> getToastClickSupport() =>
      _platform.getToastClickSupport();

  /// Lists, and unless [dryRun] removes, leftover per-user toast
  /// registrations of this exe (unpackaged apps): keys under
  /// `HKCU\Software\Classes\AppUserModelId` whose toast activator starts this
  /// exe but that this process does not use, for example an AppUserModelID
  /// the app used before, and toast activator CLSIDs of this exe that no
  /// AppUserModelID names any more (including those written for plugin
  /// 0.3.x).
  ///
  /// It never touches other programs' keys (the activator must start this
  /// exact exe with the plugin's or the Windows App SDK's toast argument),
  /// the AppUserModelID in use, the one the process would get now, or the
  /// exe's default one. Run it with [dryRun] first and log the result.
  ///
  /// Do not remove while another copy of the same exe runs with a different
  /// AppUserModelID (for example a second profile): its registration looks
  /// stale from here, and its toast clicks would stop working. Toasts
  /// already shown under a removed AppUserModelID lose their click target.
  ///
  /// Throws `unsupported` in a packaged app or when this process has no
  /// toast identity, and `cleanup_failed` when the registry cannot be opened.
  static Future<List<WnsToastRegistration>> cleanUpToastRegistrations({
    bool dryRun = true,
  }) => _platform.cleanUpToastRegistrations(dryRun: dryRun);

  /// Raw (`wns/raw`) payloads received while the app runs, decoded as UTF-8.
  static Stream<String> get onRawMessage => _platform.onRawMessage;

  /// Whether a toast click brings the app window to the front (on by
  /// default). Applies to clicks in a running app; a click that starts the
  /// closed app is left to the runner, as before.
  ///
  /// Windows lets the app take the foreground only during the click itself,
  /// so the plugin restores the window (when minimized or hidden) and calls
  /// `SetForegroundWindow` before the click reaches [onToastActivated].
  /// Calling `show()`/`focus()` from Dart after the event is too late: Windows
  /// then only flashes the taskbar button.
  ///
  /// Windows can still refuse the foreground, for example under Focus
  /// Assist, with a full-screen app or after recent input in another app (on
  /// Windows Server 2025, banner and Action Center clicks were refused). The
  /// window is then restored and shown without activation, its taskbar button
  /// flashes, and [WnsToastActivation.bringToFront] of the click reports
  /// `refused`.
  ///
  /// Turn it off when the app decides itself what a click shows. For a
  /// single action that needs no UI, use [WnsToastButton.background]
  /// instead: it never brings the window forward, whatever this setting.
  /// In hand-written toast XML, `activationType="background"` alone cannot
  /// be told apart from a click (Windows calls the same activator); start
  /// the `arguments` with [backgroundArgumentsPrefix] to mark it. The value
  /// is per process and is not stored: set it on every start. See
  /// [WnsStatus.bringToFrontOnToastClick] and [WnsStatus.bringToFrontResult].
  static Future<void> setBringToFrontOnToastClick(bool enabled) =>
      _platform.setBringToFrontOnToastClick(enabled);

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
