import 'dart:convert';

import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:flutter_wns_push/flutter_wns_push.dart';
import 'package:flutter_wns_push/flutter_wns_push_method_channel.dart';

// The receive path end to end through the platform channels: what the native
// side sends is what the public streams and getInitialActivation return.
void main() {
  TestWidgetsFlutterBinding.ensureInitialized();

  final messenger =
      TestDefaultBinaryMessengerBinding.instance.defaultBinaryMessenger;
  late MethodChannelFlutterWnsPush platform;
  Object? initialActivation;

  Uint8List bytes(String s) => Uint8List.fromList(utf8.encode(s));

  setUp(() {
    platform = MethodChannelFlutterWnsPush();
    initialActivation = null;
    messenger.setMockMethodCallHandler(
      platform.methodChannel,
      (call) async =>
          call.method == 'getInitialActivation' ? initialActivation : null,
    );
  });

  tearDown(() {
    messenger.setMockMethodCallHandler(platform.methodChannel, null);
    messenger.setMockStreamHandler(platform.rawEventChannel, null);
    messenger.setMockStreamHandler(platform.toastEventChannel, null);
  });

  group('onRawMessage', () {
    test('delivers many events in order', () async {
      messenger.setMockStreamHandler(
        platform.rawEventChannel,
        MockStreamHandler.inline(
          onListen: (arguments, sink) {
            for (var i = 0; i < 50; i++) {
              sink.success(bytes('m$i'));
            }
            sink.endOfStream();
          },
        ),
      );
      final events = await platform.onRawMessage.toList();
      expect(events, [for (var i = 0; i < 50; i++) 'm$i']);
    });

    test('empty, emoji, non-ASCII and malformed payloads', () async {
      messenger.setMockStreamHandler(
        platform.rawEventChannel,
        MockStreamHandler.inline(
          onListen: (arguments, sink) {
            sink.success(Uint8List(0));
            sink.success(bytes('hi \u{1F600} café'));
            sink.success(Uint8List.fromList([0x61, 0xFF, 0x62]));
            sink.endOfStream();
          },
        ),
      );
      final events = await platform.onRawMessage.toList();
      expect(events, ['', 'hi \u{1F600} café', 'a�b']);
    });

    test('large payload', () async {
      final big = 'x' * (1 << 20);
      messenger.setMockStreamHandler(
        platform.rawEventChannel,
        MockStreamHandler.inline(
          onListen: (arguments, sink) {
            sink.success(bytes(big));
            sink.endOfStream();
          },
        ),
      );
      expect((await platform.onRawMessage.first).length, big.length);
    });

    test('an error event does not stop later events', () async {
      messenger.setMockStreamHandler(
        platform.rawEventChannel,
        MockStreamHandler.inline(
          onListen: (arguments, sink) {
            sink.success(bytes('a'));
            sink.error(code: 'push_failed', message: 'oops', details: 7);
            sink.success(bytes('b'));
            sink.endOfStream();
          },
        ),
      );
      final values = <String>[];
      final errors = <Object>[];
      await platform.onRawMessage.handleError(errors.add).forEach(values.add);
      expect(values, ['a', 'b']);
      final error = errors.single as PlatformException;
      expect(error.code, 'push_failed');
      expect(error.message, 'oops');
      expect(error.details, 7);
    });

    test('cancel then listen again starts a new native listen', () async {
      var listened = 0;
      var cancelled = 0;
      messenger.setMockStreamHandler(
        platform.rawEventChannel,
        MockStreamHandler.inline(
          onListen: (arguments, sink) {
            listened++;
            sink.success(bytes('run$listened'));
          },
          onCancel: (arguments) => cancelled++,
        ),
      );
      final first = <String>[];
      var sub = platform.onRawMessage.listen(first.add);
      await Future<void>.delayed(Duration.zero);
      await sub.cancel();
      final second = <String>[];
      sub = platform.onRawMessage.listen(second.add);
      await Future<void>.delayed(Duration.zero);
      await sub.cancel();
      expect(first, ['run1']);
      expect(second, ['run2']);
      expect(listened, 2);
      expect(cancelled, 2);
    });
  });

  group('onToastActivated / onToastActivatedDetails', () {
    test('several clicks arrive in order with their input', () async {
      messenger.setMockStreamHandler(
        platform.toastEventChannel,
        MockStreamHandler.inline(
          onListen: (arguments, sink) {
            sink.success({
              'arguments': 'a=1',
              'userInput': {'r': 'x'},
            });
            sink.success({'arguments': '', 'userInput': <String, String>{}});
            sink.success({
              'arguments': 'café=\u{1F600}',
              'userInput': {'k1': 'v1', 'k2': 'v2'},
            });
            sink.endOfStream();
          },
        ),
      );
      final events = await platform.onToastActivatedDetails.toList();
      expect(events.map((e) => e.arguments), ['a=1', '', 'café=\u{1F600}']);
      expect(events[0].userInput, {'r': 'x'});
      expect(events[1].userInput, isEmpty);
      expect(events[2].userInput, {'k1': 'v1', 'k2': 'v2'});
    });

    test('the public string stream gives the arguments', () async {
      messenger.setMockStreamHandler(
        platform.toastEventChannel,
        MockStreamHandler.inline(
          onListen: (arguments, sink) {
            sink.success({'arguments': 'one'});
            sink.success({'arguments': 'two'});
            sink.endOfStream();
          },
        ),
      );
      final stream = FlutterWnsPush.onToastActivated;
      expect(await stream.toList(), ['one', 'two']);
    });

    test(
      'an error event reaches the stream and later events still come',
      () async {
        messenger.setMockStreamHandler(
          platform.toastEventChannel,
          MockStreamHandler.inline(
            onListen: (arguments, sink) {
              sink.success({'arguments': 'a'});
              sink.error(code: 'toast_failed', message: 'bad');
              sink.success({'arguments': 'b'});
              sink.endOfStream();
            },
          ),
        );
        final errors = <Object>[];
        final values = await platform.onToastActivatedDetails
            .handleError(errors.add)
            .map((e) => e.arguments)
            .toList();
        expect(values, ['a', 'b']);
        expect((errors.single as PlatformException).code, 'toast_failed');
      },
    );

    test('cancel then listen again starts a new native listen', () async {
      var listened = 0;
      var cancelled = 0;
      messenger.setMockStreamHandler(
        platform.toastEventChannel,
        MockStreamHandler.inline(
          onListen: (arguments, sink) {
            listened++;
            sink.success({'arguments': 'run$listened'});
          },
          onCancel: (arguments) => cancelled++,
        ),
      );
      final a = <String>[];
      var sub = platform.onToastActivatedDetails.listen(
        (e) => a.add(e.arguments),
      );
      await Future<void>.delayed(Duration.zero);
      await sub.cancel();
      final b = <String>[];
      sub = platform.onToastActivatedDetails.listen((e) => b.add(e.arguments));
      await Future<void>.delayed(Duration.zero);
      await sub.cancel();
      expect(a, ['run1']);
      expect(b, ['run2']);
      expect(listened, 2);
      expect(cancelled, 2);
    });
  });

  group('getInitialActivation', () {
    test('push with a payload', () async {
      initialActivation = {'kind': 'push', 'payload': bytes('{"a":1}')};
      final a = await platform.getInitialActivation();
      expect(a.kind, WnsActivationKind.push);
      expect(a.payload, '{"a":1}');
      expect(a.toast, isNull);
    });

    test('push with an empty or non-ASCII payload', () async {
      initialActivation = {'kind': 'push', 'payload': Uint8List(0)};
      expect((await platform.getInitialActivation()).payload, '');
      initialActivation = {'kind': 'push', 'payload': bytes('\u{1F600} café')};
      expect((await platform.getInitialActivation()).payload, '\u{1F600} café');
    });

    test('toast with arguments and user input', () async {
      initialActivation = {
        'kind': 'toast',
        'arguments': 'id=9',
        'userInput': {'reply': 'ok'},
      };
      final a = await platform.getInitialActivation();
      expect(a.kind, WnsActivationKind.toast);
      expect(a.payload, isNull);
      expect(a.toast!.arguments, 'id=9');
      expect(a.toast!.userInput, {'reply': 'ok'});
    });

    test('toast with empty arguments and no input', () async {
      initialActivation = {'kind': 'toast', 'arguments': '', 'userInput': {}};
      final a = await platform.getInitialActivation();
      expect(a.toast!.arguments, '');
      expect(a.toast!.userInput, isEmpty);
    });

    test('launch and unknown carry no payload or toast', () async {
      for (final kind in ['launch', 'unknown']) {
        initialActivation = {'kind': kind};
        final a = await platform.getInitialActivation();
        expect(a.payload, isNull);
        expect(a.toast, isNull);
      }
    });

    test('the public API forwards the platform result', () async {
      initialActivation = {'kind': 'push', 'payload': bytes('p')};
      final a = await FlutterWnsPush.getInitialActivation();
      expect(a.kind, WnsActivationKind.push);
      expect(a.payload, 'p');
    });
  });
}
