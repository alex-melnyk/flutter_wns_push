#include "toast_registry.h"

#include <cwctype>
#include <filesystem>
#include <iterator>

#include "plugin_utils.h"

namespace flutter_wns_push {

namespace {

constexpr wchar_t kAppIdPath[] = L"AppUserModelId\\";
constexpr wchar_t kClsidPath[] = L"CLSID\\";

std::wstring Trim(std::wstring_view text) {
  size_t begin = 0;
  size_t end = text.size();
  while (begin < end && iswspace(text[begin])) ++begin;
  while (end > begin && iswspace(text[end - 1])) --end;
  return std::wstring(text.substr(begin, end - begin));
}

bool EqualsNoCase(std::wstring_view a, std::wstring_view b) {
  if (a.size() != b.size()) return false;
  if (a.empty()) return true;
  return ::CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(),
                                static_cast<int>(b.size()),
                                TRUE) == CSTR_EQUAL;
}

std::wstring StripBraces(std::wstring_view clsid) {
  std::wstring text = Trim(clsid);
  if (text.size() >= 2 && text.front() == L'{' && text.back() == L'}') {
    text = text.substr(1, text.size() - 2);
  }
  return text;
}

bool HasSubkeys(HKEY root, const std::wstring& subkey) {
  HKEY key = nullptr;
  if (::RegOpenKeyExW(root, subkey.c_str(), 0, KEY_READ, &key) !=
      ERROR_SUCCESS) {
    return false;
  }
  DWORD count = 0;
  ::RegQueryInfoKeyW(key, nullptr, nullptr, nullptr, &count, nullptr, nullptr,
                     nullptr, nullptr, nullptr, nullptr, nullptr);
  ::RegCloseKey(key);
  return count > 0;
}

std::vector<std::wstring> ListSubkeys(HKEY root, const wchar_t* subkey) {
  std::vector<std::wstring> names;
  HKEY key = nullptr;
  if (::RegOpenKeyExW(root, subkey, 0, KEY_READ, &key) != ERROR_SUCCESS) {
    return names;
  }
  // Key names are at most 255 characters.
  wchar_t name[256];
  for (DWORD index = 0;; ++index) {
    DWORD length = static_cast<DWORD>(std::size(name));
    const LONG status = ::RegEnumKeyExW(key, index, name, &length, nullptr,
                                        nullptr, nullptr, nullptr);
    if (status == ERROR_NO_MORE_ITEMS) break;
    if (status == ERROR_SUCCESS) names.emplace_back(name, length);
  }
  ::RegCloseKey(key);
  return names;
}

std::string Win32ErrorText(const char* what, LONG status) {
  return std::string(what) + " failed: " +
         HResultToString(HRESULT_FROM_WIN32(static_cast<DWORD>(status)));
}

bool ContainsClsid(const std::vector<std::wstring>& list,
                   std::wstring_view clsid) {
  for (const auto& item : list) {
    if (IsSameClsid(item, clsid)) return true;
  }
  return false;
}

}  // namespace

LocalServerCommand ParseLocalServerCommand(std::wstring_view command) {
  const std::wstring text = Trim(command);
  LocalServerCommand result;
  if (text.empty()) return result;
  size_t rest = 0;
  if (text.front() == L'"') {
    const size_t close = text.find(L'"', 1);
    if (close == std::wstring::npos) {
      result.path = text.substr(1);
      return result;
    }
    result.path = text.substr(1, close - 1);
    rest = close + 1;
  } else {
    const size_t space = text.find_first_of(L" \t");
    result.path = text.substr(0, space);
    rest = space == std::wstring::npos ? text.size() : space;
  }
  result.arguments = Trim(std::wstring_view(text).substr(rest));
  return result;
}

bool IsSameExePath(std::wstring_view a, std::wstring_view b) {
  if (a.empty() || b.empty()) return false;
  const std::wstring left =
      std::filesystem::path(a).lexically_normal().make_preferred().wstring();
  const std::wstring right =
      std::filesystem::path(b).lexically_normal().make_preferred().wstring();
  return EqualsNoCase(left, right);
}

ActivatorCommandKind ClassifyActivatorCommand(std::wstring_view command,
                                              std::wstring_view exe_path) {
  const LocalServerCommand parsed = ParseLocalServerCommand(command);
  if (!IsSameExePath(parsed.path, exe_path)) {
    return ActivatorCommandKind::kOther;
  }
  if (EqualsNoCase(parsed.arguments, kToastActivatedArgument)) {
    return ActivatorCommandKind::kPlugin;
  }
  if (parsed.arguments == kLegacyToastActivatedArgument) {
    return ActivatorCommandKind::kLegacy;
  }
  return ActivatorCommandKind::kOther;
}

bool IsSameClsid(std::wstring_view a, std::wstring_view b) {
  const std::wstring left = StripBraces(a);
  const std::wstring right = StripBraces(b);
  return !left.empty() && EqualsNoCase(left, right);
}

