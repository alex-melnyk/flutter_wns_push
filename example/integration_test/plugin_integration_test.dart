// Runs the plugin against the real Windows App SDK on a Windows machine:
//
//   flutter test integration_test -d windows
//
// Needs the Windows App Runtime 1.8 and internet access (the WNS channel is
// requested from Microsoft). It uses a dummy GUID, so no Entra app
// registration or secret is involved.
import 'package:flutter_test/flutter_test.dart';
import 'package:flutter_wns_push/flutter_wns_push.dart';
import 'package:integration_test/integration_test.dart';

// Not a real app registration. The channel URI is issued by WNS regardless.
const _dummyRemoteId = '00000000-0000-4000-8000-000000000001';

void main() {
  IntegrationTestWidgetsFlutterBinding.ensureInitialized();

  testWidgets('isSupported is true', (tester) async {
    expect(await FlutterWnsPush.isSupported(), isTrue);
  });

  testWidgets('getStatus reports a bootstrapped runtime', (tester) async {
    final status = await FlutterWnsPush.getStatus();
    expect(status.bootstrapped, isTrue, reason: status.lastError);
    expect(status.bootstrapResult, '0x00000000');
    expect(status.pushSupported, isTrue);
  });

  testWidgets('createChannel returns a WNS URI that has not expired', (
    tester,
  ) async {
    final channel = await FlutterWnsPush.createChannel(_dummyRemoteId);
    final uri = Uri.parse(channel.uri);
    expect(uri.scheme, 'https');
    expect(uri.host, endsWith('notify.windows.com'));
    expect(channel.expiresAt.isAfter(DateTime.now().toUtc()), isTrue);
  });

  testWidgets('createChannel rejects a remote ID that is not a GUID', (
    tester,
  ) async {
    await expectLater(
      FlutterWnsPush.createChannel('not-a-guid'),
      throwsA(
        isA<Object>().having(
          (e) => e.toString(),
          'message',
          contains('bad_args'),
        ),
      ),
    );
  });

  testWidgets('showToast succeeds', (tester) async {
    await FlutterWnsPush.showToast(
      title: 'Integration test',
      body: 'Local toast from the plugin test',
      arguments: 'test=1',
    );
  });

  testWidgets('tagged toast can be shown and removed', (tester) async {
    await FlutterWnsPush.showToast(
      title: 'Integration test',
      body: 'Tagged toast from the plugin test',
      tag: 'it-tag',
      group: 'it-group',
    );
    await FlutterWnsPush.removeToast(tag: 'it-tag', group: 'it-group');
    await FlutterWnsPush.removeToast(tag: 'it-tag');
    await FlutterWnsPush.removeToastGroup('it-group');
    await FlutterWnsPush.removeAllToasts();
  });

  testWidgets('a tag longer than 64 characters is bad_args', (tester) async {
    await expectLater(
      FlutterWnsPush.showToast(title: 'x', tag: 'x' * 65),
      throwsA(
        isA<Object>().having(
          (e) => e.toString(),
          'message',
          contains('bad_args'),
        ),
      ),
    );
    await expectLater(
      FlutterWnsPush.removeToast(tag: ''),
      throwsA(
        isA<Object>().having(
          (e) => e.toString(),
          'message',
          contains('bad_args'),
        ),
      ),
    );
  });

  testWidgets('unregister succeeds', (tester) async {
    await FlutterWnsPush.unregister();
  });

  testWidgets(
    'createChannel works again after unregister (sign-out, sign-in)',
    (tester) async {
      final first = await FlutterWnsPush.createChannel(_dummyRemoteId);
      expect(first.uri, startsWith('https://'));

      await FlutterWnsPush.unregister();
      expect((await FlutterWnsPush.getStatus()).values['hasChannel'], isFalse);

      final second = await FlutterWnsPush.createChannel(_dummyRemoteId);
      expect(Uri.parse(second.uri).host, endsWith('notify.windows.com'));
      final status = await FlutterWnsPush.getStatus();
      expect(status.values['hasChannel'], isTrue);
      expect(status.pushRegistered, isTrue, reason: status.lastError);
    },
  );

  testWidgets('getInitialActivation is launch', (tester) async {
    final activation = await FlutterWnsPush.getInitialActivation();
    expect(activation.kind, WnsActivationKind.launch);
  });
}
