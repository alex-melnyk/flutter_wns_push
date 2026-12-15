import 'dart:typed_data';

import 'dart:convert';

/// A WNS push channel.
class WnsChannel {
  const WnsChannel({required this.uri, required this.expiresAt});

  factory WnsChannel.fromMap(Map<String, Object?> map) => WnsChannel(
    uri: map['uri']! as String,
    expiresAt: DateTime.fromMillisecondsSinceEpoch(
      map['expiresAtMs']! as int,
      isUtc: true,
    ),
  );

  /// The URI the server POSTs notifications to. Send it to your backend.
  final String uri;

  /// When WNS stops accepting the URI (about 30 days). Request a new channel
  /// before then, for example on every app start.
  final DateTime expiresAt;

  @override
  String toString() => 'WnsChannel($uri, expires $expiresAt)';
}

/// A click on a toast (or a button in it).
class WnsToastActivation {
  const WnsToastActivation({
    required this.arguments,
    this.userInput = const {},
    this.bringToFront = '',
    this.bringToFrontError = '',
    this.foregroundApp = '',
    this.windowBefore = '',
    this.windowAfter = '',
    this.background = false,
  });

  factory WnsToastActivation.fromMap(Map<String, Object?> map) {
    String text(String key) {
      final value = map[key];
      return value is String ? value : '';
    }

    return WnsToastActivation(
      arguments: map['arguments'] as String? ?? '',
      userInput: (map['userInput'] as Map?)?.cast<String, String>() ?? const {},
      bringToFront: text('bringToFront'),
      bringToFrontError: text('bringToFrontError'),
      foregroundApp: text('foregroundApp'),
      windowBefore: text('windowBefore'),
      windowAfter: text('windowAfter'),
      background: map['background'] == true,
    );
  }

  /// `true` for a background activation: a `WnsToastButton.background`
  /// button, or toast XML whose arguments start with
  /// `FlutterWnsPush.backgroundArgumentsPrefix`. The window was not brought
  /// forward ([bringToFront] is `skipped`). In
  /// `FlutterWnsPush.getInitialActivation()` it means the press started the
  /// app and the window is kept hidden; see `WnsToastButton.background`.
  final bool background;

  /// The toast's `launch` attribute, or the clicked button's `arguments`.
  final String arguments;

  /// Values of input fields in the toast, keyed by input id.
  final Map<String, String> userInput;

  /// What this click did to the app window, as in
  /// [WnsStatus.bringToFrontResult]: `brought`, `refused`, `notShown`,
  /// `disabled`, `coldStart`, `noWindow` or `skipped` (a [background]
  /// activation). Empty when not reported.
  final String bringToFront;

  /// The error of a refused `SetForegroundWindow` (like `0x80070005`), empty otherwise.
  final String bringToFrontError;

  /// Exe file name of the app that was in the foreground when the click
  /// arrived, for diagnostics. Empty when unknown.
  final String foregroundApp;

  /// The app window's state when the click arrived, for diagnostics:
  /// `shown`, `minimized`, `hidden` or `none`. Empty when not reported.
  final String windowBefore;

  /// The app window's state after the click was handled, as
  /// [windowBefore]. When the foreground is refused, the plugin still
  /// restores and shows the window without activating it, so this is
  /// normally `shown`.
  final String windowAfter;

  @override
  String toString() {
    final extra = [
      if (background) 'background',
      if (bringToFront.isNotEmpty)
        'front=$bringToFront'
            '${bringToFrontError.isEmpty ? '' : ' $bringToFrontError'}',
    ];
    return extra.isEmpty
        ? 'WnsToastActivation($arguments, $userInput)'
        : 'WnsToastActivation($arguments, $userInput, ${extra.join(', ')})';
  }
}

/// How the process was started.
enum WnsActivationKind { launch, push, toast, unknown }

/// What started the process; see [WnsActivationKind].
class WnsActivation {
  const WnsActivation({required this.kind, this.payload, this.toast});

