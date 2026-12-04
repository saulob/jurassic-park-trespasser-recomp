// Real trg-updater flow: parent wait, install lock, install, restart quoting and child environment cleanup.
// Run: update_helper_tests

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "updater/update_platform.h"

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

class TempDir {
 public:
  TempDir() {
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    path = std::filesystem::temp_directory_path() / ("TSR Update Test " + std::to_string(now));
    std::error_code ec;
    std::filesystem::create_directories(path, ec);
  }
  ~TempDir() {
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
  }
  std::filesystem::path path;
};

class ScopedEnvironment {
 public:
  ScopedEnvironment() {
    for (const wchar_t* name : kNames) {
      old_.push_back(Read(name));
      SetEnvironmentVariableW(name, L"test-value");
    }
  }
  ~ScopedEnvironment() {
    for (size_t i = 0; i < sizeof(kNames) / sizeof(kNames[0]); ++i) {
      SetEnvironmentVariableW(kNames[i], old_[i] ? old_[i]->c_str() : nullptr);
    }
  }

 private:
  static constexpr const wchar_t* kNames[] = {
      L"JPT_UPDATE_TEST", L"JPT_UPDATE_TEST_CURRENT_VERSION", L"JPT_UPDATE_TEST_RELEASE_JSON",
      L"JPT_UPDATE_TEST_ASSET_SHA256"};

  static std::optional<std::wstring> Read(const wchar_t* name) {
    const DWORD length = GetEnvironmentVariableW(name, nullptr, 0);
    if (length == 0) {
      return std::nullopt;
    }
    std::wstring value(size_t(length), L'\0');
    GetEnvironmentVariableW(name, value.data(), length);
    value.resize(size_t(length - 1));
    return value;
  }

  std::vector<std::optional<std::wstring>> old_;
};

void WriteFile(const std::filesystem::path& path, const std::string& content) {
  std::error_code ec;
  std::filesystem::create_directories(path.parent_path(), ec);
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  file.write(content.data(), std::streamsize(content.size()));
}

