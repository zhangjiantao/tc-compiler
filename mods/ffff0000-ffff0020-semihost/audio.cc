/* semihost SOUND audio backend.
 *
 * Threading: the JIT CMD callback only enqueues into a lock-free SPSC queue (no
 * alloc, no lock, no block); a detached worker started lazily on the first SOUND
 * owns ma_engine, decodes ogg and plays in order.
 * Assets: <plugin dir>/assets/default_notes/<id>.ogg, resolved once in audio_init()
 * from engine->mod_dir.
 * Args: id = asset file name, vol 0..255 (gain = vol/255), pitch 8.8 fixed
 * (256 = 1.0x; 0 leaves miniaudio at 1.0x). */
#include "audio.hh"

#include "miniaudio.h"
#include "mods_abi.h"

#include <atomic>
#include <cstdio>
#include <cstring>

/* clang-format off */
#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h> /* CreateThread / Sleep */
#else
#include <pthread.h>
#include <time.h>
#endif
/* clang-format on */

namespace tcm {
namespace {

/* 256-slot power-of-two queue; full = drop new note (never block simulation).
 * 32 voices; the oldest is reused round-robin when exhausted. */
constexpr std::uint32_t kQueueSize = 256;
constexpr std::uint32_t kQueueMask = kQueueSize - 1;
constexpr std::uint32_t kVoiceCount = 32;

/* kind: play / reset_and_play / stop; control events share the queue so order is kept. */
enum SoundKind : std::uint8_t {
  kSoundPlay = 0,
  kSoundResetAndPlay = 1,
  kSoundStop = 2,
};

struct SoundEvent {
  SoundKind kind;
  std::uint32_t id;
  std::uint32_t vol;
  std::uint32_t pitch;
};

SoundEvent g_queue[kQueueSize];
alignas(64) std::atomic<std::uint32_t> g_head{0}; /* written by consumer */
alignas(64) std::atomic<std::uint32_t> g_tail{0}; /* written by producer */
std::atomic<bool> g_worker_started{false};
std::atomic<bool> g_have_dir{false};

const TcModsEngine *g_engine = nullptr;
char g_notes_dir[1024];

void log_msg(const char *msg) {
  if (g_engine != nullptr && g_engine->log != nullptr)
    g_engine->log(msg);
}

void sleep_ms(unsigned ms) {
#if defined(_WIN32)
  ::Sleep(ms);
#else
  timespec ts{};
  ts.tv_sec = static_cast<time_t>(ms / 1000);
  ts.tv_nsec = static_cast<long>(ms % 1000) * 1000000L;
  ::nanosleep(&ts, nullptr);
#endif
}

struct Player {
  ma_engine engine{};
  ma_sound voices[kVoiceCount]{};
  bool used[kVoiceCount]{};
  std::uint32_t next{0};
  bool warned_id[256]{};
  bool warned_other_id{false};
};

void warn_once(Player &p, std::uint32_t id, ma_result r) {
  bool *flag = id < 256 ? &p.warned_id[id] : &p.warned_other_id;
  if (*flag)
    return;
  *flag = true;
  char buf[sizeof g_notes_dir + 128];
  std::snprintf(buf, sizeof buf, "sound: id=%u failed (%s) dir=%s", id,
                ma_result_description(r), g_notes_dir);
  log_msg(buf);
}

void play_one(Player &p, const SoundEvent &e) {
  char path[sizeof g_notes_dir + 32];
  const int n =
      std::snprintf(path, sizeof path, "%s/%u.ogg", g_notes_dir, e.id);
  if (n < 0 || static_cast<std::size_t>(n) >= sizeof path) {
    warn_once(p, e.id, MA_INVALID_ARGS);
    return;
  }

  const std::uint32_t slot = p.next;
  p.next = (p.next + 1) % kVoiceCount;

  if (p.used[slot]) {
    ma_sound_stop(&p.voices[slot]);
    ma_sound_uninit(&p.voices[slot]);
    p.used[slot] = false;
  }

  const ma_result r = ma_sound_init_from_file(
      &p.engine, path, MA_SOUND_FLAG_DECODE | MA_SOUND_FLAG_NO_SPATIALIZATION,
      nullptr, nullptr, &p.voices[slot]);
  if (r != MA_SUCCESS) {
    warn_once(p, e.id, r);
    return;
  }
  p.used[slot] = true;

  const std::uint32_t vol = e.vol > 255u ? 255u : e.vol;
  ma_sound_set_volume(&p.voices[slot], static_cast<float>(vol) / 255.0f);
  /* pitch <= 0 leaves miniaudio at 1.0x, so 0 needs no special case. */
  ma_sound_set_pitch(&p.voices[slot], static_cast<float>(e.pitch) / 256.0f);
  ma_sound_start(&p.voices[slot]);
}

/* Stop all active voices and release their resources. */
void stop_all(Player &p) {
  for (std::uint32_t i = 0; i < kVoiceCount; ++i) {
    if (!p.used[i])
      continue;
    ma_sound_stop(&p.voices[i]);
    ma_sound_uninit(&p.voices[i]);
    p.used[i] = false;
  }
}

void worker_main() {
  /* Intentionally leaked: lives as long as the plugin (never unloaded). */
  Player *p = new Player();

  const ma_result r = ma_engine_init(nullptr, &p->engine);
  if (r != MA_SUCCESS) {
    char buf[192];
    std::snprintf(buf, sizeof buf,
                  "sound: audio engine init failed (%s); playback disabled",
                  ma_result_description(r));
    log_msg(buf);
    return;
  }
  log_msg("sound: audio ready");

  std::uint32_t head = g_head.load(std::memory_order_acquire);
  for (;;) {
    if (head == g_tail.load(std::memory_order_acquire)) {
      sleep_ms(1); /* 1 ms idle poll */
      continue;
    }
    const SoundEvent e = g_queue[head & kQueueMask];
    head += 1;
    g_head.store(head, std::memory_order_release);
    switch (e.kind) {
    case kSoundStop:
      stop_all(*p);
      break;
    case kSoundResetAndPlay:
      stop_all(*p);
      play_one(*p, e);
      break;
    case kSoundPlay:
      play_one(*p, e);
      break;
    }
  }
}

#if defined(_WIN32)
DWORD WINAPI worker_entry(LPVOID) {
  worker_main();
  return 0;
}
bool spawn_worker() {
  HANDLE h = CreateThread(nullptr, 0, &worker_entry, nullptr, 0, nullptr);
  if (h == nullptr)
    return false;
  CloseHandle(h); /* detached: runs until process exit */
  return true;
}
#else
void *worker_entry(void *) {
  worker_main();
  return nullptr;
}
bool spawn_worker() {
  pthread_attr_t attr;
  if (pthread_attr_init(&attr) != 0)
    return false;
  pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
  pthread_t tid;
  const int rc = pthread_create(&tid, &attr, &worker_entry, nullptr);
  pthread_attr_destroy(&attr);
  return rc == 0;
}
#endif

void start_worker() {
  if (g_worker_started.load(std::memory_order_acquire))
    return;
  bool expected = false;
  if (!g_worker_started.compare_exchange_strong(expected, true))
    return;
  if (!spawn_worker()) {
    g_worker_started.store(false, std::memory_order_release);
    log_msg("sound: cannot start audio worker");
  }
}

} // namespace

void audio_init(const TcModsEngine *engine) {
  g_engine = engine;
  if (g_have_dir.load(std::memory_order_acquire))
    return;

  /* Plugin dir comes from engine->mod_dir (ready before desc fn). */
  const char *dir = (engine != nullptr) ? engine->mod_dir : nullptr;
  if (dir == nullptr || dir[0] == '\0') {
    log_msg("sound: no plugin dir; sound disabled");
    return;
  }
  const int n = std::snprintf(g_notes_dir, sizeof g_notes_dir,
                              "%s/assets/default_notes", dir);
  if (n < 0 || static_cast<std::size_t>(n) >= sizeof g_notes_dir) {
    log_msg("sound: asset path too long; sound disabled");
    return;
  }
  g_have_dir.store(true, std::memory_order_release);
}

/* Enqueue one event; drop if full, never block the JIT thread. */
bool enqueue(const SoundEvent &e) {
  const std::uint32_t tail = g_tail.load(std::memory_order_relaxed);
  const std::uint32_t head = g_head.load(std::memory_order_acquire);
  if (tail - head >= kQueueSize)
    return false;

  g_queue[tail & kQueueMask] = e;
  g_tail.store(tail + 1, std::memory_order_release);
  return true;
}

bool audio_play(std::uint32_t id, std::uint32_t vol, std::uint32_t pitch) {
  if (!g_have_dir.load(std::memory_order_acquire))
    return false;

  if (!enqueue(SoundEvent{kSoundPlay, id, vol, pitch}))
    return false;

  /* Start the worker lazily on the first SOUND, not during tc_mods_desc_v1(). */
  start_worker();
  return true;
}

bool audio_reset_and_play(std::uint32_t id, std::uint32_t vol,
                          std::uint32_t pitch) {
  if (!g_have_dir.load(std::memory_order_acquire))
    return false;

  if (!enqueue(SoundEvent{kSoundResetAndPlay, id, vol, pitch}))
    return false;
  start_worker();
  return true;
}

bool audio_stop() {
  /* No worker means nothing is playing; skip audio init for a stop. */
  if (!g_worker_started.load(std::memory_order_acquire))
    return true;
  return enqueue(SoundEvent{kSoundStop, 0, 0, 0});
}

} // namespace tcm
