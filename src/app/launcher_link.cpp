// The game's launcher: the release packages carry one next to the game (launcher.exe / launcher).
// Contract (recomp-hub.toml; CLAUDE.md "The game's launcher"):
//   - the game started on its own, with no arguments, opens the launcher and exits;
//   - the launcher starts the game with --disc=<disc> and RECOMP_HUB_RETURN=<file>; Open Launcher
//     writes that file and quits, and the waiting launcher shows its window again;
//   - started without a waiting launcher, Open Launcher starts the one next to the game with
//     --show-hub and quits.
#include "launcher_link.h"

#include "log.h"

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace launcher {
namespace {

bool envSet(const char* name) {
  const char* v = getenv(name);
  return v && *v;
}

fs::path requestFile() {
#ifdef _WIN32
  const wchar_t* v = _wgetenv(L"RECOMP_HUB_RETURN");
#else
  const char* v = getenv("RECOMP_HUB_RETURN");
#endif
  return v && *v ? fs::path(v) : fs::path();
}

fs::path gameFolder() {
#ifdef _WIN32
  wchar_t buf[MAX_PATH];
  DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
  return fs::path(std::wstring(buf, n)).parent_path();
#else
  std::error_code ec;
  return fs::read_symlink("/proc/self/exe", ec).parent_path();
#endif
}

// launcher(.exe) in the release packages; recomp-hub(.exe) where someone put it in by hand.
fs::path program() {
#ifdef _WIN32
  for (const wchar_t* name : {L"launcher.exe", L"recomp-hub.exe"}) {
#else
  for (const char* name : {"launcher", "recomp-hub"}) {
#endif
    const fs::path p = gameFolder() / name;
    std::error_code ec;
    if (fs::is_regular_file(p, ec)) return p;
  }
  return {};
}

bool start(const fs::path& exe, bool showHub) {
  const fs::path folder = exe.parent_path();
#ifdef _WIN32
  std::wstring cmd = L"\"" + exe.wstring() + L"\"" + (showHub ? L" --show-hub" : L"");
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, folder.c_str(), &si, &pi)) return false;
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return true;
#else
  if (access(exe.c_str(), X_OK) != 0) return false;
  const std::string path = exe.string(), dir = folder.string();  // made before fork: the child only execs
  pid_t pid = fork();
  if (pid == 0) {
    setsid();
    usleep(500000);  // let this process release the window and audio device first
    if (chdir(dir.c_str()) == 0) {
      if (showHub) execl(path.c_str(), path.c_str(), "--show-hub", (char*)nullptr);
      else execl(path.c_str(), path.c_str(), (char*)nullptr);
    }
    _exit(127);
  }
  return pid > 0;
#endif
}

// NFLBlitz2003.exe is a console program (its log goes to the console when started from a terminal).
// Started by the launcher or from Explorer, it gets a console window of its own: hide it then (a
// console shared with a terminal is left alone).
void hideOwnConsole() {
#ifdef _WIN32
  DWORD processes[2];
  if (GetConsoleProcessList(processes, 2) == 1)
    if (HWND console = GetConsoleWindow()) ShowWindow(console, SW_HIDE);
#endif
}

}  // namespace

void hideConsoleUnderLauncher() {
  if (!requestFile().empty()) hideOwnConsole();
}

bool openInsteadOfGame(int argc, char** argv) {
  (void)argv;
  if (argc > 1) return false;  // a disc, --no-launcher or any other argument: play
  // Started by a launcher (Recomp Hub sets RECOMPLAUNCHER too, RecompLauncher its data folder), by
  // a restart, or by a test script: play.
  for (const char* name : {"RECOMPLAUNCHER", "RECOMPLAUNCHER_DATA", "RECOMP_HUB_RETURN", "BLITZ_NO_LAUNCHER", "BLITZ_INPUT",
                           "BLITZ_SHOT", "BLITZ_AUTO_BUILD"})
    if (envSet(name)) return false;
  const fs::path exe = program();
  if (exe.empty()) return false;
  hideOwnConsole();
  // Without --show-hub: the launcher's own "Skip the launcher" choice then starts the game at once.
  const bool started = start(exe, false);
  LOG_INFO("launcher: started on its own: %s", started ? "the launcher opens" : "the launcher could not be started, playing");
  return started;
}

bool available() {
  static const bool value = !requestFile().empty() || !program().empty();
  return value;
}

bool open() {
  const fs::path request = requestFile();
  if (!request.empty()) {
    std::ofstream f(request, std::ios::binary | std::ios::trunc);
    f << "open\n";
    f.close();
    if (f) {
      LOG_INFO("launcher: it opens when the game has closed");
      return true;
    }
  }
  const fs::path exe = program();
  const bool started = !exe.empty() && start(exe, true);
  LOG_INFO("launcher: %s", started ? "started" : "could not be opened");
  return started;
}

void forgetWaitingLauncher() {
#ifdef _WIN32
  SetEnvironmentVariableW(L"RECOMP_HUB_RETURN", nullptr);
  SetEnvironmentVariableW(L"BLITZ_NO_LAUNCHER", L"1");
  _wputenv(L"RECOMP_HUB_RETURN=");
  _wputenv(L"BLITZ_NO_LAUNCHER=1");
#else
  unsetenv("RECOMP_HUB_RETURN");
  setenv("BLITZ_NO_LAUNCHER", "1", 1);
#endif
}

}  // namespace launcher
