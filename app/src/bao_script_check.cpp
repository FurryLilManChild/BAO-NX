// bao-nx (2026-12-17, test 8): a check on Unreal Engine 3's script interpreter, for the crashes of tests 5 and 6.
//
// Both crashes came out of UObject::ProcessInternal (sub_82262C70: steps GNatives[*Code++] until EX_Return, then the
// return expression into the caller's Result): test 5's EX_LocalVariable (sub_8224DAA8) read a null UProperty from the
// bytecode and called its vtable (a call to 0); test 6's EX_True (sub_82250F58) wrote 1 through Result 0x7011ECD7, in
// the guard pages above the game thread's stack. Either the bytecode was overwritten, or the interpreter read from
// the wrong place, or the frame handed it a bad pointer. This hook, in front of ProcessInternal, tells which:
//   * each function's bytecode (FFrame +8 Node, the Node's Script TArray at +56: data, count) is copied the first time
//     it runs and compared at every later run; the first change is logged with its offsets and bytes;
//   * the frame's Code (+16) must lie inside that bytecode; Result (r5), when not 0, must be writable guest memory;
//   * a ring of the last 256 calls (Node, Object, Code offset, Result) is written to the log, with names, when a check
//     trips (the game's name table found by its "None" entry, the UObject Class and Name offsets by the class name
//     "Function"), and once 60 s into play so the log shows the names work.
// Only indirect calls reach the hook (FFrame dispatch and ProcessEvent's Function->Func); the two direct callers
// (renut_recomp.162 and .225) call the original, as before. Nothing the game sees changes: the hook reads and logs.
// bao_script_check (on in test 8's toml) off: the original alone.
//
// bao-nx (2026-12-21, test 14): test 13's challenge crash (InvalidFunctionTrap from ProcessInternal's own
// GNatives[*Code++] call) came with the check off and left no script names. Now, always (bao_script_crash_dump):
//   * each thread keeps its own ring of its last 256 script calls and the stack of frames still running (a few stores
//     a call; about 5,000 calls a second in play);
//   * at a bad call the SDK calls OnBadCall before it stops: the running frames, innermost first, with the opcode byte
//     each one's Code just read, that opcode's GNatives entry and the bytes around it, then the thread's ring, named;
//   * once, at the first script call, a census of GNatives (0x833AAFE0, from ProcessInternal's lis/addi): entries that
//     are 0 or not a registered function, and the commonest entry (UE3 fills unused ones with execUndefined).

#include <rex/cvar.h>
#include <rex/frame_latency.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/memory.h>
#include <rex/ppc/func.h>
#include <rex/runtime.h>
#include <rex/system/function_dispatcher.h>
#include <rex/system/kernel_state.h>
#include <rex/types.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

REXCVAR_DEFINE_BOOL(bao_script_check, false, "Batman",
                    "Diagnostic (test 8): UE3's script interpreter checked at every script function call (bytecode "
                    "unchanged since its first run, the code pointer inside it, the result pointer writable), with the "
                    "last 256 calls logged when a check trips. Costs CPU time. Read at start")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

REXCVAR_DEFINE_BOOL(bao_script_crash_dump, true, "Batman",
                    "Test 14: each thread keeps its last 256 script calls and its running script frames, written to the "
                    "log (with names, the opcode and its GNatives entry) if the game stops on a bad call or a memory fault; a GNatives "
                    "census at the first script call. Costs a few stores a script call. Read at start")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

REX_EXTERN(__imp__sub_82262C70);  // UObject::ProcessInternal(FFrame& Stack, void* Result)

namespace rex::memory {
void SetFaultObserver(void (*observer)());  // bao-nx (2026-12-21): sdk/src/system/xmemory.cpp, no header (no rebuild)
}

