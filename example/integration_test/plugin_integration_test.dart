// Runs the plugin against the real Windows APIs on a Windows machine:
//
//   flutter test integration_test -d windows
//
// The toast tests need no Windows App Runtime. The push tests need the
// Windows App Runtime 1.8 and internet access (the WNS channel is requested
// from Microsoft); on a PC without the runtime they check that push reports
// itself unsupported instead. They use a dummy GUID, so no Entra app
// registration or secret is involved.
import 'dart:convert';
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

/// Clicks a toast the way Windows does: calls
/// `INotificationActivationCallback::Activate` on the app's toast activator
/// (COM, from another process) with [arguments] and one input value.
Future<void> _clickToast(String clsid, String aumid, String arguments) async {
  const source = r'''
using System;
using System.Runtime.InteropServices;
[StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
public struct WnsInputData {
  [MarshalAs(UnmanagedType.LPWStr)] public string Key;
  [MarshalAs(UnmanagedType.LPWStr)] public string Value;
}
[ComImport, Guid("53E31837-6600-4A81-9395-75CFFE746F94"),
 InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
public interface IWnsActivationCallback {
  void Activate([MarshalAs(UnmanagedType.LPWStr)] string appUserModelId,
                [MarshalAs(UnmanagedType.LPWStr)] string invokedArgs,
                [In, MarshalAs(UnmanagedType.LPArray, SizeParamIndex = 3)]
                WnsInputData[] data,
                uint count);
}
public static class WnsToastClick {
  public static void Run(string clsid, string aumid, string args) {
    object o = Activator.CreateInstance(Type.GetTypeFromCLSID(new Guid(clsid)));
    try {
      var input = new[] { new WnsInputData { Key = "k", Value = "v" } };
      ((IWnsActivationCallback)o).Activate(aumid, args, input, 1);
    } finally {
      Marshal.ReleaseComObject(o);
    }
  }
}
''';
  final script =
      "Add-Type -TypeDefinition @'\n$source\n'@\n"
      "[WnsToastClick]::Run('$clsid', '$aumid', '$arguments')";
  // -EncodedCommand: base64 of the UTF-16LE script, so that the multi-line
  // C# source needs no quoting.
  final utf16 = <int>[
    for (final unit in script.codeUnits) ...[unit & 0xFF, unit >> 8],
  ];
  final result = await Process.run('powershell.exe', [
    '-NoProfile',
    '-NonInteractive',
    '-EncodedCommand',
    base64.encode(utf16),
  ]);
  expect(result.exitCode, 0, reason: '${result.stdout}\n${result.stderr}');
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

    testWidgets('bring to front on toast click is on and can be turned off', (
      tester,
    ) async {
      final before = await FlutterWnsPush.getStatus();
      expect(before.bringToFrontOnToastClick, isTrue);
      expect(before.bringToFrontResult, 'none');
      try {
        await FlutterWnsPush.setBringToFrontOnToastClick(false);
        expect(
          (await FlutterWnsPush.getStatus()).bringToFrontOnToastClick,
          isFalse,
        );
      } finally {
        await FlutterWnsPush.setBringToFrontOnToastClick(true);
      }
      expect(
        (await FlutterWnsPush.getStatus()).bringToFrontOnToastClick,
        isTrue,
      );
    });

    testWidgets('a toast click in the running app reaches Dart and tries to '
        'bring the window forward', (tester) async {
      final status = await FlutterWnsPush.getStatus();
      final click = FlutterWnsPush.onToastActivatedDetails.first.timeout(
        const Duration(seconds: 10),
      );
      await _clickToast(
        status.toastActivatorClsid,
        status.appUserModelId,
        'warm-click',
      );
      final activation = await click;
      expect(activation.arguments, 'warm-click');
      expect(activation.userInput, {'k': 'v'});
      // Whether Windows grants the foreground depends on who is in front
      // (here a PowerShell process, not the shell): either is fine, as long
      // as the window part ran.
      expect(
        (await FlutterWnsPush.getStatus()).bringToFrontResult,
        isIn(['brought', 'refused']),
      );
    });

    testWidgets('with the option off a toast click leaves the window', (
      tester,
    ) async {
      final status = await FlutterWnsPush.getStatus();
      await FlutterWnsPush.setBringToFrontOnToastClick(false);
      try {
        final click = FlutterWnsPush.onToastActivatedDetails.first.timeout(
          const Duration(seconds: 10),
        );
        await _clickToast(
          status.toastActivatorClsid,
          status.appUserModelId,
          'opted-out',
        );
        expect((await click).arguments, 'opted-out');
        expect(
          (await FlutterWnsPush.getStatus()).bringToFrontResult,
          'disabled',
        );
      } finally {
        await FlutterWnsPush.setBringToFrontOnToastClick(true);
      }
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
