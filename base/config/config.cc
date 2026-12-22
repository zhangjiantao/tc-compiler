/* config.cc - see config.hh; also implements paths.hh. */
#include "config.hh"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <mutex>
#include <string>
#include <utility>

#include "paths.hh"

/* clang-format off */
#if defined(_WIN32)
#include <windows.h>
#elif defined(__APPLE__)
#include <dlfcn.h>
#include <mach-o/dyld.h>
#elif defined(__linux__)
#include <dlfcn.h>
#include <unistd.h>
#endif
/* clang-format on */

namespace tc::config {
namespace {

constexpr std::size_t kKeyCap = 160; /* "section.key" */
constexpr std::size_t kEnvCap = 96;  /* "TC_<SECTION>_<KEY>" */
constexpr std::size_t kPathCap = 1024;
constexpr std::size_t kLineCap = 1024;
constexpr std::size_t kSectionCap = 64;

constexpr char to_lower(char c) noexcept {
  return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + 32) : c;
}

constexpr char to_upper(char c) noexcept {
  return (c >= 'a' && c <= 'z') ? static_cast<char>(c - 32) : c;
}

bool eq_nocase(std::string_view a, std::string_view b) noexcept {
  if (a.size() != b.size())
    return false;
  for (std::size_t i = 0; i < a.size(); ++i) {
    if (to_lower(a[i]) != to_lower(b[i]))
      return false;
  }
  return true;
}

bool is_space(char c) noexcept {
  return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

std::string_view trim(std::string_view s) noexcept {
  std::size_t b = 0, e = s.size();
  while (b < e && is_space(s[b]))
    ++b;
  while (e > b && is_space(s[e - 1]))
    --e;
  return s.substr(b, e - b);
}

/* Strip matching outer quotes, like Win32 GetPrivateProfileString. */
std::string_view unquote(std::string_view v) noexcept {
  if (v.size() >= 2) {
    const char a = v.front(), b = v.back();
    if ((a == '"' && b == '"') || (a == '\'' && b == '\''))
      return v.substr(1, v.size() - 2);
  }
  return v;
}

/* Parse 1/on/true or 0/off/false; unknown values do not match. */
bool parse_bool(std::string_view v, bool *out) noexcept {
  if (eq_nocase(v, "1") || eq_nocase(v, "on") || eq_nocase(v, "true")) {
    *out = true;
    return true;
  }
  if (eq_nocase(v, "0") || eq_nocase(v, "off") || eq_nocase(v, "false")) {
    *out = false;
    return true;
  }
  return false;
}

/* Write lowercase "section.key" into out; case-insensitive like Win32 INI. */
bool make_key(char *out, std::size_t cap, std::string_view section,
              std::string_view key) noexcept {
  if (out == nullptr || cap == 0 || section.empty() || key.empty())
    return false;
  std::size_t n = 0;
  auto put = [&](char c) {
    if (n + 1 >= cap)
      return false;
    out[n++] = c;
    return true;
  };
  for (char c : section) {
    if (c == 0 || !put(to_lower(c)))
      return false;
  }
  if (!put('.'))
    return false;
  for (char c : key) {
    if (c == 0 || !put(to_lower(c)))
      return false;
  }
  out[n] = 0;
  return true;
}

/* Executable directory (no trailing separator), UTF-8; false if unavailable.
 * Windows uses the wide API to handle non-ANSI install paths. */
bool exe_dir(char *out, std::size_t cap) noexcept {
#if defined(_WIN32)
  wchar_t wdir[kPathCap];
  const DWORD n =
      ::GetModuleFileNameW(nullptr, wdir, static_cast<DWORD>(kPathCap));
  if (n == 0 || n >= kPathCap)
    return false;
  wchar_t *p = std::wcsrchr(wdir, L'\\');
  wchar_t *fwd = std::wcsrchr(wdir, L'/');
  if (fwd != nullptr && (p == nullptr || fwd > p))
    p = fwd;
  if (p == nullptr)
    return false;
  *p = 0;
  return ::WideCharToMultiByte(CP_UTF8, 0, wdir, -1, out, static_cast<int>(cap),
                               nullptr, nullptr) > 0;
#elif defined(__APPLE__)
  std::uint32_t size = static_cast<std::uint32_t>(cap);
  if (_NSGetExecutablePath(out, &size) != 0)
    return false;
  char *p = std::strrchr(out, '/');
  if (p == nullptr)
    return false;
  *p = 0;
  return true;
#elif defined(__linux__)
  const ssize_t n = ::readlink("/proc/self/exe", out, cap - 1);
  if (n <= 0 || static_cast<std::size_t>(n) >= cap)
    return false;
  out[n] = 0;
  char *p = std::strrchr(out, '/');
  if (p == nullptr)
    return false;
  *p = 0;
  return true;
#else
  (void)out;
  (void)cap;
  return false;
#endif
}

/* Open ini read-only; use _wfopen on Windows for UTF-8 paths. */
std::FILE *fopen_read(const char *path) noexcept {
  if (path == nullptr || path[0] == 0)
    return nullptr;
#if defined(_WIN32)
  wchar_t wpath[kPathCap];
  if (::MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath,
                            static_cast<int>(kPathCap)) <= 0) {
    return nullptr;
  }
  return ::_wfopen(wpath, L"rb");
#else
  return std::fopen(path, "rb");
#endif
}

} // namespace

