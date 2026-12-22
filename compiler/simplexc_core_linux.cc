/* simplexc_core_linux.cc - Linux x86_64 core: compile pipeline (`pipeline.cc`) ->
 * ELF64 assembly -> product. Provides POSIX host shims for stdlib_prefix_win.si
 * symbols and MMIO callbacks.
 */
#include "simplexc_core.hh"

#include <pthread.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "assemble/elf.hh"
#include "diag/errors.hh"
#include "mods_mmio_handler.hh"
#include "pipeline.hh"
#include "shell/embedded_objs_linux.hh"

namespace sh = simplexc::shell;

namespace {

constexpr std::size_t kMaxBlobBytes = 64u << 20;
constexpr std::size_t kHeaderBytes = 8;
constexpr std::size_t kTailPadding = 8;

extern "C" {

void tc_posix_thread_exit(uint32_t) { pthread_exit(nullptr); }

void tc_posix_exit_process(uint32_t code) { _exit(static_cast<int>(code)); }

void tc_posix_sleep_ms(uint32_t ms) {
  if (ms == 0)
    return;
  struct timespec ts;
  ts.tv_sec = ms / 1000;
  ts.tv_nsec = static_cast<long>(ms % 1000) * 1000000L;
  nanosleep(&ts, nullptr);
}

void tc_posix_write(const void *ptr, uint32_t len) {
  if (ptr == nullptr || len == 0)
    return;
  (void)write(STDOUT_FILENO, ptr, static_cast<size_t>(len));
}

void *tc_posix_mmap_alloc(uint64_t bytes) {
  if (bytes == 0)
    bytes = 1;
  void *p = mmap(nullptr, static_cast<size_t>(bytes), PROT_READ | PROT_WRITE,
                 MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  return (p == MAP_FAILED) ? nullptr : p;
}

void *tc_posix_virtual_alloc(void *addr, uint64_t length, uint32_t alloc_type,
                             uint32_t protect) {
  if (length == 0)
    length = 4096;
  const int prot = (protect == 1) ? PROT_NONE : (PROT_READ | PROT_WRITE);
  if (addr != nullptr && (alloc_type & 0x1000u) != 0) {
    (void)mprotect(addr, static_cast<size_t>(length), prot);
    return addr;
  }
  void *p = mmap(addr, static_cast<size_t>(length), prot,
                 MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  return (p == MAP_FAILED) ? nullptr : p;
}

void tc_posix_virtual_free(void *addr, uint64_t length, uint32_t) {
  if (addr == nullptr || length == 0)
    return;
  (void)munmap(addr, static_cast<size_t>(length));
}

void tc_posix_filetime(uint64_t *out) {
  if (out == nullptr)
    return;
  struct timespec ts;
  clock_gettime(CLOCK_REALTIME, &ts);
  *out = static_cast<uint64_t>(ts.tv_sec) * 10000000ULL +
         static_cast<uint64_t>(ts.tv_nsec) / 100ULL + 116444736000000000ULL;
}

} // extern "C"

std::vector<tc::ObjectFile> assemble_inputs(std::vector<uint8_t> module_obj) {
  std::vector<tc::ObjectFile> objs;
  objs.push_back({"module", std::move(module_obj)});

  tc::ObjectFile shim;
  shim.name = "entry_shim_linux.o";
  shim.bytes.assign(sh::kEntryShimLinuxObj,
                    sh::kEntryShimLinuxObj + sh::kEntryShimLinuxObjSize);
  objs.push_back(std::move(shim));

  tc::ObjectFile rt;
  rt.name = "rt_min_linux.o";
  rt.bytes.assign(sh::kRtMinLinuxObj,
                  sh::kRtMinLinuxObj + sh::kRtMinLinuxObjSize);
  objs.push_back(std::move(rt));
  return objs;
}

simplexc::CompileKind asm_kind(tc::AsmStatus status) {
  switch (status) {
  case tc::AsmStatus::TooLarge:
    return simplexc::CompileKind::BlobTooLarge;
  case tc::AsmStatus::UnsupportedReloc:
    return simplexc::CompileKind::RelocUnsupported;
  case tc::AsmStatus::UndefinedSymbol:
    return simplexc::CompileKind::SymbolUndefined;
  case tc::AsmStatus::Ok:
  case tc::AsmStatus::BadObject:
    break;
  }
  return simplexc::CompileKind::Internal;
}

std::optional<simplexc::Product> materialize(const tc::Blob &blob) {
  const std::size_t code_len = blob.bytes.size();
  const std::size_t alloc_len = code_len + kTailPadding;
  if (alloc_len < code_len)
    return std::nullopt;

  void *buf = std::malloc(alloc_len);
  if (buf == nullptr)
    return std::nullopt;

  simplexc::Product p;
  p.buf.reset(buf);
  unsigned long long header = 0;
  std::memcpy(&header, blob.bytes.data(), kHeaderBytes);
  header |= 1ull << 62;
  auto *dst = static_cast<unsigned char *>(p.buf.get());
  std::memcpy(dst, &header, kHeaderBytes);
  std::memcpy(dst + kHeaderBytes, blob.bytes.data() + kHeaderBytes,
              code_len - kHeaderBytes);
  std::memset(dst + code_len, 0, kTailPadding);
  p.len = code_len;
  p.entry = static_cast<std::size_t>(blob.entry_off);
  return p;
}

} // namespace

namespace simplexc {

std::optional<Product> compile(std::string_view src, CompileContext &ctx) {
  try {
    std::optional<std::vector<uint8_t>> module =
        pipeline::compile_source(src, ctx);
    if (!module)
      return std::nullopt;

    tc::ExternResolver resolver;
    resolver.add("tc_mods_mmio_write",
                 reinterpret_cast<uint64_t>(&tc_mods_mmio_write));
    resolver.add("tc_mods_mmio_read",
                 reinterpret_cast<uint64_t>(&tc_mods_mmio_read));
    resolver.add("tc_posix_thread_exit",
                 reinterpret_cast<uint64_t>(&tc_posix_thread_exit));
    resolver.add("tc_posix_mmap_alloc",
                 reinterpret_cast<uint64_t>(&tc_posix_mmap_alloc));
    resolver.add("ExitThread",
                 reinterpret_cast<uint64_t>(&tc_posix_thread_exit));
    resolver.add("ExitProcess",
                 reinterpret_cast<uint64_t>(&tc_posix_exit_process));
    resolver.add("Sleep", reinterpret_cast<uint64_t>(&tc_posix_sleep_ms));
    resolver.add("_write", reinterpret_cast<uint64_t>(&tc_posix_write));
    resolver.add("_virtual_alloc",
                 reinterpret_cast<uint64_t>(&tc_posix_virtual_alloc));
    resolver.add("_virtual_free",
                 reinterpret_cast<uint64_t>(&tc_posix_virtual_free));
    resolver.add("GetSystemTimeAsFileTime",
                 reinterpret_cast<uint64_t>(&tc_posix_filetime));
    resolver.add("GetSystemTimePreciseAsFileTime",
                 reinterpret_cast<uint64_t>(&tc_posix_filetime));

    tc::AsmResult asm_res = tc::assemble_elf(
        assemble_inputs(std::move(*module)), "__tc_entry", resolver);
    if (asm_res.status != tc::AsmStatus::Ok) {
      ctx.set_err("assemble failed: %s", asm_res.detail.c_str());
      ctx.set_kind(asm_kind(asm_res.status));
      return std::nullopt;
    }

    const std::size_t code_len = asm_res.blob.bytes.size();
    if (code_len < kHeaderBytes) {
      ctx.set_err("assembled blob has no code (%llu bytes)",
                  (unsigned long long)code_len);
      ctx.set_kind(CompileKind::Internal);
      return std::nullopt;
    }
    if (code_len > kMaxBlobBytes) {
      ctx.set_err("product too large: %llu bytes (max %llu)",
                  (unsigned long long)code_len,
                  (unsigned long long)kMaxBlobBytes);
      ctx.set_kind(CompileKind::BlobTooLarge);
      return std::nullopt;
    }
    if (asm_res.blob.entry_off > code_len - kHeaderBytes) {
      ctx.set_err("entry %llu outside code (%llu bytes)",
                  (unsigned long long)asm_res.blob.entry_off,
                  (unsigned long long)code_len);
      ctx.set_kind(CompileKind::Internal);
      return std::nullopt;
    }

    std::optional<Product> product = materialize(asm_res.blob);
    if (!product) {
      ctx.set_err("out of memory (%llu bytes)", (unsigned long long)code_len);
      ctx.set_kind(CompileKind::Internal);
      return std::nullopt;
    }
    return product;
  } catch (const std::exception &e) {
    ctx.set_err("internal error: %s", e.what());
    ctx.set_kind(CompileKind::Internal);
    return std::nullopt;
  } catch (...) {
    ctx.set_err("internal error: unknown exception");
    ctx.set_kind(CompileKind::Internal);
    return std::nullopt;
  }
}

} // namespace simplexc
