// bao-nx (2026-12-16): UE3's own quality settings for Batman: Arkham Origins, as a player option.
//
// The game reads its engine settings ([SystemSettings] of Xe-BmEngine.ini: DynamicShadows, MotionBlur, AmbientOcclusion,
// ScreenPercentage and 150 more) from BmGame/CookedXenon/Coalesced_<language>.bin at start. With
// bao_ue3_system_settings set ("Key=Value;Key=Value"), the start reads the player's own file, writes a copy with those
// values into cache/ next to the NRO (only when the settings or the source changed) and serves the game that copy
// (SetHostFileOverride, sdk host_path_entry.cpp). The player's game files are never written. Empty (the default): the
// game's own file and its own picture, as before.
//
// The file (parsed to its last byte, tools/ none needed): a big-endian int32 count of ini files; each an FString name, an
// int32 count of sections; each section an FString name and an int32 count of key / value FString pairs. An FString is
// a big-endian int32 length, negative for UTF-16LE characters (the terminating 0 counted), positive for 8-bit ones.
// Only English (Coalesced_INT.bin, user_language 1) is rewritten.

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/filesystem/devices/host_path_entry.h>
#include <rex/logging.h>
#include <rex/frame_latency.h>
#include <rex/system/kernel_state.h>
#include <rex/memory.h>
#include <rex/types.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <thread>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include "bao_ue3_settings.h"

REXCVAR_DEFINE_STRING(bao_ue3_system_settings, "", "Batman",
                      "UE3's own [SystemSettings] values for the game, \"Key=Value;Key=Value\" (for example "
                      "\"DynamicShadows=False;MotionBlur=False\"): a copy of Coalesced_INT.bin with them is served to the "
                      "game (cache/ next to the NRO). Changes the picture. Empty: the game's own settings. Read at start")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

// bao-nx (2026-12-16): settings under test are port-menu rows, not a new toml for each try, the GPU ones
// included: one row per UE3 effect, each "Game" (the game's own value, nothing added) by
// default.
// bao-nx (2026-12-17): the rows are live. They are no longer
// written into the served Coalesced copy (bao_ue3_system_settings still is); a watcher thread writes them into the
// game's own settings object instead, within 250 ms of a change (Ue3LiveWatcher below).
// Shadows stay at the next start: XMOW-nx (ramonDias07, UE3) changed DynamicShadows live and UE3 freed guest heap on
// its render thread and crashed (its 0.1.22); LP3-nx never writes it; the shadow maps' size is set at Initialize.
#define BAO_UE3_ROW(name, help) \
  REXCVAR_DEFINE_STRING(name, "Game", "Batman", help " Changes the picture. Applies at once");
REXCVAR_DEFINE_STRING(bao_ue3_shadows, "Game", "Batman",
                      "UE3's dynamic shadows: Game, Lower (smaller shadow maps) or Off. Changes the picture. Read at "
                      "start")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
BAO_UE3_ROW(bao_ue3_ambient_occlusion, "UE3's ambient occlusion (HBAO): Game or Off.")
BAO_UE3_ROW(bao_ue3_motion_blur, "UE3's motion blur: Game or Off.")
// bao-nx (2026-12-20, test 13): depth of field is always on; kept only so an old toml
// line is read without a warning; ignored (no live choice writes DepthOfField, +68 is not in kLiveFields).
REXCVAR_DEFINE_STRING(bao_ue3_depth_of_field, "Game", "Batman",
                      "Ignored (2026-12-20): UE3's depth of field always stays the game's own (on)");
BAO_UE3_ROW(bao_ue3_bloom, "UE3's bloom: Game or Off.")
BAO_UE3_ROW(bao_ue3_light_shafts, "UE3's light shafts and lens flares: Game or Off.")
BAO_UE3_ROW(bao_ue3_distortion, "UE3's distortion (heat haze, refraction): Game or Off.")
BAO_UE3_ROW(bao_ue3_half_res_effects, "UE3's half-resolution smoke and particles: Game or On.")
#undef BAO_UE3_ROW

