#include <gtest/gtest.h>

#include <string>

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

}  // namespace test
}  // namespace flutter_wns_push
