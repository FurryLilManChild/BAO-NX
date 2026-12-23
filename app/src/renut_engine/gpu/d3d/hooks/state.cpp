/**
 * @file    gpu/d3d/hooks/state.cpp
 * @brief   N&B's D3D state calls, hooked with the native ports (d3d_native.h).
 *
 * The render and sampler state setters are the ones N&B's state tables name
 * (D3D::InitializeApiState puts them into every device's dispatch table,
 * which the game's inline SetRenderState / SetSamplerState call through).
 * The rest are D3DDevice_Set* and the CDevice internals that write the ring.
 */
#include "renut_engine/gpu/ssasr_host50.h"  // ssasr-nx (2026-11-26, batch 4)
#include <rex/latched_switch.h>  // port 459
#include <cstring>

#include <rex/hook.h>

#include "renut_engine/gpu/banjo_renut_select.h"
#include <rex/types.h>

#include "renut_engine/gpu/d3d/d3d_native.h"
#include "renut_engine/gpu/guest/guest_memory.h"
#include "renut_engine/gpu/banjo_renut_tuning.h"  // blur-nx (2026-11-10, port 76; its key 213): OcclusionQueriesOn
#include "renut_engine/gpu/log.h"
#include "renut_engine/gpu/render/surfaces.h"  // blur-nx (2026-11-10, port 76; its key 215): NoteSurfaceHeader
#include "renut_engine/gpu/backend/queued.h"  // dmc_devil-nx: FlushDeferredVertices (D3DDevice_EndIndexedVertices_hook)
// Port 395 (Gears-NX): real occlusion queries (renut_occlusion_real)
#include "renut_engine/gpu/backend/backend.h"
#include "renut_engine/gpu/banjo_renut_record.h"  // record::ReportCounter
#include "renut_engine/gpu/backend/render_thread.h"
#include "renut_engine/gpu/backend/video.h"
#include "renut_engine/gpu/guest/command_buffers.h"
#include <atomic>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <plume_render_interface.h>
#if defined(PLUME_DEKO3D)
#include <plume_deko3d.h>
#endif
#include <algorithm>
#include <bit>
#include <chrono>

#include <rex/cvar.h>
#include "renut_engine/gpu/occlusion_count_rule.h"  // port 550 (tested)

// katamari-nx (2026-11-24, the collection screen's columns 2 and 4): the game's viewport and scissor calls as given,
// and what the device holds after each, for a short window.
REXCVAR_DEFINE_INT32(katamari_diag_viewport_log_s, 0, "Katamari/Debug",
                     "Diagnostic: this many seconds after the first SetViewport, log the next "
                     "katamari_diag_viewport_log_count SetViewport / SetScissorRect calls with their arguments and the "
                     "device's viewport and window scissor after each ([vplog]; 0 = off)");
REXCVAR_DEFINE_INT32(katamari_diag_viewport_log_count, 400, "Katamari/Debug",
                     "Diagnostic: how many calls katamari_diag_viewport_log_s logs");
// dmc_devil-nx (527367bb, its D3DDevice_EndVertices_hook; BUGLOG DMC-02): see D3DDevice_EndIndexedVertices_hook.
REXCVAR_DEFINE_BOOL(dmc_end_vertices_flush, true, "Banjo/Enhancements",
                    "dmc_devil-nx: the end of a Begin*Vertices draw (EndIndexedVertices, or XDK 21119's called "
                    "EndVertices, where a port binds the same body) queues the device's deferred draw at once, with "
                    "its vertices and indices as the game has written them, as an ordinary draw is queued at its call "
                    "(on the 360 the inline data is complete in the ring at End). Exact: the device's next hook "
                    "copied the same bytes. "
                    "Inert until a port binds the hook. false: the ring pointer restored only, as before")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

using namespace renut::gpu;

namespace {

// Whether this call is in katamari_diag_viewport_log_s's window (game thread only): from that second for 15 s, calls
// that pass 'wanted' (the full-screen ones are thousands a frame), at most katamari_diag_viewport_log_count.
bool ViewportLogOn(bool wanted = true) {
  static const int32_t at = REXCVAR_GET(katamari_diag_viewport_log_s);
  if (at <= 0) [[likely]]
    return false;
  static const auto start = std::chrono::steady_clock::now();
  static int32_t left = REXCVAR_GET(katamari_diag_viewport_log_count);
  const auto since = std::chrono::steady_clock::now() - start;
  if (!wanted || left <= 0 || since < std::chrono::seconds(at) || since > std::chrono::seconds(at + 15))
    return false;
  --left;
  return true;
}

void ViewportLogAfter(const char *what, u32 device) {
  const native::Device d = native::DeviceAt(device);
  if (!d)
    return;
  const auto f = [&](u32 o) { return std::bit_cast<float>(d.W(o)); };
  const u32 tl = d.W(native::off::WindowScissorTL), br = d.W(native::off::WindowScissorBR);
  RGPU_INFO("[vplog]   after {}: viewport {} {} {} {} | scissor rect {} {} {} {} test {} | window {},{} - {},{} | "
            "vport x {} + {} y {} + {}",
            what, f(0x3160), f(0x3164), f(0x3168), f(0x316C), i32(d.W(0x317C)), i32(d.W(0x3180)), i32(d.W(0x3184)),
            i32(d.W(0x3188)), d.W(0x2E48), tl & 0x7FFF, (tl >> 16) & 0x7FFF, br & 0x7FFF, (br >> 16) & 0x7FFF,
            f(0x2908), f(0x290C), f(0x2910), f(0x2914));
}

template <u32 State>
void SetRenderStateHook(u32 device, u32 value) {
  // ssasr-nx (2026-11-26, batch 4 #11): the state's function at compile time; pgr4-nx (A/B 610): the item from the
  // setter line
  const native::SetterHot &h = native::g_setter_hot;
  if (h.on ? h.fixed_states : ::ssasr::host50::On(11)) {
    native::SetRenderStateFixed<State>(native::DeviceAt(device), value);
    return;
  }
  native::SetRenderState(native::DeviceAt(device), State, value);
}

template <u32 State>
void SetSamplerStateHook(u32 device, u32 sampler, u32 value) {
  const native::SetterHot &h = native::g_setter_hot;  // pgr4-nx (A/B 610)
  if (h.on ? h.fixed_samplers : ::ssasr::host50::On(10)) {  // ssasr-nx (2026-11-26, batch 4 #10)
    native::SetSamplerStateFixed<State>(native::DeviceAt(device), sampler, value);
    return;
  }
  native::SetSamplerState(native::DeviceAt(device), sampler, State, value);
}

template <u32 State>
u32 GetRenderStateHook(u32 device) {
  return native::GetRenderState(native::DeviceAt(device), State);
}

template <u32 State>
u32 GetSamplerStateHook(u32 device, u32 sampler) {
  return native::GetSamplerState(native::DeviceAt(device), sampler, State);
}

// The device's AddRef of a resource it hands out (D3DResource_AddRef,
// resource.cpp).
u32 AddRefResource(u32 resource) {
  return native::AddRefResource(resource);
}

// D3DSurface *GetRenderTarget(D3DDevice*, DWORD Index) [0x82636ED0]
u32 D3DDevice_GetRenderTarget_hook(u32 device, u32 index) {
  const native::Device d = native::DeviceAt(device);
  const u32 surface = d && index < 4 ? d.W(native::off::RenderTargets + index * 4) : 0;
  if (surface)
    AddRefResource(surface);
  return surface;
}

// D3DSurface *GetDepthStencilSurface(D3DDevice*) [0x82636F10]
u32 D3DDevice_GetDepthStencilSurface_hook(u32 device) {
  const native::Device d = native::DeviceAt(device);
  const u32 surface = d ? d.W(native::off::DepthStencil) : 0;
  if (surface)
    AddRefResource(surface);
  return surface;
}

// D3DVertexBuffer *GetStreamSource(D3DDevice*, UINT StreamNumber,
//     UINT *pOffsetInBytes, UINT *pStride) [0x82636E40]: the offset is the
// stream's fetch constant address less the buffer's.
u32 D3DDevice_GetStreamSource_hook(u32 device, u32 stream, mapped_u32 offset, mapped_u32 stride) {
  const native::Device d = native::DeviceAt(device);
  if (!d || stream >= 16)
    return 0;
  const u32 buffer = d.W(native::off::StreamSources + stream * 4);
  u32 bytes = 0;
  if (buffer) {
    const u32 fetch = d.W(native::off::TextureFetch + (95 - stream) * 8);
    bytes = fetch - native::GpuAddress(GuestPtr<const be_u32>(buffer)[6]);
    AddRefResource(buffer);
  }
  if (offset)
    *offset = bytes;
  if (stride)
    *stride = u32(d.B(native::off::StreamStrides + stream)) << 2;
  return buffer;
}

// void D3DDevice_GetViewport(D3DDevice*, D3DVIEWPORT9*) [0x82244B18]
void D3DDevice_GetViewport_hook(u32 device, mapped_u32 viewport) {
  const native::Device d = native::DeviceAt(device);
  if (!d || !viewport)
    return;
  for (u32 i = 0; i < 4; ++i)  // fctidz, the low word
    viewport[i] = u32(native::TruncateToI64(d.F(d3d::kDeviceOffsetViewport + i * 4)));  // dmc_devil-nx: d3d.h's (katamari-nx: 0x3170->0x3160)
  viewport[4] = d.W(d3d::kDeviceOffsetViewport + 16);  // min z, 0x3170 (katamari-nx: 0x3180->0x3170)
  viewport[5] = d.W(d3d::kDeviceOffsetViewport + 20);  // max z, 0x3174 (katamari-nx: 0x3184->0x3174)
}

// void D3DDevice_SetClipPlane(D3DDevice*, DWORD Index, const float *pPlane) [0x826370E8]
void D3DDevice_SetClipPlane_hook(u32 device, u32 index, mapped_u32 plane) {
  native::Device d = native::DeviceAt(device);
  if (!d || !plane || index >= 6)
    return;
  for (u32 i = 0; i < 4; ++i)
    d.SetW(0x2820 + index * 16 + i * 4, plane[i]);
  d.Dirty(4, u64(1) << (54 - index));
}

// void D3DDevice_SetVertexFetchConstant(D3DDevice*, UINT VertexFetchRegister,
//     D3DVertexBuffer*, UINT Offset) [0x82637138]: a vertex fetch slot of the
// 3 in a fetch constant, made a vertex fetch constant first.
void D3DDevice_SetVertexFetchConstant_hook(u32 device, u32 reg, u32 vertex_buffer, u32 offset) {
  native::Device d = native::DeviceAt(device);
  const auto *vb = vertex_buffer ? GuestPtr<const be_u32>(vertex_buffer) : nullptr;
  if (!d || !vb || reg > 0x5F)
    return;
  const u32 slot = (0x5F - reg) / 3;
  const u32 part = (0x5F - reg) - slot * 3;
  const u32 constant = native::off::TextureFetch + slot * 24;
  const u32 type = d.W(constant) & 3;
  if (type == 0 || type == 2)
    std::memset(d.bytes + constant, 0, 24);
  d.TouchRange(constant, 24);  // banjo-nx (2026-10-26, banjo_renut_tags)
  d.SetW(constant, native::Insert(d.W(constant), 1, 0, 2));
  d.Dirty(3, u64(1) << (31 - slot));
  d.SetW(constant + part * 8, native::GpuAddress(u32(vb[6]) + offset));
  d.SetW(constant + part * 8 + 4, native::Insert(u32(vb[7]) - offset, 1, 28, 2));
}

// The boolean and integer shader constants (D3DDevice_Set{Vertex,Pixel}
// ShaderConstant{B,I}): bits from 0x2780 (vertex) / 0x2790 (pixel), a word
// of x, y, z bytes each from 0x27A0 / 0x27E0.
void SetShaderConstantsB(u32 device, u32 base, u32 start, mapped_u32 data, u32 count) {
  native::Device d = native::DeviceAt(device);
  if (!d || !data)
    return;
  // pgr4-nx (2026-12-10, the main game thread's host code): each word's bits gathered and set once (SetW's
  // compare-on-set and mark once a word, not once a bool). The same words, the same marks.
  for (u32 i = 0; i < count;) {
    const u32 first = start & 31;
    const u32 n = std::min<u32>(32 - first, count - i);
    u32 mask = 0, bits = 0;
    for (u32 k = 0; k < n; ++k) {
      mask |= 1u << (first + k);
      bits |= (u32(data[i + k]) & 1) << (first + k);
    }
    const u32 word = base + (start >> 5) * 4;
    d.SetW(word, (d.W(word) & ~mask) | bits);
    i += n;
    start += n;
  }
  d.Dirty(4, u64(1) << 56);
}

void SetShaderConstantsI(u32 device, u32 base, u32 start, mapped_u32 data, u32 count) {
  native::Device d = native::DeviceAt(device);
  if (!d || !data)
    return;
  for (u32 i = 0; i < count; ++i) {
    const u32 x = u32(data[i * 4]) & 0xFF, y = u32(data[i * 4 + 1]) & 0xFF;
    const u32 z = u32(data[i * 4 + 2]) & 0xFF;
    d.SetW(base + (start + i) * 4, (z << 16) | (y << 8) | x);
  }
  d.Dirty(4, u64(1) << 56);
}

// void D3DDevice_SetVertexShaderConstantB(D3DDevice*, UINT StartRegister,
//     const BOOL*, UINT BoolCount) [0x821F0B40], and the others alike.
void D3DDevice_SetVertexShaderConstantB_hook(u32 device, u32 start, mapped_u32 data, u32 count) {
  SetShaderConstantsB(device, 0x2780, start, data, count);
}
void D3DDevice_SetPixelShaderConstantB_hook(u32 device, u32 start, mapped_u32 data, u32 count) {
  SetShaderConstantsB(device, 0x2790, start, data, count);
}
void D3DDevice_SetVertexShaderConstantI_hook(u32 device, u32 start, mapped_u32 data, u32 count) {
  SetShaderConstantsI(device, 0x27A0, start, data, count);
}
void D3DDevice_SetPixelShaderConstantI_hook(u32 device, u32 start, mapped_u32 data, u32 count) {
  SetShaderConstantsI(device, 0x27E0, start, data, count);
}

// void D3DDevice_EndIndexedVertices(D3DDevice*) [0x8263ED90]: the inline end
// of BeginIndexedVertices, back to the ring pointer it saved.
// dmc_devil-nx (527367bb): XDK 21119 ends both Begin*Vertices forms with a called D3DDevice_EndVertices (DmC's
// sub_8253A390, "D3DDevice_EndVertices / EndIndexedVertices"); a port at such an XDK binds this body there:
//   BANJO_RENUT_HOOK(sub_<its address>, D3DDevice_EndIndexedVertices_hook);
// The saved ring pointer is d3d.h's kDeviceOffsetVerticesRingEnd (0x3474 here, the literal before), the one
// BeginVertices / BeginIndexedVertices store, so a port's remap of d3d.h moves both.
void D3DDevice_EndIndexedVertices_hook(u32 device) {
  native::Device d = native::DeviceAt(device);
  if (d)
    d.SetW(native::off::Ring, d.W(d3d::kDeviceOffsetVerticesRingEnd));  // katamari-nx: 0x3484->0x3474
  // dmc_devil-nx (dmc_end_vertices_flush): the draw's data is complete here; queued now rather than at the device's
  // next hook (the same bytes: the game writes a Begin*Vertices draw's data only between Begin and End).
  static std::atomic<int8_t> flush_latch{0};  // port 459: latched without a guard
  const bool flush = ::rex::LatchedFlag(flush_latch, [&] { return bool(REXCVAR_GET(dmc_end_vertices_flush)); });
  if (flush && d)
    FlushDeferredVertices(device);
}

// void D3DDevice_SetTexture(D3DDevice*, DWORD Sampler, D3DBaseTexture*,
//     UINT64 PendingMask3) [0x821FE558]; the mask is the sampler's fetch
// constant bit, which the port derives from Sampler.
void D3DDevice_SetTexture_hook(u32 device, u32 sampler, u32 texture) {
  namespace h50 = ::ssasr::host50;
  if (h50::CensusOn()) [[unlikely]] {  // ssasr-nx (2026-11-26, batch 4 #50, #8): its time, and whether it changed anything
    const native::Device d = native::DeviceAt(device);
    const uint64_t before = d ? native::g_touch[d.slot].chunks : 0;
    if (d)
      native::g_touch[d.slot].chunks = 0;
    const uint64_t t0 = h50::Ticks();
    native::SetTexture(d, sampler, texture);
    h50::Add(h50::kTextureTicks, h50::Ticks() - t0);
    h50::Add(h50::kTextureCalls);
    if (d) {
      if (!native::g_touch[d.slot].chunks)
        h50::Add(h50::kTextureSame);
      native::g_touch[d.slot].chunks |= before;
    }
    return;
  }
  native::SetTexture(native::DeviceAt(device), sampler, texture);
}

// void D3DDevice_SetStreamSource(D3DDevice*, UINT StreamNumber, D3DVertexBuffer*,
//     UINT OffsetInBytes, UINT Stride, UINT64 PendingMask3) [0x821F9438]
void D3DDevice_SetStreamSource_hook(u32 device, u32 stream, u32 vertex_buffer, u32 offset,
                                    u32 stride) {
  namespace h50 = ::ssasr::host50;
  if (h50::CensusOn()) [[unlikely]] {  // ssasr-nx (2026-11-26, batch 4 #50, #12)
    const native::Device d = native::DeviceAt(device);
    const uint64_t before = d ? native::g_touch[d.slot].chunks : 0;
    if (d)
      native::g_touch[d.slot].chunks = 0;
    const uint64_t t0 = h50::Ticks();
    native::SetStreamSource(d, stream, vertex_buffer, offset, stride);
    h50::Add(h50::kStreamTicks, h50::Ticks() - t0);
    h50::Add(h50::kStreamCalls);
    if (d) {
      if (!native::g_touch[d.slot].chunks)
        h50::Add(h50::kStreamSame);
      native::g_touch[d.slot].chunks |= before;
    }
    return;
  }
  native::SetStreamSource(native::DeviceAt(device), stream, vertex_buffer, offset, stride);
}

// void D3DDevice_SetIndices(D3DDevice*, D3DIndexBuffer*) [0x821DE438]
void D3DDevice_SetIndices_hook(u32 device, u32 index_buffer) {
  native::SetIndices(native::DeviceAt(device), index_buffer);
}

// void D3DDevice_SetVertexDeclaration(D3DDevice*, D3DVertexDeclaration*) [0x821D5060]
void D3DDevice_SetVertexDeclaration_hook(u32 device, u32 declaration) {
  native::SetVertexDeclaration(native::DeviceAt(device), declaration);
}

// void D3DDevice_SetViewport(D3DDevice*, const D3DVIEWPORT9*) [0x821F2090]
void D3DDevice_SetViewport_hook(u32 device, u32 viewport) {
  static std::atomic<int8_t> vplog_latch{0};  // port 459: latched without a guard
  const bool vplog = ::rex::LatchedFlag(vplog_latch, [&] { return bool(REXCVAR_GET(katamari_diag_viewport_log_s) > 0); });
  const auto *v = vplog ? GuestPtr<const be_u32>(viewport) : nullptr;
  if (v && ViewportLogOn(u32(v[2]) <= 300 || u32(v[3]) <= 300)) [[unlikely]] {
      RGPU_INFO("[vplog] SetViewport(struct {:08X}): {} {} {} {} z {} {}", viewport, u32(v[0]), u32(v[1]), u32(v[2]),
                u32(v[3]), std::bit_cast<float>(u32(v[4])), std::bit_cast<float>(u32(v[5])));
    native::SetViewport(native::DeviceAt(device), viewport);
    ViewportLogAfter("SetViewport", device);
    return;
  }
  native::SetViewport(native::DeviceAt(device), viewport);
}

// void D3D::SetViewport(D3DDevice*, float X, float Y, float Width, float Height,
//     float MinZ, float MaxZ) [0x821F2110]
void D3D_SetViewport_hook(u32 device, float x, float y, float width, float height, float min_z,
                          float max_z) {
  static std::atomic<int8_t> vplog_latch{0};  // port 459: latched without a guard
  const bool vplog = ::rex::LatchedFlag(vplog_latch, [&] { return bool(REXCVAR_GET(katamari_diag_viewport_log_s) > 0); });
  if (vplog && ViewportLogOn(width <= 300.0f || height <= 300.0f)) [[unlikely]] {
    RGPU_INFO("[vplog] D3D::SetViewport(floats): {} {} {} {} z {} {}", x, y, width, height, min_z, max_z);
    native::SetViewport(native::DeviceAt(device), x, y, width, height, min_z, max_z);
    ViewportLogAfter("D3D::SetViewport", device);
    return;
  }
  native::SetViewport(native::DeviceAt(device), x, y, width, height, min_z, max_z);
}

// void D3DDevice_SetScissorRect(D3DDevice*, const RECT*) [0x821F2368]
void D3DDevice_SetScissorRect_hook(u32 device, mapped_u32 rect) {
  if (!rect)
    return;
  static std::atomic<int8_t> vplog_latch{0};  // port 459: latched without a guard
  const bool vplog = ::rex::LatchedFlag(vplog_latch, [&] { return bool(REXCVAR_GET(katamari_diag_viewport_log_s) > 0); });
  const bool log = vplog && ViewportLogOn(!(u32(rect[0]) == 0 && u32(rect[1]) == 0 &&
                                            ((u32(rect[2]) == 65535 && u32(rect[3]) == 65535) ||
                                             (u32(rect[2]) == 1280 && u32(rect[3]) == 720))));
  if (log) [[unlikely]]
    RGPU_INFO("[vplog] SetScissorRect: {} {} {} {}", i32(u32(rect[0])), i32(u32(rect[1])), i32(u32(rect[2])),
              i32(u32(rect[3])));
  native::SetScissorRect(native::DeviceAt(device), i32(u32(rect[0])), i32(u32(rect[1])),
                         i32(u32(rect[2])), i32(u32(rect[3])));
  if (log) [[unlikely]]
    ViewportLogAfter("SetScissorRect", device);
}

// void D3D::SetSurfaceClip(CDevice*, int, int, int, int) [0x821F2460]: the
// window scissor and per-tile clip packets, nothing else.
void D3D_SetSurfaceClip_hook(u32 /*device*/, u32, u32, u32, u32) {}

// void D3DDevice_SetRenderTarget(D3DDevice*, DWORD Index, D3DSurface*) [0x82248BD0]
void D3DDevice_SetRenderTarget_hook(u32 device, u32 index, u32 surface) {
  NoteSurfaceHeader(surface);  // blur-nx (2026-11-10, port 76; its key 215: blur_renut_stack_surface_headers)
  native::SetRenderTarget(native::DeviceAt(device), index, surface);
}

// void D3DDevice_SetDepthStencilSurface(D3DDevice*, D3DSurface*) [0x82248FB0]
void D3DDevice_SetDepthStencilSurface_hook(u32 device, u32 surface) {
  NoteSurfaceHeader(surface);  // blur-nx (2026-11-10, port 76; its key 215: blur_renut_stack_surface_headers)
  native::SetDepthStencilSurface(native::DeviceAt(device), surface);
}

// void D3D::SetSurfaceInfo(CDevice*, D3DSurface*) [0x82248F20]
void D3D_SetSurfaceInfo_hook(u32 device, u32 surface) {
  native::SetSurfaceInfo(native::DeviceAt(device), surface);
}

// void D3DDevice_SetPredication(D3DDevice*, DWORD PredicationMask) [0x821F9A48]
void D3DDevice_SetPredication_hook(u32 device, u32 mask) {
  native::SetPredication(native::DeviceAt(device), mask);
}

// void D3DDevice_SetCommandBufferPredication(D3DDevice*, DWORD TilePredication,
//     DWORD RunPredication) [0x826411C0]
void D3DDevice_SetCommandBufferPredication_hook(u32 device, u32 tile_predication,
                                                u32 run_predication) {
  native::SetCommandBufferPredication(native::DeviceAt(device), tile_predication,
                                      run_predication);
}

// void D3DDevice_SetShaderGPRAllocation(D3DDevice*, DWORD Flags,
//     DWORD VertexShaderCount, DWORD PixelShaderCount) [0x821EFD38]
void D3DDevice_SetShaderGPRAllocation_hook(u32 device, u32 flags, u32 vertex_count,
                                           u32 pixel_count) {
  native::SetShaderGPRAllocation(native::DeviceAt(device), flags, vertex_count, pixel_count);
}

// void D3D::CleanupGprAllocationSetup(CDevice*) [0x82637208]
void D3D_CleanupGprAllocationSetup_hook(u32 device) {
  native::CleanupGprAllocationSetup(native::DeviceAt(device));
}

// void D3DDevice_SetScreenExtentQueryMode(D3DDevice*, D3DSCREENEXTENTQUERYMODE)
// [0x826414C0]
void D3DDevice_SetScreenExtentQueryMode_hook(u32 device, u32 mode) {
  native::SetScreenExtentQueryMode(native::DeviceAt(device), mode);
}

// void D3DDevice_UnsetAll(D3DDevice*) [0x82634C10]
void D3DDevice_UnsetAll_hook(u32 device) {
  native::UnsetAll(native::DeviceAt(device));
}

// void D3D::ResetAllState(CDevice*, BOOL) [0x82255C98]
void D3D_ResetAllState_hook(u32 device, u32 /*skip_packets*/) {
  native::ResetAllState(native::DeviceAt(device));
}

// void D3D::InvalidateConstants(D3DDevice*) [0x82634B90]
void D3D_InvalidateConstants_hook(u32 device) {
  native::InvalidateConstants(native::DeviceAt(device));
}

// void D3DDevice_BlockUntilIdle(D3DDevice*) [0x82640010] (IDA: the second
// D3D::InvalidateConstants): waits for the device's current fence (N&B calls
// it before releasing a device).
void D3DDevice_BlockUntilIdle_hook(u32 device) {
  native::InvalidateConstantsAndWait(native::DeviceAt(device));
}

} // namespace

