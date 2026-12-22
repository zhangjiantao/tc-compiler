/* support_linux.cc - Linux implementation of the mechanism layer (tc::support,
 * see support.hh). Pure POSIX + self-contained SHA-256 (no external crypto deps).
 */
#include "support.hh"

#include "paths.hh"

#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

namespace tc::support {
namespace {

constexpr char kSep = '/';
Paths g_paths;

bool own_dir_fill(std::string &out) {
  Dl_info info;
  if (dladdr((void *)&module_dir, &info) == 0 || info.dli_fname == NULL)
    return false;
  const char *slash = strrchr(info.dli_fname, kSep);
  if (slash == NULL)
    return false;
  out.assign(info.dli_fname, slash - info.dli_fname + 1);
  return true;
}

std::string join(const char *dir, const char *name) {
  return std::string(dir) + kSep + name;
}

int path_join_buf(char *buf, size_t cap, const char *dir, const char *name) {
  int n = snprintf(buf, cap, "%s%c%s", dir, kSep, name);
  return (n > 0 && (size_t)n < cap) ? 0 : -1;
}

int make_dirs(const char *path) {
  char tmp[PATH_MAX];
  size_t n = strlen(path);
  if (n == 0 || n + 1 > sizeof tmp)
    return -1;
  memcpy(tmp, path, n + 1);
  for (char *p = tmp + 1; *p != '\0'; p++) {
    if (*p != kSep)
      continue;
    *p = '\0';
    if (mkdir(tmp, 0777) != 0 && errno != EEXIST)
      return -1;
    *p = kSep;
  }
  if (mkdir(tmp, 0777) != 0 && errno != EEXIST)
    return -1;
  return 0;
}

int ends_with_ci(const char *name, const char *ext) {
  size_t ln = strlen(name), le = strlen(ext);
  if (ln < le)
    return 0;
  const char *tail = name + ln - le;
  for (size_t i = 0; i < le; i++) {
    char a = tail[i], b = ext[i];
    if (a >= 'A' && a <= 'Z')
      a = (char)(a + 32);
    if (b >= 'A' && b <= 'Z')
      b = (char)(b + 32);
    if (a != b)
      return 0;
  }
  return 1;
}

/* Minimal self-contained SHA-256 (FIPS 180-4). */
struct Sha256 {
  uint32_t h[8] = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                   0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
  uint64_t bits = 0;
  uint8_t buf[64]{};
  size_t fill = 0;

  static uint32_t rotr(uint32_t x, unsigned n) {
    return (x >> n) | (x << (32u - n));
  }