std::string ReadFile(const std::filesystem::path& path) {
  std::ifstream file(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

std::wstring Quote(const std::wstring& argument) {
  if (argument.find_first_of(L" \t\n\v\"") == std::wstring::npos) {
    return argument;
  }
  std::wstring quoted = L"\"";
  size_t backslashes = 0;
  for (const wchar_t c : argument) {
    if (c == L'\\') {
      ++backslashes;
    } else if (c == L'"') {
      quoted.append(backslashes * 2 + 1, L'\\');
      quoted += L'"';
      backslashes = 0;
    } else {
      quoted.append(backslashes, L'\\');
      backslashes = 0;
      quoted += c;
    }
  }
  quoted.append(backslashes * 2, L'\\');
  quoted += L'"';
  return quoted;
}

bool RunHelper(const std::filesystem::path& helper, const std::filesystem::path& job,
               const std::filesystem::path& working_directory, DWORD& exit_code, std::string& error) {
  std::wstring command = Quote(helper.wstring()) + L" --job " + Quote(job.wstring());
  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION process{};
  if (!CreateProcessW(helper.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                      working_directory.c_str(), &startup, &process)) {
    error = "CreateProcessW failed (" + std::to_string(GetLastError()) + ")";
    return false;
  }
  WaitForSingleObject(process.hProcess, 30000);
  GetExitCodeProcess(process.hProcess, &exit_code);
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);
  return true;
}

bool WaitForMarker(const std::filesystem::path& path) {
  for (int attempt = 0; attempt < 200; ++attempt) {
    if (std::filesystem::exists(path)) {
      const std::string text = ReadFile(path);
      if (text.find("done=1") != std::string::npos) {
        return true;
      }
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
  }
  return false;
}

bool SameFile(const std::filesystem::path& left, const std::filesystem::path& right) {
  return ReadFile(left) == ReadFile(right);
}

}  // namespace

int main() {
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  ScopedEnvironment environment;
  TempDir temp;
  const std::filesystem::path install = temp.path / "install";
  const std::filesystem::path staging = temp.path / "staging";
  const std::filesystem::path backup = temp.path / "backup";
  const std::filesystem::path manifest = temp.path / "manifest.txt";
  const std::filesystem::path job = temp.path / "job.txt";
  const std::filesystem::path log = temp.path / "trg-updater.log";
  const std::filesystem::path marker_output = temp.path / "marker output.txt";
  const std::filesystem::path parent_output = temp.path / "parent output.txt";
  const std::filesystem::path marker = JPT_MARKER_EXE;

  std::wstring parent_command = Quote(marker.wstring()) + L" --hold 750 " + Quote(parent_output.wstring());
  STARTUPINFOW parent_startup{};
  parent_startup.cb = sizeof(parent_startup);
  PROCESS_INFORMATION parent{};
  CHECK(CreateProcessW(marker.c_str(), parent_command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                       temp.path.c_str(), &parent_startup, &parent));
  CHECK(parent.dwProcessId != 0);

  std::filesystem::create_directories(install);
  std::filesystem::create_directories(staging);
  WriteFile(install / "app.exe", "DEVELOPMENT_BUILD");
  WriteFile(install / "user" / "trespasser.ini", "player settings");
  WriteFile(install / "game" / "be.scn", "game files");
  WriteFile(install / "logs" / "session.log", "log");
  WriteFile(install / "notes.txt", "keep me");
  std::error_code ec;
  std::filesystem::copy_file(marker, staging / "app.exe", std::filesystem::copy_options::overwrite_existing, ec);
  CHECK(!ec);
  WriteFile(manifest, "app.exe\n");

  std::string job_text = "format=1\n";
  job_text += "parent_pid=" + std::to_string(parent.dwProcessId) + "\n";
  job_text += "install_dir=" + install.string() + "\n";
  job_text += "staging_dir=" + staging.string() + "\n";
  job_text += "backup_dir=" + backup.string() + "\n";
  job_text += "manifest=" + manifest.string() + "\n";
  job_text += "restart=" + (install / "app.exe").string() + "\n";
  job_text += "log=" + log.string() + "\n";
  job_text += "arg=" + marker_output.string() + "\n";
  job_text += "arg=--flag=with space\n";
  job_text += "arg=--launcher\n";
  WriteFile(job, job_text);

  DWORD exit_code = 1;
  std::string error;
  CHECK(RunHelper(JPT_UPDATER_EXE, job, temp.path, exit_code, error));
  if (!error.empty()) {
    std::printf("  helper: %s\n", error.c_str());
  }
  WaitForSingleObject(parent.hProcess, 5000);
  CloseHandle(parent.hThread);
  CloseHandle(parent.hProcess);
  CHECK(exit_code == 0);
  CHECK(WaitForMarker(marker_output));
  CHECK(SameFile(install / "app.exe", marker));

  const std::string marker_text = ReadFile(marker_output);
  CHECK(marker_text.find("arg1=" + marker_output.string()) != std::string::npos);
  CHECK(marker_text.find("arg2=--flag=with space") != std::string::npos);
  CHECK(marker_text.find("arg3=--launcher") != std::string::npos);
  CHECK(marker_text.find("env_TSR_UPDATE_TEST=absent") != std::string::npos);
  CHECK(marker_text.find("env_TSR_UPDATE_TEST_CURRENT_VERSION=absent") != std::string::npos);
  CHECK(marker_text.find("env_TSR_UPDATE_TEST_RELEASE_JSON=absent") != std::string::npos);
  CHECK(marker_text.find("env_TSR_UPDATE_TEST_ASSET_SHA256=absent") != std::string::npos);

  CHECK(ReadFile(install / "user" / "trespasser.ini") == "player settings");
  CHECK(ReadFile(install / "game" / "be.scn") == "game files");
  CHECK(ReadFile(install / "logs" / "session.log") == "log");
  CHECK(ReadFile(install / "notes.txt") == "keep me");

  const std::string helper_log = ReadFile(log);
  CHECK(helper_log.find("install root: " + install.string()) != std::string::npos);
  CHECK(helper_log.find("waiting for parent pid ") != std::string::npos);
  CHECK(helper_log.find("parent exited") != std::string::npos);
  CHECK(helper_log.find("manifest entries: 1") != std::string::npos);
  CHECK(helper_log.find("backup start") != std::string::npos);
  CHECK(helper_log.find("backup complete") != std::string::npos);
  CHECK(helper_log.find("replacement complete") != std::string::npos);
  CHECK(helper_log.find("verification complete") != std::string::npos);
  CHECK(helper_log.find("restart complete") != std::string::npos);
  CHECK(helper_log.find("exit code: 0") != std::string::npos);

  {
    // Another instance of the installed program is alive: its image cannot be replaced, so the helper rolls back,
    // restarts the previous launcher and leaves every other file alone.
    TempDir other;
    const std::filesystem::path root = other.path;
    const std::filesystem::path held_install = root / "install";
    const std::filesystem::path held_staging = root / "staging";
    const std::filesystem::path held_job = root / "job.txt";
    const std::filesystem::path held_log = root / "trg-updater.log";
    const std::filesystem::path restart_output = root / "restart output.txt";
    std::filesystem::create_directories(held_install);
    std::filesystem::create_directories(held_staging);
    std::error_code copy_ec;
    std::filesystem::copy_file(marker, held_install / "app.exe", std::filesystem::copy_options::overwrite_existing, copy_ec);
    CHECK(!copy_ec);
    WriteFile(held_install / "lib.dll", "old library");
    WriteFile(held_install / "user" / "trespasser.ini", "player settings");
    WriteFile(held_install / "saves" / "SAVEGAME.000", "save data");
    WriteFile(held_staging / "app.exe", "NEW_PROGRAM");
    WriteFile(held_staging / "lib.dll", "new library");
    WriteFile(root / "manifest.txt", "lib.dll\napp.exe\n");

    PROCESS_INFORMATION instance{};
    STARTUPINFOW instance_startup{};
    instance_startup.cb = sizeof(instance_startup);
    std::wstring instance_command = Quote((held_install / "app.exe").wstring()) + L" --hold 20000 " +
                                    Quote((root / "instance output.txt").wstring());
    CHECK(CreateProcessW((held_install / "app.exe").c_str(), instance_command.data(), nullptr, nullptr, FALSE,
                         CREATE_NO_WINDOW, nullptr, root.c_str(), &instance_startup, &instance));

    PROCESS_INFORMATION launcher{};
    STARTUPINFOW launcher_startup{};
    launcher_startup.cb = sizeof(launcher_startup);
    std::wstring launcher_command =
        Quote(marker.wstring()) + L" --hold 300 " + Quote((root / "launcher output.txt").wstring());
    CHECK(CreateProcessW(marker.c_str(), launcher_command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                         root.c_str(), &launcher_startup, &launcher));

    std::string held_job_text = "format=1\n";
    held_job_text += "parent_pid=" + std::to_string(launcher.dwProcessId) + "\n";
    held_job_text += "install_dir=" + held_install.string() + "\n";
    held_job_text += "staging_dir=" + held_staging.string() + "\n";
    held_job_text += "backup_dir=" + (root / "backup").string() + "\n";
    held_job_text += "manifest=" + (root / "manifest.txt").string() + "\n";
    held_job_text += "restart=" + (held_install / "app.exe").string() + "\n";
    held_job_text += "log=" + held_log.string() + "\n";
    held_job_text += "arg=" + restart_output.string() + "\n";
    WriteFile(held_job, held_job_text);

    DWORD held_exit = 0;
    std::string held_error;
    CHECK(RunHelper(JPT_UPDATER_EXE, held_job, root, held_exit, held_error));
    CHECK(held_exit != 0);
    CHECK(WaitForMarker(restart_output));

    CHECK(SameFile(held_install / "app.exe", marker));
    CHECK(ReadFile(held_install / "lib.dll") == "old library");
    CHECK(ReadFile(held_install / "user" / "trespasser.ini") == "player settings");
    CHECK(ReadFile(held_install / "saves" / "SAVEGAME.000") == "save data");
    const std::string held_log_text = ReadFile(held_log);
    CHECK(held_log_text.find("install failed: Cannot replace") != std::string::npos);
    CHECK(held_log_text.find("rollback complete") != std::string::npos);
    CHECK(held_log_text.find("previous launcher restarted") != std::string::npos);
    CHECK(held_log_text.find("replacement complete") == std::string::npos);

    WaitForSingleObject(launcher.hProcess, 5000);
    CloseHandle(launcher.hThread);
    CloseHandle(launcher.hProcess);
    TerminateProcess(instance.hProcess, 0);
    WaitForSingleObject(instance.hProcess, 5000);
    CloseHandle(instance.hThread);
    CloseHandle(instance.hProcess);
  }

  {
    // A second update of the same installation waits until the first one ends: it never backs up, replaces or rolls
    // back files another helper is changing.
    const std::filesystem::path one = R"(C:\Games\Trespasser Recompiled)";
    CHECK(trg::update::InstallLockName(one) == trg::update::InstallLockName(R"(c:/games/trespasser recompiled/)"));
    CHECK(trg::update::InstallLockName(one) != trg::update::InstallLockName(R"(C:\Games\Trespasser Recompiled 2)"));
    CHECK(trg::update::InstallLockName(one).rfind(L"Local\\TRG.Update.", 0) == 0);

    TempDir busy;
    const std::filesystem::path busy_install = busy.path / "install";
    const std::filesystem::path busy_staging = busy.path / "staging";
    const std::filesystem::path busy_job = busy.path / "job.txt";
    const std::filesystem::path busy_log = busy.path / "trg-updater.log";
    const std::filesystem::path busy_output = busy.path / "restart output.txt";
    std::filesystem::create_directories(busy_install);
    std::filesystem::create_directories(busy_staging);
    WriteFile(busy_install / "app.exe", "OLD_PROGRAM");
    std::error_code busy_ec;
    std::filesystem::copy_file(marker, busy_staging / "app.exe", std::filesystem::copy_options::overwrite_existing, busy_ec);
    CHECK(!busy_ec);
    WriteFile(busy.path / "manifest.txt", "app.exe\n");

    PROCESS_INFORMATION busy_parent{};
    STARTUPINFOW busy_parent_startup{};
    busy_parent_startup.cb = sizeof(busy_parent_startup);
    std::wstring busy_parent_command = Quote(marker.wstring()) + L" --hold 50 " + Quote((busy.path / "parent.txt").wstring());
    CHECK(CreateProcessW(marker.c_str(), busy_parent_command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                         busy.path.c_str(), &busy_parent_startup, &busy_parent));

    std::string busy_job_text = "format=1\n";
    busy_job_text += "parent_pid=" + std::to_string(busy_parent.dwProcessId) + "\n";
    busy_job_text += "install_dir=" + busy_install.string() + "\n";
    busy_job_text += "staging_dir=" + busy_staging.string() + "\n";
    busy_job_text += "backup_dir=" + (busy.path / "backup").string() + "\n";
    busy_job_text += "manifest=" + (busy.path / "manifest.txt").string() + "\n";
    busy_job_text += "restart=" + (busy_install / "app.exe").string() + "\n";
    busy_job_text += "log=" + busy_log.string() + "\n";
    busy_job_text += "arg=" + busy_output.string() + "\n";
    WriteFile(busy_job, busy_job_text);

    auto first = std::make_unique<trg::update::InstallLock>(busy_install, 0);
    CHECK(first->held());

    PROCESS_INFORMATION busy_helper{};
    STARTUPINFOW busy_helper_startup{};
    busy_helper_startup.cb = sizeof(busy_helper_startup);
    const std::filesystem::path helper = JPT_UPDATER_EXE;
    std::wstring busy_helper_command = Quote(helper.wstring()) + L" --job " + Quote(busy_job.wstring());
    CHECK(CreateProcessW(helper.c_str(), busy_helper_command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                         busy.path.c_str(), &busy_helper_startup, &busy_helper));
    std::this_thread::sleep_for(std::chrono::milliseconds(1500));
    CHECK(WaitForSingleObject(busy_helper.hProcess, 0) == WAIT_TIMEOUT);
    CHECK(ReadFile(busy_install / "app.exe") == "OLD_PROGRAM");
    CHECK(ReadFile(busy_log).find("backup start") == std::string::npos);

    first.reset();
    CHECK(WaitForSingleObject(busy_helper.hProcess, 30000) == WAIT_OBJECT_0);
    DWORD busy_exit = 1;
    GetExitCodeProcess(busy_helper.hProcess, &busy_exit);
    CHECK(busy_exit == 0);
    CHECK(WaitForMarker(busy_output));
    CHECK(SameFile(busy_install / "app.exe", marker));
    const std::string busy_log_text = ReadFile(busy_log);
    CHECK(busy_log_text.find("install lock held") != std::string::npos &&
          busy_log_text.find("install lock held") < busy_log_text.find("backup start"));
    CloseHandle(busy_helper.hThread);
    CloseHandle(busy_helper.hProcess);
    WaitForSingleObject(busy_parent.hProcess, 5000);
    CloseHandle(busy_parent.hThread);
    CloseHandle(busy_parent.hProcess);
  }

  std::printf("%d checks, %d failures\n", g_checks, g_failures);
  return g_failures == 0 ? 0 : 1;
}
