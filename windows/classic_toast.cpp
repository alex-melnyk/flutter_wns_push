#include "classic_toast.h"

#include <appmodel.h>
#include <shlobj_core.h>
#include <shobjidl_core.h>
#include <wincodec.h>

#include <winrt/base.h>

#include <fstream>
#include <iterator>
#include <sstream>
#include <vector>

namespace flutter_wns_push {

namespace {

constexpr wchar_t kAppIdRoot[] = L"Software\\Classes\\AppUserModelId\\";
constexpr wchar_t kClsidRoot[] = L"Software\\Classes\\CLSID\\";

std::optional<std::wstring> ReadString(const std::wstring& subkey,
                                       const wchar_t* name) {
  DWORD bytes = 0;
  constexpr DWORD kFlags =
      RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND;
  if (::RegGetValueW(HKEY_CURRENT_USER, subkey.c_str(), name, kFlags, nullptr,
                     nullptr, &bytes) != ERROR_SUCCESS) {
    return std::nullopt;
  }
  std::wstring value(bytes / sizeof(wchar_t) + 1, L'\0');
  bytes = static_cast<DWORD>(value.size() * sizeof(wchar_t));
  if (::RegGetValueW(HKEY_CURRENT_USER, subkey.c_str(), name, kFlags, nullptr,
                     value.data(), &bytes) != ERROR_SUCCESS) {
    return std::nullopt;
  }
  value.resize(wcsnlen(value.c_str(), value.size()));
  return value;
}

LSTATUS WriteString(const std::wstring& subkey, const wchar_t* name,
                    DWORD type, const std::wstring& value) {
  return ::RegSetKeyValueW(
      HKEY_CURRENT_USER, subkey.c_str(), name, type, value.c_str(),
      static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
}

bool FileExists(const std::wstring& path) {
  if (path.empty()) {
    return false;
  }
  wchar_t expanded[MAX_PATH * 4] = {};
  const DWORD size = ::ExpandEnvironmentStringsW(
      path.c_str(), expanded, static_cast<DWORD>(std::size(expanded)));
  const std::wstring resolved =
      size > 0 && size <= std::size(expanded) ? std::wstring(expanded) : path;
  const DWORD attributes = ::GetFileAttributesW(resolved.c_str());
  return attributes != INVALID_FILE_ATTRIBUTES &&
         (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

std::wstring SafeFileName(const std::wstring& text) {
  std::wstring out;
  for (wchar_t c : text) {
    const bool ok = (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') ||
                    (c >= L'0' && c <= L'9') || c == L'.' || c == L'-' ||
                    c == L'_';
    out += ok ? c : L'_';
  }
  return out.empty() ? L"app" : out;
}

bool WriteIconPng(HICON icon, const std::wstring& path) {
  winrt::com_ptr<IWICImagingFactory> factory;
  if (FAILED(::CoCreateInstance(CLSID_WICImagingFactory, nullptr,
                                CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(factory.put())))) {
    return false;
  }
  winrt::com_ptr<IWICBitmap> bitmap;
  if (FAILED(factory->CreateBitmapFromHICON(icon, bitmap.put()))) {
    return false;
  }
  UINT width = 0;
  UINT height = 0;
  bitmap->GetSize(&width, &height);

  winrt::com_ptr<IWICStream> stream;
  winrt::com_ptr<IWICBitmapEncoder> encoder;
  winrt::com_ptr<IWICBitmapFrameEncode> frame;
  WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
  return SUCCEEDED(factory->CreateStream(stream.put())) &&
         SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
         SUCCEEDED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr,
                                          encoder.put())) &&
         SUCCEEDED(encoder->Initialize(stream.get(), WICBitmapEncoderNoCache)) &&
         SUCCEEDED(encoder->CreateNewFrame(frame.put(), nullptr)) &&
         SUCCEEDED(frame->Initialize(nullptr)) &&
         SUCCEEDED(frame->SetSize(width, height)) &&
         SUCCEEDED(frame->SetPixelFormat(&format)) &&
         SUCCEEDED(frame->WriteSource(bitmap.get(), nullptr)) &&
         SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit());
}

// --- COM activator ----------------------------------------------------------

struct ActivationCallback
    : winrt::implements<ActivationCallback, INotificationActivationCallback> {
  explicit ActivationCallback(
      std::shared_ptr<ToastActivator::Callback> callback)
      : callback_(std::move(callback)) {}

  HRESULT __stdcall Activate(LPCWSTR /*app_user_model_id*/,
                             LPCWSTR invoked_args,
                             const NOTIFICATION_USER_INPUT_DATA* data,
                             ULONG count) noexcept override {
    try {
      (*callback_)(invoked_args ? std::wstring(invoked_args) : std::wstring(),
                   UserInputFromActivation(data, count));
    } catch (...) {
      // Never let an exception cross the COM boundary.
    }
    return S_OK;
  }

 private:
  std::shared_ptr<ToastActivator::Callback> callback_;
};

struct ActivationCallbackFactory
    : winrt::implements<ActivationCallbackFactory, IClassFactory> {
  explicit ActivationCallbackFactory(
      std::shared_ptr<ToastActivator::Callback> callback)
      : callback_(std::move(callback)) {}

  HRESULT __stdcall CreateInstance(IUnknown* outer, REFIID iid,
                                   void** result) noexcept override {
    if (result == nullptr) {
      return E_POINTER;
    }
    *result = nullptr;
    if (outer != nullptr) {
      return CLASS_E_NOAGGREGATION;
    }
    try {
      return winrt::make<ActivationCallback>(callback_)
          .as<IUnknown>()
          ->QueryInterface(iid, result);
    } catch (...) {
      return winrt::to_hresult();
    }
  }

  HRESULT __stdcall LockServer(BOOL) noexcept override { return S_OK; }

 private:
  std::shared_ptr<ToastActivator::Callback> callback_;
};

}  // namespace

std::wstring CurrentExePath() {
  std::wstring path(MAX_PATH, L'\0');
  for (;;) {
    const DWORD size = ::GetModuleFileNameW(
        nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (size == 0) {
      return {};
    }
    if (size < path.size()) {
      path.resize(size);
      return path;
    }
    path.resize(path.size() * 2);
  }
}

std::wstring ProcessExplicitAppUserModelId() {
  PWSTR id = nullptr;
  if (FAILED(::GetCurrentProcessExplicitAppUserModelID(&id)) || !id) {
    return {};
  }
  std::wstring result(id);
  ::CoTaskMemFree(id);
  return result;
}

std::wstring PackagedAppUserModelId() {
  UINT32 length = 0;
  if (::GetCurrentApplicationUserModelId(&length, nullptr) !=
          ERROR_INSUFFICIENT_BUFFER ||
      length == 0) {
    return {};
  }
  std::wstring id(length, L'\0');
  if (::GetCurrentApplicationUserModelId(&length, id.data()) !=
      ERROR_SUCCESS) {
    return {};
  }
  id.resize(wcsnlen(id.c_str(), id.size()));
  return id;
}

std::wstring ResolveUnpackagedAppUserModelId(const std::wstring& exe_path,
                                             std::string* error) {
  std::wstring id = ProcessExplicitAppUserModelId();
  if (!id.empty()) {
    return id;
  }
  if (exe_path.empty()) {
    if (error) *error = "the exe path is not known";
    return {};
  }
  const std::wstring subkey =
      std::wstring(kAppIdRoot) + ExePathToAppIdKeyName(exe_path);
  if (auto stored = ReadString(subkey, L"NotificationGUID")) {
    GUID guid{};
    if (ParseGuid(WideToUtf8(*stored), &guid)) {
      return *stored;
    }
  }
  GUID guid{};
  if (FAILED(::CoCreateGuid(&guid))) {
    if (error) *error = "CoCreateGuid failed";
    return {};
  }
  id = GuidToString(guid);
  const LSTATUS status = WriteString(subkey, L"NotificationGUID", REG_SZ, id);
  if (status != ERROR_SUCCESS) {
    if (error) {
      *error = "writing NotificationGUID failed: " +
               HResultToString(HRESULT_FROM_WIN32(status));
    }
    return {};
  }
  return id;
}

ToastRegistryState ReadToastRegistry(const std::wstring& app_user_model_id,
                                     const std::wstring& clsid) {
  ToastRegistryState state;
  const std::wstring app_key = std::wstring(kAppIdRoot) + app_user_model_id;
  state.display_name = ReadString(app_key, L"DisplayName");
  state.icon_uri = ReadString(app_key, L"IconUri");
  state.icon_exists = state.icon_uri && FileExists(*state.icon_uri);
  state.custom_activator = ReadString(app_key, L"CustomActivator");
  state.local_server =
      ReadString(std::wstring(kClsidRoot) + clsid + L"\\LocalServer32", nullptr);
  return state;
}

std::string WriteToastRegistry(const std::wstring& app_user_model_id,
                               const std::wstring& clsid,
                               const std::vector<ToastRegistryWrite>& writes) {
  const std::wstring app_key = std::wstring(kAppIdRoot) + app_user_model_id;
  const std::wstring server_key =
      std::wstring(kClsidRoot) + clsid + L"\\LocalServer32";
  for (const auto& write : writes) {
    LSTATUS status = ERROR_SUCCESS;
    const char* name = "";
    switch (write.value) {
      case ToastRegistryValue::kDisplayName:
        name = "DisplayName";
        status = WriteString(app_key, L"DisplayName", REG_EXPAND_SZ, write.data);
        break;
      case ToastRegistryValue::kIconUri:
        name = "IconUri";
        status = WriteString(app_key, L"IconUri", REG_EXPAND_SZ, write.data);
        break;
      case ToastRegistryValue::kCustomActivator:
        name = "CustomActivator";
        status = WriteString(app_key, L"CustomActivator", REG_SZ, write.data);
        break;
      case ToastRegistryValue::kLocalServer:
        name = "LocalServer32";
        status = WriteString(server_key, nullptr, REG_SZ, write.data);
        break;
    }
    if (status != ERROR_SUCCESS) {
      return std::string("writing ") + name + " failed: " +
             HResultToString(HRESULT_FROM_WIN32(status));
    }
  }
  return {};
}

std::wstring EnsureDefaultToastIcon(const std::wstring& exe_path,
                                    const std::wstring& app_user_model_id) {
  PWSTR local_app_data = nullptr;
  if (FAILED(::SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_CREATE,
                                    nullptr, &local_app_data))) {
    return {};
  }
  std::wstring folder = std::wstring(local_app_data) + L"\\flutter_wns_push";
  ::CoTaskMemFree(local_app_data);
  ::CreateDirectoryW(folder.c_str(), nullptr);
  const std::wstring path =
      folder + L"\\" + SafeFileName(app_user_model_id) + L".png";
  if (FileExists(path)) {
    return path;
  }

  HICON icon = nullptr;
  if (::SHDefExtractIconW(exe_path.c_str(), 0, 0, &icon, nullptr,
                          MAKELONG(256, 16)) != S_OK ||
      icon == nullptr) {
    return {};
  }
  const std::wstring temp = path + L".tmp";
  const bool written = WriteIconPng(icon, temp);
  ::DestroyIcon(icon);
  if (!written ||
      !::MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
    ::DeleteFileW(temp.c_str());
    return {};
  }
  return path;
}

std::wstring PackagedToastActivatorClsid() {
  UINT32 length = 0;
  if (::GetCurrentPackagePath(&length, nullptr) != ERROR_INSUFFICIENT_BUFFER ||
      length == 0) {
    return {};
  }
  std::wstring folder(length, L'\0');
  if (::GetCurrentPackagePath(&length, folder.data()) != ERROR_SUCCESS) {
    return {};
  }
  folder.resize(wcsnlen(folder.c_str(), folder.size()));
  std::ifstream file(folder + L"\\AppxManifest.xml", std::ios::binary);
  if (!file) {
    return {};
  }
  const std::string manifest((std::istreambuf_iterator<char>(file)),
                             std::istreambuf_iterator<char>());
  return FindToastActivatorClsid(manifest);
}

ToastActivator::~ToastActivator() { Revoke(); }

HRESULT ToastActivator::Register(const GUID& clsid, Callback callback) {
  Revoke();
  try {
    auto shared = std::make_shared<Callback>(std::move(callback));
    auto factory = winrt::make<ActivationCallbackFactory>(shared);
    // REGCLS_AGILE: COM calls the object on its own threads, so a click does
    // not depend on the platform thread pumping COM messages.
    return ::CoRegisterClassObject(clsid, factory.as<IUnknown>().get(),
                                   CLSCTX_LOCAL_SERVER,
                                   REGCLS_MULTIPLEUSE | REGCLS_AGILE, &cookie_);
  } catch (...) {
    cookie_ = 0;
    return winrt::to_hresult();
  }
}

void ToastActivator::Revoke() {
  if (cookie_ != 0) {
    ::CoRevokeClassObject(cookie_);
    cookie_ = 0;
  }
}

}  // namespace flutter_wns_push