namespace bao {
namespace {

// The rows' keys, appended after the string's ("" for "Game" or a value the row does not know).
std::string Ue3RowSettings() {
  struct Row {
    const char* name;
    const char* choice;
    const char* keys;
  };
  static const Row kRows[] = {
      {"bao_ue3_shadows", "Lower", "MaxShadowResolution=256;MaxWholeSceneDominantShadowResolution=672"},
      {"bao_ue3_shadows", "Off", "DynamicShadows=False;LightEnvironmentShadows=False"},
      // (2026-12-17) the other rows are live (Ue3LiveWatcher), not in the copy.
  };
  std::string out;
  for (const Row& r : kRows) {
    if (rex::cvar::GetFlagByName(r.name) == r.choice) {
      if (!out.empty()) out += ';';
      out += r.keys;
    }
  }
  return out;
}

// --- Live rows (2026-12-17) ---------------------------------------------------------------------------------------------
// GSystemSettings (FSystemSettings) is at 0x834330A0: sub_8240C6D8 passes it to sub_8236EC38, whose {name, &field}
// table gives the offsets below (UTF-16 names at 0x820CFxxx: MotionBlur +60, DepthOfField +68, AmbientOcclusion +72,
// Bloom +108, bAllowLightShafts +112, Distortion +116, bAllowDownsampledTranslucency +128, LensFlares +136,
// DynamicShadows +1048, LightEnvironmentShadows +1052, MaxShadowResolution +1068, MaxWholeSceneDominantShadowResolution
// +1072 (the shadow fields are not written live: see bao_ue3_shadows); vtable 0x820D1E40 at +0, stored by sub_8236E880). The render thread reads its own copy of some of them:
// sub_8236E880 copies +60 to +1208, +72 to +1212, +1048 to +1216, +1068 to +1252, +1072 to +1256, and sub_823705F0
// sends the same copy as a render command when the game applies new settings. A row writes the game's field and,
// where there is one, the render copy (LP3-nx's design, lp3_bench_impl.h: the game's own value kept per field, a value
// the game writes itself becomes the new one). Each field the rows touch is read once first (after the game's 120th Swap,
// when its settings are long loaded): "Game" puts that value back, and a field no row touches is never written.
constexpr uint32_t kSystemSettings = 0x834330A0;
constexpr uint32_t kSystemSettingsVtable = 0x820D1E40;

struct LiveField {
  uint32_t off;
  int32_t render_off;  // -1: no render-thread copy
};
struct LiveChoice {
  const char* row;
  const char* choice;
  uint32_t off;
  uint32_t value;
};
constexpr LiveField kLiveFields[] = {
    {60, 1208}, {72, 1212}, {108, -1}, {112, -1}, {116, -1}, {128, -1}, {136, -1},
};
constexpr LiveChoice kLiveChoices[] = {
    {"bao_ue3_ambient_occlusion", "Off", 72, 0},
    {"bao_ue3_motion_blur", "Off", 60, 0},
    {"bao_ue3_bloom", "Off", 108, 0},
    {"bao_ue3_light_shafts", "Off", 112, 0},
    {"bao_ue3_light_shafts", "Off", 136, 0},
    {"bao_ue3_distortion", "Off", 116, 0},
    {"bao_ue3_half_res_effects", "On", 128, 1},
};
constexpr size_t kLiveCount = sizeof(kLiveFields) / sizeof(kLiveFields[0]);

uint8_t* Guest(uint32_t address) {
  auto* ks = rex::system::kernel_state();
  return ks && ks->memory() ? ks->memory()->TranslateVirtual(address) : nullptr;
}
uint32_t LoadBE(uint32_t address) {
  uint32_t v;
  std::memcpy(&v, Guest(address), 4);
  return rex::byte_swap(v);
}
void StoreBE(uint32_t address, uint32_t value) {
  const uint32_t v = rex::byte_swap(value);
  std::memcpy(Guest(address), &v, 4);
}

std::atomic<bool> g_live_wake{false};

void Ue3LiveWatcher() {
  uint32_t game_value[kLiveCount] = {};
  uint32_t written[kLiveCount] = {};
  bool touched[kLiveCount] = {};
  bool ready = false;
  std::string last_logged;
  for (;;) {
    for (int i = 0; i < 25 && !g_live_wake.exchange(false); ++i)
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    if (!ready) {
      if (rex::latency::SwapCount() < 120 || !Guest(kSystemSettings) || LoadBE(kSystemSettings) != kSystemSettingsVtable)
        continue;
      for (size_t i = 0; i < kLiveCount; ++i) game_value[i] = LoadBE(kSystemSettings + kLiveFields[i].off);
      ready = true;
      std::string vals;
      for (size_t i = 0; i < kLiveCount; ++i) vals += fmt::format("+{}={} ", kLiveFields[i].off, game_value[i]);
      REXLOG_INFO("[bao ue3] live rows ready; the game's own values: {}", vals);
    }
    std::string summary;
    for (size_t i = 0; i < kLiveCount; ++i) {
      const LiveField& f = kLiveFields[i];
      bool want_set = false;
      uint32_t want = 0;
      for (const LiveChoice& c : kLiveChoices)
        if (c.off == f.off && rex::cvar::GetFlagByName(c.row) == c.choice) {
          want_set = true;
          want = c.value;
        }
      const uint32_t now = LoadBE(kSystemSettings + f.off);
      if (touched[i] && now != written[i]) game_value[i] = now;  // the game wrote it (an ini load): its new own value
      if (!want_set && !touched[i]) {
        game_value[i] = now;  // never ours: the game's field, followed and left alone
        continue;
      }
      const uint32_t v = want_set ? want : game_value[i];
      written[i] = v;
      if (now != v) StoreBE(kSystemSettings + f.off, v);
      if (f.render_off >= 0 && LoadBE(kSystemSettings + uint32_t(f.render_off)) != v)
        StoreBE(kSystemSettings + uint32_t(f.render_off), v);
      touched[i] = want_set;
      summary += fmt::format("+{}={} ", f.off, v);
    }
    if (summary != last_logged) {
      REXLOG_INFO("[bao ue3] live rows written: {}", summary.empty() ? std::string("none (all Game)") : summary);
      last_logged = summary;
    }
  }
}

struct FStr {
  bool wide = true;
  std::u16string text;  // without the terminating 0
};
struct Section {
  FStr name;
  std::vector<std::pair<FStr, FStr>> pairs;
};
struct IniFile {
  FStr name;
  std::vector<Section> sections;
};

class Reader {
 public:
  explicit Reader(const std::vector<uint8_t>& b) : b_(b) {}
  bool I32(int32_t& v) {
    if (p_ + 4 > b_.size()) return false;
    v = int32_t(uint32_t(b_[p_]) << 24 | uint32_t(b_[p_ + 1]) << 16 | uint32_t(b_[p_ + 2]) << 8 | uint32_t(b_[p_ + 3]));
    p_ += 4;
    return true;
  }
  bool Str(FStr& s) {
    int32_t n;
    if (!I32(n)) return false;
    s.text.clear();
    if (n == 0) return true;
    if (n < 0) {
      if (n < -(1 << 24)) return false;
      const size_t count = size_t(-int64_t(n));
      if (p_ + count * 2 > b_.size()) return false;
      s.wide = true;
      for (size_t i = 0; i < count; ++i) s.text.push_back(char16_t(b_[p_ + 2 * i] | b_[p_ + 2 * i + 1] << 8));
      p_ += count * 2;
    } else {
      if (n > (1 << 24) || p_ + size_t(n) > b_.size()) return false;
      s.wide = false;
      for (int32_t i = 0; i < n; ++i) s.text.push_back(char16_t(b_[p_ + i]));
      p_ += size_t(n);
    }
    if (!s.text.empty() && s.text.back() == 0) s.text.pop_back();
    return true;
  }
  bool AtEnd() const { return p_ == b_.size(); }

