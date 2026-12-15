import 'dart:async';
import 'dart:io';

import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'package:flutter_wns_push/flutter_wns_push.dart';

// Where a background press that started the app is logged: the app handles it
// without a window and exits, so the next normal start shows the lines.
File get _backgroundLog => File(
  '${Directory.systemTemp.path}${Platform.pathSeparator}'
  'flutter_wns_push_example_background.log',
);

Future<void> main() async {
  WidgetsFlutterBinding.ensureInitialized();
  // A background toast button (here: "Decline") that starts the closed app
  // must not show UI. The plugin keeps the window hidden until the press is
  // known, so check it before runApp, handle it and exit.
  final activation = await FlutterWnsPush.getInitialActivation();
  final toast = activation.toast;
  if (toast != null && toast.background) {
    final time = DateTime.now().toIso8601String().substring(11, 19);
    await _backgroundLog.writeAsString(
      '$time  background press started the app: ${toast.arguments} '
      '${toast.userInput}\n',
      mode: FileMode.append,
      flush: true,
    );
    exit(0);
  }
  runApp(const ExampleApp());
}

class ExampleApp extends StatelessWidget {
  const ExampleApp({super.key});

  @override
  Widget build(BuildContext context) {
    return MaterialApp(
      title: 'WNS push example',
      theme: ThemeData(colorSchemeSeed: Colors.indigo),
      home: const HomePage(),
    );
  }
}

class HomePage extends StatefulWidget {
  const HomePage({super.key});

  @override
  State<HomePage> createState() => _HomePageState();
}

class _HomePageState extends State<HomePage> {
  // Prefill with: flutter run --dart-define=WNS_REMOTE_ID=<guid>. Without it,
  // a placeholder GUID: WNS issues a channel for any GUID, but pushes sent to
  // it need the real Application (client) ID.
  final _remoteId = TextEditingController(
    text: const String.fromEnvironment(
      'WNS_REMOTE_ID',
      defaultValue: '00000000-0000-4000-8000-000000000001',
    ),
  );
  final _log = <String>[];
  final _subscriptions = <StreamSubscription<Object?>>[];

  bool? _supported;
  WnsStatus? _status;
  WnsChannel? _channel;
  bool _busy = false;
  bool _bringToFront = true;
  WnsToastSetting? _toastSetting;
  late final AppLifecycleListener _lifecycle;

  @override
  void initState() {
    super.initState();
    // Windows sends no event when the user changes the toast setting or
    // all-apps switch: read it again when the app comes back.
    _lifecycle = AppLifecycleListener(onResume: _refreshToastSetting);
    _subscriptions
      ..add(FlutterWnsPush.onRawMessage.listen((m) => _add('raw: $m')))
      ..add(
        FlutterWnsPush.onToastActivatedDetails.listen((a) {
          _add(
            '${a.background ? 'background press' : 'toast clicked'}: '
            '${a.arguments} ${a.userInput} '
            'front=${a.bringToFront}'
            '${a.bringToFrontError.isEmpty ? '' : ' (${a.bringToFrontError})'}'
            '${a.foregroundApp.isEmpty ? '' : ' was=${a.foregroundApp}'}'
            '${a.windowBefore.isEmpty ? '' : ' window=${a.windowBefore}->${a.windowAfter}'}',
          );
          _refreshStatus();
        }),
      );
    _init();
  }

  Future<void> _init() async {
    final supported = await FlutterWnsPush.isSupported();
    final status = await FlutterWnsPush.getStatus();
    final activation = await FlutterWnsPush.getInitialActivation();
    setState(() {
      _supported = supported;
      _status = status;
    });
    _add('isSupported: $supported');
    _add('status: ${status.values}');
    _add('initial activation: $activation');
    // Background presses handled while the app was closed (see main).
    final log = _backgroundLog;
    if (await log.exists()) {
      for (final line in await log.readAsLines()) {
        if (line.isNotEmpty) _add('earlier, app closed: $line');
      }
      await log.delete();
    }
    await _refreshToastSetting();
  }

