/* compile_hook_linux.cc - Linux x86_64 drop-in libcompile.so wrapper.
 *
 * Exports the exact 7 symbols expected by native Linux Turing Complete:
 *   compile, NimMain, NimDestroyGlobals, c_get_memory,
 *   c_get_persistent_memory, c_free_memory, c_jit
 *
 * The 6 runtime/memory symbols forward straight to libcompile_real.so in the
 * same directory. compile() routes through tc-compiler's full optimization
 * pipeline (DCE, GSA/STV, LCM, FDP, hot_cycle, mods MMIO, lazy bridge) or
 * forwards to libcompile_real.so according to opt.ini / TC_* env.
 */
#include <limits.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <optional>
#include <string>
#include <string_view>

#include "backend.hh"
#include "build_status.hh"
#include "config.hh"
#include "game_result.hh"
#include "imgui_hook.hh"
#include "lazy_bridge.hh"
#include "log_view.hh"
#include "mods_engine.hh"
#include "paths.hh"
#include "recompile.hh"
#include "rewrite/pass_manager.hh"
#include "simplexc_core.hh"
#include "source_gate.hh"
#include "support.hh"
#include "toolbox_view.hh"

#define REAL_NAME "libcompile_real.so"
#define SEQ_SCAN_LIMIT (64 * 1024 * 1024)
#define TC_EXPORT extern "C" __attribute__((visibility("default")))

typedef void (*fn_void_t)(void);
typedef void *(*fn_alloc_t)(int64_t);
typedef void (*fn_free_t)(void *, uint32_t);
typedef void (*fn_jit_t)(void *);

static tc_compile_fn g_real = NULL;
static fn_void_t g_real_nim_main = NULL;
static fn_void_t g_real_nim_destroy = NULL;
static fn_alloc_t g_real_get_mem = NULL;
static fn_alloc_t g_real_get_pmem = NULL;
static fn_free_t g_real_free_mem = NULL;
static fn_jit_t g_real_jit = NULL;

#ifndef TC_NO_CAPTURE
static char g_dump_dir[1024];
#endif
static const char g_err_no_real[] =
    "tc-compiler: failed to load libcompile_real.so (incomplete deploy)";
static pthread_once_t g_once = PTHREAD_ONCE_INIT;

#ifdef TC_NO_CAPTURE
static void mods_log_to_hooklog(const char *line) { tc_log_push(line); }
#else
static long g_mod_log_seq = 0;
static void mods_log_to_hooklog(const char *line) {
  tc::support::log_line(++g_mod_log_seq, line);
}
#endif

template <typename Fn> static void load_sym(void *h, const char *name, Fn &out) {
  void *sym = tc::support::module_symbol(h, name);
  if (sym != NULL)
    memcpy(&out, &sym, sizeof out);
}

static void resolve_once(void) {
  void *handle = tc::support::load_real(REAL_NAME);
  if (handle != NULL) {
    load_sym(handle, "compile", g_real);
    load_sym(handle, "NimMain", g_real_nim_main);
    load_sym(handle, "NimDestroyGlobals", g_real_nim_destroy);
    load_sym(handle, "c_get_memory", g_real_get_mem);
    load_sym(handle, "c_get_persistent_memory", g_real_get_pmem);
    load_sym(handle, "c_free_memory", g_real_free_mem);
    load_sym(handle, "c_jit", g_real_jit);
  }

  tc_mods_set_log_sink(mods_log_to_hooklog);
  tc_mods_init(NULL);

#ifndef TC_NO_CAPTURE
  const char *env = getenv("TC_HOOK_OUT_DIR");
  if (env != NULL && *env != '\0')
    tc::config::set_dump_dir(env);
  const std::string dump = tc::config::dump_dir();
  snprintf(g_dump_dir, sizeof g_dump_dir, "%s", dump.c_str());
  tc::support::ensure_dir(g_dump_dir);
  tc::support::purge_captures(g_dump_dir);
  {
    tc::support::Paths fp;
    fp.dump_dir = g_dump_dir;
    fp.log_dir = g_dump_dir;
    tc::support::init(fp);
  }
  tc::support::set_log_tap(tc_ig_log_tap);
  tc_recompile_set_log_dir(g_dump_dir);
#endif
}

