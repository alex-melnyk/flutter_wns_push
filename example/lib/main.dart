import 'dart:async';
import 'dart:io';

import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'package:flutter_wns_push/flutter_wns_push.dart';

void main() {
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
  // Prefill with: flutter run --dart-define=WNS_REMOTE_ID=<guid>
  final _remoteId = TextEditingController(
    text: const String.fromEnvironment('WNS_REMOTE_ID'),
  );
  final _log = <String>[];
  final _subscriptions = <StreamSubscription<Object?>>[];

  bool? _supported;
  WnsStatus? _status;
  WnsChannel? _channel;
  bool _busy = false;

  @override
  void initState() {
    super.initState();
    _subscriptions
      ..add(FlutterWnsPush.onRawMessage.listen((m) => _add('raw: $m')))
      ..add(
        FlutterWnsPush.onToastActivatedDetails.listen(
          (a) => _add('toast clicked: ${a.arguments} ${a.userInput}'),
        ),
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

  @override
  void dispose() {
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
              'Toasts: ${_status?.toastBackend ?? '...'}',
            ),
            const SizedBox(height: 12),
            TextField(
              key: const ValueKey('remoteId'),
              controller: _remoteId,
              decoration: const InputDecoration(
                labelText: 'Remote ID (Entra app GUID)',
                helperText: 'Use the Application (client) ID.',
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
