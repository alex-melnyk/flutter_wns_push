#include "plugin_utils.h"

#include <cstdio>
#include <sstream>

namespace flutter_wns_push {

std::string HResultToString(HRESULT hr) {
  char buffer[16];
  std::snprintf(buffer, sizeof(buffer), "0x%08X", static_cast<unsigned>(hr));
  return buffer;
}

const std::string* GetString(const flutter::EncodableMap& map,
                             const char* key) {
  auto it = map.find(flutter::EncodableValue(key));
  if (it == map.end()) {
    return nullptr;
  }
  return std::get_if<std::string>(&it->second);
}

bool ParseGuid(const std::string& text, GUID* guid) {
  std::wstring wide;
  if (!text.empty()) {
    const int length = ::MultiByteToWideChar(
        CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (length <= 0) {
      return false;
    }
    wide.resize(static_cast<size_t>(length));
    ::MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                          &wide[0], length);
  }
  while (!wide.empty() && iswspace(wide.back())) wide.pop_back();
  while (!wide.empty() && iswspace(wide.front())) wide.erase(wide.begin());
  if (!wide.empty() && wide.front() != L'{') {
    wide = L"{" + wide + L"}";
  }
  return SUCCEEDED(::CLSIDFromString(wide.c_str(), guid));
}

std::string XmlEscape(const std::string& text) {
  std::string out;
  out.reserve(text.size());
  for (char c : text) {
    switch (c) {
      case '&': out += "&amp;"; break;
      case '<': out += "&lt;"; break;
      case '>': out += "&gt;"; break;
      case '"': out += "&quot;"; break;
      case '\'': out += "&apos;"; break;
      default: out += c;
    }
  }
  return out;
}

std::string BuildToastXml(const flutter::EncodableMap& args) {
  if (const std::string* raw_xml = GetString(args, "xml")) {
    return *raw_xml;
  }
  const std::string* title = GetString(args, "title");
  const std::string* body = GetString(args, "body");
  const std::string* arguments = GetString(args, "arguments");
  std::ostringstream out;
  out << "<toast launch=\"" << XmlEscape(arguments ? *arguments : "")
      << "\"><visual><binding template=\"ToastGeneric\">"
      << "<text>" << XmlEscape(title ? *title : "") << "</text>"
      << "<text>" << XmlEscape(body ? *body : "") << "</text>"
      << "</binding></visual></toast>";
  return out.str();
}

}  // namespace flutter_wns_push
