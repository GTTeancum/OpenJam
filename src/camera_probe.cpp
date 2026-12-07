// NBA JAM: On Fire Edition - 21:9 ultrawide and the match opening.
//
// sub_82510460 is the D3D library's flush of dirty shader constants to the GPU:
//   r3 device, r4 dirty mask (MSB first, one bit per 4 registers),
//   r5 first GPU register (0x4000 = vertex c0, 0x4400 = pixel c0),
//   r6 guest address of the shadow constants that match r5.
//
// With the ultrawide setting on (Settings > Video), 16:9 camera matrices get their clip-space X
// narrowed by (16/9)/(21/9) for the upload only (the guest copy is restored),
// and the frame is shown at 21:9. Both modes watch for the court camera to time the match opening.

#include <chrono>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

#include "host.h"

REXCVAR_DECLARE(bool, ultrawide);  // src/video_settings.cpp

extern "C" REX_FUNC(__imp__sub_82510460);

namespace {

uint8_t* Host(uint8_t* base, uint32_t guest) {
#if defined(_WIN32)
  return base + guest + (guest >= 0xE0000000u ? 0x1000u : 0u);
#else
  return base + guest;
#endif
}

float LoadF(const uint8_t* p) {
  uint32_t v;
  std::memcpy(&v, p, 4);
  v = __builtin_bswap32(v);
  float f;
  std::memcpy(&f, &v, 4);
  return f;
}

void StoreF(uint8_t* p, float f) {
  uint32_t v;
  std::memcpy(&v, &f, 4);
  v = __builtin_bswap32(v);
  std::memcpy(p, &v, 4);
}

// 0: not a camera. 1: constants are the rows. 2: constants are the columns.
int Classify(const float m[16]) {
  for (int layout = 1; layout <= 2; ++layout) {
    auto at = [&](int r, int c) { return layout == 1 ? m[r * 4 + c] : m[c * 4 + r]; };
    auto dot = [&](int a, int b) {
      return at(a, 0) * at(b, 0) + at(a, 1) * at(b, 1) + at(a, 2) * at(b, 2);
    };
    const float x = std::sqrt(dot(0, 0)), y = std::sqrt(dot(1, 1)), w = std::sqrt(dot(3, 3));
    // An object's own matrix (world-view-projection) carries its size in all
    // three rows, so only the proportions between them are fixed.
    if (!(w > 1e-4f && w < 1e4f && x / w > 0.3f && x / w < 30.0f)) continue;
    if (std::fabs(y / x - 16.0f / 9.0f) > 0.04f) continue;
    if (std::fabs(dot(0, 1)) > 0.02f * x * y) continue;
    if (std::fabs(dot(0, 3)) > 0.02f * x * w) continue;
    if (std::fabs(dot(1, 3)) > 0.02f * y * w) continue;
    return layout;
  }
  return 0;
}

// Videos keep 16:9; everything else is shown at 21:9. A video is playing when
// its decoder wrote a block recently.
std::atomic<bool> g_video_seen{false};
std::atomic<bool> g_video{false};

// 21:9 is for 3D scenes; flat screens (menus, loading) keep 16:9. A scene is a
// camera placed away from the origin, unlike the interface's fixed projection.
std::atomic<bool> g_scene_seen{false};
std::atomic<bool> g_wide{false};

// A flat UI piece was uploaded this frame; set in sub_82510460.
std::atomic<bool> g_flat_hit{false};

// A flat (orthographic) transform for 1280x720 screen pieces: no perspective,
// and the vertical scale 16/9 of the horizontal one. Constants are the columns
// or the rows, as in Classify.
int ClassifyFlat(const float m[16]) {
  for (int layout = 1; layout <= 2; ++layout) {
    auto at = [&](int r, int c) { return layout == 1 ? m[r * 4 + c] : m[c * 4 + r]; };
    if (at(3, 0) != 0.0f || at(3, 1) != 0.0f || at(3, 2) != 0.0f ||
        std::fabs(at(3, 3) - 1.0f) > 1e-4f) {
      continue;
    }
    // Straight screen pieces only: X from X, Y from Y, any proportion. Tilted
    // ones (shadow cameras) mix the axes and are left alone.
    if (at(0, 1) != 0.0f || at(0, 2) != 0.0f || at(1, 0) != 0.0f || at(1, 2) != 0.0f) continue;
    const float x = std::fabs(at(0, 0)), y = std::fabs(at(1, 1));
    if (!(x > 1e-5f && x < 0.1f && y > 1e-5f)) continue;
    return layout;
  }
  return 0;
}

}  // namespace

void NbaVideoBlock() { g_video_seen = true; }

