#include <mq/Plugin.h>
#include "HBNameplate.h"

using namespace eqlib;

void HBNameplate::SuppressNameplates(const std::unordered_set<PlayerClient*>& renderedBarSpawns,
    std::unordered_set<int>& suppressedSpawnIDs, int mode)
{
    std::unordered_set<int> currentSuppressed;
    for (PlayerClient* p : renderedBarSpawns)
    {
        if (!p || !GetSpawnByID(p->SpawnID) || !p->GetActor())
            continue;

        switch (mode)
        {
        case 0: // SpaceText
            p->ChangeBoneStringSprite(0, " ");
            break;

        case 1: // SetVisible (bDisplayNameSprite)
            if (p->bDisplayNameSprite)
            {
                p->bDisplayNameSprite = false;
            }
            else
            {
                continue; // EQ already had it off — don't track as ours
            }
            break;

        // Mode 2 (Tint) removed — caused crashes
        }
        currentSuppressed.insert(p->SpawnID);
    }
    suppressedSpawnIDs = std::move(currentSuppressed);
}

void HBNameplate::ClearSuppression(std::unordered_set<int>& suppressedSpawnIDs, int lastMode)
{
    if (lastMode == 1) // SetVisible needs explicit restore
    {
        for (int id : suppressedSpawnIDs)
        {
            PlayerClient* p = GetSpawnByID(id);
            if (p)
                p->bDisplayNameSprite = true;
        }
    }
    // SpaceText restores naturally via BuildNameSprite
    suppressedSpawnIDs.clear();
}

void HBNameplate::ApplyNameplateColors(const std::vector<BarEntry>& bars, const HealthBarConfig& config)
{
    // Time base for animated modes
    double t = MQGetTickCount64() / 1000.0;

    for (const auto& bar : bars)
    {
        if (!bar.pSpawn || !GetSpawnByID(bar.spawnID))
            continue;

        const UnitProfile& prof = config.GetProfile(bar.unitType);
        int mode = prof.NameplateColorMode;
        if (mode <= 0 || mode >= NUM_NAMEPLATE_PRESETS)
            continue;

        // Get the bone sprite
        uintptr_t boneSprite = *(uintptr_t*)((uintptr_t)bar.pSpawn + 0x1178);
        if (!boneSprite)
            continue;

        // Resolve color
        uint8_t r, g, b;
        if (mode == 13) // GM Rainbow — sin wave RGB cycling (GM nameplate effect)
        {
            // Use spawn ID to offset phase so multiple spawns don't all sync
            double phase = t * 2.0 + bar.spawnID * 0.7;
            r = (uint8_t)(fabs(sin(phase))              * 255.0);
            g = (uint8_t)(fabs(sin(phase + 2.094))      * 255.0); // +2pi/3
            b = (uint8_t)(fabs(sin(phase + 4.189))      * 255.0); // +4pi/3
        }
        else if (mode == 14) // Pulse — breathe between custom color and white
        {
            float pulse = (float)(sin(t * 3.0) * 0.5 + 0.5); // 0..1
            float cr = prof.NameplateCustomColor[0];
            float cg = prof.NameplateCustomColor[1];
            float cb = prof.NameplateCustomColor[2];
            r = (uint8_t)((cr + (1.0f - cr) * pulse) * 255.0f);
            g = (uint8_t)((cg + (1.0f - cg) * pulse) * 255.0f);
            b = (uint8_t)((cb + (1.0f - cb) * pulse) * 255.0f);
        }
        else if (mode == 12) // Custom
        {
            r = (uint8_t)(prof.NameplateCustomColor[0] * 255.0f);
            g = (uint8_t)(prof.NameplateCustomColor[1] * 255.0f);
            b = (uint8_t)(prof.NameplateCustomColor[2] * 255.0f);
        }
        else // Static presets
        {
            r = g_nameplatePresets[mode].r;
            g = g_nameplatePresets[mode].g;
            b = g_nameplatePresets[mode].b;
        }

        // Build BGRA color (RGB struct layout: Blue, Green, Red, Alpha)
        RGB color(r, g, b, 0xFF);

        // Call SetStringSpriteTint via vtable+0x328
        auto vtable = *(uintptr_t**)boneSprite;
        using SetTintFn = void(__fastcall*)(void*, const RGB*);
        auto SetTint = (SetTintFn)(vtable[0x328 / 8]);
        SetTint((void*)boneSprite, &color);
    }
}