#ifndef TC_NO_CAPTURE

static void log_cfg(long seq) {
  const tc::config::Config &c = tc::config::Config::instance();
  auto on = [&c](const char *k) { return c.get_bool("opt", k) ? "on" : "off"; };
  char kvc[192];
  snprintf(kvc, sizeof kvc,
           "cfg  compiler=%s lcm=%s stv=%s gsa=%s dce=%s fdp=%s mods=%s gate=%s",
           c.compiler_on() ? "on" : "off", on("lcm"), on("gsa"), on("gsa"),
           on("dce"), on("fdp"), c.get_bool("mods", "mods") ? "on" : "off",
           c.get_bool("core", "sandbox_only") ? "on" : "off");
  tc::Log(seq).write(kvc);
}

static void log_event(long seq, const char *event, const char *kv) {
  char payload[320];
  snprintf(payload, sizeof payload, "%s %s", event, kv);
  tc::Log(seq).write(payload);
}

static void log_gate(long seq, const tc::source::BackendChoice &c) {
  if (!c.gate_active)
    return;
  char kv[64];
  snprintf(kv, sizeof kv, "use=%s reason=%s", c.use_ours ? "ours" : "ref",
           c.reason);
  log_event(seq, "gate", kv);
}

static void stamp(char *buf, size_t cap) {
  time_t now = time(NULL);
  struct tm tmv;
  localtime_r(&now, &tmv);
  strftime(buf, cap, "%Y-%m-%d %H:%M:%S", &tmv);
}

#define MANIFEST_HEADER                                                        \
  "seq\ttime\tflags\tsrc\tsrc_len\tsrc_sha256"                                 \
  "\tout\tout_len\tout_sha256\tr0\tr1\tr2\tr3\tr4\timpl\tstdlib"
#define IMPL_OFF "off"
#define IMPL_ON "on"
#define IMPL_REF_GATE "ref_gate"
static const char *g_impl = IMPL_OFF;
#define STDLIB_NA "-"

static void manifest_line(long seq, int32_t flags, const char *sname,
                          int64_t slen, const char *ssha, const char *oname,
                          int64_t olen, const char *osha, const void *out) {
  char when[32];
  stamp(when, sizeof when);

  if (tc::support::file_missing(g_dump_dir, "manifest.tsv")) {
    tc::support::append_line(g_dump_dir, "manifest.tsv", MANIFEST_HEADER);
  }

  uint64_t r[5] = {0, 0, 0, 0, 0};
  if (out != NULL)
    memcpy(r, out, sizeof r);

  char line[1024];
  snprintf(line, sizeof line,
           "%03ld\t%s\t0x%X\t%s\t%lld\t%s\t%s\t%lld\t%s"
           "\t0x%016llX\t0x%016llX\t0x%016llX\t0x%016llX\t0x%016llX\t%s\t%s",
           seq, when, (unsigned)flags, sname[0] ? sname : "-", (long long)slen,
           ssha, oname[0] ? oname : "-", (long long)olen, osha,
           (unsigned long long)r[0], (unsigned long long)r[1],
           (unsigned long long)r[2], (unsigned long long)r[3],
           (unsigned long long)r[4], g_impl, STDLIB_NA);
  tc::support::append_line(g_dump_dir, "manifest.tsv", line);
}