 private:
  const std::vector<uint8_t>& b_;
  size_t p_ = 0;
};

void PutI32(std::vector<uint8_t>& o, int32_t v) {
  const uint32_t u = uint32_t(v);
  o.push_back(uint8_t(u >> 24));
  o.push_back(uint8_t(u >> 16));
  o.push_back(uint8_t(u >> 8));
  o.push_back(uint8_t(u));
}
void PutStr(std::vector<uint8_t>& o, const FStr& s) {
  if (s.text.empty()) {
    PutI32(o, 0);
    return;
  }
  const int32_t n = int32_t(s.text.size() + 1);
  if (s.wide) {
    PutI32(o, -n);
    for (char16_t c : s.text) {
      o.push_back(uint8_t(c));
      o.push_back(uint8_t(c >> 8));
    }
    o.push_back(0);
    o.push_back(0);
  } else {
    PutI32(o, n);
    for (char16_t c : s.text) o.push_back(uint8_t(c));
    o.push_back(0);
  }
}

std::string Lower(std::string s) {
  for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
  return s;
}
std::string Narrow(const std::u16string& s) {
  std::string o;
  for (char16_t c : s) o.push_back(c < 128 ? char(c) : '?');
  return o;
}
std::u16string Widen(const std::string& s) { return std::u16string(s.begin(), s.end()); }
std::string Trim(std::string s) {
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
  size_t i = 0;
  while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
  return s.substr(i);
}

bool ReadAll(const std::filesystem::path& p, std::vector<uint8_t>& out) {
  std::ifstream f(p, std::ios::binary);
  if (!f) return false;
  out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
  return true;
}

}  // namespace

void Ue3RowsChanged() { g_live_wake.store(true); }

void ApplyUe3SystemSettings(const std::filesystem::path& game_root) {
  std::string wanted = REXCVAR_GET(bao_ue3_system_settings);
  // bao-nx (2026-12-17): the rows are live (Ue3LiveWatcher), not written into the copy. The watcher runs for the
  // whole session (a leaked std::thread: no detach on the Switch, no join at exit).
  {
    static std::thread* watcher = new std::thread(Ue3LiveWatcher);
    (void)watcher;
    REXLOG_INFO("[bao ue3] live rows: ambient occlusion {}, motion blur {}, depth of field always the game's ({} ignored), bloom {}, light shafts {}, "
                "distortion {}, half-res effects {} (written after the game's 120th frame)",
                REXCVAR_GET(bao_ue3_ambient_occlusion), REXCVAR_GET(bao_ue3_motion_blur),
                REXCVAR_GET(bao_ue3_depth_of_field), REXCVAR_GET(bao_ue3_bloom), REXCVAR_GET(bao_ue3_light_shafts),
                REXCVAR_GET(bao_ue3_distortion), REXCVAR_GET(bao_ue3_half_res_effects));
  }
  // The shadows row (read at start) after the string's keys (later wins in the map below).
  if (const std::string rows = Ue3RowSettings(); !rows.empty()) {
    REXLOG_INFO("[bao ue3] port menu shadows row: {}", rows);
    wanted = Trim(wanted).empty() ? rows : wanted + ";" + rows;
  }
  if (Trim(wanted).empty() || game_root.empty()) {  // said either way, so every log shows which settings ran
    REXLOG_INFO("[bao ue3] bao_ue3_system_settings {}: the game's own [SystemSettings]",
                game_root.empty() ? "set, but no game folder" : "empty");
    return;
  }

  // "Key=Value;Key=Value" (values may hold commas: TEXTUREGROUP_World=(MinLODSize=...,...)).
  std::map<std::string, std::pair<std::string, std::string>> settings;  // lower-case key -> (key, value)
  size_t start = 0;
  while (start <= wanted.size()) {
    const size_t end = std::min(wanted.find(';', start), wanted.size());
    const std::string item = Trim(wanted.substr(start, end - start));
    const size_t eq = item.find('=');
    if (eq != std::string::npos && eq > 0) {
      const std::string key = Trim(item.substr(0, eq));
      settings[Lower(key)] = {key, Trim(item.substr(eq + 1))};
    } else if (!item.empty()) {
      REXLOG_WARN("[bao ue3] bao_ue3_system_settings: \"{}\" is not Key=Value; left out", item);
    }
    start = end + 1;
  }
  if (settings.empty()) return;

  const auto source = game_root / "BmGame" / "CookedXenon" / "Coalesced_INT.bin";
  std::vector<uint8_t> bytes;
  if (!ReadAll(source, bytes)) {
    REXLOG_WARN("[bao ue3] {} not readable: the game's own settings", rex::path_to_utf8(source));
    return;
  }

  // The copy is made again only when the settings or the source's size change.
  const auto folder = rex::filesystem::GetExecutableFolder() / "cache";
  const auto copy = folder / "Coalesced_INT.bin";
  const auto stamp = folder / "Coalesced_INT.settings.txt";
  const std::string stamp_text = std::to_string(bytes.size()) + "\n" + wanted + "\n";
  {
    std::vector<uint8_t> old;
    std::error_code ec;
    if (ReadAll(stamp, old) && std::string(old.begin(), old.end()) == stamp_text &&
        std::filesystem::is_regular_file(copy, ec)) {
      rex::filesystem::SetHostFileOverride("/bmgame/cookedxenon/coalesced_int.bin", copy);
      REXLOG_INFO("[bao ue3] {} setting(s) from bao_ue3_system_settings: the copy made before is served", settings.size());
      return;
    }
  }

  Reader r(bytes);
  std::vector<IniFile> files;
  int32_t file_count;
  bool ok = r.I32(file_count) && file_count >= 0 && file_count < 4096;
  for (int32_t f = 0; ok && f < file_count; ++f) {
    IniFile ini;
    int32_t section_count;
    ok = r.Str(ini.name) && r.I32(section_count) && section_count >= 0 && section_count < 65536;
    for (int32_t s = 0; ok && s < section_count; ++s) {
      Section sec;
      int32_t pair_count;
      ok = r.Str(sec.name) && r.I32(pair_count) && pair_count >= 0 && pair_count < (1 << 20);
      for (int32_t k = 0; ok && k < pair_count; ++k) {
        std::pair<FStr, FStr> kv;
        ok = r.Str(kv.first) && r.Str(kv.second);
        if (ok) sec.pairs.push_back(std::move(kv));
      }
      if (ok) ini.sections.push_back(std::move(sec));
    }
    if (ok) files.push_back(std::move(ini));
  }
  if (!ok || !r.AtEnd()) {
    REXLOG_WARN("[bao ue3] {}: not the expected layout; the game's own settings", rex::path_to_utf8(source));
    return;
  }

  std::map<std::string, int> changed;
  for (IniFile& ini : files) {
    if (Lower(Narrow(ini.name.text)).find("bmengine.ini") == std::string::npos) continue;
    for (Section& sec : ini.sections) {
      if (Narrow(sec.name.text) != "SystemSettings") continue;
      for (auto& [key, value] : sec.pairs) {
        const auto it = settings.find(Lower(Narrow(key.text)));
        if (it == settings.end()) continue;
        REXLOG_INFO("[bao ue3] {}: {} = {} (was {})", Narrow(ini.name.text), it->second.first, it->second.second,
                    Narrow(value.text));
        value.text = Widen(it->second.second);
        value.wide = true;
        ++changed[it->first];
      }
    }
  }
  for (const auto& [lower, kv] : settings)
    if (!changed.count(lower))
      REXLOG_WARN("[bao ue3] {} is not a key of [SystemSettings]: left out", kv.first);
  if (changed.empty()) return;

  std::vector<uint8_t> out;
  out.reserve(bytes.size() + 4096);
  PutI32(out, int32_t(files.size()));
  for (const IniFile& ini : files) {
    PutStr(out, ini.name);
    PutI32(out, int32_t(ini.sections.size()));
    for (const Section& sec : ini.sections) {
      PutStr(out, sec.name);
      PutI32(out, int32_t(sec.pairs.size()));
      for (const auto& [k, v] : sec.pairs) {
        PutStr(out, k);
        PutStr(out, v);
      }
    }
  }
  std::error_code ec;
  std::filesystem::create_directories(folder, ec);
  {
    std::ofstream f(copy, std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(out.data()), std::streamsize(out.size()));
    if (!f) {
      REXLOG_WARN("[bao ue3] could not write {}: the game's own settings", rex::path_to_utf8(copy));
      return;
    }
  }
  {
    std::ofstream f(stamp, std::ios::binary | std::ios::trunc);
    f << stamp_text;
  }
  rex::filesystem::SetHostFileOverride("/bmgame/cookedxenon/coalesced_int.bin", copy);
  REXLOG_INFO("[bao ue3] {} setting(s) changed; {} ({} bytes) served for Coalesced_INT.bin", changed.size(),
              rex::path_to_utf8(copy), out.size());
}

}  // namespace bao
