#include <gtest/gtest.h>

#include <string>

#include "toast_content.h"

namespace flutter_wns_push {
namespace test {

namespace {

using flutter::EncodableList;
using flutter::EncodableMap;
using flutter::EncodableValue;

EncodableValue V(const char* text) { return EncodableValue(std::string(text)); }

EncodableMap Toast(EncodableMap extra = {}) {
  EncodableMap toast{{V("texts"), EncodableValue(EncodableList{V("Title")})}};
  for (auto& pair : extra) toast[pair.first] = pair.second;
  return toast;
}

std::string Build(const EncodableMap& toast, RichToast* out = nullptr,
                  ProgressMode mode = ProgressMode::kBound) {
  RichToast local;
  return BuildRichToast(toast, mode, out ? out : &local);
}

std::string Xml(const EncodableMap& toast,
                ProgressMode mode = ProgressMode::kBound) {
  RichToast out;
  const std::string problem = BuildRichToast(toast, mode, &out);
  EXPECT_EQ(problem, "");
  return out.xml;
}

bool Contains(const std::string& text, const std::string& part) {
  return text.find(part) != std::string::npos;
}

}  // namespace

// --- Map accessors -----------------------------------------------------------

TEST(MapAccessors, ReadTypedValues) {
  EncodableMap map{{V("b"), EncodableValue(true)},
                   {V("i"), EncodableValue(int32_t{7})},
                   {V("l"), EncodableValue(int64_t{1} << 40)},
                   {V("d"), EncodableValue(0.5)},
                   {V("s"), V("x")}};
  EXPECT_TRUE(GetBool(map, "b", false));
  EXPECT_TRUE(GetBool(map, "missing", true));
  EXPECT_FALSE(GetBool(map, "s", false));
  double d = 0;
  EXPECT_TRUE(GetNumber(map, "i", &d));
  EXPECT_EQ(d, 7);
  EXPECT_TRUE(GetNumber(map, "d", &d));
  EXPECT_EQ(d, 0.5);
  EXPECT_FALSE(GetNumber(map, "s", &d));
  int64_t l = 0;
  EXPECT_TRUE(GetInt64(map, "l", &l));
  EXPECT_EQ(l, int64_t{1} << 40);
  EXPECT_FALSE(GetInt64(map, "d", &l));
  EXPECT_EQ(GetMap(map, "s"), nullptr);
  EXPECT_EQ(GetList(map, "s"), nullptr);
}

// --- FilePathToUri / ToastResourceUri ----------------------------------------

TEST(FilePathToUri, DrivePath) {
  EXPECT_EQ(FilePathToUri(L"C:\\My App\\img#1.png"),
            "file:///C:/My%20App/img%231.png");
}

TEST(FilePathToUri, UncPath) {
  EXPECT_EQ(FilePathToUri(L"\\\\server\\share\\a.png"),
            "file://server/share/a.png");
}

TEST(FilePathToUri, EncodesPercentAndQuestionMark) {
  EXPECT_EQ(FilePathToUri(L"D:/a%b?.png"), "file:///D:/a%25b%3F.png");
}

TEST(FilePathToUri, KeepsNonAsciiAsUtf8) {
  EXPECT_EQ(FilePathToUri(L"C:\\caf\u00e9.png"), "file:///C:/caf\xC3\xA9.png");
}

TEST(FilePathToUri, RejectsRelativeAndDevicePaths) {
  EXPECT_EQ(FilePathToUri(L"img.png"), "");
  EXPECT_EQ(FilePathToUri(L"C:img.png"), "");
  EXPECT_EQ(FilePathToUri(L"\\img.png"), "");
  EXPECT_EQ(FilePathToUri(L"\\\\?\\C:\\img.png"), "");
}

TEST(ToastResourceUri, AcceptsUrisAsIs) {
  std::string uri;
  EXPECT_EQ(ToastResourceUri("https://example.com/a.png",
                             ToastResourceKind::kImage, "image", &uri),
            "");
  EXPECT_EQ(uri, "https://example.com/a.png");
  EXPECT_EQ(ToastResourceUri("ms-appx:///Assets/a.png",
                             ToastResourceKind::kImage, "image", &uri),
            "");
  EXPECT_EQ(ToastResourceUri("ms-winsoundevent:Notification.Reminder",
                             ToastResourceKind::kAudio, "audio", &uri),
            "");
  EXPECT_EQ(uri, "ms-winsoundevent:Notification.Reminder");
}

TEST(ToastResourceUri, TurnsPathsIntoFileUris) {
  std::string uri;
  EXPECT_EQ(ToastResourceUri("C:\\a b.png", ToastResourceKind::kImage, "image",
                             &uri),
            "");
  EXPECT_EQ(uri, "file:///C:/a%20b.png");
}

TEST(ToastResourceUri, RejectsWrongKindAndBadInput) {
  std::string uri = "unchanged";
  EXPECT_NE(ToastResourceUri("ms-winsoundevent:Notification.Default",
                             ToastResourceKind::kImage, "image", &uri),
            "");
  EXPECT_NE(ToastResourceUri("https://example.com/a.wav",
                             ToastResourceKind::kAudio, "audio", &uri),
            "");
  EXPECT_NE(ToastResourceUri("relative.png", ToastResourceKind::kImage,
                             "image", &uri),
            "");
  EXPECT_NE(ToastResourceUri("", ToastResourceKind::kImage, "image", &uri), "");
  EXPECT_NE(ToastResourceUri("\xFF", ToastResourceKind::kImage, "image", &uri),
            "");
  EXPECT_EQ(uri, "unchanged");
}

// --- BuildRichToast ----------------------------------------------------------

TEST(BuildRichToast, MinimalToast) {
  EXPECT_EQ(Xml(Toast()),
            "<toast launch=\"\"><visual><binding template=\"ToastGeneric\">"
            "<text>Title</text></binding></visual></toast>");
}

TEST(BuildRichToast, EscapesEveryValue) {
  const std::string evil = "<&\"'>";
  EncodableMap toast{
      {V("arguments"), EncodableValue(evil)},
      {V("texts"), EncodableValue(EncodableList{EncodableValue(evil)})},
      {V("attribution"), EncodableValue(evil)},
      {V("appLogo"), EncodableValue(EncodableMap{
                         {V("source"), V("https://example.com/a.png?x=1&y=2")},
                         {V("alt"), EncodableValue(evil)}})},
      {V("inputs"),
       EncodableValue(EncodableList{EncodableValue(EncodableMap{
           {V("type"), V("text")},
           {V("id"), EncodableValue(evil)},
           {V("placeholder"), EncodableValue(evil)}})})},
      {V("buttons"),
       EncodableValue(EncodableList{EncodableValue(EncodableMap{
           {V("content"), EncodableValue(evil)},
           {V("arguments"), EncodableValue(evil)},
           {V("inputId"), EncodableValue(evil)}})})},
  };
  const std::string xml = Xml(toast);
  EXPECT_FALSE(Contains(xml, evil));
  EXPECT_TRUE(Contains(xml, "launch=\"&lt;&amp;&quot;&apos;&gt;\""));
  EXPECT_TRUE(Contains(xml, "<text>&lt;&amp;&quot;&apos;&gt;</text>"));
  EXPECT_TRUE(Contains(xml, "src=\"https://example.com/a.png?x=1&amp;y=2\""));
  EXPECT_TRUE(Contains(xml, "hint-inputId=\"&lt;&amp;&quot;&apos;&gt;\""));
}

TEST(BuildRichToast, DropsInvalidControlCharacters) {
  EncodableMap toast{{V("texts"), EncodableValue(EncodableList{
                                      EncodableValue(std::string("a\x01\x1F" "b"))})}};
  EXPECT_TRUE(Contains(Xml(toast), "<text>ab</text>"));
}

TEST(BuildRichToast, TextsAndAttribution) {
  const std::string xml = Xml(Toast({
      {V("texts"), EncodableValue(EncodableList{V("One"), V("Two"), V("Three")})},
      {V("attribution"), V("via Example")},
  }));
  EXPECT_TRUE(Contains(xml,
                       "<text>One</text><text>Two</text><text>Three</text>"
                       "<text placement=\"attribution\">via Example</text>"));
}

TEST(BuildRichToast, RejectsMissingOrTooManyTexts) {
  EXPECT_NE(Build(EncodableMap{}), "");
  EXPECT_NE(Build(Toast({{V("texts"), EncodableValue(EncodableList{})}})), "");
  EXPECT_NE(Build(Toast({{V("texts"), EncodableValue(EncodableList{
                                           V("1"), V("2"), V("3"), V("4")})}})),
            "");
  EXPECT_NE(Build(Toast({{V("texts"),
                          EncodableValue(EncodableList{EncodableValue(1)})}})),
            "");
}

TEST(BuildRichToast, Images) {
  const std::string xml = Xml(Toast({
      {V("appLogo"), EncodableValue(EncodableMap{{V("source"), V("C:\\logo.png")},
                                                 {V("circle"), EncodableValue(true)}})},
      {V("heroImage"),
       EncodableValue(EncodableMap{{V("source"), V("ms-appx:///hero.png")}})},
      {V("inlineImages"),
       EncodableValue(EncodableList{EncodableValue(
           EncodableMap{{V("source"), V("https://example.com/i.png")},
                        {V("alt"), V("Inline")}})})},
  }));
  EXPECT_TRUE(Contains(xml,
                       "<image placement=\"appLogoOverride\" "
                       "src=\"file:///C:/logo.png\" hint-crop=\"circle\"/>"));
  EXPECT_TRUE(Contains(xml,
                       "<image placement=\"hero\" src=\"ms-appx:///hero.png\"/>"));
  EXPECT_TRUE(Contains(
      xml, "<image src=\"https://example.com/i.png\" alt=\"Inline\"/>"));
}

TEST(BuildRichToast, RejectsBadImages) {
  EXPECT_NE(Build(Toast({{V("heroImage"), EncodableValue(EncodableMap{})}})), "");
  EXPECT_NE(Build(Toast({{V("heroImage"),
                          EncodableValue(EncodableMap{{V("source"), V("x.png")}})}})),
            "");
  EncodableList four;
  for (int i = 0; i < 4; ++i) {
    four.push_back(EncodableValue(EncodableMap{{V("source"), V("C:\\a.png")}}));
  }
  EXPECT_NE(Build(Toast({{V("inlineImages"), EncodableValue(four)}})), "");
}

TEST(BuildRichToast, InputsAndButtons) {
  const std::string xml = Xml(Toast({
      {V("inputs"),
       EncodableValue(EncodableList{
           EncodableValue(EncodableMap{{V("type"), V("text")},
                                       {V("id"), V("reply")},
                                       {V("placeholder"), V("Type a reply")}}),
           EncodableValue(EncodableMap{
               {V("type"), V("selection")},
               {V("id"), V("snoozeTime")},
               {V("defaultId"), V("5")},
               {V("items"), EncodableValue(EncodableList{
                                EncodableValue(EncodableMap{
                                    {V("id"), V("5")}, {V("content"), V("5 min")}}),
                                EncodableValue(EncodableMap{
                                    {V("id"), V("15")},
                                    {V("content"), V("15 min")}})})}}),
       })},
      {V("buttons"),
       EncodableValue(EncodableList{
           EncodableValue(EncodableMap{{V("content"), V("Send")},
                                       {V("arguments"), V("action=reply")},
                                       {V("inputId"), V("reply")}}),
           EncodableValue(EncodableMap{{V("kind"), V("snooze")},
                                       {V("inputId"), V("snoozeTime")}}),
           EncodableValue(EncodableMap{{V("kind"), V("dismiss")}}),
       })},
  }));
  EXPECT_TRUE(Contains(
      xml,
      "<actions><input id=\"reply\" type=\"text\" placeHolderContent=\"Type a "
      "reply\"/><input id=\"snoozeTime\" type=\"selection\" "
      "defaultInput=\"5\"><selection id=\"5\" content=\"5 min\"/><selection "
      "id=\"15\" content=\"15 min\"/></input>"));
  EXPECT_TRUE(Contains(xml,
                       "<action content=\"Send\" arguments=\"action=reply\" "
                       "activationType=\"foreground\" hint-inputId=\"reply\"/>"));
  EXPECT_TRUE(Contains(xml,
                       "<action content=\"\" arguments=\"snooze\" "
                       "activationType=\"system\" hint-inputId=\"snoozeTime\"/>"));
  EXPECT_TRUE(Contains(xml,
                       "<action content=\"\" arguments=\"dismiss\" "
                       "activationType=\"system\"/></actions>"));
}

TEST(BuildRichToast, BackgroundButtonCarriesTheMarker) {
  const std::string xml = Xml(Toast({
      {V("inputs"), EncodableValue(EncodableList{EncodableValue(
                        EncodableMap{{V("type"), V("text")}, {V("id"), V("note")}})})},
      {V("buttons"),
       EncodableValue(EncodableList{
           EncodableValue(EncodableMap{{V("kind"), V("background")},
                                       {V("content"), V("Decline")},
                                       {V("arguments"), V("action=decline&id=7")},
                                       {V("inputId"), V("note")}}),
           EncodableValue(EncodableMap{{V("kind"), V("background")},
                                       {V("content"), V("Later")}}),
       })},
  }));
  EXPECT_TRUE(Contains(
      xml,
      "<action content=\"Decline\" "
      "arguments=\"__wns_background:action=decline&amp;id=7\" "
      "activationType=\"background\" hint-inputId=\"note\"/>"));
  EXPECT_TRUE(Contains(xml,
                       "<action content=\"Later\" arguments=\"__wns_background:\" "
                       "activationType=\"background\"/>"));
}

TEST(BuildRichToast, RejectsBadInputsAndButtons) {
  auto input = [](const char* type, const char* id) {
    return EncodableValue(EncodableMap{{V("type"), V(type)}, {V("id"), V(id)}});
  };
  // Duplicate ids, unknown type, selection without items.
  EXPECT_NE(Build(Toast({{V("inputs"), EncodableValue(EncodableList{
                                           input("text", "a"), input("text", "a")})}})),
            "");
  EXPECT_NE(Build(Toast({{V("inputs"),
                          EncodableValue(EncodableList{input("date", "a")})}})),
            "");
  EXPECT_NE(Build(Toast({{V("inputs"),
                          EncodableValue(EncodableList{input("selection", "a")})}})),
            "");
  // Too many inputs.
  EncodableList six;
  for (int i = 0; i < 6; ++i) {
    six.push_back(input("text", std::to_string(i).c_str()));
  }
  EXPECT_NE(Build(Toast({{V("inputs"), EncodableValue(six)}})), "");
  // Button without content, unknown input, snooze pointing at a text input.
  EXPECT_NE(Build(Toast({{V("buttons"), EncodableValue(EncodableList{
                                            EncodableValue(EncodableMap{})})}})),
            "");
  EXPECT_NE(Build(Toast({{V("buttons"),
                          EncodableValue(EncodableList{EncodableValue(EncodableMap{
                              {V("content"), V("Go")}, {V("inputId"), V("x")}})})}})),
            "");
  EXPECT_NE(Build(Toast({{V("inputs"), EncodableValue(EncodableList{input("text", "t")})},
                         {V("buttons"),
                          EncodableValue(EncodableList{EncodableValue(EncodableMap{
                              {V("kind"), V("snooze")}, {V("inputId"), V("t")}})})}})),
            "");
  // Unknown kind; a background button without content.
  EXPECT_NE(Build(Toast({{V("buttons"),
                          EncodableValue(EncodableList{EncodableValue(
                              EncodableMap{{V("kind"), V("protocol")},
                                           {V("content"), V("x")}})})}})),
            "");
  EXPECT_NE(Build(Toast({{V("buttons"),
                          EncodableValue(EncodableList{EncodableValue(
                              EncodableMap{{V("kind"), V("background")}})})}})),
            "");
  // Too many buttons.
  EncodableList buttons;
  for (int i = 0; i < 6; ++i) {
    buttons.push_back(EncodableValue(EncodableMap{{V("content"), V("b")}}));
  }
  EXPECT_NE(Build(Toast({{V("buttons"), EncodableValue(buttons)}})), "");
}

TEST(BuildRichToast, SelectionDefaultMustBeAnItem) {
  EncodableMap selection{
      {V("type"), V("selection")},
      {V("id"), V("s")},
      {V("defaultId"), V("missing")},
      {V("items"), EncodableValue(EncodableList{EncodableValue(
                       EncodableMap{{V("id"), V("a")}, {V("content"), V("A")}})})}};
  EXPECT_NE(Build(Toast({{V("inputs"),
                          EncodableValue(EncodableList{EncodableValue(selection)})}})),
            "");
}

TEST(BuildRichToast, BoundProgress) {
  RichToast out;
  EXPECT_EQ(Build(Toast({{V("progress"),
                          EncodableValue(EncodableMap{{V("status"), V("Downloading")},
                                                      {V("value"), EncodableValue(0.25)},
                                                      {V("title"), V("file.zip")}})}}),
                  &out),
            "");
  EXPECT_TRUE(Contains(out.xml,
                       "<progress title=\"{progressTitle}\" "
                       "value=\"{progressValue}\" status=\"{progressStatus}\"/>"));
  ASSERT_TRUE(out.progress.has_value());
  EXPECT_EQ(out.progress->status, "Downloading");
  EXPECT_EQ(out.progress->value, 0.25);
  EXPECT_EQ(out.progress->title.value_or(""), "file.zip");
  EXPECT_FALSE(out.progress->value_label.has_value());
}

TEST(BuildRichToast, LiteralProgress) {
  const std::string xml = Xml(
      Toast({{V("progress"),
              EncodableValue(EncodableMap{{V("status"), V("Done <soon>")},
                                          {V("value"), EncodableValue(0.5)},
                                          {V("valueLabel"), V("1/2")}})}}),
      ProgressMode::kLiteral);
  EXPECT_TRUE(Contains(xml,
                       "<progress value=\"0.5\" valueStringOverride=\"1/2\" "
                       "status=\"Done &lt;soon&gt;\"/>"));
}

TEST(BuildRichToast, IndeterminateProgress) {
  const EncodableMap toast =
      Toast({{V("progress"),
              EncodableValue(EncodableMap{{V("status"), V("")},
                                          {V("indeterminate"), EncodableValue(true)}})}});
  // Bound, the value stays a binding, so that updates can change it.
  EXPECT_TRUE(Contains(Xml(toast), "value=\"{progressValue}\""));
  EXPECT_TRUE(
      Contains(Xml(toast, ProgressMode::kLiteral), "value=\"indeterminate\""));
}

TEST(ProgressDataValues, BindingValues) {
  ToastProgressValues progress;
  progress.value = 0.75;
  progress.status = "Uploading";
  auto values = ProgressDataValues(progress);
  ASSERT_EQ(values.size(), 2u);
  EXPECT_EQ(values[0].first, L"progressValue");
  EXPECT_EQ(values[0].second, L"0.75");
  EXPECT_EQ(values[1].first, L"progressStatus");
  EXPECT_EQ(values[1].second, L"Uploading");

  progress.indeterminate = true;
  progress.title = "file.zip";
  progress.value_label = "3/4";
  values = ProgressDataValues(progress);
  ASSERT_EQ(values.size(), 4u);
  EXPECT_EQ(values[0].second, L"indeterminate");
  EXPECT_EQ(values[2].first, L"progressTitle");
  EXPECT_EQ(values[2].second, L"file.zip");
  EXPECT_EQ(values[3].first, L"progressValueString");
  EXPECT_EQ(values[3].second, L"3/4");
}

TEST(ParseToastProgress, Validates) {
  ToastProgressValues out;
  EXPECT_NE(ParseToastProgress(EncodableMap{{V("value"), EncodableValue(0.5)}},
                               "progress", &out),
            "");
  EXPECT_NE(ParseToastProgress(EncodableMap{{V("status"), V("")}}, "progress",
                               &out),
            "");
  EXPECT_NE(ParseToastProgress(
                EncodableMap{{V("status"), V("")}, {V("value"), EncodableValue(1.5)}},
                "progress", &out),
            "");
  EXPECT_NE(ParseToastProgress(
                EncodableMap{{V("status"), V("")}, {V("value"), EncodableValue(-0.1)}},
                "progress", &out),
            "");
  EXPECT_EQ(ParseToastProgress(
                EncodableMap{{V("status"), V("s")}, {V("value"), EncodableValue(1)}},
                "progress", &out),
            "");
  EXPECT_EQ(out.value, 1);
}

TEST(BuildRichToast, ScenarioAudioAndDuration) {
  RichToast out;
  EXPECT_EQ(Build(Toast({{V("scenario"), V("urgent")},
                         {V("audio"),
                          EncodableValue(EncodableMap{
                              {V("source"), V("ms-winsoundevent:Notification.Looping.Alarm")},
                              {V("loop"), EncodableValue(true)}})}}),
                  &out),
            "");
  EXPECT_TRUE(out.urgent);
  EXPECT_TRUE(Contains(out.xml, "<toast launch=\"\" scenario=\"urgent\" duration=\"long\">"));
  EXPECT_TRUE(Contains(out.xml,
                       "<audio src=\"ms-winsoundevent:Notification.Looping.Alarm\" "
                       "loop=\"true\"/></toast>"));

  const std::string silent = Xml(Toast({
      {V("scenario"), V("reminder")},
      {V("audio"), EncodableValue(EncodableMap{{V("silent"), EncodableValue(true)}})},
  }));
  EXPECT_TRUE(Contains(silent, "scenario=\"reminder\">"));
  EXPECT_TRUE(Contains(silent, "<audio silent=\"true\"/>"));

  EXPECT_FALSE(Contains(Xml(Toast({{V("scenario"), V("default")}})), "scenario"));
  EXPECT_TRUE(Contains(Xml(Toast({{V("longDuration"), EncodableValue(true)}})),
                       "duration=\"long\""));
}

TEST(BuildRichToast, RejectsBadScenarioAndAudio) {
  EXPECT_NE(Build(Toast({{V("scenario"), V("loud")}})), "");
  EXPECT_NE(Build(Toast({{V("audio"), EncodableValue(EncodableMap{})}})), "");
  EXPECT_NE(Build(Toast({{V("audio"),
                          EncodableValue(EncodableMap{{V("source"), V("https://x/a.wav")}})}})),
            "");
}

TEST(BuildRichToast, LeavesOutputAloneOnError) {
  RichToast out;
  out.xml = "unchanged";
  EXPECT_NE(Build(Toast({{V("scenario"), V("loud")}}), &out), "");
  EXPECT_EQ(out.xml, "unchanged");
}

TEST(IsUrgentScenarioSupported, NeedsWindows11Build) {
  EXPECT_FALSE(IsUrgentScenarioSupported(19045));
  EXPECT_FALSE(IsUrgentScenarioSupported(22000));
  EXPECT_TRUE(IsUrgentScenarioSupported(22546));
  EXPECT_TRUE(IsUrgentScenarioSupported(26100));
}

// --- Scheduled toasts --------------------------------------------------------

TEST(ValidateScheduledToastId, AcceptsUpTo16CodeUnits) {
  std::wstring out;
  const std::string sixteen(16, 'a');
  EXPECT_EQ(ValidateScheduledToastId(&sixteen, true, &out), "");
  EXPECT_EQ(out, std::wstring(16, L'a'));
}

TEST(ValidateScheduledToastId, RejectsInvalid) {
  std::wstring out = L"unchanged";
  const std::string seventeen(17, 'a');
  const std::string empty;
  const std::string long_text(70, 'a');
  EXPECT_NE(ValidateScheduledToastId(&seventeen, true, &out), "");
  EXPECT_NE(ValidateScheduledToastId(&long_text, true, &out), "");
  EXPECT_NE(ValidateScheduledToastId(&empty, true, &out), "");
  EXPECT_NE(ValidateScheduledToastId(nullptr, true, &out), "");
  EXPECT_EQ(ValidateScheduledToastId(nullptr, false, &out), "");
  EXPECT_EQ(out, L"unchanged");
}

TEST(ValidateDeliveryTime, MustBeInTheFuture) {
  EXPECT_EQ(ValidateDeliveryTime(2000, 1000), "");
  EXPECT_NE(ValidateDeliveryTime(1000, 1000), "");
  EXPECT_NE(ValidateDeliveryTime(0, 5000), "");
}

// --- Badges ------------------------------------------------------------------

TEST(ParseBadgeGlyph, KnownNames) {
  EXPECT_EQ(ParseBadgeGlyph("none"), 0);
  EXPECT_EQ(ParseBadgeGlyph("newMessage"), 9);
  EXPECT_EQ(ParseBadgeGlyph("unavailable"), 12);
}

TEST(ParseBadgeGlyph, UnknownNames) {
  EXPECT_EQ(ParseBadgeGlyph(""), -1);
  EXPECT_EQ(ParseBadgeGlyph("NewMessage"), -1);
  EXPECT_EQ(ParseBadgeGlyph("star"), -1);
}

TEST(ValidateBadgeCount, Range) {
  EXPECT_EQ(ValidateBadgeCount(0), "");
  EXPECT_EQ(ValidateBadgeCount(100), "");
  EXPECT_EQ(ValidateBadgeCount(0x7FFFFFFF), "");
  EXPECT_NE(ValidateBadgeCount(-1), "");
  EXPECT_NE(ValidateBadgeCount(int64_t{0x80000000}), "");
}

TEST(BuildBadgeXml, EscapesValue) {
  EXPECT_EQ(BuildBadgeXml("7"), "<badge value=\"7\"/>");
  EXPECT_EQ(BuildBadgeXml("newMessage"), "<badge value=\"newMessage\"/>");
  EXPECT_EQ(BuildBadgeXml("a\"b"), "<badge value=\"a&quot;b\"/>");
}

}  // namespace test
}  // namespace flutter_wns_push
