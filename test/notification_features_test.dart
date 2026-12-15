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
  });

  group('WnsToast.toMap', () {
    test('minimal toast has only the texts', () {
      expect(const WnsToast(texts: ['Hi']).toMap(), {
        'texts': ['Hi'],
      });
    });

    test('full toast', () {
      const toast = WnsToast(
        texts: ['Title', 'Body'],
        arguments: 'open=1',
        attribution: 'via My App',
        appLogo: WnsToastImage(r'C:\logo.png', circle: true, alt: 'Logo'),
        heroImage: WnsToastImage('ms-appx:///hero.png'),
        inlineImages: [WnsToastImage('https://example.com/a.png')],
        inputs: [
          WnsToastTextBox('reply', placeholder: 'Type a reply'),
          WnsToastSelectionBox(
            'snooze',
            title: 'Snooze for',
            defaultId: '5',
            items: [
              WnsToastSelection('5', '5 minutes'),
              WnsToastSelection('15', '15 minutes'),
            ],
          ),
        ],
        buttons: [
          WnsToastButton('Send', arguments: 'action=reply', inputId: 'reply'),
          WnsToastButton.snooze(selectionId: 'snooze'),
          WnsToastButton.dismiss(content: 'Close'),
        ],
        progress: WnsToastProgress(
          status: 'Downloading',
          value: 0.5,
          title: 'file.zip',
          valueLabel: '1/2',
        ),
        scenario: WnsToastScenario.reminder,
        audio: WnsToastAudio(
          'ms-winsoundevent:Notification.Looping.Alarm',
          loop: true,
        ),
        longDuration: true,
      );
      expect(toast.toMap(), {
        'texts': ['Title', 'Body'],
        'arguments': 'open=1',
        'attribution': 'via My App',
        'appLogo': {'source': r'C:\logo.png', 'alt': 'Logo', 'circle': true},
        'heroImage': {'source': 'ms-appx:///hero.png'},
        'inlineImages': [
          {'source': 'https://example.com/a.png'},
        ],
        'inputs': [
          {'type': 'text', 'id': 'reply', 'placeholder': 'Type a reply'},
          {
            'type': 'selection',
            'id': 'snooze',
            'title': 'Snooze for',
            'defaultId': '5',
            'items': [
              {'id': '5', 'content': '5 minutes'},
              {'id': '15', 'content': '15 minutes'},
            ],
          },
        ],
        'buttons': [
          {
            'kind': 'foreground',
            'content': 'Send',
            'arguments': 'action=reply',
            'inputId': 'reply',
          },
          {'kind': 'snooze', 'inputId': 'snooze'},
          {'kind': 'dismiss', 'content': 'Close'},
        ],
        'progress': {
          'status': 'Downloading',
          'value': 0.5,
          'title': 'file.zip',
          'valueLabel': '1/2',
        },
        'scenario': 'reminder',
        'audio': {
          'source': 'ms-winsoundevent:Notification.Looping.Alarm',
          'loop': true,
        },
        'longDuration': true,
      });
    });

    test('silent audio and indeterminate progress', () {
      const toast = WnsToast(
        texts: ['x'],
        audio: WnsToastAudio.silent(),
        progress: WnsToastProgress(status: '', indeterminate: true),
        scenario: WnsToastScenario.urgent,
      );
      final map = toast.toMap();
      expect(map['audio'], {'silent': true});
      expect(map['progress'], {'status': '', 'indeterminate': true});
      expect(map['scenario'], 'urgent');
    });

    test('scenario wire names', () {
      expect(WnsToastScenario.values.map((s) => s.wireName), [
        'default',
        'reminder',
        'alarm',
        'incomingCall',
        'urgent',
      ]);
    });
  });

  group('rich toasts', () {
    test('showRichToast sends the toast map to showToast', () async {
      await FlutterWnsPush.showRichToast(
        const WnsToast(texts: ['Hi'], arguments: 'a=1'),
        tag: 't',
        group: 'g',
      );
      expect(calls.single.method, 'showToast');
      expect(calls.single.arguments, {
        'toast': {
          'texts': ['Hi'],
          'arguments': 'a=1',
        },
        'tag': 't',
        'group': 'g',
      });
    });

    test('updateToastProgress sends tag, group and progress', () async {
      handler = (_) async => true;
      final updated = await FlutterWnsPush.updateToastProgress(
        tag: 't',
        progress: const WnsToastProgress(status: 'Done', value: 1),
      );
      expect(updated, isTrue);
      expect(calls.single.method, 'updateToastProgress');
      expect(calls.single.arguments, {
        'tag': 't',
        'progress': {'status': 'Done', 'value': 1.0},
      });
    });

    test('updateToastProgress: null result is false', () async {
      handler = (_) async => null;
      expect(
        await FlutterWnsPush.updateToastProgress(
          tag: 't',
          group: 'g',
          progress: const WnsToastProgress(status: '', indeterminate: true),
        ),
        isFalse,
      );
      expect((calls.single.arguments as Map)['group'], 'g');
    });

    test('errors are passed on', () async {
      handler = (_) async => throw PlatformException(code: 'bad_args');
      expect(
        FlutterWnsPush.showRichToast(const WnsToast(texts: [])),
        throwsA(
          isA<PlatformException>().having((e) => e.code, 'code', 'bad_args'),
        ),
      );
    });
  });

  group('scheduled toasts', () {
    test('scheduleToast sends id, time and content', () async {
      final at = DateTime.utc(2100, 1, 2, 3, 4, 5);
      await FlutterWnsPush.scheduleToast(
        id: 'r1',
        deliveryTime: at,
        toast: const WnsToast(texts: ['Later']),
        tag: 't',
      );
      expect(calls.single.method, 'scheduleToast');
      expect(calls.single.arguments, {
        'id': 'r1',
        'deliveryTimeMs': at.millisecondsSinceEpoch,
        'toast': {
          'texts': ['Later'],
        },
        'tag': 't',
      });
    });

    test('scheduleToast with title and body', () async {
      final at = DateTime.utc(2100);
      await FlutterWnsPush.scheduleToast(
        id: 'r2',
        deliveryTime: at,
        title: 'T',
        body: 'B',
        arguments: 'x',
      );
      expect(calls.single.arguments, {
        'id': 'r2',
        'deliveryTimeMs': at.millisecondsSinceEpoch,
        'title': 'T',
        'body': 'B',
        'arguments': 'x',
      });
    });

    test('cancel by filter and cancel all', () async {
      handler = (_) async => 2;
      expect(await FlutterWnsPush.cancelScheduledToasts(tag: 't'), 2);
      expect(await FlutterWnsPush.cancelAllScheduledToasts(), 2);
      expect(calls[0].method, 'cancelScheduledToasts');
      expect(calls[0].arguments, {'tag': 't'});
      expect(calls[1].arguments, {'all': true});
    });

    test('getScheduledToasts parses the list', () async {
      final at = DateTime.utc(2100, 5, 6);
      handler = (_) async => [
        {
          'id': 'r1',
          'tag': 't',
          'group': '',
          'deliveryTimeMs': at.millisecondsSinceEpoch,
        },
      ];
      final list = await FlutterWnsPush.getScheduledToasts();
      expect(list.single.id, 'r1');
      expect(list.single.tag, 't');
      expect(list.single.group, '');
      expect(list.single.deliveryTime, at);
    });

    test('getScheduledToasts: null result is empty', () async {
      expect(await FlutterWnsPush.getScheduledToasts(), isEmpty);
    });
  });

  group('badges', () {
    test('count, glyph and clear', () async {
      await FlutterWnsPush.setBadgeCount(5);
      await FlutterWnsPush.setBadgeGlyph(WnsBadgeGlyph.newMessage);
      await FlutterWnsPush.clearBadge();
      expect(calls.map((c) => c.method), [
        'setBadge',
        'setBadge',
        'clearBadge',
      ]);
      expect(calls[0].arguments, {'count': 5});
      expect(calls[1].arguments, {'glyph': 'newMessage'});
      expect(calls[2].arguments, isNull);
    });

    test('glyph names match the native list', () {
      expect(WnsBadgeGlyph.values.map((g) => g.name), [
        'none',
        'activity',
        'alarm',
        'alert',
        'attention',
        'available',
        'away',
        'busy',
        'error',
        'newMessage',
        'paused',
        'playing',
        'unavailable',
      ]);
    });

    test('unsupported is passed on', () async {
      handler = (_) async => throw PlatformException(code: 'unsupported');
      expect(
        FlutterWnsPush.setBadgeCount(1),
        throwsA(
          isA<PlatformException>().having((e) => e.code, 'code', 'unsupported'),
        ),
      );
    });
  });

  group('toast click support', () {
    test('parses the map', () async {
      handler = (_) async => {
        'ready': false,
        'code': 'appUserModelIdChanged',
        'reason': 'changed',
        'appUserModelId': 'a',
        'currentAppUserModelId': 'b',
        'servedClsid': '{1}',
        'registeredClsid': '{2}',
      };
      final support = await FlutterWnsPush.getToastClickSupport();
      expect(calls.single.method, 'getToastClickSupport');
      expect(support.ready, isFalse);
      expect(support.code, 'appUserModelIdChanged');
      expect(support.reason, 'changed');
      expect(support.appUserModelId, 'a');
      expect(support.currentAppUserModelId, 'b');
      expect(support.servedClsid, '{1}');
      expect(support.registeredClsid, '{2}');
    });

    test('null result is not ready', () async {
      final support = await FlutterWnsPush.getToastClickSupport();
      expect(support.ready, isFalse);
      expect(support.code, '');
    });
  });

  group('cleanUpToastRegistrations', () {
    test('dry run by default, parses the list', () async {
      handler = (_) async => [
        {
          'appUserModelId': 'com.example.old',
          'clsid': '{2}',
          'displayName': 'Old',
          'legacy': true,
          'removesClsid': true,
          'removed': false,
          'error': '',
        },
        {'appUserModelId': '', 'clsid': '{3}', 'removed': false},
      ];
      final list = await FlutterWnsPush.cleanUpToastRegistrations();
      expect(calls.single.method, 'cleanUpToastRegistrations');
      expect(calls.single.arguments, {'dryRun': true});
      expect(list, hasLength(2));
      expect(list.first.appUserModelId, 'com.example.old');
      expect(list.first.legacy, isTrue);
      expect(list.first.removesClsid, isTrue);
      expect(list.first.removed, isFalse);
      expect(list.last.appUserModelId, '');
      expect(list.last.error, '');
    });

    test('dryRun false', () async {
      handler = (_) async => <Object?>[];
      expect(
        await FlutterWnsPush.cleanUpToastRegistrations(dryRun: false),
        isEmpty,
      );
      expect(calls.single.arguments, {'dryRun': false});
    });
  });

  group('WnsStatus AppUserModelID fields', () {
    test('read the change', () {
      final status = WnsStatus.fromMap(const {
        'appUserModelId': 'a',
        'currentAppUserModelId': 'b',
        'appUserModelIdChanged': true,
      });
      expect(status.currentAppUserModelId, 'b');
      expect(status.appUserModelIdChanged, isTrue);
    });

    test('defaults', () {
      final status = WnsStatus.fromMap(const {});
      expect(status.currentAppUserModelId, '');
      expect(status.appUserModelIdChanged, isFalse);
    });
  });
}