// blur-nx (2026-11-10/11, port 76; its key 213: blur_renut_occlusion_queries): D3DQuery_GetData's answer. Renut runs no
// GPU packets, so the counts an occlusion query waits for never come: under Renut, Issue(END) leaves the sample blocks
// as they were (zeros, then whatever the memory held) and GetData said "not ready" to every query for ever, so whatever
// a game hides by a query was never drawn (Blur's light glows, the tail lights' red glow). AnswerOcclusionQuery, called
// before the game's own GetData runs, writes into every block of an issued occlusion query what the reference's GPU
// writes at the ZPASS event (the SDK's command_processor.cpp, ExecutePacketType3_EVENT_WRITE_ZPD): the block zeroed,
// Total_A and ZPass_A = 1000 samples passed (little-endian, as the GPU writes them), and clears the issue's fence word,
// which GetData compares with the GPU's read pointer: the counts are in.
// The query object as XDK 2.0.11164's GetData reads it (blur-nx, sub_8224CD70; D3DQuery_Issue is sub_8224CAE8, the two
// functions holding the 0xFFFFFEED sentinel): type 9 (occlusion) at +4, issued (bit 0x40) in the byte at +20, the fence
// at +24, up to 30 sample-block pointers from +28 and their number at +148, 64-byte blocks (END counts at +0, BEGIN at
// +32). A game at another XDK checks its own GetData against this before it registers it.
// Not hooked in the base: Beautiful Katamari's XDK 2.0.5632 image links no D3DQuery_Issue / GetData (no instruction or
// data word of it holds 0xFFFFFEED). A game whose image has GetData adds RENUT_D3DQUERY_GETDATA_HOOK(sub_<address>) to
// the hook list below (or calls AnswerOcclusionQuery from a GetData hook of its own), and runs post-codegen again
// (tools/post_codegen.py: direct_calls.py --redo) so GetData's callers go through the hooked entry.
namespace renut::gpu::native {
namespace {
constexpr u32 kQueryFakeSamples = 1000;  // the SDK's query_occlusion_fake_sample_count
u32 QueryBe(const u8 *p) { return u32(p[0]) << 24 | u32(p[1]) << 16 | u32(p[2]) << 8 | u32(p[3]); }
void QueryLe(u8 *p, u32 v) {
  p[0] = u8(v);
  p[1] = u8(v >> 8);
  p[2] = u8(v >> 16);
  p[3] = u8(v >> 24);
}
}  // namespace

// blur-nx (2026-11-11, port 76; its key 213): a query block's physical address as the game's GetData forms it from a
// pointer at query +28: (p & 0x1FFFFFFF) + (((p >> 20) + 0x200) & 0x1000), read through the 0xC0000000 mapping. A
// pointer in the 0xE0000000 range (Blur's blocks: E6D8DFC0) is a page further on (the console's 4 KB offset of that
// range). Answers written at the pointer's own page were never read: GetData read the sentinel there and said not ready.
u32 QueryBlockPhysical(u32 p) { return (p & 0x1FFFFFFFu) + ((((p >> 20) + 0x200u) & 0x1000u)); }

// Port 395 (Gears-NX, StevensND/Gears-NX 1.0.0, 2026-11-20; renut_occlusion_real, off): real occlusion queries. A game
// that culls by occlusion queries (Gears' UE3 culls nearly everything it draws by them) read "1000 samples passed" for
// every one, so nothing behind a wall was ever culled. With this on (deko3d), the game's D3DQuery_Issue (a port's
// RENUT_D3DQUERY_ISSUE_HOOK) puts a samples-passed report of the GPU (DkCounter_SamplesPassed) into the render
// thread's stream at BEGIN and END, in order with the draws, into a ring of report pairs; AnswerOcclusionQuery (the
// port's RENUT_D3DQUERY_GETDATA_HOOK, blur_renut_occlusion_queries on) answers END minus BEGIN once the GPU has written
// both (each report's timestamp word, zeroed when its pair is handed out, no longer 0), and 1000 until then, as before:
// never a wait (UE3 spins on GetData until it is ready, so a query the GPU has not run yet reads visible instead of
// stalling the game on the GPU). Gears' console: 442,000 -> 317,000-335,000 draws a 10 s, GPU 28.5 -> 24.1 ms, render
// thread 23.2 -> 16.4 ms, 23 -> 26-27 fps; a picture change only in that culled primitives are not drawn, as on the 360.
// The query object's layout (the type at +4, the issued state, the fence, the blocks and their count) is the XDK's:
// this file's is Blur's XDK; Gears' 2.0.3529 had to change AnswerOcclusionQuery's offsets (its docs/gears-notes.md).
REXCVAR_DEFINE_BOOL(renut_occlusion_real, false, "Banjo/Renut",
                    "deko3d, with blur_renut_occlusion_queries and a port's D3DQuery_Issue and GetData hooks: occlusion "
                    "queries answered with the GPU's real count of samples passed when it is in by the time the game "
                    "asks (visible until then): primitives behind walls culled as on the 360 (Gears-NX: 23 -> 26-27 "
                    "fps). false: every query reads 1000 samples passed, as before. Live (bao-nx: the port menu's "
                    "\"Real occlusion queries\" row)");

namespace {
constexpr u32 kOcclusionPairs = 4096;  // ~100 queries a frame: a pair is handed out again ~40 frames later
// Port 550 (fnxf_xiii-2, renut_edram_stencil): report pairs of the renderer's own draws inside an open query, after the
// query pairs in the same pool (OcclusionExcludeBeginLocked); a query pair keeps up to kExclusionsPerPair of them.
constexpr u32 kExcludePairs = 64, kExclusionsPerPair = 4;
std::unique_ptr<plume::RenderQueryPool> g_occlusion_pool;           // render thread
std::atomic<const volatile uint64_t *> g_occlusion_words{nullptr};  // its memory (CPU uncached), 2 words a report
std::atomic<bool> g_occlusion_pool_asked{false};
std::mutex g_occlusion_mutex;
struct OcclusionPair {
  u32 pair = 0;
  bool ended = false;
  // pgr3-nx (2026-12-01, OcclusionLatest): the ended pairs this query object had before, newest first. A game that
  // issues the same query every frame and reads it before issuing it again (PGR3's sun glare) would never find its
  // newest pair in: under Renut the render thread and the GPU run a frame or two behind the game.
  u32 older[3] = {};
  u32 older_count = 0;
  uint64_t begun_ns = 0;  // pgr3-nx: when the newest pair's BEGIN was issued (steady clock), for OcclusionLatest
};
std::unordered_map<u32, OcclusionPair> g_occlusion_queries;  // by query object; g_occlusion_mutex
u32 g_occlusion_next = 0;
std::atomic<uint64_t> g_occlusion_counts[4];  // answered with a count above 0, with 0, not in yet, without a pair
// bao-nx (2026-12-17, test 11): the GPU time inside each answered pair (its END report's timestamp less its BEGIN's: the
// query's own draws, from the reports the queries write anyway, so nothing added on the GPU), summed once a pair
// (g_occlusion_timed, cleared at its BEGIN) and logged every 10 s (OcclusionSamples).
std::atomic<uint8_t> g_occlusion_timed[kOcclusionPairs];
std::atomic<uint64_t> g_occlusion_gpu_ticks{0}, g_occlusion_gpu_pairs{0};
// bao-nx (2026-12-22): each pair's answer once the GPU's counts were in (the count + 1; 0: not answered yet), cleared at
// its BEGIN. The reports are in CPU-uncached memory and Batman reads a query about four times (test 17: 115,000 answers
// for 28,071 pairs in one window): the later reads take the count from here. The same answer: a pair's two reports, and the
// renderer's own draws inside it, do not change after its END report is written.
std::atomic<uint64_t> g_occlusion_memo[kOcclusionPairs];
// pgr3-nx (2026-12-01): host samples per guest sample of each pair's draws (the render thread's
// g_occlusion_draw_ratio at its END; 0: no draw between, taken as 1).
std::atomic<float> g_occlusion_ratio[kOcclusionPairs];
// Port 550: each query pair's exclusions (the renderer's own draws while it was open: indices into the exclusion pairs);
// g_occlusion_mutex. Render thread: the open pair and the next exclusion pair.
struct OcclusionExclusions {
  u32 slot[kExclusionsPerPair] = {};
  u32 count = 0;
};
OcclusionExclusions g_occlusion_excl[kOcclusionPairs];
u32 g_occlusion_open_pair = UINT32_MAX;
u32 g_occlusion_excl_next = 0;
int32_t g_occlusion_excl_pending = -1;  // the exclusion pair begun and not ended (-1: none)
}  // namespace
bool g_occlusion_query_open = false;  // render thread: between a BEGIN and its END (draw.cpp keeps such draws)
float g_occlusion_draw_ratio = 0.0f;  // render thread: render/draw.cpp's BindTargets, inside a query (pgr3-nx)

// bao-nx (2026-12-16, a port menu toggle, so several things can be tested in one
// session): renut_occlusion_real switched while the game runs (SetRealOcclusionLive, the port menu). What the
// device can do is still decided once; the switch itself is read at every call.
std::atomic<int> g_occlusion_real_live{-1};  // -1: not read yet (the setting's value at the first call)

bool RealOcclusionOn() {
#if defined(PLUME_DEKO3D)
  static const bool capable = IsDeko3D() && banjo::renut_gpu::OcclusionQueriesOn();
  if (!capable)
    return false;
  int live = g_occlusion_real_live.load(std::memory_order_relaxed);
  if (live < 0) {
    int expected = -1;
    g_occlusion_real_live.compare_exchange_strong(expected, REXCVAR_GET(renut_occlusion_real) ? 1 : 0);
    live = g_occlusion_real_live.load(std::memory_order_relaxed);
  }
  return live != 0;
#else
  return false;
#endif
}

// bao-nx (2026-12-16): the port menu's row. Off: the queries handed a pair and not ended are dropped (their END is not
// seen while off), and the render thread is told no query is open, so no draw is held as inside one; every query reads
// visible (1000 samples passed) from the next GetData. On: the next BEGIN hands out pairs again (the ring is made at
// the first one if it is not there yet).
void SetRealOcclusionLive(bool on) {
  const int was = g_occlusion_real_live.exchange(on ? 1 : 0, std::memory_order_relaxed);
  if (was == (on ? 1 : 0))
    return;
  RGPU_INFO("[renut] occlusion queries: real answers {} (the port menu)", on ? "on" : "off");
  if (on)
    return;
  {
    std::lock_guard lock(g_occlusion_mutex);
    g_occlusion_queries.clear();
  }
  render_thread::Queue([] {
    g_occlusion_query_open = false;
    g_occlusion_open_pair = UINT32_MAX;
    g_occlusion_excl_pending = -1;
  });
}

namespace {
void OcclusionReportLocked(u32 index) {
#if defined(PLUME_DEKO3D)
  VideoState &s = State();
  // Through the record wrapper: with the deko3d command stage (port 251) the list is the stage's proxy (plume's own call
  // on it aborted deko3d at the first query in Gears-NX).
  if (s.command_list && g_occlusion_pool)
    banjo::renut_gpu::record::ReportCounter(s.command_list, g_occlusion_pool.get(), index, 2);  // DkCounter_SamplesPassed
#else
  (void)index;
#endif
}
}  // namespace

// D3DQuery_Issue(query, flags), on the game's thread, after the game's own: BEGIN (flags bit 2) hands the query a pair
// and queues its first report, END (bit 1) its second; the draws between went into the stream in between (the deferred
// Begin*Vertices ones are flushed first).
void NoteOcclusionIssue(u32 query, u32 flags) {
  if (!RealOcclusionOn())
    return;
  const u8 *q = GuestPtr<u8>(query);
  if (!q || QueryBe(q + 4) != 9 || !(flags & 3))
    return;
  const u32 device_va = QueryBe(q);
  if (IsRecordingCommandBuffer(device_va))
    return;
  const volatile uint64_t *words = g_occlusion_words.load(std::memory_order_acquire);
  if (!words) {
    if (!g_occlusion_pool_asked.exchange(true)) {
      render_thread::Queue([] {
        VideoState &s = State();
        g_occlusion_pool = s.device ? s.device->createQueryPool((kOcclusionPairs + kExcludePairs) * 2) : nullptr;
#if defined(PLUME_DEKO3D)
        if (g_occlusion_pool)
          g_occlusion_words.store(plume::Deko3DQueryPoolWords(g_occlusion_pool.get()), std::memory_order_release);
#endif
        RGPU_INFO("[renut] occlusion queries: a ring of {} report pairs {} (renut_occlusion_real)", kOcclusionPairs,
                  g_occlusion_pool ? "made" : "NOT made");
      });
    }
    return;
  }
  FlushDeferredVertices(device_va);
  u32 index;
  {
    std::lock_guard lock(g_occlusion_mutex);
    if (flags & 2) {  // BEGIN
      const u32 pair = g_occlusion_next++ % kOcclusionPairs;
      auto *w = const_cast<uint64_t *>(words) + size_t(pair) * 4;  // both reports' value and timestamp words
      w[0] = w[1] = w[2] = w[3] = 0;
      OcclusionPair next{pair, false};
      next.begun_ns = uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                   std::chrono::steady_clock::now().time_since_epoch()).count());
      // pgr3-nx (2026-12-01): the query's earlier pairs kept, newest first (OcclusionLatest); OcclusionSamples (Gears)
      // reads only the newest, as before.
      if (const auto it = g_occlusion_queries.find(query); it != g_occlusion_queries.end()) {
        const OcclusionPair &was = it->second;
        if (was.ended)
          next.older[next.older_count++] = was.pair;
        for (u32 i = 0; i < was.older_count && next.older_count < 3; ++i)
          next.older[next.older_count++] = was.older[i];
      }
      g_occlusion_queries[query] = next;
      g_occlusion_excl[pair].count = 0;  // port 550: the pair's exclusions start again
      g_occlusion_timed[pair].store(0, std::memory_order_relaxed);  // bao-nx: timed again once answered
      g_occlusion_memo[pair].store(0, std::memory_order_relaxed);   // bao-nx: and answered from its reports again
      index = pair * 2;
    } else {  // END
      const auto it = g_occlusion_queries.find(query);
      if (it == g_occlusion_queries.end() || it->second.ended)
        return;
      it->second.ended = true;
      index = it->second.pair * 2 + 1;
    }
  }
  const bool begin = (flags & 2) != 0;
  render_thread::Queue([index, begin] {
    OcclusionReportLocked(index);
    // pgr3-nx (2026-12-01): the units of the pair's count, from the targets its draws went to (BindTargets).
    if (begin)
      g_occlusion_draw_ratio = 0.0f;
    else
      g_occlusion_ratio[index / 2].store(g_occlusion_draw_ratio, std::memory_order_release);
    g_occlusion_query_open = begin && RealOcclusionOn();  // bao-nx: a BEGIN queued as the menu turned it off
    g_occlusion_open_pair = g_occlusion_query_open ? index / 2 : UINT32_MAX;  // port 550: the pair the renderer's own draws are taken off
  });
}