namespace {

using rex::memory::BaseHeap;
using rex::memory::HeapType;

rex::memory::Memory* Mem() { return rex::system::kernel_state()->memory(); }

// The counter of xmemory.h. On the PC it lives in rexruntime.dll, which does not export it: a new number each time
// there, so nothing is remembered and every access asks the heap.
uint64_t AccessGeneration() {
#if defined(_WIN32)
  static std::atomic<uint64_t> n{1};
  return n.fetch_add(1, std::memory_order_relaxed);
#else
  return rex::memory::g_page_access_generation.load(std::memory_order_acquire);
#endif
}
uint8_t* Host(uint32_t a) { return Mem()->TranslateVirtual(a); }
uint32_t Ld(uint32_t a) {
  uint32_t v;
  std::memcpy(&v, Host(a), 4);
  return rex::byte_swap(v);
}

// Whether [a, a + len) is committed guest memory with the access asked; 64 KB pages found good are kept while no page
// anywhere has lost access since (g_page_access_generation).
bool Access(uint32_t a, uint32_t len, bool write) {
  if (a < 0x10000u || len == 0 || uint64_t(a) + len > 0x100000000ull) return false;
  struct Memo {
    uint32_t page = 0xFFFFFFFFu;
    uint64_t gen = 0;
    bool write = false;
  };
  thread_local Memo memo[32];
  const uint64_t gen = AccessGeneration();
  for (uint32_t p = a >> 16; p <= (a + len - 1) >> 16; ++p) {
    Memo& m = memo[p & 31u];
    if (m.page == p && m.gen == gen && (m.write || !write)) continue;
    uint32_t address = p << 16 > a ? p << 16 : a;
    BaseHeap* heap = Mem()->LookupHeap(address);
    if (heap && heap->heap_type() == HeapType::kGuestPhysical) {
      const uint32_t physical = Mem()->GetPhysicalAddress(address);
      if (physical == UINT32_MAX) return false;
      address = physical;
      heap = Mem()->GetPhysicalHeap();
    }
    uint32_t protect = 0;
    if (!heap || !heap->QueryProtect(address, &protect)) return false;
    if (!(protect & rex::memory::kMemoryProtectRead)) return false;
    if (write && !(protect & rex::memory::kMemoryProtectWrite)) return false;
    m.page = p;
    m.gen = gen;
    m.write = (protect & rex::memory::kMemoryProtectWrite) != 0;
  }
  return true;
}

struct Baseline {
  uint32_t data = 0, count = 0;
  std::vector<uint8_t> bytes;
  bool reported = false;
};
struct RingEntry {
  uint32_t node, object, code, result, data;
};

std::mutex g_mutex;
std::unordered_map<uint32_t, Baseline> g_baselines;
size_t g_baseline_bytes = 0;
RingEntry g_ring[256];
uint32_t g_ring_next = 0;
uint64_t g_calls = 0, g_rebaselines = 0, g_trips = 0;
uint32_t g_trip_logs = 0;
bool g_names_logged = false;
std::chrono::steady_clock::time_point g_window_start = std::chrono::steady_clock::now();
uint64_t g_window_ns = 0, g_window_calls = 0;
constexpr size_t kBaselineCap = 96u << 20;

// --- names: the game's FName table (GNames) and the UObject offsets, found once -------------------------------------
struct Names {
  bool tried = false, ok = false;
  uint32_t table = 0, count = 0, text_off = 0;
  bool wide = false;
  uint32_t class_off = 0, name_off = 0, outer_off = 0;
} g_names;

std::string NameAt(uint32_t index) {
  if (!g_names.ok || index >= g_names.count) return {};
  const uint32_t slot = g_names.table + index * 4;
  if (!Access(slot, 4, false)) return {};
  const uint32_t entry = Ld(slot);
  if (!Access(entry + g_names.text_off, 128, false)) return {};
  std::string out;
  const uint8_t* p = Host(entry + g_names.text_off);
  for (int i = 0; i < 64; ++i) {
    const uint32_t c = g_names.wide ? uint32_t(p[2 * i] | (p[2 * i + 1] << 8)) : p[i];
    if (!c) break;
    out += (c >= 32 && c < 127) ? char(c) : '?';
  }
  return out;
}

bool TextIsNone(uint32_t a, bool& wide) {
  if (!Access(a, 12, false)) return false;
  const uint8_t* p = Host(a);
  if (!std::memcmp(p, "None", 5)) {
    wide = false;
    return true;
  }
  static const uint8_t w[] = {'N', 0, 'o', 0, 'n', 0, 'e', 0, 0, 0};
  if (!std::memcmp(p, w, sizeof(w))) {
    wide = true;
    return true;
  }
  return false;
}

std::string ObjName(uint32_t obj) {
  if (!g_names.ok || !Access(obj, g_names.name_off + 8, false)) return {};
  std::string n = NameAt(Ld(obj + g_names.name_off));
  const uint32_t number = Ld(obj + g_names.name_off + 4);
  if (!n.empty() && number > 0 && number < 100000) n += "_" + std::to_string(number - 1);
  return n;
}
std::string ClassName(uint32_t obj) {
  if (!Access(obj + g_names.class_off, 4, false)) return {};
  return ObjName(Ld(obj + g_names.class_off));
}

void FindNames(uint32_t sample_function) {
  g_names.tried = true;
  // GNames: a TArray {data, count, max} in the image's data whose entry 0 is "None".
  for (uint32_t a = 0x83000000u; a < 0x83800000u && !g_names.ok; a += 4) {
    if ((a & 0xFFFFu) == 0 && !Access(a, 0x10000u, false)) {
      a += 0x10000u - 4;
      continue;
    }
    const uint32_t data = Ld(a), count = Ld(a + 4), max = Ld(a + 8);
    if (count < 2000 || count > 4000000 || max < count || max > 8000000 || (data & 3) || data < 0x10000u) continue;
    if (!Access(data, 4, false)) continue;
    const uint32_t entry0 = Ld(data);
    for (uint32_t off = 0; off <= 24 && !g_names.ok; off += 4) {
      bool wide = false;
      if (entry0 && TextIsNone(entry0 + off, wide)) {
        g_names = {true, true, data, count, off, wide, 0, 0, 0};
      }
    }
  }
  if (!g_names.ok) {
    REXLOG_WARN("[bao script] the game's name table was not found: calls are logged by address only");
    return;
  }
  // Class and Name offsets: the sample (a UFunction) has a class named "Function".
  bool found = false;
  for (uint32_t c = 0x10; c <= 0x50 && !found; c += 4) {
    if (!Access(sample_function + c, 4, false)) continue;
    const uint32_t cls = Ld(sample_function + c);
    if (!Access(cls, 0x60, false)) continue;
    for (uint32_t n = 0x10; n <= 0x50 && !found; n += 4) {
      if (NameAt(Ld(cls + n)) == "Function") {
        g_names.class_off = c;
        g_names.name_off = n;
        found = true;
      }
    }
  }
  if (!found) {
    REXLOG_WARN("[bao script] name table at {:08X} ({} names) but no Class / Name offsets: addresses only",
                g_names.table, g_names.count);
    g_names.ok = false;
    return;
  }
  // Outer: an object whose class is "Class" or "State".
  for (uint32_t o = 0x10; o <= 0x50; o += 4) {
    if (o == g_names.class_off || o == g_names.name_off || o == g_names.name_off + 4) continue;
    if (!Access(sample_function + o, 4, false)) continue;
    const std::string cn = ClassName(Ld(sample_function + o));
    if (cn == "Class" || cn == "State") {
      g_names.outer_off = o;
      break;
    }
  }
  REXLOG_INFO("[bao script] names: table {:08X} ({} names, text at +{}, {}), UObject Class +{:X}, Name +{:X}, "
              "Outer +{:X}; sample {}",
              g_names.table, g_names.count, g_names.text_off, g_names.wide ? "UTF-16" : "8-bit", g_names.class_off,
              g_names.name_off, g_names.outer_off, ObjName(sample_function));
}

std::string FullName(uint32_t obj) {
  std::string n = ObjName(obj);
  if (n.empty()) return fmt::format("{:08X}", obj);
  if (g_names.outer_off && Access(obj + g_names.outer_off, 4, false)) {
    const std::string outer = ObjName(Ld(obj + g_names.outer_off));
    if (!outer.empty()) n = outer + "." + n;
  }
  return n;
}

void DumpRing(const char* why) {
  REXLOG_WARN("[bao script] the last 256 script calls ({}), oldest first:", why);
  for (uint32_t i = 0; i < 256; ++i) {
    const RingEntry& e = g_ring[(g_ring_next + i) & 255u];
    if (!e.node) continue;
    REXLOG_WARN("[bao script]   {} on {} ({}) code +{} result {:08X}", FullName(e.node), FullName(e.object),
                ClassName(e.object), e.code - e.data, e.result);
  }
}

void Trip(uint32_t node, const std::string& what) {
  ++g_trips;
  if (g_trip_logs >= 12) return;
  ++g_trip_logs;
  if (!g_names.tried) FindNames(node);
  REXLOG_WARN("[bao script] CHECK: {} in {} ({:08X})", what, FullName(node), node);
  DumpRing("a check tripped");
}


// --- test 14: per-thread ring and running frames, the crash dump, the GNatives census -------------------------------
constexpr uint32_t kGNatives = 0x833AAFE0u;  // ProcessInternal: lis r11,-31941; addi r30,r11,-20512
constexpr uint32_t kGNativesMax = 4096u;     // UE3's EX_Max; entries past the real table are logged as such

struct ScriptThread {
  struct Frame {
    uint32_t stack, node, object;
  };
  RingEntry ring[256] = {};
  uint32_t ring_next = 0;
  Frame frames[64] = {};
  uint32_t depth = 0;  // may pass 64; only the innermost 64 are kept
};
thread_local ScriptThread* t_script = nullptr;

ScriptThread* ThisThread() {
  if (!t_script) t_script = new ScriptThread();  // kept for the thread's life (a few KB, script threads only)
  return t_script;
}

const char* FunctionKind(uint32_t target) {
  if (!target) return "null";
  auto* runtime = rex::Runtime::instance();
  auto* dispatcher = runtime ? runtime->function_dispatcher() : nullptr;
  if (!dispatcher) return "?";
  return dispatcher->GetFunction(target) ? "function" : "NOT A FUNCTION";
}

void GNativesCensus() {
  std::map<uint32_t, uint32_t> counts;
  std::string nulls, strays;
  uint32_t n_null = 0, n_stray = 0, read = 0, last_function = 0;
  for (uint32_t i = 0; i < kGNativesMax; ++i) {
    if (!Access(kGNatives + i * 4, 4, false)) break;
    ++read;
    const uint32_t v = Ld(kGNatives + i * 4);
    ++counts[v];
    const char* kind = FunctionKind(v);
    if (!v) {
      if (++n_null <= 32) nulls += fmt::format(" {:X}", i);
    } else if (kind[0] == 'N') {
      if (++n_stray <= 32) strays += fmt::format(" {:X}={:08X}", i, v);
    } else {
      last_function = i;
    }
  }
  uint32_t common = 0, common_n = 0;
  for (auto& [v, n] : counts)
    if (n > common_n) common = v, common_n = n;
  REXLOG_INFO("[bao script] GNatives {:08X}: {} entries read, last function at {:X}; commonest {:08X} x{} ({}); "
              "{} null:{}; {} not a registered function:{}",
              kGNatives, read, last_function, common, common_n, FunctionKind(common), n_null, nulls.empty() ? " none" : nulls,
              n_stray, strays.empty() ? " none" : strays);
}

std::string BytesAround(uint32_t code) {
  std::string out;
  for (uint32_t a = code - 32; a != code + 32; ++a) {  // test 15: 32 each side (was 8 and 16)
    if (!Access(a, 1, false)) {
      out += "..";
      continue;
    }
    if (a == code) out += "[";
    out += fmt::format("{:02X}", *Host(a));
    if (a == code) out += "]";
  }
  return out;
}

// The whole bytecode of a running function (up to 4 KB), 64 bytes a line with its offset, Code marked: enough to decode
// the stream offline and tell a step that read the wrong number of bytes from bytecode that changed under it.
void DumpScriptBytes(uint32_t data, uint32_t count, uint32_t code) {
  const uint32_t n = count < 4096u ? count : 4096u;
  if (!n || !Access(data, n, false)) {
    REXLOG_ERROR("[bao script]     bytecode {:08X} ({} bytes) not readable", data, count);
    return;
  }
  for (uint32_t off = 0; off < n; off += 64) {
    std::string line;
    for (uint32_t a = data + off; a != data + std::min(n, off + 64); ++a) {
      if (a == code) line += "[";
      line += fmt::format("{:02X}", *Host(a));
      if (a == code) line += "]";
    }
    REXLOG_ERROR("[bao script]     +{:04}: {}", off, line);
  }
}

void DumpScript(const char* why, uint32_t target) {
  ScriptThread* st = t_script;
  if (!st) {
    REXLOG_ERROR("[bao script] {} on a thread that never ran script", why);
    return;
  }
  const uint32_t kept = st->depth < 64 ? st->depth : 64;
  uint32_t sample = kept ? st->frames[kept - 1].node : st->ring[(st->ring_next - 1) & 255u].node;
  if (!g_names.tried && sample) FindNames(sample);
  REXLOG_ERROR("[bao script] {} (target {:08X}) on a script thread: {} script frames running, innermost first "
               "(opcode = the byte before Code, which ProcessInternal and Step read last):",
               why, target, st->depth);
  for (uint32_t k = 0; k < kept && k < 12; ++k) {
    const ScriptThread::Frame& f = st->frames[kept - 1 - k];
    uint32_t code = 0, data = 0, count = 0;
    if (Access(f.stack, 32, false)) code = Ld(f.stack + 16);
    if (Access(f.node + 56, 8, false)) {
      data = Ld(f.node + 56);
      count = Ld(f.node + 60);
    }
    const uint32_t op = Access(code - 1, 1, false) ? *Host(code - 1) : 0xFFFFFFFFu;
    const uint32_t native = op < 256 && Access(kGNatives + op * 4, 4, false) ? Ld(kGNatives + op * 4) : 0;
    REXLOG_ERROR("[bao script]   #{} {} on {} ({}) frame {:08X} code {:08X} (+{} of {}) opcode {:02X} GNatives {:08X} "
                 "({}) bytes {}",
                 k, FullName(f.node), FullName(f.object), ClassName(f.object), f.stack, code,
                 int64_t(code) - int64_t(data), count, op, native, FunctionKind(native), BytesAround(code));
    if (k < 3) DumpScriptBytes(data, count, code);  // test 15: the innermost three functions' whole bytecode
  }
  REXLOG_ERROR("[bao script] this thread's last 256 script calls, oldest first:");
  for (uint32_t i = 0; i < 256; ++i) {
    const RingEntry& e = st->ring[(st->ring_next + i) & 255u];
    if (!e.node) continue;
    REXLOG_ERROR("[bao script]   {} on {} ({}) code +{} result {:08X}", FullName(e.node), FullName(e.object),
                 ClassName(e.object), int64_t(e.code) - int64_t(e.data), e.result);
  }
}

void OnBadCall(PPCContext& ctx, uint8_t*) {
  DumpScript("bad call", ctx.last_indirect_target);
}
// Test 14 crashed with a memory fault inside the interpreter (a "pointer" read out of the bytecode), which the bad call
// observer never saw: the SDK's access violation report now calls this too, on the faulting thread.
void OnFault() {
  DumpScript("memory fault", 0);
}
}  // namespace

