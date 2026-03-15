#pragma once

#include "MQ2HealthBars.h"
#include <unordered_set>
#include <vector>

namespace eqlib { class PlayerClient; }

//----------------------------------------------------------------------------
// Nameplate color presets (extracted from EQ's SetNameSpriteTint)
//----------------------------------------------------------------------------

struct NameplatePreset
{
    const char* name;
    uint8_t r, g, b;
};

inline const NameplatePreset g_nameplatePresets[] =
{
    { "Default (EQ)",  0,    0,    0   },  // 0: not applied
    { "Teal",          0x17, 0xB8, 0xAD },  // 1: PC alive
    { "Gold",          0xE1, 0xB5, 0x11 },  // 2: pet with master
    { "Cyan",          0x40, 0xFF, 0xFF },  // 3: mercenary
    { "Blue",          0x3D, 0x6B, 0xDC },  // 4: default NPC
    { "Purple",        0x85, 0x48, 0x9C },  // 5: PVP NPC
    { "Forest Green",  0x1D, 0xA6, 0x4B },  // 6: mounted
    { "Yellow",        0xFF, 0xFF, 0x00 },  // 7: hidden/special
    { "Magenta",       0xFF, 0x00, 0xFF },  // 8: GM-created
    { "Light Red",     0xEF, 0x5D, 0x5D },  // 9: corpse A
    { "Dark Red",      0xA6, 0x14, 0x14 },  // 10: corpse B
    { "White",         0xFF, 0xFF, 0xFF },  // 11: white
    { "Custom",        0,    0,    0   },  // 12: user-defined
    { "GM Rainbow",    0,    0,    0   },  // 13: sin-wave RGB cycling (GM nameplate)
    { "Pulse",         0,    0,    0   },  // 14: pulses between color and white
};

inline constexpr int NUM_NAMEPLATE_PRESETS = sizeof(g_nameplatePresets) / sizeof(g_nameplatePresets[0]);

namespace HBNameplate
{
    void SuppressNameplates(const std::unordered_set<PlayerClient*>& renderedBarSpawns,
        std::unordered_set<int>& suppressedSpawnIDs, int mode);
    void ClearSuppression(std::unordered_set<int>& suppressedSpawnIDs, int lastMode);

    // Apply color overrides to native name sprites for spawns with health bars
    void ApplyNameplateColors(const std::vector<BarEntry>& bars, const HealthBarConfig& config);
}
