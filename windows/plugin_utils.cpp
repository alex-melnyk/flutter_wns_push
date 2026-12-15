#include "plugin_utils.h"

#include <bcrypt.h>
#include <shellapi.h>

#include <cctype>
#include <cstdio>
#include <cwchar>
#include <cwctype>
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

PushRegisterFailure ClassifyPushRegisterFailure(HRESULT hr) {
  return hr == REGDB_E_CLASSNOTREG ? PushRegisterFailure::kRuntimeMissing
                                   : PushRegisterFailure::kTransient;
}

std::string PushRuntimeMissingReason(HRESULT hr) {
  return "Windows App Runtime Singleton package missing (" +
         HResultToString(hr) + ")";
}

const char* ChannelFailureCode(HRESULT hr) {
  return ClassifyPushRegisterFailure(hr) == PushRegisterFailure::kRuntimeMissing
             ? "unsupported"
             : "channel_failed";
}

const char* BringToFrontResultName(BringToFrontResult result) {
  switch (result) {
    case BringToFrontResult::kNone:
      return "none";
    case BringToFrontResult::kBrought:
      return "brought";
    case BringToFrontResult::kRefused:
      return "refused";
    case BringToFrontResult::kDisabled:
      return "disabled";
    case BringToFrontResult::kColdStart:
      return "coldStart";
    case BringToFrontResult::kNoWindow:
      return "noWindow";
    case BringToFrontResult::kNotShown:
      return "notShown";
    case BringToFrontResult::kSkipped:
      return "skipped";
  }
  return "none";
}

BringToFrontResult DecideBringToFront(bool enabled, bool cold_start_pending,
                                      bool has_window, bool background) {
  if (background) return BringToFrontResult::kSkipped;
  if (!enabled) return BringToFrontResult::kDisabled;
  if (cold_start_pending) return BringToFrontResult::kColdStart;
  if (!has_window) return BringToFrontResult::kNoWindow;
  return BringToFrontResult::kBrought;
}

BringToFrontResult BringToFrontOutcome(bool exists, bool shown,
                                       bool is_foreground) {
  if (!exists) return BringToFrontResult::kNoWindow;
  if (!shown) return BringToFrontResult::kNotShown;
  return is_foreground ? BringToFrontResult::kBrought
                       : BringToFrontResult::kRefused;
}

unsigned WaitSleepMs(uint64_t now_ms, uint64_t deadline_ms, unsigned poll_ms) {
  if (now_ms >= deadline_ms) return 0;
  const uint64_t left = deadline_ms - now_ms;
  return left < poll_ms ? static_cast<unsigned>(left) : poll_ms;
}

bool ShouldRetryPushRegister(int64_t now_ms, int64_t last_attempt_ms,
                             int64_t interval_ms) {
  return last_attempt_ms < 0 || now_ms - last_attempt_ms >= interval_ms;
}

int WindowShowCommand(bool iconic, bool visible) {
  if (iconic) return SW_RESTORE;
  if (!visible) return SW_SHOW;
  return -1;
}

int WindowShowInactiveCommand(bool iconic, bool visible) {
  return iconic || !visible ? SW_SHOWNOACTIVATE : -1;
}

bool StripBackgroundMarker(std::wstring* arguments) {
  const std::wstring_view prefix(kBackgroundArgumentsPrefix);
  if (arguments == nullptr ||
      std::wstring_view(*arguments).substr(0, prefix.size()) != prefix) {
    return false;
  }
  arguments->erase(0, prefix.size());
  return true;
}

const char* ToastSettingName(int setting) {
  switch (setting) {
    case 0:
      return "enabled";
    case 1:
      return "disabledForApplication";
    case 2:
      return "disabledForUser";
    case 3:
      return "disabledByGroupPolicy";
    case 4:
      return "disabledByManifest";
  }
  return "unknown";
}

bool IsToastSettingNotFound(HRESULT hr) {
  return hr == HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
}

const char* DefaultToastSettingName(std::optional<unsigned long> no_toast_policy,
                                    std::optional<unsigned long> toast_enabled) {
  if (no_toast_policy && *no_toast_policy == 1) return "disabledByGroupPolicy";
  if (toast_enabled && *toast_enabled == 0) return "disabledForUser";
  return "enabled";
}

