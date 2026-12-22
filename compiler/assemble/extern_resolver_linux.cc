/* extern_resolver_linux.cc - Linux ELF symbol resolution via dlsym.
 *
 * ELF x86_64 symbols do not carry a leading underscore (unlike Mach-O) and do not
 * use Windows __imp_ prefixes, so normalize() is identity.
 */
#include "assemble/extern_resolver.hh"

#include <dlfcn.h>

#include <string>

namespace tc::extern_detail {

std::string_view normalize(std::string_view symbol) { return symbol; }

bool lookup_system(std::string_view name, uint64_t &addr, std::string &looked) {
  (void)looked;
  const std::string fn(name);
  void *p = dlsym(RTLD_DEFAULT, fn.c_str());
  if (p == nullptr)
    return false;
  addr = reinterpret_cast<uint64_t>(p);
  return true;
}

} // namespace tc::extern_detail
