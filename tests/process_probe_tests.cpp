// Which other processes block an update: the current launcher never does, a live game session or another launcher of the
// same installation does, other installations and exited processes do not. Headless: the children are copies of this
// program inside isolated temporary folders.
// Run: process_probe_tests

#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

#include "process_probe.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <aclapi.h>
#include <sddl.h>
#endif

namespace {

int g_failures = 0;
int g_checks = 0;

#define CHECK(cond)                                                 \
  do {                                                              \
    ++g_checks;                                                     \
    if (!(cond)) {                                                  \
      ++g_failures;                                                 \
      std::printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
    }                                                               \
  } while (0)

#ifdef _WIN32

namespace fs = std::filesystem;

class TempDir {
 public:
  TempDir() {
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    path = fs::temp_directory_path() / ("JPT Probe Test " + std::to_string(now));
    std::error_code ec;
    fs::create_directories(path, ec);
  }
  ~TempDir() {
    std::error_code ec;
    fs::remove_all(path, ec);
  }
  fs::path path;
};

class Child {
 public:
  Child(const fs::path& exe, const char* role, const fs::path& folder) : stop_(folder / (std::string(role) + ".stop")) {
    const fs::path ready = folder / (std::string(role) + ".ready");
    // An earlier child of the same role left both signals: a stale stop would end this one before it is counted.
    std::error_code ec;
    fs::remove(ready, ec);
    fs::remove(stop_, ec);
    std::wstring command = L"\"" + exe.wstring() + L"\" --child " + std::wstring(role, role + std::strlen(role)) + L" \"" +
                           ready.wstring() + L"\" \"" + stop_.wstring() + L"\"";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION info{};
    if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
                        &startup, &info))
      return;
    CloseHandle(info.hThread);
    process_ = info.hProcess;
    for (int i = 0; i < 200 && !fs::exists(ready); ++i) Sleep(50);
    started_ = fs::exists(ready);
  }
  ~Child() {
    Stop();
    if (process_) CloseHandle(process_);
  }
  bool started() const { return started_; }
  DWORD pid() const { return process_ ? GetProcessId(process_) : 0; }
  // Ends the process; the handle stays open, as a monitoring tool's would.
  void Stop() {
    if (!process_) return;
    std::ofstream(stop_).put('x');
    WaitForSingleObject(process_, 10000);
  }
  // Ends the process at once, without letting it clean up.
  void Kill() {
    if (!process_) return;
    TerminateProcess(process_, 1);
    WaitForSingleObject(process_, 10000);
  }

 private:
  fs::path stop_;
  HANDLE process_ = nullptr;
  bool started_ = false;
};

// Replaces this process's access list, as a process of another user or integrity level would present itself.
void RestrictAccess(const wchar_t* sddl) {
  PSECURITY_DESCRIPTOR descriptor = nullptr;
  if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1, &descriptor, nullptr)) return;
  BOOL present = FALSE, defaulted = FALSE;
  PACL acl = nullptr;
  if (GetSecurityDescriptorDacl(descriptor, &present, &acl, &defaulted))
    SetSecurityInfo(GetCurrentProcess(), SE_KERNEL_OBJECT, DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION,
                    nullptr, nullptr, acl, nullptr);
  LocalFree(descriptor);
}

int RunChild(const char* role, const char* ready, const char* stop) {
  if (std::strcmp(role, "game") == 0) jpt::MarkGameSession();
  if (std::strcmp(role, "restricted") == 0) RestrictAccess(L"D:(A;;0x1000;;;WD)");
  if (std::strcmp(role, "hidden") == 0) RestrictAccess(L"D:");
  std::ofstream(ready).put('x');
  for (int i = 0; i < 600 && !fs::exists(stop); ++i) Sleep(50);
  return 0;
}

fs::path Install(const TempDir& root, const char* name) {
  const fs::path folder = root.path / name;
  std::error_code ec;
  fs::create_directories(folder, ec);
  const fs::path exe = folder / "trespasser_recomp.exe";
  fs::copy_file(jpt::CurrentExecutablePath(), exe, fs::copy_options::overwrite_existing, ec);
  return exe;
}