bool IsSameAppId(std::wstring_view a, std::wstring_view b) {
  return EqualsNoCase(a, b);
}

std::wstring ReadRegistryString(HKEY root, const std::wstring& subkey,
                                const wchar_t* value_name) {
  DWORD size = 0;
  constexpr DWORD kFlags = RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND;
  if (::RegGetValueW(root, subkey.c_str(), value_name, kFlags, nullptr, nullptr,
                     &size) != ERROR_SUCCESS ||
      size < sizeof(wchar_t)) {
    return {};
  }
  std::wstring value(size / sizeof(wchar_t), L'\0');
  if (::RegGetValueW(root, subkey.c_str(), value_name, kFlags, nullptr,
                     value.data(), &size) != ERROR_SUCCESS) {
    return {};
  }
  value.resize(wcsnlen(value.c_str(), value.size()));
  return value;
}

std::wstring ReadDefaultToastAppId(HKEY classes, std::wstring_view exe_path) {
  if (exe_path.empty()) return {};
  return ReadRegistryString(classes,
                            kAppIdPath + ExePathToAppIdKeyName(exe_path),
                            L"NotificationGUID");
}

std::wstring ReadToastActivatorClsid(HKEY classes, const std::wstring& app_id) {
  if (app_id.empty()) return {};
  return ReadRegistryString(classes, kAppIdPath + app_id, L"CustomActivator");
}

std::wstring ReadLocalServerCommandOf(HKEY classes, const std::wstring& clsid) {
  if (clsid.empty()) return {};
  return ReadRegistryString(classes, kClsidPath + clsid + L"\\LocalServer32",
                            nullptr);
}

std::vector<ToastRegistration> FindStaleToastRegistrations(
    HKEY classes, std::wstring_view exe_path,
    const std::vector<std::wstring>& keep_app_ids,
    std::wstring_view served_clsid, bool include_orphans,
    bool legacy_orphans_only) {
  std::vector<ToastRegistration> stale;
  if (exe_path.empty()) return stale;

  // CLSIDs that stay: the served one and those named by AppUserModelId keys
  // that stay.
  std::vector<std::wstring> kept_clsids;
  if (!served_clsid.empty()) kept_clsids.emplace_back(served_clsid);
  // Every CLSID named by any AppUserModelId key.
  std::vector<std::wstring> named_clsids;

  for (const std::wstring& app_id : ListSubkeys(classes, L"AppUserModelId")) {
    const std::wstring clsid = ReadToastActivatorClsid(classes, app_id);
    if (clsid.empty()) continue;
    named_clsids.push_back(clsid);

    bool keep = IsSameClsid(clsid, served_clsid);
    for (const auto& kept : keep_app_ids) {
      if (!kept.empty() && EqualsNoCase(kept, app_id)) keep = true;
    }
    const ActivatorCommandKind kind = ClassifyActivatorCommand(
        ReadLocalServerCommandOf(classes, clsid), exe_path);
    if (keep || kind == ActivatorCommandKind::kOther) {
      kept_clsids.push_back(clsid);
      continue;
    }
    ToastRegistration registration;
    registration.app_id = app_id;
    registration.clsid = clsid;
    registration.legacy = kind == ActivatorCommandKind::kLegacy;
    registration.display_name =
        ReadRegistryString(classes, kAppIdPath + app_id, L"DisplayName");
    stale.push_back(std::move(registration));
  }

  for (auto& registration : stale) {
    registration.remove_clsid = !ContainsClsid(kept_clsids, registration.clsid);
  }

  if (include_orphans) {
    for (const std::wstring& clsid : ListSubkeys(classes, L"CLSID")) {
      if (ContainsClsid(named_clsids, clsid) ||
          IsSameClsid(clsid, served_clsid)) {
        continue;
      }
      const ActivatorCommandKind kind = ClassifyActivatorCommand(
          ReadLocalServerCommandOf(classes, clsid), exe_path);
      if (kind == ActivatorCommandKind::kOther ||
          (legacy_orphans_only && kind != ActivatorCommandKind::kLegacy)) {
        continue;
      }
      ToastRegistration registration;
      registration.clsid = clsid;
      registration.legacy = kind == ActivatorCommandKind::kLegacy;
      registration.remove_clsid = true;
      stale.push_back(std::move(registration));
    }
  }
  return stale;
}

