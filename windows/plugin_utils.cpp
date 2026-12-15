#include "plugin_utils.h"

#include <cstdio>
#include <filesystem>
#include <sstream>
#include <system_error>

namespace flutter_wns_push {

std::string HResultToString(HRESULT hr) {
  char buffer[16];
  std::snprintf(buffer, sizeof(buffer), "0x%08X", static_cast<unsigned>(hr));
  return buffer;
}

bool IsAlreadyRegisteredResult(HRESULT hr) {
  return hr == HRESULT_FROM_WIN32(ERROR_ALREADY_REGISTERED);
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


std::string WideToUtf8(std::wstring_view text) {
  if (text.empty()) {
    return {};
  }
  const int size = ::WideCharToMultiByte(CP_UTF8, 0, text.data(),
                                         static_cast<int>(text.size()), nullptr,
                                         0, nullptr, nullptr);
  if (size <= 0) {
    return {};
  }
  std::string out(static_cast<size_t>(size), '\0');
  ::WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                        out.data(), size, nullptr, nullptr);
  return out;
}

std::wstring Utf8ToWide(std::string_view text) {
  if (text.empty()) {
    return {};
  }
  const int size =
      ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                            static_cast<int>(text.size()), nullptr, 0);
  if (size <= 0) {
    return {};
  }
  std::wstring out(static_cast<size_t>(size), L'\0');
  ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                        static_cast<int>(text.size()), out.data(), size);
  return out;
}

bool IsSupportedToastIconExtension(std::wstring_view path) {
  static constexpr const wchar_t* kExtensions[] = {L".png", L".ico", L".jpg",
                                                   L".bmp"};
  const std::wstring extension =
      std::filesystem::path(path).extension().wstring();
  for (const wchar_t* supported : kExtensions) {
    if (::CompareStringOrdinal(extension.c_str(), -1, supported, -1, TRUE) ==
        CSTR_EQUAL) {
      return true;
    }
  }
  return false;
}

std::string ValidateToastIdentity(const std::string& display_name,
                                  const std::string& icon_path_utf8,
                                  std::wstring* icon_path) {
  if (display_name.find_first_not_of(" \t\r\n") == std::string::npos) {
    return "displayName must not be empty";
  }
  if (icon_path_utf8.empty()) {
    return "iconPath must not be empty";
  }
  const std::wstring wide = Utf8ToWide(icon_path_utf8);
  if (wide.empty()) {
    return "iconPath is not valid UTF-8";
  }
  std::filesystem::path path(wide);
  if (!path.is_absolute()) {
    return "iconPath must be an absolute path: " + icon_path_utf8;
  }
  if (!IsSupportedToastIconExtension(wide)) {
    return "iconPath must be a .png, .ico, .jpg or .bmp file: " +
           icon_path_utf8;
  }
  std::error_code error;
  if (!std::filesystem::is_regular_file(path, error)) {
    return "iconPath is not an existing file: " + icon_path_utf8;
  }
  if (icon_path != nullptr) {
    *icon_path = path.lexically_normal().make_preferred().wstring();
  }
  return {};
}

std::string ValidateToastTag(const std::string* value, const char* name,
                             bool required, std::wstring* out) {
  if (value == nullptr) {
    return required ? std::string(name) + " is required" : std::string();
  }
  if (value->empty()) {
    return std::string(name) + " must not be empty";
  }
  const std::wstring wide = Utf8ToWide(*value);
  if (wide.empty()) {
    return std::string(name) + " is not valid UTF-8";
  }
  if (wide.size() > kMaxToastTagLength) {
    return std::string(name) + " must be at most " +
           std::to_string(kMaxToastTagLength) +
           " UTF-16 code units, got " + std::to_string(wide.size());
  }
  if (out != nullptr) {
    *out = wide;
  }
  return {};
}

flutter::EncodableValue PayloadToValue(const uint8_t* data, size_t size) {
  if (data == nullptr || size == 0) {
    return flutter::EncodableValue(std::vector<uint8_t>());
  }
  return flutter::EncodableValue(std::vector<uint8_t>(data, data + size));
}

flutter::EncodableMap MakeToastActivation(std::wstring_view arguments,
                                          const UserInput& user_input,
                                          const char* kind) {
  flutter::EncodableMap input;
  for (const auto& pair : user_input) {
    input[flutter::EncodableValue(WideToUtf8(pair.first))] =
        flutter::EncodableValue(WideToUtf8(pair.second));
  }
  flutter::EncodableMap map{
      {flutter::EncodableValue("arguments"),
       flutter::EncodableValue(WideToUtf8(arguments))},
      {flutter::EncodableValue("userInput"),
       flutter::EncodableValue(std::move(input))},
  };
  if (kind != nullptr) {
    map[flutter::EncodableValue("kind")] = flutter::EncodableValue(kind);
  }
  return map;
}

const char* ActivationKindName(ActivationKind kind) {
  switch (kind) {
    case ActivationKind::kLaunch:
      return "launch";
    case ActivationKind::kPush:
      return "push";
    case ActivationKind::kToast:
      return "toast";
  }
  return "unknown";
}

flutter::EncodableMap MakeActivation(const char* kind) {
  return flutter::EncodableMap{
      {flutter::EncodableValue("kind"), flutter::EncodableValue(kind)},
  };
}

flutter::EncodableMap MakePushActivation(const uint8_t* data, size_t size) {
  flutter::EncodableMap map = MakeActivation("push");
  map[flutter::EncodableValue("payload")] = PayloadToValue(data, size);
  return map;
}

bool IsPackagedResult(long result) {
  return result == ERROR_SUCCESS || result == ERROR_INSUFFICIENT_BUFFER;
}

const char* RuntimeModeName(bool packaged) {
  return packaged ? "packaged" : "bootstrapper";
}

bool IsToastActivationCommandLine(std::wstring_view command_line) {
  return command_line.find(L"----AppNotificationActivated:") !=
         std::wstring_view::npos;
}

bool CanReadActivatedEventArgs(bool toast_registered,
                               std::wstring_view command_line) {
  return toast_registered || !IsToastActivationCommandLine(command_line);
}

bool IsSameAppUserModelId(std::wstring_view at_registration,
                          std::wstring_view now) {
  if (at_registration.size() != now.size()) {
    return false;
  }
  if (at_registration.empty()) {
    return true;
  }
  return ::CompareStringOrdinal(at_registration.data(),
                                static_cast<int>(at_registration.size()),
                                now.data(), static_cast<int>(now.size()),
                                TRUE) == CSTR_EQUAL;
}

}  // namespace flutter_wns_push
