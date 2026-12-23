// bao-nx (2026-12-17): the port menu's CPU and GPU clock rows, so the clocks can be changed
// without leaving the game for the sys-clk overlay.
//
// The clocks are set through the clock sysmodule the console already runs (sys-clk or a fork), with its override
// command: what its own overlay does when a slider moves, above its per-game and global profiles and above the game's
// official apm mode (banjo_gpu_boost's 460.8 MHz). "System" sends nothing (or releases what this port set), so the
// sysmodule's own profile and the official modes rule as before. SDK side: rex::ui::switch_sysclk::SetManual.
//
// The override outlives the process if the game does not exit cleanly (the SDK releases it at a clean exit). A marker
// file next to the NRO says which clocks this port set; the next start releases them before applying the rows, so a
// crash does not leave the console overclocked at the HOME menu or in another game.
#include "bao_clocks.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/logging.h>
#include <rex/ui/switch_sysclk.h>

#if REX_PLATFORM_SWITCH
#include <switch.h>
extern "C" int RexSwitchPerfLastClocks(u32 out_hz[3]);  // sdk/src/ui/switch_perf.cpp
#endif

REXCVAR_DEFINE_STRING(bao_cpu_clock, "System", "bao-nx/Clocks",
                      "The CPU clock in MHz while the game runs (1020 is the Switch's own), set through the clock "
                      "sysmodule (sys-clk): System leaves it to the sysmodule's profile");
REXCVAR_DEFINE_STRING(bao_gpu_clock, "System", "bao-nx/Clocks",
                      "The GPU clock in MHz while the game runs (460.8 is the official handheld boost mode), set "
                      "through the clock sysmodule (sys-clk): System leaves it to the sysmodule and the game");

namespace bao {
namespace {

constexpr const char kMarker[] = "clock_override.txt";

std::filesystem::path MarkerPath() { return rex::filesystem::GetExecutableFolder() / kMarker; }

// "1785" -> 1785000000; "460.8" -> 460800000; "System" or anything else -> 0.
uint32_t ParseHz(const std::string &raw) {
  char *end = nullptr;
  const double mhz = std::strtod(raw.c_str(), &end);
  if (end == raw.c_str() || mhz < 50.0 || mhz > 3000.0)
    return 0;
  return uint32_t(mhz * 1000.0 + 0.5) * 1000u;
}

uint32_t g_now[2] = {0, 0};  // what this port has set: [CPU, GPU]

void WriteMarker() {
  std::error_code ec;
  if (!g_now[0] && !g_now[1]) {
    std::filesystem::remove(MarkerPath(), ec);
    return;
  }
  std::ofstream f(MarkerPath(), std::ios::trunc);
  f << "cpu " << g_now[0] << "\ngpu " << g_now[1] << "\n";
}

void SetOne(unsigned module, const std::string &raw) {
  const uint32_t hz = ParseHz(raw);
  if (hz == g_now[module])
    return;
  const char *name = module == 0 ? "CPU" : "GPU";
  if (!rex::ui::switch_sysclk::SetManual(module, hz)) {
    REXLOG_WARN("[clocks] {} {}: no clock sysmodule took it (is sys-clk installed and running?)", name,
                hz ? raw + " MHz" : std::string("System"));
    return;
  }
  g_now[module] = hz;
  REXLOG_INFO("[clocks] port menu: {} {}", name, hz ? raw + " MHz" : std::string("System (the sysmodule's own)"));
}

}  // namespace

void ApplyClockRows() {
#if REX_PLATFORM_SWITCH
  SetOne(0, REXCVAR_GET(bao_cpu_clock));
  SetOne(1, REXCVAR_GET(bao_gpu_clock));
  WriteMarker();
#endif
}

std::string ClockLine() {
#if REX_PLATFORM_SWITCH
  // bao-nx (2026-12-17): the clock speeds in the main log. The
  // SDK's profile log (rex/rex_profile.log) has them; this puts them in the main log beside the 10 s fps line, so a
  // run's frame rate and its clocks are read together. It opens NO clkrst session: test 10's first build opened three
  // of its own here and pcv aborted (2011-0102, out of session memory), a console fatal. It reads what the SDK's
  // profile reader (switch_perf.cpp, sessions it already holds) read last, at most one window old.
  u32 hz[3] = {0, 0, 0};
  if (!RexSwitchPerfLastClocks(hz))
    return "clocks not read yet (rex_profile's reader)";
  return fmt::format("CPU {:.1f} MHz, GPU {:.1f} MHz, memory {:.1f} MHz (port menu: CPU {}, GPU {})", hz[0] / 1e6,
                     hz[1] / 1e6, hz[2] / 1e6, REXCVAR_GET(bao_cpu_clock), REXCVAR_GET(bao_gpu_clock));
#else
  return {};
#endif
}

void StartClocks() {
#if REX_PLATFORM_SWITCH
  std::error_code ec;
  if (std::filesystem::exists(MarkerPath(), ec)) {
    // The last run set clocks and did not exit cleanly: release them first.
    rex::ui::switch_sysclk::ReleaseOverride(0);
    rex::ui::switch_sysclk::ReleaseOverride(1);
    std::filesystem::remove(MarkerPath(), ec);
    REXLOG_INFO("[clocks] the last run's clocks were still set (it did not exit cleanly): released");
  }
  ApplyClockRows();
#endif
}

}  // namespace bao