void RunTests() {
  const fs::path self = jpt::CurrentExecutablePath();
  CHECK(!self.empty());

  // Only the current process runs this file: it must not block its own update.
  {
    const jpt::OtherInstances none = jpt::FindOtherInstances(self);
    CHECK(!none.any());
    CHECK(!none.enumeration_failed);
  }

  TempDir root;
  const fs::path a = Install(root, "A");
  const fs::path b = Install(root, "B");
  CHECK(fs::exists(a) && fs::exists(b));

  // A launcher of the same installation.
  {
    Child launcher(a, "launcher", a.parent_path());
    CHECK(launcher.started());
    const jpt::OtherInstances found = jpt::FindOtherInstances(a);
    CHECK(found.launchers == 1 && found.games == 0);
    CHECK(!jpt::FindOtherInstances(b).any());
    launcher.Stop();
  }

  // A gameplay session of the same installation, next to a launcher.
  {
    Child game(a, "game", a.parent_path());
    CHECK(game.started());
    const jpt::OtherInstances found = jpt::FindOtherInstances(a);
    CHECK(found.games == 1 && found.launchers == 0);
    CHECK(!jpt::FindOtherInstances(b).any());

    const fs::path folder = a.parent_path() / "second";
    std::error_code ec;
    fs::create_directories(folder, ec);
    Child launcher(a, "launcher", folder);
    CHECK(launcher.started());
    const jpt::OtherInstances both = jpt::FindOtherInstances(a);
    CHECK(both.games == 1 && both.launchers == 1);
  }

  // The same installation reached through a different spelling of its path.
  {
    Child launcher(a, "launcher", a.parent_path());
    CHECK(launcher.started());
    const fs::path indirect = a.parent_path() / ".." / "A" / "trespasser_recomp.exe";
    CHECK(jpt::FindOtherInstances(indirect).launchers == 1);
  }

  // Exited processes held open by a handle, and a stale game marker, do not block.
  {
    Child game(a, "game", a.parent_path());
    CHECK(game.started());
    game.Stop();
    const jpt::OtherInstances after = jpt::FindOtherInstances(a);
    CHECK(!after.any());
  }

  // An image that can be read but not waited on counts while it lives and not once it exited.
  {
    Child restricted(a, "restricted", a.parent_path());
    CHECK(restricted.started());
    const jpt::OtherInstances live = jpt::FindOtherInstances(a);
    CHECK(live.launchers == 1 && live.unverified == 0);
    restricted.Stop();
    CHECK(!jpt::FindOtherInstances(a).any());
  }

  // A process that cannot be inspected at all is reported as unverified, not as a running instance.
  {
    Child hidden(a, "hidden", a.parent_path());
    CHECK(hidden.started());
    const jpt::OtherInstances found = jpt::FindOtherInstances(a);
    CHECK(!found.any() && found.unverified == 1);
  }

  // A marker left under the same PID by an earlier process does not make a later one a game session.
  {
    Child launcher(a, "launcher", a.parent_path());
    CHECK(launcher.started());
    const std::wstring name = L"Local\\JPT.GameSession." + std::to_wstring(launcher.pid()) + L".1";
    const HANDLE earlier = CreateMutexW(nullptr, FALSE, name.c_str());
    CHECK(earlier != nullptr);
    const jpt::OtherInstances found = jpt::FindOtherInstances(a);
    CHECK(found.launchers == 1 && found.games == 0);
    if (earlier) CloseHandle(earlier);
  }

  // Every live process is counted, not only the first.
  {
    const fs::path other_folder = a.parent_path() / "third";
    std::error_code ec;
    fs::create_directories(other_folder, ec);
    Child first(a, "launcher", a.parent_path());
    Child second(a, "launcher", other_folder);
    CHECK(first.started() && second.started());
    CHECK(jpt::FindOtherInstances(a).launchers == 2);
  }

  // A killed session is not live, and its marker went with it.
  {
    Child game(a, "game", a.parent_path());
    CHECK(game.started());
    CHECK(jpt::FindOtherInstances(a).games == 1);
    game.Kill();
    CHECK(!jpt::FindOtherInstances(a).any());
  }

  // The image file identifies an installation, not the file name alone.
  {
    Child launcher(a, "launcher", a.parent_path());
    CHECK(launcher.started());
    std::wstring upper = a.wstring();
    CharUpperW(upper.data());
    CHECK(jpt::FindOtherInstances(fs::path(upper)).launchers == 1);
    CHECK(!jpt::FindOtherInstances(a.parent_path() / "gone" / "trespasser_recomp.exe").any());
    CHECK(!jpt::FindOtherInstances(fs::path()).any());

    const fs::path renamed = a.parent_path() / "Renamed.exe";
    std::error_code ec;
    fs::copy_file(a, renamed, fs::copy_options::overwrite_existing, ec);
    Child copy(renamed, "launcher", a.parent_path());
    CHECK(copy.started());
    CHECK(jpt::FindOtherInstances(a).launchers == 1);
    CHECK(jpt::FindOtherInstances(renamed).launchers == 1);
  }

  // A process that cannot be inspected is reported beside the ones that can, without hiding them.
  {
    Child visible(a, "launcher", a.parent_path());
    Child hidden(a, "hidden", a.parent_path());
    CHECK(visible.started() && hidden.started());
    const jpt::OtherInstances found = jpt::FindOtherInstances(a);
    CHECK(found.launchers == 1 && found.unverified == 1);
  }

  // This process marking itself never counts against itself.
  jpt::MarkGameSession();
  CHECK(!jpt::FindOtherInstances(self).any());
}

#else

void RunTests() {
  const std::filesystem::path self = jpt::CurrentExecutablePath();
  CHECK(!self.empty());
  CHECK(!jpt::FindOtherInstances(self).any());
  jpt::MarkGameSession();
  CHECK(!jpt::FindOtherInstances(self).any());
}

#endif

}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
  if (argc == 5 && std::strcmp(argv[1], "--child") == 0) return RunChild(argv[2], argv[3], argv[4]);
#else
  (void)argc;
  (void)argv;
#endif
  RunTests();
  std::printf("process_probe_tests: %d checks, %d failures\n", g_checks, g_failures);
  return g_failures == 0 ? 0 : 1;
}
