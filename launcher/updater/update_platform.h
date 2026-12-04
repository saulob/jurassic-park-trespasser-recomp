#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace trg::update {

unsigned long CurrentProcessId();
std::vector<std::string> CurrentProcessArguments();
std::filesystem::path CurrentExecutablePath();

bool HasOriginalAppImage(std::filesystem::path& path);
bool LaunchApplication(const std::filesystem::path& executable, const std::vector<std::string>& arguments,
                       const std::filesystem::path& working_directory, std::string& error,
                       bool clear_update_test_environment = false);
bool LaunchUpdateHelper(const std::filesystem::path& helper, const std::filesystem::path& job_file,
                        std::string& error);
bool ApplyAppImageUpdate(const std::filesystem::path& downloaded, const std::filesystem::path& appimage,
                         const std::vector<std::string>& arguments, std::string& error);
bool WaitForProcess(unsigned long pid, int timeout_ms, std::string& error);

#if defined(_WIN32)
// One update transaction per installation at a time, across processes: a session mutex named from the installation folder.
// The system releases it when its holder dies, so a crashed helper never blocks the next update.
std::wstring InstallLockName(const std::filesystem::path& install_dir);

class InstallLock {
 public:
  InstallLock(const std::filesystem::path& install_dir, int timeout_ms);
  ~InstallLock();
  InstallLock(const InstallLock&) = delete;
  InstallLock& operator=(const InstallLock&) = delete;
  bool held() const { return held_; }

 private:
  void* mutex_ = nullptr;
  bool held_ = false;
};
#endif

}  // namespace trg::update