static void Checked(PPCContext& ctx, uint8_t* base);

REX_HOOK_RAW(sub_82262C70) {
  static const bool on = REXCVAR_GET(bao_script_check);
  static const bool dump = REXCVAR_GET(bao_script_crash_dump);
  if (!dump) {
    if (on) Checked(ctx, base);
    else __imp__sub_82262C70(ctx, base);
    return;
  }
  static std::once_flag once;
  std::call_once(once, [] {
    rex::runtime::SetBadCallObserver(&OnBadCall);
    rex::memory::SetFaultObserver(&OnFault);
    GNativesCensus();
  });
  ScriptThread* st = ThisThread();
  const uint32_t stack = ctx.r4.u32;
  uint32_t node = 0, code = 0, data = 0;
  if (stack >= 0x10000u) {  // ProcessInternal reads +8 and +20 of it at once anyway
    node = Ld(stack + 8);
    code = Ld(stack + 16);
    if (node >= 0x10000u) data = Ld(node + 56);
  }
  st->ring[st->ring_next++ & 255u] = {node, ctx.r3.u32, code, ctx.r5.u32, data};
  if (st->depth < 64) st->frames[st->depth] = {stack, node, ctx.r3.u32};
  ++st->depth;
  if (on) Checked(ctx, base);
  else __imp__sub_82262C70(ctx, base);
  --st->depth;
}

