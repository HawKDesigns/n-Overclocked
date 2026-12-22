#include "proc_runner.h"

#include <cstdio>
#include <cstdlib>
#include <sstream>

#if defined(_WIN32)
#include <windows.h>
#else
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace launcher {

namespace fs = std::filesystem;

#if defined(_WIN32)

namespace {

std::wstring Widen(const std::string& s) {
  if (s.empty()) return {};
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
  std::wstring w(size_t(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
  return w;
}

std::string Narrow(const std::wstring& w) {
  if (w.empty()) return {};
  int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
  std::string s(size_t(n), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
  return s;
}

// Quotes one argument for CreateProcess the way CommandLineToArgvW reads it.
std::wstring Quote(const std::wstring& a) {
  if (!a.empty() && a.find_first_of(L" \t\"") == std::wstring::npos) return a;
  std::wstring o = L"\"";
  size_t bs = 0;
  for (wchar_t c : a) {
    if (c == L'\\') {
      ++bs;
    } else if (c == L'"') {
      o.append(bs * 2 + 1, L'\\');
      o += c;
      bs = 0;
    } else {
      o.append(bs, L'\\');
      o += c;
      bs = 0;
    }
  }
  o.append(bs * 2, L'\\');
  o += L'"';
  return o;
}

std::wstring BuildCommandLine(const fs::path& program, const std::vector<std::string>& args) {
  std::wstring cmd = Quote(program.wstring());
  for (auto& a : args) cmd += L" " + Quote(Widen(a));
  return cmd;
}

std::wstring BuildEnvBlock(const Environment& env) {
  std::wstring block;
  for (auto& [k, v] : env) block += Widen(k) + L"=" + Widen(v) + L'\0';
  block += L'\0';
  return block;
}

}  // namespace

int Run(const fs::path& program, const std::vector<std::string>& args, const RunOptions& opts, const LineSink& sink) {
  SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
  HANDLE rd = nullptr, wr = nullptr;
  if (!CreatePipe(&rd, &wr, &sa, 0)) return -1;
  SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);

  STARTUPINFOW si{};
  si.cb = sizeof(si);
  si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
  si.wShowWindow = SW_HIDE;
  si.hStdOutput = wr;
  si.hStdError = wr;
  si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
  PROCESS_INFORMATION pi{};
  std::wstring cmd = BuildCommandLine(program, args);
  std::wstring env = opts.env ? BuildEnvBlock(*opts.env) : std::wstring();
  std::wstring cwd = opts.working_dir.wstring();
  BOOL ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT,
                           opts.env ? env.data() : nullptr, cwd.empty() ? nullptr : cwd.c_str(), &si, &pi);
  CloseHandle(wr);
  if (!ok) {
    CloseHandle(rd);
    sink("failed to start " + program.string());
    return -1;
  }
  std::string pending;
  char buf[4096];
  DWORD got = 0;
  while (ReadFile(rd, buf, sizeof(buf), &got, nullptr) && got > 0) {
    pending.append(buf, got);
    size_t nl;
    while ((nl = pending.find('\n')) != std::string::npos) {
      std::string line = pending.substr(0, nl);
      if (!line.empty() && line.back() == '\r') line.pop_back();
      sink(line);
      pending.erase(0, nl + 1);
    }
    if (opts.cancel && opts.cancel->load()) {
      TerminateProcess(pi.hProcess, 1);
      break;
    }
  }
  if (!pending.empty()) sink(pending);
  WaitForSingleObject(pi.hProcess, INFINITE);
  DWORD code = 1;
  GetExitCodeProcess(pi.hProcess, &code);
  CloseHandle(pi.hProcess);
  CloseHandle(pi.hThread);
  CloseHandle(rd);
  return int(code);
}

bool Launch(const fs::path& program, const std::vector<std::string>& args, const fs::path& working_dir) {
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  std::wstring cmd = BuildCommandLine(program, args);
  std::wstring cwd = working_dir.wstring();
  if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, cwd.c_str(), &si, &pi)) return false;
  CloseHandle(pi.hProcess);
  CloseHandle(pi.hThread);
  return true;
}