  void block(const uint8_t b[64]) {
    static constexpr uint32_t k[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu,
        0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u, 0xd807aa98u, 0x12835b01u,
        0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u,
        0xc19bf174u, 0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
        0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau, 0x983e5152u,
        0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u,
        0x06ca6351u, 0x14292967u, 0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu,
        0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u,
        0xd6990624u, 0xf40e3585u, 0x106aa070u, 0x19a4c116u, 0x1e376c08u,
        0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu,
        0x682e6ff3u, 0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
        0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};
    uint32_t w[64];
    for (int i = 0; i < 16; ++i) {
      w[i] = (uint32_t(b[i * 4]) << 24) | (uint32_t(b[i * 4 + 1]) << 16) |
             (uint32_t(b[i * 4 + 2]) << 8) | uint32_t(b[i * 4 + 3]);
    }
    for (int i = 16; i < 64; ++i) {
      uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
      uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
      w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h[0], bb = h[1], c = h[2], d = h[3];
    uint32_t e = h[4], f = h[5], g = h[6], hh = h[7];
    for (int i = 0; i < 64; ++i) {
      uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
      uint32_t ch = (e & f) ^ ((~e) & g);
      uint32_t t1 = hh + S1 + ch + k[i] + w[i];
      uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
      uint32_t maj = (a & bb) ^ (a & c) ^ (bb & c);
      uint32_t t2 = S0 + maj;
      hh = g;
      g = f;
      f = e;
      e = d + t1;
      d = c;
      c = bb;
      bb = a;
      a = t1 + t2;
    }
    h[0] += a;
    h[1] += bb;
    h[2] += c;
    h[3] += d;
    h[4] += e;
    h[5] += f;
    h[6] += g;
    h[7] += hh;
  }

  void update(const uint8_t *p, size_t n) {
    bits += uint64_t(n) * 8u;
    while (n > 0) {
      size_t take = 64u - fill;
      if (take > n)
        take = n;
      memcpy(buf + fill, p, take);
      fill += take;
      p += take;
      n -= take;
      if (fill == 64) {
        block(buf);
        fill = 0;
      }
    }
  }

  void finish(uint8_t digest[32]) {
    buf[fill++] = 0x80u;
    if (fill > 56) {
      memset(buf + fill, 0, 64u - fill);
      block(buf);
      fill = 0;
    }
    memset(buf + fill, 0, 56u - fill);
    for (int i = 0; i < 8; ++i)
      buf[56 + i] = uint8_t((bits >> (56 - 8 * i)) & 0xFFu);
    block(buf);
    for (int i = 0; i < 8; ++i) {
      digest[i * 4 + 0] = uint8_t((h[i] >> 24) & 0xFFu);
      digest[i * 4 + 1] = uint8_t((h[i] >> 16) & 0xFFu);
      digest[i * 4 + 2] = uint8_t((h[i] >> 8) & 0xFFu);
      digest[i * 4 + 3] = uint8_t(h[i] & 0xFFu);
    }
  }
};

pthread_once_t g_load_once = PTHREAD_ONCE_INIT;
void *g_real = NULL;
char g_real_path[PATH_MAX];
const char *g_real_name = NULL;

void load_real_once() {
  std::string dir;
  if (!own_dir_fill(dir))
    return;
  snprintf(g_real_path, sizeof g_real_path, "%s%s", dir.c_str(), g_real_name);
  g_real = dlopen(g_real_path, RTLD_NOW | RTLD_LOCAL);
}

} // namespace

std::string module_dir() { return tc::config::module_dir(); }

void *load_real(const char *real_name) {
  if (real_name == NULL || real_name[0] == '\0')
    return NULL;
  g_real_name = real_name;
  pthread_once(&g_load_once, load_real_once);
  return g_real;
}

void *module_symbol(void *handle, const char *name) {
  if (handle == NULL || name == NULL)
    return NULL;
  return dlsym(handle, name);
}

long next_seq() {
  static long g_seq = 0;
  static pthread_mutex_t seq_lock = PTHREAD_MUTEX_INITIALIZER;
  pthread_mutex_lock(&seq_lock);
  long v = ++g_seq;
  pthread_mutex_unlock(&seq_lock);
  return v;
}

void init(const Paths &p) { g_paths = p; }
const Paths &paths() { return g_paths; }

int ensure_dir(const char *dir) {
  if (dir == NULL || dir[0] == '\0')
    return -1;
  return make_dirs(dir);
}

int write_file(const char *dir, const char *name, const void *data,
               size_t len) {
  if (dir == NULL || name == NULL || (data == NULL && len != 0))
    return -1;
  if (make_dirs(dir) != 0)
    return -1;

  char path[PATH_MAX];
  if (path_join_buf(path, sizeof path, dir, name) != 0)
    return -1;

  FILE *f = fopen(path, "wb");
  if (f == NULL)
    return -1;
  size_t wrote = (len == 0) ? 0 : fwrite(data, 1, len, f);
  int bad = ferror(f) != 0;
  if (fclose(f) != 0)
    bad = 1;
  return (bad || wrote != len) ? -1 : 0;
}

int file_missing(const char *dir, const char *name) {
  if (dir == NULL || name == NULL)
    return 1;
  char path[PATH_MAX];
  if (path_join_buf(path, sizeof path, dir, name) != 0)
    return 1;
  return access(path, F_OK) == 0 ? 0 : 1;
}

int append_line(const char *dir, const char *name, const char *line) {
  if (dir == NULL || name == NULL || line == NULL)
    return -1;
  if (make_dirs(dir) != 0)
    return -1;

  char path[PATH_MAX];
  if (path_join_buf(path, sizeof path, dir, name) != 0)
    return -1;

  FILE *f = fopen(path, "a");
  if (f == NULL)
    return -1;
  int bad = fprintf(f, "%s\n", line) < 0;
  if (fclose(f) != 0)
    bad = 1;
  return bad ? -1 : 0;
}

int dump(const char *tag, const char *ext, const void *p, long long n,
         long seq) {
  if (p == NULL || n <= 0 || n > (64LL << 20) || g_paths.dump_dir.empty())
    return 0;
  if (make_dirs(g_paths.dump_dir.c_str()) != 0)
    return 0;
  char digits[16];
  snprintf(digits, sizeof digits, "%03ld", seq);
  const std::string full =
      join(g_paths.dump_dir.c_str(),
           (std::string("hook_") + tag + "_" + digits + ext).c_str());
  FILE *f = fopen(full.c_str(), "wb");
  if (f == NULL)
    return 0;
  size_t wrote = fwrite(p, 1, (size_t)n, f);
  int bad = ferror(f) != 0;
  if (fclose(f) != 0)
    bad = 1;
  return (!bad && wrote == (size_t)n) ? 1 : 0;
}

static log_tap g_log_tap = nullptr;

void set_log_tap(log_tap tap) { g_log_tap = tap; }

void log_line(long seq, const char *payload) {
  if (payload == NULL || g_paths.log_dir.empty())
    return;

  char tm32[32];
  time_t now = time(NULL);
  struct tm tmv;
  localtime_r(&now, &tmv);
  strftime(tm32, sizeof tm32, "%H:%M:%S", &tmv);

  char line[320];
  int n = snprintf(line, sizeof line, "%s-%03ld-%s", tm32, seq, payload);
  if (n <= 0 || (size_t)n >= sizeof line)
    return;
  for (int i = 0; i < n; ++i) {
    if (line[i] == '\t')
      line[i] = ' ';
  }
  append_line(g_paths.log_dir.c_str(), "hook.log", line);
  if (g_log_tap != NULL)
    g_log_tap(line);
}

void log(long seq, const char *event, const char *kv) {
  char payload[320];
  if (kv != NULL && kv[0] != '\0')
    snprintf(payload, sizeof payload, "%-4s %s", event, kv);
  else
    snprintf(payload, sizeof payload, "%-4s", event);
  log_line(seq, payload);
}

void sha256_hex(const void *data, size_t len, char *out) {
  if (data == NULL || len == 0 || len > (64LL << 20))
    return;
  static const char *hex = "0123456789abcdef";
  Sha256 ctx;
  ctx.update(static_cast<const uint8_t *>(data), len);
  uint8_t digest[32];
  ctx.finish(digest);
  for (int i = 0; i < 32; ++i) {
    out[i * 2] = hex[digest[i] >> 4];
    out[i * 2 + 1] = hex[digest[i] & 0x0F];
  }
  out[64] = '\0';
}

void purge_captures(const char *dir) {
  if (dir == NULL || dir[0] == '\0')
    return;
  DIR *d = opendir(dir);
  if (d == NULL)
    return;
  struct dirent *e;
  while ((e = readdir(d)) != NULL) {
    if (e->d_type == DT_DIR)
      continue;
    if (strcmp(e->d_name, "hook.log") != 0 &&
        strcmp(e->d_name, "setup.log") != 0 &&
        !ends_with_ci(e->d_name, ".si") &&
        !ends_with_ci(e->d_name, ".bin") && !ends_with_ci(e->d_name, ".tsv") &&
        !ends_with_ci(e->d_name, ".ll"))
      continue;
    char path[PATH_MAX];
    if (path_join_buf(path, sizeof path, dir, e->d_name) != 0)
      continue;
    unlink(path);
  }
  closedir(d);
}

int pin_current_thread_to_pcores() { return 0; }

} // namespace tc::support