// Port 550 (fnxf_xiii-2, renut_edram_stencil; gpu/occlusion_count_rule.h): the renderer's own samples inside a query
// pair (its exclusions' report pairs); false while any of them is not written yet.
bool PairOwnSamples(u32 pair, const volatile uint64_t *words, uint64_t &own) {
  own = 0;
  OcclusionExclusions excl;
  {
    std::lock_guard lock(g_occlusion_mutex);
    excl = g_occlusion_excl[pair % kOcclusionPairs];
  }
  for (u32 i = 0; i < excl.count && i < kExclusionsPerPair; ++i) {
    const volatile uint64_t *w = words + size_t(kOcclusionPairs + excl.slot[i] % kExcludePairs) * 4;
    if (!w[1] || !w[3])
      return false;
    own += OcclusionOwnSamples(w[0], w[2]);
  }
  return true;
}

// Port 550 (renut_edram_stencil, render/draw.cpp EdramStencilFromColourLocked): render thread, State().mutex held. The
// renderer's own draws between these two, while a game query is open, are kept out of its count: a pair of reports of
// their own around them, taken off the query's when it is answered. Nothing while no query is open.
void OcclusionExcludeBeginLocked() {
  g_occlusion_excl_pending = -1;
  if (!RealOcclusionOn() || !g_occlusion_query_open || g_occlusion_open_pair >= kOcclusionPairs)
    return;
  const volatile uint64_t *words = g_occlusion_words.load(std::memory_order_acquire);
  if (!words)
    return;
  const u32 e = g_occlusion_excl_next++ % kExcludePairs;
  auto *w = const_cast<uint64_t *>(words) + size_t(kOcclusionPairs + e) * 4;
  w[0] = w[1] = w[2] = w[3] = 0;
  OcclusionReportLocked((kOcclusionPairs + e) * 2);
  g_occlusion_excl_pending = int32_t(e);
}

void OcclusionExcludeEndLocked() {
  if (g_occlusion_excl_pending < 0)
    return;
  const u32 e = u32(g_occlusion_excl_pending);
  g_occlusion_excl_pending = -1;
  OcclusionReportLocked((kOcclusionPairs + e) * 2 + 1);
  if (g_occlusion_open_pair >= kOcclusionPairs)
    return;
  std::lock_guard lock(g_occlusion_mutex);
  OcclusionExclusions &x = g_occlusion_excl[g_occlusion_open_pair];
  if (x.count < kExclusionsPerPair) {
    x.slot[x.count++] = e;
  } else {
    static std::atomic<bool> told{false};
    if (!told.exchange(true))
      RGPU_INFO("[renut] occlusion queries: more than {} renderer draws in one query: the rest counted as the game's "
                "(renut_edram_stencil)", kExclusionsPerPair);
  }
}

// pgr3-nx (2026-12-01, the user: "please fix the sun glare"; renut_occlusion_real): the newest of a query object's
// pairs (its last BEGIN / END, then up to three before it) that the GPU has written both reports of, its count in
// guest samples (divided by g_occlusion_ratio: the render scale squared and the host's samples per pixel over the
// guest's). Unlike OcclusionSamples (Gears: the newest pair or visible), a game reading a query each frame before it
// issues it again gets a count a frame or two old.
// The answer (d3d_native.h OcclusionAnswer): kOcclusionIn with the count; kOcclusionPending while the query was issued
// under a second ago and no pair is in (a GetData hook answers "not ready", S_FALSE, as the console's D3D does while its
// GPU has not written the counts); kOcclusionNever for a query never issued (the console's GetData then sums blocks
// holding no counts: S_OK, 0 samples; PGR3's glare issues a query only after a GetData that said S_OK, so answering
// S_FALSE there stopped every glare query for good: Ryujinx run ryuglare4); kOcclusionStale when it has been pending
// for a second (a GPU that writes no reports: the hook answers as without real queries); kOcclusionOff.
int OcclusionLatest(u32 query, u32 &samples) {
  if (!RealOcclusionOn())
    return kOcclusionOff;
  const volatile uint64_t *words = g_occlusion_words.load(std::memory_order_acquire);
  if (!words)
    return kOcclusionNever;  // the pool is being made: its first query is issued after this answer
  u32 pairs[4];
  u32 count = 0;
  bool known = false;
  uint64_t begun_ns = 0;
  {
    std::lock_guard lock(g_occlusion_mutex);
    const auto it = g_occlusion_queries.find(query);
    if (it != g_occlusion_queries.end()) {
      known = true;
      begun_ns = it->second.begun_ns;
      if (it->second.ended)
        pairs[count++] = it->second.pair;
      for (u32 i = 0; i < it->second.older_count; ++i)
        pairs[count++] = it->second.older[i];
    }
  }
  bool in = false;
  for (u32 i = 0; i < count && !in; ++i) {
    const volatile uint64_t *w = words + size_t(pairs[i]) * 4;
    if (!w[1] || !w[3])
      continue;
    const uint64_t a = w[0], b = w[2];
    if (b < a)
      continue;
    uint64_t own = 0;  // port 550: the renderer's own draws inside it
    if (!PairOwnSamples(pairs[i], words, own))
      continue;
    float ratio = g_occlusion_ratio[pairs[i]].load(std::memory_order_acquire);
    if (!(ratio > 0.0f))
      ratio = 1.0f;
    samples = u32(std::min(double(OcclusionGameSamples(a, b, own)) / double(ratio) + 0.5, double(0xFFFFFFFFu)));
    g_occlusion_counts[samples ? 0 : 1].fetch_add(1, std::memory_order_relaxed);
    in = true;
  }
  int answer = kOcclusionIn;
  if (!in) {
    const uint64_t now_ns = uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                         std::chrono::steady_clock::now().time_since_epoch()).count());
    answer = !known ? kOcclusionNever : now_ns - begun_ns < 1'000'000'000ull ? kOcclusionPending : kOcclusionStale;
    g_occlusion_counts[answer == kOcclusionPending ? 2 : 3].fetch_add(1, std::memory_order_relaxed);
  }
  static std::atomic<uint32_t> calls{0};
  const uint32_t n = calls.fetch_add(1, std::memory_order_relaxed) + 1;
  if (n <= 4 || n % 2000 == 0)
    RGPU_INFO("[renut] occlusion queries (renut_occlusion_real, OcclusionLatest), so far: {} with the GPU's count ({} "
              "of them 0 samples), {} not in yet, {} never issued or stale; this one {:08X}: {}",
              g_occlusion_counts[0].load() + g_occlusion_counts[1].load(), g_occlusion_counts[1].load(),
              g_occlusion_counts[2].load(), g_occlusion_counts[3].load(), query,
              in ? fmt::format("{} samples", samples)
                 : std::string(answer == kOcclusionPending ? "not in yet"
                               : answer == kOcclusionNever ? "never issued" : "stale"));
  return answer;
}

// The samples GetData reads for an issued query: the GPU's count once both reports are in, else the fallback.
u32 OcclusionSamples(u32 query, u32 fallback) {
  if (!RealOcclusionOn())
    return fallback;
  const volatile uint64_t *words = g_occlusion_words.load(std::memory_order_acquire);
  u32 pair = 0;
  bool have = false;
  {
    std::lock_guard lock(g_occlusion_mutex);
    const auto it = g_occlusion_queries.find(query);
    if (it != g_occlusion_queries.end() && it->second.ended) {
      pair = it->second.pair;
      have = true;
    }
  }
  u32 samples = fallback;
  if (!have || !words) {
    g_occlusion_counts[3].fetch_add(1, std::memory_order_relaxed);
  } else if (const uint64_t memo = g_occlusion_memo[pair].load(std::memory_order_relaxed)) {
    samples = u32(memo - 1);  // bao-nx (2026-12-22): answered before, no uncached read
    g_occlusion_counts[samples ? 0 : 1].fetch_add(1, std::memory_order_relaxed);
  } else {
    // bao-nx (2026-12-22): every read here goes to memory. The END report's timestamp first: a pair not in yet costs one
    // read, and an answered one reads each word once (six reads before).
    const volatile uint64_t *w = words + size_t(pair) * 4;
    const uint64_t t1 = w[3];
    std::atomic_thread_fence(std::memory_order_acquire);  // the counts are read after the timestamp says they are there
    const uint64_t t0 = t1 ? w[1] : 0;
    uint64_t own = 0;  // port 550: the renderer's own draws inside it
    if (t0 && t1 && PairOwnSamples(pair, words, own)) {
      const uint64_t a = w[0], b = w[2];
      samples = b >= a ? u32(std::min<uint64_t>(OcclusionGameSamples(a, b, own), 0xFFFFFFFFull)) : fallback;
      g_occlusion_memo[pair].store(uint64_t(samples) + 1, std::memory_order_relaxed);
      g_occlusion_counts[samples ? 0 : 1].fetch_add(1, std::memory_order_relaxed);
      if (t1 >= t0 && !g_occlusion_timed[pair].exchange(1, std::memory_order_relaxed)) {
        g_occlusion_gpu_ticks.fetch_add(t1 - t0, std::memory_order_relaxed);
        g_occlusion_gpu_pairs.fetch_add(1, std::memory_order_relaxed);
      }
    } else {
      g_occlusion_counts[2].fetch_add(1, std::memory_order_relaxed);
    }
  }
  static std::atomic<uint32_t> calls{0};
  if ((calls.fetch_add(1, std::memory_order_relaxed) + 1) % 5000 == 0)
    RGPU_INFO("[renut] occlusion queries (renut_occlusion_real), so far: {} answered with the GPU's count ({} of them 0 "
              "samples: culled), {} not in yet (visible), {} without a pair (visible)",
              g_occlusion_counts[0].load() + g_occlusion_counts[1].load(), g_occlusion_counts[1].load(),
              g_occlusion_counts[2].load(), g_occlusion_counts[3].load());
  // bao-nx (2026-12-17, test 11): the GPU time inside the queries, every 10 s (GPU timestamp ticks: 625 / 384 ns).
  static std::atomic<int64_t> last_ns{0};
  const int64_t now_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
                             std::chrono::steady_clock::now().time_since_epoch()).count();
  int64_t was = last_ns.load(std::memory_order_relaxed);
  if (was == 0) {
    last_ns.compare_exchange_strong(was, now_ns, std::memory_order_relaxed);
  } else if (now_ns - was >= 10'000'000'000LL && last_ns.compare_exchange_strong(was, now_ns, std::memory_order_relaxed)) {
    const uint64_t ticks = g_occlusion_gpu_ticks.exchange(0, std::memory_order_relaxed);
    const uint64_t pairs = g_occlusion_gpu_pairs.exchange(0, std::memory_order_relaxed);
    const double ms = double(ticks) * 625.0 / 384.0 / 1e6;
    const double secs = double(now_ns - was) / 1e9;
    RGPU_INFO("[renut] occlusion GPU time: {:.1f} ms a second inside {} answered queries ({:.1f} us each), the last "
              "{:.1f} s", ms / secs, pairs, pairs ? ms * 1000.0 / double(pairs) : 0.0, secs);
  }
  return samples;
}

bool AnswerOcclusionQuery(u32 query) {
  if (!banjo::renut_gpu::OcclusionQueriesOn())
    return false;
  u8 *q = GuestPtr<u8>(query);
  if (!q || QueryBe(q + 4) != 9 || !(q[20] & 0x40))
    return false;
  const u32 blocks = std::min<u32>(QueryBe(q + 148), 30);
  // Port 395 (Gears-NX): the GPU's count in the first block and 0 in the rest with renut_occlusion_real; off, 1000 in
  // every block, as before.
  const bool real = RealOcclusionOn();
  u32 samples = real ? OcclusionSamples(query, kQueryFakeSamples) : kQueryFakeSamples;
  bool answered = false;
  for (u32 i = 0; i < blocks; ++i) {
    const u32 pointer = QueryBe(q + 28 + 4 * i);
    if (!pointer)
      continue;
    // Every issued query, not only blocks holding the sentinel (under Renut they hold zeros or leftover memory): the
    // reference's answer for every query is 1000 passed.
    u8 *block = GuestPhysicalPtr<u8>(QueryBlockPhysical(pointer));
    std::memset(block, 0, 64);
    QueryLe(block + 0, samples);   // Total_A
    QueryLe(block + 16, samples);  // ZPass_A
    if (real)
      samples = 0;  // port 395: the later blocks add nothing (the count is the first block's)
    answered = true;
  }
  if (answered) {
    std::memset(q + 24, 0, 4);
    static uint32_t logged = 0;
    if (logged++ < 4)
      RGPU_INFO("[renut] occlusion query {:08X}: {} block(s) answered with {} samples passed, as the reference's GPU "
                "does (blur_renut_occlusion_queries)", query, blocks, kQueryFakeSamples);
  }
  return answered;
}
}  // namespace renut::gpu::native

