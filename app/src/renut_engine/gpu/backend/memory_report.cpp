/**
 * @file    gpu/backend/memory_report.cpp
 */
#include "renut_engine/gpu/backend/memory_report.h"

#include <algorithm>
#line 6  // PGO: the recorded line (tools/pgo_keep_lines.py)
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>

#include <fmt/format.h>

#if defined(_WIN32)
#include <windows.h>
#include <psapi.h>
#endif
#if defined(__SWITCH__)
#include <malloc.h>
#include <switch.h>
#include <unistd.h>  // banjo-nx (2026-10-28): sbrk (the heap's room, O(1))
extern "C" size_t __nx_heap_size;  // libnx; the SDK's runtime_switch.cpp sets it
extern "C" char *fake_heap_start, *fake_heap_end;  // libnx: the malloc heap's bounds
// banjo-nx (2026-11-01): the guest memory core (sdk guest_memory_switch.cpp): the backing committed from the heap.
extern "C" size_t RexGmCommittedBytes(void);
extern "C" size_t RexGmChunkCount(void);
#endif

#include <rex/cvar.h>

#include "renut_engine/gpu/backend/backend.h"
#include "renut_engine/gpu/guest/command_buffers.h"
#include "renut_engine/gpu/render/draw.h"
#include "renut_engine/gpu/log.h"
#include "renut_engine/gpu/render/pipeline.h"
#include "renut_engine/gpu/render/shader_library.h"
#include "renut_engine/gpu/render/surfaces.h"
#include "renut_engine/gpu/render/textures.h"
#include "renut_engine/gpu/backend/video.h"
#if defined(PLUME_DEKO3D)
#include <plume_deko3d.h>  // banjo-nx (2026-10-28, h10): the GPU region's figures
#endif
#include <rex/filesystem/devices/host_path_file.h>  // sasrt-nx (2026-11-09 night; port 58): the range cache's bytes
#if defined(__SWITCH__)
#include <threading_switch.h>  // sasrt-nx (2026-11-09 night; port 58): RexSwitchStackFigures
#include <guest_memory_switch.h>  // sasrt-nx (2026-11-09 night; port 58): RexGmDecommitFigures
#endif
REXCVAR_DECLARE(int32_t, switch_guest_stack_mb);  // sasrt-nx (2026-11-09 night; port 58): sdk system/xthread.cpp

REXCVAR_DEFINE_DOUBLE(renut_memory_report, 30.0, "Nuts&Bolts/Debug",
                      "Seconds between memory reports in the log (process, GPU and the "
                      "renderer's pools); 0 turns them off.");
// banjo-nx (2026-10-28, per-draw night: the heap): see the Switch heap line below.
// Port 744 (blacklight_reswitch r109, 2026-12-09): never by default. At 10 (every 5 minutes) the walk was still one
// frame of 25-46 ms each time, in every player's game, for a log line.
REXCVAR_DEFINE_INT32(banjo_renut_heap_walk_every, 0, "Nuts&Bolts/Debug",
                     "Switch: the heap's in-use figures (mallinfo, which walks every free piece of the heap with the "
                     "malloc lock held: 25-46 ms on the render thread in the d4 city) every Nth memory report (10: "
                     "every 5 minutes at the 30 s default, as before); the reports between print the heap's room only "
                     "(O(1)). 1: every report; 0 (the default): never.")
    .range(0, 1000);

// bao-nx (2026-12-23, test 21): what fills the heap, whoever took it (C++ new, malloc in the shader compiler, thread
// stacks): newlib's chunks lie one after another from __malloc_sbrk_base to the top chunk, each with its size, so a walk
// under malloc's lock counts the chunks in use by exact size (small ones also by their first word when it points into the
// program: a C++ object's vtable). The log gets the biggest sizes and those that grew most since the first snapshot.
#ifndef BAO_TEST_ROWS  // app/CMakeLists.txt, the Switch build
#define BAO_TEST_ROWS 0
#endif
REXCVAR_DEFINE_INT32(bao_heap_snapshot_every, BAO_TEST_ROWS ? 10 : 0, "Batman/Debug",
                     "Switch: every Nth memory report (30 s each) counts every block of the heap by size and logs the "
                     "biggest and the fastest growing (every thread that allocates waits meanwhile, perhaps 0.1 s); 0: "
                     "never. A diagnostic of test builds")
    .range(0, 1000);
