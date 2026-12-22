/* lazy_plat_linux.cc - deferred compile platform primitives (Linux x86_64). */
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include <atomic>

#include "imgui_hook.hh"
#include "lazy_plat.hh"
#include "support.hh"

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static char g_log_dir[1024];

void lazy_plat_lock(void) { pthread_mutex_lock(&g_lock); }
void lazy_plat_unlock(void) { pthread_mutex_unlock(&g_lock); }

void lazy_plat_log(int32_t seq, const char *event, const char *kv) {
#ifndef TC_NO_CAPTURE
  char tm32[32];
  time_t now = time(NULL);
  struct tm tmv;
  localtime_r(&now, &tmv);
  strftime(tm32, sizeof tm32, "%H:%M:%S", &tmv);
  char line[320];
  int n = snprintf(line, sizeof line, "%s-%03d-%-4s %s", tm32, (int)seq,
                   event ? event : "", kv ? kv : "");
  if (n <= 0 || (size_t)n >= sizeof line)
    return;
  if (g_log_dir[0])
    support::append_line(g_log_dir, "hook.log", line);
  tc_ig_log_tap(line);
#else
  (void)seq;
  (void)event;
  (void)kv;
#endif
}

void lazy_plat_set_log_dir(const char *dir) {
  if (dir && *dir)
    snprintf(g_log_dir, sizeof g_log_dir, "%s", dir);
}

/* Check readability by scanning /proc/self/maps for consecutive readable VMAs. */
int lazy_plat_mem_readable(const void *p, size_t n) {
  if (!p || n == 0)
    return 0;
  FILE *f = fopen("/proc/self/maps", "r");
  if (!f)
    return 0;
  uintptr_t cur = (uintptr_t)p;
  const uintptr_t end = cur + n;
  if (end < cur) {
    fclose(f);
    return 0;
  }
  char line[512];
  while (fgets(line, sizeof line, f)) {
    unsigned long long lo = 0, hi = 0;
    char perms[8] = {0};
    if (sscanf(line, "%llx-%llx %7s", &lo, &hi, perms) != 3)
      continue;
    if (hi <= cur)
      continue;
    if (lo > cur) {
      fclose(f);
      return 0;
    }
    if (perms[0] != 'r') {
      fclose(f);
      return 0;
    }
    if (hi >= end) {
      fclose(f);
      return 1;
    }
    cur = (uintptr_t)hi;
  }
  fclose(f);
  return 0;
}

void *lazy_plat_alloc_exec(const void *src, size_t n, size_t *out_len) {
  const size_t page = (size_t)sysconf(_SC_PAGESIZE);
  const size_t len = (n + page - 1) & ~(page - 1);
  if (len == 0)
    return NULL;
  void *p = mmap(NULL, len, PROT_READ | PROT_WRITE | PROT_EXEC,
                 MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (p == MAP_FAILED)
    return NULL;
  memcpy(p, src, n);
  *out_len = len;
  return p;
}

void lazy_plat_free_exec(void *p, size_t len) {
  if (p && len)
    munmap(p, len);
}

static void linux_stub_exit_thread(void) { pthread_exit(NULL); }

/* x86_64 SysV stub (32 bytes):
 *   48 83 E4 F0     and  rsp, -16
 *   48 B8 <addr>    mov  rax, bridge
 *   FF D0           call rax
 *   31 FF           xor  edi, edi
 *   48 B8 <addr>    mov  rax, linux_stub_exit_thread
 *   FF D0           call rax
 *   0F 0B           ud2
 */
#define LAZY_STUB_CODE_LEN_LINUX 32

static std::atomic<int> g_stub_built{0};

size_t lazy_plat_stub_code_len(void) { return LAZY_STUB_CODE_LEN_LINUX; }

void lazy_plat_ensure_stub(unsigned char *buf, void *bridge_fn) {
  int expected = 0;
  if (!g_stub_built.compare_exchange_strong(expected, 1)) {
    while (g_stub_built.load() != 2)
      usleep(100);
    return;
  }

  unsigned char *p = buf + 8;
  void *bridge_addr = bridge_fn;
  void *exit_addr = (void *)&linux_stub_exit_thread;

  *p++ = 0x48;
  *p++ = 0x83;
  *p++ = 0xE4;
  *p++ = 0xF0; /* and rsp, -16 */
  *p++ = 0x48;
  *p++ = 0xB8;
  memcpy(p, &bridge_addr, 8);
  p += 8; /* mov rax, bridge */
  *p++ = 0xFF;
  *p++ = 0xD0; /* call rax */
  *p++ = 0x31;
  *p++ = 0xFF; /* xor edi, edi */
  *p++ = 0x48;
  *p++ = 0xB8;
  memcpy(p, &exit_addr, 8);
  p += 8; /* mov rax, linux_stub_exit_thread */
  *p++ = 0xFF;
  *p++ = 0xD0; /* call rax */
  *p++ = 0x0F;
  *p++ = 0x0B; /* ud2 */

  const unsigned long long total = 8ull + LAZY_STUB_CODE_LEN_LINUX;
  const unsigned long long header = total | (1ull << 62);
  memcpy(buf, &header, 8);

  g_stub_built.store(2);
}

void lazy_plat_exit_thread(void) { pthread_exit(NULL); }

void lazy_plat_sleep_1ms(void) { usleep(1000); }

int lazy_plat_pin_pcores(void) { return 0; }

void lazy_plat_fail_notify(void) {}

void *lazy_plat_src_raw(char *base, int64_t len, lazy_nimstr *fake) {
  (void)len;
  (void)fake;
  return base;
}
