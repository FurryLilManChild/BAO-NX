// bao-nx (2026-12-17): the port menu's CPU and GPU clock rows (bao_clocks.cpp).
#pragma once

#include <string>

namespace bao {
// At start, after the runtime is up: releases clocks a crashed run left set, then applies the rows.
void StartClocks();
// After a row changes (the port menu): bao_cpu_clock and bao_gpu_clock sent to the clock sysmodule.
void ApplyClockRows();
// The clocks the hardware runs at now and the port menu's rows, for the 10 s log line: "CPU 1020.0 MHz, GPU 460.8 MHz,
// memory 1331.2 MHz (port menu: CPU System, GPU System)". Empty off the Switch.
std::string ClockLine();
}  // namespace bao
