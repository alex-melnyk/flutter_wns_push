import 'package:flutter/foundation.dart';
import 'package:flutter/services.dart';

import 'flutter_wns_push_platform_interface.dart';
import 'src/models.dart';

/// [FlutterWnsPushPlatform] implementation backed by platform channels.
class MethodChannelFlutterWnsPush extends FlutterWnsPushPlatform {
  @visibleForTesting
  final methodChannel = const MethodChannel('flutter_wns_push');

  @visibleForTesting
  final rawEventChannel = const EventChannel('flutter_wns_push/raw');

  @visibleForTesting
  final toastEventChannel = const EventChannel('flutter_wns_push/toast');

  Stream<String>? _raw;
  Stream<WnsToastActivation>? _toast;

  @override
  Future<bool> isSupported() async {
    try {
      return await methodChannel.invokeMethod<bool>('isSupported') ?? false;
    } on MissingPluginException {
      // Not running on Windows.
      return false;
    }
  }

  @override
  Future<WnsStatus> getStatus() async {
    final map = await methodChannel.invokeMapMethod<String, Object?>(
      'getStatus',
    );
    return WnsStatus.fromMap(map ?? const {});
  }

  @override
  Future<WnsChannel> createChannel(String remoteId) async {
    final map = await methodChannel.invokeMapMethod<String, Object?>(
      'createChannel',
      {'remoteId': remoteId},
    );
    return WnsChannel.fromMap(map!);
  }

  @override
  Future<void> unregister() => methodChannel.invokeMethod<void>('unregister');

  @override
  Future<WnsActivation> getInitialActivation() async {
    final map = await methodChannel.invokeMapMethod<String, Object?>(
      'getInitialActivation',
    );
    return WnsActivation.fromMap(map ?? const {});
  }

  @override
  Future<void> showToast({
    String? title,
    String? body,
    String? arguments,
    String? xml,
    String? tag,
    String? group,
  }) => methodChannel.invokeMethod<void>('showToast', {
    'title': ?title,
    'body': ?body,
    'arguments': ?arguments,
    'xml': ?xml,
    'tag': ?tag,
    'group': ?group,
  });

  @override
  Future<void> removeToast({required String tag, String? group}) =>
      methodChannel.invokeMethod<void>('removeToast', {
        'tag': tag,
        'group': ?group,
      });

  @override
  Future<void> removeToastGroup(String group) =>
      methodChannel.invokeMethod<void>('removeToastGroup', {'group': group});

  @override
  Future<void> removeAllToasts() =>
      methodChannel.invokeMethod<void>('removeAllToasts');

  @override
  Future<bool> setToastIdentity({
    required String displayName,
    required String iconPath,
  }) async =>
      await methodChannel.invokeMethod<bool>('setToastIdentity', {
        'displayName': displayName,
        'iconPath': iconPath,
      }) ??
      false;

  @override
  Stream<String> get onRawMessage => _raw ??= rawEventChannel
      .receiveBroadcastStream()
      .map((event) => decodePayload(event as Uint8List));

  @override
  Stream<WnsToastActivation> get onToastActivatedDetails =>
      _toast ??= toastEventChannel.receiveBroadcastStream().map(
        (event) =>
            WnsToastActivation.fromMap((event as Map).cast<String, Object?>()),
      );
}
