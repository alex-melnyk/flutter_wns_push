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

// --- Toast activation -------------------------------------------------------

constexpr wchar_t kToastClickCommandLine[] =
    LR"("C:\Program Files\App\app.exe" ----AppNotificationActivated:)";

TEST(IsToastActivationCommandLine, DetectsToastActivatorArgument) {
  EXPECT_TRUE(IsToastActivationCommandLine(kToastClickCommandLine));
  EXPECT_TRUE(IsToastActivationCommandLine(
      L"app.exe ----AppNotificationActivated:extra"));
}

TEST(IsToastActivationCommandLine, IgnoresOtherCommandLines) {
  EXPECT_FALSE(IsToastActivationCommandLine(L""));
  EXPECT_FALSE(IsToastActivationCommandLine(L"\"C:\\App\\app.exe\""));
  EXPECT_FALSE(IsToastActivationCommandLine(
      L"app.exe ----WindowsAppRuntimePushServer:-Payload:\"x\""));
  EXPECT_FALSE(IsToastActivationCommandLine(L"app.exe AppNotificationActivated"));
}

TEST(CanReadActivatedEventArgs, NormalLaunchIsAlwaysSafe) {
  EXPECT_TRUE(CanReadActivatedEventArgs(true, L"\"C:\\App\\app.exe\""));
  EXPECT_TRUE(CanReadActivatedEventArgs(false, L"\"C:\\App\\app.exe\""));
}

TEST(CanReadActivatedEventArgs, ToastClickNeedsRegistration) {
  EXPECT_TRUE(CanReadActivatedEventArgs(true, kToastClickCommandLine));
  EXPECT_FALSE(CanReadActivatedEventArgs(false, kToastClickCommandLine));
}

TEST(IsSameAppUserModelId, BothEmpty) {
  EXPECT_TRUE(IsSameAppUserModelId(L"", L""));
}

TEST(IsSameAppUserModelId, IgnoresCase) {
  EXPECT_TRUE(IsSameAppUserModelId(L"Vendor.App", L"vendor.app"));
}

TEST(IsSameAppUserModelId, DetectsChange) {
  EXPECT_FALSE(IsSameAppUserModelId(L"", L"Vendor.App"));
  EXPECT_FALSE(IsSameAppUserModelId(L"Vendor.App", L""));
  EXPECT_FALSE(IsSameAppUserModelId(L"Vendor.App", L"Vendor.App2"));
  EXPECT_FALSE(IsSameAppUserModelId(L"Vendor.App", L"Vendor.Apq"));
}

}  // namespace test
}  // namespace flutter_wns_push