  Future<void> _refreshToastSetting() async {
    try {
      final setting = await FlutterWnsPush.getToastSetting();
      if (!mounted) return;
      setState(() => _toastSetting = setting);
    } on PlatformException catch (e) {
      _add('getToastSetting failed: ${e.code} ${e.message}');
    }
  }

  Future<void> _showToastSetting() => _run('getToastSetting', () async {
    final setting = await FlutterWnsPush.getToastSetting();
    setState(() => _toastSetting = setting);
    _add(
      'toast setting: ${setting.setting.name}, quiet: ${setting.quiet.name}'
      '${setting.error.isEmpty ? '' : ' (${setting.error})'}',
    );
  });

  // Accept is a normal (foreground) button: it brings the window forward,
  // or starts the app. Decline is a background button: the window stays
  // where it is; when the app is closed, main() handles it without a window.
  Future<void> _showBackgroundButtonToast() =>
      _run('showRichToast (background button)', () async {
        final stamp = DateTime.now().millisecondsSinceEpoch;
        await FlutterWnsPush.showRichToast(
          WnsToast(
            texts: const ['Incoming request', 'Accept or decline?'],
            arguments: 'action=open&request=$stamp',
            buttons: [
              WnsToastButton('Accept', arguments: 'action=accept&id=$stamp'),
              WnsToastButton.background(
                'Decline',
                arguments: 'action=decline&id=$stamp',
              ),
            ],
          ),
          tag: 'request',
        );
        _add('background button toast shown (id $stamp)');
      });

  // After each toast click: the status line shows its bring-to-front result.
  Future<void> _refreshStatus() async {
    final supported = await FlutterWnsPush.isSupported();
    final status = await FlutterWnsPush.getStatus();
    if (!mounted) return;
    setState(() {
      _supported = supported;
      _status = status;
    });
  }

  void _add(String line) {
    final time = DateTime.now().toIso8601String().substring(11, 19);
    // Also print, so `flutter run` and log captures show it.
    debugPrint('[wns] $line');
    if (!mounted) return;
    setState(() => _log.insert(0, '$time  $line'));
  }

  Future<void> _run(String label, Future<void> Function() action) async {
    setState(() => _busy = true);
    try {
      await action();
    } on PlatformException catch (e) {
      _add('$label failed: ${e.code} ${e.message} ${e.details ?? ''}');
    } catch (e) {
      _add('$label failed: $e');
    } finally {
      if (mounted) setState(() => _busy = false);
    }
  }

  Future<void> _createChannel() => _run('createChannel', () async {
    final id = _remoteId.text.trim();
    _add('createChannel($id) ...');
    final channel = await FlutterWnsPush.createChannel(id);
    setState(() => _channel = channel);
    _add('channel: ${channel.uri} (expires ${channel.expiresAt})');
  });

  Future<void> _unregister() => _run('unregister', () async {
    await FlutterWnsPush.unregister();
    setState(() => _channel = null);
    _add('unregistered');
  });

  // Unpackaged only: replaces the toast name and icon that Windows takes from
  // the exe. The icon is a Flutter asset, so it sits next to the exe under
  // data\flutter_assets.
  Future<void> _setToastIdentity() => _run('setToastIdentity', () async {
    final iconPath = [
      File(Platform.resolvedExecutable).parent.path,
      'data',
      'flutter_assets',
      'assets',
      'toast_icon.ico',
    ].join(Platform.pathSeparator);
    final applied = await FlutterWnsPush.setToastIdentity(
      displayName: 'WNS Push Example',
      iconPath: iconPath,
    );
    _add(
      applied
          ? 'toast identity set (icon $iconPath)'
          : 'toast identity unchanged: packaged app, see the manifest',
    );
  });

  // On by default: a toast click brings this window to the front.
  Future<void> _setBringToFront(bool enabled) =>
      _run('setBringToFrontOnToastClick', () async {
        await FlutterWnsPush.setBringToFrontOnToastClick(enabled);
        setState(() => _bringToFront = enabled);
        _add('bring to front on toast click: $enabled');
      });

  Future<void> _showToast() => _run('showToast', () async {
    final stamp = DateTime.now().millisecondsSinceEpoch;
    await FlutterWnsPush.showToast(
      title: 'Local test toast',
      body: 'Click me to test toast activation.',
      arguments: 'action=test&id=$stamp',
    );
    _add('toast shown (arguments action=test&id=$stamp)');
  });