const char* UserNotificationStateName(int state) {
  switch (state) {
    case 1:  // QUNS_NOT_PRESENT
    case 2:  // QUNS_BUSY
      return "busy";
    case 3:  // QUNS_RUNNING_D3D_FULL_SCREEN
    case 7:  // QUNS_APP
      return "fullScreen";
    case 4:  // QUNS_PRESENTATION_MODE
      return "presentation";
    case 5:  // QUNS_ACCEPTS_NOTIFICATIONS
      return "none";
    case 6:  // QUNS_QUIET_TIME
      return "quietTime";
  }
  return "unknown";
}

const char* WindowStateName(bool exists, bool visible, bool iconic) {
  if (!exists) return "none";
  if (iconic) return "minimized";
  return visible ? "shown" : "hidden";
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
      case '\t':
      case '\n':
      case '\r':
        out += c;
        break;
      default:
        // Other control characters are not allowed in XML 1.0: drop them,
        // so that the toast XML still loads.
        if (static_cast<unsigned char>(c) >= 0x20) {
          out += c;
        }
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

namespace {

// Case-insensitive ordinal comparison.
bool EqualsIgnoreCase(std::wstring_view a, std::wstring_view b) {
  return ::CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(),
                                static_cast<int>(b.size()),
                                TRUE) == CSTR_EQUAL;
}

bool StartsWithIgnoreCase(std::wstring_view text, std::wstring_view prefix) {
  return text.size() >= prefix.size() &&
         EqualsIgnoreCase(text.substr(0, prefix.size()), prefix);
}

std::vector<std::wstring> SplitCommandLine(std::wstring_view command_line) {
  std::vector<std::wstring> args;
  if (command_line.find_first_not_of(L" \t") == std::wstring_view::npos) {
    return args;
  }
  const std::wstring copy(command_line);
  int argc = 0;
  LPWSTR* argv = ::CommandLineToArgvW(copy.c_str(), &argc);
  if (argv == nullptr) {
    return args;
  }
  for (int i = 0; i < argc; ++i) {
    args.emplace_back(argv[i]);
  }
  ::LocalFree(argv);
  return args;
}

std::wstring ToUpperInvariant(std::wstring_view text) {
  if (text.empty()) {
    return {};
  }
  std::wstring out(text.size(), L'\0');
  const int size = ::LCMapStringEx(
      LOCALE_NAME_INVARIANT, LCMAP_UPPERCASE, text.data(),
      static_cast<int>(text.size()), out.data(), static_cast<int>(out.size()),
      nullptr, nullptr, 0);
  if (size <= 0) {
    return std::wstring(text);
  }
  out.resize(static_cast<size_t>(size));
  return out;
}

bool Sha1(const uint8_t* data, size_t size, uint8_t digest[20]) {
  BCRYPT_ALG_HANDLE algorithm = nullptr;
  if (!BCRYPT_SUCCESS(::BCryptOpenAlgorithmProvider(
          &algorithm, BCRYPT_SHA1_ALGORITHM, nullptr, 0))) {
    return false;
  }
  BCRYPT_HASH_HANDLE hash = nullptr;
  bool ok = BCRYPT_SUCCESS(
      ::BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0));
  if (ok) {
    ok = BCRYPT_SUCCESS(::BCryptHashData(
             hash, const_cast<PUCHAR>(data), static_cast<ULONG>(size), 0)) &&
         BCRYPT_SUCCESS(::BCryptFinishHash(hash, digest, 20, 0));
    ::BCryptDestroyHash(hash);
  }
  ::BCryptCloseAlgorithmProvider(algorithm, 0);
  return ok;
}

// Namespace of the plugin's toast activator CLSIDs (a fixed random UUID).
constexpr GUID kToastActivatorNamespace = {
    0x6f1b8c2e, 0x4a57, 0x4d0b, {0x9e, 0x3c, 0x2b, 0x7a, 0x5d, 0x19, 0xc8, 0x40}};

constexpr wchar_t kAppNotificationActivatedArgument[] =
    L"----AppNotificationActivated:";
constexpr wchar_t kPushServerArgument[] = L"----WindowsAppRuntimePushServer:";

}  // namespace

