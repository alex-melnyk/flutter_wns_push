import 'package:flutter/foundation.dart';
import 'package:flutter/services.dart';

import 'flutter_wns_push_platform_interface.dart';
import 'src/models.dart';
import 'src/toast.dart';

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
  Future<void> showRichToast(WnsToast toast, {String? tag, String? group}) =>
      methodChannel.invokeMethod<void>('showToast', {
        'toast': toast.toMap(),
        'tag': ?tag,
        'group': ?group,
      });

  @override
  Future<bool> updateToastProgress({
    required String tag,
    String? group,
    required WnsToastProgress progress,
  }) async =>
      await methodChannel.invokeMethod<bool>('updateToastProgress', {
        'tag': tag,
        'group': ?group,
        'progress': progress.toMap(),
      }) ??
      false;

  @override
  Future<void> scheduleToast({
    required String id,
    required DateTime deliveryTime,
    WnsToast? toast,
    String? title,
    String? body,
    String? arguments,
    String? xml,
    String? tag,
    String? group,
  }) => methodChannel.invokeMethod<void>('scheduleToast', {
    'id': id,
    'deliveryTimeMs': deliveryTime.millisecondsSinceEpoch,
    if (toast != null) 'toast': toast.toMap(),
    'title': ?title,
    'body': ?body,
    'arguments': ?arguments,
    'xml': ?xml,
    'tag': ?tag,
    'group': ?group,
  });

  @override
  Future<int> cancelScheduledToasts({
    String? id,
    String? tag,
    String? group,
    bool all = false,
  }) async =>
      await methodChannel.invokeMethod<int>('cancelScheduledToasts', {
        'id': ?id,
        'tag': ?tag,
        'group': ?group,
        if (all) 'all': true,
      }) ??
      0;

  @override
  Future<List<WnsScheduledToast>> getScheduledToasts() async {
    final list =
        await methodChannel.invokeListMethod<Object?>('getScheduledToasts') ??
        const [];
    return [
      for (final item in list)
        WnsScheduledToast.fromMap((item! as Map).cast<String, Object?>()),
    ];
  }

  @override
  Future<void> setBadgeCount(int count) =>
      methodChannel.invokeMethod<void>('setBadge', {'count': count});

  @override
  Future<void> setBadgeGlyph(WnsBadgeGlyph glyph) =>
      methodChannel.invokeMethod<void>('setBadge', {'glyph': glyph.name});

  @override
  Future<void> clearBadge() => methodChannel.invokeMethod<void>('clearBadge');

  @override
  Future<void> setBringToFrontOnToastClick(bool enabled) => methodChannel
      .invokeMethod<void>('setBringToFrontOnToastClick', {'enabled': enabled});

  @override
  Future<WnsToastSetting> getToastSetting() async {
    final map = await methodChannel.invokeMapMethod<String, Object?>(
      'getToastSetting',
    );
    return WnsToastSetting.fromMap(map ?? const {});
  }

  @override
  Future<bool> showHeldWindow() async =>
      await methodChannel.invokeMethod<bool>('showHeldWindow') ?? false;

  @override
  Future<WnsToastClickSupport> getToastClickSupport() async {
    final map = await methodChannel.invokeMapMethod<String, Object?>(
      'getToastClickSupport',
    );
    return WnsToastClickSupport.fromMap(map ?? const {});
  }

  @override
  Future<List<WnsToastRegistration>> cleanUpToastRegistrations({
    bool dryRun = true,
  }) async {
    final list =
        await methodChannel.invokeListMethod<Object?>(
          'cleanUpToastRegistrations',
          {'dryRun': dryRun},
        ) ??
        const [];
    return [
      for (final item in list)
        WnsToastRegistration.fromMap((item! as Map).cast<String, Object?>()),
    ];
  }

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
