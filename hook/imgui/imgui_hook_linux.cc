/* imgui_hook_linux.cc - Linux ImGui overlay hook mechanism.
 *
 * Provides the cross-platform log tap; in-game ImGui overlay hooking on Linux
 * is currently a safe no-op (configuration is controlled via opt.ini / TC_* env).
 */
#include "imgui_api.hh"
#include "imgui_hook.hh"

#include <atomic>

tc_imgui_api tc_ig;

void tc_imgui_diag(const char *msg) { (void)msg; }

namespace {
std::atomic<void (*)(const char *)> g_log_tap{nullptr};
} // namespace

int tc_imgui_hook_install(const char *target_module, const char *endframe_sym,
                          tc_imgui_draw_fn draw) {
  (void)target_module;
  (void)endframe_sym;
  (void)draw;
  return 0;
}

int tc_imgui_hook_uninstall(void) { return 0; }

int tc_imgui_hook_installed(void) { return 0; }

void tc_imgui_hook_set_draw(tc_imgui_draw_fn draw) { (void)draw; }

void tc_ig_log_tap(const char *line) {
  if (!line)
    return;
  auto fn = g_log_tap.load(std::memory_order_acquire);
  if (fn)
    fn(line);
}

void tc_ig_set_log_tap(void (*tap)(const char *line)) {
  g_log_tap.store(tap, std::memory_order_release);
}

int tc_imgui_cursor_pos(float *x, float *y) {
  (void)x;
  (void)y;
  return 0;
}