#if defined(__SWITCH__)
extern "C" {
extern void *__malloc_av_[];
extern char *__malloc_sbrk_base;
void __malloc_lock(struct _reent *);
void __malloc_unlock(struct _reent *);
extern char _start;
extern char __bss_start__;  // libnx's switch.ld: after the code, the constants (vtables) and the data
}
#endif

#line 64  // PGO: the recorded line (tools/pgo_keep_lines.py)
namespace renut::gpu {

namespace {

#if defined(__SWITCH__)
struct HeapKind {
  uint64_t key = 0;  // the chunk's size, and from bit 36 the first word's image offset / 16 (0: none)
  uint32_t count = 0, first = 0;
};
constexpr uint32_t kHeapKinds = 16384;
HeapKind g_heap_kinds[kHeapKinds];

void HeapSnapshot() {
  static uint32_t number = 0;
  for (HeapKind &k : g_heap_kinds)
    k.count = 0;
  uint64_t used = 0, used_n = 0, free_bytes = 0, free_n = 0, largest_free = 0, other = 0, stopped_at = 0;
  const uintptr_t image = reinterpret_cast<uintptr_t>(&_start), image_end = reinterpret_cast<uintptr_t>(&__bss_start__);
  const auto begun = std::chrono::steady_clock::now();
  __malloc_lock(_REENT);  // nothing below allocates until it is let go
  {
    const auto size_of = [](uintptr_t c) { return *reinterpret_cast<const volatile uint64_t *>(c + 8); };
    const uintptr_t top = reinterpret_cast<uintptr_t>(__malloc_av_[2]);
    uintptr_t at = (reinterpret_cast<uintptr_t>(__malloc_sbrk_base) + 15) & ~uintptr_t(15);
    while (at && at < top) {
      const uint64_t size = size_of(at) & ~uint64_t(15);
      if (size < 32 || size > top - at) {  // not a chunk (memory another caller took from sbrk): the walk ends
        stopped_at = top - at;
        break;
      }
      const uintptr_t next = at + size;
      if (size_of(next) & 1) {  // PREV_INUSE of the next chunk: this one is in use
        used += size;
        ++used_n;
        uint64_t key = size;
        if (size <= 2048) {  // never a page of its own, which could be mapped away (thread stacks, transfer memory)
          const uint64_t word = *reinterpret_cast<const volatile uint64_t *>(at + 16);
          if (word >= image && word < image_end)
            key |= ((word - image) >> 4) << 36;
        }
        uint32_t h = uint32_t((key * 0x9E3779B97F4A7C15ull) >> 50);  // 14 bits
        bool counted = false;
        for (uint32_t i = 0; i < 64 && !counted; ++i, h = (h + 1) % kHeapKinds) {
          HeapKind &k = g_heap_kinds[h];
          if (k.key == 0)
            k.key = key;
          if (k.key == key) {
            ++k.count;
            counted = true;
          }
        }
        if (!counted)
          other += size;
      } else {
        free_bytes += size;
        ++free_n;
        largest_free = std::max(largest_free, size);
      }
      at = next;
    }
  }
  __malloc_unlock(_REENT);
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begun).count();
  if (number++ == 0)
    for (HeapKind &k : g_heap_kinds)
      k.first = k.count;
  constexpr uint64_t kSizeMask = (uint64_t(1) << 36) - 1;
  const auto text = [&](bool growth) {
    std::string out;
    int64_t under = INT64_MAX;
    uint32_t under_index = 0;
    for (int shown = 0; shown < 24; ++shown) {  // the next smaller each time (equal ones by their place in the table)
      int64_t best = 0;
      uint32_t best_index = kHeapKinds;
      for (uint32_t i = 0; i < kHeapKinds; ++i) {
        const HeapKind &k = g_heap_kinds[i];
        const int64_t bytes = int64_t(k.key & kSizeMask) * (int64_t(k.count) - (growth ? int64_t(k.first) : 0));
        if (bytes > best && (bytes < under || (bytes == under && i > under_index))) {
          best = bytes;
          best_index = i;
        }
      }
      if (best_index == kHeapKinds || best < (1 << 20))
        break;
      const HeapKind &k = g_heap_kinds[best_index];
      out += fmt::format("{}{:.1f} MB = {} x {}", shown ? "; " : "", double(best) / 1048576.0,
                         int64_t(k.count) - (growth ? int64_t(k.first) : 0), k.key & kSizeMask);
      if (k.key >> 36)
        out += fmt::format(" (image+0x{:x})", (k.key >> 36) << 4);
      under = best;
      under_index = best_index;
    }
    return out;
  };
  RGPU_INFO("Heap snapshot {}: {:.1f} MB in use in {} blocks, {:.1f} MB free in {} pieces (largest {:.1f} MB), {:.1f} MB of "
            "sizes not counted, {:.1f} MB not walked; {:.1f} ms (bao_heap_snapshot_every)", number, double(used) / 1048576.0,
            used_n, double(free_bytes) / 1048576.0, free_n, double(largest_free) / 1048576.0, double(other) / 1048576.0,
            double(stopped_at) / 1048576.0, ms);
  RGPU_INFO("Heap snapshot {} biggest: {}", number, text(false));
  if (number > 1)
    RGPU_INFO("Heap snapshot {} grown since the first: {}", number, text(true));
}
#endif

#line 67  // PGO: the recorded line (tools/pgo_keep_lines.py)

// Private: memory only this process has (what Task Manager's "Memory" column
// shows on Windows); resident: what of it, and of shared mappings, is in RAM.
struct ProcessMemory {
  bool valid = false;
  uint64_t private_bytes = 0;
  uint64_t resident_bytes = 0;
};

ProcessMemory QueryProcessMemory() {
  ProcessMemory memory;
#if defined(_WIN32)
  PROCESS_MEMORY_COUNTERS_EX counters{};
  counters.cb = sizeof(counters);
  if (GetProcessMemoryInfo(GetCurrentProcess(),
                           reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&counters),
                           sizeof(counters))) {
    memory.valid = true;
    memory.private_bytes = counters.PrivateUsage;
    memory.resident_bytes = counters.WorkingSetSize;
  }
#elif defined(__linux__)
  // RssAnon: resident anonymous memory, the closest to Windows' private bytes.
  if (FILE *status = std::fopen("/proc/self/status", "r")) {
    char line[256];
    while (std::fgets(line, sizeof(line), status)) {
      unsigned long long kb = 0;
      if (std::sscanf(line, "RssAnon: %llu kB", &kb) == 1)
        memory.private_bytes = kb << 10;
      else if (std::sscanf(line, "VmRSS: %llu kB", &kb) == 1)
        memory.resident_bytes = kb << 10;
    }
    std::fclose(status);
    memory.valid = memory.resident_bytes != 0;
  }
#endif
  return memory;
}

