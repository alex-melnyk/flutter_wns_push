/// A rich toast, built from typed parts instead of hand-written XML.
///
/// The native side turns it into toast XML and XML-escapes every value. Show
/// it with `FlutterWnsPush.showRichToast` or schedule it with
/// `FlutterWnsPush.scheduleToast`. Clicks, button presses and input values
/// arrive like any other toast click: on `onToastActivated` /
/// `onToastActivatedDetails` while the app runs, and in
/// `getInitialActivation()` when the click starts the app.
///
/// Invalid content (no text, more than 3 lines, more than 5 buttons or
/// inputs, a button that names an unknown input, a progress value outside
/// 0..1, ...) fails with a `PlatformException` with code `bad_args`.
class WnsToast {
  const WnsToast({
    required this.texts,
    this.arguments,
    this.attribution,
    this.appLogo,
    this.heroImage,
    this.inlineImages = const [],
    this.inputs = const [],
    this.buttons = const [],
    this.progress,
    this.scenario = WnsToastScenario.standard,
    this.audio,
    this.longDuration = false,
  });

  /// Text lines, 1 to 3. The first is shown as the title.
  final List<String> texts;

  /// Returned in `WnsToastActivation.arguments` when the user clicks the
  /// toast body (the toast's `launch` attribute).
  final String? arguments;

  /// A small line under the texts, for example "via My App".
  final String? attribution;

  /// Replaces the app icon on the toast. Can be cropped to a circle.
  final WnsToastImage? appLogo;

  /// A large image at the top of the toast.
  final WnsToastImage? heroImage;

  /// Images under the texts, at most 3.
  final List<WnsToastImage> inlineImages;

  /// Text boxes and selection boxes, at most 5. Their values arrive in
  /// `WnsToastActivation.userInput`, keyed by id.
  final List<WnsToastInput> inputs;

  /// Buttons, at most 5.
  final List<WnsToastButton> buttons;

  /// A progress bar. A toast with one needs a `tag` (to update it later with
  /// `FlutterWnsPush.updateToastProgress`).
  final WnsToastProgress? progress;

  /// How Windows treats the toast. [WnsToastScenario.reminder],
  /// [WnsToastScenario.alarm] and [WnsToastScenario.incomingCall] stay on
  /// screen until the user acts; Windows applies them only to a toast with at
  /// least one button.
  final WnsToastScenario scenario;

  /// The sound. `null` plays the default sound.
  final WnsToastAudio? audio;

  /// Shows the toast for about 25 seconds instead of about 7. Looping audio
  /// sets it too.
  final bool longDuration;

  /// The map sent to the native side.
  Map<String, Object?> toMap() => {
    'texts': texts,
    'arguments': ?arguments,
    'attribution': ?attribution,
    if (appLogo != null) 'appLogo': appLogo!.toMap(),
    if (heroImage != null) 'heroImage': heroImage!.toMap(),
    if (inlineImages.isNotEmpty)
      'inlineImages': [for (final image in inlineImages) image.toMap()],
    if (inputs.isNotEmpty)
      'inputs': [for (final input in inputs) input.toMap()],
    if (buttons.isNotEmpty)
      'buttons': [for (final button in buttons) button.toMap()],
    if (progress != null) 'progress': progress!.toMap(),
    if (scenario != WnsToastScenario.standard) 'scenario': scenario.wireName,
    if (audio != null) 'audio': audio!.toMap(),
    if (longDuration) 'longDuration': true,
  };
}

/// An image on a toast.
///
/// [source] is an absolute file path (`C:\...`, turned into a `file:///`
/// URI), or a `file:///`, `ms-appx:///`, `ms-appdata:///`, `http://` or
/// `https://` URI. Windows shows web images only for packaged apps with the
/// internet capability; an unpackaged app should use local files. The file
/// must still exist when Windows shows the toast.
class WnsToastImage {
  const WnsToastImage(this.source, {this.alt, this.circle = false});

  final String source;

  /// Alternative text for screen readers.
  final String? alt;

  /// Crops the image to a circle. Used only for `WnsToast.appLogo`.
  final bool circle;

  Map<String, Object?> toMap() => {
    'source': source,
    'alt': ?alt,
    if (circle) 'circle': true,
  };
}

/// An input field on a toast: [WnsToastTextBox] or [WnsToastSelectionBox].
sealed class WnsToastInput {
  const WnsToastInput(this.id, {this.title});

  /// The key of the value in `WnsToastActivation.userInput`. Unique per toast.
  final String id;

  /// A label above the field.
  final String? title;

  Map<String, Object?> toMap();
}

/// A text box, for example for an inline reply. Put a [WnsToastButton] with
/// `inputId` set to its [id] next to it.
final class WnsToastTextBox extends WnsToastInput {
  const WnsToastTextBox(
    super.id, {
    super.title,
    this.placeholder,
    this.defaultValue,
  });

  final String? placeholder;
  final String? defaultValue;

  @override
  Map<String, Object?> toMap() => {
    'type': 'text',
    'id': id,
    'title': ?title,
    'placeholder': ?placeholder,
    'defaultValue': ?defaultValue,
  };
}

/// A drop-down list with 1 to 5 [items].
final class WnsToastSelectionBox extends WnsToastInput {
  const WnsToastSelectionBox(
    super.id, {
    required this.items,
    super.title,
    this.defaultId,
  });

  final List<WnsToastSelection> items;

  /// The id of the item selected at first.
  final String? defaultId;

