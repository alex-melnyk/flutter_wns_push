import 'dart:convert';
import 'dart:typed_data';

import 'package:flutter_test/flutter_test.dart';
import 'package:flutter_wns_push/flutter_wns_push.dart';

void main() {
  group('decodePayload', () {
    test('decodes UTF-8', () {
      final bytes = Uint8List.fromList(utf8.encode('héllo ✓'));
      expect(decodePayload(bytes), 'héllo ✓');
    });

    test('empty bytes give an empty string', () {
      expect(decodePayload(Uint8List(0)), '');
    });

    test('malformed bytes are replaced, not thrown', () {
      expect(decodePayload(Uint8List.fromList([0x61, 0xFF, 0x62])), 'a�b');
    });
  });

  group('WnsChannel', () {
    test('fromMap parses uri and expiry as UTC', () {
      final channel = WnsChannel.fromMap({
        'uri': 'https://x.notify.windows.com/?token=abc',
        'expiresAtMs': 1700000000123,
      });
      expect(channel.uri, 'https://x.notify.windows.com/?token=abc');
      expect(channel.expiresAt.isUtc, isTrue);
      expect(channel.expiresAt.millisecondsSinceEpoch, 1700000000123);
    });

    test('expiry of zero is the epoch', () {
      final channel = WnsChannel.fromMap({'uri': 'u', 'expiresAtMs': 0});
      expect(channel.expiresAt, DateTime.utc(1970));
    });

    test('toString contains uri and expiry', () {
      final channel = WnsChannel(uri: 'u', expiresAt: DateTime.utc(2030));
      expect(
        channel.toString(),
        'WnsChannel(u, expires ${DateTime.utc(2030)})',
      );
    });

    test('missing uri throws', () {
      expect(
        () => WnsChannel.fromMap({'expiresAtMs': 1}),
        throwsA(isA<TypeError>()),
      );
    });

    test('missing expiry throws', () {
      expect(() => WnsChannel.fromMap({'uri': 'u'}), throwsA(isA<TypeError>()));
    });

    test('expiry of the wrong type throws', () {
      expect(
        () => WnsChannel.fromMap({'uri': 'u', 'expiresAtMs': '1'}),
        throwsA(isA<TypeError>()),
      );
    });
  });

  group('WnsToastActivation', () {
    test('fromMap reads arguments and user input', () {
      final a = WnsToastActivation.fromMap({
        'arguments': 'conversation=42',
        'userInput': {'reply': 'hi'},
      });
      expect(a.arguments, 'conversation=42');
      expect(a.userInput, {'reply': 'hi'});
    });

    test('missing or null fields use defaults', () {
      final a = WnsToastActivation.fromMap({'arguments': null});
      expect(a.arguments, '');
      expect(a.userInput, isEmpty);
      expect(WnsToastActivation.fromMap(const {}).arguments, '');
    });

    test('untyped user input map is cast to Map<String, String>', () {
      final a = WnsToastActivation.fromMap({
        'arguments': 'a',
        'userInput': <Object?, Object?>{'k': 'v'},
      });
      expect(a.userInput, isA<Map<String, String>>());
    });

    test('toString', () {
      const a = WnsToastActivation(arguments: 'x', userInput: {'k': 'v'});
      expect(a.toString(), 'WnsToastActivation(x, {k: v})');
    });

    test('bring-to-front diagnostics', () {
      final a = WnsToastActivation.fromMap({
        'arguments': 'x',
        'bringToFront': 'refused',
        'bringToFrontError': '0x80070005',
        'foregroundApp': 'notepad.exe',
        'windowBefore': 'minimized',
        'windowAfter': 'shown',
      });
      expect(a.windowBefore, 'minimized');
      expect(a.windowAfter, 'shown');
      expect(a.bringToFront, 'refused');
      expect(a.bringToFrontError, '0x80070005');
      expect(a.foregroundApp, 'notepad.exe');
      expect(
        a.toString(),
        'WnsToastActivation(x, {}, front=refused 0x80070005)',
      );
      final old = WnsToastActivation.fromMap({
        'arguments': 'x',
        'bringToFront': 3,
      });
      expect(old.bringToFront, '');
      expect(old.bringToFrontError, '');
      expect(old.foregroundApp, '');
      expect(old.windowBefore, '');
      expect(old.windowAfter, '');
    });
  });

  group('WnsActivation', () {
    test('launch', () {
      final a = WnsActivation.fromMap({'kind': 'launch'});
      expect(a.kind, WnsActivationKind.launch);
      expect(a.payload, isNull);
      expect(a.toast, isNull);
    });

    test('push decodes the payload bytes', () {
      final a = WnsActivation.fromMap({
        'kind': 'push',
        'payload': Uint8List.fromList(utf8.encode('{"a":1}')),
      });
      expect(a.kind, WnsActivationKind.push);
      expect(a.payload, '{"a":1}');
      expect(a.toast, isNull);
    });

    test('push without payload bytes has a null payload', () {
      expect(WnsActivation.fromMap({'kind': 'push'}).payload, isNull);
      // A plain List<int> is not Uint8List and is ignored.
      expect(
        WnsActivation.fromMap({
          'kind': 'push',
          'payload': [1, 2],
        }).payload,
        isNull,
      );
    });

    test('toast carries arguments and input', () {
      final a = WnsActivation.fromMap({
        'kind': 'toast',
        'arguments': 'open',
        'userInput': {'f': 'v'},
      });
      expect(a.kind, WnsActivationKind.toast);
      expect(a.toast!.arguments, 'open');
      expect(a.toast!.userInput, {'f': 'v'});
    });

    test('unknown, missing and null kinds map to unknown', () {
      expect(
        WnsActivation.fromMap({'kind': 'bogus'}).kind,
        WnsActivationKind.unknown,
      );
      expect(WnsActivation.fromMap(const {}).kind, WnsActivationKind.unknown);
      expect(
        WnsActivation.fromMap({'kind': null}).kind,
        WnsActivationKind.unknown,
      );
    });

    test('toString', () {
      expect(
        const WnsActivation(kind: WnsActivationKind.launch).toString(),
        'WnsActivation(launch, null, null)',
      );
    });
  });

  group('WnsStatus', () {
    test('typed getters read the map', () {
      final s = WnsStatus.fromMap({
        'windowsAppSdk': '1.8.0',
        'bootstrapResult': '0x00000000',
        'bootstrapped': true,
        'pushSupported': true,
        'pushRegistered': false,
        'toastRegistered': true,
        'toastDisplayName': 'My App',
        'lastError': 'boom',
      });
      expect(s.windowsAppSdk, '1.8.0');
      expect(s.bootstrapResult, '0x00000000');
      expect(s.bootstrapped, isTrue);
      expect(s.pushSupported, isTrue);
      expect(s.pushRegistered, isFalse);
      expect(s.toastRegistered, isTrue);
      expect(s.toastDisplayName, 'My App');
      expect(s.lastError, 'boom');
    });

    test('packaged process reports its family name', () {
      final s = WnsStatus.fromMap({
        'packaged': true,
        'packageFamilyName': 'Example.App_abc123',
        'runtimeMode': 'packaged',
      });
      expect(s.packaged, isTrue);
      expect(s.packageFamilyName, 'Example.App_abc123');
      expect(s.runtimeMode, 'packaged');
    });

    test('unpackaged process and old native sides', () {
      final s = WnsStatus.fromMap({'runtimeMode': 'bootstrapper'});
      expect(s.packaged, isFalse);
      expect(s.packageFamilyName, '');
      expect(s.runtimeMode, 'bootstrapper');
      expect(WnsStatus.fromMap(const {}).packaged, isFalse);
      expect(WnsStatus.fromMap(const {}).runtimeMode, isNull);
    });

    test('empty map gives safe defaults', () {
      final s = WnsStatus.fromMap(const {});
      expect(s.windowsAppSdk, isNull);
      expect(s.bootstrapResult, isNull);
      expect(s.bootstrapped, isFalse);
      expect(s.pushSupported, isFalse);
      expect(s.pushRegistered, isFalse);
      expect(s.toastRegistered, isFalse);
      expect(s.toastDisplayName, '');
      expect(s.toastBackend, 'none');
      expect(s.appUserModelId, '');
      expect(s.toastActivatorClsid, '');
      expect(s.toastActivatorRegistered, isFalse);
      expect(s.lastError, '');
    });

    test('classic toast backend fields', () {
      final s = WnsStatus.fromMap({
        'toastBackend': 'classic',
        'toastRegistered': true,
        'appUserModelId': '{0A1B2C3D-4E5F-0607-0809-AABBCCDDEEFF}',
        'toastActivatorClsid': '{11111111-2222-5333-8444-555555555555}',
        'toastActivatorRegistered': true,
        'pushSupported': false,
      });
      expect(s.toastBackend, 'classic');
      expect(s.toastRegistered, isTrue);
      expect(s.appUserModelId, '{0A1B2C3D-4E5F-0607-0809-AABBCCDDEEFF}');
      expect(s.toastActivatorClsid, '{11111111-2222-5333-8444-555555555555}');
      expect(s.toastActivatorRegistered, isTrue);
      // Toasts work without push (no Windows App Runtime).
      expect(s.pushSupported, isFalse);
    });

    test('push unsupported reason and registered toast identity', () {
      final s = WnsStatus.fromMap({
        'bootstrapped': true,
        'pushSupported': true,
        'pushRegistered': false,
        'pushUnsupportedReason':
            'Windows App Runtime Singleton package missing (0x80040154)',
        'toastDisplayName': 'WNS Push Example',
        'toastIconUri': r'C:\App\data\icon.ico',
      });
      expect(
        s.pushUnsupportedReason,
        'Windows App Runtime Singleton package missing (0x80040154)',
      );
      expect(s.toastDisplayName, 'WNS Push Example');
      expect(s.toastIconUri, r'C:\App\data\icon.ico');
      final empty = WnsStatus.fromMap(const {});
      expect(empty.pushUnsupportedReason, '');
      expect(empty.toastIconUri, '');
    });

    test('toast backend none and wrong types fall back safely', () {
      final s = WnsStatus.fromMap({
        'toastBackend': 'none',
        'appUserModelId': null,
        'toastActivatorRegistered': 'yes',
      });
      expect(s.toastBackend, 'none');
      expect(s.toastRegistered, isFalse);
      expect(s.appUserModelId, '');
      expect(s.toastActivatorRegistered, isFalse);
    });

    test('bring-to-front fields', () {
      final empty = WnsStatus.fromMap(const {});
      expect(empty.bringToFrontOnToastClick, isTrue);
      expect(empty.bringToFrontResult, 'none');
      final off = WnsStatus.fromMap({
        'bringToFrontOnToastClick': false,
        'bringToFrontResult': 'refused',
      });
      expect(off.bringToFrontOnToastClick, isFalse);
      expect(off.bringToFrontResult, 'refused');
      final wrong = WnsStatus.fromMap({
        'bringToFrontOnToastClick': 'no',
        'bringToFrontResult': 1,
      });
      expect(wrong.bringToFrontOnToastClick, isTrue);
      expect(wrong.bringToFrontResult, 'none');
    });

    test('null lastError becomes an empty string', () {
      expect(WnsStatus.fromMap({'lastError': null}).lastError, '');
    });

    test('values are unmodifiable and copied', () {
      final source = <String, Object?>{'bootstrapped': true};
      final s = WnsStatus.fromMap(source);
      source['bootstrapped'] = false;
      expect(s.bootstrapped, isTrue);
      expect(() => s.values['x'] = 1, throwsUnsupportedError);
    });

    test('toString', () {
      expect(WnsStatus.fromMap({'a': 1}).toString(), 'WnsStatus({a: 1})');
    });
  });

  test('models have no value equality (identity only)', () {
    const a = WnsToastActivation(arguments: 'x');
    final b = WnsToastActivation.fromMap({'arguments': 'x'});
    expect(a == b, isFalse);
    expect(a == a, isTrue);
  });
}