static void capture(long seq, int64_t src_len, const void *src_desc,
                    int32_t flags, const tc_result *r) {
  char sname[32] = {0}, oname[32] = {0}, ssha[65] = "-", osha[65] = "-";
  int64_t slen = 0, olen = 0;
  const bool si_dump =
      tc::config::Config::instance().get_bool("opt", "si_dump");

  if (si_dump && src_desc != NULL && src_len > 0 &&
      src_len < SEQ_SCAN_LIMIT) {
    snprintf(sname, sizeof sname, "hook_src_%03ld.si", seq);
    const char *text = (const char *)src_desc + 8;
    if (tc::support::write_file(g_dump_dir, sname, text, (size_t)src_len) ==
        0) {
      slen = src_len;
      tc::support::sha256_hex(text, (size_t)src_len, ssha);
    } else {
      sname[0] = '\0';
    }
  }

  if (si_dump && r->out.p != NULL && r->out.len > 0 &&
      r->out.len < SEQ_SCAN_LIMIT) {
    snprintf(oname, sizeof oname, "hook_out_%03ld.bin", seq);
    if (tc::support::write_file(g_dump_dir, oname, r->out.p,
                                (size_t)r->out.len) == 0) {
      olen = r->out.len;
      tc::support::sha256_hex(r->out.p, (size_t)r->out.len, osha);
    } else {
      oname[0] = '\0';
    }
  }

  manifest_line(seq, flags, sname, slen, ssha, oname, olen, osha, r);
}

#else

static void capture(long, int64_t, const void *, int32_t, const tc_result *) {}
static void log_gate(long, const tc::source::BackendChoice &) {}

#endif

static void ours_compile_run(tc_result *out, void *src_desc, int64_t src_len,
                             int32_t flags, long seq) {
  std::string_view src((const char *)src_desc + 8, (size_t)src_len);

  std::optional<std::string> pre =
      tc::rewrite::PassManager::instance().run(src, tc::Log(seq));
  if (pre)
    src = *pre;

  simplexc::CompileContext ctx;
  ctx.set_id(seq);
#ifndef TC_NO_CAPTURE
  ctx.set_dump(true);
  ctx.set_log([](const simplexc::CompileContext &c, const char *event,
                 const char *kv) { log_event((long)c.id(), event, kv); });
#endif
  backend_run br = {};
  const bool ok = backend_simplexc_run(out, src_desc, flags, src, ctx, br);
  if (ok) {
    out->out.len = (int64_t)br.blob_len;
    out->out.p = (const char *)br.blob;
    out->entry_off = (int32_t)br.entry;
    return;
  }

  static char g_err_detail[512];
  snprintf(g_err_detail, sizeof g_err_detail, "%s",
           ctx.err().empty() ? simplexc::kind_string(ctx.kind()).data()
                             : ctx.err().c_str());
  fprintf(stderr, "tc-compiler: ours compile failed: %s\n", g_err_detail);
#ifndef TC_NO_CAPTURE
  {
    char fline[600];
    snprintf(fline, sizeof fline, "%03ld len=%lld %s", seq, (long long)src_len,
             g_err_detail);
    tc::support::append_line(g_dump_dir, "failed.log", fline);
  }
#endif
  tc_build_status_fail_detail(g_err_detail);
  out->err.len = (int64_t)strlen(g_err_detail);
  out->err.p = g_err_detail;
}

static void *compile_lazy_cb(tc_result *out, char *src_mut, int64_t slen,
                             void *src_raw, int32_t flags, int32_t seq,
                             int src_wrote) {
  (void)src_wrote;
  const bool compiler_on = tc::config::Config::instance().compiler_on();
  const std::string_view gate_src(src_mut ? src_mut : "",
                                  src_mut ? (size_t)slen : 0);
  const tc::source::BackendChoice choice =
      tc::source::choose_backend(gate_src, compiler_on);
  tc::source::note_gate_decision(choice.gated);
  log_gate(seq, choice);
#ifndef TC_NO_CAPTURE
  g_impl =
      choice.gated ? IMPL_REF_GATE : (choice.use_ours ? IMPL_ON : IMPL_OFF);
#endif
  if (!choice.use_ours) {
    if (g_real != NULL)
      *out = g_real(slen, src_raw, flags);
    capture(seq, slen, src_raw, flags, out);
    return NULL;
  }
  ours_compile_run(out, src_raw, slen, flags, seq);
  capture(seq, slen, src_raw, flags, out);
  return NULL;
}

