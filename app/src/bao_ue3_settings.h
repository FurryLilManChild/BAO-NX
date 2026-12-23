#pragma once
// bao-nx (2026-12-16): UE3's own [SystemSettings] as a player option (bao_ue3_system_settings); see the .cpp.
#include <filesystem>

namespace bao {
// From the app's OnPreSetup, before the VFS is mounted: with the key set, serves the game a copy of
// Coalesced_INT.bin with those values. Empty: nothing changes.
void ApplyUe3SystemSettings(const std::filesystem::path& game_root);
// The port menu changed a UE3 row: the live watcher writes it now instead of within 250 ms.
void Ue3RowsChanged();
}  // namespace bao