  factory WnsActivation.fromMap(Map<String, Object?> map) {
    final kind = WnsActivationKind.values.firstWhere(
      (k) => k.name == map['kind'],
      orElse: () => WnsActivationKind.unknown,
    );
    final payload = map['payload'];
    return WnsActivation(
      kind: kind,
      payload: payload is Uint8List ? decodePayload(payload) : null,
      toast: kind == WnsActivationKind.toast
          ? WnsToastActivation.fromMap(map)
          : null,
    );
  }

  final WnsActivationKind kind;

  /// Raw payload, when [kind] is [WnsActivationKind.push].
  final String? payload;

  /// Toast click, when [kind] is [WnsActivationKind.toast].
  final WnsToastActivation? toast;

  @override
  String toString() => 'WnsActivation(${kind.name}, $payload, $toast)';
}

/// Diagnostic state of the native side.
class WnsStatus {
  const WnsStatus(this.values);

  factory WnsStatus.fromMap(Map<String, Object?> map) =>
      WnsStatus(Map.unmodifiable(map));

  final Map<String, Object?> values;

  /// Windows App SDK (Foundation) package version the plugin was built with.
  String? get windowsAppSdk => values['windowsAppSdk'] as String?;

  /// HRESULT of MddBootstrapInitialize2, e.g. `0x00000000`. Packaged
  /// processes do not call it and report `0x00000000`.
  String? get bootstrapResult => values['bootstrapResult'] as String?;

  /// `true` when the Windows App Runtime was bootstrapped for this process:
  /// [bootstrapResult] is a success (a packaged process counts as bootstrapped).
  /// When it is `false`, push stays unavailable until the app restarts.
  bool get bootstrapped => values['bootstrapped'] == true;

  /// `true` when the process has package identity (MSIX or a sparse package).
  /// Then the manifest declares the Windows App Runtime dependency and the
  /// bootstrapper is not used.
  bool get packaged => values['packaged'] == true;

  /// Package Family Name of a packaged process, empty otherwise. It depends on
  /// the package name and the publisher. No mapping request to Microsoft is
  /// needed when the same Microsoft Entra app creates the channel and sends
  /// the push.
  String get packageFamilyName => values['packageFamilyName'] as String? ?? '';

  /// `packaged` or `bootstrapper`.
  String? get runtimeMode => values['runtimeMode'] as String?;

  /// `true` when the Windows App Runtime reports that push is supported in
  /// this process. It is `false` when the runtime is missing or its Singleton
  /// package is missing; see [pushUnsupportedReason].
  bool get pushSupported => values['pushSupported'] == true;

  /// `true` when the plugin registered the process for push. It turns `true`
  /// when the registration succeeds, also if the runtime was installed while
  /// the app ran.
  bool get pushRegistered => values['pushRegistered'] == true;

  /// Why push is unsupported although the runtime was found, empty otherwise.
  /// For example "Windows App Runtime Singleton package missing (0x80040154)"
  /// when only the runtime's framework package is installed. Then
  /// `isSupported()` is `false` and `createChannel` fails with `unsupported`.
  String get pushUnsupportedReason =>
      values['pushUnsupportedReason'] as String? ?? '';

  /// `true` when toasts can be shown: [toastBackend] is not `none`.
  bool get toastRegistered => values['toastRegistered'] == true;

  /// The API that shows and removes toasts: `classic` (the
  /// `Windows.UI.Notifications` API of Windows, no Windows App Runtime
  /// needed) or `none` (toasts are not available; see [lastError]).
  String get toastBackend => values['toastBackend'] as String? ?? 'none';

  /// The AppUserModelID that toasts are shown and removed under, empty when
  /// none could be determined. For an unpackaged app it is the process's
  /// explicit AppUserModelID when the app set one, otherwise the per-exe ID
  /// that the Windows App SDK also uses (a GUID).
  String get appUserModelId => values['appUserModelId'] as String? ?? '';

  /// The AppUserModelID the process would get now: the explicit one if the
  /// app set one, otherwise the per-exe ID. It differs from [appUserModelId]
  /// when the app (or a library it uses) changed the process AppUserModelID
  /// after the plugin loaded; see [appUserModelIdChanged].
  String get currentAppUserModelId =>
      values['currentAppUserModelId'] as String? ?? '';

