import 'dart:convert';

import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:flutter_wns_push/flutter_wns_push_method_channel.dart';
import 'package:flutter_wns_push/flutter_wns_push.dart';

void main() {
  TestWidgetsFlutterBinding.ensureInitialized();

  final messenger =
      TestDefaultBinaryMessengerBinding.instance.defaultBinaryMessenger;
  late MethodChannelFlutterWnsPush platform;
  final calls = <MethodCall>[];
  Future<Object?> Function(MethodCall call)? handler;

  setUp(() {
    platform = MethodChannelFlutterWnsPush();
    calls.clear();
    handler = null;
    messenger.setMockMethodCallHandler(platform.methodChannel, (call) async {
      calls.add(call);
      return handler?.call(call);
    });
  });

  tearDown(() {
    messenger.setMockMethodCallHandler(platform.methodChannel, null);
    messenger.setMockStreamHandler(platform.rawEventChannel, null);
    messenger.setMockStreamHandler(platform.toastEventChannel, null);
  });

  group('channel names', () {
    test('match the native side', () {
      expect(platform.methodChannel.name, 'flutter_wns_push');
      expect(platform.rawEventChannel.name, 'flutter_wns_push/raw');
      expect(platform.toastEventChannel.name, 'flutter_wns_push/toast');
    });
  });

  group('isSupported', () {
    test('calls isSupported without arguments and returns the value', () async {
      handler = (_) async => true;
      expect(await platform.isSupported(), isTrue);
      expect(calls.single.method, 'isSupported');
      expect(calls.single.arguments, isNull);
    });

    test('false result', () async {
      handler = (_) async => false;
      expect(await platform.isSupported(), isFalse);
    });

    test('null result is false', () async {
      handler = (_) async => null;
      expect(await platform.isSupported(), isFalse);
    });

    test('missing plugin (not Windows) is false', () async {
      messenger.setMockMethodCallHandler(platform.methodChannel, null);
      expect(await platform.isSupported(), isFalse);
    });

    test('PlatformException is not swallowed', () async {
      handler = (_) async => throw PlatformException(code: 'x');
      expect(platform.isSupported(), throwsA(isA<PlatformException>()));
    });
  });

  group('getStatus', () {
    test('parses the map', () async {
      handler = (_) async => {
        'bootstrapResult': '0x00000000',
        'bootstrapped': true,
        'pushSupported': true,
        'lastError': '',
      };
      final status = await platform.getStatus();
      expect(calls.single.method, 'getStatus');
      expect(status.bootstrapResult, '0x00000000');
      expect(status.bootstrapped, isTrue);
      expect(status.pushSupported, isTrue);
      expect(status.pushRegistered, isFalse);
    });

    test('null result gives an empty status', () async {
      handler = (_) async => null;
      final status = await platform.getStatus();
      expect(status.values, isEmpty);
      expect(status.bootstrapped, isFalse);
    });
  });

  group('createChannel', () {
    test('sends remoteId and parses uri and expiry', () async {
      handler = (_) async => {
        'uri': 'https://db5.notify.windows.com/?token=t',
        'expiresAtMs': 1893456000000,
      };
      final channel = await platform.createChannel(
        '00000000-0000-0000-0000-000000000001',
      );
      expect(calls.single.method, 'createChannel');
      expect(calls.single.arguments, {
        'remoteId': '00000000-0000-0000-0000-000000000001',
      });
      expect(channel.uri, 'https://db5.notify.windows.com/?token=t');
      expect(
        channel.expiresAt,
        DateTime.fromMillisecondsSinceEpoch(1893456000000, isUtc: true),
      );
    });

    test('maps PlatformException with code, message and details', () async {
      handler = (_) async => throw PlatformException(
        code: 'channel_failed',
        message: 'Channel request ended with status completedFailure',
        details: {'hresult': '0x80070490'},
      );
      await expectLater(
        platform.createChannel('g'),
        throwsA(
          isA<PlatformException>()
              .having((e) => e.code, 'code', 'channel_failed')
              .having((e) => e.message, 'message', contains('completedFailure'))
              .having(
                (e) => (e.details as Map)['hresult'],
                'details.hresult',
                '0x80070490',
              ),
        ),
      );
    });

    test('bad_args and unsupported codes come through unchanged', () async {
      for (final code in ['bad_args', 'unsupported']) {
        handler = (_) async => throw PlatformException(code: code);
        await expectLater(
          platform.createChannel('x'),
          throwsA(isA<PlatformException>().having((e) => e.code, 'code', code)),
        );
      }
    });

    test('null result throws (native side must return a map)', () async {
      handler = (_) async => null;
      expect(platform.createChannel('g'), throwsA(isA<TypeError>()));
    });

    test('result without uri throws', () async {
      handler = (_) async => {'expiresAtMs': 1};
      expect(platform.createChannel('g'), throwsA(isA<TypeError>()));
    });
  });

  group('unregister', () {
    test('calls unregister without arguments', () async {
      await platform.unregister();
      expect(calls.single.method, 'unregister');
      expect(calls.single.arguments, isNull);
    });

    test('maps unregister_failed', () async {
      handler = (_) async =>
          throw PlatformException(code: 'unregister_failed', message: 'x');
      expect(
        platform.unregister(),
        throwsA(
          isA<PlatformException>().having(
            (e) => e.code,
            'code',
            'unregister_failed',
          ),
        ),
      );
    });
  });

  group('getInitialActivation', () {
    test('launch', () async {
      handler = (_) async => {'kind': 'launch'};
      final a = await platform.getInitialActivation();
      expect(calls.single.method, 'getInitialActivation');
      expect(a.kind, WnsActivationKind.launch);
    });

    test('push payload bytes are decoded', () async {
      handler = (_) async => {
        'kind': 'push',
        'payload': Uint8List.fromList(utf8.encode('hello')),
      };
      final a = await platform.getInitialActivation();
      expect(a.kind, WnsActivationKind.push);
      expect(a.payload, 'hello');
    });

    test('toast click', () async {
      handler = (_) async => {
        'kind': 'toast',
        'arguments': 'a=1',
        'userInput': {'k': 'v'},
      };
      final a = await platform.getInitialActivation();
      expect(a.kind, WnsActivationKind.toast);
      expect(a.toast!.arguments, 'a=1');
      expect(a.toast!.userInput, {'k': 'v'});
    });

    test('null result is unknown', () async {
      handler = (_) async => null;
      expect(
        (await platform.getInitialActivation()).kind,
        WnsActivationKind.unknown,
      );
    });
  });

  group('showToast', () {
    test('sends only the non-null arguments', () async {
      await platform.showToast(title: 'T', body: 'B', arguments: 'A');
      expect(calls.single.method, 'showToast');
      expect(calls.single.arguments, {
        'title': 'T',
        'body': 'B',
        'arguments': 'A',
      });
    });

    test('xml only', () async {
      await platform.showToast(xml: '<toast/>');
      expect(calls.single.arguments, {'xml': '<toast/>'});
    });

    test('no arguments sends an empty map', () async {
      await platform.showToast();
      expect(calls.single.arguments, <String, Object?>{});
    });

    test('sends tag and group when given', () async {
      await platform.showToast(title: 'T', tag: 'chat-1', group: 'chats');
      expect(calls.single.arguments, {
        'title': 'T',
        'tag': 'chat-1',
        'group': 'chats',
      });
    });

    test('tag without group', () async {
      await platform.showToast(xml: '<toast/>', tag: 't');
      expect(calls.single.arguments, {'xml': '<toast/>', 'tag': 't'});
    });

    test('passes bad_args through (tag too long)', () async {
      handler = (_) async => throw PlatformException(
        code: 'bad_args',
        message: 'tag must be at most 64 UTF-16 code units, got 65',
      );
      expect(
        platform.showToast(title: 't', tag: 'x' * 65),
        throwsA(
          isA<PlatformException>().having((e) => e.code, 'code', 'bad_args'),
        ),
      );
    });

    test('maps toast_failed', () async {
      handler = (_) async =>
          throw PlatformException(code: 'toast_failed', message: '0x80004005');
      expect(
        platform.showToast(title: 't'),
        throwsA(
          isA<PlatformException>().having(
            (e) => e.code,
            'code',
            'toast_failed',
          ),
        ),
      );
    });

    test('FlutterWnsPush.showToast forwards through the platform', () async {
      // Uses the default instance (the method channel implementation).
      final defaultPlatform = MethodChannelFlutterWnsPush();
      messenger.setMockMethodCallHandler(defaultPlatform.methodChannel, (
        call,
      ) async {
        calls.add(call);
        return null;
      });
      await FlutterWnsPush.showToast(title: 'x');
      expect(calls.single.arguments, {'title': 'x'});
    });
  });

  group('removeToast', () {
    test('sends the tag only when group is null', () async {
      await platform.removeToast(tag: 'chat-1');
      expect(calls.single.method, 'removeToast');
      expect(calls.single.arguments, {'tag': 'chat-1'});
    });

    test('sends tag and group', () async {
      await platform.removeToast(tag: 'chat-1', group: 'chats');
      expect(calls.single.arguments, {'tag': 'chat-1', 'group': 'chats'});
    });

    test('maps toast_remove_failed with the HRESULT in details', () async {
      handler = (_) async => throw PlatformException(
        code: 'toast_remove_failed',
        message: 'removeToast failed: 0x80070005',
        details: {'hresult': '0x80070005'},
      );
      await expectLater(
        platform.removeToast(tag: 't'),
        throwsA(
          isA<PlatformException>()
              .having((e) => e.code, 'code', 'toast_remove_failed')
              .having(
                (e) => (e.details as Map)['hresult'],
                'details.hresult',
                '0x80070005',
              ),
        ),
      );
    });

    for (final code in ['bad_args', 'unsupported']) {
      test('passes $code through', () async {
        handler = (_) async => throw PlatformException(code: code);
        expect(
          platform.removeToast(tag: ''),
          throwsA(isA<PlatformException>().having((e) => e.code, 'code', code)),
        );
      });
    }
  });

  group('removeToastGroup', () {
    test('sends the group', () async {
      await platform.removeToastGroup('chats');
      expect(calls.single.method, 'removeToastGroup');
      expect(calls.single.arguments, {'group': 'chats'});
    });

    test('passes toast_remove_failed through', () async {
      handler = (_) async =>
          throw PlatformException(code: 'toast_remove_failed');
      expect(
        platform.removeToastGroup('g'),
        throwsA(
          isA<PlatformException>().having(
            (e) => e.code,
            'code',
            'toast_remove_failed',
          ),
        ),
      );
    });
  });

  group('removeAllToasts', () {
    test('calls removeAllToasts without arguments', () async {
      await platform.removeAllToasts();
      expect(calls.single.method, 'removeAllToasts');
      expect(calls.single.arguments, isNull);
    });

    test('passes unsupported through', () async {
      handler = (_) async => throw PlatformException(code: 'unsupported');
      expect(
        platform.removeAllToasts(),
        throwsA(
          isA<PlatformException>().having((e) => e.code, 'code', 'unsupported'),
        ),
      );
    });

    test('FlutterWnsPush remove calls forward through the platform', () async {
      final defaultPlatform = MethodChannelFlutterWnsPush();
      messenger.setMockMethodCallHandler(defaultPlatform.methodChannel, (
        call,
      ) async {
        calls.add(call);
        return null;
      });
      await FlutterWnsPush.removeToast(tag: 'a', group: 'b');
      await FlutterWnsPush.removeToastGroup('b');
      await FlutterWnsPush.removeAllToasts();
      expect(calls.map((c) => c.method), [
        'removeToast',
        'removeToastGroup',
        'removeAllToasts',
      ]);
      expect(calls.first.arguments, {'tag': 'a', 'group': 'b'});
    });
  });

  group('setBringToFrontOnToastClick', () {
    for (final enabled in [true, false]) {
      test('sends enabled: $enabled', () async {
        await platform.setBringToFrontOnToastClick(enabled);
        expect(calls.single.method, 'setBringToFrontOnToastClick');
        expect(calls.single.arguments, {'enabled': enabled});
      });
    }

    test('FlutterWnsPush forwards through the platform', () async {
      final defaultPlatform = MethodChannelFlutterWnsPush();
      messenger.setMockMethodCallHandler(defaultPlatform.methodChannel, (
        call,
      ) async {
        calls.add(call);
        return null;
      });
      await FlutterWnsPush.setBringToFrontOnToastClick(false);
      expect(calls.single.method, 'setBringToFrontOnToastClick');
      expect(calls.single.arguments, {'enabled': false});
    });
  });

  group('setToastIdentity', () {
    test('sends the name and icon path and returns the result', () async {
      handler = (_) async => true;
      final applied = await platform.setToastIdentity(
        displayName: 'My App',
        iconPath: r'C:\Program Files\My App\icon.png',
      );
      expect(applied, isTrue);
      expect(calls.single.method, 'setToastIdentity');
      expect(calls.single.arguments, {
        'displayName': 'My App',
        'iconPath': r'C:\Program Files\My App\icon.png',
      });
    });

    test('false in a packaged app', () async {
      handler = (_) async => false;
      expect(
        await platform.setToastIdentity(displayName: 'a', iconPath: 'b'),
        isFalse,
      );
    });

    test('null result is false', () async {
      handler = (_) async => null;
      expect(
        await platform.setToastIdentity(displayName: 'a', iconPath: 'b'),
        isFalse,
      );
    });

    for (final code in ['bad_args', 'unsupported', 'toast_identity_failed']) {
      test('passes $code through', () async {
        handler = (_) async =>
            throw PlatformException(code: code, message: 'why');
        expect(
          platform.setToastIdentity(displayName: '', iconPath: 'icon.png'),
          throwsA(isA<PlatformException>().having((e) => e.code, 'code', code)),
        );
      });
    }

    test(
      'FlutterWnsPush.setToastIdentity forwards through the platform',
      () async {
        final defaultPlatform = MethodChannelFlutterWnsPush();
        messenger.setMockMethodCallHandler(defaultPlatform.methodChannel, (
          call,
        ) async {
          calls.add(call);
          return true;
        });
        expect(
          await FlutterWnsPush.setToastIdentity(
            displayName: 'N',
            iconPath: r'C:\i.ico',
          ),
          isTrue,
        );
        expect(calls.single.method, 'setToastIdentity');
        expect(calls.single.arguments, {
          'displayName': 'N',
          'iconPath': r'C:\i.ico',
        });
      },
    );
  });

  group('onRawMessage', () {
    test('decodes byte payloads and listens/cancels natively', () async {
      final events = <String>[];
      var listened = 0;
      var cancelled = 0;
      messenger.setMockStreamHandler(
        platform.rawEventChannel,
        MockStreamHandler.inline(
          onListen: (arguments, sink) {
            listened++;
            sink.success(Uint8List.fromList(utf8.encode('one')));
            sink.success(Uint8List.fromList(utf8.encode('{"two":2}')));
            sink.endOfStream();
          },
          onCancel: (arguments) => cancelled++,
        ),
      );
      final sub = platform.onRawMessage.listen(events.add);
      await Future<void>.delayed(Duration.zero);
      await sub.cancel();
      expect(events, ['one', '{"two":2}']);
      expect(listened, 1);
      expect(cancelled, 1);
    });

    test('stream is cached', () {
      expect(identical(platform.onRawMessage, platform.onRawMessage), isTrue);
    });

    test('native error reaches the stream as PlatformException', () async {
      messenger.setMockStreamHandler(
        platform.rawEventChannel,
        MockStreamHandler.inline(
          onListen: (arguments, sink) =>
              sink.error(code: 'boom', message: 'bad'),
        ),
      );
      await expectLater(
        platform.onRawMessage,
        emitsError(
          isA<PlatformException>().having((e) => e.code, 'code', 'boom'),
        ),
      );
    });

    test('non-bytes event is a cast error on the stream', () async {
      messenger.setMockStreamHandler(
        platform.rawEventChannel,
        MockStreamHandler.inline(
          onListen: (arguments, sink) => sink.success('not bytes'),
        ),
      );
      await expectLater(platform.onRawMessage, emitsError(isA<TypeError>()));
    });
  });

  group('onToastActivatedDetails', () {
    test('parses click events', () async {
      messenger.setMockStreamHandler(
        platform.toastEventChannel,
        MockStreamHandler.inline(
          onListen: (arguments, sink) {
            sink.success({
              'arguments': 'open=1',
              'userInput': {'reply': 'yo'},
            });
            sink.success({'arguments': 'plain'});
            sink.endOfStream();
          },
        ),
      );
      final events = await platform.onToastActivatedDetails.toList();
      expect(events.map((e) => e.arguments), ['open=1', 'plain']);
      expect(events.first.userInput, {'reply': 'yo'});
      expect(events.last.userInput, isEmpty);
    });

    test(
      'FlutterWnsPush.onToastActivated maps to the arguments string',
      () async {
        final defaultPlatform = MethodChannelFlutterWnsPush();
        messenger.setMockStreamHandler(
          defaultPlatform.toastEventChannel,
          MockStreamHandler.inline(
            onListen: (arguments, sink) {
              sink.success({'arguments': 'x=1'});
              sink.endOfStream();
            },
          ),
        );
        expect(await FlutterWnsPush.onToastActivated.first, 'x=1');
      },
    );
  });
}
