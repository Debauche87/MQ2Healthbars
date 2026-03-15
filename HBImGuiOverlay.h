#pragma once

#include "MQ2HealthBars.h"
#include <vector>
#include <unordered_map>

namespace eqlib { class CTextureAnimation; }

namespace HBImGuiOverlay
{
    void Draw(const std::vector<BarEntry>& bars, const HealthBarConfig& config,
        std::unordered_map<int, CTextureAnimation*>& iconCache);

    // Spell icon management
    void AcquireSpellIconAnim();
    void ReleaseSpellIconAnim(std::unordered_map<int, CTextureAnimation*>& iconCache);
    CTextureAnimation* GetCachedSpellIcon(int spellIcon,
        std::unordered_map<int, CTextureAnimation*>& iconCache);

    bool IsBarRenderedForSpawn(PlayerClient* pSpawn,
        const std::unordered_set<PlayerClient*>& renderedBarSpawns);
}