// Called once per displayed frame (src/frame_probe.cpp).
void NbaCameraFrame() {
  const bool ultrawide = REXCVAR_GET(ultrawide);
  // The match opening (black over the game's glitch, then the curtain) plays in
  // both modes; the 21:9 presentation and widening only with the ultrawide setting.

  // Video (the EA intro, any clip) is 16:9; kept for ~2.5 s after the last block.
  static int videoHold = 0;
  videoHold = g_video_seen.exchange(false) ? 150 : (videoHold > 0 ? videoHold - 1 : 0);
  g_video = videoHold > 0;

  // The INTRO_WAIT pause leaves the boot logo visible for a moment before the EA
  // video: stay black until the video is on screen (10 s at most).
  static int bootFrames = 0, bootVideo = 0;
  static bool booting = true;
  if (booting) {
    if (bootFrames == 0) rex::cvar::SetFlagByName("present_boot_black", "true");
    bootVideo = g_video.load() ? bootVideo + 1 : 0;
    if (bootVideo >= 6 || ++bootFrames >= 600) {
      booting = false;
      rex::cvar::SetFlagByName("present_boot_black", "false");
    }
  }

  // The match court camera (a placed 3D camera), debounced so it is solid. This
  // is the ONLY thing that means "gameplay", and it times the opening sweep.
  constexpr int kSceneOn = 3;    // fire fast (~3 frames) so the opening can start
                                 // before the game's own black cut at tip-off
  constexpr int kSceneOff = 30;  // ~0.50 s grace after the court camera stops
  static int sceneOn = 0, sceneOff = 0;
  if (g_scene_seen.exchange(false)) {
    if (sceneOn < 1000000) ++sceneOn;
    sceneOff = kSceneOff;
  } else {
    sceneOn = 0;
    if (sceneOff > 0) --sceneOff;
  }
  static bool scene3d = false;
  if (sceneOn >= kSceneOn) scene3d = true;
  if (sceneOff == 0) scene3d = false;

  // Flat interface on this frame, with a short memory so a single-frame gap
  // does not drop the signal.
  constexpr int kHold = 15;  // ~0.25 s
  static int holdFlat = 0;
  const bool flat =
      (g_flat_hit.exchange(false) ? (holdFlat = kHold) : (holdFlat > 0 ? --holdFlat : 0)) > 0;

  // Aspect, from the measured fingerprint of each screen:
  //   - a video (EA intro) -> 16:9;
  //   - the match court (scene) -> 21:9;
  //   - the loading screen, the VS screen and the team-vs-team title all upload
  //     a flat orthographic presentation layer (flat != 0) and must be 16:9;
  //   - every other screen (the NBA/team logos, press start, the menus, side and
  //     team select, privileges) has no such flat layer -> 21:9.
  int wide;
  if (g_video.load()) wide = 0;
  else if (scene3d) wide = 1;
  else if (flat) wide = 0;
  else wide = 1;

  // The opening sweep plays once, as the camera drops to center court: a match
  // scene that starts after a non-match screen lingered.
  constexpr int kLoadingMin = 45;
  static int nonSceneFrames = 0;
  static bool prevScene3d = false;
  static bool matchOpen = false;
  if (scene3d && !prevScene3d) matchOpen = (nonSceneFrames >= kLoadingMin) && !g_video.load();
  if (!scene3d) matchOpen = false;
  prevScene3d = scene3d;
  if (!scene3d && !g_video.load()) {
    if (nonSceneFrames < 1000000) ++nonSceneFrames;
  } else {
    nonSceneFrames = 0;
  }

  // The game's own wipe into the court ends in a short black glitch about 600 ms
  // after the court camera appears. Stay in 16:9 until then, so our black and
  // curtain start on that glitch instead of cutting the wipe short.
  static const int delayMs = [] {
    const char* v = std::getenv("NBAJAM_SWEEP_DELAY_MS");
    const int x = v ? std::atoi(v) : 570;
    return (x >= 0 && x <= 5000) ? x : 570;
  }();
  static std::chrono::steady_clock::time_point openSince;
  static bool wasOpen = false;
  if (matchOpen && !wasOpen) openSince = std::chrono::steady_clock::now();
  wasOpen = matchOpen;
  const bool waiting =
      matchOpen && std::chrono::steady_clock::now() - openSince < std::chrono::milliseconds(delayMs);
  if (waiting) wide = 0;
  if (!ultrawide) wide = 0;
  g_wide = wide != 0;

  static int shownWide = -1;
  static int safeArea = -1;  // the player's own value while ultrawide is off
  if (ultrawide && safeArea < 0) {
    safeArea = rex::cvar::Query<int32_t>("present_safe_area_x");
    rex::cvar::SetFlagByName("present_safe_area_x", "100");  // never crop the sides
  } else if (!ultrawide && safeArea >= 0) {
    rex::cvar::SetFlagByName("present_safe_area_x", std::to_string(safeArea));
    safeArea = -1;
  }
  if (wide != shownWide) {
    shownWide = wide;
    rex::cvar::SetFlagByName("present_ultrawide", wide ? "true" : "false");
  }
  static int shownOpen = -1;
  const int open = (matchOpen && !waiting) ? 1 : 0;
  if (open != shownOpen) {
    shownOpen = open;
    rex::cvar::SetFlagByName("present_ultrawide_sweep", open ? "true" : "false");
  }

}