void RemoveToastRegistration(HKEY classes, std::wstring_view exe_path,
                             ToastRegistration* registration) {
  LONG status = ERROR_SUCCESS;
  if (!registration->app_id.empty()) {
    const std::wstring app_key = kAppIdPath + registration->app_id;
    if (HasSubkeys(classes, app_key)) {
      registration->error =
          "kept: the AppUserModelId key has subkeys that a toast registration "
          "does not have";
      return;
    }
    status = ::RegDeleteKeyExW(classes, app_key.c_str(), 0, 0);
    if (status != ERROR_SUCCESS && status != ERROR_FILE_NOT_FOUND) {
      registration->error =
          Win32ErrorText("RegDeleteKeyEx(AppUserModelId)", status);
      return;
    }
  }

  // Checked again right before deleting. Empty: already gone (for example
  // removed with another registration that named the same CLSID).
  const std::wstring command =
      registration->remove_clsid
          ? ReadLocalServerCommandOf(classes, registration->clsid)
          : std::wstring();
  if (command.empty()) {
    // Nothing to delete.
  } else if (ClassifyActivatorCommand(command, exe_path) ==
             ActivatorCommandKind::kOther) {
    registration->error = "kept the CLSID: its LocalServer32 changed";
  } else {
    const std::wstring clsid_key = kClsidPath + registration->clsid;
    const std::wstring server_key = clsid_key + L"\\LocalServer32";
    if (HasSubkeys(classes, server_key)) {
      registration->error = "kept the CLSID: LocalServer32 has subkeys";
    } else {
      status = ::RegDeleteKeyExW(classes, server_key.c_str(), 0, 0);
      if (status != ERROR_SUCCESS && status != ERROR_FILE_NOT_FOUND) {
        registration->error =
            Win32ErrorText("RegDeleteKeyEx(LocalServer32)", status);
      } else if (HasSubkeys(classes, clsid_key)) {
        registration->error = "kept the CLSID key: it has other subkeys";
      } else {
        status = ::RegDeleteKeyExW(classes, clsid_key.c_str(), 0, 0);
        if (status != ERROR_SUCCESS && status != ERROR_FILE_NOT_FOUND) {
          registration->error = Win32ErrorText("RegDeleteKeyEx(CLSID)", status);
        }
      }
    }
  }
  // An orphan CLSID counts as removed only when its key is gone.
  registration->removed =
      !registration->app_id.empty() || registration->error.empty();
}

ToastClickSupport EvaluateToastClickSupport(const ToastClickInputs& in) {
  auto result = [](bool ready, const char* code, std::string reason) {
    return ToastClickSupport{ready, code, std::move(reason)};
  };
  if (in.elevated) {
    return result(false, "elevated",
                  "The process runs elevated (as administrator): Windows does "
                  "not deliver toast clicks to it");
  }
  if (!in.identity_registered) {
    std::string reason = "No toast identity is registered (toastBackend none)";
    if (!in.error.empty()) reason += ": " + in.error;
    return result(false, "notRegistered", reason);
  }
  if (in.served_clsid.empty()) {
    return result(false, "activatorMissing",
                  in.packaged
                      ? "The package manifest declares no ToastActivatorCLSID"
                      : "The toast activator CLSID is not known");
  }
  if (!in.activator_served) {
    std::string reason =
        "The toast activator is not registered in this process "
        "(CoRegisterClassObject failed)";
    if (!in.error.empty()) reason += ": " + in.error;
    return result(false, "activatorNotServed", reason);
  }
  if (in.packaged) {
    return result(true, "ok",
                  "Packaged app: toast clicks use the activator declared in "
                  "the package manifest");
  }
  const std::string at_load = WideToUtf8(in.app_id_at_load);
  const std::string now = WideToUtf8(in.app_id_now);
  if (!IsSameAppId(in.app_id_at_load, in.app_id_now)) {
    return result(false, "appUserModelIdChanged",
                  "The process AppUserModelID changed after the plugin "
                  "registered its toast identity (from '" +
                      at_load + "' to '" + now +
                      "', by SetCurrentProcessExplicitAppUserModelID). Local "
                      "toasts keep the start-up identity, but toasts that "
                      "Windows shows under the new ID (for example from a "
                      "push) have no activator of this process: clicks on "
                      "them start another instance or lose their arguments");
  }
  if (in.registry_clsid.empty()) {
    return result(false, "activatorMissing",
                  "No toast activator (CustomActivator) is registered for '" +
                      now + "'");
  }
  if (!IsSameClsid(in.registry_clsid, in.served_clsid)) {
    return result(false, "activatorMismatch",
                  "The toast activator registered for '" + now + "' (" +
                      WideToUtf8(in.registry_clsid) +
                      ") is not the one this process serves (" +
                      WideToUtf8(in.served_clsid) +
                      "): another program or library replaced it");
  }
  if (ClassifyActivatorCommand(in.local_server_command, in.exe_path) !=
      ActivatorCommandKind::kPlugin) {
    return result(false, "activatorPathMismatch",
                  "The toast activator " + WideToUtf8(in.registry_clsid) +
                      " starts another program (" +
                      WideToUtf8(in.local_server_command) +
                      "), so a click on a toast while the app is closed does "
                      "not start this exe");
  }
  return result(true, "ok",
                "Toast clicks reach this process (AppUserModelID '" + now +
                    "', activator " + WideToUtf8(in.served_clsid) + ")");
}

}  // namespace flutter_wns_push
