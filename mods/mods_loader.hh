/* mods_loader.hh - platform loading primitives (one impl per platform).
 * Only open / symbol / self dir / list; validation, conflict checks and the
 * dispatch tables live in mods_engine.cc.
 * No std::filesystem: this compiles into the minimal shell, and list ordering
 * must be deterministic (first loaded wins, reproducible logs). */
#pragma once

#include <string>
#include <vector>

namespace tc::mods {

class Loader {
public:
  /* Plugin suffix: .dll on Windows, .dylib elsewhere. */
#if defined(_WIN32)
  static constexpr const char *kSuffix = ".dll";
  static constexpr char kSep = '\\';
#elif defined(__APPLE__)
  static constexpr const char *kSuffix = ".dylib";
  static constexpr char kSep = '/';
#else
  static constexpr const char *kSuffix = ".so";
  static constexpr char kSep = '/';
#endif

  /* Returns nullptr on failure (caller logs name and reason). */
  static void *open(const char *path);
  static void *symbol(void *handle, const char *name);
  static void close(void *handle);

  /* Directory of this module (the deployed dylib/dll), no trailing separator; empty if unknown. */
  static std::string self_dir();

  /* Subdirectories of dir (no . / ..), sorted by name; empty if unreadable.
     * Layout: <this dir>/mods/<hex begin>-<hex end>-<name>/<name>.dylib; one level
     * only. Naming and validation: mods_abi.h / mods_engine.cc. */
  static std::vector<std::string> list_dirs(const std::string &dir);

  /* Files in dir ending with kSuffix, sorted by full path; empty if unreadable. */
  static std::vector<std::string> list(const std::string &dir);

  /* Join dir and name (handles separators). */
  static std::string join(const std::string &dir, const std::string &name);

  /* File name without directory; logs show only the base name. */
  static std::string base_name(const std::string &path);
};

} // namespace tc::mods