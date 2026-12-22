// Runs child processes and streams their output line by line.
#pragma once

#include <atomic>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace launcher {

using Environment = std::map<std::string, std::string>;
using LineSink = std::function<void(const std::string&)>;

struct RunOptions {
  std::filesystem::path working_dir;
  const Environment* env = nullptr;  // null: inherit
  std::atomic<bool>* cancel = nullptr;
};

// Runs program with args (no shell). Returns the exit code, or -1 if it could not start.
int Run(const std::filesystem::path& program, const std::vector<std::string>& args, const RunOptions& opts,
        const LineSink& sink);

// Starts a program without waiting (for launching the game).
bool Launch(const std::filesystem::path& program, const std::vector<std::string>& args,
            const std::filesystem::path& working_dir);

// Current environment as a map.
Environment CurrentEnvironment();

// Searches PATH in env for an executable name ("cmake" finds cmake.exe on Windows).
std::filesystem::path FindInPath(const std::string& name, const Environment& env);

}  // namespace launcher
