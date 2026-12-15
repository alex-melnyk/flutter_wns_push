import 'package:plugin_platform_interface/plugin_platform_interface.dart';

import 'flutter_wns_push_method_channel.dart';
import 'src/models.dart';
import 'src/toast.dart';

/// The interface that platform implementations of `flutter_wns_push` extend.
abstract class FlutterWnsPushPlatform extends PlatformInterface {
  FlutterWnsPushPlatform() : super(token: _token);

  static final Object _token = Object();

  static FlutterWnsPushPlatform _instance = MethodChannelFlutterWnsPush();

  /// The default instance of [FlutterWnsPushPlatform] to use.
  static FlutterWnsPushPlatform get instance => _instance;

  static set instance(FlutterWnsPushPlatform instance) {
    PlatformInterface.verifyToken(instance, _token);
    _instance = instance;
  }

  Future<bool> isSupported() => throw UnimplementedError();

  Future<WnsStatus> getStatus() => throw UnimplementedError();

  Future<WnsChannel> createChannel(String remoteId) =>
      throw UnimplementedError();

  Future<void> unregister() => throw UnimplementedError();

  Future<WnsActivation> getInitialActivation() => throw UnimplementedError();

  Future<void> showToast({
    String? title,
    String? body,
    String? arguments,
    String? xml,
    String? tag,
    String? group,
  }) => throw UnimplementedError();

  Future<void> removeToast({required String tag, String? group}) =>
      throw UnimplementedError();

  Future<void> removeToastGroup(String group) => throw UnimplementedError();

  Future<void> removeAllToasts() => throw UnimplementedError();

  Future<bool> setToastIdentity({
    required String displayName,
    required String iconPath,
  }) => throw UnimplementedError();

  Future<void> showRichToast(WnsToast toast, {String? tag, String? group}) =>
      throw UnimplementedError();

  Future<bool> updateToastProgress({
    required String tag,
    String? group,
    required WnsToastProgress progress,
  }) => throw UnimplementedError();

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
  }) => throw UnimplementedError();

  Future<int> cancelScheduledToasts({
    String? id,
    String? tag,
    String? group,
    bool all = false,
  }) => throw UnimplementedError();

  Future<List<WnsScheduledToast>> getScheduledToasts() =>
      throw UnimplementedError();

  Future<void> setBadgeCount(int count) => throw UnimplementedError();

  Future<void> setBadgeGlyph(WnsBadgeGlyph glyph) => throw UnimplementedError();

  Future<void> clearBadge() => throw UnimplementedError();

  Future<void> setBringToFrontOnToastClick(bool enabled) =>
      throw UnimplementedError();

  Future<WnsToastSetting> getToastSetting() => throw UnimplementedError();

  Future<bool> showHeldWindow() => throw UnimplementedError();

  Future<WnsToastClickSupport> getToastClickSupport() =>
      throw UnimplementedError();

  Future<List<WnsToastRegistration>> cleanUpToastRegistrations({
    bool dryRun = true,
  }) => throw UnimplementedError();

  Stream<String> get onRawMessage => throw UnimplementedError();

  Stream<WnsToastActivation> get onToastActivatedDetails =>
      throw UnimplementedError();
}