/* Forwarded runtime exports required by native Linux Turing Complete. */
TC_EXPORT void NimMain(void) {
  pthread_once(&g_once, resolve_once);
  if (g_real_nim_main)
    g_real_nim_main();
}

TC_EXPORT void NimDestroyGlobals(void) {
  pthread_once(&g_once, resolve_once);
  if (g_real_nim_destroy)
    g_real_nim_destroy();
}

TC_EXPORT void *c_get_memory(int64_t size) {
  pthread_once(&g_once, resolve_once);
  return g_real_get_mem ? g_real_get_mem(size) : NULL;
}

TC_EXPORT void *c_get_persistent_memory(int64_t size) {
  pthread_once(&g_once, resolve_once);
  return g_real_get_pmem ? g_real_get_pmem(size) : NULL;
}

TC_EXPORT void c_free_memory(void *p, uint32_t size) {
  pthread_once(&g_once, resolve_once);
  if (g_real_free_mem)
    g_real_free_mem(p, size);
}

TC_EXPORT void c_jit(void *p) {
  pthread_once(&g_once, resolve_once);
  if (g_real_jit)
    g_real_jit(p);
}

TC_EXPORT tc_result compile(int64_t src_len, const void *src_desc,
                            int32_t flags) {
  tc_result r;
  memset(&r, 0, sizeof r);

  pthread_once(&g_once, resolve_once);

  if (g_real == NULL) {
    fprintf(stderr, "tc-compiler: %s\n", g_err_no_real);
    r.err.len = (int64_t)sizeof g_err_no_real - 1;
    r.err.p = g_err_no_real;
    return r;
  }

  const bool compiler_on = tc::config::Config::instance().compiler_on();
  const std::string_view gate_src =
      src_desc ? std::string_view((const char *)src_desc + 8, (size_t)src_len)
               : std::string_view();
  const tc::source::BackendChoice choice =
      tc::source::choose_backend(gate_src, compiler_on);
  tc::source::note_gate_decision(choice.gated);

#ifdef TC_NO_CAPTURE
  const long seq = 0;
#else
  g_impl =
      choice.gated ? IMPL_REF_GATE : (choice.use_ours ? IMPL_ON : IMPL_OFF);
  const long seq = tc::support::next_seq();
  log_cfg(seq);
#endif

  if (tc::config::Config::instance().get_bool("core", "lazy") &&
      src_desc != NULL) {
#ifdef TC_NO_CAPTURE
    const char *log_dir = NULL;
#else
    const char *log_dir = g_dump_dir;
#endif
    if (tc_lazy_store((const char *)src_desc + 8, src_len, flags, seq, 0,
                      compile_lazy_cb, log_dir)) {
      tc_lazy_fill_stub(&r);
#ifndef TC_NO_CAPTURE
      {
        char kv[48];
        snprintf(kv, sizeof kv, "mode=stub compiler=%s",
                 compiler_on ? "on" : "off");
        log_event(seq, "lazy", kv);
      }
#endif
      return r;
    }
#ifndef TC_NO_CAPTURE
    log_event(seq, "lazy", "skip=no_protocol");
#endif
  }
  tc_lazy_discard();

  log_gate(seq, choice);
  if (choice.use_ours) {
    ours_compile_run(&r, (void *)src_desc, src_len, flags, seq);
    capture(seq, src_len, src_desc, flags, &r);
    return r;
  }

  r = g_real(src_len, src_desc, flags);
  capture(seq, src_len, src_desc, flags, &r);
  return r;
}