double Mb(uint64_t bytes) {
  return double(bytes) / double(1u << 20);
}

} // namespace

void MaybeReportMemory() {
  using Clock = std::chrono::steady_clock;
  static Clock::time_point last = Clock::now();
  const double interval = REXCVAR_GET(renut_memory_report);
  const Clock::time_point now = Clock::now();
  if (interval <= 0.0 || std::chrono::duration<double>(now - last).count() < interval)
    return;
  last = now;

  // Outside State().mutex: the recording lock is never taken inside it.
  const CommandBufferMemory commands = CommandBufferMemoryUsage();

  auto &s = State();
  std::lock_guard lock(s.mutex);
  if (!s.host_ready)
    return;
  const ProcessMemory process = QueryProcessMemory();
  const GpuMemoryUsage gpu = QueryGpuMemory(s.device.get());
  size_t targets = 0;
  uint64_t target_bytes = 0;
  SurfaceMemoryLocked(targets, target_bytes);
  const TextureMemory textures = TextureMemoryLocked();
  const StreamCacheMemory streams = StreamCacheMemoryLocked();
  const PipelineCounts pipelines = PipelineCountsLocked();
  uint64_t uploads = 0, memexport = 0, readback = 0;
  for (uint32_t i = 0; i < kFramesInFlight; ++i) {
    uploads += s.uploads[i].Bytes();
    memexport += s.memexport_capacity[i] + s.memexport_scratch_capacity[i] +
                 s.exported_streams_capacity[i] + s.gpu_fetch_data_capacity[i];
    readback += s.memexport_readback_capacity[i];
  }

  RGPU_INFO("Memory: process {:.0f} MB private, {:.0f} MB resident; GPU {} (local {:.0f}/{:.0f} "
            "MB, shared {:.0f}/{:.0f} MB)",
            Mb(process.private_bytes), Mb(process.resident_bytes), gpu.valid ? "used/budget" : "n/a",
            Mb(gpu.local_used), Mb(gpu.local_budget), Mb(gpu.shared_used), Mb(gpu.shared_budget));
#if defined(__SWITCH__)
  // banjo-nx (2026-10-17): the Switch's malloc heap is fixed (__nx_heap_size, or the loader's), the guest's memory in
  // it: what the process line above cannot show there. (deko3d's memory blocks are in it too: since h10 in the GPU
  // region at its top, below.)
  // banjo-nx (2026-10-28, per-draw night): mallinfo walks every free piece (newlib's bins) with the malloc lock held, on
  // the render thread under State().mutex: 25-46 ms in the d4 city (150,000-260,000 pieces), every report. Now every
  // banjo_renut_heap_walk_every-th report (the first one included), timed; the others print the room sbrk has left.
  {
    const size_t heap = envHasHeapOverride() ? size_t(envGetHeapOverrideSize()) : __nx_heap_size;
    static uint32_t reports = 0;
    const int every = REXCVAR_GET(banjo_renut_heap_walk_every);
    if (every > 0 && reports++ % uint32_t(every) == 0) {
      const auto walk_start = std::chrono::steady_clock::now();
      const struct mallinfo mi = mallinfo();
      const double walk_ms =
          std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - walk_start).count();
      RGPU_INFO("Memory: heap {:.0f} MB in use of {:.0f} MB ({:.0f} MB taken from it so far, {:.0f} MB of that free in "
                "{} pieces; the walk took {:.1f} ms, every {} reports, banjo_renut_heap_walk_every)",
                Mb(mi.uordblks), Mb(heap), Mb(mi.arena), Mb(mi.fordblks), size_t(mi.ordblks), walk_ms, every);
    } else {
      const char *top = static_cast<const char *>(sbrk(0));
      const uint64_t room = (top && fake_heap_end > top) ? uint64_t(fake_heap_end - top) : 0;
      const uint64_t taken = (top && top > fake_heap_start) ? uint64_t(top - fake_heap_start) : 0;
      RGPU_INFO("Memory: heap {:.0f} MB taken from it so far of {:.0f} MB, {:.0f} MB never handed out (the in-use "
                "figures {}, banjo_renut_heap_walk_every)",
                Mb(taken), Mb(heap), Mb(room), every > 0 ? fmt::format("every {} reports", every) : std::string("off"));
    }
  }
  {  // bao-nx (2026-12-23, test 21); the first at the second report, once the game has loaded
    static uint32_t reports = 0;
    const int every = REXCVAR_GET(bao_heap_snapshot_every);
    if (every > 0 && reports++ % uint32_t(every) == (every > 1 ? 1u : 0u))
      HeapSnapshot();
  }
