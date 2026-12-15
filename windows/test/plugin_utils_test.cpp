#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

#include "plugin_utils.h"

namespace flutter_wns_push {
namespace test {

namespace {

using flutter::EncodableMap;
using flutter::EncodableValue;

bool IsGuid(const GUID& g, unsigned long d1, unsigned short d2,
            unsigned short d3, unsigned char d4_0, unsigned char d4_7) {
  return g.Data1 == d1 && g.Data2 == d2 && g.Data3 == d3 &&
         g.Data4[0] == d4_0 && g.Data4[7] == d4_7;
}

}  // namespace

// --- ParseGuid -------------------------------------------------------------

TEST(ParseGuid, AcceptsPlainGuid) {
  GUID guid{};
  ASSERT_TRUE(ParseGuid("12345678-9abc-def0-1234-56789abcdef0", &guid));
  EXPECT_TRUE(IsGuid(guid, 0x12345678, 0x9abc, 0xdef0, 0x12, 0xf0));
}

TEST(ParseGuid, AcceptsBracedGuid) {
  GUID guid{};
  ASSERT_TRUE(ParseGuid("{12345678-9abc-def0-1234-56789abcdef0}", &guid));
  EXPECT_TRUE(IsGuid(guid, 0x12345678, 0x9abc, 0xdef0, 0x12, 0xf0));
}

TEST(ParseGuid, AcceptsUpperCase) {
  GUID guid{};
  ASSERT_TRUE(ParseGuid("ABCDEF01-2345-6789-ABCD-EF0123456789", &guid));
  EXPECT_EQ(guid.Data1, 0xABCDEF01u);
}

TEST(ParseGuid, TrimsSurroundingWhitespace) {
  GUID guid{};
  EXPECT_TRUE(ParseGuid("  \t12345678-9abc-def0-1234-56789abcdef0\r\n", &guid));
}

TEST(ParseGuid, AcceptsAllZeroGuid) {
  GUID guid{1, 2, 3, {1, 1, 1, 1, 1, 1, 1, 1}};
  ASSERT_TRUE(ParseGuid("00000000-0000-0000-0000-000000000000", &guid));
  const GUID zero{};
  EXPECT_TRUE(IsEqualGUID(guid, zero));
}

TEST(ParseGuid, RejectsEmptyString) {
  GUID guid{};
  EXPECT_FALSE(ParseGuid("", &guid));
}

TEST(ParseGuid, RejectsWhitespaceOnly) {
  GUID guid{};
  EXPECT_FALSE(ParseGuid("   ", &guid));
}

TEST(ParseGuid, RejectsGarbage) {
  GUID guid{};
  EXPECT_FALSE(ParseGuid("not-a-guid", &guid));
  EXPECT_FALSE(ParseGuid("hello world", &guid));
}

TEST(ParseGuid, RejectsWrongLength) {
  GUID guid{};
  EXPECT_FALSE(ParseGuid("12345678-9abc-def0-1234-56789abcdef", &guid));
  EXPECT_FALSE(ParseGuid("12345678-9abc-def0-1234-56789abcdef00", &guid));
}

TEST(ParseGuid, RejectsNonHexCharacters) {
  GUID guid{};
  EXPECT_FALSE(ParseGuid("1234567g-9abc-def0-1234-56789abcdef0", &guid));
}

TEST(ParseGuid, RejectsMissingDashes) {
  GUID guid{};
  EXPECT_FALSE(ParseGuid("123456789abcdef0123456789abcdef0", &guid));
}

TEST(ParseGuid, RejectsUnbalancedBraces) {
  GUID guid{};
  EXPECT_FALSE(ParseGuid("{12345678-9abc-def0-1234-56789abcdef0", &guid));
  EXPECT_FALSE(ParseGuid("12345678-9abc-def0-1234-56789abcdef0}", &guid));
}

TEST(ParseGuid, RejectsInvalidUtf8) {
  GUID guid{};
  EXPECT_FALSE(ParseGuid("\xff\xfe\xfd", &guid));
}

// --- XmlEscape -------------------------------------------------------------

TEST(XmlEscape, LeavesPlainTextAlone) {
  EXPECT_EQ(XmlEscape("Hello world 123"), "Hello world 123");
  EXPECT_EQ(XmlEscape(""), "");
}

TEST(XmlEscape, EscapesAllFiveSpecialCharacters) {
  EXPECT_EQ(XmlEscape("&<>\"'"), "&amp;&lt;&gt;&quot;&apos;");
}

TEST(XmlEscape, EscapesAmpersandOnlyOnce) {
  EXPECT_EQ(XmlEscape("a&amp;b"), "a&amp;amp;b");
}

TEST(XmlEscape, KeepsUtf8Bytes) {
  EXPECT_EQ(XmlEscape("h\xC3\xA9llo \xE2\x9C\x93"), "h\xC3\xA9llo \xE2\x9C\x93");
}

TEST(XmlEscape, NeutralisesMarkupInjection) {
  EXPECT_EQ(XmlEscape("\"><script>x</script>"),
            "&quot;&gt;&lt;script&gt;x&lt;/script&gt;");
}

// --- HResultToString -------------------------------------------------------

TEST(HResultToString, FormatsAsEightHexDigits) {
  EXPECT_EQ(HResultToString(S_OK), "0x00000000");
  EXPECT_EQ(HResultToString(E_FAIL), "0x80004005");
  EXPECT_EQ(HResultToString(E_INVALIDARG), "0x80070057");
  EXPECT_EQ(HResultToString(static_cast<HRESULT>(0x12)), "0x00000012");
}

// --- ClassifyPushRegisterFailure -------------------------------------------

TEST(ClassifyPushRegisterFailure, ClassNotRegisteredMeansRuntimeMissing) {
  EXPECT_EQ(ClassifyPushRegisterFailure(REGDB_E_CLASSNOTREG),
            PushRegisterFailure::kRuntimeMissing);
  EXPECT_EQ(ClassifyPushRegisterFailure(static_cast<HRESULT>(0x80040154)),
            PushRegisterFailure::kRuntimeMissing);
}

TEST(ClassifyPushRegisterFailure, OtherErrorsAreTransient) {
  // ERROR_INVALID_STATE right after the PC starts: createChannel retries.
  EXPECT_EQ(ClassifyPushRegisterFailure(static_cast<HRESULT>(0x8007139F)),
            PushRegisterFailure::kTransient);
  EXPECT_EQ(ClassifyPushRegisterFailure(E_FAIL), PushRegisterFailure::kTransient);
  EXPECT_EQ(ClassifyPushRegisterFailure(E_ACCESSDENIED),
            PushRegisterFailure::kTransient);
  EXPECT_EQ(ClassifyPushRegisterFailure(
                HRESULT_FROM_WIN32(ERROR_ALREADY_REGISTERED)),
            PushRegisterFailure::kTransient);
}

TEST(PushRuntimeMissingReason, NamesTheSingletonAndTheHresult) {
  EXPECT_EQ(PushRuntimeMissingReason(REGDB_E_CLASSNOTREG),
            "Windows App Runtime Singleton package missing (0x80040154)");
}

// --- ChannelFailureCode ----------------------------------------------------

TEST(ChannelFailureCode, ClassNotRegisteredIsUnsupported) {
  EXPECT_STREQ(ChannelFailureCode(REGDB_E_CLASSNOTREG), "unsupported");
  EXPECT_STREQ(ChannelFailureCode(static_cast<HRESULT>(0x80040154)),
               "unsupported");
}

TEST(ChannelFailureCode, OtherErrorsAreChannelFailed) {
  EXPECT_STREQ(ChannelFailureCode(static_cast<HRESULT>(0x880403E8)),
               "channel_failed");
  EXPECT_STREQ(ChannelFailureCode(E_FAIL), "channel_failed");
  EXPECT_STREQ(ChannelFailureCode(S_OK), "channel_failed");
}

// --- DecideBringToFront ----------------------------------------------------

TEST(DecideBringToFront, BringsAWarmClickForward) {
  EXPECT_EQ(DecideBringToFront(true, false, true), BringToFrontResult::kBrought);
}

TEST(DecideBringToFront, OptOutWins) {
  EXPECT_EQ(DecideBringToFront(false, false, true),
            BringToFrontResult::kDisabled);
  EXPECT_EQ(DecideBringToFront(false, true, false),
            BringToFrontResult::kDisabled);
}

TEST(DecideBringToFront, ColdStartClickIsLeftToTheRunner) {
  EXPECT_EQ(DecideBringToFront(true, true, true),
            BringToFrontResult::kColdStart);
  EXPECT_EQ(DecideBringToFront(true, true, false),
            BringToFrontResult::kColdStart);
}

TEST(DecideBringToFront, NoWindow) {
  EXPECT_EQ(DecideBringToFront(true, false, false),
            BringToFrontResult::kNoWindow);
}

TEST(DecideBringToFront, BackgroundActivationIsAlwaysSkipped) {
  EXPECT_EQ(DecideBringToFront(true, false, true, true),
            BringToFrontResult::kSkipped);
  EXPECT_EQ(DecideBringToFront(false, false, true, true),
            BringToFrontResult::kSkipped);
  EXPECT_EQ(DecideBringToFront(true, true, true, true),
            BringToFrontResult::kSkipped);
  EXPECT_EQ(DecideBringToFront(true, false, false, true),
            BringToFrontResult::kSkipped);
}

// --- StripBackgroundMarker -------------------------------------------------

TEST(StripBackgroundMarker, RemovesTheMarker) {
  std::wstring arguments = L"__wns_background:action=decline";
  EXPECT_TRUE(StripBackgroundMarker(&arguments));
  EXPECT_EQ(arguments, L"action=decline");
  std::wstring empty = L"__wns_background:";
  EXPECT_TRUE(StripBackgroundMarker(&empty));
  EXPECT_EQ(empty, L"");
}

TEST(StripBackgroundMarker, LeavesOtherArgumentsAlone) {
  for (const wchar_t* text :
       {L"", L"action=accept", L"__wns_background", L"__WNS_BACKGROUND:x",
        L"x__wns_background:", L" __wns_background:x"}) {
    std::wstring arguments = text;
    EXPECT_FALSE(StripBackgroundMarker(&arguments));
    EXPECT_EQ(arguments, text);
  }
  EXPECT_FALSE(StripBackgroundMarker(nullptr));
}

// --- Toast setting and notification state ----------------------------------

TEST(ToastSettingName, NamesEveryNotificationSetting) {
  EXPECT_STREQ(ToastSettingName(0), "enabled");
  EXPECT_STREQ(ToastSettingName(1), "disabledForApplication");
  EXPECT_STREQ(ToastSettingName(2), "disabledForUser");
  EXPECT_STREQ(ToastSettingName(3), "disabledByGroupPolicy");
  EXPECT_STREQ(ToastSettingName(4), "disabledByManifest");
  EXPECT_STREQ(ToastSettingName(5), "unknown");
  EXPECT_STREQ(ToastSettingName(-1), "unknown");
}

TEST(IsToastSettingNotFound, OnlyElementNotFound) {
  EXPECT_TRUE(IsToastSettingNotFound(static_cast<HRESULT>(0x80070490)));
  EXPECT_TRUE(IsToastSettingNotFound(HRESULT_FROM_WIN32(ERROR_NOT_FOUND)));
  EXPECT_FALSE(IsToastSettingNotFound(S_OK));
  EXPECT_FALSE(IsToastSettingNotFound(E_ACCESSDENIED));
  EXPECT_FALSE(IsToastSettingNotFound(HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND)));
}

TEST(DefaultToastSettingName, NoPerAppEntryIsEnabledByDefault) {
  EXPECT_STREQ(DefaultToastSettingName(std::nullopt, std::nullopt), "enabled");
  EXPECT_STREQ(DefaultToastSettingName(std::nullopt, 1), "enabled");
  EXPECT_STREQ(DefaultToastSettingName(0, std::nullopt), "enabled");
}

TEST(DefaultToastSettingName, GlobalSwitchesStillApply) {
  EXPECT_STREQ(DefaultToastSettingName(std::nullopt, 0), "disabledForUser");
  EXPECT_STREQ(DefaultToastSettingName(1, std::nullopt),
               "disabledByGroupPolicy");
  // The policy wins over the user's switch.
  EXPECT_STREQ(DefaultToastSettingName(1, 0), "disabledByGroupPolicy");
  EXPECT_STREQ(DefaultToastSettingName(0, 0), "disabledForUser");
}

TEST(UserNotificationStateName, MapsEveryQunsValue) {
  EXPECT_STREQ(UserNotificationStateName(1), "busy");  // QUNS_NOT_PRESENT
  EXPECT_STREQ(UserNotificationStateName(2), "busy");  // QUNS_BUSY
  EXPECT_STREQ(UserNotificationStateName(3), "fullScreen");
  EXPECT_STREQ(UserNotificationStateName(4), "presentation");
  EXPECT_STREQ(UserNotificationStateName(5), "none");  // accepts notifications
  EXPECT_STREQ(UserNotificationStateName(6), "quietTime");
  EXPECT_STREQ(UserNotificationStateName(7), "fullScreen");  // QUNS_APP
  EXPECT_STREQ(UserNotificationStateName(0), "unknown");
  EXPECT_STREQ(UserNotificationStateName(8), "unknown");
}

TEST(BringToFrontResultName, NamesEveryResult) {
  EXPECT_STREQ(BringToFrontResultName(BringToFrontResult::kSkipped), "skipped");
  EXPECT_STREQ(BringToFrontResultName(BringToFrontResult::kNone), "none");
  EXPECT_STREQ(BringToFrontResultName(BringToFrontResult::kBrought), "brought");
  EXPECT_STREQ(BringToFrontResultName(BringToFrontResult::kRefused), "refused");
  EXPECT_STREQ(BringToFrontResultName(BringToFrontResult::kDisabled),
               "disabled");
  EXPECT_STREQ(BringToFrontResultName(BringToFrontResult::kColdStart),
               "coldStart");
  EXPECT_STREQ(BringToFrontResultName(BringToFrontResult::kNoWindow),
               "noWindow");
  EXPECT_STREQ(BringToFrontResultName(BringToFrontResult::kNotShown),
               "notShown");
}

// --- BringToFrontOutcome ---------------------------------------------------

TEST(BringToFrontOutcome, BroughtOnlyWhenShownAndForeground) {
  EXPECT_EQ(BringToFrontOutcome(true, true, true),
            BringToFrontResult::kBrought);
}

TEST(BringToFrontOutcome, ShownButNotForegroundIsRefused) {
  EXPECT_EQ(BringToFrontOutcome(true, true, false),
            BringToFrontResult::kRefused);
}

TEST(BringToFrontOutcome, NotShownWins) {
  EXPECT_EQ(BringToFrontOutcome(true, false, false),
            BringToFrontResult::kNotShown);
  EXPECT_EQ(BringToFrontOutcome(true, false, true),
            BringToFrontResult::kNotShown);
}

TEST(BringToFrontOutcome, DestroyedWindowIsNoWindow) {
  EXPECT_EQ(BringToFrontOutcome(false, false, false),
            BringToFrontResult::kNoWindow);
  EXPECT_EQ(BringToFrontOutcome(false, true, true),
            BringToFrontResult::kNoWindow);
}

// --- WaitSleepMs -----------------------------------------------------------

TEST(WaitSleepMs, SleepsOnePollWhenTimeIsLeft) {
  EXPECT_EQ(WaitSleepMs(1000, 1300, kWindowShowPollMs), kWindowShowPollMs);
}

TEST(WaitSleepMs, DoesNotSleepPastTheDeadline) {
  EXPECT_EQ(WaitSleepMs(1296, 1300, 10u), 4u);
}

TEST(WaitSleepMs, StopsAtOrAfterTheDeadline) {
  EXPECT_EQ(WaitSleepMs(1300, 1300, 10u), 0u);
  EXPECT_EQ(WaitSleepMs(1316, 1300, 10u), 0u);
}

TEST(WaitSleepMs, WaitsAreBounded) {
  EXPECT_EQ(kWindowShowWaitMs, 300u);
  EXPECT_EQ(kForegroundWaitMs, 100u);
}

// --- ShouldRetryPushRegister -----------------------------------------------

TEST(ShouldRetryPushRegister, FirstAttemptAlwaysRuns) {
  EXPECT_TRUE(ShouldRetryPushRegister(0, -1, kPushRegisterRetryIntervalMs));
  EXPECT_TRUE(ShouldRetryPushRegister(123, -1, kPushRegisterRetryIntervalMs));
}

TEST(ShouldRetryPushRegister, WaitsForTheInterval) {
  EXPECT_FALSE(ShouldRetryPushRegister(1000, 1000, 5000));
  EXPECT_FALSE(ShouldRetryPushRegister(5999, 1000, 5000));
  EXPECT_TRUE(ShouldRetryPushRegister(6000, 1000, 5000));
  EXPECT_TRUE(ShouldRetryPushRegister(60000, 1000, 5000));
}

TEST(ShouldRetryPushRegister, IntervalIsAboutFiveSeconds) {
  EXPECT_EQ(kPushRegisterRetryIntervalMs, 5000);
}

// --- WindowShowCommand -----------------------------------------------------

TEST(WindowShowCommand, RestoresAMinimizedWindow) {
  EXPECT_EQ(WindowShowCommand(true, true), SW_RESTORE);
  EXPECT_EQ(WindowShowCommand(true, false), SW_RESTORE);
}

TEST(WindowShowCommand, ShowsAHiddenWindow) {
  EXPECT_EQ(WindowShowCommand(false, false), SW_SHOW);
}

TEST(WindowShowCommand, LeavesAShownWindowAsItIs) {
  EXPECT_EQ(WindowShowCommand(false, true), -1);
}

// --- WindowShowInactiveCommand ---------------------------------------------

TEST(WindowShowInactiveCommand, ShowsWithoutActivation) {
  EXPECT_EQ(WindowShowInactiveCommand(true, true), SW_SHOWNOACTIVATE);
  EXPECT_EQ(WindowShowInactiveCommand(true, false), SW_SHOWNOACTIVATE);
  EXPECT_EQ(WindowShowInactiveCommand(false, false), SW_SHOWNOACTIVATE);
}

TEST(WindowShowInactiveCommand, LeavesAShownWindowAsItIs) {
  EXPECT_EQ(WindowShowInactiveCommand(false, true), -1);
}

// --- WindowStateName -------------------------------------------------------

TEST(WindowStateName, NamesEveryState) {
  EXPECT_STREQ(WindowStateName(false, true, true), "none");
  EXPECT_STREQ(WindowStateName(true, true, true), "minimized");
  EXPECT_STREQ(WindowStateName(true, false, true), "minimized");
  EXPECT_STREQ(WindowStateName(true, false, false), "hidden");
  EXPECT_STREQ(WindowStateName(true, true, false), "shown");
}

// --- IsAlreadyRegisteredResult ---------------------------------------------

TEST(IsAlreadyRegisteredResult, AcceptsErrorAlreadyRegistered) {
  EXPECT_TRUE(
      IsAlreadyRegisteredResult(HRESULT_FROM_WIN32(ERROR_ALREADY_REGISTERED)));
  EXPECT_TRUE(IsAlreadyRegisteredResult(static_cast<HRESULT>(0x800704DA)));
}

TEST(IsAlreadyRegisteredResult, RejectsOtherResults) {
  EXPECT_FALSE(IsAlreadyRegisteredResult(S_OK));
  EXPECT_FALSE(IsAlreadyRegisteredResult(E_FAIL));
  EXPECT_FALSE(IsAlreadyRegisteredResult(E_UNEXPECTED));
  EXPECT_FALSE(IsAlreadyRegisteredResult(
      HRESULT_FROM_WIN32(ERROR_OPERATION_IN_PROGRESS)));
  EXPECT_FALSE(
      IsAlreadyRegisteredResult(HRESULT_FROM_WIN32(ERROR_SERVICE_EXISTS)));
  EXPECT_FALSE(IsAlreadyRegisteredResult(HRESULT_FROM_WIN32(ERROR_NOT_FOUND)));
  // The bare Win32 code, not wrapped in an HRESULT.
  EXPECT_FALSE(
      IsAlreadyRegisteredResult(static_cast<HRESULT>(ERROR_ALREADY_REGISTERED)));
}

// --- GetString -------------------------------------------------------------

TEST(GetString, ReturnsStringValue) {
  EncodableMap map{{EncodableValue("k"), EncodableValue("v")}};
  const std::string* value = GetString(map, "k");
  ASSERT_NE(value, nullptr);
  EXPECT_EQ(*value, "v");
}

TEST(GetString, ReturnsNullForMissingKey) {
  EncodableMap map;
  EXPECT_EQ(GetString(map, "k"), nullptr);
}

TEST(GetString, ReturnsNullForNonStringValue) {
  EncodableMap map{{EncodableValue("n"), EncodableValue(42)},
                   {EncodableValue("null"), EncodableValue()}};
  EXPECT_EQ(GetString(map, "n"), nullptr);
  EXPECT_EQ(GetString(map, "null"), nullptr);
}

// --- BuildToastXml ---------------------------------------------------------

TEST(BuildToastXml, UsesRawXmlWhenGiven) {
  EncodableMap args{{EncodableValue("xml"), EncodableValue("<toast/>")},
                    {EncodableValue("title"), EncodableValue("ignored")}};
  EXPECT_EQ(BuildToastXml(args), "<toast/>");
}

TEST(BuildToastXml, BuildsGenericToastFromFields) {
  EncodableMap args{{EncodableValue("title"), EncodableValue("T")},
                    {EncodableValue("body"), EncodableValue("B")},
                    {EncodableValue("arguments"), EncodableValue("a=1")}};
  EXPECT_EQ(BuildToastXml(args),
            "<toast launch=\"a=1\"><visual><binding template=\"ToastGeneric\">"
            "<text>T</text><text>B</text></binding></visual></toast>");
}

TEST(BuildToastXml, MissingFieldsBecomeEmpty) {
  EXPECT_EQ(BuildToastXml(EncodableMap{}),
            "<toast launch=\"\"><visual><binding template=\"ToastGeneric\">"
            "<text></text><text></text></binding></visual></toast>");
}

TEST(BuildToastXml, EscapesFields) {
  EncodableMap args{{EncodableValue("title"), EncodableValue("<b>&")},
                    {EncodableValue("body"), EncodableValue("\"q\"")},
                    {EncodableValue("arguments"), EncodableValue("a=\"1\"&b=2")}};
  EXPECT_EQ(BuildToastXml(args),
            "<toast launch=\"a=&quot;1&quot;&amp;b=2\"><visual><binding "
            "template=\"ToastGeneric\"><text>&lt;b&gt;&amp;</text>"
            "<text>&quot;q&quot;</text></binding></visual></toast>");
}

TEST(BuildToastXml, NonStringXmlFallsBackToFields) {
  EncodableMap args{{EncodableValue("xml"), EncodableValue(5)},
                    {EncodableValue("title"), EncodableValue("T")}};
  EXPECT_NE(BuildToastXml(args).find("<text>T</text>"), std::string::npos);
}

// --- Receive path: payload, toast activation, launch kind -------------------

namespace {

std::vector<uint8_t> Bytes(const EncodableValue& value) {
  const auto* bytes = std::get_if<std::vector<uint8_t>>(&value);
  return bytes ? *bytes : std::vector<uint8_t>{0xEE};
}

std::string Str(const EncodableMap& map, const char* key) {
  const std::string* s = GetString(map, key);
  return s ? *s : "<missing>";
}

}  // namespace

TEST(WideToUtf8, EmptyIsEmpty) { EXPECT_EQ(WideToUtf8(L""), ""); }

TEST(WideToUtf8, Ascii) { EXPECT_EQ(WideToUtf8(L"hello"), "hello"); }

TEST(WideToUtf8, NonAscii) {
  EXPECT_EQ(WideToUtf8(L"caf\xE9 \x43F\x440\x438\x432\x435\x442"),
            "caf\xC3\xA9 \xD0\xBF\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82");
}

TEST(WideToUtf8, EmojiSurrogatePair) {
  // U+1F600 is the pair D83D DE00 in UTF-16 and F0 9F 98 80 in UTF-8.
  EXPECT_EQ(WideToUtf8(L"\xD83D\xDE00"), "\xF0\x9F\x98\x80");
}

TEST(WideToUtf8, EmbeddedNulIsKept) {
  const std::wstring text(L"a\0b", 3);
  EXPECT_EQ(WideToUtf8(text), std::string("a\0b", 3));
}

TEST(WideToUtf8, LoneSurrogateBecomesReplacementCharacter) {
  EXPECT_EQ(WideToUtf8(L"a\xD83D" L"b"), "a\xEF\xBF\xBD" "b");
}

TEST(WideToUtf8, LargeInput) {
  const std::wstring text(1 << 20, static_cast<wchar_t>(0xE9));
  const std::string out = WideToUtf8(text);
  ASSERT_EQ(out.size(), 2u << 20);
  EXPECT_EQ(out.substr(0, 4), "\xC3\xA9\xC3\xA9");
}

TEST(PayloadToValue, EmptyPayloadIsEmptyBytes) {
  EXPECT_TRUE(Bytes(PayloadToValue(nullptr, 0)).empty());
  const uint8_t unused = 1;
  EXPECT_TRUE(Bytes(PayloadToValue(&unused, 0)).empty());
}

TEST(PayloadToValue, BytesAreUnchanged) {
  const uint8_t data[] = {'{', '"', 'a', '"', ':', '1', '}'};
  EXPECT_EQ(Bytes(PayloadToValue(data, sizeof(data))),
            std::vector<uint8_t>(data, data + sizeof(data)));
}

TEST(PayloadToValue, Utf8EmojiBytesAreUnchanged) {
  const uint8_t data[] = {0xF0, 0x9F, 0x98, 0x80, 'o', 'k'};
  EXPECT_EQ(Bytes(PayloadToValue(data, sizeof(data))),
            std::vector<uint8_t>(data, data + sizeof(data)));
}

TEST(PayloadToValue, InvalidUtf8IsNotValidatedOrChanged) {
  // Dart decodes with allowMalformed; native must not alter or drop bytes.
  const uint8_t data[] = {0xFF, 0xFE, 0xC0, 0x80, 'x', 0x00, 'y'};
  EXPECT_EQ(Bytes(PayloadToValue(data, sizeof(data))),
            std::vector<uint8_t>(data, data + sizeof(data)));
}

TEST(PayloadToValue, LargePayload) {
  std::vector<uint8_t> data(4 << 20);
  for (size_t i = 0; i < data.size(); ++i) {
    data[i] = static_cast<uint8_t>(i * 31);
  }
  EXPECT_EQ(Bytes(PayloadToValue(data.data(), data.size())), data);
}

TEST(MakeToastActivation, ArgumentsAndUserInput) {
  const EncodableMap map = MakeToastActivation(
      L"action=reply&id=7", {{L"reply", L"hi \U0001F600"}, {L"choice", L"b"}});
  EXPECT_EQ(Str(map, "arguments"), "action=reply&id=7");
  const auto* input =
      std::get_if<EncodableMap>(&map.at(EncodableValue("userInput")));
  ASSERT_NE(input, nullptr);
  EXPECT_EQ(input->size(), 2u);
  EXPECT_EQ(Str(*input, "reply"), "hi \xF0\x9F\x98\x80");
  EXPECT_EQ(Str(*input, "choice"), "b");
}

TEST(MakeToastActivation, EmptyArgumentsAndInput) {
  const EncodableMap map = MakeToastActivation(L"", {});
  EXPECT_EQ(Str(map, "arguments"), "");
  const auto* input =
      std::get_if<EncodableMap>(&map.at(EncodableValue("userInput")));
  ASSERT_NE(input, nullptr);
  EXPECT_TRUE(input->empty());
}

TEST(MakeToastActivation, HasNoKindUnlessGiven) {
  EXPECT_EQ(MakeToastActivation(L"a", {}).count(EncodableValue("kind")), 0u);
  EXPECT_EQ(Str(MakeToastActivation(L"a", {}, "toast"), "kind"), "toast");
}

TEST(MakeToastActivation, DuplicateInputKeyKeepsLast) {
  const EncodableMap map = MakeToastActivation(L"", {{L"k", L"1"}, {L"k", L"2"}});
  const auto* input =
      std::get_if<EncodableMap>(&map.at(EncodableValue("userInput")));
  ASSERT_NE(input, nullptr);
  EXPECT_EQ(Str(*input, "k"), "2");
}

TEST(ActivationKindName, MapsEveryKind) {
  EXPECT_STREQ(ActivationKindName(ActivationKind::kLaunch), "launch");
  EXPECT_STREQ(ActivationKindName(ActivationKind::kPush), "push");
  EXPECT_STREQ(ActivationKindName(ActivationKind::kToast), "toast");
}

TEST(MakeActivation, LaunchAndUnknownHaveOnlyKind) {
  const EncodableMap launch = MakeActivation("launch");
  EXPECT_EQ(launch.size(), 1u);
  EXPECT_EQ(Str(launch, "kind"), "launch");
  EXPECT_EQ(Str(MakeActivation("unknown"), "kind"), "unknown");
}

TEST(MakePushActivation, KindAndPayload) {
  const uint8_t data[] = {'h', 'i'};
  const EncodableMap map = MakePushActivation(data, sizeof(data));
  EXPECT_EQ(Str(map, "kind"), "push");
  EXPECT_EQ(Bytes(map.at(EncodableValue("payload"))),
            (std::vector<uint8_t>{'h', 'i'}));
}

TEST(MakePushActivation, EmptyPayload) {
  const EncodableMap map = MakePushActivation(nullptr, 0);
  EXPECT_TRUE(Bytes(map.at(EncodableValue("payload"))).empty());
}

// --- Packaged or unpackaged -------------------------------------------------

TEST(IsPackagedResult, NoPackageIsUnpackaged) {
  EXPECT_FALSE(IsPackagedResult(15700));  // APPMODEL_ERROR_NO_PACKAGE
}

TEST(IsPackagedResult, InsufficientBufferMeansPackaged) {
  // The plugin asks with no buffer, so a packaged process gets this.
  EXPECT_TRUE(IsPackagedResult(ERROR_INSUFFICIENT_BUFFER));
}

TEST(IsPackagedResult, SuccessMeansPackaged) {
  EXPECT_TRUE(IsPackagedResult(ERROR_SUCCESS));
}

TEST(IsPackagedResult, OtherErrorsAreTreatedAsUnpackaged) {
  EXPECT_FALSE(IsPackagedResult(ERROR_INVALID_PARAMETER));
  EXPECT_FALSE(IsPackagedResult(ERROR_ACCESS_DENIED));
}

TEST(RuntimeModeName, NamesBothModes) {
  EXPECT_STREQ(RuntimeModeName(true), "packaged");
  EXPECT_STREQ(RuntimeModeName(false), "bootstrapper");
}

// --- Utf8ToWide ------------------------------------------------------------

TEST(Utf8ToWide, ConvertsAscii) { EXPECT_EQ(Utf8ToWide("abc"), L"abc"); }

TEST(Utf8ToWide, ConvertsNonAscii) {
  EXPECT_EQ(Utf8ToWide("\xD0\x96"), L"\u0416");
}

TEST(Utf8ToWide, EmptyGivesEmpty) { EXPECT_EQ(Utf8ToWide(""), L""); }

TEST(Utf8ToWide, InvalidUtf8GivesEmpty) {
  EXPECT_EQ(Utf8ToWide("\xC3\x28"), L"");
}

TEST(Utf8ToWide, RoundTripsWithWideToUtf8) {
  const std::string text = "Caf\xC3\xA9 \xE2\x9C\x93";
  EXPECT_EQ(WideToUtf8(Utf8ToWide(text)), text);
}

// --- IsSupportedToastIconExtension -----------------------------------------

TEST(IsSupportedToastIconExtension, AcceptsSupportedExtensions) {
  EXPECT_TRUE(IsSupportedToastIconExtension(L"C:\\a\\icon.png"));
  EXPECT_TRUE(IsSupportedToastIconExtension(L"C:\\a\\icon.ico"));
  EXPECT_TRUE(IsSupportedToastIconExtension(L"C:\\a\\icon.jpg"));
  EXPECT_TRUE(IsSupportedToastIconExtension(L"C:\\a\\icon.bmp"));
}

TEST(IsSupportedToastIconExtension, IgnoresCase) {
  EXPECT_TRUE(IsSupportedToastIconExtension(L"C:\\a\\ICON.PNG"));
  EXPECT_TRUE(IsSupportedToastIconExtension(L"C:\\a\\icon.Ico"));
}

TEST(IsSupportedToastIconExtension, RejectsOtherExtensions) {
  EXPECT_FALSE(IsSupportedToastIconExtension(L"C:\\a\\icon.jpeg"));
  EXPECT_FALSE(IsSupportedToastIconExtension(L"C:\\a\\icon.svg"));
  EXPECT_FALSE(IsSupportedToastIconExtension(L"C:\\a\\icon.png.txt"));
  EXPECT_FALSE(IsSupportedToastIconExtension(L"C:\\a\\icon"));
  EXPECT_FALSE(IsSupportedToastIconExtension(L""));
}

// --- ValidateToastIdentity -------------------------------------------------

class ValidateToastIdentityTest : public ::testing::Test {
 protected:
  void SetUp() override {
    dir_ = std::filesystem::temp_directory_path() /
           ("flutter_wns_push_test_" +
            std::to_string(::GetCurrentProcessId()));
    std::filesystem::create_directories(dir_);
    icon_ = dir_ / L"icon.png";
    std::ofstream(icon_) << "not really a png";
  }