  /// `true` when the process AppUserModelID changed after the plugin loaded
  /// (`SetCurrentProcessExplicitAppUserModelID`). Local toasts keep
  /// [appUserModelId], but toasts that Windows shows under the new ID (for
  /// example from a `wns/toast` push) have another name, and clicks on them
  /// do not reach the app. `createChannel` also puts a warning about it in
  /// [lastError].
  bool get appUserModelIdChanged => values['appUserModelIdChanged'] == true;

  /// CLSID (`{...}`) of the COM toast activator, empty when unknown. For an
  /// unpackaged app the plugin derives it from [appUserModelId]; for a
  /// packaged app it is the manifest's `ToastActivatorCLSID`.
  String get toastActivatorClsid =>
      values['toastActivatorClsid'] as String? ?? '';

  /// `true` when the toast activator is registered in this process, so toast
  /// clicks reach `FlutterWnsPush.onToastActivated`.
  bool get toastActivatorRegistered =>
      values['toastActivatorRegistered'] == true;

  /// The toast display name registered for [appUserModelId]: the default
  /// name, or the one set by `FlutterWnsPush.setToastIdentity` (in this run or
  /// an earlier one). Empty for a packaged app (the manifest holds it).
  String get toastDisplayName => values['toastDisplayName'] as String? ?? '';

  /// The toast icon file registered for [appUserModelId] (`IconUri`), empty
  /// for a packaged app or when none is registered.
  String get toastIconUri => values['toastIconUri'] as String? ?? '';

  /// Whether a toast click brings the app window to the front; see
  /// `FlutterWnsPush.setBringToFrontOnToastClick`. `true` by default.
  bool get bringToFrontOnToastClick {
    final value = values['bringToFrontOnToastClick'];
    return value is bool ? value : true;
  }

  /// What happened to the app window on the latest toast click: `none` (no
  /// click yet), `brought` (it is the foreground window), `refused` (shown, but
  /// Windows did not let it take the foreground and only flashed the taskbar
  /// button), `notShown` (it did not become visible and restored in time),
  /// `disabled`, `coldStart` (the click started the app), `noWindow` (no
  /// window, or it was closed during the click) or `skipped` (a background
  /// activation, which leaves the window alone). Each
  /// click also reports it in [WnsToastActivation.bringToFront].
  String get bringToFrontResult {
    final value = values['bringToFrontResult'];
    return value is String ? value : 'none';
  }

  /// `true` while the plugin keeps the app window hidden: during a toast
  /// cold start until the click is known, and after a background one until
  /// a click brings the window forward or the app calls
  /// `FlutterWnsPush.showHeldWindow`.
  bool get windowHeld => values['windowHeld'] == true;

  /// The toast setting read when the status was taken, as
  /// [WnsToastSetting.setting]; `unknown` when missing.
  WnsToastNotificationSetting get toastSetting =>
      WnsToastNotificationSetting.fromName(values['toastSetting']);

  /// The user's notification state read when the status was taken, as
  /// [WnsToastSetting.quiet]; `unknown` when missing.
  WnsQuietState get userNotificationState =>
      WnsQuietState.fromName(values['userNotificationState']);

  /// Last native error, empty when none.
  String get lastError => values['lastError'] as String? ?? '';

  @override
  String toString() => 'WnsStatus($values)';
}

/// Whether Windows shows this app's toasts at all
/// (`ToastNotifier.Setting` for the app's AppUserModelID).
///
/// Before the app has shown its first toast, Windows has no per-app entry
/// and `ToastNotifier.Setting` fails with `0x80070490`. The app's own switch
/// is then at its default (on), so the plugin reports [enabled], or
/// [disabledForUser] / [disabledByGroupPolicy] when notifications are off
/// for all apps (`ToastEnabled` = 0 under
/// `HKCU\Software\Microsoft\Windows\CurrentVersion\PushNotifications`, or
/// the "Turn off toast notifications" policy).
enum WnsToastNotificationSetting {
  /// Toasts are shown (banners still depend on [WnsQuietState]).
  enabled,