  // A tagged toast: showing it again replaces the one on screen, and it can be
  // removed by its tag and group.
  static const _demoTag = 'demo';
  static const _demoGroup = 'example';

  Future<void> _showTaggedToast() => _run('showToast (tagged)', () async {
    final stamp = DateTime.now().millisecondsSinceEpoch;
    await FlutterWnsPush.showToast(
      title: 'Tagged test toast',
      body: 'Shown at $stamp. Showing it again replaces this one.',
      arguments: 'action=tagged&id=$stamp',
      tag: _demoTag,
      group: _demoGroup,
    );
    _add('tagged toast shown (tag $_demoTag, group $_demoGroup)');
  });

  Future<void> _removeTaggedToast() => _run('removeToast', () async {
    await FlutterWnsPush.removeToast(tag: _demoTag, group: _demoGroup);
    _add('removed toast (tag $_demoTag, group $_demoGroup)');
  });

  Future<void> _removeAllToasts() => _run('removeAllToasts', () async {
    await FlutterWnsPush.removeAllToasts();
    _add('removed all toasts');
  });

  // --- 0.4.0 features -------------------------------------------------------

  // An image shipped as a Flutter asset sits next to the exe.
  String get _assetIcon => [
    File(Platform.resolvedExecutable).parent.path,
    'data',
    'flutter_assets',
    'assets',
    'toast_icon.ico',
  ].join(Platform.pathSeparator);

  Future<void> _checkToastClicks() => _run('getToastClickSupport', () async {
    final support = await FlutterWnsPush.getToastClickSupport();
    _add(
      'toast clicks: ${support.ready ? 'ready' : 'NOT ready'} '
      '(${support.code}) ${support.reason}',
    );
    final status = await FlutterWnsPush.getStatus();
    if (status.appUserModelIdChanged) {
      _add(
        'AppUserModelID changed: ${status.appUserModelId} -> '
        '${status.currentAppUserModelId}',
      );
    }
  });

  Future<void> _cleanUp({required bool dryRun}) =>
      _run('cleanUpToastRegistrations', () async {
        final list = await FlutterWnsPush.cleanUpToastRegistrations(
          dryRun: dryRun,
        );
        _add(
          '${dryRun ? 'would remove' : 'removed'} ${list.length} '
          'registration(s)',
        );
        for (final r in list) {
          _add('  $r');
        }
      });

  Future<void> _showRichToast() => _run('showRichToast', () async {
    await FlutterWnsPush.showRichToast(
      WnsToast(
        texts: const ['My App', 'Anna: see you at 5?'],
        arguments: 'action=open&conversation=42',
        attribution: 'via My App',
        appLogo: WnsToastImage(_assetIcon, circle: true),
        inputs: const [
          WnsToastTextBox('reply', placeholder: 'Type a reply'),
          WnsToastSelectionBox(
            'mood',
            title: 'Mood',
            defaultId: 'ok',
            items: [
              WnsToastSelection('ok', 'OK'),
              WnsToastSelection('late', 'Running late'),
            ],
          ),
        ],
        buttons: const [
          WnsToastButton(
            'Send',
            arguments: 'action=reply&conversation=42',
            inputId: 'reply',
          ),
          WnsToastButton('Open', arguments: 'action=open&conversation=42'),
        ],
      ),
      tag: 'conversation-42',
      group: 'messages',
    );
    _add('rich toast shown: type a reply and press Send');
  });

  static const _progressTag = 'download';
  double _progress = 0;

  Future<void> _showProgressToast() =>
      _run('showRichToast (progress)', () async {
        _progress = 0;
        await FlutterWnsPush.showRichToast(
          const WnsToast(
            texts: ['Downloading'],
            progress: WnsToastProgress(
              status: 'Starting...',
              value: 0,
              title: 'file.zip',
              valueLabel: '0 / 4 MB',
            ),
            audio: WnsToastAudio.silent(),
          ),
          tag: _progressTag,
        );
        _add('progress toast shown (tag $_progressTag)');
      });

