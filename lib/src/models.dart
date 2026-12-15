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
  });

  factory WnsToastActivation.fromMap(Map<String, Object?> map) =>
      WnsToastActivation(
        arguments: map['arguments'] as String? ?? '',
        userInput:
            (map['userInput'] as Map?)?.cast<String, String>() ?? const {},
      );

  /// The toast's `launch` attribute, or the clicked button's `arguments`.
  final String arguments;

  /// Values of input fields in the toast, keyed by input id.
  final Map<String, String> userInput;

  @override
  String toString() => 'WnsToastActivation($arguments, $userInput)';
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

  bool get bootstrapped => values['bootstrapped'] == true;

  /// `true` when the process has package identity (MSIX or a sparse package).
  /// Then the manifest declares the Windows App Runtime dependency and the
  /// bootstrapper is not used.
  bool get packaged => values['packaged'] == true;

  /// Package Family Name of a packaged process, empty otherwise. WNS maps a
  /// packaged app by this name.
  String get packageFamilyName => values['packageFamilyName'] as String? ?? '';

  /// `packaged` or `bootstrapper`.
  String? get runtimeMode => values['runtimeMode'] as String?;

  bool get pushSupported => values['pushSupported'] == true;
  bool get pushRegistered => values['pushRegistered'] == true;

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

  /// CLSID (`{...}`) of the COM toast activator, empty when unknown. For an
  /// unpackaged app the plugin derives it from [appUserModelId]; for a
  /// packaged app it is the manifest's `ToastActivatorCLSID`.
  String get toastActivatorClsid =>
      values['toastActivatorClsid'] as String? ?? '';

  /// `true` when the toast activator is registered in this process, so toast
  /// clicks reach `FlutterWnsPush.onToastActivated`.
  bool get toastActivatorRegistered =>
      values['toastActivatorRegistered'] == true;

  /// Toast display name set by `FlutterWnsPush.setToastIdentity` in this run,
  /// empty otherwise.
  String get toastDisplayName => values['toastDisplayName'] as String? ?? '';

  /// Last native error, empty when none.
  String get lastError => values['lastError'] as String? ?? '';

  @override
  String toString() => 'WnsStatus($values)';
}

/// Raw WNS payloads are bytes; senders in practice use UTF-8 text.
String decodePayload(Uint8List bytes) =>
    utf8.decode(bytes, allowMalformed: true);