  /// The user turned off notifications for this app (Settings > System >
  /// Notifications, or "Turn off all notifications" on a toast).
  disabledForApplication,

  /// The user turned off notifications for all apps.
  disabledForUser,

  /// A group policy turned off notifications.
  disabledByGroupPolicy,

  /// The app's manifest turned off toasts (packaged apps, `ToastCapable`
  /// false).
  disabledByManifest,

  /// The setting could not be read (see [WnsToastSetting.error]), or the
  /// platform reported a value this version does not know.
  unknown;

  /// The enum value named [name], or [unknown].
  static WnsToastNotificationSetting fromName(Object? name) =>
      values.firstWhere((v) => v.name == name, orElse: () => unknown);
}

/// Whether the user can be disturbed now (`SHQueryUserNotificationState`):
/// full-screen apps, presentation mode, a locked PC.
///
/// It does **not** reflect Do Not Disturb or Focus on Windows 11 (and
/// Windows Server 2025): with Do Not Disturb on, it still reports [none].
/// Windows has no documented API that reads the Do Not Disturb state
/// (`FocusSessionManager` reports Focus sessions only, and Microsoft notes
/// that Do Not Disturb can be on without one), and the plugin does not use
/// undocumented ones. So [none] does not promise that a banner is shown.
enum WnsQuietState {
  /// Notifications are accepted (`QUNS_ACCEPTS_NOTIFICATIONS`).
  none,

  /// The user is away or busy: the PC is locked, the screen saver runs,
  /// another user session is active (`QUNS_NOT_PRESENT`), or Windows
  /// reports busy (`QUNS_BUSY`, for example a full-screen app).
  busy,

  /// A full-screen Direct3D game or a full-screen Store app runs
  /// (`QUNS_RUNNING_D3D_FULL_SCREEN`, `QUNS_APP`).
  fullScreen,

  /// Presentation mode is on (`QUNS_PRESENTATION_MODE`).
  presentation,

  /// Quiet time (`QUNS_QUIET_TIME`). Older Windows used it for the first
  /// hour after the user first signs in, and some Windows 10 builds for
  /// Focus Assist. Windows 11 Do Not Disturb does not report it.
  quietTime,

  /// The state could not be read, or the platform reported a value this
  /// version does not know.
  unknown;

  /// The enum value named [name], or [unknown].
  static WnsQuietState fromName(Object? name) =>
      values.firstWhere((v) => v.name == name, orElse: () => unknown);
}

/// The app's toast setting and the user's notification state; see
/// `FlutterWnsPush.getToastSetting`.
///
/// Read it when the app starts and when it resumes: Windows sends no event
/// when either changes.
class WnsToastSetting {
  const WnsToastSetting({
    required this.setting,
    required this.quiet,
    this.error = '',
  });

  factory WnsToastSetting.fromMap(Map<String, Object?> map) => WnsToastSetting(
    setting: WnsToastNotificationSetting.fromName(map['setting']),
    quiet: WnsQuietState.fromName(map['quiet']),
    error: map['error'] as String? ?? '',
  );

  /// Whether Windows shows this app's toasts at all.
  final WnsToastNotificationSetting setting;

  /// Whether Windows shows banners now or only puts toasts in the
  /// notification center.
  final WnsQuietState quiet;

  /// Why a value is [WnsToastNotificationSetting.unknown] or
  /// [WnsQuietState.unknown], empty otherwise.
  final String error;

  /// `true` when the app's toasts are enabled ([setting] is
  /// [WnsToastNotificationSetting.enabled]).
  bool get enabled => setting == WnsToastNotificationSetting.enabled;

  @override
  String toString() =>
      'WnsToastSetting(${setting.name}, ${quiet.name}'
      '${error.isEmpty ? '' : ', $error'})';
}

/// Raw WNS payloads are bytes; senders in practice use UTF-8 text.
String decodePayload(Uint8List bytes) =>
    utf8.decode(bytes, allowMalformed: true);

/// Whether clicks on this app's toasts reach the running app; see
/// `FlutterWnsPush.getToastClickSupport`.
class WnsToastClickSupport {
  const WnsToastClickSupport(this.values);