// blur-nx (2026-11-10/11, port 76; its key 213): D3DQuery_GetData(query, data, size, flags) at the game's own address:
// the answer above, then the game's GetData (its __imp__), whose result the game gets. Under the emulated renderer the
// game's GetData alone (BANJO_RENUT_HOOK). One line in the hook list: RENUT_D3DQUERY_GETDATA_HOOK(sub_8224CD70);
// (blur-nx's address; the base registers none, see AnswerOcclusionQuery).
#define RENUT_D3DQUERY_GETDATA_HOOK(subroutine)                                                                   \
  REX_IMPORT(__imp__##subroutine, renut_query_get_data_original_##subroutine, u32(u32, u32, u32, u32));          \
  static u32 renut_query_get_data_##subroutine(u32 query, u32 data, u32 size, u32 flags) {                        \
    ::renut::gpu::native::AnswerOcclusionQuery(query);                                                            \
    return renut_query_get_data_original_##subroutine(query, data, size, flags);                                  \
  }                                                                                                               \
  BANJO_RENUT_HOOK(subroutine, renut_query_get_data_##subroutine)

// Port 395 (Gears-NX; renut_occlusion_real): a port's D3DQuery_Issue (the device at query +0, flags bit 2 BEGIN, bit 1
// END), the game's own first, then the query's report into the render thread's stream. One line in the hook list:
// RENUT_D3DQUERY_ISSUE_HOOK(sub_82242AC0); (Gears' address; the base registers none).
#define RENUT_D3DQUERY_ISSUE_HOOK(subroutine)                                                                     \
  REX_IMPORT(__imp__##subroutine, renut_query_issue_original_##subroutine, void(u32, u32));                       \
  static void renut_query_issue_##subroutine(u32 query, u32 flags) {                                              \
    renut_query_issue_original_##subroutine(query, flags);                                                        \
    ::renut::gpu::native::NoteOcclusionIssue(query, flags);                                                       \
  }                                                                                                               \
  BANJO_RENUT_HOOK(subroutine, renut_query_issue_##subroutine)

// Port 629 (nier-nx dc28b744, 2026-12-08; LoLrD/nier-nx): the XDK's D3DDevice_GpuLoadShaderConstantF4Pointer(device,
// pixel, start, count, constant buffer, offset in vectors) loads a shader's float constants from a constant buffer by a
// LOAD_ALU_CONSTANT packet the game's own code writes into its ring, past every SetShaderConstantF: Renut never saw them
// (NieR's sky, many of its materials and every effect pass drew with the constants before). At the game's own address the
// constants are copied from the buffer (its data address at +24, as a vertex buffer's) into the device's m_Constants and
// their groups marked in m_Pending, as SetVertexShaderConstantF / SetPixelShaderConstantF do. Hardened: at most 256
// registers, the device, the buffer and its data checked. renut_gpu_load_shader_constants = false: the game's own
// function, as before. One line in the hook list: RENUT_GPU_LOAD_SHADER_CONSTANTS_HOOK(sub_8260C7D0); (NieR's address;
// the base registers none: Katamari does not call it).
REXCVAR_DEFINE_BOOL(renut_gpu_load_shader_constants, true, "Renut",
                    "A port's D3DDevice_GpuLoadShaderConstantF4Pointer (RENUT_GPU_LOAD_SHADER_CONSTANTS_HOOK) copies "
                    "the constants into the device as SetShaderConstantF does (nier-nx). false: the game's own "
                    "function, whose ring packet Renut does not read")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
namespace renut::gpu::native {
bool GpuLoadShaderConstantsOn() {
  static const bool on = REXCVAR_GET(renut_gpu_load_shader_constants);
  return on;
}
void GpuLoadShaderConstantF4Pointer(u32 device_va, u32 pixel, u32 start, u32 count, u32 buffer_va, u32 offset) {
  auto *device = GuestPtr<d3d::Device>(device_va);
  const auto *buffer = GuestPtr<const be_u32>(buffer_va);
  if (!device || !buffer || !count || start >= 256)
    return;
  count = std::min(count, 256u - start);
  const u32 data_va = u32(buffer[6]) + offset * 16;
  const auto *data = GuestPtr<const u8>(data_va);
  if (!data)
    return;
  auto *registers = pixel ? device->m_Constants.PixelShaderF : device->m_Constants.VertexShaderF;
  std::memcpy(registers[start], data, size_t(count) * 16);
  uint64_t mask = 0;
  for (u32 group = start >> 2; group <= (start + count - 1) >> 2; ++group)
    mask |= uint64_t(1) << (63 - group);
  device->m_Pending[pixel ? 1 : 0] = uint64_t(device->m_Pending[pixel ? 1 : 0]) | mask;
  static uint32_t logged = 0;
  if (logged++ < 4)
    RGPU_INFO("[renut] GpuLoadShaderConstantF4Pointer: {} constants {}-{} from {:08X} (renut_gpu_load_shader_constants)",
              pixel ? "pixel" : "vertex", start, start + count - 1, data_va);
}
}  // namespace renut::gpu::native
#define RENUT_GPU_LOAD_SHADER_CONSTANTS_HOOK(subroutine)                                                           \
  REX_IMPORT(__imp__##subroutine, renut_gpu_load_constants_original_##subroutine,                                 \
             void(u32, u32, u32, u32, u32, u32));                                                                \
  static void renut_gpu_load_constants_##subroutine(u32 device, u32 pixel, u32 start, u32 count, u32 buffer,        \
                                                    u32 offset) {                                                   \
    if (::renut::gpu::native::GpuLoadShaderConstantsOn()) {                                                         \
      ::renut::gpu::native::GpuLoadShaderConstantF4Pointer(device, pixel, start, count, buffer, offset);            \
      return;                                                                                                       \
    }                                                                                                               \
    renut_gpu_load_constants_original_##subroutine(device, pixel, start, count, buffer, offset);                    \
  }                                                                                                                 \
  BANJO_RENUT_HOOK(subroutine, renut_gpu_load_constants_##subroutine)

// Render states, by their index in N&B's table (off_82E506F0).
BANJO_RENUT_HOOK(sub_82A69CF8, SetRenderStateHook<10>);  // D3DDevice_SetRenderState_ZEnable  // katamari-nx: N&B sub_82635740, render state 10 setter (state tables, this game index 10)  // bao-nx: D3DDevice_SetRenderState_ZEnable sub_82A69CF8 (state table entry (signature agrees)); was Katamari sub_824DC2F8
BANJO_RENUT_HOOK(sub_82A69D68, SetRenderStateHook<11>);  // D3DDevice_SetRenderState_ZFunc  // katamari-nx: N&B sub_821CB040, render state 11 setter (state tables, this game index 11)  // bao-nx: D3DDevice_SetRenderState_ZFunc sub_82A69D68 (state table entry (signature agrees)); was Katamari sub_824DC368
BANJO_RENUT_HOOK(sub_82A69D38, SetRenderStateHook<12>);  // D3DDevice_SetRenderState_ZWriteEnable  // katamari-nx: N&B sub_82635780, render state 12 setter (state tables, this game index 12)  // bao-nx: D3DDevice_SetRenderState_ZWriteEnable sub_82A69D38 (state table entry (signature agrees)); was Katamari sub_824DC338
BANJO_RENUT_HOOK(sub_82A695F0, SetRenderStateHook<13>);  // D3DDevice_SetRenderState_FillMode  // katamari-nx: N&B sub_8225D148, render state 13 setter (state tables, this game index 13)  // bao-nx: D3DDevice_SetRenderState_FillMode sub_82A695F0 (state table entry (signature agrees)); was Katamari sub_824DBBD8
BANJO_RENUT_HOOK(sub_82A695C0, SetRenderStateHook<14>);  // D3DDevice_SetRenderState_CullMode  // katamari-nx: N&B sub_8225D168, render state 14 setter (state tables, this game index 14)  // bao-nx: D3DDevice_SetRenderState_CullMode sub_82A695C0 (state table entry (signature agrees)); was Katamari sub_824DBBA8
BANJO_RENUT_HOOK(sub_82A69658, SetRenderStateHook<15>);  // D3DDevice_SetRenderState_AlphaBlendEnable  // katamari-nx: N&B sub_821F9748, render state 15 setter (state tables, this game index 15)  // bao-nx: D3DDevice_SetRenderState_AlphaBlendEnable sub_82A69658 (state table entry (signature agrees)); was Katamari sub_824DBC40
BANJO_RENUT_HOOK(sub_82A699E8, SetRenderStateHook<16>);  // D3DDevice_SetRenderState_SeparateAlphaBlendEnable  // katamari-nx: N&B sub_821F96C0, render state 16 setter (state tables, this game index 16)  // bao-nx: D3DDevice_SetRenderState_SeparateAlphaBlendEnable sub_82A699E8 (state table entry (signature agrees)); was Katamari sub_824DBFD0
BANJO_RENUT_HOOK(sub_82A69B10, SetRenderStateHook<17>);  // D3DDevice_SetRenderState_BlendFactor  // katamari-nx: N&B sub_8223D118, render state 17 setter (state tables, this game index 17)  // bao-nx: D3DDevice_SetRenderState_BlendFactor sub_82A69B10 (state table entry); was Katamari sub_824DC100
BANJO_RENUT_HOOK(sub_82A69778, SetRenderStateHook<18>);  // D3DDevice_SetRenderState_SrcBlend  // katamari-nx: N&B sub_821FF1D0, render state 18 setter (state tables, this game index 18)  // bao-nx: D3DDevice_SetRenderState_SrcBlend sub_82A69778 (state table entry (signature agrees)); was Katamari sub_824DBD60
BANJO_RENUT_HOOK(sub_82A69808, SetRenderStateHook<19>);  // D3DDevice_SetRenderState_DestBlend  // katamari-nx: N&B sub_821FF8D8, render state 19 setter (state tables, this game index 19)  // bao-nx: D3DDevice_SetRenderState_DestBlend sub_82A69808 (state table entry (signature agrees)); was Katamari sub_824DBDF0
BANJO_RENUT_HOOK(sub_82A696E8, SetRenderStateHook<20>);  // D3DDevice_SetRenderState_BlendOp  // katamari-nx: N&B sub_821F54F0, render state 20 setter (state tables, this game index 20)  // bao-nx: D3DDevice_SetRenderState_BlendOp sub_82A696E8 (state table entry (signature agrees)); was Katamari sub_824DBCD0
BANJO_RENUT_HOOK(sub_82A69908, SetRenderStateHook<21>);  // D3DDevice_SetRenderState_SrcBlendAlpha  // katamari-nx: N&B sub_82235CD8, render state 21 setter (state tables, this game index 21)  // bao-nx: D3DDevice_SetRenderState_SrcBlendAlpha sub_82A69908 (state table entry (signature agrees)); was Katamari sub_824DBEF0
BANJO_RENUT_HOOK(sub_82A69978, SetRenderStateHook<22>);  // D3DDevice_SetRenderState_DestBlendAlpha  // katamari-nx: N&B sub_821EFB00, render state 22 setter (state tables, this game index 22)  // bao-nx: D3DDevice_SetRenderState_DestBlendAlpha sub_82A69978 (state table entry (signature agrees)); was Katamari sub_824DBF60
BANJO_RENUT_HOOK(sub_82A69898, SetRenderStateHook<23>);  // D3DDevice_SetRenderState_BlendOpAlpha  // katamari-nx: N&B sub_821EE830, render state 23 setter (state tables, this game index 23)  // bao-nx: D3DDevice_SetRenderState_BlendOpAlpha sub_82A69898 (state table entry (signature agrees)); was Katamari sub_824DBE80
BANJO_RENUT_HOOK(sub_82A69620, SetRenderStateHook<24>);  // D3DDevice_SetRenderState_AlphaTestEnable  // katamari-nx: N&B sub_82635498, render state 24 setter (state tables, this game index 24)  // bao-nx: D3DDevice_SetRenderState_AlphaTestEnable sub_82A69620 (state table entry (signature agrees)); was Katamari sub_824DBC08
BANJO_RENUT_HOOK(sub_82A69A80, SetRenderStateHook<25>);  // D3DDevice_SetRenderState_AlphaRef  // katamari-nx: N&B sub_82635550, render state 25 setter (state tables, this game index 25)  // bao-nx: D3DDevice_SetRenderState_AlphaRef sub_82A69A80 (state table entry (signature agrees)); was Katamari sub_824DC068
BANJO_RENUT_HOOK(sub_82A69AE0, SetRenderStateHook<26>);  // D3DDevice_SetRenderState_AlphaFunc  // katamari-nx: N&B sub_826355B8, render state 26 setter (state tables, this game index 26)  // bao-nx: D3DDevice_SetRenderState_AlphaFunc sub_82A69AE0 (state table entry (signature agrees)); was Katamari sub_824DC0D0
BANJO_RENUT_HOOK(sub_82A69DA0, SetRenderStateHook<27>);  // D3DDevice_SetRenderState_StencilEnable  // katamari-nx: N&B sub_826357C0, render state 27 setter (state tables, this game index 27)  // bao-nx: D3DDevice_SetRenderState_StencilEnable sub_82A69DA0 (state table entry (signature agrees)); was Katamari sub_824DC3A0
BANJO_RENUT_HOOK(sub_82A69DE0, SetRenderStateHook<28>);  // D3DDevice_SetRenderState_TwoSidedStencilMode  // katamari-nx: N&B sub_82635800, render state 28 setter (state tables, this game index 28)  // bao-nx: D3DDevice_SetRenderState_TwoSidedStencilMode sub_82A69DE0 (state table entry (signature agrees)); was Katamari sub_824DC3E0
BANJO_RENUT_HOOK(sub_82A69E48, SetRenderStateHook<29>);  // D3DDevice_SetRenderState_StencilFail  // katamari-nx: N&B sub_82635868, render state 29 setter (state tables, this game index 29)  // bao-nx: D3DDevice_SetRenderState_StencilFail sub_82A69E48 (state table entry (signature agrees)); was Katamari sub_824DC448
BANJO_RENUT_HOOK(sub_82A69E80, SetRenderStateHook<30>);  // D3DDevice_SetRenderState_StencilZFail  // katamari-nx: N&B sub_826358A0, render state 30 setter (state tables, this game index 30)  // bao-nx: D3DDevice_SetRenderState_StencilZFail sub_82A69E80 (state table entry (signature agrees)); was Katamari sub_824DC480
BANJO_RENUT_HOOK(sub_82A69EB8, SetRenderStateHook<31>);  // D3DDevice_SetRenderState_StencilPass  // katamari-nx: N&B sub_826358D8, render state 31 setter (state tables, this game index 31)  // bao-nx: D3DDevice_SetRenderState_StencilPass sub_82A69EB8 (state table entry (signature agrees)); was Katamari sub_824DC4B8
BANJO_RENUT_HOOK(sub_82A69E18, SetRenderStateHook<32>);  // D3DDevice_SetRenderState_StencilFunc  // katamari-nx: N&B sub_82635838, render state 32 setter (state tables, this game index 32)  // bao-nx: D3DDevice_SetRenderState_StencilFunc sub_82A69E18 (state table entry (signature agrees)); was Katamari sub_824DC418
BANJO_RENUT_HOOK(sub_82A69FB8, SetRenderStateHook<33>);  // D3DDevice_SetRenderState_StencilRef  // katamari-nx: N&B sub_826359D8, render state 33 setter (state tables, this game index 33)  // bao-nx: D3DDevice_SetRenderState_StencilRef sub_82A69FB8 (state table entry (signature agrees)); was Katamari sub_824DC5B8
BANJO_RENUT_HOOK(sub_82A69FD8, SetRenderStateHook<34>);  // D3DDevice_SetRenderState_StencilMask  // katamari-nx: N&B sub_826359F8, render state 34 setter (state tables, this game index 34)  // bao-nx: D3DDevice_SetRenderState_StencilMask sub_82A69FD8 (state table entry (signature agrees)); was Katamari sub_824DC5D8
BANJO_RENUT_HOOK(sub_82A69FF8, SetRenderStateHook<35>);  // D3DDevice_SetRenderState_StencilWriteMask  // katamari-nx: N&B sub_82635A18, render state 35 setter (state tables, this game index 35)  // bao-nx: D3DDevice_SetRenderState_StencilWriteMask sub_82A69FF8 (state table entry (signature agrees)); was Katamari sub_824DC5F8
BANJO_RENUT_HOOK(sub_82A69F18, SetRenderStateHook<36>);  // D3DDevice_SetRenderState_CCWStencilFail  // katamari-nx: N&B sub_82635938, render state 36 setter (state tables, this game index 36)  // bao-nx: D3DDevice_SetRenderState_CCWStencilFail sub_82A69F18 (state table entry (signature agrees)); was Katamari sub_824DC518
BANJO_RENUT_HOOK(sub_82A69F50, SetRenderStateHook<37>);  // D3DDevice_SetRenderState_CCWStencilZFail  // katamari-nx: N&B sub_82635970, render state 37 setter (state tables, this game index 37)  // bao-nx: D3DDevice_SetRenderState_CCWStencilZFail sub_82A69F50 (state table entry (signature agrees)); was Katamari sub_824DC550
BANJO_RENUT_HOOK(sub_82A69F88, SetRenderStateHook<38>);  // D3DDevice_SetRenderState_CCWStencilPass  // katamari-nx: N&B sub_826359A8, render state 38 setter (state tables, this game index 38)  // bao-nx: D3DDevice_SetRenderState_CCWStencilPass sub_82A69F88 (state table entry (signature agrees)); was Katamari sub_824DC588
BANJO_RENUT_HOOK(sub_82A69EE8, SetRenderStateHook<39>);  // D3DDevice_SetRenderState_CCWStencilFunc  // katamari-nx: N&B sub_82635908, render state 39 setter (state tables, this game index 39)  // bao-nx: D3DDevice_SetRenderState_CCWStencilFunc sub_82A69EE8 (state table entry (signature agrees)); was Katamari sub_824DC4E8
BANJO_RENUT_HOOK(sub_82A6A018, SetRenderStateHook<40>);  // D3DDevice_SetRenderState_CCWStencilRef  // katamari-nx: N&B sub_82635A38, render state 40 setter (state tables, this game index 40)  // bao-nx: D3DDevice_SetRenderState_CCWStencilRef sub_82A6A018 (state table entry (signature agrees)); was Katamari sub_824DC618
BANJO_RENUT_HOOK(sub_82A6A038, SetRenderStateHook<41>);  // D3DDevice_SetRenderState_CCWStencilMask  // katamari-nx: N&B sub_82635A58, render state 41 setter (state tables, this game index 41)  // bao-nx: D3DDevice_SetRenderState_CCWStencilMask sub_82A6A038 (state table entry (signature agrees)); was Katamari sub_824DC638
BANJO_RENUT_HOOK(sub_82A6A058, SetRenderStateHook<42>);  // D3DDevice_SetRenderState_CCWStencilWriteMask  // katamari-nx: N&B sub_82635A78, render state 42 setter (state tables, this game index 42)  // bao-nx: D3DDevice_SetRenderState_CCWStencilWriteMask sub_82A6A058 (state table entry (signature agrees)); was Katamari sub_824DC658
BANJO_RENUT_HOOK(sub_82A6A078, SetRenderStateHook<43>);  // D3DDevice_SetRenderState_ClipPlaneEnable  // katamari-nx: N&B sub_8225D188, render state 43 setter (state tables, this game index 43)  // bao-nx: D3DDevice_SetRenderState_ClipPlaneEnable sub_82A6A078 (state table entry (signature agrees)); was Katamari sub_824DC678
BANJO_RENUT_HOOK(sub_82A6A3C0, SetRenderStateHook<44>);  // D3DDevice_SetRenderState_PointSize  // katamari-nx: N&B sub_82635CC0, render state 44 setter (state tables, this game index 44)  // bao-nx: D3DDevice_SetRenderState_PointSize sub_82A6A3C0 (state table entry); was Katamari sub_824DC9A0
BANJO_RENUT_HOOK(sub_82A6A420, SetRenderStateHook<45>);  // D3DDevice_SetRenderState_PointSizeMin  // katamari-nx: N&B sub_82635D20, render state 45 setter (state tables, this game index 45)  // bao-nx: D3DDevice_SetRenderState_PointSizeMin sub_82A6A420 (state table entry); was Katamari sub_824DCA00
BANJO_RENUT_HOOK(sub_82A6A3B0, SetRenderStateHook<46>);  // D3DDevice_SetRenderState_PointSpriteEnable  // katamari-nx: N&B sub_82635CB0, render state 46 setter (state tables, this game index 46)  // bao-nx: D3DDevice_SetRenderState_PointSpriteEnable sub_82A6A3B0 (state table entry (signature agrees)); was Katamari sub_824DC990
BANJO_RENUT_HOOK(sub_82A6A478, SetRenderStateHook<47>);  // D3DDevice_SetRenderState_PointSizeMax  // katamari-nx: N&B sub_822371C0, render state 47 setter (state tables, this game index 47)  // bao-nx: D3DDevice_SetRenderState_PointSizeMax sub_82A6A478 (state table entry); was Katamari sub_824DCA58
BANJO_RENUT_HOOK(sub_82A6A260, SetRenderStateHook<48>);  // D3DDevice_SetRenderState_MultiSampleAntiAlias  // katamari-nx: N&B sub_82635B98, render state 48 setter (state tables, this game index 48)  // bao-nx: D3DDevice_SetRenderState_MultiSampleAntiAlias sub_82A6A260 (state table entry (signature agrees)); was Katamari sub_824DC840
BANJO_RENUT_HOOK(sub_82A6A290, SetRenderStateHook<49>);  // D3DDevice_SetRenderState_MultiSampleMask  // katamari-nx: N&B sub_82635BC8, render state 49 setter (state tables, this game index 49)  // bao-nx: D3DDevice_SetRenderState_MultiSampleMask sub_82A6A290 (state table entry (signature agrees)); was Katamari sub_824DC870
BANJO_RENUT_HOOK(sub_82A6A0D0, SetRenderStateHook<50>);  // D3DDevice_SetRenderState_ScissorTestEnable  // katamari-nx: N&B sub_82635AA8, render state 50 setter (state tables, this game index 50)  // bao-nx: D3DDevice_SetRenderState_ScissorTestEnable sub_82A6A0D0 (state table entry (signature agrees)); was Katamari sub_824DE720
BANJO_RENUT_HOOK(sub_82A6A0E8, SetRenderStateHook<51>);  // D3DDevice_SetRenderState_SlopeScaleDepthBias  // katamari-nx: N&B sub_82635AC0, render state 51 setter (state tables, this game index 51)  // bao-nx: D3DDevice_SetRenderState_SlopeScaleDepthBias sub_82A6A0E8 (state table entry); was Katamari sub_824DC6D0
BANJO_RENUT_HOOK(sub_82A6A1B0, SetRenderStateHook<52>);  // D3DDevice_SetRenderState_DepthBias  // katamari-nx: N&B sub_821CAFA8, render state 52 setter (state tables, this game index 52)  // bao-nx: D3DDevice_SetRenderState_DepthBias sub_82A6A1B0 (state table entry); was Katamari sub_824DC798
BANJO_RENUT_HOOK(sub_82A6A2B0, SetRenderStateHook<53>);  // D3DDevice_SetRenderState_ColorWriteEnable  // katamari-nx: N&B sub_821CAF70, render state 53 setter (state tables, this game index 53)  // bao-nx: D3DDevice_SetRenderState_ColorWriteEnable sub_82A6A2B0 (state table entry (signature agrees)); was Katamari sub_824DC890
BANJO_RENUT_HOOK(sub_82A6A2F0, SetRenderStateHook<54>);  // D3DDevice_SetRenderState_ColorWriteEnable1  // katamari-nx: N&B sub_82635BF0, render state 54 setter (state tables, this game index 54)  // bao-nx: D3DDevice_SetRenderState_ColorWriteEnable1 sub_82A6A2F0 (state table entry (signature agrees)); was Katamari sub_824DC8D0
BANJO_RENUT_HOOK(sub_82A6A330, SetRenderStateHook<55>);  // D3DDevice_SetRenderState_ColorWriteEnable2  // katamari-nx: N&B sub_82635C30, render state 55 setter (state tables, this game index 55)  // bao-nx: D3DDevice_SetRenderState_ColorWriteEnable2 sub_82A6A330 (state table entry (signature agrees)); was Katamari sub_824DC910
BANJO_RENUT_HOOK(sub_82A6A370, SetRenderStateHook<56>);  // D3DDevice_SetRenderState_ColorWriteEnable3  // katamari-nx: N&B sub_82635C70, render state 56 setter (state tables, this game index 56)  // bao-nx: D3DDevice_SetRenderState_ColorWriteEnable3 sub_82A6A370 (state table entry (signature agrees)); was Katamari sub_824DC950
BANJO_RENUT_HOOK(sub_82A6AB50, SetRenderStateHook<57>);  // D3DDevice_SetRenderState_TessellationMode  // katamari-nx: N&B sub_826363C8, render state 57 setter (state tables, this game index 57)  // bao-nx: D3DDevice_SetRenderState_TessellationMode sub_82A6AB50 (state table entry (signature agrees)); was Katamari sub_824DD190
BANJO_RENUT_HOOK(sub_82A6AAE0, SetRenderStateHook<58>);  // D3DDevice_SetRenderState_MinTessellationLevel  // katamari-nx: N&B sub_82636358, render state 58 setter (state tables, this game index 58)  // bao-nx: D3DDevice_SetRenderState_MinTessellationLevel sub_82A6AAE0 (state table entry (signature agrees)); was Katamari sub_824DD120
BANJO_RENUT_HOOK(sub_82A6AB18, SetRenderStateHook<59>);  // D3DDevice_SetRenderState_MaxTessellationLevel  // katamari-nx: N&B sub_82636390, render state 59 setter (state tables, this game index 59)  // bao-nx: D3DDevice_SetRenderState_MaxTessellationLevel sub_82A6AB18 (state table entry (signature agrees)); was Katamari sub_824DD158
BANJO_RENUT_HOOK(sub_82A6A4D0, SetRenderStateHook<60>);  // D3DDevice_SetRenderState_Wrap0  // katamari-nx: N&B sub_82635D88, render state 60 setter (state tables, this game index 60)  // bao-nx: D3DDevice_SetRenderState_Wrap0 sub_82A6A4D0 (state table entry (signature agrees)); was Katamari sub_824DCAB0
BANJO_RENUT_HOOK(sub_82A6A4F0, SetRenderStateHook<61>);  // D3DDevice_SetRenderState_Wrap1  // katamari-nx: N&B sub_82635DA8, render state 61 setter (state tables, this game index 61)  // bao-nx: D3DDevice_SetRenderState_Wrap1 sub_82A6A4F0 (state table entry (signature agrees)); was Katamari sub_824DCAD0
BANJO_RENUT_HOOK(sub_82A6A518, SetRenderStateHook<62>);  // D3DDevice_SetRenderState_Wrap2  // katamari-nx: N&B sub_82635DD0, render state 62 setter (state tables, this game index 62)  // bao-nx: D3DDevice_SetRenderState_Wrap2 sub_82A6A518 (state table entry (signature agrees)); was Katamari sub_824DCAF8
BANJO_RENUT_HOOK(sub_82A6A540, SetRenderStateHook<63>);  // D3DDevice_SetRenderState_Wrap3  // katamari-nx: N&B sub_82635DF8, render state 63 setter (state tables, this game index 63)  // bao-nx: D3DDevice_SetRenderState_Wrap3 sub_82A6A540 (state table entry (signature agrees)); was Katamari sub_824DCB20
BANJO_RENUT_HOOK(sub_82A6A568, SetRenderStateHook<64>);  // D3DDevice_SetRenderState_Wrap4  // katamari-nx: N&B sub_82635E20, render state 64 setter (state tables, this game index 64)  // bao-nx: D3DDevice_SetRenderState_Wrap4 sub_82A6A568 (state table entry (signature agrees)); was Katamari sub_824DCB48
BANJO_RENUT_HOOK(sub_82A6A590, SetRenderStateHook<65>);  // D3DDevice_SetRenderState_Wrap5  // katamari-nx: N&B sub_82635E48, render state 65 setter (state tables, this game index 65)  // bao-nx: D3DDevice_SetRenderState_Wrap5 sub_82A6A590 (state table entry (signature agrees)); was Katamari sub_824DCB70
BANJO_RENUT_HOOK(sub_82A6A5B8, SetRenderStateHook<66>);  // D3DDevice_SetRenderState_Wrap6  // katamari-nx: N&B sub_82635E70, render state 66 setter (state tables, this game index 66)  // bao-nx: D3DDevice_SetRenderState_Wrap6 sub_82A6A5B8 (state table entry (signature agrees)); was Katamari sub_824DCB98
BANJO_RENUT_HOOK(sub_82A6A5E0, SetRenderStateHook<67>);  // D3DDevice_SetRenderState_Wrap7  // katamari-nx: N&B sub_82635E98, render state 67 setter (state tables, this game index 67)  // bao-nx: D3DDevice_SetRenderState_Wrap7 sub_82A6A5E0 (state table entry (signature agrees)); was Katamari sub_824DCBC0
BANJO_RENUT_HOOK(sub_82A6A600, SetRenderStateHook<68>);  // D3DDevice_SetRenderState_Wrap8  // katamari-nx: N&B sub_82635EB8, render state 68 setter (state tables, this game index 68)  // bao-nx: D3DDevice_SetRenderState_Wrap8 sub_82A6A600 (state table entry (signature agrees)); was Katamari sub_824DCBE0
BANJO_RENUT_HOOK(sub_82A6A620, SetRenderStateHook<69>);  // D3DDevice_SetRenderState_Wrap9  // katamari-nx: N&B sub_82635ED8, render state 69 setter (state tables, this game index 69)  // bao-nx: D3DDevice_SetRenderState_Wrap9 sub_82A6A620 (state table entry (signature agrees)); was Katamari sub_824DCC00
BANJO_RENUT_HOOK(sub_82A6A648, SetRenderStateHook<70>);  // D3DDevice_SetRenderState_Wrap10  // katamari-nx: N&B sub_82635F00, render state 70 setter (state tables, this game index 70)  // bao-nx: D3DDevice_SetRenderState_Wrap10 sub_82A6A648 (state table entry (signature agrees)); was Katamari sub_824DCC28
BANJO_RENUT_HOOK(sub_82A6A670, SetRenderStateHook<71>);  // D3DDevice_SetRenderState_Wrap11  // katamari-nx: N&B sub_82635F28, render state 71 setter (state tables, this game index 71)  // bao-nx: D3DDevice_SetRenderState_Wrap11 sub_82A6A670 (state table entry (signature agrees)); was Katamari sub_824DCC50
BANJO_RENUT_HOOK(sub_82A6A698, SetRenderStateHook<72>);  // D3DDevice_SetRenderState_Wrap12  // katamari-nx: N&B sub_82635F50, render state 72 setter (state tables, this game index 72)  // bao-nx: D3DDevice_SetRenderState_Wrap12 sub_82A6A698 (state table entry (signature agrees)); was Katamari sub_824DCC78
BANJO_RENUT_HOOK(sub_82A6A6C0, SetRenderStateHook<73>);  // D3DDevice_SetRenderState_Wrap13  // katamari-nx: N&B sub_82635F78, render state 73 setter (state tables, this game index 73)  // bao-nx: D3DDevice_SetRenderState_Wrap13 sub_82A6A6C0 (state table entry (signature agrees)); was Katamari sub_824DCCA0
BANJO_RENUT_HOOK(sub_82A6A6E8, SetRenderStateHook<74>);  // D3DDevice_SetRenderState_Wrap14  // katamari-nx: N&B sub_82635FA0, render state 74 setter (state tables, this game index 74)  // bao-nx: D3DDevice_SetRenderState_Wrap14 sub_82A6A6E8 (state table entry (signature agrees)); was Katamari sub_824DCCC8
BANJO_RENUT_HOOK(sub_82A6A710, SetRenderStateHook<75>);  // D3DDevice_SetRenderState_Wrap15  // katamari-nx: N&B sub_82635FC8, render state 75 setter (state tables, this game index 75)  // bao-nx: D3DDevice_SetRenderState_Wrap15 sub_82A6A710 (state table entry (signature agrees)); was Katamari sub_824DCCF0
BANJO_RENUT_HOOK(sub_82A6A830, SetRenderStateHook<76>);  // D3DDevice_SetRenderState_ViewportEnable  // katamari-nx: N&B sub_821D53E8, render state 76 setter (state tables, this game index 76)  // bao-nx: D3DDevice_SetRenderState_ViewportEnable sub_82A6A830 (state table entry (signature agrees)); was Katamari sub_824DCE10
BANJO_RENUT_HOOK(sub_82A6A880, SetRenderStateHook<77>);  // D3DDevice_SetRenderState_HighPrecisionBlendEnable  // katamari-nx: N&B sub_826360F8, render state 77 setter (state tables, this game index 77)  // bao-nx: D3DDevice_SetRenderState_HighPrecisionBlendEnable sub_82A6A880 (state table entry (signature agrees)); was Katamari sub_824DCE60
BANJO_RENUT_HOOK(sub_82A6A918, SetRenderStateHook<78>);  // D3DDevice_SetRenderState_HighPrecisionBlendEnable1  // katamari-nx: N&B sub_82636190, render state 78 setter (state tables, this game index 78)  // bao-nx: D3DDevice_SetRenderState_HighPrecisionBlendEnable1 sub_82A6A918 (state table entry (signature agrees)); was Katamari sub_824DCF10
BANJO_RENUT_HOOK(sub_82A6A9B0, SetRenderStateHook<79>);  // D3DDevice_SetRenderState_HighPrecisionBlendEnable2  // katamari-nx: N&B sub_82636228, render state 79 setter (state tables, this game index 79)  // bao-nx: D3DDevice_SetRenderState_HighPrecisionBlendEnable2 sub_82A6A9B0 (state table entry (signature agrees)); was Katamari sub_824DCFC0
BANJO_RENUT_HOOK(sub_82A6AA48, SetRenderStateHook<80>);  // D3DDevice_SetRenderState_HighPrecisionBlendEnable3  // katamari-nx: N&B sub_826362C0, render state 80 setter (state tables, this game index 80)  // bao-nx: D3DDevice_SetRenderState_HighPrecisionBlendEnable3 sub_82A6AA48 (state table entry (signature agrees)); was Katamari sub_824DD070
BANJO_RENUT_HOOK(sub_82A6AB88, SetRenderStateHook<81>);  // D3DDevice_SetRenderState_HalfPixelOffset  // katamari-nx: N&B sub_82636400, render state 81 setter (state tables, this game index 81)  // bao-nx: D3DDevice_SetRenderState_HalfPixelOffset sub_82A6AB88 (state table entry (signature agrees)); was Katamari sub_824DD1C8
BANJO_RENUT_HOOK(sub_82A6ABC0, SetRenderStateHook<82>);  // D3DDevice_SetRenderState_PrimitiveResetEnable  // katamari-nx: N&B sub_82636438, render state 82 setter (state tables, this game index 82)  // bao-nx: D3DDevice_SetRenderState_PrimitiveResetEnable sub_82A6ABC0 (state table entry (signature agrees)); was Katamari sub_824DD200
BANJO_RENUT_HOOK(sub_82A6ABF0, SetRenderStateHook<83>);  // D3DDevice_SetRenderState_PrimitiveResetIndex  // katamari-nx: N&B sub_82636468, render state 83 setter (state tables, this game index 83)  // bao-nx: D3DDevice_SetRenderState_PrimitiveResetIndex sub_82A6ABF0 (state table entry (signature agrees)); was Katamari sub_824DD230
BANJO_RENUT_HOOK(sub_82A6AC18, SetRenderStateHook<84>);  // D3DDevice_SetRenderState_AlphaToMaskEnable  // katamari-nx: N&B sub_82636490, render state 84 setter (state tables, this game index 84)  // bao-nx: D3DDevice_SetRenderState_AlphaToMaskEnable sub_82A6AC18 (state table entry (signature agrees)); was Katamari sub_824DD258
BANJO_RENUT_HOOK(sub_82A6AC48, SetRenderStateHook<85>);  // D3DDevice_SetRenderState_AlphaToMaskOffsets  // katamari-nx: N&B sub_826364C0, render state 85 setter (state tables, this game index 85)  // bao-nx: D3DDevice_SetRenderState_AlphaToMaskOffsets sub_82A6AC48 (state table entry (signature agrees)); was Katamari sub_824DD288
BANJO_RENUT_HOOK(sub_82A6AC70, SetRenderStateHook<86>);  // D3DDevice_SetRenderState_GuardBand_X  // katamari-nx: N&B sub_826364E8, render state 86 setter (state tables, this game index 86)  // bao-nx: D3DDevice_SetRenderState_GuardBand_X sub_82A6AC70 (state table entry (signature agrees)); was Katamari sub_824DD2C0
BANJO_RENUT_HOOK(sub_82A6ACA0, SetRenderStateHook<87>);  // D3DDevice_SetRenderState_GuardBand_Y  // katamari-nx: N&B sub_82636518, render state 87 setter (state tables, this game index 87)  // bao-nx: D3DDevice_SetRenderState_GuardBand_Y sub_82A6ACA0 (state table entry (signature agrees)); was Katamari sub_824DD2F0
BANJO_RENUT_HOOK(sub_82A6ACD0, SetRenderStateHook<88>);  // D3DDevice_SetRenderState_DiscardBand_X  // katamari-nx: N&B sub_82636548, render state 88 setter (state tables, this game index 88)  // bao-nx: D3DDevice_SetRenderState_DiscardBand_X sub_82A6ACD0 (state table entry (signature agrees)); was Katamari sub_824DD320
BANJO_RENUT_HOOK(sub_82A6ACF8, SetRenderStateHook<89>);  // D3DDevice_SetRenderState_DiscardBand_Y  // katamari-nx: N&B sub_82636570, render state 89 setter (state tables, this game index 89)  // bao-nx: D3DDevice_SetRenderState_DiscardBand_Y sub_82A6ACF8 (state table entry (signature agrees)); was Katamari sub_824DD348
BANJO_RENUT_HOOK(sub_82A6ADC0, SetRenderStateHook<90>);  // D3DDevice_SetRenderState_HiStencilEnable  // katamari-nx: N&B sub_826365E0, render state 90 setter (state tables, this game index 90)  // bao-nx: D3DDevice_SetRenderState_HiStencilEnable sub_82A6ADC0 (state table entry (signature agrees)); was Katamari sub_824DD410
BANJO_RENUT_HOOK(sub_82A6ADF0, SetRenderStateHook<91>);  // D3DDevice_SetRenderState_HiStencilWriteEnable  // katamari-nx: N&B sub_82636610, render state 91 setter (state tables, this game index 91)  // bao-nx: D3DDevice_SetRenderState_HiStencilWriteEnable sub_82A6ADF0 (state table entry (signature agrees)); was Katamari sub_824DD440
BANJO_RENUT_HOOK(sub_82A6AE20, SetRenderStateHook<92>);  // D3DDevice_SetRenderState_HiStencilFunc  // katamari-nx: N&B sub_82636640, render state 92 setter (state tables, this game index 92)  // bao-nx: D3DDevice_SetRenderState_HiStencilFunc sub_82A6AE20 (state table entry (signature agrees)); was Katamari sub_824DD470
BANJO_RENUT_HOOK(sub_82A6AE50, SetRenderStateHook<93>);  // D3DDevice_SetRenderState_HiStencilRef  // katamari-nx: N&B sub_82636670, render state 93 setter (state tables, this game index 93)  // bao-nx: D3DDevice_SetRenderState_HiStencilRef sub_82A6AE50 (state table entry (signature agrees)); was Katamari sub_824DD4A0
BANJO_RENUT_HOOK(sub_82A6AE70, SetRenderStateHook<94>);  // D3DDevice_SetRenderState_PresentInterval  // katamari-nx: N&B sub_82636690, render state 94 setter (state tables, this game index 94)  // bao-nx: D3DDevice_SetRenderState_PresentInterval sub_82A6AE70 (state table entry (signature agrees)); was Katamari sub_824DD4C0
BANJO_RENUT_HOOK(sub_82A6AE80, SetRenderStateHook<95>);  // D3DDevice_SetRenderState_PresentImmediateThreshold  // katamari-nx: N&B sub_826366A0, render state 95 setter (state tables, this game index 95)  // bao-nx: D3DDevice_SetRenderState_PresentImmediateThreshold sub_82A6AE80 (state table entry (signature agrees)); was Katamari sub_824DD4D0
BANJO_RENUT_HOOK(sub_82A6AD28, SetRenderStateHook<96>);  // D3DDevice_SetRenderState_HiZEnable  // katamari-nx: N&B sub_826365A0, render state 96 setter (state tables, this game index 96)  // bao-nx: D3DDevice_SetRenderState_HiZEnable sub_82A6AD28 (state table entry (signature agrees)); was Katamari sub_824DD378
BANJO_RENUT_HOOK(sub_82A6AD58, SetRenderStateHook<97>);  // D3DDevice_SetRenderState_HiZWriteEnable  // katamari-nx: N&B sub_82257938, render state 97 setter (state tables, this game index 97)  // bao-nx: D3DDevice_SetRenderState_HiZWriteEnable sub_82A6AD58 (state table entry (signature agrees)); was Katamari sub_824DD3A8
BANJO_RENUT_HOOK(sub_82A69C18, SetRenderStateHook<98>);  // D3DDevice_SetRenderState_LastPixel  // katamari-nx: N&B sub_82635660, render state 98 setter (state tables, this game index 98)  // bao-nx: D3DDevice_SetRenderState_LastPixel sub_82A69C18 (state table entry (signature agrees)); was Katamari sub_824DC220
BANJO_RENUT_HOOK(sub_82A69C50, SetRenderStateHook<99>);  // D3DDevice_SetRenderState_LineWidth  // katamari-nx: N&B sub_82635698, render state 99 setter (state tables, this game index 99)  // bao-nx: D3DDevice_SetRenderState_LineWidth sub_82A69C50 (state table entry); was Katamari sub_824DC258
BANJO_RENUT_HOOK(sub_82A69CC8, SetRenderStateHook<100>);  // D3DDevice_SetRenderState_Buffer2Frames  // katamari-nx: N&B sub_82635710, render state 100 setter (state tables, this game index 100)  // bao-nx: D3DDevice_SetRenderState_Buffer2Frames sub_82A69CC8 (state table entry (signature agrees)); was Katamari sub_824DC2C8

// Sampler states, by their index in N&B's table (off_82E50BD0).
BANJO_RENUT_HOOK(sub_82A6B620, SetSamplerStateHook<0>);  // D3DDevice_SetSamplerState_AddressU  // katamari-nx: N&B sub_8224B2C0, sampler state 0 setter (state tables, this game index 0)  // bao-nx: D3DDevice_SetSamplerState_AddressU sub_82A6B620 (state table entry (signature agrees)); was Katamari sub_824DDC30
BANJO_RENUT_HOOK(sub_82A6B670, SetSamplerStateHook<1>);  // D3DDevice_SetSamplerState_AddressV  // katamari-nx: N&B sub_821DB8C8, sampler state 1 setter (state tables, this game index 1)  // bao-nx: D3DDevice_SetSamplerState_AddressV sub_82A6B670 (state table entry (signature agrees)); was Katamari sub_824DDC80
BANJO_RENUT_HOOK(sub_82A6B6C0, SetSamplerStateHook<2>);  // D3DDevice_SetSamplerState_AddressW  // katamari-nx: N&B sub_82636C30, sampler state 2 setter (state tables, this game index 2)  // bao-nx: D3DDevice_SetSamplerState_AddressW sub_82A6B6C0 (state table entry (signature agrees)); was Katamari sub_824DDCD0
BANJO_RENUT_HOOK(sub_82A6B5B0, SetSamplerStateHook<3>);  // D3DDevice_SetSamplerState_BorderColor  // katamari-nx: N&B sub_82636B90, sampler state 3 setter (state tables, this game index 3)  // bao-nx: D3DDevice_SetSamplerState_BorderColor sub_82A6B5B0 (state table entry (signature agrees)); was Katamari sub_824DDBC0
BANJO_RENUT_HOOK(sub_82A6B048, SetSamplerStateHook<4>);  // D3DDevice_SetSamplerState_MagFilter  // katamari-nx: N&B sub_821FE308, sampler state 4 setter (state tables, this game index 4)  // bao-nx: D3DDevice_SetSamplerState_MagFilter sub_82A6B048 (state table entry (signature agrees)); was Katamari sub_824DD680
BANJO_RENUT_HOOK(sub_82A6AEA0, SetSamplerStateHook<5>);  // D3DDevice_SetSamplerState_MinFilter  // katamari-nx: N&B sub_821FE3D0, sampler state 5 setter (state tables, this game index 5)  // bao-nx: D3DDevice_SetSamplerState_MinFilter sub_82A6AEA0 (state table entry (signature agrees)); was Katamari sub_824DD4F0
BANJO_RENUT_HOOK(sub_82A6B1E8, SetSamplerStateHook<6>);  // D3DDevice_SetSamplerState_MipFilter  // katamari-nx: N&B sub_8225D108, sampler state 6 setter (state tables, this game index 6)  // bao-nx: D3DDevice_SetSamplerState_MipFilter sub_82A6B1E8 (state table entry (signature agrees)); was Katamari sub_824DD810
BANJO_RENUT_HOOK(sub_82A6B408, SetSamplerStateHook<7>);  // D3DDevice_SetSamplerState_MipMapLodBias  // katamari-nx: N&B sub_82636A58, sampler state 7 setter (state tables, this game index 7)  // bao-nx: D3DDevice_SetSamplerState_MipMapLodBias sub_82A6B408 (state table entry); was Katamari sub_824DDA20
BANJO_RENUT_HOOK(sub_82A6B4B0, SetSamplerStateHook<8>);  // D3DDevice_SetSamplerState_MaxMipLevel  // katamari-nx: N&B sub_821FE6D8, sampler state 8 setter (state tables, this game index 8)  // bao-nx: D3DDevice_SetSamplerState_MaxMipLevel sub_82A6B4B0 (state table entry (signature agrees)); was Katamari sub_824DDAC0
BANJO_RENUT_HOOK(sub_82A6B2E8, SetSamplerStateHook<9>);  // D3DDevice_SetSamplerState_MaxAnisotropy  // katamari-nx: N&B sub_82636938, sampler state 9 setter (state tables, this game index 9)  // bao-nx: D3DDevice_SetSamplerState_MaxAnisotropy sub_82A6B2E8 (state table entry (signature agrees)); was Katamari sub_824DD900
BANJO_RENUT_HOOK(sub_82A6B148, SetSamplerStateHook<10>);  // D3DDevice_SetSamplerState_MagFilterZ  // katamari-nx: N&B sub_826367D8, sampler state 10 setter (state tables, this game index 10)  // bao-nx: D3DDevice_SetSamplerState_MagFilterZ sub_82A6B148 (state table entry (signature agrees)); was Katamari sub_824DD778
BANJO_RENUT_HOOK(sub_82A6AFA0, SetSamplerStateHook<11>);  // D3DDevice_SetSamplerState_MinFilterZ  // katamari-nx: N&B sub_826366F8, sampler state 11 setter (state tables, this game index 11)  // bao-nx: D3DDevice_SetSamplerState_MinFilterZ sub_82A6AFA0 (state table entry (signature agrees)); was Katamari sub_824DD5E8
BANJO_RENUT_HOOK(sub_82A6B240, SetSamplerStateHook<12>);  // D3DDevice_SetSamplerState_SeparateZFilterEnable  // katamari-nx: N&B sub_82636890, sampler state 12 setter (state tables, this game index 12)  // bao-nx: D3DDevice_SetSamplerState_SeparateZFilterEnable sub_82A6B240 (state table entry (signature agrees)); was Katamari sub_824DD868
BANJO_RENUT_HOOK(sub_82A6B530, SetSamplerStateHook<13>);  // D3DDevice_SetSamplerState_MinMipLevel  // katamari-nx: N&B sub_82636B10, sampler state 13 setter (state tables, this game index 13)  // bao-nx: D3DDevice_SetSamplerState_MinMipLevel sub_82A6B530 (state table entry (signature agrees)); was Katamari sub_824DDB40
BANJO_RENUT_HOOK(sub_82A6B710, SetSamplerStateHook<14>);  // D3DDevice_SetSamplerState_TrilinearThreshold  // katamari-nx: N&B sub_82636C80, sampler state 14 setter (state tables, this game index 14)  // bao-nx: D3DDevice_SetSamplerState_TrilinearThreshold sub_82A6B710 (state table entry (signature agrees)); was Katamari sub_824DDD20
BANJO_RENUT_HOOK(sub_82A6B360, SetSamplerStateHook<15>);  // D3DDevice_SetSamplerState_AnisotropyBias  // katamari-nx: N&B sub_826369B0, sampler state 15 setter (state tables, this game index 15)  // bao-nx: D3DDevice_SetSamplerState_AnisotropyBias sub_82A6B360 (state table entry); was Katamari sub_824DD978
BANJO_RENUT_HOOK(sub_82A6B768, SetSamplerStateHook<16>);  // D3DDevice_SetSamplerState_HGradientExpBias  // katamari-nx: N&B sub_82636CD8, sampler state 16 setter (state tables, this game index 16)  // bao-nx: D3DDevice_SetSamplerState_HGradientExpBias sub_82A6B768 (state table entry (signature agrees)); was Katamari sub_824DDD78
BANJO_RENUT_HOOK(sub_82A6B7C0, SetSamplerStateHook<17>);  // D3DDevice_SetSamplerState_VGradientExpBias  // katamari-nx: N&B sub_82636D30, sampler state 17 setter (state tables, this game index 17)  // bao-nx: D3DDevice_SetSamplerState_VGradientExpBias sub_82A6B7C0 (state table entry (signature agrees)); was Katamari sub_824DDDD0
BANJO_RENUT_HOOK(sub_82A6B818, SetSamplerStateHook<18>);  // D3DDevice_SetSamplerState_WhiteBorderColorW  // katamari-nx: N&B sub_82636D88, sampler state 18 setter (state tables, this game index 18)  // bao-nx: D3DDevice_SetSamplerState_WhiteBorderColorW sub_82A6B818 (state table entry (signature agrees)); was Katamari sub_824DDE28
BANJO_RENUT_HOOK(sub_82A6B870, SetSamplerStateHook<19>);  // D3DDevice_SetSamplerState_PointBorderEnable  // katamari-nx: N&B sub_82636DE0, sampler state 19 setter (state tables, this game index 19)  // bao-nx: D3DDevice_SetSamplerState_PointBorderEnable sub_82A6B870 (state table entry (signature agrees)); was Katamari sub_824DDE80

BANJO_RENUT_HOOK(sub_82A6E550, D3DDevice_SetTexture_hook);  // D3DDevice_SetTexture  // katamari-nx: N&B sub_821FE558, signature 0.82 (next 0.39)  // bao-nx: D3DDevice_SetTexture sub_82A6E550 (S4ep2-XBLA-nx signature, found once); was Katamari sub_824D2640
BANJO_RENUT_UNHOOKED_HOOK(sub_824A3D40, D3DDevice_SetTexture_hook);  // D3DDevice_SetTexture_Inline  // katamari-nx: N&B sub_82BF2578, signature 1.00 (next 0.71)  // bao-nx: unhooked: D3DDevice_SetTexture_Inline: no place found in Arkham Origins (docs/bao-notes.md, Direct3D map)
BANJO_RENUT_UNHOOKED_HOOK(sub_824DDFE0, D3DDevice_SetStreamSource_hook);  // D3DDevice_SetStreamSource  // katamari-nx: N&B sub_821F9438, signature 0.83 (next 0.38)  // bao-nx: unhooked: D3DDevice_SetStreamSource: no place found in Arkham Origins (docs/bao-notes.md, Direct3D map)
BANJO_RENUT_HOOK(sub_82A6BB68, D3DDevice_SetIndices_hook);  // D3DDevice_SetIndices  // katamari-nx: N&B sub_821DE438, signature 0.76 (next 0.34)  // bao-nx: D3DDevice_SetIndices sub_82A6BB68 (S4ep2-XBLA-nx signature, found once); was Katamari sub_824DE188
BANJO_RENUT_UNHOOKED_HOOK(sub_824D4B48, D3DDevice_SetVertexDeclaration_hook);  // D3DDevice_SetVertexDeclaration  // katamari-nx: N&B sub_821D5060, D3DDevice_SetVertexDeclaration: 5 instructions, VertexDeclaration +11812 (N&B +11824); sig 0.67/0.43  // bao-nx: unhooked: D3DDevice_SetVertexDeclaration: no place found in Arkham Origins (docs/bao-notes.md, Direct3D map)
BANJO_RENUT_UNHOOKED_HOOK(sub_824DE730, D3DDevice_SetViewport_hook);  // D3DDevice_SetViewport  // katamari-nx: N&B sub_821F2090, D3DDevice_SetViewport: sig 0.63/0.30  // bao-nx: unhooked: D3DDevice_SetViewport: no place found in Arkham Origins (docs/bao-notes.md, Direct3D map)
BANJO_RENUT_HOOK(sub_82A69360, D3D_SetViewport_hook);  // D3D_SetViewport  // katamari-nx: N&B sub_821F2110, D3D_SetViewport: sig 0.64/0.27  // bao-nx: D3D_SetViewport sub_82A69360 (link-order window 0.98; (device, X f1, Y f2, W f3, H f4, MinZ f5, MaxZ f6)); was Katamari sub_824DE4B8
BANJO_RENUT_HOOK(sub_82A6B8D0, D3DDevice_SetScissorRect_hook);  // D3DDevice_SetScissorRect  // katamari-nx: N&B sub_821F2368, D3DDevice_SetScissorRect: Present's tail calls it; sig 0.49/0.24  // bao-nx: D3DDevice_SetScissorRect sub_82A6B8D0 (S4ep2-XBLA-nx signature, found once); was Katamari sub_824DDEE0
BANJO_RENUT_HOOK(sub_82A69078, D3D_SetSurfaceClip_hook);  // D3D_SetSurfaceClip  // katamari-nx: N&B sub_821F2460, signature 0.83 (next 0.37)  // bao-nx: D3D_SetSurfaceClip sub_82A69078 (S4ep2-XBLA-nx signature, found once); was Katamari sub_824DB8C8
BANJO_RENUT_HOOK(sub_82A6BBF8, D3DDevice_SetRenderTarget_hook);  // D3DDevice_SetRenderTarget  // katamari-nx: N&B sub_82248BD0, D3DDevice_SetRenderTarget: InitializePresentationParameters calls it after CreateSurface, as N&B's; sig 0.62/0.31  // bao-nx: D3DDevice_SetRenderTarget sub_82A6BBF8 (S4ep2-XBLA-nx signature, found once); was Katamari sub_824DE868
BANJO_RENUT_HOOK(sub_82A6BF88, D3DDevice_SetDepthStencilSurface_hook);  // D3DDevice_SetDepthStencilSurface  // katamari-nx: N&B sub_82248FB0, D3DDevice_SetDepthStencilSurface: likewise after the depth surface; sig 0.71/0.30  // bao-nx: D3DDevice_SetDepthStencilSurface sub_82A6BF88 (S4ep2-XBLA-nx signature, found once); was Katamari sub_824DEBD0
BANJO_RENUT_HOOK(sub_82A68FE8, D3D_SetSurfaceInfo_hook);  // D3D_SetSurfaceInfo  // katamari-nx: N&B sub_82248F20, D3D_SetSurfaceInfo: sig 0.57/0.19; full viewport 0x820FAEB4  // bao-nx: D3D_SetSurfaceInfo sub_82A68FE8 (S4ep2-XBLA-nx signature, found once); was Katamari sub_824DE7D0
BANJO_RENUT_HOOK(sub_82A772E8, D3DDevice_SetPredication_hook);  // D3DDevice_SetPredication  // katamari-nx: N&B sub_821F9A48, D3DDevice_SetPredication: sig 0.69 (SetCommandBufferPredication's best is the same function at 0.63: XDK 2.0.5632 has one)  // bao-nx: D3DDevice_SetPredication sub_82A772E8 (S4ep2-XBLA-nx signature, found once); was Katamari sub_824EFA58
BANJO_RENUT_UNHOOKED_HOOK_SHARED(sub_826411C0, D3DDevice_SetCommandBufferPredication_hook);  // D3DDevice_SetCommandBufferPredication  // katamari-nx: not hooked (D3DDevice_SetCommandBufferPredication: see SetPredication)
BANJO_RENUT_HOOK(sub_82A70518, D3DDevice_SetShaderGPRAllocation_hook);  // D3DDevice_SetShaderGPRAllocation  // katamari-nx: N&B sub_821EFD38, signature 0.78 (next 0.30)  // bao-nx: D3DDevice_SetShaderGPRAllocation sub_82A70518 (S4ep2-XBLA-nx signature, found once); was Katamari sub_824D4CD8
BANJO_RENUT_HOOK(sub_82A6FB10, D3D_CleanupGprAllocationSetup_hook);  // D3D_CleanupGprAllocationSetup  // katamari-nx: N&B sub_82637208, signature 0.98 (next 0.13)  // bao-nx: D3D_CleanupGprAllocationSetup sub_82A6FB10 (S4ep2-XBLA-nx signature, found once); was Katamari sub_824D3FE0
BANJO_RENUT_HOOK(sub_82A72FE8, D3DDevice_SetScreenExtentQueryMode_hook);  // D3DDevice_SetScreenExtentQueryMode  // katamari-nx: N&B sub_826414C0, signature 1.00 (next 0.75)  // bao-nx: D3DDevice_SetScreenExtentQueryMode sub_82A72FE8 (S4ep2-XBLA-nx signature, found once); was Katamari sub_824E67C8
BANJO_RENUT_HOOK(sub_82A72418, D3DDevice_UnsetAll_hook);  // D3DDevice_UnsetAll  // katamari-nx: N&B sub_82634C10, signature 0.81 (next 0.34)  // bao-nx: D3DDevice_UnsetAll sub_82A72418 (link-order window 0.75; called by 0x82A7E548 as Katamari's InitializeD3D calls it); was Katamari sub_824D0488
BANJO_RENUT_HOOK(sub_82A68EC0, D3D_ResetAllState_hook);  // D3D_ResetAllState  // katamari-nx: N&B sub_82255C98, D3D_ResetAllState: sig 0.73/0.33; the device init sub_824E18D0 calls it last  // bao-nx: D3D_ResetAllState sub_82A68EC0 (S4ep2-XBLA-nx signature, found once); was Katamari sub_824DE3C0
BANJO_RENUT_UNHOOKED_HOOK_SHARED(sub_82634B90, D3D_InvalidateConstants_hook);  // D3D_InvalidateConstants  // katamari-nx: not hooked (D3D_InvalidateConstants: ambiguous (0.65 / 0.61))
BANJO_RENUT_HOOK(sub_82A76888, D3DDevice_BlockUntilIdle_hook);  // D3DDevice_BlockUntilIdle  // katamari-nx: N&B sub_82640010, signature 0.87 (next 0.63)  // bao-nx: D3DDevice_BlockUntilIdle sub_82A76888 (S4ep2-XBLA-nx signature, found once); was Katamari sub_824E0518
// Through a thunk (j_D3DDevice_SetRenderTarget 0x82636EC8).
BANJO_RENUT_UNHOOKED_HOOK(sub_82636EC8, D3DDevice_SetRenderTarget_hook);  // D3DDevice_SetRenderTarget_Thunk  // katamari-nx: not hooked (signature too weak or ambiguous (sub_8257F318 1.00, next 1.00))
BANJO_RENUT_UNHOOKED_HOOK(sub_82636ED0, D3DDevice_GetRenderTarget_hook);  // D3DDevice_GetRenderTarget  // katamari-nx: not hooked (signature too weak or ambiguous (sub_824B12B8 0.63, next 0.63))
BANJO_RENUT_UNHOOKED_HOOK(sub_82636F10, D3DDevice_GetDepthStencilSurface_hook);  // D3DDevice_GetDepthStencilSurface  // katamari-nx: not hooked (signature too weak or ambiguous (sub_824B12B8 0.69, next 0.69))
BANJO_RENUT_UNHOOKED_HOOK(sub_82636E40, D3DDevice_GetStreamSource_hook);  // D3DDevice_GetStreamSource  // katamari-nx: not hooked (signature too weak or ambiguous (sub_824DE100 0.56, next 0.42))
BANJO_RENUT_UNHOOKED_HOOK(sub_82244B18, D3DDevice_GetViewport_hook);  // D3DDevice_GetViewport  // katamari-nx: not hooked (signature too weak or ambiguous (sub_824DC1A0 0.20, next 0.11))
BANJO_RENUT_UNHOOKED_HOOK(sub_826370E8, D3DDevice_SetClipPlane_hook);  // D3DDevice_SetClipPlane  // katamari-nx: not hooked (signature too weak or ambiguous (sub_824D5048 0.34, next 0.33))
BANJO_RENUT_UNHOOKED_HOOK(sub_82637138, D3DDevice_SetVertexFetchConstant_hook);  // D3DDevice_SetVertexFetchConstant  // katamari-nx: not hooked (signature too weak or ambiguous (sub_824DE100 0.38, next 0.29))
BANJO_RENUT_UNHOOKED_HOOK(sub_824D4470, D3DDevice_SetVertexShaderConstantB_hook);  // D3DDevice_SetVertexShaderConstantB  // katamari-nx: N&B sub_821F0B40, signature 0.84 (next 0.77)  // bao-nx: unhooked: D3DDevice_SetVertexShaderConstantB: no place found in Arkham Origins (docs/bao-notes.md, Direct3D map)
BANJO_RENUT_UNHOOKED_HOOK(sub_824D44D0, D3DDevice_SetPixelShaderConstantB_hook);  // D3DDevice_SetPixelShaderConstantB  // katamari-nx: N&B sub_82237208, signature 0.84 (next 0.77)  // bao-nx: unhooked: D3DDevice_SetPixelShaderConstantB: no place found in Arkham Origins (docs/bao-notes.md, Direct3D map)
BANJO_RENUT_UNHOOKED_HOOK(sub_826374B0, D3DDevice_SetVertexShaderConstantI_hook);  // D3DDevice_SetVertexShaderConstantI  // katamari-nx: not hooked (signature too weak or ambiguous (sub_824D4588 0.33, next 0.33))
BANJO_RENUT_UNHOOKED_HOOK(sub_82637500, D3DDevice_SetPixelShaderConstantI_hook);  // D3DDevice_SetPixelShaderConstantI  // katamari-nx: not hooked (signature too weak or ambiguous (sub_824D4588 0.33, next 0.33))
BANJO_RENUT_UNHOOKED_HOOK(sub_8263ED90, D3DDevice_EndIndexedVertices_hook);  // D3DDevice_EndIndexedVertices  // katamari-nx: not hooked (signature too weak or ambiguous (sub_8255A1E8 0.63, next 0.31))

// Render state getters, by their index in N&B's table (off_82E506F0, field 0).
BANJO_RENUT_HOOK(sub_82A69D30, GetRenderStateHook<10>);  // D3DDevice_GetRenderState_ZEnable  // katamari-nx: N&B sub_82635778, render state 10 getter (state tables, this game index 10)  // bao-nx: D3DDevice_GetRenderState_ZEnable sub_82A69D30 (state table entry (signature agrees)); was Katamari sub_824DC330
BANJO_RENUT_HOOK(sub_82A69D90, GetRenderStateHook<11>);  // D3DDevice_GetRenderState_ZFunc  // katamari-nx: N&B sub_826357B0, render state 11 getter (state tables, this game index 11)  // bao-nx: D3DDevice_GetRenderState_ZFunc sub_82A69D90 (state table entry (signature agrees)); was Katamari sub_824DC390
BANJO_RENUT_HOOK(sub_82A69D58, GetRenderStateHook<12>);  // D3DDevice_GetRenderState_ZWriteEnable  // katamari-nx: N&B sub_826357A0, render state 12 getter (state tables, this game index 12)  // bao-nx: D3DDevice_GetRenderState_ZWriteEnable sub_82A69D58 (state table entry (signature agrees)); was Katamari sub_824DC358
BANJO_RENUT_HOOK(sub_82A69610, GetRenderStateHook<13>);  // D3DDevice_GetRenderState_FillMode  // katamari-nx: N&B sub_82635488, render state 13 getter (state tables, this game index 13)  // bao-nx: D3DDevice_GetRenderState_FillMode sub_82A69610 (state table entry (signature agrees)); was Katamari sub_824DBBF8
BANJO_RENUT_HOOK(sub_82A695E0, GetRenderStateHook<14>);  // D3DDevice_GetRenderState_CullMode  // katamari-nx: N&B sub_82635478, render state 14 getter (state tables, this game index 14)  // bao-nx: D3DDevice_GetRenderState_CullMode sub_82A695E0 (state table entry (signature agrees)); was Katamari sub_824DBBC8
BANJO_RENUT_HOOK(sub_82A696D8, GetRenderStateHook<15>);  // D3DDevice_GetRenderState_AlphaBlendEnable  // katamari-nx: N&B sub_826354D0, render state 15 getter (state tables, this game index 15)  // bao-nx: D3DDevice_GetRenderState_AlphaBlendEnable sub_82A696D8 (state table entry (signature agrees)); was Katamari sub_824DBCC0
BANJO_RENUT_HOOK(sub_82A69A70, GetRenderStateHook<16>);  // D3DDevice_GetRenderState_SeparateAlphaBlendEnable  // katamari-nx: N&B sub_82635540, render state 16 getter (state tables, this game index 16)  // bao-nx: D3DDevice_GetRenderState_SeparateAlphaBlendEnable sub_82A69A70 (state table entry (signature agrees)); was Katamari sub_824DC058
BANJO_RENUT_HOOK(sub_82A69BA8, GetRenderStateHook<17>);  // D3DDevice_GetRenderState_BlendFactor  // katamari-nx: N&B sub_826355E8, render state 17 getter (state tables, this game index 17)  // bao-nx: D3DDevice_GetRenderState_BlendFactor sub_82A69BA8 (state table entry); was Katamari sub_824DC1A0
BANJO_RENUT_HOOK(sub_82A697F8, GetRenderStateHook<18>);  // D3DDevice_GetRenderState_SrcBlend  // katamari-nx: N&B sub_826354F0, render state 18 getter (state tables, this game index 18)  // bao-nx: D3DDevice_GetRenderState_SrcBlend sub_82A697F8 (state table entry (signature agrees)); was Katamari sub_824DBDE0
BANJO_RENUT_HOOK(sub_82A69888, GetRenderStateHook<19>);  // D3DDevice_GetRenderState_DestBlend  // katamari-nx: N&B sub_82635500, render state 19 getter (state tables, this game index 19)  // bao-nx: D3DDevice_GetRenderState_DestBlend sub_82A69888 (state table entry (signature agrees)); was Katamari sub_824DBE70
BANJO_RENUT_HOOK(sub_82A69768, GetRenderStateHook<20>);  // D3DDevice_GetRenderState_BlendOp  // katamari-nx: N&B sub_826354E0, render state 20 getter (state tables, this game index 20)  // bao-nx: D3DDevice_GetRenderState_BlendOp sub_82A69768 (state table entry (signature agrees)); was Katamari sub_824DBD50
BANJO_RENUT_HOOK(sub_82A69968, GetRenderStateHook<21>);  // D3DDevice_GetRenderState_SrcBlendAlpha  // katamari-nx: N&B sub_82635520, render state 21 getter (state tables, this game index 21)  // bao-nx: D3DDevice_GetRenderState_SrcBlendAlpha sub_82A69968 (state table entry (signature agrees)); was Katamari sub_824DBF50
BANJO_RENUT_HOOK(sub_82A699D8, GetRenderStateHook<22>);  // D3DDevice_GetRenderState_DestBlendAlpha  // katamari-nx: N&B sub_82635530, render state 22 getter (state tables, this game index 22)  // bao-nx: D3DDevice_GetRenderState_DestBlendAlpha sub_82A699D8 (state table entry (signature agrees)); was Katamari sub_824DBFC0
BANJO_RENUT_HOOK(sub_82A698F8, GetRenderStateHook<23>);  // D3DDevice_GetRenderState_BlendOpAlpha  // katamari-nx: N&B sub_82635510, render state 23 getter (state tables, this game index 23)  // bao-nx: D3DDevice_GetRenderState_BlendOpAlpha sub_82A698F8 (state table entry (signature agrees)); was Katamari sub_824DBEE0
BANJO_RENUT_HOOK(sub_82A69648, GetRenderStateHook<24>);  // D3DDevice_GetRenderState_AlphaTestEnable  // katamari-nx: N&B sub_826354C0, render state 24 getter (state tables, this game index 24)  // bao-nx: D3DDevice_GetRenderState_AlphaTestEnable sub_82A69648 (state table entry (signature agrees)); was Katamari sub_824DBC30
BANJO_RENUT_HOOK(sub_82A69AB8, GetRenderStateHook<25>);  // D3DDevice_GetRenderState_AlphaRef  // katamari-nx: N&B sub_82635588, render state 25 getter (state tables, this game index 25)  // bao-nx: D3DDevice_GetRenderState_AlphaRef sub_82A69AB8 (state table entry); was Katamari sub_824DC0A0
BANJO_RENUT_HOOK(sub_82A69B00, GetRenderStateHook<26>);  // D3DDevice_GetRenderState_AlphaFunc  // katamari-nx: N&B sub_826355D8, render state 26 getter (state tables, this game index 26)  // bao-nx: D3DDevice_GetRenderState_AlphaFunc sub_82A69B00 (state table entry (signature agrees)); was Katamari sub_824DC0F0
BANJO_RENUT_HOOK(sub_82A69DD8, GetRenderStateHook<27>);  // D3DDevice_GetRenderState_StencilEnable  // katamari-nx: N&B sub_826357F8, render state 27 getter (state tables, this game index 27)  // bao-nx: D3DDevice_GetRenderState_StencilEnable sub_82A69DD8 (state table entry (signature agrees)); was Katamari sub_824DC3D8
BANJO_RENUT_HOOK(sub_82A69E08, GetRenderStateHook<28>);  // D3DDevice_GetRenderState_TwoSidedStencilMode  // katamari-nx: N&B sub_82635828, render state 28 getter (state tables, this game index 28)  // bao-nx: D3DDevice_GetRenderState_TwoSidedStencilMode sub_82A69E08 (state table entry (signature agrees)); was Katamari sub_824DC408
BANJO_RENUT_HOOK(sub_82A69E70, GetRenderStateHook<29>);  // D3DDevice_GetRenderState_StencilFail  // katamari-nx: N&B sub_82635890, render state 29 getter (state tables, this game index 29)  // bao-nx: D3DDevice_GetRenderState_StencilFail sub_82A69E70 (state table entry (signature agrees)); was Katamari sub_824DC470
BANJO_RENUT_HOOK(sub_82A69EA8, GetRenderStateHook<30>);  // D3DDevice_GetRenderState_StencilZFail  // katamari-nx: N&B sub_826358C8, render state 30 getter (state tables, this game index 30)  // bao-nx: D3DDevice_GetRenderState_StencilZFail sub_82A69EA8 (state table entry (signature agrees)); was Katamari sub_824DC4A8
BANJO_RENUT_HOOK(sub_82A69ED8, GetRenderStateHook<31>);  // D3DDevice_GetRenderState_StencilPass  // katamari-nx: N&B sub_826358F8, render state 31 getter (state tables, this game index 31)  // bao-nx: D3DDevice_GetRenderState_StencilPass sub_82A69ED8 (state table entry (signature agrees)); was Katamari sub_824DC4D8
BANJO_RENUT_HOOK(sub_82A69E38, GetRenderStateHook<32>);  // D3DDevice_GetRenderState_StencilFunc  // katamari-nx: N&B sub_82635858, render state 32 getter (state tables, this game index 32)  // bao-nx: D3DDevice_GetRenderState_StencilFunc sub_82A69E38 (state table entry (signature agrees)); was Katamari sub_824DC438
BANJO_RENUT_HOOK(sub_82A69FD0, GetRenderStateHook<33>);  // D3DDevice_GetRenderState_StencilRef  // katamari-nx: N&B sub_826359F0, render state 33 getter (state tables, this game index 33)  // bao-nx: D3DDevice_GetRenderState_StencilRef sub_82A69FD0 (state table entry (signature agrees)); was Katamari sub_824DC5D0
BANJO_RENUT_HOOK(sub_82A69FF0, GetRenderStateHook<34>);  // D3DDevice_GetRenderState_StencilMask  // katamari-nx: N&B sub_82635A10, render state 34 getter (state tables, this game index 34)  // bao-nx: D3DDevice_GetRenderState_StencilMask sub_82A69FF0 (state table entry (signature agrees)); was Katamari sub_824DC5F0
BANJO_RENUT_HOOK(sub_82A6A010, GetRenderStateHook<35>);  // D3DDevice_GetRenderState_StencilWriteMask  // katamari-nx: N&B sub_82635A30, render state 35 getter (state tables, this game index 35)  // bao-nx: D3DDevice_GetRenderState_StencilWriteMask sub_82A6A010 (state table entry (signature agrees)); was Katamari sub_824DC610
BANJO_RENUT_HOOK(sub_82A69F40, GetRenderStateHook<36>);  // D3DDevice_GetRenderState_CCWStencilFail  // katamari-nx: N&B sub_82635960, render state 36 getter (state tables, this game index 36)  // bao-nx: D3DDevice_GetRenderState_CCWStencilFail sub_82A69F40 (state table entry (signature agrees)); was Katamari sub_824DC540
BANJO_RENUT_HOOK(sub_82A69F78, GetRenderStateHook<37>);  // D3DDevice_GetRenderState_CCWStencilZFail  // katamari-nx: N&B sub_82635998, render state 37 getter (state tables, this game index 37)  // bao-nx: D3DDevice_GetRenderState_CCWStencilZFail sub_82A69F78 (state table entry (signature agrees)); was Katamari sub_824DC578
BANJO_RENUT_HOOK(sub_82A69FA8, GetRenderStateHook<38>);  // D3DDevice_GetRenderState_CCWStencilPass  // katamari-nx: N&B sub_826359C8, render state 38 getter (state tables, this game index 38)  // bao-nx: D3DDevice_GetRenderState_CCWStencilPass sub_82A69FA8 (state table entry (signature agrees)); was Katamari sub_824DC5A8
BANJO_RENUT_HOOK(sub_82A69F08, GetRenderStateHook<39>);  // D3DDevice_GetRenderState_CCWStencilFunc  // katamari-nx: N&B sub_82635928, render state 39 getter (state tables, this game index 39)  // bao-nx: D3DDevice_GetRenderState_CCWStencilFunc sub_82A69F08 (state table entry (signature agrees)); was Katamari sub_824DC508
BANJO_RENUT_HOOK(sub_82A6A030, GetRenderStateHook<40>);  // D3DDevice_GetRenderState_CCWStencilRef  // katamari-nx: N&B sub_82635A50, render state 40 getter (state tables, this game index 40)  // bao-nx: D3DDevice_GetRenderState_CCWStencilRef sub_82A6A030 (state table entry (signature agrees)); was Katamari sub_824DC630
BANJO_RENUT_HOOK(sub_82A6A050, GetRenderStateHook<41>);  // D3DDevice_GetRenderState_CCWStencilMask  // katamari-nx: N&B sub_82635A70, render state 41 getter (state tables, this game index 41)  // bao-nx: D3DDevice_GetRenderState_CCWStencilMask sub_82A6A050 (state table entry (signature agrees)); was Katamari sub_824DC650
BANJO_RENUT_HOOK(sub_82A6A070, GetRenderStateHook<42>);  // D3DDevice_GetRenderState_CCWStencilWriteMask  // katamari-nx: N&B sub_82635A90, render state 42 getter (state tables, this game index 42)  // bao-nx: D3DDevice_GetRenderState_CCWStencilWriteMask sub_82A6A070 (state table entry (signature agrees)); was Katamari sub_824DC670
BANJO_RENUT_HOOK(sub_82A6A0C0, GetRenderStateHook<43>);  // D3DDevice_GetRenderState_ClipPlaneEnable  // katamari-nx: N&B sub_82635A98, render state 43 getter (state tables, this game index 43)  // bao-nx: D3DDevice_GetRenderState_ClipPlaneEnable sub_82A6A0C0 (state table entry (signature agrees)); was Katamari sub_824DC6B8
BANJO_RENUT_HOOK(sub_82A6A410, GetRenderStateHook<44>);  // D3DDevice_GetRenderState_PointSize  // katamari-nx: N&B sub_82635D10, render state 44 getter (state tables, this game index 44)  // bao-nx: D3DDevice_GetRenderState_PointSize sub_82A6A410 (state table entry (signature agrees)); was Katamari sub_824DC9F0
BANJO_RENUT_HOOK(sub_82A6A468, GetRenderStateHook<45>);  // D3DDevice_GetRenderState_PointSizeMin  // katamari-nx: N&B sub_82635D68, render state 45 getter (state tables, this game index 45)  // bao-nx: D3DDevice_GetRenderState_PointSizeMin sub_82A6A468 (state table entry (signature agrees)); was Katamari sub_824DCA48
BANJO_RENUT_HOOK(sub_82A6A3B8, GetRenderStateHook<46>);  // D3DDevice_GetRenderState_PointSpriteEnable  // katamari-nx: N&B sub_82635CB8, render state 46 getter (state tables, this game index 46)  // bao-nx: D3DDevice_GetRenderState_PointSpriteEnable sub_82A6A3B8 (state table entry (signature agrees)); was Katamari sub_824DC998
BANJO_RENUT_HOOK(sub_82A6A4C0, GetRenderStateHook<47>);  // D3DDevice_GetRenderState_PointSizeMax  // katamari-nx: N&B sub_82635D78, render state 47 getter (state tables, this game index 47)  // bao-nx: D3DDevice_GetRenderState_PointSizeMax sub_82A6A4C0 (state table entry (signature agrees)); was Katamari sub_824DCAA0
BANJO_RENUT_HOOK(sub_82A6A280, GetRenderStateHook<48>);  // D3DDevice_GetRenderState_MultiSampleAntiAlias  // katamari-nx: N&B sub_82635BB8, render state 48 getter (state tables, this game index 48)  // bao-nx: D3DDevice_GetRenderState_MultiSampleAntiAlias sub_82A6A280 (state table entry (signature agrees)); was Katamari sub_824DC860
BANJO_RENUT_HOOK(sub_82A6A2A8, GetRenderStateHook<49>);  // D3DDevice_GetRenderState_MultiSampleMask  // katamari-nx: N&B sub_82635BE0, render state 49 getter (state tables, this game index 49)  // bao-nx: D3DDevice_GetRenderState_MultiSampleMask sub_82A6A2A8 (state table entry (signature agrees)); was Katamari sub_824DC888
BANJO_RENUT_HOOK(sub_82A6A0E0, GetRenderStateHook<50>);  // D3DDevice_GetRenderState_ScissorTestEnable  // katamari-nx: N&B sub_82635AB8, render state 50 getter (state tables, this game index 50)  // bao-nx: D3DDevice_GetRenderState_ScissorTestEnable sub_82A6A0E0 (state table entry (signature agrees)); was Katamari sub_824DC6C8
BANJO_RENUT_HOOK(sub_82A6A190, GetRenderStateHook<51>);  // D3DDevice_GetRenderState_SlopeScaleDepthBias  // katamari-nx: N&B sub_82635B68, render state 51 getter (state tables, this game index 51)  // bao-nx: D3DDevice_GetRenderState_SlopeScaleDepthBias sub_82A6A190 (state table entry); was Katamari sub_824DC778
BANJO_RENUT_HOOK(sub_82A6A250, GetRenderStateHook<52>);  // D3DDevice_GetRenderState_DepthBias  // katamari-nx: N&B sub_82635B88, render state 52 getter (state tables, this game index 52)  // bao-nx: D3DDevice_GetRenderState_DepthBias sub_82A6A250 (state table entry (signature agrees)); was Katamari sub_824DC830
BANJO_RENUT_HOOK(sub_82A6A2E8, GetRenderStateHook<53>);  // D3DDevice_GetRenderState_ColorWriteEnable  // katamari-nx: N&B sub_82635BE8, render state 53 getter (state tables, this game index 53)  // bao-nx: D3DDevice_GetRenderState_ColorWriteEnable sub_82A6A2E8 (state table entry (signature agrees)); was Katamari sub_824DC8C8
BANJO_RENUT_HOOK(sub_82A6A328, GetRenderStateHook<54>);  // D3DDevice_GetRenderState_ColorWriteEnable1  // katamari-nx: N&B sub_82635C28, render state 54 getter (state tables, this game index 54)  // bao-nx: D3DDevice_GetRenderState_ColorWriteEnable1 sub_82A6A328 (state table entry (signature agrees)); was Katamari sub_824DC908
BANJO_RENUT_HOOK(sub_82A6A368, GetRenderStateHook<55>);  // D3DDevice_GetRenderState_ColorWriteEnable2  // katamari-nx: N&B sub_82635C68, render state 55 getter (state tables, this game index 55)  // bao-nx: D3DDevice_GetRenderState_ColorWriteEnable2 sub_82A6A368 (state table entry (signature agrees)); was Katamari sub_824DC948
BANJO_RENUT_HOOK(sub_82A6A3A8, GetRenderStateHook<56>);  // D3DDevice_GetRenderState_ColorWriteEnable3  // katamari-nx: N&B sub_82635CA8, render state 56 getter (state tables, this game index 56)  // bao-nx: D3DDevice_GetRenderState_ColorWriteEnable3 sub_82A6A3A8 (state table entry (signature agrees)); was Katamari sub_824DC988
BANJO_RENUT_HOOK(sub_82A6AB78, GetRenderStateHook<57>);  // D3DDevice_GetRenderState_TessellationMode  // katamari-nx: N&B sub_826363F0, render state 57 getter (state tables, this game index 57)  // bao-nx: D3DDevice_GetRenderState_TessellationMode sub_82A6AB78 (state table entry (signature agrees)); was Katamari sub_824DD1B8
BANJO_RENUT_HOOK(sub_82A6AB08, GetRenderStateHook<58>);  // D3DDevice_GetRenderState_MinTessellationLevel  // katamari-nx: N&B sub_82636380, render state 58 getter (state tables, this game index 58)  // bao-nx: D3DDevice_GetRenderState_MinTessellationLevel sub_82A6AB08 (state table entry (signature agrees)); was Katamari sub_824DD148
BANJO_RENUT_HOOK(sub_82A6AB40, GetRenderStateHook<59>);  // D3DDevice_GetRenderState_MaxTessellationLevel  // katamari-nx: N&B sub_826363B8, render state 59 getter (state tables, this game index 59)  // bao-nx: D3DDevice_GetRenderState_MaxTessellationLevel sub_82A6AB40 (state table entry (signature agrees)); was Katamari sub_824DD180
BANJO_RENUT_HOOK(sub_82A6A730, GetRenderStateHook<60>);  // D3DDevice_GetRenderState_Wrap0  // katamari-nx: N&B sub_82635FE8, render state 60 getter (state tables, this game index 60)  // bao-nx: D3DDevice_GetRenderState_Wrap0 sub_82A6A730 (state table entry (signature agrees)); was Katamari sub_824DCD10
BANJO_RENUT_HOOK(sub_82A6A740, GetRenderStateHook<61>);  // D3DDevice_GetRenderState_Wrap1  // katamari-nx: N&B sub_82635FF8, render state 61 getter (state tables, this game index 61)  // bao-nx: D3DDevice_GetRenderState_Wrap1 sub_82A6A740 (state table entry (signature agrees)); was Katamari sub_824DCD20
BANJO_RENUT_HOOK(sub_82A6A750, GetRenderStateHook<62>);  // D3DDevice_GetRenderState_Wrap2  // katamari-nx: N&B sub_82636008, render state 62 getter (state tables, this game index 62)  // bao-nx: D3DDevice_GetRenderState_Wrap2 sub_82A6A750 (state table entry (signature agrees)); was Katamari sub_824DCD30
BANJO_RENUT_HOOK(sub_82A6A760, GetRenderStateHook<63>);  // D3DDevice_GetRenderState_Wrap3  // katamari-nx: N&B sub_82636018, render state 63 getter (state tables, this game index 63)  // bao-nx: D3DDevice_GetRenderState_Wrap3 sub_82A6A760 (state table entry (signature agrees)); was Katamari sub_824DCD40
BANJO_RENUT_HOOK(sub_82A6A770, GetRenderStateHook<64>);  // D3DDevice_GetRenderState_Wrap4  // katamari-nx: N&B sub_82636028, render state 64 getter (state tables, this game index 64)  // bao-nx: D3DDevice_GetRenderState_Wrap4 sub_82A6A770 (state table entry (signature agrees)); was Katamari sub_824DCD50
BANJO_RENUT_HOOK(sub_82A6A780, GetRenderStateHook<65>);  // D3DDevice_GetRenderState_Wrap5  // katamari-nx: N&B sub_82636038, render state 65 getter (state tables, this game index 65)  // bao-nx: D3DDevice_GetRenderState_Wrap5 sub_82A6A780 (state table entry (signature agrees)); was Katamari sub_824DCD60
BANJO_RENUT_HOOK(sub_82A6A790, GetRenderStateHook<66>);  // D3DDevice_GetRenderState_Wrap6  // katamari-nx: N&B sub_82636048, render state 66 getter (state tables, this game index 66)  // bao-nx: D3DDevice_GetRenderState_Wrap6 sub_82A6A790 (state table entry (signature agrees)); was Katamari sub_824DCD70
BANJO_RENUT_HOOK(sub_82A6A7A0, GetRenderStateHook<67>);  // D3DDevice_GetRenderState_Wrap7  // katamari-nx: N&B sub_82636058, render state 67 getter (state tables, this game index 67)  // bao-nx: D3DDevice_GetRenderState_Wrap7 sub_82A6A7A0 (state table entry (signature agrees)); was Katamari sub_824DCD80
BANJO_RENUT_HOOK(sub_82A6A7B0, GetRenderStateHook<68>);  // D3DDevice_GetRenderState_Wrap8  // katamari-nx: N&B sub_82636068, render state 68 getter (state tables, this game index 68)  // bao-nx: D3DDevice_GetRenderState_Wrap8 sub_82A6A7B0 (state table entry (signature agrees)); was Katamari sub_824DCD90
BANJO_RENUT_HOOK(sub_82A6A7C0, GetRenderStateHook<69>);  // D3DDevice_GetRenderState_Wrap9  // katamari-nx: N&B sub_82636078, render state 69 getter (state tables, this game index 69)  // bao-nx: D3DDevice_GetRenderState_Wrap9 sub_82A6A7C0 (state table entry (signature agrees)); was Katamari sub_824DCDA0
BANJO_RENUT_HOOK(sub_82A6A7D0, GetRenderStateHook<70>);  // D3DDevice_GetRenderState_Wrap10  // katamari-nx: N&B sub_82636088, render state 70 getter (state tables, this game index 70)  // bao-nx: D3DDevice_GetRenderState_Wrap10 sub_82A6A7D0 (state table entry (signature agrees)); was Katamari sub_824DCDB0
BANJO_RENUT_HOOK(sub_82A6A7E0, GetRenderStateHook<71>);  // D3DDevice_GetRenderState_Wrap11  // katamari-nx: N&B sub_82636098, render state 71 getter (state tables, this game index 71)  // bao-nx: D3DDevice_GetRenderState_Wrap11 sub_82A6A7E0 (state table entry (signature agrees)); was Katamari sub_824DCDC0
BANJO_RENUT_HOOK(sub_82A6A7F0, GetRenderStateHook<72>);  // D3DDevice_GetRenderState_Wrap12  // katamari-nx: N&B sub_826360A8, render state 72 getter (state tables, this game index 72)  // bao-nx: D3DDevice_GetRenderState_Wrap12 sub_82A6A7F0 (state table entry (signature agrees)); was Katamari sub_824DCDD0
BANJO_RENUT_HOOK(sub_82A6A800, GetRenderStateHook<73>);  // D3DDevice_GetRenderState_Wrap13  // katamari-nx: N&B sub_826360B8, render state 73 getter (state tables, this game index 73)  // bao-nx: D3DDevice_GetRenderState_Wrap13 sub_82A6A800 (state table entry (signature agrees)); was Katamari sub_824DCDE0
BANJO_RENUT_HOOK(sub_82A6A810, GetRenderStateHook<74>);  // D3DDevice_GetRenderState_Wrap14  // katamari-nx: N&B sub_826360C8, render state 74 getter (state tables, this game index 74)  // bao-nx: D3DDevice_GetRenderState_Wrap14 sub_82A6A810 (state table entry (signature agrees)); was Katamari sub_824DCDF0
BANJO_RENUT_HOOK(sub_82A6A820, GetRenderStateHook<75>);  // D3DDevice_GetRenderState_Wrap15  // katamari-nx: N&B sub_826360D8, render state 75 getter (state tables, this game index 75)  // bao-nx: D3DDevice_GetRenderState_Wrap15 sub_82A6A820 (state table entry (signature agrees)); was Katamari sub_824DCE00
BANJO_RENUT_HOOK(sub_82A6A870, GetRenderStateHook<76>);  // D3DDevice_GetRenderState_ViewportEnable  // katamari-nx: N&B sub_826360E8, render state 76 getter (state tables, this game index 76)  // bao-nx: D3DDevice_GetRenderState_ViewportEnable sub_82A6A870 (state table entry (signature agrees)); was Katamari sub_824DCE50
BANJO_RENUT_HOOK(sub_82A6A910, GetRenderStateHook<77>);  // D3DDevice_GetRenderState_HighPrecisionBlendEnable  // katamari-nx: N&B sub_82636188, render state 77 getter (state tables, this game index 77)  // bao-nx: D3DDevice_GetRenderState_HighPrecisionBlendEnable sub_82A6A910 (state table entry (signature agrees)); was Katamari sub_824DCF08
BANJO_RENUT_HOOK(sub_82A6A9A8, GetRenderStateHook<78>);  // D3DDevice_GetRenderState_HighPrecisionBlendEnable1  // katamari-nx: N&B sub_82636220, render state 78 getter (state tables, this game index 78)  // bao-nx: D3DDevice_GetRenderState_HighPrecisionBlendEnable1 sub_82A6A9A8 (state table entry (signature agrees)); was Katamari sub_824DCFB8
BANJO_RENUT_HOOK(sub_82A6AA40, GetRenderStateHook<79>);  // D3DDevice_GetRenderState_HighPrecisionBlendEnable2  // katamari-nx: N&B sub_826362B8, render state 79 getter (state tables, this game index 79)  // bao-nx: D3DDevice_GetRenderState_HighPrecisionBlendEnable2 sub_82A6AA40 (state table entry (signature agrees)); was Katamari sub_824DD068
BANJO_RENUT_HOOK(sub_82A6AAD8, GetRenderStateHook<80>);  // D3DDevice_GetRenderState_HighPrecisionBlendEnable3  // katamari-nx: N&B sub_82636350, render state 80 getter (state tables, this game index 80)  // bao-nx: D3DDevice_GetRenderState_HighPrecisionBlendEnable3 sub_82A6AAD8 (state table entry (signature agrees)); was Katamari sub_824DD118
BANJO_RENUT_HOOK(sub_82A6ABB0, GetRenderStateHook<81>);  // D3DDevice_GetRenderState_HalfPixelOffset  // katamari-nx: N&B sub_82636428, render state 81 getter (state tables, this game index 81)  // bao-nx: D3DDevice_GetRenderState_HalfPixelOffset sub_82A6ABB0 (state table entry (signature agrees)); was Katamari sub_824DD1F0
BANJO_RENUT_HOOK(sub_82A6ABE0, GetRenderStateHook<82>);  // D3DDevice_GetRenderState_PrimitiveResetEnable  // katamari-nx: N&B sub_82636458, render state 82 getter (state tables, this game index 82)  // bao-nx: D3DDevice_GetRenderState_PrimitiveResetEnable sub_82A6ABE0 (state table entry (signature agrees)); was Katamari sub_824DD220
BANJO_RENUT_HOOK(sub_82A6AC10, GetRenderStateHook<83>);  // D3DDevice_GetRenderState_PrimitiveResetIndex  // katamari-nx: N&B sub_82636488, render state 83 getter (state tables, this game index 83)  // bao-nx: D3DDevice_GetRenderState_PrimitiveResetIndex sub_82A6AC10 (state table entry (signature agrees)); was Katamari sub_824DD250
BANJO_RENUT_HOOK(sub_82A6AC38, GetRenderStateHook<84>);  // D3DDevice_GetRenderState_AlphaToMaskEnable  // katamari-nx: N&B sub_826364B0, render state 84 getter (state tables, this game index 84)  // bao-nx: D3DDevice_GetRenderState_AlphaToMaskEnable sub_82A6AC38 (state table entry (signature agrees)); was Katamari sub_824DD278
BANJO_RENUT_HOOK(sub_82A6AC68, GetRenderStateHook<85>);  // D3DDevice_GetRenderState_AlphaToMaskOffsets  // katamari-nx: N&B sub_826364E0, render state 85 getter (state tables, this game index 85)  // bao-nx: D3DDevice_GetRenderState_AlphaToMaskOffsets sub_82A6AC68 (state table entry (signature agrees)); was Katamari sub_824DD2A8
BANJO_RENUT_HOOK(sub_82A6AC98, GetRenderStateHook<86>);  // D3DDevice_GetRenderState_GuardBand_X  // katamari-nx: N&B sub_82636510, render state 86 getter (state tables, this game index 86)  // bao-nx: D3DDevice_GetRenderState_GuardBand_X sub_82A6AC98 (state table entry (signature agrees)); was Katamari sub_824DD2E8
BANJO_RENUT_HOOK(sub_82A6ACC8, GetRenderStateHook<87>);  // D3DDevice_GetRenderState_GuardBand_Y  // katamari-nx: N&B sub_82636540, render state 87 getter (state tables, this game index 87)  // bao-nx: D3DDevice_GetRenderState_GuardBand_Y sub_82A6ACC8 (state table entry (signature agrees)); was Katamari sub_824DD318
BANJO_RENUT_HOOK(sub_82A6ACF0, GetRenderStateHook<88>);  // D3DDevice_GetRenderState_DiscardBand_X  // katamari-nx: N&B sub_82636568, render state 88 getter (state tables, this game index 88)  // bao-nx: D3DDevice_GetRenderState_DiscardBand_X sub_82A6ACF0 (state table entry (signature agrees)); was Katamari sub_824DD340
BANJO_RENUT_HOOK(sub_82A6AD20, GetRenderStateHook<89>);  // D3DDevice_GetRenderState_DiscardBand_Y  // katamari-nx: N&B sub_82636598, render state 89 getter (state tables, this game index 89)  // bao-nx: D3DDevice_GetRenderState_DiscardBand_Y sub_82A6AD20 (state table entry (signature agrees)); was Katamari sub_824DD370
BANJO_RENUT_HOOK(sub_82A6ADE0, GetRenderStateHook<90>);  // D3DDevice_GetRenderState_HiStencilEnable  // katamari-nx: N&B sub_82636600, render state 90 getter (state tables, this game index 90)  // bao-nx: D3DDevice_GetRenderState_HiStencilEnable sub_82A6ADE0 (state table entry (signature agrees)); was Katamari sub_824DD430
BANJO_RENUT_HOOK(sub_82A6AE10, GetRenderStateHook<91>);  // D3DDevice_GetRenderState_HiStencilWriteEnable  // katamari-nx: N&B sub_82636630, render state 91 getter (state tables, this game index 91)  // bao-nx: D3DDevice_GetRenderState_HiStencilWriteEnable sub_82A6AE10 (state table entry (signature agrees)); was Katamari sub_824DD460
BANJO_RENUT_HOOK(sub_82A6AE40, GetRenderStateHook<92>);  // D3DDevice_GetRenderState_HiStencilFunc  // katamari-nx: N&B sub_82636660, render state 92 getter (state tables, this game index 92)  // bao-nx: D3DDevice_GetRenderState_HiStencilFunc sub_82A6AE40 (state table entry (signature agrees)); was Katamari sub_824DD490
BANJO_RENUT_HOOK(sub_82A6AE68, GetRenderStateHook<93>);  // D3DDevice_GetRenderState_HiStencilRef  // katamari-nx: N&B sub_82636688, render state 93 getter (state tables, this game index 93)  // bao-nx: D3DDevice_GetRenderState_HiStencilRef sub_82A6AE68 (state table entry (signature agrees)); was Katamari sub_824DD4B8
BANJO_RENUT_HOOK(sub_82A6AE78, GetRenderStateHook<94>);  // D3DDevice_GetRenderState_PresentInterval  // katamari-nx: N&B sub_82636698, render state 94 getter (state tables, this game index 94)  // bao-nx: D3DDevice_GetRenderState_PresentInterval sub_82A6AE78 (state table entry (signature agrees)); was Katamari sub_824DD4C8
BANJO_RENUT_HOOK(sub_82A6AE90, GetRenderStateHook<95>);  // D3DDevice_GetRenderState_PresentImmediateThreshold  // katamari-nx: N&B sub_826366B0, render state 95 getter (state tables, this game index 95)  // bao-nx: D3DDevice_GetRenderState_PresentImmediateThreshold sub_82A6AE90 (state table entry (signature agrees)); was Katamari sub_824DD4E0
BANJO_RENUT_HOOK(sub_82A6AD48, GetRenderStateHook<96>);  // D3DDevice_GetRenderState_HiZEnable  // katamari-nx: N&B sub_826365C0, render state 96 getter (state tables, this game index 96)  // bao-nx: D3DDevice_GetRenderState_HiZEnable sub_82A6AD48 (state table entry (signature agrees)); was Katamari sub_824DD398
BANJO_RENUT_HOOK(sub_82A6ADB0, GetRenderStateHook<97>);  // D3DDevice_GetRenderState_HiZWriteEnable  // katamari-nx: N&B sub_826365D0, render state 97 getter (state tables, this game index 97)  // bao-nx: D3DDevice_GetRenderState_HiZWriteEnable sub_82A6ADB0 (state table entry (signature agrees)); was Katamari sub_824DD400
BANJO_RENUT_HOOK(sub_82A69C40, GetRenderStateHook<98>);  // D3DDevice_GetRenderState_LastPixel  // katamari-nx: N&B sub_82635688, render state 98 getter (state tables, this game index 98)  // bao-nx: D3DDevice_GetRenderState_LastPixel sub_82A69C40 (state table entry (signature agrees)); was Katamari sub_824DC248
BANJO_RENUT_HOOK(sub_82A69C90, GetRenderStateHook<99>);  // D3DDevice_GetRenderState_LineWidth  // katamari-nx: N&B sub_826356D8, render state 99 getter (state tables, this game index 99)  // bao-nx: D3DDevice_GetRenderState_LineWidth sub_82A69C90 (state table entry); was Katamari sub_824DC298
BANJO_RENUT_HOOK(sub_82A69CE8, GetRenderStateHook<100>);  // D3DDevice_GetRenderState_Buffer2Frames  // katamari-nx: N&B sub_82635730, render state 100 getter (state tables, this game index 100)  // bao-nx: D3DDevice_GetRenderState_Buffer2Frames sub_82A69CE8 (state table entry (signature agrees)); was Katamari sub_824DC2E8

// Sampler state getters (off_82E50BD0, field 0).
BANJO_RENUT_HOOK(sub_82A6B658, GetSamplerStateHook<0>);  // D3DDevice_GetSamplerState_AddressU  // katamari-nx: N&B sub_82636C00, sampler state 0 getter (state tables, this game index 0)  // bao-nx: D3DDevice_GetSamplerState_AddressU sub_82A6B658 (state table entry (signature agrees)); was Katamari sub_824DDC68
BANJO_RENUT_HOOK(sub_82A6B6A8, GetSamplerStateHook<1>);  // D3DDevice_GetSamplerState_AddressV  // katamari-nx: N&B sub_82636C18, sampler state 1 getter (state tables, this game index 1)  // bao-nx: D3DDevice_GetSamplerState_AddressV sub_82A6B6A8 (state table entry (signature agrees)); was Katamari sub_824DDCB8
BANJO_RENUT_HOOK(sub_82A6B6F8, GetSamplerStateHook<2>);  // D3DDevice_GetSamplerState_AddressW  // katamari-nx: N&B sub_82636C68, sampler state 2 getter (state tables, this game index 2)  // bao-nx: D3DDevice_GetSamplerState_AddressW sub_82A6B6F8 (state table entry (signature agrees)); was Katamari sub_824DDD08
BANJO_RENUT_HOOK(sub_82A6B5F8, GetSamplerStateHook<3>);  // D3DDevice_GetSamplerState_BorderColor  // katamari-nx: N&B sub_82636BD8, sampler state 3 getter (state tables, this game index 3)  // bao-nx: D3DDevice_GetSamplerState_BorderColor sub_82A6B5F8 (state table entry (signature agrees)); was Katamari sub_824DDC10
BANJO_RENUT_HOOK(sub_82A6B110, GetSamplerStateHook<4>);  // D3DDevice_GetSamplerState_MagFilter  // katamari-nx: N&B sub_826367A0, sampler state 4 getter (state tables, this game index 4)  // bao-nx: D3DDevice_GetSamplerState_MagFilter sub_82A6B110 (state table entry (signature agrees)); was Katamari sub_824DD740
BANJO_RENUT_HOOK(sub_82A6AF68, GetSamplerStateHook<5>);  // D3DDevice_GetSamplerState_MinFilter  // katamari-nx: N&B sub_826366C0, sampler state 5 getter (state tables, this game index 5)  // bao-nx: D3DDevice_GetSamplerState_MinFilter sub_82A6AF68 (state table entry (signature agrees)); was Katamari sub_824DD5B0
BANJO_RENUT_HOOK(sub_82A6B228, GetSamplerStateHook<6>);  // D3DDevice_GetSamplerState_MipFilter  // katamari-nx: N&B sub_82636878, sampler state 6 getter (state tables, this game index 6)  // bao-nx: D3DDevice_GetSamplerState_MipFilter sub_82A6B228 (state table entry (signature agrees)); was Katamari sub_824DD850
BANJO_RENUT_HOOK(sub_82A6B468, GetSamplerStateHook<7>);  // D3DDevice_GetSamplerState_MipMapLodBias  // katamari-nx: N&B sub_82636AB8, sampler state 7 getter (state tables, this game index 7)  // bao-nx: D3DDevice_GetSamplerState_MipMapLodBias sub_82A6B468 (state table entry (signature agrees)); was Katamari sub_824DDA80
BANJO_RENUT_HOOK(sub_82A6B520, GetSamplerStateHook<8>);  // D3DDevice_GetSamplerState_MaxMipLevel  // katamari-nx: N&B sub_82636B00, sampler state 8 getter (state tables, this game index 8)  // bao-nx: D3DDevice_GetSamplerState_MaxMipLevel sub_82A6B520 (state table entry (signature agrees)); was Katamari sub_824DDB30
BANJO_RENUT_HOOK(sub_82A6B350, GetSamplerStateHook<9>);  // D3DDevice_GetSamplerState_MaxAnisotropy  // katamari-nx: N&B sub_826369A0, sampler state 9 getter (state tables, this game index 9)  // bao-nx: D3DDevice_GetSamplerState_MaxAnisotropy sub_82A6B350 (state table entry (signature agrees)); was Katamari sub_824DD968
BANJO_RENUT_HOOK(sub_82A6B1D8, GetSamplerStateHook<10>);  // D3DDevice_GetSamplerState_MagFilterZ  // katamari-nx: N&B sub_82636868, sampler state 10 getter (state tables, this game index 10)  // bao-nx: D3DDevice_GetSamplerState_MagFilterZ sub_82A6B1D8 (state table entry (signature agrees)); was Katamari sub_824DD800
BANJO_RENUT_HOOK(sub_82A6B038, GetSamplerStateHook<11>);  // D3DDevice_GetSamplerState_MinFilterZ  // katamari-nx: N&B sub_82636790, sampler state 11 getter (state tables, this game index 11)  // bao-nx: D3DDevice_GetSamplerState_MinFilterZ sub_82A6B038 (state table entry (signature agrees)); was Katamari sub_824DD670
BANJO_RENUT_HOOK(sub_82A6B2D8, GetSamplerStateHook<12>);  // D3DDevice_GetSamplerState_SeparateZFilterEnable  // katamari-nx: N&B sub_82636928, sampler state 12 getter (state tables, this game index 12)  // bao-nx: D3DDevice_GetSamplerState_SeparateZFilterEnable sub_82A6B2D8 (state table entry (signature agrees)); was Katamari sub_824DD8F0
BANJO_RENUT_HOOK(sub_82A6B5A0, GetSamplerStateHook<13>);  // D3DDevice_GetSamplerState_MinMipLevel  // katamari-nx: N&B sub_82636B80, sampler state 13 getter (state tables, this game index 13)  // bao-nx: D3DDevice_GetSamplerState_MinMipLevel sub_82A6B5A0 (state table entry (signature agrees)); was Katamari sub_824DDBB0
BANJO_RENUT_HOOK(sub_82A6B750, GetSamplerStateHook<14>);  // D3DDevice_GetSamplerState_TrilinearThreshold  // katamari-nx: N&B sub_82636CC0, sampler state 14 getter (state tables, this game index 14)  // bao-nx: D3DDevice_GetSamplerState_TrilinearThreshold sub_82A6B750 (state table entry (signature agrees)); was Katamari sub_824DDD60
BANJO_RENUT_HOOK(sub_82A6B3C0, GetSamplerStateHook<15>);  // D3DDevice_GetSamplerState_AnisotropyBias  // katamari-nx: N&B sub_82636A10, sampler state 15 getter (state tables, this game index 15)  // bao-nx: D3DDevice_GetSamplerState_AnisotropyBias sub_82A6B3C0 (state table entry); was Katamari sub_824DD9D8
BANJO_RENUT_HOOK(sub_82A6B7A8, GetSamplerStateHook<16>);  // D3DDevice_GetSamplerState_HGradientExpBias  // katamari-nx: N&B sub_82636D18, sampler state 16 getter (state tables, this game index 16)  // bao-nx: D3DDevice_GetSamplerState_HGradientExpBias sub_82A6B7A8 (state table entry (signature agrees)); was Katamari sub_824DDDB8
BANJO_RENUT_HOOK(sub_82A6B800, GetSamplerStateHook<17>);  // D3DDevice_GetSamplerState_VGradientExpBias  // katamari-nx: N&B sub_82636D70, sampler state 17 getter (state tables, this game index 17)  // bao-nx: D3DDevice_GetSamplerState_VGradientExpBias sub_82A6B800 (state table entry (signature agrees)); was Katamari sub_824DDE10
BANJO_RENUT_HOOK(sub_82A6B858, GetSamplerStateHook<18>);  // D3DDevice_GetSamplerState_WhiteBorderColorW  // katamari-nx: N&B sub_82636DC8, sampler state 18 getter (state tables, this game index 18)  // bao-nx: D3DDevice_GetSamplerState_WhiteBorderColorW sub_82A6B858 (state table entry (signature agrees)); was Katamari sub_824DDE68
BANJO_RENUT_HOOK(sub_82A6B8B8, GetSamplerStateHook<19>);  // D3DDevice_GetSamplerState_PointBorderEnable  // katamari-nx: N&B sub_82636E28, sampler state 19 getter (state tables, this game index 19)  // bao-nx: D3DDevice_GetSamplerState_PointBorderEnable sub_82A6B8B8 (state table entry (signature agrees)); was Katamari sub_824DDEC8

// bao-nx (2026-12-15): Arkham Origins' D3DQuery_GetData, sub_82A72C88 (XDK 2.0.21250, LTCG: query r3, data r4). Its
// query object is Blur's layout (type 9 at +4, issued 0x40 in the byte at +20, the fence at +24, blocks from +28, their
// number at +148); it adds END's ZPass_A + ZPass_B (+16, +20) less BEGIN's (+48, +52) per block, and says not ready
// while the fence at +24 is ahead of the GPU's read pointer (device +11024). Unhooked, UE3's rendering thread spun in
// it for ever on the first occlusion query of the 3D scene, and the game thread waited on its render command fence
// (PC boots 3 and 4; tools/pc_thread_stacks.py, hang3: the spinning thread at 82A72CDC).
RENUT_D3DQUERY_GETDATA_HOOK(sub_82A72C88);
// bao-nx (2026-12-15): D3DQuery_Issue sub_82A729D8 (the device at query +0, `cmpwi r11,9` on the type at +4, the
// block count stored at +148, BEGIN = flags 0x2: rlwinm. r11,r4,0,30,30; li r11,-275: the 0xFFFFFEED sentinel), the
// form port 395's hook expects: real occlusion queries (renut_occlusion_real, bao_switch_defaults.toml). Gears-NX
// (UE3, this base): 92 % of its draws behind a query; 23 -> 26-27 fps on the console.
RENUT_D3DQUERY_ISSUE_HOOK(sub_82A729D8);