Environment CurrentEnvironment() {
  Environment env;
  wchar_t* block = GetEnvironmentStringsW();
  for (wchar_t* p = block; *p; p += wcslen(p) + 1) {
    std::wstring e = p;
    auto eq = e.find(L'=', 1);
    if (eq == std::wstring::npos) continue;
    env[Narrow(e.substr(0, eq))] = Narrow(e.substr(eq + 1));
  }
  FreeEnvironmentStringsW(block);
  return env;
}

fs::path FindInPath(const std::string& name, const Environment& env) {
  std::string path;
  for (auto& [k, v] : env)
    if (_stricmp(k.c_str(), "PATH") == 0) path = v;
  std::stringstream ss(path);
  std::string dir;
  while (std::getline(ss, dir, ';')) {
    if (dir.empty()) continue;
    for (const char* ext : {".exe", ".cmd", ".bat", ""}) {
      fs::path p = fs::path(Widen(dir)) / (name + ext);
      std::error_code ec;
      if (fs::is_regular_file(p, ec)) return p;
    }
  }
  return {};
}

#else  // POSIX (development builds of the launcher)

int Run(const fs::path& program, const std::vector<std::string>& args, const RunOptions& opts, const LineSink& sink) {
  int fds[2];
  if (pipe(fds) != 0) return -1;
  posix_spawn_file_actions_t fa;
  posix_spawn_file_actions_init(&fa);
  posix_spawn_file_actions_adddup2(&fa, fds[1], 1);
  posix_spawn_file_actions_adddup2(&fa, fds[1], 2);
  posix_spawn_file_actions_addclose(&fa, fds[0]);
  if (!opts.working_dir.empty()) posix_spawn_file_actions_addchdir_np(&fa, opts.working_dir.c_str());
  std::vector<std::string> argv_s{program.string()};
  argv_s.insert(argv_s.end(), args.begin(), args.end());
  std::vector<char*> argv;
  for (auto& a : argv_s) argv.push_back(a.data());
  argv.push_back(nullptr);
  std::vector<std::string> env_s;
  std::vector<char*> envp;
  if (opts.env) {
    for (auto& [k, v] : *opts.env) env_s.push_back(k + "=" + v);
    for (auto& e : env_s) envp.push_back(e.data());
    envp.push_back(nullptr);
  }
  pid_t pid;
  int rc = posix_spawnp(&pid, program.c_str(), &fa, nullptr, argv.data(), opts.env ? envp.data() : environ);
  posix_spawn_file_actions_destroy(&fa);
  close(fds[1]);
  if (rc != 0) {
    close(fds[0]);
    sink("failed to start " + program.string());
    return -1;
  }
  std::string pending;
  char buf[4096];
  ssize_t got;
  while ((got = read(fds[0], buf, sizeof(buf))) > 0) {
    pending.append(buf, size_t(got));
    size_t nl;
    while ((nl = pending.find('\n')) != std::string::npos) {
      sink(pending.substr(0, nl));
      pending.erase(0, nl + 1);
    }
    if (opts.cancel && opts.cancel->load()) {
      kill(pid, SIGTERM);
      break;
    }
  }
  if (!pending.empty()) sink(pending);
  close(fds[0]);
  int status = 0;
  waitpid(pid, &status, 0);
  return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
}

bool Launch(const fs::path& program, const std::vector<std::string>& args, const fs::path& working_dir) {
  pid_t pid = fork();
  if (pid != 0) return pid > 0;
  if (!working_dir.empty() && chdir(working_dir.c_str()) != 0) _exit(1);
  std::vector<std::string> argv_s{program.string()};
  argv_s.insert(argv_s.end(), args.begin(), args.end());
  std::vector<char*> argv;
  for (auto& a : argv_s) argv.push_back(a.data());
  argv.push_back(nullptr);
  execv(program.c_str(), argv.data());
  _exit(127);
}

Environment CurrentEnvironment() {
  Environment env;
  for (char** e = environ; *e; ++e) {
    std::string s = *e;
    auto eq = s.find('=');
    if (eq != std::string::npos) env[s.substr(0, eq)] = s.substr(eq + 1);
  }
  return env;
}

fs::path FindInPath(const std::string& name, const Environment& env) {
  auto it = env.find("PATH");
  if (it == env.end()) return {};
  std::stringstream ss(it->second);
  std::string dir;
  while (std::getline(ss, dir, ':')) {
    fs::path p = fs::path(dir) / name;
    if (access(p.c_str(), X_OK) == 0) return p;
  }
  return {};
}

#endif

}  // namespace launcher