  Future<void> _advanceProgress() => _run('updateToastProgress', () async {
    _progress = (_progress + 0.25).clamp(0, 1);
    final done = _progress >= 1;
    final updated = await FlutterWnsPush.updateToastProgress(
      tag: _progressTag,
      progress: WnsToastProgress(
        status: done ? 'Done' : 'Downloading...',
        value: _progress,
        title: 'file.zip',
        valueLabel: '${(_progress * 4).round()} / 4 MB',
      ),
    );
    _add(
      updated
          ? 'progress ${(_progress * 100).round()}%'
          : 'progress toast is gone (dismissed or removed)',
    );
  });

  Future<void> _showReminder() => _run('showRichToast (reminder)', () async {
    await FlutterWnsPush.showRichToast(
      const WnsToast(
        texts: ['Reminder', 'Team meeting in 10 minutes'],
        arguments: 'action=meeting',
        scenario: WnsToastScenario.reminder,
        inputs: [
          WnsToastSelectionBox(
            'snoozeTime',
            defaultId: '5',
            items: [
              WnsToastSelection('5', '5 minutes'),
              WnsToastSelection('15', '15 minutes'),
            ],
          ),
        ],
        buttons: [
          WnsToastButton.snooze(selectionId: 'snoozeTime'),
          WnsToastButton.dismiss(),
        ],
        audio: WnsToastAudio('ms-winsoundevent:Notification.Reminder'),
      ),
    );
    _add('reminder toast shown');
  });

  Future<void> _scheduleToast() => _run('scheduleToast', () async {
    final at = DateTime.now().add(const Duration(seconds: 10));
    await FlutterWnsPush.scheduleToast(
      id: 'demo',
      deliveryTime: at,
      toast: const WnsToast(
        texts: ['Scheduled toast', 'Shown 10 seconds after you asked'],
        arguments: 'action=scheduled',
      ),
      tag: 'scheduled',
    );
    _add('toast scheduled for $at (id demo); you can close the app');
  });

  Future<void> _listScheduled() => _run('getScheduledToasts', () async {
    final list = await FlutterWnsPush.getScheduledToasts();
    _add('${list.length} scheduled: $list');
  });

  Future<void> _cancelScheduled() => _run('cancelScheduledToasts', () async {
    final count = await FlutterWnsPush.cancelScheduledToasts(id: 'demo');
    _add('cancelled $count scheduled toast(s)');
  });

  Future<void> _setBadge() => _run('setBadgeCount', () async {
    await FlutterWnsPush.setBadgeCount(5);
    _add('badge set to 5');
  });

  Future<void> _setBadgeGlyph() => _run('setBadgeGlyph', () async {
    await FlutterWnsPush.setBadgeGlyph(WnsBadgeGlyph.newMessage);
    _add('badge set to newMessage');
  });

  Future<void> _clearBadge() => _run('clearBadge', () async {
    await FlutterWnsPush.clearBadge();
    _add('badge cleared');
  });

