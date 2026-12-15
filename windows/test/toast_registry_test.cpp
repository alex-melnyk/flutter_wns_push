#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "plugin_utils.h"
#include "toast_registry.h"

namespace flutter_wns_push {
namespace test {

namespace {

const std::wstring kExe = L"C:\\Program Files\\My App\\my_app.exe";
const std::wstring kOtherExe = L"C:\\Program Files\\Other\\other.exe";
const std::wstring kServed = L"{11111111-1111-1111-1111-111111111111}";
const std::wstring kOld = L"{22222222-2222-2222-2222-222222222222}";
const std::wstring kOther = L"{33333333-3333-3333-3333-333333333333}";
const std::wstring kLegacy = L"{77777777-7777-7777-7777-777777777777}";

std::wstring LegacyCommand(const std::wstring& exe) {
  return L"\"" + exe + L"\" " + kLegacyToastActivatedArgument;
}

// A scratch key under HKCU that stands for HKCU\Software\Classes.
class ScratchClasses : public ::testing::Test {
 protected:
  void SetUp() override {
    path_ = L"Software\\flutter_wns_push_test\\" +
            std::to_wstring(::GetCurrentProcessId()) + L"_" +
            std::to_wstring(::GetTickCount64());
    ASSERT_EQ(::RegCreateKeyExW(HKEY_CURRENT_USER, path_.c_str(), 0, nullptr,
                                0, KEY_ALL_ACCESS, nullptr, &key_, nullptr),
              ERROR_SUCCESS);
  }

  void TearDown() override {
    if (key_) ::RegCloseKey(key_);
    ::RegDeleteTreeW(HKEY_CURRENT_USER, path_.c_str());
    ::RegDeleteKeyW(HKEY_CURRENT_USER, L"Software\\flutter_wns_push_test");
  }

