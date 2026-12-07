// NBA JAM: On Fire Edition - once per displayed frame.
//
// sub_8250C590 is the guest present path (it calls VdSwap). The wrapper runs the
// ultrawide / match opening logic and then the original function.
//
// It also holds the very first frame once when starting fullscreen: switching to
// fullscreen takes a while and the EA intro would otherwise play unseen (it
// looked like a still picture). NBAJAM_INTRO_WAIT=<ms> overrides the 3000 ms.

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <string>
#include <thread>

#include <rex/cvar.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

#include "host.h"

extern "C" REX_FUNC(__imp__sub_8250C590);
void NbaCameraFrame();  // src/camera_probe.cpp

extern "C" REX_FUNC(sub_8250C590) {
  NbaCameraFrame();
  static std::atomic<bool> waited{false};
  if (!waited.exchange(true)) {
    const std::string asked = NbaEnv("NBAJAM_INTRO_WAIT");
    const int ms = !asked.empty()                         ? std::atoi(asked.c_str())
                   : rex::cvar::Query<bool>("fullscreen") ? 3000
                                                          : 0;
    if (ms > 0 && ms <= 10000) std::this_thread::sleep_for(std::chrono::milliseconds(ms));
  }
  [[clang::musttail]] return __imp__sub_8250C590(ctx, base);
}