extern "C" REX_FUNC(sub_82510460) {
  const bool widen = REXCVAR_GET(ultrawide);

  struct Saved {
    uint8_t* at;
    uint8_t bytes[64];
  };
  Saved saved[66];
  int n_saved = 0;

  const uint64_t mask = ctx.r4.u64;
  const uint32_t reg = ctx.r5.u32;
  const uint32_t data = ctx.r6.u32;

  // HUD particles (the flames on the player bars) use a flat projection of
  // their own at c46..c49: scale X (c46.x) and the position (c49.x), like the
  // rest of the interface. It spans the blocks at c44 and c48.
  const int k44 = (int(0x4000 + 44 * 4) - int(reg)) / 16;
  const auto dirty = [&](int k) { return k >= 0 && k < 64 && ((mask >> (63 - k)) & 1); };
  if (reg >= 0x4000 && reg < 0x4400 && (dirty(k44) || dirty(k44 + 1)) && widen && !g_video.load() && g_wide.load()) {
    uint8_t* p = Host(base, uint32_t(int64_t(data) + int64_t(k44) * 64));
    float m[24];
    for (int i = 0; i < 24; ++i) m[i] = LoadF(p + i * 4);
    if (m[8] > 0 && m[8] < 0.1f && m[13] > 0 && m[13] < 0.1f && m[9] == 0 && m[10] == 0 &&
        m[11] == 0 && m[12] == 0 && m[14] == 0 && m[15] == 0 && m[16] == 0 && m[17] == 0 &&
        m[19] == 0 && m[23] == 1.0f) {
      constexpr float kScale = (16.0f / 9.0f) / (21.0f / 9.0f);
      for (int half = 0; half < 2; ++half) {
        Saved& s = saved[n_saved++];
        s.at = p + half * 64;
        std::memcpy(s.bytes, s.at, 64);
      }
      StoreF(p + 8 * 4, m[8] * kScale);
      StoreF(p + 20 * 4, m[20] * kScale);
    }
  }

  for (int k = 0; k < 64; ++k) {
    if (!((mask >> (63 - k)) & 1)) continue;
    const uint32_t first = reg + k * 16;
    if (first < 0x4000 || first >= 0x4400) continue;  // vertex constants only
    uint8_t* p = Host(base, data + k * 64);
    float m[16];
    for (int i = 0; i < 16; ++i) m[i] = LoadF(p + i * 4);
    // Particle effects (the On Fire flames on the HUD bars, fire on the rim)
    // upload a bare 16:9 projection on its own, two registers into a block:
    // (X,0,0,0) (0,Y,0,0). Narrow it like the cameras.
    if (m[8] > 0.3f && m[8] < 30.0f && m[9] == 0 && m[10] == 0 && m[11] == 0 && m[12] == 0 &&
        m[14] == 0 && m[15] == 0 && std::fabs(m[13] / m[8] - 16.0f / 9.0f) < 0.04f) {
      if (widen && !g_video.load()) {
        Saved& s = saved[n_saved++];
        s.at = p;
        std::memcpy(s.bytes, p, 64);
        StoreF(p + 8 * 4, m[8] * (16.0f / 9.0f) / (21.0f / 9.0f));
      }
      continue;
    }
    int layout = Classify(m);
    const bool is_flat = !layout && first == 0x4000 && (layout = ClassifyFlat(m)) != 0;
    if (!layout) continue;
    if (is_flat) g_flat_hit = true;

    const bool placed = !is_flat && std::fabs(m[15]) > 1.0f;
    if (placed) g_scene_seen = true;
    // Cameras are always widened; fixed projections and flat pieces only while
    // the frame is shown at 21:9.
    const bool wide_now = g_wide.load();
    if (widen && !g_video.load() && (placed || wide_now)) {
      Saved& s = saved[n_saved++];
      s.at = p;
      std::memcpy(s.bytes, p, 64);
      constexpr float kScale = (16.0f / 9.0f) / (21.0f / 9.0f);
      for (int i = 0; i < 4; ++i) {
        const int e = layout == 1 ? i : i * 4;  // clip-space X
        StoreF(p + e * 4, m[e] * kScale);
      }
    }
  }

  __imp__sub_82510460(ctx, base);
  // Newest first: a block saved twice ends up with its original contents.
  for (int i = n_saved - 1; i >= 0; --i) std::memcpy(saved[i].at, saved[i].bytes, 64);
}
