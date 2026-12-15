import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:flutter_wns_push/flutter_wns_push.dart';
import 'package:flutter_wns_push/flutter_wns_push_method_channel.dart';
import 'package:flutter_wns_push/flutter_wns_push_platform_interface.dart';

void main() {
  TestWidgetsFlutterBinding.ensureInitialized();

  final messenger =
      TestDefaultBinaryMessengerBinding.instance.defaultBinaryMessenger;
  late MethodChannelFlutterWnsPush platform;
  final calls = <MethodCall>[];
  Future<Object?> Function(MethodCall call)? handler;

  setUp(() {
    platform = MethodChannelFlutterWnsPush();
    FlutterWnsPushPlatform.instance = platform;
    calls.clear();
    handler = null;
    messenger.setMockMethodCallHandler(platform.methodChannel, (call) async {
      calls.add(call);
      return handler?.call(call);
    });
  });

  tearDown(() {
    messenger.setMockMethodCallHandler(platform.methodChannel, null);
    messenger.setMockStreamHandler(platform.toastEventChannel, null);
  });

  group('WnsToastButton.background', () {
    test('toMap sends kind, content, arguments, input and image', () {
      const button = WnsToastButton.background(
        'Decline',
        arguments: 'action=decline',
        inputId: 'note',
        image: r'C:\decline.png',
      );
      expect(button.kind, 'background');
      expect(button.toMap(), {
        'kind': 'background',
        'content': 'Decline',
        'arguments': 'action=decline',
        'inputId': 'note',
        'image': r'C:\decline.png',
      });
    });

    test('arguments default to empty and are always sent', () {
      expect(const WnsToastButton.background('Later').toMap(), {
        'kind': 'background',
        'content': 'Later',
        'arguments': '',
      });
    });

    test('the plugin writes no marker in Dart', () {
      final map = const WnsToastButton.background('x', arguments: 'a').toMap();
      expect(map['arguments'], 'a');
    });

    test('a toast with foreground and background buttons', () async {
      const toast = WnsToast(
        texts: ['Incoming call'],
        buttons: [
          WnsToastButton('Accept', arguments: 'action=accept'),
          WnsToastButton.background('Decline', arguments: 'action=decline'),
        ],
      );
      await FlutterWnsPush.showRichToast(toast, tag: 'call');
      expect(calls.single.method, 'showToast');
      final args = calls.single.arguments as Map;
      expect((args['toast'] as Map)['buttons'], [
        {
          'kind': 'foreground',
          'content': 'Accept',
          'arguments': 'action=accept',
        },
        {
          'kind': 'background',
          'content': 'Decline',
          'arguments': 'action=decline',
        },
      ]);
      expect(args['tag'], 'call');
    });

    test('backgroundArgumentsPrefix matches the native marker', () {
      expect(FlutterWnsPush.backgroundArgumentsPrefix, '__wns_background:');
    });
  });

  group('WnsToastActivation.background', () {
    test('true only for a true value', () {
      expect(
        WnsToastActivation.fromMap({
          'arguments': 'a',
          'background': true,
        }).background,
        isTrue,
      );
      expect(
        WnsToastActivation.fromMap({
          'arguments': 'a',
          'background': false,
        }).background,
        isFalse,
      );
      expect(
        WnsToastActivation.fromMap({'arguments': 'a'}).background,
        isFalse,
      );
      expect(
        WnsToastActivation.fromMap({
          'arguments': 'a',
          'background': 'true',
        }).background,
        isFalse,
      );
      expect(const WnsToastActivation(arguments: 'a').background, isFalse);
    });

    test('toString names a background activation', () {
      final a = WnsToastActivation.fromMap({
        'arguments': 'action=decline',
        'background': true,
        'bringToFront': 'skipped',
      });
      expect(
        a.toString(),
        'WnsToastActivation(action=decline, {}, background, front=skipped)',
      );
      expect(
        const WnsToastActivation(arguments: 'x', background: true).toString(),
        'WnsToastActivation(x, {}, background)',
      );
    });

    test('a background press arrives on onToastActivatedDetails', () async {
      messenger.setMockStreamHandler(
        platform.toastEventChannel,
        MockStreamHandler.inline(
          onListen: (arguments, sink) {
            sink.success({
              'arguments': 'action=decline',
              'background': true,
              'bringToFront': 'skipped',
              'windowBefore': 'minimized',
              'windowAfter': 'minimized',
            });
            sink.success({'arguments': 'action=accept', 'background': false});
            sink.endOfStream();
          },
        ),
      );
      final events = await platform.onToastActivatedDetails.toList();
      expect(events.map((e) => e.background), [true, false]);
      expect(events.first.bringToFront, 'skipped');
      expect(events.first.arguments, 'action=decline');
      expect(events.first.windowAfter, 'minimized');
    });

    test('a background cold start in getInitialActivation', () async {
      handler = (_) async => {
        'kind': 'toast',
        'arguments': 'action=decline',
        'userInput': {'note': 'busy'},
        'background': true,
        'bringToFront': 'skipped',
      };
      final activation = await FlutterWnsPush.getInitialActivation();
      expect(calls.single.method, 'getInitialActivation');
      expect(activation.kind, WnsActivationKind.toast);
      expect(activation.toast!.background, isTrue);
      expect(activation.toast!.arguments, 'action=decline');
      expect(activation.toast!.userInput, {'note': 'busy'});
      expect(activation.toast!.bringToFront, 'skipped');
    });
  });

  group('showHeldWindow', () {
    test('calls showHeldWindow without arguments', () async {
      handler = (_) async => true;
      expect(await FlutterWnsPush.showHeldWindow(), isTrue);
      expect(calls.single.method, 'showHeldWindow');
      expect(calls.single.arguments, isNull);
    });

    test('false and null results are false', () async {
      handler = (_) async => false;
      expect(await platform.showHeldWindow(), isFalse);
      handler = (_) async => null;
      expect(await platform.showHeldWindow(), isFalse);
    });
  });

  group('getToastSetting', () {
    test('parses the map', () async {
      handler = (_) async => {
        'setting': 'disabledForApplication',
        'quiet': 'quietTime',
        'error': '',
      };
      final setting = await FlutterWnsPush.getToastSetting();
      expect(calls.single.method, 'getToastSetting');
      expect(calls.single.arguments, isNull);
      expect(
        setting.setting,
        WnsToastNotificationSetting.disabledForApplication,
      );
      expect(setting.quiet, WnsQuietState.quietTime);
      expect(setting.enabled, isFalse);
      expect(setting.error, '');
      expect(
        setting.toString(),
        'WnsToastSetting(disabledForApplication, quietTime)',
      );
    });

    test('every setting name maps to its enum value', () async {
      for (final value in WnsToastNotificationSetting.values) {
        handler = (_) async => {'setting': value.name, 'quiet': 'none'};
        expect((await platform.getToastSetting()).setting, value);
      }
    });

    test('every quiet name maps to its enum value', () async {
      for (final value in WnsQuietState.values) {
        handler = (_) async => {'setting': 'enabled', 'quiet': value.name};
        expect((await platform.getToastSetting()).quiet, value);
      }
    });

    test('enum names match the native side', () {
      expect(WnsToastNotificationSetting.values.map((v) => v.name), [
        'enabled',
        'disabledForApplication',
        'disabledForUser',
        'disabledByGroupPolicy',
        'disabledByManifest',
        'unknown',
      ]);
      expect(WnsQuietState.values.map((v) => v.name), [
        'none',
        'busy',
        'fullScreen',
        'presentation',
        'quietTime',
        'unknown',
      ]);
    });

    test('enabled and the error', () async {
      handler = (_) async => {
        'setting': 'enabled',
        'quiet': 'unknown',
        'error': 'SHQueryUserNotificationState: 0x80004005',
      };
      final setting = await platform.getToastSetting();
      expect(setting.enabled, isTrue);
      expect(setting.quiet, WnsQuietState.unknown);
      expect(setting.error, 'SHQueryUserNotificationState: 0x80004005');
      expect(
        setting.toString(),
        'WnsToastSetting(enabled, unknown, '
        'SHQueryUserNotificationState: 0x80004005)',
      );
    });

    test('unknown, missing or mistyped values are unknown', () async {
      handler = (_) async => {'setting': 'later', 'quiet': 3};
      var setting = await platform.getToastSetting();
      expect(setting.setting, WnsToastNotificationSetting.unknown);
      expect(setting.quiet, WnsQuietState.unknown);
      handler = (_) async => null;
      setting = await platform.getToastSetting();
      expect(setting.setting, WnsToastNotificationSetting.unknown);
      expect(setting.quiet, WnsQuietState.unknown);
      expect(setting.error, '');
    });

    test('PlatformException is passed on', () async {
      handler = (_) async => throw PlatformException(code: 'x');
      expect(platform.getToastSetting(), throwsA(isA<PlatformException>()));
    });
  });

  group('WnsStatus new fields', () {
    test('windowHeld, toastSetting and userNotificationState', () {
      final status = WnsStatus.fromMap({
        'windowHeld': true,
        'toastSetting': 'disabledForUser',
        'userNotificationState': 'presentation',
        'bringToFrontResult': 'skipped',
      });
      expect(status.windowHeld, isTrue);
      expect(status.toastSetting, WnsToastNotificationSetting.disabledForUser);
      expect(status.userNotificationState, WnsQuietState.presentation);
      expect(status.bringToFrontResult, 'skipped');
    });

    test('defaults', () {
      final status = WnsStatus.fromMap(const {});
      expect(status.windowHeld, isFalse);
      expect(status.toastSetting, WnsToastNotificationSetting.unknown);
      expect(status.userNotificationState, WnsQuietState.unknown);
    });
  });
}