  @override
  Map<String, Object?> toMap() => {
    'type': 'selection',
    'id': id,
    'title': ?title,
    'defaultId': ?defaultId,
    'items': [
      for (final item in items) {'id': item.id, 'content': item.content},
    ],
  };
}

/// One item of a [WnsToastSelectionBox]. The [id] is what arrives in
/// `userInput`.
class WnsToastSelection {
  const WnsToastSelection(this.id, this.content);

  final String id;
  final String content;
}

/// A button on a toast.
class WnsToastButton {
  /// A button that brings the app to the foreground (starting it if needed)
  /// and reports [arguments] and the input values, like a click on the toast.
  ///
  /// With [inputId] set to a [WnsToastTextBox] id, the button sits next to
  /// that text box. [image] is an icon, with the same rules as
  /// [WnsToastImage.source].
  const WnsToastButton(
    String this.content, {
    this.arguments = '',
    this.inputId,
    this.image,
  }) : kind = 'foreground';

  /// A button that is handled in the background: it reports [arguments] and
  /// the input values like a click, but does not bring the app window
  /// forward, even when `FlutterWnsPush.setBringToFrontOnToastClick` is on
  /// (`activationType="background"`). Use it for actions that need no UI,
  /// such as "Decline" or "Mark as read".
  ///
  /// While the app runs, the press arrives on
  /// `FlutterWnsPush.onToastActivatedDetails` with
  /// [WnsToastActivation.background] set and `bringToFront` `skipped`. When
  /// the app is closed, Windows starts it as for any toast click, and
  /// `FlutterWnsPush.getInitialActivation()` reports it with
  /// [WnsToastActivation.background] set; the plugin keeps the window
  /// hidden, so the app can handle the press and exit without showing UI.
  /// See "Background buttons" in doc/client.md.
  ///
  /// The plugin marks the arguments with
  /// `FlutterWnsPush.backgroundArgumentsPrefix` in the toast XML and removes
  /// it before reporting. [inputId] and [image] work as for the default
  /// constructor.
  const WnsToastButton.background(
    String this.content, {
    this.arguments = '',
    this.inputId,
    this.image,
  }) : kind = 'background';

  /// A button that dismisses the toast, handled by Windows (no click is
  /// reported). Without [content] Windows shows its own label.
  const WnsToastButton.dismiss({this.content})
    : kind = 'dismiss',
      arguments = '',
      inputId = null,
      image = null;

  /// A button that snoozes the toast, handled by Windows (no click is
  /// reported). [selectionId] names a [WnsToastSelectionBox] whose item ids
  /// are the snooze times in minutes; without it Windows uses its default.
  /// Use it with [WnsToastScenario.reminder] or [WnsToastScenario.alarm].
  const WnsToastButton.snooze({this.content, String? selectionId})
    : kind = 'snooze',
      arguments = '',
      inputId = selectionId,
      image = null;

  /// `foreground`, `background`, `dismiss` or `snooze`.
  final String kind;
  final String? content;
  final String arguments;
  final String? inputId;
  final String? image;

  Map<String, Object?> toMap() => {
    'kind': kind,
    'content': ?content,
    if (kind == 'foreground' || kind == 'background') 'arguments': arguments,
    'inputId': ?inputId,
    'image': ?image,
  };
}

/// The values of a toast progress bar.
class WnsToastProgress {
  /// [value] is between 0 and 1. With [indeterminate] the bar moves without a
  /// value. [status] is shown under the bar (it may be empty); [title] above
  /// it; [valueLabel] replaces the percentage.
  ///
  /// [title] and [valueLabel] can be updated later only if the first toast
  /// had them; pass every field again in each update.
  const WnsToastProgress({
    required this.status,
    this.value,
    this.indeterminate = false,
    this.title,
    this.valueLabel,
  }) : assert(
         indeterminate || value != null,
         'value is required unless indeterminate is true',
       );

  final String status;
  final double? value;
  final bool indeterminate;
  final String? title;
  final String? valueLabel;

  Map<String, Object?> toMap() => {
    'status': status,
    'value': ?value,
    if (indeterminate) 'indeterminate': true,
    'title': ?title,
    'valueLabel': ?valueLabel,
  };
}

/// How Windows treats a toast.
enum WnsToastScenario {
  /// A normal toast.
  standard('default'),

  /// Stays on screen until the user acts.
  reminder('reminder'),

  /// Stays on screen and loops its sound.
  alarm('alarm'),

  /// Stays on screen, for calls.
  incomingCall('incomingCall'),

  /// Breaks through Do Not Disturb (Windows 11 only; the call fails with
  /// `unsupported` on older Windows). The user must allow important
  /// notifications for the app.
  urgent('urgent');

  const WnsToastScenario(this.wireName);

  final String wireName;
}

/// The sound of a toast.
class WnsToastAudio {
  /// A sound: a `ms-winsoundevent:` sound such as
  /// `ms-winsoundevent:Notification.Reminder`, or an `ms-appx:///` /
  /// `ms-appdata:///` URI. Windows plays only these for most apps; a file
  /// path is passed on, but Windows may ignore it for an unpackaged app.
  /// With [loop] the sound repeats while the toast is shown (the toast is
  /// then shown longer).
  const WnsToastAudio(String this.source, {this.loop = false}) : silent = false;

  /// No sound.
  const WnsToastAudio.silent() : source = null, loop = false, silent = true;

  final String? source;
  final bool loop;
  final bool silent;

  Map<String, Object?> toMap() =>
      silent ? {'silent': true} : {'source': source, if (loop) 'loop': true};
}
