/* embedded_objs_linux.hh - embedded ELF64 object files for the Linux .so shell.
 * Definitions are generated into build/<preset>/shell/embedded_objs_linux.cc.
 */
#pragma once

#include <cstddef>

namespace simplexc {
namespace shell {

extern const unsigned char kEntryShimLinuxObj[];
extern const std::size_t kEntryShimLinuxObjSize;
extern const unsigned char kRtMinLinuxObj[];
extern const std::size_t kRtMinLinuxObjSize;

} // namespace shell
} // namespace simplexc