bool IsToastActivationCommandLine(std::wstring_view command_line) {
  const std::vector<std::wstring> args = SplitCommandLine(command_line);
  bool embedding = false;
  bool push_server = false;
  // args[0] is the exe.
  for (size_t i = 1; i < args.size(); ++i) {
    const std::wstring& arg = args[i];
    if (EqualsIgnoreCase(arg, kToastActivatedArgument) ||
        StartsWithIgnoreCase(arg, kAppNotificationActivatedArgument)) {
      return true;
    }
    if (StartsWithIgnoreCase(arg, kPushServerArgument)) {
      push_server = true;
    }
    if (EqualsIgnoreCase(arg, L"-Embedding") ||
        EqualsIgnoreCase(arg, L"/Embedding")) {
      embedding = true;
    }
  }
  return embedding && !push_server;
}

bool CanReadActivatedEventArgs(std::wstring_view command_line) {
  return !IsToastActivationCommandLine(command_line);
}

std::wstring MakeToastActivatorCommand(std::wstring_view exe_path) {
  std::wstring command = L"\"";
  command += exe_path;
  command += L"\" ";
  command += kToastActivatedArgument;
  return command;
}

std::wstring ExePathToAppIdKeyName(std::wstring_view exe_path) {
  std::wstring key(exe_path);
  // As the Windows App SDK (1.8) builds it: the path in lower case
  // (towlower), backslashes as dots. Registry key names ignore case anyway.
  for (wchar_t& c : key) {
    c = c == L'\\' ? L'.' : static_cast<wchar_t>(std::towlower(c));
  }
  return key;
}

std::wstring DefaultToastDisplayName(std::wstring_view exe_path) {
  const size_t slash = exe_path.find_last_of(L"\\/");
  std::wstring name(slash == std::wstring_view::npos
                        ? exe_path
                        : exe_path.substr(slash + 1));
  const size_t dot = name.find(L'.');
  if (dot != std::wstring::npos) {
    name.erase(dot);
  }
  if (!name.empty()) {
    name[0] = ToUpperInvariant(name.substr(0, 1))[0];
  }
  return name;
}

GUID MakeNameBasedUuid(const GUID& name_space, std::string_view name) {
  // The namespace in network byte order, then the name.
  std::vector<uint8_t> input;
  input.reserve(16 + name.size());
  const uint32_t d1 = name_space.Data1;
  input.push_back(static_cast<uint8_t>(d1 >> 24));
  input.push_back(static_cast<uint8_t>(d1 >> 16));
  input.push_back(static_cast<uint8_t>(d1 >> 8));
  input.push_back(static_cast<uint8_t>(d1));
  input.push_back(static_cast<uint8_t>(name_space.Data2 >> 8));
  input.push_back(static_cast<uint8_t>(name_space.Data2));
  input.push_back(static_cast<uint8_t>(name_space.Data3 >> 8));
  input.push_back(static_cast<uint8_t>(name_space.Data3));
  input.insert(input.end(), name_space.Data4, name_space.Data4 + 8);
  input.insert(input.end(), name.begin(), name.end());

  uint8_t digest[20] = {};
  Sha1(input.data(), input.size(), digest);
  digest[6] = static_cast<uint8_t>((digest[6] & 0x0F) | 0x50);  // version 5
  digest[8] = static_cast<uint8_t>((digest[8] & 0x3F) | 0x80);  // RFC 4122

  GUID guid{};
  guid.Data1 = (static_cast<uint32_t>(digest[0]) << 24) |
               (static_cast<uint32_t>(digest[1]) << 16) |
               (static_cast<uint32_t>(digest[2]) << 8) | digest[3];
  guid.Data2 = static_cast<uint16_t>((digest[4] << 8) | digest[5]);
  guid.Data3 = static_cast<uint16_t>((digest[6] << 8) | digest[7]);
  for (int i = 0; i < 8; ++i) {
    guid.Data4[i] = digest[8 + i];
  }
  return guid;
}

GUID ToastActivatorClsid(std::wstring_view app_user_model_id) {
  return MakeNameBasedUuid(kToastActivatorNamespace,
                           WideToUtf8(ToUpperInvariant(app_user_model_id)));
}

