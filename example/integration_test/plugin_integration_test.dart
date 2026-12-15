// Runs the plugin against the real Windows APIs on a Windows machine:
//
//   flutter test integration_test -d windows
//
// The toast tests need no Windows App Runtime. The push tests need the
// Windows App Runtime 1.8 and internet access (the WNS channel is requested
// from Microsoft); on a PC without the runtime they check that push reports
// itself unsupported instead. They use a dummy GUID, so no Entra app
// registration or secret is involved.
import 'dart:io';

import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:flutter_wns_push/flutter_wns_push.dart';
import 'package:integration_test/integration_test.dart';

// Not a real app registration. The channel URI is issued by WNS regardless.
const _dummyRemoteId = '00000000-0000-4000-8000-000000000001';

Matcher _platformError(String code) =>
    isA<PlatformException>().having((e) => e.code, 'code', code);

/// Reads a value under HKCU with reg.exe; null when missing.
Future<String?> _regValue(String key, String? name) async {
  final result = await Process.run('reg', [
    'query',
    key,
    if (name == null) '/ve' else ...['/v', name],
  ]);
  if (result.exitCode != 0) return null;
  for (final line in (result.stdout as String).split('\n')) {
    final match = RegExp(
      r'^\s+\S.*?\s+REG_(?:EXPAND_)?SZ\s+(.*)$',
    ).firstMatch(line.trimRight());
    if (match != null) return match.group(1);
  }
  return null;
}

/// Number of this app's toasts in the notification center with [tag] (any
/// tag when null), read through the same classic API in Windows PowerShell.
Future<int> _toastCount(String aumid, {String? tag}) async {
  final filter = tag == null ? '' : "| Where-Object { \$_.Tag -eq '$tag' }";
  final script =
      '[void][Windows.UI.Notifications.ToastNotificationManager, '
      'Windows.UI.Notifications, ContentType = WindowsRuntime]; '
      '@([Windows.UI.Notifications.ToastNotificationManager]::History'
      ".GetHistory('$aumid') $filter).Count";
  final result = await Process.run('powershell.exe', [
    '-NoProfile',
    '-NonInteractive',
    '-Command',
    script,
  ]);
  return int.parse((result.stdout as String).trim());
}