namespace {

/* Write uppercase TC_<SECTION>_<KEY> into out; false if invalid or too long. */
bool env_name(char *out, std::size_t cap, std::string_view section,
              std::string_view key) noexcept {
  std::size_t n = 0;
  auto put = [&](char c) {
    if (n + 1 >= cap)
      return false;
    out[n++] = c;
    return true;
  };
  const char prefix[] = {'T', 'C', '_'};
  for (char c : prefix) {
    if (!put(c))
      return false;
  }
  for (char c : section) {
    if (c == 0 || !put(to_upper(c)))
      return false;
  }
  if (!put('_'))
    return false;
  for (char c : key) {
    if (c == 0 || !put(to_upper(c)))
      return false;
  }
  out[n] = 0;
  return true;
}

} // namespace

/* ---------------------------------------------------------------- singleton */

Config &Config::instance() {
  /* Function-local static: first load happens in compile(), not DllMain. */
  static Config c;
  return c;
}

Config::Config() {
  resolve_ini_path();
  load_ini();
}

void Config::resolve_ini_path() {
  /* Offline harness pins the ini via -DOPT_INI; otherwise use exe dir. */
#ifdef OPT_INI
  if (OPT_INI[0] != 0) {
    path_ = OPT_INI;
    return;
  }
#endif
  char dir[kPathCap];
  if (!exe_dir(dir, sizeof dir))
    return; /* unavailable -> empty path -> all keys missing */
  path_ = dir;
  path_ += '/';
  path_ += "opt.ini";
}

void Config::load_ini() {
  std::map<std::string, std::string, std::less<>> fresh;

  std::FILE *f = fopen_read(path_.c_str());
  if (f != nullptr) {
    char section[kSectionCap] = {};
    char line[kLineCap];
    while (std::fgets(line, static_cast<int>(sizeof line), f) != nullptr) {
      const std::string_view s =
          trim(std::string_view(line, std::strlen(line)));
      if (s.empty() || s[0] == ';' || s[0] == '#')
        continue;

      if (s[0] == '[') {
        const std::size_t close = s.find(']');
        if (close == std::string_view::npos)
          continue;
        const std::string_view name = trim(s.substr(1, close - 1));
        std::size_t n = name.size();
        if (n >= sizeof section)
          n = sizeof section - 1;
        std::memcpy(section, name.data(), n);
        section[n] = 0;
        continue;
      }

      const std::size_t eq = s.find('=');
      if (eq == std::string_view::npos || section[0] == 0)
        continue;
      const std::string_view key = trim(s.substr(0, eq));
      const std::string_view val = unquote(trim(s.substr(eq + 1)));
      if (key.empty())
        continue;

      char kbuf[kKeyCap];
      if (!make_key(kbuf, sizeof kbuf, section, key))
        continue;
      fresh.emplace(kbuf, std::string(val)); /* duplicate keys: first wins */
    }
    std::fclose(f);
  }

  /* insert_mode_step and gsa are mutually exclusive; force gsa off in ini. */
  {
    const auto it = fresh.find("opt.insert_mode_step");
    bool step = false;
    if (it != fresh.end() && parse_bool(it->second, &step) && step)
      fresh["opt.gsa"] = "off";
  }

  std::lock_guard<std::mutex> lk(mu_);
  ini_.swap(fresh);
}

void Config::reload() { load_ini(); }

/* ---------------------------------------------------------------- queries */

