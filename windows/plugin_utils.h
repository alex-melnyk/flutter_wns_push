#ifndef FLUTTER_PLUGIN_FLUTTER_WNS_PUSH_PLUGIN_UTILS_H_
#define FLUTTER_PLUGIN_FLUTTER_WNS_PUSH_PLUGIN_UTILS_H_

#include <windows.h>
#include <objbase.h>

#include <flutter/encodable_value.h>

#include <string>

// Pure helpers of the plugin. They do not touch the Windows App SDK, so they
// can be unit tested without WNS.
namespace flutter_wns_push {

// Formats an HRESULT as "0x%08X".
std::string HResultToString(HRESULT hr);

// Returns the string stored under `key`, or nullptr when the key is missing or
// the value is not a string.
const std::string* GetString(const flutter::EncodableMap& map, const char* key);

// Accepts "xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx" with or without braces and
// with surrounding white space. Returns false for anything else.
bool ParseGuid(const std::string& text, GUID* guid);

// Escapes the five XML special characters.
std::string XmlEscape(const std::string& text);

// Toast XML for showToast: the "xml" argument as is, or a generic toast built
// from "title", "body" and "arguments" (all XML-escaped).
std::string BuildToastXml(const flutter::EncodableMap& args);

}  // namespace flutter_wns_push

#endif  // FLUTTER_PLUGIN_FLUTTER_WNS_PUSH_PLUGIN_UTILS_H_