void main() {
  IntegrationTestWidgetsFlutterBinding.ensureInitialized();

  group('toasts (no Windows App Runtime needed)', () {
    testWidgets('getStatus reports the classic backend and activator', (
      tester,
    ) async {
      final status = await FlutterWnsPush.getStatus();
      expect(status.toastBackend, 'classic', reason: status.lastError);
      expect(status.toastRegistered, isTrue);
      expect(status.appUserModelId, isNotEmpty);
      expect(status.toastActivatorClsid, startsWith('{'));
      expect(status.toastActivatorRegistered, isTrue, reason: status.lastError);
    });

    testWidgets('the toast identity is registered per user', (tester) async {
      final status = await FlutterWnsPush.getStatus();
      if (status.packaged) return; // The manifest holds it.
      const root = r'HKCU\Software\Classes';
      final appKey = '$root\\AppUserModelId\\${status.appUserModelId}';
      expect(
        (await _regValue(appKey, 'CustomActivator'))?.toUpperCase(),
        status.toastActivatorClsid.toUpperCase(),
      );
      expect(await _regValue(appKey, 'DisplayName'), isNotEmpty);
      final server = await _regValue(
        '$root\\CLSID\\${status.toastActivatorClsid}\\LocalServer32',
        null,
      );
      expect(server, contains(Platform.resolvedExecutable));
      expect(server, endsWith('-WnsToastActivated'));
    });

    testWidgets('showToast succeeds', (tester) async {
      await FlutterWnsPush.showToast(
        title: 'Integration test',
        body: 'Local toast from the plugin test',
        arguments: 'test=1',
      );
    });

    testWidgets('a tagged toast is shown, replaced and removed', (
      tester,
    ) async {
      final aumid = (await FlutterWnsPush.getStatus()).appUserModelId;
      await FlutterWnsPush.removeAllToasts();

      await FlutterWnsPush.showToast(
        title: 'Integration test',
        body: 'Tagged toast from the plugin test',
        tag: 'it-tag',
        group: 'it-group',
      );
      expect(await _toastCount(aumid, tag: 'it-tag'), 1);

      // Same tag and group: replaces.
      await FlutterWnsPush.showToast(
        title: 'Integration test',
        body: 'Replacement',
        tag: 'it-tag',
        group: 'it-group',
      );
      expect(await _toastCount(aumid, tag: 'it-tag'), 1);

      await FlutterWnsPush.removeToast(tag: 'it-tag', group: 'it-group');
      expect(await _toastCount(aumid, tag: 'it-tag'), 0);

      // Without a group: any group.
      await FlutterWnsPush.showToast(title: 'a', tag: 'it-tag', group: 'g1');
      await FlutterWnsPush.showToast(title: 'b', tag: 'it-tag', group: 'g2');
      expect(await _toastCount(aumid, tag: 'it-tag'), 2);
      await FlutterWnsPush.removeToast(tag: 'it-tag');
      expect(await _toastCount(aumid, tag: 'it-tag'), 0);

      await FlutterWnsPush.showToast(
        title: 'c',
        tag: 'it-c',
        group: 'it-group',
      );
      await FlutterWnsPush.removeToastGroup('it-group');
      expect(await _toastCount(aumid, tag: 'it-c'), 0);

      await FlutterWnsPush.showToast(title: 'd', tag: 'it-d');
      await FlutterWnsPush.showToast(title: 'e');
      await FlutterWnsPush.removeAllToasts();
      expect(await _toastCount(aumid), 0);
    });

    testWidgets('a tag longer than 64 characters is bad_args', (tester) async {
      await expectLater(
        FlutterWnsPush.showToast(title: 'x', tag: 'x' * 65),
        throwsA(_platformError('bad_args')),
      );
      await expectLater(
        FlutterWnsPush.removeToast(tag: ''),
        throwsA(_platformError('bad_args')),
      );
    });

    testWidgets('setToastIdentity writes the name and icon', (tester) async {
      final status = await FlutterWnsPush.getStatus();
      final icon = [
        File(Platform.resolvedExecutable).parent.path,
        'data',
        'flutter_assets',
        'assets',
        'toast_icon.ico',
      ].join(Platform.pathSeparator);
      final applied = await FlutterWnsPush.setToastIdentity(
        displayName: 'WNS Push Example',
        iconPath: icon,
      );
      expect(applied, !status.packaged);
      if (status.packaged) return;
      final appKey =
          'HKCU\\Software\\Classes\\AppUserModelId\\${status.appUserModelId}';
      expect(await _regValue(appKey, 'DisplayName'), 'WNS Push Example');
      expect(await _regValue(appKey, 'IconUri'), icon);
      expect(
        (await FlutterWnsPush.getStatus()).toastDisplayName,
        'WNS Push Example',
      );
    });

    testWidgets('getInitialActivation is launch', (tester) async {
      final activation = await FlutterWnsPush.getInitialActivation();
      expect(activation.kind, WnsActivationKind.launch);
    });
  });

  group('push', () {
    testWidgets('isSupported matches the runtime state', (tester) async {
      final status = await FlutterWnsPush.getStatus();
      expect(
        await FlutterWnsPush.isSupported(),
        status.bootstrapped && status.pushSupported,
      );
    });

    testWidgets('without the runtime createChannel is unsupported', (
      tester,
    ) async {
      if (await FlutterWnsPush.isSupported()) return;
      await expectLater(
        FlutterWnsPush.createChannel(_dummyRemoteId),
        throwsA(_platformError('unsupported')),
      );
    });

    testWidgets('createChannel returns a WNS URI that has not expired', (
      tester,
    ) async {
      if (!await FlutterWnsPush.isSupported()) return;
      final channel = await FlutterWnsPush.createChannel(_dummyRemoteId);
      final uri = Uri.parse(channel.uri);
      expect(uri.scheme, 'https');
      expect(uri.host, endsWith('notify.windows.com'));
      expect(channel.expiresAt.isAfter(DateTime.now().toUtc()), isTrue);
    });

    testWidgets('createChannel rejects a remote ID that is not a GUID', (
      tester,
    ) async {
      if (!await FlutterWnsPush.isSupported()) return;
      await expectLater(
        FlutterWnsPush.createChannel('not-a-guid'),
        throwsA(_platformError('bad_args')),
      );
    });

    testWidgets('unregister succeeds', (tester) async {
      await FlutterWnsPush.unregister();
    });

    testWidgets(
      'createChannel works again after unregister (sign-out, sign-in)',
      (tester) async {
        if (!await FlutterWnsPush.isSupported()) return;
        final first = await FlutterWnsPush.createChannel(_dummyRemoteId);
        expect(first.uri, startsWith('https://'));

        await FlutterWnsPush.unregister();
        expect(
          (await FlutterWnsPush.getStatus()).values['hasChannel'],
          isFalse,
        );

        final second = await FlutterWnsPush.createChannel(_dummyRemoteId);
        expect(Uri.parse(second.uri).host, endsWith('notify.windows.com'));
        final status = await FlutterWnsPush.getStatus();
        expect(status.values['hasChannel'], isTrue);
        expect(status.pushRegistered, isTrue, reason: status.lastError);
      },
    );

    testWidgets('push did not change the toast activator', (tester) async {
      final status = await FlutterWnsPush.getStatus();
      if (status.packaged) return;
      final activator = await _regValue(
        'HKCU\\Software\\Classes\\AppUserModelId\\${status.appUserModelId}',
        'CustomActivator',
      );
      expect(
        activator?.toUpperCase(),
        status.toastActivatorClsid.toUpperCase(),
      );
    });
  });
}