  void TearDown() override {
    std::error_code ignored;
    std::filesystem::remove_all(dir_, ignored);
  }

  static std::string Utf8(const std::filesystem::path& path) {
    return WideToUtf8(path.wstring());
  }

  std::filesystem::path dir_;
  std::filesystem::path icon_;
};

TEST_F(ValidateToastIdentityTest, AcceptsNameAndExistingIcon) {
  std::wstring out;
  EXPECT_EQ(ValidateToastIdentity("My App", Utf8(icon_), &out), "");
  EXPECT_EQ(out, icon_.wstring());
}

TEST_F(ValidateToastIdentityTest, NormalisesSlashesAndDots) {
  std::string path = Utf8(dir_ / L"." / L"icon.png");
  for (char& c : path) {
    if (c == '\\') c = '/';
  }
  std::wstring out;
  EXPECT_EQ(ValidateToastIdentity("My App", path, &out), "");
  EXPECT_EQ(out, icon_.wstring());
}

TEST_F(ValidateToastIdentityTest, AcceptsNonAsciiPath) {
  const std::filesystem::path icon =
      dir_ / L"\u0437\u043D\u0430\u0447\u043E\u043A.ico";
  std::ofstream(icon) << "x";
  std::wstring out;
  EXPECT_EQ(ValidateToastIdentity("App", Utf8(icon), &out), "");
  EXPECT_EQ(out, icon.wstring());
}

TEST_F(ValidateToastIdentityTest, AcceptsNullOutput) {
  EXPECT_EQ(ValidateToastIdentity("App", Utf8(icon_), nullptr), "");
}

TEST_F(ValidateToastIdentityTest, RejectsEmptyOrBlankName) {
  std::wstring out;
  EXPECT_EQ(ValidateToastIdentity("", Utf8(icon_), &out),
            "displayName must not be empty");
  EXPECT_EQ(ValidateToastIdentity(" \t\r\n", Utf8(icon_), &out),
            "displayName must not be empty");
  EXPECT_TRUE(out.empty());
}

TEST_F(ValidateToastIdentityTest, RejectsEmptyIconPath) {
  EXPECT_EQ(ValidateToastIdentity("App", "", nullptr),
            "iconPath must not be empty");
}

TEST_F(ValidateToastIdentityTest, RejectsInvalidUtf8) {
  EXPECT_EQ(ValidateToastIdentity("App", "C:\\\xC3\x28.png", nullptr),
            "iconPath is not valid UTF-8");
}

TEST_F(ValidateToastIdentityTest, RejectsRelativePaths) {
  for (const char* path :
       {"icon.png", "assets\\icon.png", "\\icon.png", "C:icon.png"}) {
    const std::string problem = ValidateToastIdentity("App", path, nullptr);
    EXPECT_EQ(problem.rfind("iconPath must be an absolute path", 0), 0u)
        << path << ": " << problem;
  }
}

TEST_F(ValidateToastIdentityTest, RejectsUnsupportedExtension) {
  const std::filesystem::path svg = dir_ / L"icon.svg";
  std::ofstream(svg) << "x";
  const std::string problem = ValidateToastIdentity("App", Utf8(svg), nullptr);
  EXPECT_EQ(
      problem.rfind("iconPath must be a .png, .ico, .jpg or .bmp file", 0), 0u)
      << problem;
}

TEST_F(ValidateToastIdentityTest, RejectsMissingFile) {
  const std::string problem =
      ValidateToastIdentity("App", Utf8(dir_ / L"missing.png"), nullptr);
  EXPECT_EQ(problem.rfind("iconPath is not an existing file", 0), 0u)
      << problem;
}

TEST_F(ValidateToastIdentityTest, RejectsDirectory) {
  const std::filesystem::path folder = dir_ / L"folder.png";
  std::filesystem::create_directories(folder);
  const std::string problem =
      ValidateToastIdentity("App", Utf8(folder), nullptr);
  EXPECT_EQ(problem.rfind("iconPath is not an existing file", 0), 0u)
      << problem;
}

// --- ValidateToastTag ------------------------------------------------------

TEST(ValidateToastTag, MissingOptionalIsValidAndLeavesOutAlone) {
  std::wstring out = L"keep";
  EXPECT_EQ(ValidateToastTag(nullptr, "group", false, &out), "");
  EXPECT_EQ(out, L"keep");
}

TEST(ValidateToastTag, MissingRequiredIsRejected) {
  EXPECT_EQ(ValidateToastTag(nullptr, "tag", true, nullptr),
            "tag is required");
}

TEST(ValidateToastTag, AcceptsAndConverts) {
  const std::string value = "chat-42 \xC3\xA9";
  std::wstring out;
  EXPECT_EQ(ValidateToastTag(&value, "tag", true, &out), "");
  EXPECT_EQ(out, L"chat-42 \u00E9");
}

TEST(ValidateToastTag, RejectsEmpty) {
  const std::string value;
  EXPECT_EQ(ValidateToastTag(&value, "group", false, nullptr),
            "group must not be empty");
}

TEST(ValidateToastTag, RejectsInvalidUtf8) {
  const std::string value = "\xC3\x28";
  EXPECT_EQ(ValidateToastTag(&value, "tag", false, nullptr),
            "tag is not valid UTF-8");
}

TEST(ValidateToastTag, AcceptsExactly64CodeUnits) {
  const std::string value(kMaxToastTagLength, 'a');
  std::wstring out;
  EXPECT_EQ(ValidateToastTag(&value, "tag", true, &out), "");
  EXPECT_EQ(out.size(), kMaxToastTagLength);
}

TEST(ValidateToastTag, Rejects65CodeUnits) {
  const std::string value(kMaxToastTagLength + 1, 'a');
  const std::string problem = ValidateToastTag(&value, "tag", true, nullptr);
  EXPECT_EQ(problem.rfind("tag must be at most 64", 0), 0u) << problem;
}

TEST(ValidateToastTag, CountsUtf16CodeUnitsNotBytes) {
  // 32 emoji: 128 UTF-8 bytes, 64 UTF-16 code units (surrogate pairs).
  std::string value;
  for (int i = 0; i < 32; ++i) value += "\xF0\x9F\x98\x80";
  EXPECT_EQ(ValidateToastTag(&value, "group", false, nullptr), "");
  value += "a";
  EXPECT_NE(ValidateToastTag(&value, "group", false, nullptr), "");
}

// --- Toast activation command line ------------------------------------------

constexpr wchar_t kOurToastClick[] =
    LR"("C:\Program Files\App\app.exe" -WnsToastActivated -Embedding)";
constexpr wchar_t kSdkToastClick[] =
    LR"("C:\Program Files\App\app.exe" ----AppNotificationActivated:)";
constexpr wchar_t kPlainLaunch[] = LR"("C:\Program Files\App\app.exe")";
constexpr wchar_t kPushServerStart[] =
    LR"("C:\App\app.exe" ----WindowsAppRuntimePushServer:-Payload:"x" -Embedding)";
constexpr wchar_t kEmbeddingOnly[] = LR"("C:\App\app.exe" -Embedding)";
constexpr wchar_t kSlashEmbedding[] = LR"("C:\App\app.exe" /Embedding)";
constexpr wchar_t kFlagInExePath[] =
    LR"("C:\-WnsToastActivated\app.exe" --verbose)";
constexpr wchar_t kFlagOtherCase[] = LR"(app.exe -wnstoastactivated)";

TEST(IsToastActivationCommandLine, DetectsOurActivatorArgument) {
  EXPECT_TRUE(IsToastActivationCommandLine(kOurToastClick));
  EXPECT_TRUE(IsToastActivationCommandLine(kFlagOtherCase));
}

TEST(IsToastActivationCommandLine, DetectsWindowsAppSdkActivatorArgument) {
  EXPECT_TRUE(IsToastActivationCommandLine(kSdkToastClick));
  EXPECT_TRUE(IsToastActivationCommandLine(
      L"app.exe ----AppNotificationActivated:extra"));
}

TEST(IsToastActivationCommandLine, DetectsEmbeddingAlone) {
  EXPECT_TRUE(IsToastActivationCommandLine(kEmbeddingOnly));
  EXPECT_TRUE(IsToastActivationCommandLine(kSlashEmbedding));
}

TEST(IsToastActivationCommandLine, IgnoresOtherCommandLines) {
  EXPECT_FALSE(IsToastActivationCommandLine(L""));
  EXPECT_FALSE(IsToastActivationCommandLine(L"   "));
  EXPECT_FALSE(IsToastActivationCommandLine(kPlainLaunch));
  EXPECT_FALSE(IsToastActivationCommandLine(kPushServerStart));
  EXPECT_FALSE(IsToastActivationCommandLine(L"app.exe AppNotificationActivated"));
  EXPECT_FALSE(IsToastActivationCommandLine(L"app.exe -WnsToastActivatedX"));
}

TEST(IsToastActivationCommandLine, IgnoresTheExePath) {
  EXPECT_FALSE(IsToastActivationCommandLine(kFlagInExePath));
}

TEST(CanReadActivatedEventArgs, OnlyWhenNotAToastClick) {
  EXPECT_TRUE(CanReadActivatedEventArgs(kPlainLaunch));
  EXPECT_TRUE(CanReadActivatedEventArgs(kPushServerStart));
  EXPECT_FALSE(CanReadActivatedEventArgs(kOurToastClick));
  EXPECT_FALSE(CanReadActivatedEventArgs(kSdkToastClick));
}

// --- AppUserModelID and activator identity ----------------------------------

constexpr wchar_t kExePath[] = LR"(C:\Program Files\My App\my_app.exe)";

TEST(MakeToastActivatorCommand, QuotesThePathAndAddsTheFlag) {
  const std::wstring expected =
      LR"("C:\Program Files\My App\my_app.exe" -WnsToastActivated)";
  EXPECT_EQ(MakeToastActivatorCommand(kExePath), expected);
}

TEST(MakeToastActivatorCommand, IsDetectedAsAToastClick) {
  const std::wstring command = MakeToastActivatorCommand(kExePath) + L" -Embedding";
  EXPECT_TRUE(IsToastActivationCommandLine(command));
}

TEST(ExePathToAppIdKeyName, LowerCaseWithDotsLikeTheWindowsAppSdk) {
  const std::wstring expected = L"c:.program files.my app.my_app.exe";
  EXPECT_EQ(ExePathToAppIdKeyName(kExePath), expected);
}

TEST(DefaultToastDisplayName, UsesTheFileNameUpToTheFirstDot) {
  EXPECT_EQ(DefaultToastDisplayName(kExePath), L"My_app");
  EXPECT_EQ(DefaultToastDisplayName(L"D:\\a\\b.c.exe"), L"B");
  EXPECT_EQ(DefaultToastDisplayName(L"app"), L"App");
  EXPECT_EQ(DefaultToastDisplayName(L""), L"");
}

TEST(MakeNameBasedUuid, MatchesTheRfc4122Version5Vector) {
  // uuid.uuid5(uuid.NAMESPACE_DNS, "www.example.com") in Python.
  const GUID dns = {0x6ba7b810, 0x9dad, 0x11d1,
                    {0x80, 0xb4, 0x00, 0xc0, 0x4f, 0xd4, 0x30, 0xc8}};
  const GUID uuid = MakeNameBasedUuid(dns, "www.example.com");
  EXPECT_EQ(GuidToString(uuid), L"{2ED6657D-E927-568B-95E1-2665A8AEA6A2}");
}

TEST(ToastActivatorClsid, IsStableAndIgnoresCase) {
  const GUID a = ToastActivatorClsid(L"Vendor.App");
  EXPECT_TRUE(IsEqualGUID(a, ToastActivatorClsid(L"Vendor.App")));
  EXPECT_TRUE(IsEqualGUID(a, ToastActivatorClsid(L"vendor.app")));
}

TEST(ToastActivatorClsid, DiffersBetweenApps) {
  EXPECT_FALSE(IsEqualGUID(ToastActivatorClsid(L"Vendor.App"),
                           ToastActivatorClsid(L"Vendor.App2")));
  EXPECT_FALSE(IsEqualGUID(
      ToastActivatorClsid(L"{11111111-2222-3333-4444-555555555555}"),
      ToastActivatorClsid(L"{11111111-2222-3333-4444-555555555556}")));
}

TEST(ToastActivatorClsid, IsAVersion5Uuid) {
  const GUID clsid = ToastActivatorClsid(L"Vendor.App");
  EXPECT_EQ(clsid.Data3 >> 12, 5);
  EXPECT_EQ(clsid.Data4[0] & 0xC0, 0x80);
}

TEST(GuidToString, IsBracedUpperCase) {
  const GUID guid = {0x0a1b2c3d, 0x4e5f, 0x0607,
                     {0x08, 0x09, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff}};
  EXPECT_EQ(GuidToString(guid), L"{0A1B2C3D-4E5F-0607-0809-AABBCCDDEEFF}");
  GUID parsed{};
  ASSERT_TRUE(ParseGuid(WideToUtf8(GuidToString(guid)), &parsed));
  EXPECT_TRUE(IsEqualGUID(parsed, guid));
}

// --- Registry planning ------------------------------------------------------

namespace {

ToastRegistryTarget StartupTarget() {
  ToastRegistryTarget target;
  target.display_name = L"My_app";
  target.icon_uri = L"C:\\Users\\u\\AppData\\Local\\flutter_wns_push\\x.png";
  target.custom_activator = L"{AAAAAAAA-BBBB-5CCC-8DDD-EEEEEEEEEEEE}";
  target.local_server = L"\"C:\\App\\my_app.exe\" -WnsToastActivated";
  return target;
}

ToastRegistryState Registered(const ToastRegistryTarget& target) {
  ToastRegistryState state;
  state.display_name = target.display_name;
  state.icon_uri = target.icon_uri;
  state.icon_exists = true;
  state.custom_activator = target.custom_activator;
  state.local_server = target.local_server;
  return state;
}

bool Has(const std::vector<ToastRegistryWrite>& writes,
         ToastRegistryValue value, const std::wstring& data) {
  for (const auto& write : writes) {
    if (write.value == value && write.data == data) return true;
  }
  return false;
}

}  // namespace

TEST(PlanToastRegistryWrites, WritesEverythingOnAFreshPc) {
  const ToastRegistryTarget target = StartupTarget();
  const auto writes = PlanToastRegistryWrites(ToastRegistryState{}, target);
  EXPECT_EQ(writes.size(), 4u);
  EXPECT_TRUE(Has(writes, ToastRegistryValue::kDisplayName, target.display_name));
  EXPECT_TRUE(Has(writes, ToastRegistryValue::kIconUri, target.icon_uri));
  EXPECT_TRUE(Has(writes, ToastRegistryValue::kCustomActivator,
                  target.custom_activator));
  EXPECT_TRUE(Has(writes, ToastRegistryValue::kLocalServer, target.local_server));
}

TEST(PlanToastRegistryWrites, WritesNothingWhenUpToDate) {
  const ToastRegistryTarget target = StartupTarget();
  EXPECT_TRUE(PlanToastRegistryWrites(Registered(target), target).empty());
}

TEST(PlanToastRegistryWrites, ActivatorComparisonIgnoresCase) {
  const ToastRegistryTarget target = StartupTarget();
  ToastRegistryState state = Registered(target);
  state.custom_activator = L"{aaaaaaaa-bbbb-5ccc-8ddd-eeeeeeeeeeee}";
  state.local_server = L"\"c:\\app\\MY_APP.exe\" -wnstoastactivated";
  EXPECT_TRUE(PlanToastRegistryWrites(state, target).empty());
}

TEST(PlanToastRegistryWrites, ReplacesTheWindowsAppSdkActivator) {
  // Left by AppNotificationManager.Register() of plugin 0.3.x.
  const ToastRegistryTarget target = StartupTarget();
  ToastRegistryState state = Registered(target);
  state.custom_activator = L"{AC1665F9-0000-0000-0000-000000000000}";
  state.local_server = std::nullopt;
  const auto writes = PlanToastRegistryWrites(state, target);
  EXPECT_EQ(writes.size(), 2u);
  EXPECT_TRUE(Has(writes, ToastRegistryValue::kCustomActivator,
                  target.custom_activator));
  EXPECT_TRUE(Has(writes, ToastRegistryValue::kLocalServer, target.local_server));
}

TEST(PlanToastRegistryWrites, RewritesTheServerWhenTheExeMoved) {
  const ToastRegistryTarget target = StartupTarget();
  ToastRegistryState state = Registered(target);
  state.local_server = L"\"C:\\Old\\my_app.exe\" -WnsToastActivated";
  const auto writes = PlanToastRegistryWrites(state, target);
  ASSERT_EQ(writes.size(), 1u);
  EXPECT_EQ(writes[0].value, ToastRegistryValue::kLocalServer);
}

TEST(PlanToastRegistryWrites, StartupKeepsAnExistingNameAndIcon) {
  const ToastRegistryTarget target = StartupTarget();
  ToastRegistryState state = Registered(target);
  state.display_name = L"Name from setToastIdentity";
  state.icon_uri = L"C:\\App\\custom.png";
  EXPECT_TRUE(PlanToastRegistryWrites(state, target).empty());
}

TEST(PlanToastRegistryWrites, StartupReplacesAMissingIconFile) {
  const ToastRegistryTarget target = StartupTarget();
  ToastRegistryState state = Registered(target);
  state.icon_uri = L"C:\\Gone\\icon.png";
  state.icon_exists = false;
  const auto writes = PlanToastRegistryWrites(state, target);
  ASSERT_EQ(writes.size(), 1u);
  EXPECT_TRUE(Has(writes, ToastRegistryValue::kIconUri, target.icon_uri));
}

TEST(PlanToastRegistryWrites, StartupFillsAnEmptyName) {
  const ToastRegistryTarget target = StartupTarget();
  ToastRegistryState state = Registered(target);
  state.display_name = L"";
  const auto writes = PlanToastRegistryWrites(state, target);
  ASSERT_EQ(writes.size(), 1u);
  EXPECT_EQ(writes[0].value, ToastRegistryValue::kDisplayName);
}

TEST(PlanToastRegistryWrites, NoIconTargetLeavesTheIcon) {
  ToastRegistryTarget target = StartupTarget();
  target.icon_uri.clear();
  ToastRegistryState state = Registered(StartupTarget());
  state.icon_uri = std::nullopt;
  EXPECT_TRUE(PlanToastRegistryWrites(state, target).empty());
}

TEST(PlanToastRegistryWrites, SetToastIdentityReplacesNameAndIcon) {
  ToastRegistryTarget target = StartupTarget();
  ToastRegistryState state = Registered(target);
  target.display_name = L"My App";
  target.icon_uri = L"C:\\App\\data\\icon.png";
  target.replace_identity = true;
  const auto writes = PlanToastRegistryWrites(state, target);
  EXPECT_EQ(writes.size(), 2u);
  EXPECT_TRUE(Has(writes, ToastRegistryValue::kDisplayName, L"My App"));
  EXPECT_TRUE(Has(writes, ToastRegistryValue::kIconUri, target.icon_uri));
}

TEST(PlanToastRegistryWrites, SetToastIdentityWritesNothingWhenSame) {
  ToastRegistryTarget target = StartupTarget();
  target.replace_identity = true;
  EXPECT_TRUE(PlanToastRegistryWrites(Registered(target), target).empty());
}

// --- Package manifest -------------------------------------------------------

TEST(FindToastActivatorClsid, ReadsTheAttribute) {
  const std::string manifest =
      "<Extensions><desktop:Extension Category=\"windows.toastNotificationActivation\">"
      "<desktop:ToastNotificationActivation "
      "ToastActivatorCLSID=\"a1b2c3d4-0000-4000-8000-0000000000aa\" />"
      "</desktop:Extension></Extensions>";
  EXPECT_EQ(FindToastActivatorClsid(manifest),
            L"{A1B2C3D4-0000-4000-8000-0000000000AA}");
}

TEST(FindToastActivatorClsid, AcceptsBracesSingleQuotesAndSpaces) {
  const std::string manifest =
      "<x ToastActivatorCLSID = '{A1B2C3D4-0000-4000-8000-0000000000AA}'/>";
  EXPECT_EQ(FindToastActivatorClsid(manifest),
            L"{A1B2C3D4-0000-4000-8000-0000000000AA}");
}

TEST(FindToastActivatorClsid, EmptyWhenMissingOrInvalid) {
  EXPECT_EQ(FindToastActivatorClsid(""), L"");
  EXPECT_EQ(FindToastActivatorClsid("<Package><Applications/></Package>"), L"");
  EXPECT_EQ(FindToastActivatorClsid("<x ToastActivatorCLSID=\"@TOAST_CLSID@\"/>"),
            L"");
}

// --- Activation arguments ---------------------------------------------------

TEST(UserInputFromActivation, CopiesPairs) {
  const NOTIFICATION_USER_INPUT_DATA data[] = {{L"reply", L"hello"},
                                               {L"choice", L""}};
  const UserInput input = UserInputFromActivation(data, 2);
  ASSERT_EQ(input.size(), 2u);
  EXPECT_EQ(input[0].first, L"reply");
  EXPECT_EQ(input[0].second, L"hello");
  EXPECT_EQ(input[1].first, L"choice");
  EXPECT_EQ(input[1].second, L"");
}

TEST(UserInputFromActivation, SkipsNullKeysAndKeepsNullValuesEmpty) {
  const NOTIFICATION_USER_INPUT_DATA data[] = {{nullptr, L"x"},
                                               {L"k", nullptr}};
  const UserInput input = UserInputFromActivation(data, 2);
  ASSERT_EQ(input.size(), 1u);
  EXPECT_EQ(input[0].first, L"k");
  EXPECT_EQ(input[0].second, L"");
}

TEST(UserInputFromActivation, NullOrEmpty) {
  EXPECT_TRUE(UserInputFromActivation(nullptr, 3).empty());
  const NOTIFICATION_USER_INPUT_DATA data[] = {{L"k", L"v"}};
  EXPECT_TRUE(UserInputFromActivation(data, 0).empty());
}

TEST(UserInputFromActivation, MapsToTheDartEvent) {
  const NOTIFICATION_USER_INPUT_DATA data[] = {{L"reply", L"ok"}};
  const EncodableMap map = MakeToastActivation(
      L"action=open&id=7", UserInputFromActivation(data, 1),
      ActivationKindName(ActivationKind::kToast));
  EXPECT_EQ(std::get<std::string>(map.at(EncodableValue("arguments"))),
            "action=open&id=7");
  EXPECT_EQ(std::get<std::string>(map.at(EncodableValue("kind"))), "toast");
  const auto& input = std::get<EncodableMap>(map.at(EncodableValue("userInput")));
  EXPECT_EQ(std::get<std::string>(input.at(EncodableValue("reply"))), "ok");
}

// --- Backend ----------------------------------------------------------------

TEST(ToastBackend, ClassicOnlyWithAnIdentity) {
  EXPECT_EQ(SelectToastBackend(true, true), ToastBackend::kClassic);
  EXPECT_EQ(SelectToastBackend(true, false), ToastBackend::kNone);
  EXPECT_EQ(SelectToastBackend(false, true), ToastBackend::kNone);
  EXPECT_STREQ(ToastBackendName(ToastBackend::kClassic), "classic");
  EXPECT_STREQ(ToastBackendName(ToastBackend::kNone), "none");
}

}  // namespace test
}  // namespace flutter_wns_push