  @override
  void dispose() {
    _lifecycle.dispose();
    for (final s in _subscriptions) {
      s.cancel();
    }
    _remoteId.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final channelUri = _channel?.uri;
    return Scaffold(
      appBar: AppBar(title: const Text('WNS push example')),
      body: Padding(
        padding: const EdgeInsets.all(16),
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.stretch,
          children: [
            Text(
              'Supported: ${_supported ?? '...'}   '
              'Windows App SDK: ${_status?.windowsAppSdk ?? '...'}   '
              'Bootstrap: ${_status?.bootstrapResult ?? '...'}   '
              'Toasts: ${_status?.toastBackend ?? '...'}   '
              'Last click: ${_status?.bringToFrontResult ?? '...'}   '
              'Toast setting: ${_toastSetting?.setting.name ?? '...'}'
              ' / ${_toastSetting?.quiet.name ?? '...'}',
            ),
            const SizedBox(height: 12),
            TextField(
              key: const ValueKey('remoteId'),
              controller: _remoteId,
              decoration: const InputDecoration(
                labelText: 'Remote ID (Entra app GUID)',
                helperText:
                    'A GUID is required (bad_args otherwise). Use the '
                    'Application (client) ID to receive pushes; the '
                    'placeholder only tests channel creation.',
                border: OutlineInputBorder(),
              ),
            ),
            const SizedBox(height: 12),
            Wrap(
              spacing: 8,
              runSpacing: 8,
              children: [
                FilledButton(
                  key: const ValueKey('createChannel'),
                  onPressed: _busy ? null : _createChannel,
                  child: const Text('Create channel'),
                ),
                OutlinedButton(
                  key: const ValueKey('unregister'),
                  onPressed: _busy ? null : _unregister,
                  child: const Text('Unregister'),
                ),
                OutlinedButton(
                  key: const ValueKey('showToast'),
                  onPressed: _busy ? null : _showToast,
                  child: const Text('Show local test toast'),
                ),
                OutlinedButton(
                  key: const ValueKey('showTaggedToast'),
                  onPressed: _busy ? null : _showTaggedToast,
                  child: const Text('Show tagged toast'),
                ),
                OutlinedButton(
                  key: const ValueKey('removeTaggedToast'),
                  onPressed: _busy ? null : _removeTaggedToast,
                  child: const Text('Remove tagged toast'),
                ),
                OutlinedButton(
                  key: const ValueKey('removeAllToasts'),
                  onPressed: _busy ? null : _removeAllToasts,
                  child: const Text('Remove all toasts'),
                ),
                OutlinedButton(
                  key: const ValueKey('setToastIdentity'),
                  onPressed: _busy ? null : _setToastIdentity,
                  child: const Text('Set toast name and icon'),
                ),
                FilterChip(
                  key: const ValueKey('bringToFront'),
                  label: const Text('Bring to front on toast click'),
                  selected: _bringToFront,
                  onSelected: _busy ? null : _setBringToFront,
                ),
              ],
            ),
            const SizedBox(height: 8),
            Wrap(
              spacing: 8,
              runSpacing: 8,
              children: [
                for (final (key, label, action) in [
                  ('checkToastClicks', 'Check toast clicks', _checkToastClicks),
                  (
                    'cleanUpDryRun',
                    'Stale registrations (dry run)',
                    () => _cleanUp(dryRun: true),
                  ),
                  (
                    'cleanUp',
                    'Remove stale registrations',
                    () => _cleanUp(dryRun: false),
                  ),
                  ('showRichToast', 'Rich toast (reply)', _showRichToast),
                  ('showProgressToast', 'Progress toast', _showProgressToast),
                  ('advanceProgress', 'Advance progress', _advanceProgress),
                  ('showReminder', 'Reminder toast', _showReminder),
                  (
                    'showBackgroundButtonToast',
                    'Background button toast',
                    _showBackgroundButtonToast,
                  ),
                  ('toastSetting', 'Toast setting', _showToastSetting),
                  ('scheduleToast', 'Schedule toast in 10 s', _scheduleToast),
                  ('listScheduled', 'List scheduled', _listScheduled),
                  ('cancelScheduled', 'Cancel scheduled', _cancelScheduled),
                  ('setBadge', 'Badge 5', _setBadge),
                  ('setBadgeGlyph', 'Badge glyph', _setBadgeGlyph),
                  ('clearBadge', 'Clear badge', _clearBadge),
                ])
                  OutlinedButton(
                    key: ValueKey(key),
                    onPressed: _busy ? null : action,
                    child: Text(label),
                  ),
              ],
            ),

            const SizedBox(height: 12),
            Row(
              children: [
                Expanded(
                  child: SelectableText(
                    'Channel URI: ${channelUri ?? '(none)'}',
                    key: const ValueKey('channelUri'),
                  ),
                ),
                IconButton(
                  tooltip: 'Copy channel URI',
                  icon: const Icon(Icons.copy),
                  onPressed: channelUri == null
                      ? null
                      : () =>
                            Clipboard.setData(ClipboardData(text: channelUri)),
                ),
              ],
            ),
            const Divider(),
            const Text('Log'),
            Expanded(
              child: ListView.builder(
                itemCount: _log.length,
                itemBuilder: (context, i) => SelectableText(
                  _log[i],
                  style: const TextStyle(fontFamily: 'Consolas', fontSize: 12),
                ),
              ),
            ),
          ],
        ),
      ),
    );
  }
}
