// bao-nx (2026-12-22): the port menu's "Rendering thread" row (bao_render_thread_first).
//
// UE3's rendering thread (guest entry 0x822AE270) sets Batman's frame rate in the slow stretches, and tests 17 and 18
// show it ready to run but without a core about 6 % of the time (24 slow windows: 100 less its CPU less its samples
// waiting in the kernel; 4-12 % a window). Every game thread runs at 0x3B, which Horizon time-slices in 10 ms turns.
//
// "First": the thread at 0x3A, one above the game's others, pinned to core 0. Pinned, because Horizon does not turn
// threads above 0x3B over between cores: free to move, it could end up queued behind "renut render" (0x2C, core 1), or
// keep the shader compiler (0x3B, core 2 alone) from running. 0x3A, the same as the audio engine's "Raised", so
// neither interrupts the other. When, not what: the picture does not change.
//
// Applied by the thread to itself at its own Swap, so no other thread's handle is needed and a rendering thread the
// game starts again gets it at its first frame. Live: a frame after the menu's change, so the two can be compared
// in one spot. rex_profile.log's thread rows say which was on (priority and mask) in every window.

#include <atomic>
#include <cstdint>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/system/xthread.h>

#if REX_PLATFORM_SWITCH
#include "../../sdk/src/core/threading_switch.h"
#endif

REXCVAR_DEFINE_BOOL(bao_render_thread_first, false, "Batman",
                    "UE3's rendering thread ahead of the game's other threads (priority 0x3A) on core 0 alone. false: "
                    "it takes turns with them on cores 0-2. Applies at once");

namespace bao {

void ApplyRenderThreadRow() {
#if REX_PLATFORM_SWITCH
  constexpr uint32_t kRenderThreadEntry = 0x822AE270;
  constexpr int kFirstPriority = 0x3A;
  constexpr int kCore = 0;
  static thread_local bool applied = false;
  static thread_local int was_priority = REX_SWITCH_PRIO_GUEST;

  const bool want = REXCVAR_GET(bao_render_thread_first);
  if (want == applied)
    return;
  // The main thread presents while the game has no rendering thread (loading): it stays as it is.
  rex::system::XThread* thread = rex::system::XThread::GetCurrentThread();
  if (!thread || thread->creation_params()->start_address != kRenderThreadEntry)
    return;
  applied = want;  // once a change, whether or not the kernel takes it
  bool core_ok, priority_ok;
  if (want) {
    const int now = RexSwitchCurrentThreadPriority();
    was_priority = now >= 0 ? now : REX_SWITCH_PRIO_GUEST;
    core_ok = RexSwitchPinCurrentThreadToCore(kCore);
    // Not raised unless pinned (above).
    priority_ok = core_ok && RexSwitchSetCurrentThreadPriorityOk(kFirstPriority);
    if (core_ok && !priority_ok)
      RexSwitchUnpinCurrentThread(-1);
  } else {
    priority_ok = RexSwitchSetCurrentThreadPriorityOk(was_priority);
    core_ok = RexSwitchUnpinCurrentThread(-1);
  }
  REXLOG_INFO("[bao] rendering thread: {} (core {}, priority {})", want ? "first, on core 0" : "shared, cores 0-2",
              core_ok ? "set" : "REFUSED", priority_ok ? "set" : "REFUSED");
#endif
}

}  // namespace bao