  void SetString(const std::wstring& subkey, const wchar_t* name,
                 const std::wstring& value) {
    HKEY key = nullptr;
    ASSERT_EQ(::RegCreateKeyExW(key_, subkey.c_str(), 0, nullptr, 0,
                                KEY_ALL_ACCESS, nullptr, &key, nullptr),
              ERROR_SUCCESS);
    ::RegSetValueExW(key, name, 0, REG_SZ,
                     reinterpret_cast<const BYTE*>(value.c_str()),
                     static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
    ::RegCloseKey(key);
  }

  void AddActivator(const std::wstring& clsid, const std::wstring& command) {
    SetString(L"CLSID\\" + clsid + L"\\LocalServer32", nullptr, command);
  }

  // One toast identity: the AppUserModelId key and its activator.
  void AddRegistration(const std::wstring& app_id, const std::wstring& clsid,
                       const std::wstring& command) {
    SetString(L"AppUserModelId\\" + app_id, L"DisplayName", app_id + L" name");
    SetString(L"AppUserModelId\\" + app_id, L"CustomActivator", clsid);
    AddActivator(clsid, command);
  }

  bool Exists(const std::wstring& subkey) {
    HKEY key = nullptr;
    if (::RegOpenKeyExW(key_, subkey.c_str(), 0, KEY_READ, &key) !=
        ERROR_SUCCESS) {
      return false;
    }
    ::RegCloseKey(key);
    return true;
  }

  std::vector<ToastRegistration> Find(
      const std::vector<std::wstring>& keep, bool orphans = false,
      bool legacy_only = false) {
    return FindStaleToastRegistrations(key_, kExe, keep, kServed, orphans,
                                       legacy_only);
  }

  std::wstring path_;
  HKEY key_ = nullptr;
};

}  // namespace

// --- Pure helpers ------------------------------------------------------------

TEST(ParseLocalServerCommand, QuotedPath) {
  const LocalServerCommand parsed =
      ParseLocalServerCommand(L"  \"C:\\A B\\app.exe\"  -x y ");
  EXPECT_EQ(parsed.path, L"C:\\A B\\app.exe");
  EXPECT_EQ(parsed.arguments, L"-x y");
}

TEST(ParseLocalServerCommand, UnquotedPath) {
  const LocalServerCommand parsed =
      ParseLocalServerCommand(L"C:\\Apps\\app.exe -WnsToastActivated");
  EXPECT_EQ(parsed.path, L"C:\\Apps\\app.exe");
  EXPECT_EQ(parsed.arguments, L"-WnsToastActivated");
}

TEST(ParseLocalServerCommand, EmptyAndUnterminated) {
  EXPECT_EQ(ParseLocalServerCommand(L"").path, L"");
  EXPECT_EQ(ParseLocalServerCommand(L"\"C:\\a.exe").path, L"C:\\a.exe");
}

TEST(IsSameExePath, IgnoresCaseSlashesAndDots) {
  EXPECT_TRUE(IsSameExePath(L"C:\\Apps\\App.exe", L"c:/apps/./x/../app.EXE"));
  EXPECT_FALSE(IsSameExePath(L"C:\\Apps\\App.exe", L"C:\\Apps\\App2.exe"));
  EXPECT_FALSE(IsSameExePath(L"", L""));
}

TEST(ClassifyActivatorCommand, PluginLegacyAndOther) {
  EXPECT_EQ(ClassifyActivatorCommand(MakeToastActivatorCommand(kExe), kExe),
            ActivatorCommandKind::kPlugin);
  EXPECT_EQ(ClassifyActivatorCommand(L"\"" + kExe + L"\" -wnstoastactivated",
                                     kExe),
            ActivatorCommandKind::kPlugin);
  EXPECT_EQ(ClassifyActivatorCommand(LegacyCommand(kExe), kExe),
            ActivatorCommandKind::kLegacy);
  EXPECT_EQ(ClassifyActivatorCommand(MakeToastActivatorCommand(kOtherExe), kExe),
            ActivatorCommandKind::kOther);
  EXPECT_EQ(ClassifyActivatorCommand(LegacyCommand(kOtherExe), kExe),
            ActivatorCommandKind::kOther);
  EXPECT_EQ(ClassifyActivatorCommand(L"\"" + kExe + L"\"", kExe),
            ActivatorCommandKind::kOther);
  EXPECT_EQ(ClassifyActivatorCommand(L"\"" + kExe + L"\" -ToastActivated", kExe),
            ActivatorCommandKind::kOther);
  EXPECT_EQ(ClassifyActivatorCommand(L"", kExe), ActivatorCommandKind::kOther);
}

TEST(IsSameClsid, IgnoresCaseAndBraces) {
  EXPECT_TRUE(IsSameClsid(L"{ABCDEF01-0000-0000-0000-000000000000}",
                          L"abcdef01-0000-0000-0000-000000000000"));
  EXPECT_FALSE(IsSameClsid(kServed, kOld));
  EXPECT_FALSE(IsSameClsid(L"", L""));
  EXPECT_FALSE(IsSameClsid(L"{}", L"{}"));
}

TEST(IsSameAppId, IgnoresCase) {
  EXPECT_TRUE(IsSameAppId(L"", L""));
  EXPECT_TRUE(IsSameAppId(L"Com.Example.App", L"com.example.app"));
  EXPECT_FALSE(IsSameAppId(L"com.example.app", L"com.example.other"));
  EXPECT_FALSE(IsSameAppId(L"com.example.app", L""));
}

// --- Registry ----------------------------------------------------------------

TEST_F(ScratchClasses, ReadsValues) {
  AddRegistration(L"com.example.app", kServed, MakeToastActivatorCommand(kExe));
  SetString(L"AppUserModelId\\" + ExePathToAppIdKeyName(kExe),
            L"NotificationGUID", L"{44444444-4444-4444-4444-444444444444}");
  EXPECT_EQ(ReadToastActivatorClsid(key_, L"com.example.app"), kServed);
  EXPECT_EQ(ReadLocalServerCommandOf(key_, kServed),
            MakeToastActivatorCommand(kExe));
  EXPECT_EQ(ReadDefaultToastAppId(key_, kExe),
            L"{44444444-4444-4444-4444-444444444444}");
  EXPECT_EQ(ReadToastActivatorClsid(key_, L"missing"), L"");
  EXPECT_EQ(ReadToastActivatorClsid(key_, L""), L"");
  EXPECT_EQ(ReadLocalServerCommandOf(key_, L""), L"");
}

TEST_F(ScratchClasses, FindsOnlyStaleRegistrationsOfThisExe) {
  AddRegistration(L"com.example.app", kServed,
                  MakeToastActivatorCommand(kExe));  // live
  AddRegistration(L"com.example.old", kOld,
                  MakeToastActivatorCommand(kExe));  // stale (plugin)
  AddRegistration(L"com.example.legacy", kLegacy,
                  LegacyCommand(kExe));  // stale (Windows App SDK)
  AddRegistration(L"com.example.other", kOther,
                  MakeToastActivatorCommand(kOtherExe));  // another app
  AddRegistration(L"com.example.kept", L"{55555555-5555-5555-5555-555555555555}",
                  MakeToastActivatorCommand(kExe));  // in the keep list
  // A key that only holds a NotificationGUID (no CustomActivator).
  SetString(L"AppUserModelId\\" + ExePathToAppIdKeyName(kExe),
            L"NotificationGUID", L"{44444444-4444-4444-4444-444444444444}");
  // An activator with the right exe but other arguments.
  AddRegistration(L"com.example.custom", L"{66666666-6666-6666-6666-666666666666}",
                  L"\"" + kExe + L"\" -ToastActivated");

  const auto stale = Find({L"COM.EXAMPLE.KEPT", L"com.example.app"});
  ASSERT_EQ(stale.size(), 2u);
  for (const auto& registration : stale) {
    EXPECT_TRUE(registration.remove_clsid);
    if (registration.app_id == L"com.example.old") {
      EXPECT_EQ(registration.clsid, kOld);
      EXPECT_FALSE(registration.legacy);
      EXPECT_EQ(registration.display_name, L"com.example.old name");
    } else {
      EXPECT_EQ(registration.app_id, L"com.example.legacy");
      EXPECT_TRUE(registration.legacy);
    }
  }
}

TEST_F(ScratchClasses, NeverListsTheServedClsidEvenUnderAnotherId) {
  AddRegistration(L"com.example.app", kServed, MakeToastActivatorCommand(kExe));
  AddRegistration(L"com.example.alias", kServed, MakeToastActivatorCommand(kExe));
  EXPECT_TRUE(Find({}, true).empty());
}

TEST_F(ScratchClasses, KeepsAClsidThatAKeptIdStillNames) {
  AddRegistration(L"com.example.app", kServed, MakeToastActivatorCommand(kExe));
  AddRegistration(L"com.example.kept", kOld, MakeToastActivatorCommand(kExe));
  AddRegistration(L"com.example.old", kOld, MakeToastActivatorCommand(kExe));
  const auto stale = Find({L"com.example.kept"});
  ASSERT_EQ(stale.size(), 1u);
  EXPECT_EQ(stale[0].app_id, L"com.example.old");
  EXPECT_FALSE(stale[0].remove_clsid);
}

TEST_F(ScratchClasses, FindsOrphanActivatorsOfThisExe) {
  AddRegistration(L"com.example.app", kServed, MakeToastActivatorCommand(kExe));
  AddActivator(kLegacy, LegacyCommand(kExe));              // orphan, legacy
  AddActivator(kOld, MakeToastActivatorCommand(kExe));      // orphan, plugin
  AddActivator(kOther, LegacyCommand(kOtherExe));          // another exe
  // The served CLSID is never an orphan, even when no key names it.
  AddRegistration(L"com.example.unrelated", L"{88888888-8888-8888-8888-888888888888}",
                  L"\"C:\\x.exe\"");

  EXPECT_TRUE(Find({L"com.example.app"}).empty());

  auto all = Find({L"com.example.app"}, true);
  ASSERT_EQ(all.size(), 2u);
  for (const auto& registration : all) {
    EXPECT_TRUE(registration.app_id.empty());
    EXPECT_TRUE(registration.remove_clsid);
  }

  auto legacy = Find({L"com.example.app"}, true, true);
  ASSERT_EQ(legacy.size(), 1u);
  EXPECT_EQ(legacy[0].clsid, kLegacy);
  EXPECT_TRUE(legacy[0].legacy);
  RemoveToastRegistration(key_, kExe, &legacy[0]);
  EXPECT_TRUE(legacy[0].removed);
  EXPECT_FALSE(Exists(L"CLSID\\" + kLegacy));
  EXPECT_TRUE(Exists(L"CLSID\\" + kOld));
  EXPECT_TRUE(Exists(L"CLSID\\" + kOther));
  EXPECT_TRUE(Exists(L"CLSID\\" + kServed));
}

TEST_F(ScratchClasses, RemovesStaleRegistrationAndItsClsid) {
  AddRegistration(L"com.example.app", kServed, MakeToastActivatorCommand(kExe));
  AddRegistration(L"com.example.old", kOld, MakeToastActivatorCommand(kExe));
  auto stale = Find({});
  ASSERT_EQ(stale.size(), 1u);
  RemoveToastRegistration(key_, kExe, &stale[0]);
  EXPECT_TRUE(stale[0].removed);
  EXPECT_EQ(stale[0].error, "");
  EXPECT_FALSE(Exists(L"AppUserModelId\\com.example.old"));
  EXPECT_FALSE(Exists(L"CLSID\\" + kOld));
  // The live registration is untouched.
  EXPECT_TRUE(Exists(L"AppUserModelId\\com.example.app"));
  EXPECT_TRUE(Exists(L"CLSID\\" + kServed + L"\\LocalServer32"));
}

TEST_F(ScratchClasses, SharedClsidIsRemovedOnce) {
  AddRegistration(L"com.example.a", kOld, MakeToastActivatorCommand(kExe));
  AddRegistration(L"com.example.b", kOld, MakeToastActivatorCommand(kExe));
  auto stale = Find({});
  ASSERT_EQ(stale.size(), 2u);
  RemoveToastRegistration(key_, kExe, &stale[0]);
  RemoveToastRegistration(key_, kExe, &stale[1]);
  EXPECT_EQ(stale[0].error, "");
  EXPECT_EQ(stale[1].error, "");
  EXPECT_FALSE(Exists(L"CLSID\\" + kOld));
}

TEST_F(ScratchClasses, KeepsKeysWithUnexpectedSubkeys) {
  AddRegistration(L"com.example.old", kOld, MakeToastActivatorCommand(kExe));
  SetString(L"AppUserModelId\\com.example.old\\Extra", L"x", L"y");
  auto stale = Find({});
  ASSERT_EQ(stale.size(), 1u);
  RemoveToastRegistration(key_, kExe, &stale[0]);
  EXPECT_FALSE(stale[0].removed);
  EXPECT_NE(stale[0].error, "");
  EXPECT_TRUE(Exists(L"AppUserModelId\\com.example.old"));
  EXPECT_TRUE(Exists(L"CLSID\\" + kOld));
}

TEST_F(ScratchClasses, KeepsClsidWithOtherSubkeys) {
  AddRegistration(L"com.example.old", kOld, MakeToastActivatorCommand(kExe));
  SetString(L"CLSID\\" + kOld + L"\\InprocServer32", nullptr, L"x.dll");
  auto stale = Find({});
  ASSERT_EQ(stale.size(), 1u);
  RemoveToastRegistration(key_, kExe, &stale[0]);
  EXPECT_TRUE(stale[0].removed);
  EXPECT_FALSE(Exists(L"AppUserModelId\\com.example.old"));
  EXPECT_TRUE(Exists(L"CLSID\\" + kOld + L"\\InprocServer32"));
}

TEST_F(ScratchClasses, EmptyExePathFindsNothing) {
  AddRegistration(L"com.example.old", kOld, MakeToastActivatorCommand(kExe));
  EXPECT_TRUE(
      FindStaleToastRegistrations(key_, L"", {}, kServed, true).empty());
}

// --- EvaluateToastClickSupport -----------------------------------------------

namespace {

ToastClickInputs ReadyInputs() {
  ToastClickInputs in;
  in.identity_registered = true;
  in.activator_served = true;
  in.app_id_at_load = L"com.example.app";
  in.app_id_now = L"com.example.app";
  in.served_clsid = kServed;
  in.registry_clsid = kServed;
  in.local_server_command = MakeToastActivatorCommand(kExe);
  in.exe_path = kExe;
  return in;
}

}  // namespace

TEST(EvaluateToastClickSupport, Ready) {
  const auto support = EvaluateToastClickSupport(ReadyInputs());
  EXPECT_TRUE(support.ready);
  EXPECT_EQ(support.code, "ok");
}

TEST(EvaluateToastClickSupport, ReportsEachProblem) {
  auto code = [](ToastClickInputs in) {
    const auto support = EvaluateToastClickSupport(in);
    EXPECT_FALSE(support.ready);
    EXPECT_NE(support.reason, "");
    return support.code;
  };
  auto in = ReadyInputs();
  in.elevated = true;
  EXPECT_EQ(code(in), "elevated");

  in = ReadyInputs();
  in.identity_registered = false;
  EXPECT_EQ(code(in), "notRegistered");

  in = ReadyInputs();
  in.activator_served = false;
  EXPECT_EQ(code(in), "activatorNotServed");

  in = ReadyInputs();
  in.app_id_now = L"com.example.other";
  EXPECT_EQ(code(in), "appUserModelIdChanged");

  in = ReadyInputs();
  in.registry_clsid.clear();
  EXPECT_EQ(code(in), "activatorMissing");

  in = ReadyInputs();
  in.served_clsid.clear();
  EXPECT_EQ(code(in), "activatorMissing");

  in = ReadyInputs();
  in.registry_clsid = kOld;
  EXPECT_EQ(code(in), "activatorMismatch");

  in = ReadyInputs();
  in.local_server_command = MakeToastActivatorCommand(kOtherExe);
  EXPECT_EQ(code(in), "activatorPathMismatch");

  in = ReadyInputs();
  in.local_server_command = LegacyCommand(kExe);
  EXPECT_EQ(code(in), "activatorPathMismatch");
}

TEST(EvaluateToastClickSupport, AppIdComparisonIgnoresCase) {
  auto in = ReadyInputs();
  in.app_id_now = L"COM.EXAMPLE.APP";
  EXPECT_TRUE(EvaluateToastClickSupport(in).ready);
}

TEST(EvaluateToastClickSupport, PackagedNeedsOnlyServedManifestActivator) {
  ToastClickInputs in;
  in.packaged = true;
  in.identity_registered = true;
  in.activator_served = true;
  in.served_clsid = kServed;
  EXPECT_TRUE(EvaluateToastClickSupport(in).ready);
  in.served_clsid.clear();
  EXPECT_EQ(EvaluateToastClickSupport(in).code, "activatorMissing");
}

}  // namespace test
}  // namespace flutter_wns_push