#line 176  // PGO: the recorded line (tools/pgo_keep_lines.py)
#if defined(PLUME_DEKO3D)
  // banjo-nx (2026-10-28, h10): the GPU region at the heap's top (banjo_deko3d_gpu_region); the heap's room above is
  // newlib's, below the region.
  {
    plume::Deko3DGpuRegionInfo r;
    plume::Deko3DGpuRegionFigures(r);
    if (r.on)
      // sasrt-nx 1.0.1 (2026-11-24): and its free bottom (what the heap can have back) and the CPU side's reserve's
      // refusals (sasrt_region_cpu_reserve_mb)
      RGPU_INFO("Memory: GPU region {:.0f} MB at the heap's top: {} blocks {:.0f} MB (peak {:.0f}), {:.0f} MB free in {} "
                "ranges (largest {:.0f} MB, {:.0f} MB at its bottom); grown {} times, {} times given back ({:.0f} MB), "
                "{} blocks not placed in it, {} refused for the CPU side's reserve",
                Mb(r.size), r.blocks, Mb(r.used), Mb(r.peak), Mb(r.freeBytes), r.freeRanges, Mb(r.largestFree),
                Mb(r.freeBottom), r.growths, r.givebacks, Mb(r.givenBack), r.refused, r.reserveRefused);
    // sasrt-nx (2026-11-11, sasrt_target_block_cache_mb)
    plume::Deko3DTargetCacheInfo c;
    plume::Deko3DTargetCacheFigures(c);
    RGPU_INFO("Memory: kept target blocks {} ({:.0f} MB); so far {} targets took one, {} made a new one, {} kept, {} "
              "dropped over the cap, {} given back (sasrt_target_block_cache_mb)",
              c.blocks, Mb(c.bytes), c.hits, c.misses, c.kept, c.evicted, c.released);
  }
  // banjo-nx (2026-11-01, the console's out-of-memory crash): the heap's biggest users that the lines above do not
  // name: the game's own memory (its committed backing), and deko3d's shader objects with the GLSL they hold (unpacked
  // on demand now: plume::Deko3DGlslSource) and its pipeline objects.
  {
    uint64_t shaders = 0, glsl = 0;
    plume::Deko3DShaderMemory(shaders, glsl);
    RGPU_INFO("Memory: heap users: guest memory {:.0f} MB committed in {} chunks; deko3d {} shader objects, {:.1f} MB "
              "of GLSL alive, {} graphics pipeline objects",
              Mb(RexGmCommittedBytes()), RexGmChunkCount(), shaders, Mb(glsl), plume::Deko3DPipelineCount());
  }
