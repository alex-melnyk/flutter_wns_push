import 'package:flutter_test/flutter_test.dart';
import 'package:flutter_wns_push/flutter_wns_push.dart';
import 'package:flutter_wns_push/flutter_wns_push_method_channel.dart';
import 'package:flutter_wns_push/flutter_wns_push_platform_interface.dart';

class _ValidFake extends FlutterWnsPushPlatform {
  @override
  Future<bool> isSupported() async => true;

  @override
  Future<WnsChannel> createChannel(String remoteId) async =>
      WnsChannel(uri: 'fake:$remoteId', expiresAt: DateTime.utc(2100));

  final identities = <(String, String)>[];

  @override
  Future<bool> setToastIdentity({
    required String displayName,
    required String iconPath,
  }) async {
    identities.add((displayName, iconPath));
    return true;
  }

  @override
  Stream<String> get onRawMessage => Stream.value('raw');

  @override
  Stream<WnsToastActivation> get onToastActivatedDetails =>
      Stream.value(const WnsToastActivation(arguments: 'toast'));
}

// Implements (does not extend) the platform class: no valid token.
class _ImplementsOnly implements FlutterWnsPushPlatform {
  @override
  dynamic noSuchMethod(Invocation invocation) => null;
}

class _Base extends FlutterWnsPushPlatform {}

void main() {
  final initial = FlutterWnsPushPlatform.instance;

  tearDown(() => FlutterWnsPushPlatform.instance = initial);

  test('default instance is the method channel implementation', () {
    expect(initial, isA<MethodChannelFlutterWnsPush>());
  });

  test('instance can be replaced by a subclass', () {
    final fake = _ValidFake();
    FlutterWnsPushPlatform.instance = fake;
    expect(FlutterWnsPushPlatform.instance, same(fake));
  });

  test(
    'instance setter rejects a class that only implements the interface',
    () {
      expect(
        () => FlutterWnsPushPlatform.instance = _ImplementsOnly(),
        throwsA(isA<AssertionError>()),
      );
      expect(FlutterWnsPushPlatform.instance, same(initial));
    },
  );

  test('base class methods throw UnimplementedError', () {
    final base = _Base();
    expect(base.isSupported, throwsUnimplementedError);
    expect(base.getStatus, throwsUnimplementedError);
    expect(() => base.createChannel('x'), throwsUnimplementedError);
    expect(base.unregister, throwsUnimplementedError);
    expect(base.getInitialActivation, throwsUnimplementedError);
    expect(base.showToast, throwsUnimplementedError);
    expect(
      () => base.setToastIdentity(displayName: 'a', iconPath: 'b'),
      throwsUnimplementedError,
    );
    expect(() => base.onRawMessage, throwsUnimplementedError);
    expect(() => base.onToastActivatedDetails, throwsUnimplementedError);
  });

  test('FlutterWnsPush delegates to the current instance', () async {
    FlutterWnsPushPlatform.instance = _ValidFake();
    expect(await FlutterWnsPush.isSupported(), isTrue);
    final channel = await FlutterWnsPush.createChannel('abc');
    expect(channel.uri, 'fake:abc');
    expect(await FlutterWnsPush.onRawMessage.first, 'raw');
    expect(await FlutterWnsPush.onToastActivated.first, 'toast');
    expect(
      (await FlutterWnsPush.onToastActivatedDetails.first).arguments,
      'toast',
    );
  });

  test('FlutterWnsPush.setToastIdentity delegates to the instance', () async {
    final fake = _ValidFake();
    FlutterWnsPushPlatform.instance = fake;
    expect(
      await FlutterWnsPush.setToastIdentity(
        displayName: 'Name',
        iconPath: r'C:\icon.png',
      ),
      isTrue,
    );
    expect(fake.identities, [('Name', r'C:\icon.png')]);
  });
}