bool Config::get_bool(std::string_view section, std::string_view key) const {
  char kbuf[kKeyCap];
  if (!make_key(kbuf, sizeof kbuf, section, key))
    return false;
  const std::string_view k(kbuf, std::strlen(kbuf));

  {
    std::lock_guard<std::mutex> lk(mu_);
    const auto it = set_bool_.find(k);
    if (it != set_bool_.end())
      return it->second;
  }

  char ename[kEnvCap];
  if (env_name(ename, sizeof ename, section, key)) {
    if (const char *v = std::getenv(ename); v != nullptr && v[0] != 0) {
      bool b = false;
      if (parse_bool(trim(std::string_view(v, std::strlen(v))), &b))
        return b;
    }
  }

  std::lock_guard<std::mutex> lk(mu_);
  const auto it = ini_.find(k);
  if (it != ini_.end()) {
    bool b = false;
    if (parse_bool(it->second, &b))
      return b;
  }
  return false; /* missing = off */
}

void Config::set_bool(std::string_view section, std::string_view key, bool v) {
  char kbuf[kKeyCap];
  if (!make_key(kbuf, sizeof kbuf, section, key))
    return;
  std::lock_guard<std::mutex> lk(mu_);
  set_bool_[std::string(kbuf, std::strlen(kbuf))] = v;
}

std::string_view Config::get_string(std::string_view section,
                                    std::string_view key) const {
  char kbuf[kKeyCap];
  if (!make_key(kbuf, sizeof kbuf, section, key))
    return {};
  const std::string_view k(kbuf, std::strlen(kbuf));

  {
    std::lock_guard<std::mutex> lk(mu_);
    const auto it = set_str_.find(k);
    if (it != set_str_.end())
      return it->second;
  }

  char ename[kEnvCap];
  if (env_name(ename, sizeof ename, section, key)) {
    if (const char *v = std::getenv(ename); v != nullptr && v[0] != 0) {
      return trim(std::string_view(v, std::strlen(v)));
    }
  }

  std::lock_guard<std::mutex> lk(mu_);
  const auto it = ini_.find(k);
  if (it != ini_.end())
    return it->second;
  return {}; /* missing = empty */
}

void Config::set_string(std::string_view section, std::string_view key,
                        std::string_view v) {
  char kbuf[kKeyCap];
  if (!make_key(kbuf, sizeof kbuf, section, key))
    return;
  std::lock_guard<std::mutex> lk(mu_);
  set_str_[std::string(kbuf, std::strlen(kbuf))] = std::string(v);
}

/* ---------------------------------------------------------------- typed */

bool Config::compiler_on() const { return get_bool("core", "compiler"); }

void Config::set_compiler_on(bool v) { set_bool("core", "compiler", v); }

const std::string &Config::ini_path() const noexcept { return path_; }

/* ---------------------------------------------------------------- module / dump paths */

std::string module_dir() {
#if defined(_WIN32)
  /* FROM_ADDRESS needs an in-module address; use this function as anchor. */
  static const std::string cached = [] {
    HMODULE self = nullptr;
    if (!::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                  GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                              (LPCWSTR)(void *)&module_dir, &self)) {
      return std::string();
    }
    wchar_t wpath[kPathCap];
    const DWORD n = ::GetModuleFileNameW(self, wpath, kPathCap);
    if (n == 0 || n >= kPathCap)
      return std::string();
    wchar_t *p = std::wcsrchr(wpath, L'\\');
    wchar_t *fwd = std::wcsrchr(wpath, L'/');
    if (fwd != nullptr && (p == nullptr || fwd > p))
      p = fwd;
    if (p == nullptr)
      return std::string();
    p[1] = 0; /* keep trailing separator */
    char utf8[kPathCap];
    if (::WideCharToMultiByte(CP_UTF8, 0, wpath, -1, utf8,
                              static_cast<int>(sizeof utf8), nullptr,
                              nullptr) <= 0) {
      return std::string();
    }
    return std::string(utf8);
  }();
  return cached;
#elif defined(__APPLE__) || defined(__linux__)
  /* dladdr returns the loaded path, valid after deployment. */
  static const std::string cached = [] {
    Dl_info info{};
    if (dladdr((void *)&module_dir, &info) == 0 || info.dli_fname == nullptr)
      return std::string();
    const std::string path(info.dli_fname);
    const std::size_t slash = path.find_last_of('/');
    if (slash == std::string::npos)
      return std::string();
    return path.substr(0, slash + 1);
  }();
  return cached;
#else
  return std::string();
#endif
}

namespace {
std::mutex g_dump_mu;
std::string g_dump_override;
} // namespace

std::string dump_dir() {
  std::lock_guard<std::mutex> lk(g_dump_mu);
  if (!g_dump_override.empty())
    return g_dump_override;
  const std::string dir = module_dir();
  return dir.empty() ? std::string("compile") : dir + "compile";
}

void set_dump_dir(std::string dir) {
  std::lock_guard<std::mutex> lk(g_dump_mu);
  g_dump_override = std::move(dir);
}

} // namespace tc::config
