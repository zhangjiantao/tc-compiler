/* rt_min_linux.cc - minimal Linux x86_64 runtime linked into compiled blobs. */
extern "C" void *tc_posix_mmap_alloc(unsigned long long bytes);
extern "C" void tc_posix_thread_exit(unsigned int code);

extern "C" void thread_exit(void) {
  tc_posix_thread_exit(0);
  __builtin_unreachable();
}

extern "C" void *tc_array_alloc(unsigned long long count,
                                unsigned long long elem_bytes) {
  const unsigned long long payload = count * elem_bytes;
  auto *p = static_cast<unsigned char *>(tc_posix_mmap_alloc(8 + payload));
  if (p == nullptr)
    return nullptr;

  const unsigned long long header = count << 16;
  for (unsigned i = 0; i < 8; ++i)
    p[i] = static_cast<unsigned char>((header >> (8 * i)) & 0xFFu);
  /* Volatile loop prevents GCC from folding this into an external memset call. */
  volatile unsigned char *z = p + 8;
  for (unsigned long long i = 0; i < payload; ++i)
    z[i] = 0;
  return p + 8;
}