#endif
#endif
  // sasrt-nx (2026-11-09 night; port 58): the CPU side's known holders (the command buffers are in the GPU line).
  {
    size_t live = 0, kept = 0, kept_bytes = 0;
#if defined(__SWITCH__)
    RexSwitchStackFigures(&live, &kept, &kept_bytes);
#endif
    const rex::filesystem::StatsRanges ranges = rex::filesystem::ReadStatsRanges();
    const uint64_t stack_mb = uint64_t(REXCVAR_GET(switch_guest_stack_mb));
    RGPU_INFO("Memory: CPU: guest thread stacks {} in use x {} MB ({} MB) + {} kept ({:.0f} MB); I/O range cache {:.0f} "
              "MB", live, stack_mb, uint64_t(live) * stack_mb, kept, Mb(kept_bytes), Mb(ranges.bytes_live));
#if defined(__SWITCH__)
    size_t committed = 0, chunks = 0, asked = 0, freed = 0;
    RexGmDecommitFigures(&committed, &chunks, &asked, &freed);
    RGPU_INFO("Memory: guest: {:.0f} MB committed in {} chunks; decommits asked for {:.0f} MB and freed {:.0f} MB (a "
              "chunk goes only when a decommit covers all of it)", Mb(committed), chunks, Mb(asked), Mb(freed));
#endif
  }
  RGPU_INFO("Memory: GPU: {} render targets {:.0f} MB (x{:.3g} scale), {} textures {:.0f} MB (of "
            "which {} resolve targets {:.0f} MB), memexport {:.0f} MB",
            targets, Mb(target_bytes), ResolutionScale().Factor(), textures.textures, Mb(textures.bytes),
            textures.resolve_targets, Mb(textures.resolve_bytes), Mb(memexport));
  RGPU_INFO("Memory: host: upload rings {:.0f} MB, stream cache {:.0f} MB in a {:.0f} MB pool "
            "({} streams, {} index ranges), memexport readback {:.0f} MB, command buffers "
            "{:.0f} MB in {} ({} live) + {:.0f} MB in {} spare, shader cache {:.0f} MB, "
            "pipelines {} built + {} prebuilt unused (of {} listed, {} waiting for their shaders; {} given back "
            "unused so far, banjo_renut_prebuild_release_s)",
            Mb(uploads), Mb(streams.cached_bytes), Mb(streams.pool_bytes), streams.streams,
            streams.index_ranges, Mb(readback), Mb(commands.recorded_bytes), commands.recorded,
            commands.live, Mb(commands.spare_bytes), commands.spare, Mb(ShaderCacheHostBytes()),
            pipelines.built, pipelines.prebuilt_unused, pipelines.listed, pipelines.waiting, pipelines.released);
}

} // namespace renut::gpu
