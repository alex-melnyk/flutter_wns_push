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

/// The app window's state after [_clickToast].
class _WindowState {
  _WindowState(String line)
    : visible = line.contains('visible=1'),
      iconic = line.contains('iconic=1'),
      foreground = line.contains('foreground=1');

  final bool visible;
  final bool iconic;
  final bool foreground;

  @override
  String toString() => 'visible=$visible iconic=$iconic foreground=$foreground';
}

/// Clicks a toast the way Windows does: calls
/// `INotificationActivationCallback::Activate` on the app's toast activator
/// (COM, from another process) with [arguments] and one input value. Before
/// the click, [prepare] puts the app window (the runner's top-level window
/// of this process) in a state: `minimize`, `hide`, or `restore` (then no
/// click is sent). Returns the window's state after it.
Future<_WindowState> _clickToast(
  String clsid,
  String aumid,
  String arguments, {
  String prepare = '',
}) async {
  const source = r'''
using System;
using System.Runtime.InteropServices;
using System.Text;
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
  delegate bool EnumProc(IntPtr hwnd, IntPtr param);
  [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc f, IntPtr p);
  [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll", CharSet = CharSet.Unicode)]
  static extern int GetClassName(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] static extern bool ShowWindow(IntPtr h, int cmd);
  [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] static extern bool IsIconic(IntPtr h);
  [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();

  static IntPtr FindAppWindow(uint pid) {
    IntPtr found = IntPtr.Zero;
    EnumWindows((h, p) => {
      uint owner;
      GetWindowThreadProcessId(h, out owner);
      var name = new StringBuilder(64);
      GetClassName(h, name, name.Capacity);
      if (owner == pid && name.ToString() == "FLUTTER_RUNNER_WIN32_WINDOW") {
        found = h;
        return false;
      }
      return true;
    }, IntPtr.Zero);
    return found;
  }

  public static string Run(string clsid, string aumid, string args, uint pid,
                           string prepare) {
    IntPtr window = FindAppWindow(pid);
    if (window == IntPtr.Zero) throw new Exception("app window not found");
    if (prepare == "minimize") ShowWindow(window, 6);  // SW_MINIMIZE
    if (prepare == "hide") ShowWindow(window, 0);      // SW_HIDE
    if (prepare == "restore") ShowWindow(window, 9);   // SW_RESTORE
    if (prepare != "restore") {
      object o = Activator.CreateInstance(Type.GetTypeFromCLSID(new Guid(clsid)));
      try {
        var input = new[] { new WnsInputData { Key = "k", Value = "v" } };
        ((IWnsActivationCallback)o).Activate(aumid, args, input, 1);
      } finally {
        Marshal.ReleaseComObject(o);
      }
    }
    return "visible=" + (IsWindowVisible(window) ? 1 : 0) +
           " iconic=" + (IsIconic(window) ? 1 : 0) +
           " foreground=" + (GetForegroundWindow() == window ? 1 : 0);
  }
}
''';
  final script =
      "Add-Type -TypeDefinition @'\n$source\n'@\n"
      "[WnsToastClick]::Run('$clsid', '$aumid', '$arguments', $pid, "
      "'$prepare')";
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
  return _WindowState((result.stdout as String).trim());
}

/// Sends a toast click after [prepare] (`minimize` or `hide`) and checks
/// that the window is shown afterwards and, when Windows let the app take
/// the foreground, that it is in front.
Future<void> _expectClickShowsWindow(String prepare) async {
  final status = await FlutterWnsPush.getStatus();
  final arguments = 'click-after-$prepare';
  final click = FlutterWnsPush.onToastActivatedDetails.first.timeout(
    const Duration(seconds: 10),
  );
  try {
    final after = await _clickToast(
      status.toastActivatorClsid,
      status.appUserModelId,
      arguments,
      prepare: prepare,
    );
    final activation = await click;
    expect(activation.arguments, arguments);
    expect(after.visible, isTrue, reason: '$after');
    expect(after.iconic, isFalse, reason: '$after');
    final result = (await FlutterWnsPush.getStatus()).bringToFrontResult;
    expect(activation.bringToFront, result);
    expect(
      activation.windowBefore,
      prepare == 'minimize' ? 'minimized' : 'hidden',
    );
    expect(activation.windowAfter, 'shown');
    if (result == 'refused') {
      // The click comes from a PowerShell process, not the shell, so Windows
      // does not always pass the foreground right on: then only the window
      // state above can be checked. A real click is a manual test.
      markTestSkipped(
        'foreground not granted to the test click ($after); window shown',
      );
      return;
    }
    expect(result, 'brought');
    expect(after.foreground, isTrue, reason: '$after');
  } finally {
    await _clickToast(
      status.toastActivatorClsid,
      status.appUserModelId,
      '',
      prepare: 'restore',
    );
  }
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

    testWidgets('a toast click in the running app reaches Dart', (
      tester,
    ) async {
      final status = await FlutterWnsPush.getStatus();
      final click = FlutterWnsPush.onToastActivatedDetails.first.timeout(
        const Duration(seconds: 10),
      );
      final after = await _clickToast(
        status.toastActivatorClsid,
        status.appUserModelId,
        'warm-click',
      );
      final activation = await click;
      expect(activation.arguments, 'warm-click');
      expect(activation.userInput, {'k': 'v'});
      expect(after.visible, isTrue, reason: '$after');
      expect(
        (await FlutterWnsPush.getStatus()).bringToFrontResult,
        isIn(['brought', 'refused']),
      );
    });

    testWidgets('a toast click restores a minimized window', (tester) async {
      await _expectClickShowsWindow('minimize');
    });

    testWidgets('a toast click shows a hidden window', (tester) async {
      await _expectClickShowsWindow('hide');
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
        final after = await _clickToast(
          status.toastActivatorClsid,
          status.appUserModelId,
          'opted-out',
          prepare: 'minimize',
        );
        expect((await click).arguments, 'opted-out');
        expect(after.iconic, isTrue, reason: '$after');
        expect(
          (await FlutterWnsPush.getStatus()).bringToFrontResult,
          'disabled',
        );
      } finally {
        await FlutterWnsPush.setBringToFrontOnToastClick(true);
        final status = await FlutterWnsPush.getStatus();
        await _clickToast(
          status.toastActivatorClsid,
          status.appUserModelId,
          '',
          prepare: 'restore',
        );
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