  factory WnsToastClickSupport.fromMap(Map<String, Object?> map) =>
      WnsToastClickSupport(Map.unmodifiable(map));

  final Map<String, Object?> values;

  /// `true` when a toast click reaches this process.
  bool get ready => values['ready'] == true;

  /// Why not, as a stable code: `ok`, `elevated`, `notRegistered`,
  /// `activatorNotServed`, `appUserModelIdChanged`, `activatorMissing`,
  /// `activatorMismatch` or `activatorPathMismatch`.
  String get code => values['code'] as String? ?? '';

  /// A sentence for logs or support: what is wrong and what it causes.
  String get reason => values['reason'] as String? ?? '';

  /// The AppUserModelID used since start-up.
  String get appUserModelId => values['appUserModelId'] as String? ?? '';

  /// The AppUserModelID the process would get now.
  String get currentAppUserModelId =>
      values['currentAppUserModelId'] as String? ?? '';

  /// The toast activator CLSID this process serves.
  String get servedClsid => values['servedClsid'] as String? ?? '';

  /// The CustomActivator registered for [currentAppUserModelId] (unpackaged).
  String get registeredClsid => values['registeredClsid'] as String? ?? '';

  @override
  String toString() => 'WnsToastClickSupport($code: $reason)';
}

/// A leftover per-user toast registration of this exe; see
/// `FlutterWnsPush.cleanUpToastRegistrations`.
class WnsToastRegistration {
  const WnsToastRegistration({
    required this.appUserModelId,
    required this.clsid,
    this.displayName = '',
    this.legacy = false,
    this.removesClsid = false,
    this.removed = false,
    this.error = '',
  });

  factory WnsToastRegistration.fromMap(Map<String, Object?> map) =>
      WnsToastRegistration(
        appUserModelId: map['appUserModelId'] as String? ?? '',
        clsid: map['clsid'] as String? ?? '',
        displayName: map['displayName'] as String? ?? '',
        legacy: map['legacy'] == true,
        removesClsid: map['removesClsid'] == true,
        removed: map['removed'] == true,
        error: map['error'] as String? ?? '',
      );

  /// The AppUserModelID key, empty for an activator CLSID that no
  /// AppUserModelID names any more.
  final String appUserModelId;

  /// The toast activator CLSID (`{...}`).
  final String clsid;

  /// The `DisplayName` of the AppUserModelID key (the app name that toasts
  /// show), empty when it has none.
  final String displayName;

  /// Written by the Windows App SDK for plugin 0.3.x and earlier.
  final bool legacy;

  /// Whether the CLSID key is removed too (no other registration names it).
  final bool removesClsid;

  /// Whether it was removed (always `false` in a dry run).
  final bool removed;

  /// Why it was kept, when it was.
  final String error;

  @override
  String toString() =>
      'WnsToastRegistration($appUserModelId, $clsid, removed: $removed'
      '${error.isEmpty ? '' : ', $error'})';
}

/// A toast waiting to be shown; see `FlutterWnsPush.getScheduledToasts`.
class WnsScheduledToast {
  const WnsScheduledToast({
    required this.id,
    required this.deliveryTime,
    this.tag = '',
    this.group = '',
  });

  factory WnsScheduledToast.fromMap(Map<String, Object?> map) =>
      WnsScheduledToast(
        id: map['id'] as String? ?? '',
        deliveryTime: DateTime.fromMillisecondsSinceEpoch(
          (map['deliveryTimeMs'] as int?) ?? 0,
          isUtc: true,
        ),
        tag: map['tag'] as String? ?? '',
        group: map['group'] as String? ?? '',
      );

  final String id;

  /// When Windows shows it (UTC).
  final DateTime deliveryTime;
  final String tag;
  final String group;

  @override
  String toString() => 'WnsScheduledToast($id at $deliveryTime)';
}

/// The glyphs a taskbar badge can show.
enum WnsBadgeGlyph {
  none,
  activity,
  alarm,
  alert,
  attention,
  available,
  away,
  busy,
  error,
  newMessage,
  paused,
  playing,
  unavailable,
}
