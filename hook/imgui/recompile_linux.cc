/* recompile_linux.cc - main-thread recompile trigger stub on Linux. */
#include "recompile.hh"

int tc_recompile_install(void) { return 0; }
void tc_recompile_request(void) {}
void tc_recompile_frame(void) {}
void tc_recompile_set_log_dir(const char *dir) { (void)dir; }
