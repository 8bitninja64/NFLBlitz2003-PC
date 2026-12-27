// --prepare: the first-start compile without a window (RecompLauncher's setup step). The same
// tools/make_module script the game's first start runs, with its output turned into
// "progress <0..1> <text>" lines on stdout and kept in module_build/build.log.
#include "prepare.h"

#include "launcher_art.h"
#include "log.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <string>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/wait.h>
#endif

namespace prepare {
namespace {

const char* kHelp = "https://github.com/8bitninja64/NFLBlitz2003-PC#readme";

void progress(double fraction, const std::string& text) {
  printf("progress %.2f %s\n", fraction, text.c_str());
  fflush(stdout);
}

// Turns the build's output into progress lines: tools/make_module.sh prints "# <step>", "# Compiling
// N files" and "compiled <file>"; tools/make_module.ps1 runs ninja, which prints "[n/m] ...".
struct Output {
  FILE* log = nullptr;
  std::deque<std::string> tail;  // the last lines, shown when the build fails
  int total = 0, compiled = 0;
  int lastPercent = -1;

  void line(std::string l) {
    while (!l.empty() && (l.back() == '\r' || l.back() == '\n')) l.pop_back();
    if (log) fprintf(log, "%s\n", l.c_str()), fflush(log);
    if (l.empty()) return;
    int n = 0, m = 0;
    if (l.rfind("# Compiling ", 0) == 0 && sscanf(l.c_str(), "# Compiling %d files", &n) == 1) {
      total = n;
      progress(0.1, "Compiling the game code");
    } else if (l.rfind("compiled ", 0) == 0) {
      compiled++;
      if (total > 0) step(compiled, total);
    } else if (l[0] == '[' && sscanf(l.c_str(), "[%d/%d]", &n, &m) == 2 && m > 0) {
      step(n, m);
    } else if (l == "# Linking") {
      progress(0.97, "Linking");
    } else if (l == "# Translating the game code") {
      progress(0.06, "Translating the game code");
    }
    tail.push_back(l);
    if (tail.size() > 6) tail.pop_front();
  }

