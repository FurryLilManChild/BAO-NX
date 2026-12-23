// bao-nx (2026-12-17, test 8): the port menu's two GPU rows and their counters, outside the renderer's own namespace
// so the draw path (render/draw.cpp), the shadow clear (render/draw.cpp) and the 10 s GPU profile line
// (backend/gpu_profile.cpp) all read them. Both are read at every use: a menu change applies at the next draw.

#include <rex/cvar.h>

#include <atomic>
#include <cstdint>

REXCVAR_DEFINE_BOOL(bao_sync_view_skip, false, "Batman",
                    "Skip the EDRAM view copy before a full-screen opaque draw that overwrites the whole target "
                    "(asura-nx's asura_sync_view_skip_overwrite). Can change the picture if such a draw does not cover "
                    "the screen: check it. Applies at once");
REXCVAR_DEFINE_BOOL(bao_shadow_dirty_rect, false, "Batman",
                    "Shadow depth maps cleared to 1.0 and resolved only over the part the shadow draws touched "
                    "(asura-nx's asura_shadow_dirty_rect). Meant to keep the picture: check it. Applies at once");

std::atomic<uint64_t> g_bao_sync_made{0}, g_bao_sync_skipped{0};
std::atomic<uint64_t> g_bao_shadow_clears_cut{0}, g_bao_shadow_resolves_cut{0};