std::wstring GuidToString(const GUID& guid) {
  wchar_t buffer[40] = {};
  std::swprintf(buffer, 40,
                L"{%08lX-%04hX-%04hX-%02hhX%02hhX-%02hhX%02hhX%02hhX%02hhX%02hhX%02hhX}",
                guid.Data1, guid.Data2, guid.Data3, guid.Data4[0],
                guid.Data4[1], guid.Data4[2], guid.Data4[3], guid.Data4[4],
                guid.Data4[5], guid.Data4[6], guid.Data4[7]);
  return buffer;
}

std::vector<ToastRegistryWrite> PlanToastRegistryWrites(
    const ToastRegistryState& current, const ToastRegistryTarget& target) {
  std::vector<ToastRegistryWrite> writes;

  const bool has_name = current.display_name.has_value() &&
                        !current.display_name->empty();
  if (!target.display_name.empty() &&
      (target.replace_identity ? (!has_name ||
                                  *current.display_name != target.display_name)
                               : !has_name)) {
    writes.push_back({ToastRegistryValue::kDisplayName, target.display_name});
  }

  const bool has_icon = current.icon_uri.has_value() &&
                        !current.icon_uri->empty() && current.icon_exists;
  if (!target.icon_uri.empty() &&
      (target.replace_identity
           ? (!has_icon || *current.icon_uri != target.icon_uri)
           : !has_icon)) {
    writes.push_back({ToastRegistryValue::kIconUri, target.icon_uri});
  }

  if (!target.custom_activator.empty() &&
      (!current.custom_activator.has_value() ||
       !EqualsIgnoreCase(*current.custom_activator, target.custom_activator))) {
    writes.push_back(
        {ToastRegistryValue::kCustomActivator, target.custom_activator});
  }

  if (!target.local_server.empty() &&
      (!current.local_server.has_value() ||
       !EqualsIgnoreCase(*current.local_server, target.local_server))) {
    writes.push_back({ToastRegistryValue::kLocalServer, target.local_server});
  }
  return writes;
}

std::wstring FindToastActivatorClsid(std::string_view manifest_xml) {
  static constexpr std::string_view kAttribute = "ToastActivatorCLSID";
  size_t pos = manifest_xml.find(kAttribute);
  while (pos != std::string_view::npos) {
    size_t i = pos + kAttribute.size();
    while (i < manifest_xml.size() && std::isspace(
                                          static_cast<unsigned char>(manifest_xml[i]))) {
      ++i;
    }
    if (i < manifest_xml.size() && manifest_xml[i] == '=') {
      ++i;
      while (i < manifest_xml.size() &&
             std::isspace(static_cast<unsigned char>(manifest_xml[i]))) {
        ++i;
      }
      if (i < manifest_xml.size() &&
          (manifest_xml[i] == '"' || manifest_xml[i] == '\'')) {
        const char quote = manifest_xml[i];
        const size_t end = manifest_xml.find(quote, i + 1);
        if (end != std::string_view::npos) {
          GUID guid{};
          if (ParseGuid(std::string(manifest_xml.substr(i + 1, end - i - 1)),
                        &guid)) {
            return GuidToString(guid);
          }
          return {};
        }
      }
    }
    pos = manifest_xml.find(kAttribute, pos + kAttribute.size());
  }
  return {};
}

UserInput UserInputFromActivation(const NOTIFICATION_USER_INPUT_DATA* data,
                                  unsigned long count) {
  UserInput input;
  if (data == nullptr) {
    return input;
  }
  for (unsigned long i = 0; i < count; ++i) {
    if (data[i].Key == nullptr) {
      continue;
    }
    input.emplace_back(data[i].Key,
                       data[i].Value ? std::wstring(data[i].Value)
                                     : std::wstring());
  }
  return input;
}

const char* ToastBackendName(ToastBackend backend) {
  switch (backend) {
    case ToastBackend::kClassic:
      return "classic";
    case ToastBackend::kNone:
      return "none";
  }
  return "none";
}

ToastBackend SelectToastBackend(bool has_app_user_model_id,
                                bool identity_registered) {
  return has_app_user_model_id && identity_registered ? ToastBackend::kClassic
                                                      : ToastBackend::kNone;
}

}  // namespace flutter_wns_push