  void step(int done, int of) {
    int percent = done * 100 / of;
    if (percent == lastPercent) return;
    lastPercent = percent;
    progress(0.1 + 0.85 * done / of, "Compiling the game code (" + std::to_string(done) + " of " + std::to_string(of) + ")");
  }
};

Output* g_out = nullptr;
std::string g_error;  // what bootFromArgs reported, printed last

void keepError(const std::string& msg) { g_error = msg; }

std::string flat(std::string s) {
  for (char& c : s)
    if (c == '\n' || c == '\r') c = ' ';
  return s;
}

std::filesystem::path exeDir() {
#ifdef _WIN32
  wchar_t buf[MAX_PATH];
  DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
  return std::filesystem::path(std::wstring(buf, n)).parent_path();
#else
  std::error_code ec;
  return std::filesystem::read_symlink("/proc/self/exe", ec).parent_path();
#endif
}

#ifdef _WIN32
std::wstring widen(const std::string& s) {
  int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
  std::wstring w(n > 0 ? n - 1 : 0, L'\0');
  if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
  return w;
}

// tools/make_module.ps1 in PowerShell, with no window, its stdout and stderr read line by line.
bool runScript(const std::filesystem::path& script, const std::string& dolPath, const std::string& outPath,
               const std::filesystem::path& work) {
  SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
  HANDLE readEnd = nullptr, writeEnd = nullptr;
  if (!CreatePipe(&readEnd, &writeEnd, &sa, 0)) return false;
  SetHandleInformation(readEnd, HANDLE_FLAG_INHERIT, 0);
  HANDLE nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
  std::wstring cmd = L"powershell -NoProfile -NonInteractive -ExecutionPolicy Bypass -File \"" + script.wstring() +
                     L"\" -Dol \"" + widen(dolPath) + L"\" -Out \"" + widen(outPath) + L"\" -Work \"" + work.wstring() + L"\"";
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  si.dwFlags = STARTF_USESTDHANDLES;
  si.hStdInput = nul;
  si.hStdOutput = writeEnd;
  si.hStdError = writeEnd;
  PROCESS_INFORMATION pi{};
  BOOL started = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
                                exeDir().wstring().c_str(), &si, &pi);
  CloseHandle(writeEnd);
  if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
  if (!started) {
    CloseHandle(readEnd);
    g_out->line("Cannot start PowerShell.");
    return false;
  }
  std::string pending;
  char buf[4096];
  DWORD n = 0;
  while (ReadFile(readEnd, buf, sizeof(buf), &n, nullptr) && n > 0) {
    pending.append(buf, n);
    for (size_t nl; (nl = pending.find('\n')) != std::string::npos; pending.erase(0, nl + 1)) g_out->line(pending.substr(0, nl));
  }
  if (!pending.empty()) g_out->line(pending);
  CloseHandle(readEnd);
  WaitForSingleObject(pi.hProcess, INFINITE);
  DWORD code = 1;
  GetExitCodeProcess(pi.hProcess, &code);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return code == 0;
}

const char* kScript = "make_module.ps1";
const char* kNeeds =
    "Compiling the game code failed. On Windows it needs Python 3 and the Visual Studio Build Tools (2022 or newer) "
    "with C++, Clang and CMake: see ";
#else
std::string shellQuote(const std::string& s) {
  std::string q = "'";
  for (char c : s) q += c == '\'' ? std::string("'\\''") : std::string(1, c);
  return q + "'";
}

// sh tools/make_module.sh <dol> <out> <work>, its stdout and stderr read line by line.
bool runScript(const std::filesystem::path& script, const std::string& dolPath, const std::string& outPath,
               const std::filesystem::path& work) {
  unsetenv("LD_PRELOAD");  // Steam's overlay libraries fill every tool's output with loader errors
  std::string cmd = "sh " + shellQuote(script.string()) + " " + shellQuote(dolPath) + " " + shellQuote(outPath) + " " +
                    shellQuote(work.string()) + " </dev/null 2>&1";
  FILE* p = popen(cmd.c_str(), "r");
  if (!p) {
    g_out->line("Cannot start sh.");
    return false;
  }
  std::string pending;
  char buf[4096];
  while (size_t n = fread(buf, 1, sizeof(buf), p)) {
    pending.append(buf, n);
    for (size_t nl; (nl = pending.find('\n')) != std::string::npos; pending.erase(0, nl + 1)) g_out->line(pending.substr(0, nl));
  }
  if (!pending.empty()) g_out->line(pending);
  int status = pclose(p);
  return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

const char* kScript = "make_module.sh";
const char* kNeeds = "Compiling the game code failed. It needs python3, which SteamOS and desktop Linux include: see ";
#endif

// BootOptions::buildModule: compiles without a window; on failure the end of its output and the
// reason are printed.
bool buildHeadless(const std::string& dolPath, const std::string& outPath) {
  namespace fs = std::filesystem;
  const fs::path script = exeDir() / "tools" / kScript;
  if (!fs::exists(script)) {
    printf("The setup files (tools/%s) are missing next to the game's program. Reinstall the game.\n", kScript);
    fflush(stdout);
    return false;
  }
  const fs::path work = fs::u8path(dolPath).parent_path();
  Output out;
#ifdef _WIN32
  out.log = _wfopen((work / "build.log").c_str(), L"w");
#else
  out.log = fopen((work / "build.log").c_str(), "w");
#endif
  g_out = &out;
  progress(0.02, "Reading the game code from your disc");
  bool ok = runScript(script, dolPath, outPath, work);
  if (out.log) fclose(out.log);
  g_out = nullptr;
  if (ok) return true;
  for (const std::string& l : out.tail) printf("%s\n", l.c_str());
  printf("%s%s\n", kNeeds, kHelp);
  fflush(stdout);
  return false;
}

}  // namespace

bool requested(int argc, char** argv) {
  for (int i = 1; i < argc; i++)
    if (!strcmp(argv[i], "--prepare")) return true;
  return false;
}

int run(int argc, char** argv, guest::BootOptions boot) {
  boot.rememberedDisc.clear();
  boot.findByName = false;
  boot.pickDisc = nullptr;
  boot.discOpened = nullptr;
  boot.showError = keepError;
  boot.buildModule = buildHeadless;
  boot.prepareOnly = true;
  progress(0, "Checking your disc");
  if (guest::bootFromArgs(argc, argv, &boot)) {
    // The launcher's pictures (recomp-hub.toml [artwork.prepared]) from the disc's title screen.
    progress(0.99, "Making the launcher's pictures");
    launcher_art::write(boot.userDir + "/launcher");
    progress(1, boot.alreadyBuilt ? "Already built" : "Game code compiled");
    return 0;
  }
  if (boot.wrongDisc) {
    printf("wrong-input game %s\n", flat(g_error.empty() ? "That is not NFL Blitz 2003 (USA) for the GameCube." : g_error).c_str());
    fflush(stdout);
    return 2;
  }
  if (!g_error.empty()) printf("%s\n", flat(g_error).c_str());
  fflush(stdout);
  return 1;
}

}  // namespace prepare