static void Checked(PPCContext& ctx, uint8_t* base) {
  const auto t0 = std::chrono::steady_clock::now();
  const uint32_t stack = ctx.r4.u32, result = ctx.r5.u32, object = ctx.r3.u32;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    ++g_calls;
    if (Access(stack, 32, false)) {
      const uint32_t node = Ld(stack + 8), code = Ld(stack + 16);
      uint32_t data = 0, count = 0;
      if (Access(node + 56, 8, false)) {
        data = Ld(node + 56);
        count = Ld(node + 60);
      }
      g_ring[g_ring_next++ & 255u] = {node, object, code, result, data};
      if (result && !Access(result, 4, true))
        Trip(node, fmt::format("Result {:08X} is not writable guest memory (r1 {:08X})", result, ctx.r1.u32));
      if (count && count < (16u << 20) && Access(data, count, false)) {
        if (code < data || code >= data + count)
          Trip(node, fmt::format("Code {:08X} outside the bytecode {:08X}+{}", code, data, count));
        Baseline& b = g_baselines[node];
        if (b.data != data || b.count != count) {
          if (b.count) ++g_rebaselines;
          if (g_baseline_bytes + count <= kBaselineCap) {
            g_baseline_bytes += count;
            g_baseline_bytes -= b.bytes.size();
            b.data = data;
            b.count = count;
            b.bytes.assign(Host(data), Host(data) + count);
            b.reported = false;
          }
        } else if (!b.reported && std::memcmp(b.bytes.data(), Host(data), count)) {
          b.reported = true;
          const uint8_t* now = Host(data);
          std::string diff;
          uint32_t first = count, changed = 0;
          for (uint32_t i = 0; i < count; ++i) {
            if (b.bytes[i] == now[i]) continue;
            if (first == count) first = i;
            if (++changed <= 24) diff += fmt::format(" +{}:{:02X}>{:02X}", i, b.bytes[i], now[i]);
          }
          std::string around;
          for (uint32_t i = first >= 8 ? first - 8 : 0; i < count && i < first + 24; ++i)
            around += fmt::format("{:02X}", now[i]);
          Trip(node, fmt::format("bytecode {:08X}+{} changed since its first run: {} bytes,{} (now from +{}: {})",
                                 data, count, changed, diff, first >= 8 ? first - 8 : 0, around));
        }
      }
      if (!g_names_logged && rex::latency::SwapCount() > 1800) {  // ~60 s of play at 30 fps: show the names work
        g_names_logged = true;
        if (!g_names.tried) FindNames(node);
        DumpRing("a sample, 60 s in");
      }
    }
    g_window_ns += uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count());
    ++g_window_calls;
    if (t0 - g_window_start >= std::chrono::seconds(10)) {
      REXLOG_INFO("[bao script] 10 s: {} script calls checked in {:.1f} ms; {} functions kept ({:.1f} MB), {} "
                  "re-copied (moved or reloaded); {} checks tripped so far",
                  g_window_calls, double(g_window_ns) / 1e6, g_baselines.size(), double(g_baseline_bytes) / 1048576.0,
                  g_rebaselines, g_trips);
      g_window_start = t0;
      g_window_ns = 0;
      g_window_calls = 0;
    }
  }
  __imp__sub_82262C70(ctx, base);
}
