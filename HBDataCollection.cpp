#include <mq/Plugin.h>
#include <eqlib/graphics/CameraInterface.h>
#include "HBDataCollection.h"
#include <algorithm>

using namespace eqlib;

//----------------------------------------------------------------------------
// Classification
//----------------------------------------------------------------------------

UnitType HBDataCollection::ClassifySpawn(PlayerClient* pSpawn, bool isGroupMember)
{
    if (pSpawn->Mercenary)
        return UnitType::Mercenary;
    if (pSpawn->MasterID != 0)
        return UnitType::Pet;
    if (pSpawn->Type == SPAWN_PLAYER)
        return isGroupMember ? UnitType::Group : UnitType::Player;
    if (pSpawn->Type == SPAWN_NPC)
        return (pSpawn->Lastname[0] != '\0') ? UnitType::NamedNPC : UnitType::NPC;
    return UnitType::NPC;
}

//----------------------------------------------------------------------------
// Buff helpers
//----------------------------------------------------------------------------

static bool TryAddBuff(BarEntry& entry, int maxIcons, const std::unordered_set<int>& buffBlacklist,
    int spellId, int timerMs, float totalSec, CTextureAnimation* pIcon)
{
    if (entry.buffCount >= maxIcons || entry.buffCount >= MAX_BUFF_DISPLAY)
        return false;
    if (spellId <= 0)
        return true;
    if (buffBlacklist.count(spellId))
        return true;

    EQ_Spell* pSpell = GetSpellByID(spellId);
    if (!pSpell)
        return true;

    BuffIconInfo& info = entry.buffs[entry.buffCount++];
    info.spellId = spellId;
    info.spellIcon = pSpell->SpellIcon;
    info.isBeneficial = (pSpell->SpellType != 0);
    info.pIcon = pIcon;
    info.remainSec = (timerMs > 0) ? (timerMs / 1000.0f) : -1.0f;
    info.totalSec = totalSec;
    strncpy_s(info.spellName, pSpell->Name, _TRUNCATE);
    return true;
}

//----------------------------------------------------------------------------
// Buff population
//----------------------------------------------------------------------------

static void LogBuff(int spellId, const char* name, int icon, bool beneficial, float duration,
    std::unordered_set<int>& loggedSpells)
{
    if (loggedSpells.count(spellId))
        return;
    loggedSpells.insert(spellId);

    char path[MAX_PATH];
    snprintf(path, sizeof(path), "%s\\MQ2HealthBars_BuffLog.txt", gPathConfig);

    FILE* f = nullptr;
    fopen_s(&f, path, "a");
    if (f)
    {
        time_t now = time(nullptr);
        struct tm t;
        localtime_s(&t, &now);
        fprintf(f, "[%04d-%02d-%02d %02d:%02d:%02d] ID=%d Name=\"%s\" Icon=%d Beneficial=%d Duration=%.0fs\n",
            t.tm_year + 1900, t.tm_mon + 1, t.tm_mday,
            t.tm_hour, t.tm_min, t.tm_sec,
            spellId, name, icon, beneficial ? 1 : 0, duration);
        fclose(f);
    }
}

void HBDataCollection::PopulateBuffs(BarEntry& entry, const HealthBarConfig& config,
    const std::unordered_set<int>& buffBlacklist,
    const std::unordered_map<std::string, RemoteCharData>& remoteData,
    const std::unordered_set<int>& profileWhitelist,
    const std::unordered_set<int>& profileBanlist,
    std::unordered_set<int>* loggedSpells)
{
    entry.buffCount = 0;
    if (!entry.pSpawn)
        return;

    const UnitProfile& prof = config.GetProfile(entry.unitType);
    if (!prof.ShowBuffs)
        return;

    int maxIcons = prof.MaxBuffIcons;

    // Target: read from target window
    if (entry.isTarget && pTargetWnd)
    {
        int maxBuffs = pTargetWnd->GetMaxBuffs();
        for (int i = 0; i < maxBuffs; i++)
        {
            if (!TryAddBuff(entry, maxIcons, buffBlacklist,
                pTargetWnd->GetBuff(i),
                pTargetWnd->GetBuffTimer(i),
                -1.0f,
                pTargetWnd->GetBuffIcon(i)))
                break;
        }
    }
    // Self: read from own buff/song windows
    else if (entry.pSpawn == pLocalPlayer)
    {
        auto addFromWindow = [&](CBuffWindow* wnd) {
            if (!wnd) return;
            int maxBuffs = wnd->GetMaxBuffs();
            for (int i = 0; i < maxBuffs; i++)
            {
                int spellId = wnd->GetBuff(i);
                int timerMs = wnd->GetBuffTimer(i);
                float totalSec = -1.0f;
                if (timerMs > 0)
                {
                    auto optBuff = GetCachedBuffAtSlot(entry.pSpawn, i);
                    if (optBuff.has_value() && optBuff->duration > 0)
                        totalSec = optBuff->duration * 6.0f;
                }
                if (!TryAddBuff(entry, maxIcons, buffBlacklist, spellId, timerMs, totalSec,
                    wnd->GetBuffIcon(i)))
                    break;
            }
        };
        addFromWindow(pBuffWnd.get());
        addFromWindow(pSongWnd.get());
    }
    // Group/xtargets: try remote actor data first
    else if (config.global.actors.enabled && config.global.actors.shareBuffs && entry.pSpawn)
    {
        std::string key(entry.pSpawn->Name);
        std::transform(key.begin(), key.end(), key.begin(), ::tolower);

        auto it = remoteData.find(key);
        bool usedRemote = false;
        if (it != remoteData.end())
        {
            ULONGLONG age = MQGetTickCount64() - it->second.buffUpdateTime;
            if (age < (ULONGLONG)config.global.actors.stalenessMs)
            {
                float ageSec = age / 1000.0f;
                for (int i = 0; i < it->second.buffCount && entry.buffCount < maxIcons; i++)
                {
                    const RemoteBuffInfo& rb = it->second.buffs[i];
                    if (buffBlacklist.count(rb.spellId))
                        continue;
                    if (entry.buffCount >= MAX_BUFF_DISPLAY)
                        break;

                    BuffIconInfo& info = entry.buffs[entry.buffCount++];
                    info.spellId = rb.spellId;
                    info.spellIcon = rb.spellIcon;
                    info.isBeneficial = rb.isBeneficial;
                    info.remainSec = (rb.remainSec > 0) ? (rb.remainSec - ageSec) : rb.remainSec;
                    info.totalSec = rb.totalSec;
                    info.pIcon = nullptr;
                    strncpy_s(info.spellName, rb.spellName, _TRUNCATE);
                }
                usedRemote = true;
            }
        }

        if (!usedRemote)
        {
            // Fallback: cached buff system
            for (int slot = 0; slot < 97; slot++)
            {
                auto optBuff = GetCachedBuffAtSlot(entry.pSpawn, slot);
                if (!optBuff.has_value())
                    continue;

                const CachedBuff& cb = optBuff.value();
                float totalSec = (cb.duration > 0) ? (cb.duration * 6.0f) : -1.0f;
                int timerMs = 0;
                DWORD remainMs = cb.Duration();
                if (cb.duration > 0 && remainMs > 0)
                    timerMs = (int)remainMs;

                if (!TryAddBuff(entry, maxIcons, buffBlacklist, cb.spellId, timerMs, totalSec, nullptr))
                    break;
            }
        }
    }
    else
    {
        // Fallback: cached buff system
        for (int slot = 0; slot < 97; slot++)
        {
            auto optBuff = GetCachedBuffAtSlot(entry.pSpawn, slot);
            if (!optBuff.has_value())
                continue;

            const CachedBuff& cb = optBuff.value();
            float totalSec = (cb.duration > 0) ? (cb.duration * 6.0f) : -1.0f;
            int timerMs = 0;
            DWORD remainMs = cb.Duration();
            if (cb.duration > 0 && remainMs > 0)
                timerMs = (int)remainMs;

            if (!TryAddBuff(entry, maxIcons, buffBlacklist, cb.spellId, timerMs, totalSec, nullptr))
                break;
        }
    }

    // Buff logging (before filtering, so we log all seen buffs)
    if (prof.BuffLogEnabled && loggedSpells)
    {
        for (int i = 0; i < entry.buffCount; i++)
        {
            const BuffIconInfo& bi = entry.buffs[i];
            LogBuff(bi.spellId, bi.spellName, bi.spellIcon, bi.isBeneficial, bi.totalSec, *loggedSpells);
        }
    }

    // Apply per-profile filtering
    int filterMode = prof.buffFilter.mode;

    if (filterMode == 1) // WhitelistOnly
    {
        int writeIdx = 0;
        for (int i = 0; i < entry.buffCount; i++)
        {
            if (profileWhitelist.count(entry.buffs[i].spellId))
                entry.buffs[writeIdx++] = entry.buffs[i];
        }
        entry.buffCount = writeIdx;
    }
    else if (filterMode == 2) // BanList
    {
        int writeIdx = 0;
        for (int i = 0; i < entry.buffCount; i++)
        {
            if (!profileBanlist.count(entry.buffs[i].spellId))
                entry.buffs[writeIdx++] = entry.buffs[i];
        }
        entry.buffCount = writeIdx;
    }
    else if (filterMode == 3) // MineOnly - context-aware: on NPCs keep debuffs, on friendlies keep buffs
    {
        bool isNPC = (entry.unitType == UnitType::NPC || entry.unitType == UnitType::NamedNPC);
        int writeIdx = 0;
        for (int i = 0; i < entry.buffCount; i++)
        {
            // On NPCs, "mine" means my debuffs (non-beneficial)
            // On friendlies, "mine" means my buffs (beneficial)
            bool keep = isNPC ? !entry.buffs[i].isBeneficial : entry.buffs[i].isBeneficial;
            if (keep)
                entry.buffs[writeIdx++] = entry.buffs[i];
        }
        entry.buffCount = writeIdx;
    }
    else if (filterMode == 4) // DebuffsOnly - keep only non-beneficial spells
    {
        int writeIdx = 0;
        for (int i = 0; i < entry.buffCount; i++)
        {
            if (!entry.buffs[i].isBeneficial)
                entry.buffs[writeIdx++] = entry.buffs[i];
        }
        entry.buffCount = writeIdx;
    }
}

//----------------------------------------------------------------------------
// Cast info population
//----------------------------------------------------------------------------

void HBDataCollection::PopulateCastInfo(BarEntry& entry, const HealthBarConfig& config,
    const std::unordered_map<std::string, RemoteCharData>& remoteData,
    std::unordered_map<int, CastTracker>& castTrackers)
{
    entry.castInfo.isCasting = false;
    entry.castInfo.spellId = -1;
    entry.castInfo.progress = 0.0f;
    entry.castInfo.spellName[0] = '\0';
    entry.castInfo.wasInterrupted = false;
    entry.castInfo.isUninterruptible = false;
    entry.castInfo.interruptFlashTimer = 0.0f;

    if (!entry.pSpawn)
        return;

    const UnitProfile& prof = config.GetProfile(entry.unitType);
    if (!prof.ShowCastBar)
        return;

    // Remote spawns: read cast state directly from pSpawn fields
    // Server populates ParticleVisualSpellNum via recv opcode 0xCCF6 for all spawns
    if (entry.pSpawn != pLocalPlayer)
    {
        int spellId = entry.pSpawn->ParticleVisualSpellNum;
        if (spellId > 0)
        {
            EQ_Spell* pSpell = GetSpellByID(spellId);
            if (pSpell && pSpell->CastTime > 0)
            {
                auto& tracker = castTrackers[entry.spawnID];

                // Track new or changed spell
                if (tracker.spellId != spellId)
                {
                    tracker.spellId = spellId;
                    tracker.startTime = MQGetTickCount64();
                    tracker.lastProgress = 0.0f;
                }

                ULONGLONG now = MQGetTickCount64();
                ULONGLONG elapsed = now - tracker.startTime;
                float total = (float)pSpell->CastTime;

                entry.castInfo.isCasting = true;
                entry.castInfo.spellId = spellId;
                entry.castInfo.progress = std::clamp((float)elapsed / total, 0.0f, 1.0f);
                strncpy_s(entry.castInfo.spellName, pSpell->Name, _TRUNCATE);
                tracker.lastProgress = entry.castInfo.progress;

                if (pSpell->Uninterruptable)
                    entry.castInfo.isUninterruptible = true;
            }
        }
        else
        {
            // Not casting — check for interrupt detection
            auto& tracker = castTrackers[entry.spawnID];
            if (tracker.spellId > 0 && tracker.lastProgress > 0.01f && tracker.lastProgress < 0.95f)
            {
                tracker.wasInterrupted = true;
                tracker.interruptTimer = 0.5f;
            }
            tracker.spellId = 0;
            tracker.lastProgress = 0.0f;

            if (tracker.wasInterrupted)
            {
                tracker.interruptTimer -= 0.016f;
                if (tracker.interruptTimer <= 0.0f)
                {
                    tracker.wasInterrupted = false;
                    tracker.interruptTimer = 0.0f;
                }
            }
            entry.castInfo.wasInterrupted = tracker.wasInterrupted;
            entry.castInfo.interruptFlashTimer = tracker.interruptTimer;
        }
        return;
    }

    auto& tracker = castTrackers[entry.spawnID];

    // Decay interrupt flash timer
    if (tracker.wasInterrupted)
    {
        tracker.interruptTimer -= 0.016f; // approximate frame time
        if (tracker.interruptTimer <= 0.0f)
        {
            tracker.wasInterrupted = false;
            tracker.interruptTimer = 0.0f;
        }
    }

    const LaunchSpellData& cd = entry.pSpawn->CastingData;
    bool currentlyCasting = cd.IsCasting();

    if (currentlyCasting)
    {
        EQ_Spell* pSpell = GetSpellByID(cd.SpellID);
        if (!pSpell || pSpell->CastTime <= 0)
        {
            // Copy interrupt state even if we skip this cast
            entry.castInfo.wasInterrupted = tracker.wasInterrupted;
            entry.castInfo.interruptFlashTimer = tracker.interruptTimer;
            return;
        }

        // Track new or changed spell
        if (tracker.spellId != cd.SpellID)
        {
            tracker.spellId = cd.SpellID;
            tracker.startTime = MQGetTickCount64();
            tracker.lastProgress = 0.0f;
        }

        ULONGLONG now = MQGetTickCount64();
        ULONGLONG elapsed = now - tracker.startTime;

        ItemPtr focusItem;
        int aaMod = GetCastingTimeModifier(pSpell);
        int focusMod = GetFocusCastingTimeModifier(pSpell, focusItem, false);
        int64_t adjusted = (int64_t)pSpell->CastTime + aaMod + focusMod;
        int64_t minCast = (int64_t)pSpell->CastTime / 2;
        float total = (float)std::max(minCast, adjusted);
        if (total <= 0.0f)
        {
            entry.castInfo.wasInterrupted = tracker.wasInterrupted;
            entry.castInfo.interruptFlashTimer = tracker.interruptTimer;
            return;
        }

        entry.castInfo.isCasting = true;
        entry.castInfo.spellId = cd.SpellID;
        entry.castInfo.progress = std::clamp((float)elapsed / total, 0.0f, 1.0f);
        strncpy_s(entry.castInfo.spellName, pSpell->Name, _TRUNCATE);
        tracker.lastProgress = entry.castInfo.progress;

        // Check if uninterruptible
        if (pSpell->Uninterruptable)
            entry.castInfo.isUninterruptible = true;
    }
    else if (tracker.spellId > 0 && tracker.lastProgress > 0.01f && tracker.lastProgress < 0.95f)
    {
        // Was casting, stopped, progress didn't complete -> interrupted
        tracker.wasInterrupted = true;
        tracker.interruptTimer = 0.5f;
        tracker.spellId = 0;
        tracker.lastProgress = 0.0f;
    }
    else
    {
        // Normal cast completion or no prior cast
        tracker.spellId = 0;
        tracker.lastProgress = 0.0f;
    }

    // Copy interrupt state to entry
    entry.castInfo.wasInterrupted = tracker.wasInterrupted;
    entry.castInfo.interruptFlashTimer = tracker.interruptTimer;
}

//----------------------------------------------------------------------------
// Resolve visual params from profile
//----------------------------------------------------------------------------

void HBDataCollection::ResolveBarVisuals(BarEntry& entry, const HealthBarConfig& config)
{
    const UnitProfile& prof = config.GetProfile(entry.unitType);

    // Determine fill color based on priority mode
    switch (prof.ColorPriority)
    {
    case 0: // HP Threshold (existing behavior)
        if (entry.hpPct > prof.HighThreshold)
            { entry.fillR = prof.ColorHigh[0]; entry.fillG = prof.ColorHigh[1]; entry.fillB = prof.ColorHigh[2]; }
        else if (entry.hpPct > prof.LowThreshold)
            { entry.fillR = prof.ColorMid[0]; entry.fillG = prof.ColorMid[1]; entry.fillB = prof.ColorMid[2]; }
        else
            { entry.fillR = prof.ColorLow[0]; entry.fillG = prof.ColorLow[1]; entry.fillB = prof.ColorLow[2]; }
        break;

    case 1: // Reaction (friendly/neutral/hostile)
    {
        const float* c;
        if (entry.unitType == UnitType::Player || entry.unitType == UnitType::Group ||
            entry.unitType == UnitType::Mercenary || entry.unitType == UnitType::Pet)
            c = config.global.ReactionFriendlyColor;
        else if (entry.unitType == UnitType::NamedNPC)
            c = config.global.ReactionHostileColor;
        else
            c = config.global.ReactionNeutralColor;
        entry.fillR = c[0]; entry.fillG = c[1]; entry.fillB = c[2];
        break;
    }

    case 2: // Class Color
    {
        float cr = 0.78f, cg = 0.78f, cb = 0.78f;
        switch (entry.classId)
        {
        case 1:  cr = 0.71f; cg = 0.51f; cb = 0.31f; break; // WAR
        case 2:  cr = 0.94f; cg = 0.94f; cb = 0.94f; break; // CLR
        case 3:  cr = 0.39f; cg = 0.78f; cb = 0.39f; break; // PAL
        case 4:  cr = 0.47f; cg = 0.47f; cb = 0.78f; break; // RNG
        case 5:  cr = 0.78f; cg = 0.24f; cb = 0.24f; break; // SHD
        case 6:  cr = 0.39f; cg = 0.78f; cb = 0.78f; break; // DRU
        case 7:  cr = 0.78f; cg = 0.78f; cb = 0.39f; break; // MNK
        case 8:  cr = 1.00f; cg = 0.55f; cb = 0.00f; break; // BRD
        case 9:  cr = 0.71f; cg = 0.31f; cb = 0.71f; break; // ROG
        case 10: cr = 0.63f; cg = 0.63f; cb = 0.86f; break; // SHM
        case 11: cr = 0.78f; cg = 0.20f; cb = 0.20f; break; // NEC
        case 12: cr = 0.51f; cg = 0.51f; cb = 1.00f; break; // WIZ
        case 13: cr = 0.86f; cg = 0.55f; cb = 0.86f; break; // MAG
        case 14: cr = 0.78f; cg = 0.71f; cb = 0.39f; break; // ENC
        case 15: cr = 0.86f; cg = 0.86f; cb = 0.71f; break; // BST
        case 16: cr = 0.78f; cg = 0.39f; cb = 0.20f; break; // BER
        }
        entry.fillR = cr; entry.fillG = cg; entry.fillB = cb;
        break;
    }

    case 3: // Custom solid color
        entry.fillR = prof.ColorCustom[0]; entry.fillG = prof.ColorCustom[1]; entry.fillB = prof.ColorCustom[2];
        break;

    default: // fallback to HP threshold
        if (entry.hpPct > prof.HighThreshold)
            { entry.fillR = prof.ColorHigh[0]; entry.fillG = prof.ColorHigh[1]; entry.fillB = prof.ColorHigh[2]; }
        else if (entry.hpPct > prof.LowThreshold)
            { entry.fillR = prof.ColorMid[0]; entry.fillG = prof.ColorMid[1]; entry.fillB = prof.ColorMid[2]; }
        else
            { entry.fillR = prof.ColorLow[0]; entry.fillG = prof.ColorLow[1]; entry.fillB = prof.ColorLow[2]; }
        break;
    }

    entry.showHealthBar = prof.ShowHealthBar;
    entry.bgR = prof.ColorBg[0]; entry.bgG = prof.ColorBg[1]; entry.bgB = prof.ColorBg[2];
    entry.borderR = prof.ColorBorder[0]; entry.borderG = prof.ColorBorder[1]; entry.borderB = prof.ColorBorder[2];
    entry.fillOpacity = prof.Opacity;
    entry.bgOpacity = prof.BgOpacity;
    entry.borderSize = prof.BorderSize;

    entry.useGradient = prof.UseGradientFill;
    entry.gradientR0 = prof.ColorLow[0]; entry.gradientG0 = prof.ColorLow[1]; entry.gradientB0 = prof.ColorLow[2];
    entry.gradientR1 = prof.ColorHigh[0]; entry.gradientG1 = prof.ColorHigh[1]; entry.gradientB1 = prof.ColorHigh[2];
}

//----------------------------------------------------------------------------
// MakeBarEntry - from widget rect
//----------------------------------------------------------------------------

bool HBDataCollection::MakeBarEntry(PlayerClient* pSpawn, BarEntry& out, UnitType unitType,
    const HealthBarConfig& config,
    const std::unordered_set<int>& suppressedSpawnIDs,
    std::unordered_map<int, CachedNameDims>& cachedNameDims,
    std::unordered_set<PlayerClient*>& renderedBarSpawns)
{
    CActorInterface* pActor = pSpawn ? pSpawn->GetActor() : nullptr;
    if (!pActor)
        return false;

    uintptr_t wp = *(uintptr_t*)((uintptr_t)pActor + 0x2F0);
    if (!wp)
        return false;

    int left   = *(int*)(wp + 0x1C);
    int top    = *(int*)(wp + 0x20);
    int right  = *(int*)(wp + 0x24);
    int bottom = *(int*)(wp + 0x28);

    if (right <= left || bottom <= top)
        return false;   // no valid rect — let MakeBarEntryFromProjection handle it

    // Staleness check: project the wrapper's own world position to screen.
    // If it's behind camera, off-viewport, or diverges from the stored rect
    // center, the nameplate isn't being rendered and the rect is stale.
    if (pDisplay && pDisplay->pCamera)
    {
        float wx = *(float*)(wp + 0x98);
        float wy = *(float*)(wp + 0x9C);
        float wz = *(float*)(wp + 0xA0);
        CVector3 wPos = { wx, wy, wz };

        float projX = 0, projY = 0;
        if (!pDisplay->pCamera->ProjectWorldCoordinatesToScreen(wPos, projX, projY))
            return false;   // behind camera — rect is stale

        float scrW = (float)pDisplay->pCamera->GetRenderBufferWidth();
        float scrH = (float)pDisplay->pCamera->GetRenderBufferHeight();
        if (projX < -50.0f || projX > scrW + 50.0f || projY < -50.0f || projY > scrH + 50.0f)
            return false;

        float rectCX = (float)(left + right) * 0.5f;
        float nameWidth = (float)(right - left);
        if (fabsf(projX - rectCX) > nameWidth)
            return false;   // projected pos diverged from rect — stale
    }

    bool isSuppressed = suppressedSpawnIDs.count(pSpawn->SpawnID) > 0;

    float nameW = (float)(right - left);
    float nameH = (float)(bottom - top);
    float centerX = (float)(left + right) * 0.5f;
    float centerY = (float)(top + bottom) * 0.5f;

    if (!isSuppressed)
        cachedNameDims[pSpawn->SpawnID] = { nameW, nameH };

    if (isSuppressed && pDisplay && pDisplay->pCamera)
    {
        CVector3 camPos;
        pDisplay->pCamera->GetPosition(&camPos);
        float ddx = pSpawn->Y - camPos.X;
        float ddy = pSpawn->X - camPos.Y;
        float ddz = pSpawn->Z - camPos.Z;
        float dist = sqrtf(ddx * ddx + ddy * ddy + ddz * ddz);
        if (dist < 1.0f) dist = 1.0f;
        float scaleFactor = 150.0f / dist;
        nameW = std::clamp(100.0f * scaleFactor, 40.0f, 400.0f);
        nameH = std::clamp(15.0f * scaleFactor, 6.0f, 50.0f);
    }
    else if (isSuppressed)
    {
        auto it = cachedNameDims.find(pSpawn->SpawnID);
        if (it != cachedNameDims.end())
        {
            nameW = it->second.width;
            nameH = it->second.height;
        }
    }

    bool hasSubtitle = (pSpawn->Type == SPAWN_NPC && pSpawn->Lastname[0] != '\0');

    const UnitProfile& prof = config.GetProfile(unitType);

    // Check if local player is in combat
    bool inCombat = prof.EnableCombatMode && pLocalPC && pLocalPC->InCombat;

    float widthScale  = inCombat ? prof.CombatCharWidthScale : prof.CharWidthScale;
    float heightScale = inCombat ? prof.CombatBarHeightScale : prof.BarHeightScale;
    int fixedW = inCombat ? prof.CombatBarWidth  : prof.BarWidth;
    int fixedH = inCombat ? prof.CombatBarHeight : prof.BarHeight;

    // Compute effective MinBarWidth, optionally scaled by camera distance
    float effectiveMinW = (float)prof.MinBarWidth;
    if (prof.ScaleMinWidthWithZoom && prof.AutoWidth && pDisplay && pDisplay->pCamera)
    {
        CVector3 camPos;
        pDisplay->pCamera->GetPosition(&camPos);
        float ddx = pSpawn->Y - camPos.X;
        float ddy = pSpawn->X - camPos.Y;
        float ddz = pSpawn->Z - camPos.Z;
        float dist = sqrtf(ddx * ddx + ddy * ddy + ddz * ddz);
        if (dist < 1.0f) dist = 1.0f;
        constexpr float refDist = 75.0f; // ~max zoom world-space distance (EQ zoom cap is 53 units)
        if (dist < refDist)
            effectiveMinW *= sqrtf(refDist / dist);
        effectiveMinW = std::min(effectiveMinW, (float)prof.MaxBarWidth);
    }

    float barW, barH;
    if (prof.AutoWidth)
    {
        barW = nameW * widthScale;
        barH = nameH * heightScale;
        if (hasSubtitle) barH *= 2.0f;
        barW = std::clamp(barW, effectiveMinW, (float)prof.MaxBarWidth);
        barH = std::max(barH, (float)prof.MinBarHeight);
    }
    else
    {
        barW = (float)fixedW;
        barH = (float)fixedH;
    }

    float halfNameH = nameH * 0.5f;
    float anchorY;
    switch (config.global.AnchorMode)
    {
    case 0:  anchorY = centerY - halfNameH;              break;
    case 1:  anchorY = centerY;                          break;
    case 2:  anchorY = centerY + halfNameH;              break;
    default: anchorY = centerY + halfNameH + nameH;      break;
    }
    float subtitleOffset = hasSubtitle ? -nameH : 0.0f;
    float barCenterY = anchorY + subtitleOffset + config.global.VerticalOffset + barH * 0.5f;

    if (pDisplay && pDisplay->pCamera)
    {
        float scrW = (float)pDisplay->pCamera->GetRenderBufferWidth();
        float scrH = (float)pDisplay->pCamera->GetRenderBufferHeight();
        if (barCenterY < 0 || barCenterY > scrH || centerX < 0 || centerX > scrW)
            return false;
    }

    float hpPct = 0.0f;
    if (pSpawn->HPMax > 0)
        hpPct = std::clamp((float)pSpawn->HPCurrent / (float)pSpawn->HPMax, 0.0f, 1.0f);

    memset(&out, 0, sizeof(out));
    out.screenX = centerX;
    out.screenY = barCenterY;
    out.screenWidth = barW;
    out.screenHeight = barH;
    out.hpPct = hpPct;
    out.isTarget = false;
    out.unitType = unitType;
    out.spawnID = pSpawn->SpawnID;
    out.level = pSpawn->Level;
    out.classId = pSpawn->mActorClient.Class;
    out.raceId = pSpawn->mActorClient.Race;
    strncpy_s(out.className, pSpawn->GetClassThreeLetterCode(), _TRUNCATE);
    strncpy_s(out.surname, pSpawn->Lastname, _TRUNCATE);
    strncpy_s(out.title, pSpawn->Title, _TRUNCATE);
    if (pGuild && pSpawn->GuildID != 0 && pSpawn->GuildID != -1)
    {
        const char* gn = pGuild->GetGuildName(pSpawn->GuildID);
        if (gn) strncpy_s(out.guildName, gn, _TRUNCATE);
    }
    out.pSpawn = pSpawn;
    strncpy_s(out.displayName, pSpawn->DisplayedName, _TRUNCATE);
    out.isMezzed = (pSpawn->PlayerState & 0x20) != 0;
    out.ccStateChanged = false;
    renderedBarSpawns.insert(pSpawn);
    return true;
}

//----------------------------------------------------------------------------
// MakeBarEntryFromProjection - world projection fallback
//----------------------------------------------------------------------------

bool HBDataCollection::MakeBarEntryFromProjection(PlayerClient* pSpawn, BarEntry& out, UnitType unitType,
    const HealthBarConfig& config,
    std::unordered_set<PlayerClient*>& renderedBarSpawns)
{
    if (!pSpawn || !pDisplay || !pDisplay->pCamera)
        return false;

    CVector3 worldPos;
    worldPos.X = pSpawn->Y;
    worldPos.Y = pSpawn->X;
    worldPos.Z = pSpawn->Z + pSpawn->AvatarHeight;

    float screenW = (float)pDisplay->pCamera->GetRenderBufferWidth();
    float screenH = (float)pDisplay->pCamera->GetRenderBufferHeight();

    CVector3 camPos;
    pDisplay->pCamera->GetPosition(&camPos);

    float screenX = 0, screenY = 0;
    bool onScreen = pDisplay->pCamera->ProjectWorldCoordinatesToScreen(worldPos, screenX, screenY);

    float cx = screenW * 0.5f;
    float cy = screenH * 0.5f;
    float margin = 40.0f;

    if (!onScreen)
    {
        float tdx = worldPos.X - camPos.X;
        float tdy = worldPos.Y - camPos.Y;
        float targetAngle = atan2f(tdy, tdx);
        float camAngle = pDisplay->pCamera->GetHeading() * (6.28318530f / 512.0f);
        float relAngle = targetAngle - camAngle;
        while (relAngle >  3.14159265f) relAngle -= 6.28318530f;
        while (relAngle < -3.14159265f) relAngle += 6.28318530f;
        screenX = cx - sinf(relAngle) * screenW * 2.0f;
        screenY = cy - cosf(relAngle) * screenH * 2.0f;
    }

    float dx = screenX - cx;
    float dy = screenY - cy;
    float halfW = cx - margin;
    float halfH = cy - margin;

    if (fabsf(dx) > halfW || fabsf(dy) > halfH)
    {
        float scaleX = (fabsf(dx) > 0.001f) ? halfW / fabsf(dx) : 1e6f;
        float scaleY = (fabsf(dy) > 0.001f) ? halfH / fabsf(dy) : 1e6f;
        float scale  = std::min({ scaleX, scaleY, 1.0f });
        screenX = cx + dx * scale;
        screenY = cy + dy * scale;
    }

    const UnitProfile& prof = config.GetProfile(unitType);

    float ddx = worldPos.X - camPos.X;
    float ddy = worldPos.Y - camPos.Y;
    float ddz = worldPos.Z - camPos.Z;
    float dist = sqrtf(ddx * ddx + ddy * ddy + ddz * ddz);
    if (dist < 1.0f) dist = 1.0f;

    bool inCombat = prof.EnableCombatMode && pLocalPC && pLocalPC->InCombat;
    float widthScale  = inCombat ? prof.CombatCharWidthScale : prof.CharWidthScale;
    float heightScale = inCombat ? prof.CombatBarHeightScale : prof.BarHeightScale;

    float scaleFactor = 150.0f / dist;
    float barW = 100.0f * scaleFactor * widthScale;
    float barH = 15.0f * scaleFactor * heightScale;

    float effectiveMinW = (float)prof.MinBarWidth;
    if (prof.ScaleMinWidthWithZoom && dist < 75.0f)
    {
        effectiveMinW *= sqrtf(75.0f / dist);
        effectiveMinW = std::min(effectiveMinW, (float)prof.MaxBarWidth);
    }

    barW = std::clamp(barW, effectiveMinW, (float)prof.MaxBarWidth);
    barH = std::clamp(barH, (float)prof.MinBarHeight, 50.0f);

    float hpPct = 0.0f;
    if (pSpawn->HPMax > 0)
        hpPct = std::clamp((float)pSpawn->HPCurrent / (float)pSpawn->HPMax, 0.0f, 1.0f);

    memset(&out, 0, sizeof(out));
    out.screenX = screenX;
    out.screenY = screenY;
    out.screenWidth = barW;
    out.screenHeight = barH;
    out.hpPct = hpPct;
    out.isTarget = false;
    out.unitType = unitType;
    out.spawnID = pSpawn->SpawnID;
    out.level = pSpawn->Level;
    out.classId = pSpawn->mActorClient.Class;
    out.raceId = pSpawn->mActorClient.Race;
    strncpy_s(out.className, pSpawn->GetClassThreeLetterCode(), _TRUNCATE);
    strncpy_s(out.surname, pSpawn->Lastname, _TRUNCATE);
    strncpy_s(out.title, pSpawn->Title, _TRUNCATE);
    if (pGuild && pSpawn->GuildID != 0 && pSpawn->GuildID != -1)
    {
        const char* gn = pGuild->GetGuildName(pSpawn->GuildID);
        if (gn) strncpy_s(out.guildName, gn, _TRUNCATE);
    }
    out.pSpawn = pSpawn;
    strncpy_s(out.displayName, pSpawn->DisplayedName, _TRUNCATE);
    out.isMezzed = (pSpawn->PlayerState & 0x20) != 0;
    out.ccStateChanged = false;
    renderedBarSpawns.insert(pSpawn);
    return true;
}

//----------------------------------------------------------------------------
// Finalize entry
//----------------------------------------------------------------------------

void HBDataCollection::FinalizeEntry(BarEntry& entry, const HealthBarConfig& config,
    const std::unordered_set<int>& buffBlacklist,
    const std::unordered_map<std::string, RemoteCharData>& remoteData,
    std::unordered_map<int, CastTracker>& castTrackers,
    std::unordered_map<int, float>& hpLerpState, float deltaTime,
    const std::unordered_set<int>& profileWhitelist,
    const std::unordered_set<int>& profileBanlist,
    std::unordered_set<int>* loggedSpells)
{
    ResolveBarVisuals(entry, config);
    PopulateBuffs(entry, config, buffBlacklist, remoteData, profileWhitelist, profileBanlist, loggedSpells);
    PopulateCastInfo(entry, config, remoteData, castTrackers);

    // HP lerp animation
    const UnitProfile& lerpProf = config.GetProfile(entry.unitType);
    if (lerpProf.EnableHpLerp && entry.spawnID > 0)
    {
        auto it = hpLerpState.find(entry.spawnID);
        if (it == hpLerpState.end())
        {
            hpLerpState[entry.spawnID] = entry.hpPct;
            entry.displayHpPct = entry.hpPct;
        }
        else
        {
            float current = it->second;
            float target = entry.hpPct;
            if (fabsf(current - target) < 0.001f)
            {
                current = target;
            }
            else
            {
                float speed = lerpProf.HpLerpSpeed * deltaTime;
                if (current > target)
                    current = std::max(target, current - speed);
                else
                    current = std::min(target, current + speed);
            }
            it->second = current;
            entry.displayHpPct = current;
        }
    }
    else
    {
        entry.displayHpPct = entry.hpPct;
    }
}

//----------------------------------------------------------------------------
// Stacking / declutter — push overlapping plates apart vertically
//----------------------------------------------------------------------------

void HBDataCollection::ResolveStacking(std::vector<BarEntry>& bars, float padding,
    std::unordered_map<int, float>& stackOffsets, float deltaTime, float lerpSpeed)
{
    if (bars.size() < 2)
        return;

    // Sort by screen Y (topmost first)
    std::sort(bars.begin(), bars.end(), [](const BarEntry& a, const BarEntry& b) {
        return a.screenY < b.screenY;
    });

    // Compute target offsets: how much each bar needs to be pushed from its raw position
    std::unordered_map<int, float> targetOffsets;
    for (auto& bar : bars)
        targetOffsets[bar.spawnID] = 0.0f;

    // Multiple passes to resolve cascading overlaps on the target positions
    // Work on copies of Y so we can compute cumulative target offsets
    std::vector<float> workY(bars.size());
    for (size_t i = 0; i < bars.size(); i++)
        workY[i] = bars[i].screenY;

    for (int pass = 0; pass < 3; pass++)
    {
        bool anyMoved = false;
        for (size_t i = 0; i < bars.size(); i++)
        {
            for (size_t j = i + 1; j < bars.size(); j++)
            {
                auto& a = bars[i];
                auto& b = bars[j];

                // Check horizontal overlap
                float aLeft  = a.screenX - a.screenWidth * 0.5f;
                float aRight = a.screenX + a.screenWidth * 0.5f;
                float bLeft  = b.screenX - b.screenWidth * 0.5f;
                float bRight = b.screenX + b.screenWidth * 0.5f;
                if (aRight < bLeft || bRight < aLeft)
                    continue;

                // Check vertical overlap using work positions
                float aBottom = workY[i] + a.screenHeight * 0.5f + padding;
                float bTop    = workY[j] - b.screenHeight * 0.5f - padding;
                if (aBottom <= bTop)
                    continue;

                // Push b downward in the work array
                float push = aBottom - bTop;
                workY[j] += push;
                targetOffsets[b.spawnID] += push;
                anyMoved = true;
            }
        }
        if (!anyMoved)
            break;
    }

    // Lerp current offsets toward targets and apply
    float lerpFactor = 1.0f - expf(-lerpSpeed * deltaTime);  // exponential ease

    for (size_t i = 0; i < bars.size(); i++)
    {
        int id = bars[i].spawnID;
        float target = targetOffsets[id];
        float& current = stackOffsets[id];

        // Lerp toward target
        current += (target - current) * lerpFactor;

        // Snap if very close to avoid perpetual micro-drift
        if (fabsf(current - target) < 0.5f)
            current = target;

        bars[i].screenY += current;
    }

    // Prune stale entries from stackOffsets (spawns no longer in bars)
    std::unordered_set<int> activeIDs;
    for (const auto& bar : bars)
        activeIDs.insert(bar.spawnID);

    for (auto it = stackOffsets.begin(); it != stackOffsets.end(); )
    {
        if (activeIDs.find(it->first) == activeIDs.end())
            it = stackOffsets.erase(it);
        else
            ++it;
    }
}

//----------------------------------------------------------------------------
// Collect all bars
//----------------------------------------------------------------------------

void HBDataCollection::CollectBars(std::vector<BarEntry>& bars,
    const HealthBarConfig& config,
    const std::unordered_set<int>& suppressedSpawnIDs,
    std::unordered_map<int, CachedNameDims>& cachedNameDims,
    std::unordered_set<PlayerClient*>& renderedBarSpawns,
    const std::unordered_set<int>& buffBlacklist,
    const std::unordered_map<std::string, RemoteCharData>& remoteData,
    std::unordered_map<int, CastTracker>& castTrackers,
    std::unordered_map<int, float>& hpLerpState, float deltaTime,
    const ProfileBuffLists* profileBuffLists,
    std::unordered_set<int>* loggedSpells)
{
    bars.clear();
    renderedBarSpawns.clear();

    // Empty sets used as fallback when profileBuffLists is null
    static const std::unordered_set<int> s_emptySet;

    // Helper to get per-profile lists safely
    auto getProfileLists = [&](UnitType ut) -> std::pair<const std::unordered_set<int>&, const std::unordered_set<int>&> {
        if (profileBuffLists)
        {
            int idx = (int)ut;
            if (idx >= 0 && idx < (int)UnitType::Count)
                return { profileBuffLists[idx].whitelist, profileBuffLists[idx].banlist };
        }
        return { s_emptySet, s_emptySet };
    };

    // Build group member set
    std::unordered_set<int> groupIDs;
    if (pLocalPC && pLocalPC->Group)
    {
        for (int i = 0; i < MAX_GROUP_SIZE; i++)
        {
            CGroupMember* member = pLocalPC->Group->GetGroupMember(i);
            if (member && member->pPlayer)
                groupIDs.insert(member->pPlayer->SpawnID);
        }
    }

    auto isGroupMember = [&](PlayerClient* p) { return groupIDs.count(p->SpawnID) > 0; };

    // Local Player
    if (config.global.ShowPlayer && pLocalPlayer)
    {
        UnitType ut = ClassifySpawn(pLocalPlayer, false);
        const UnitProfile& prof = config.GetProfile(ut);
        if (prof.Enabled)
        {
            BarEntry entry;
            if (MakeBarEntry(pLocalPlayer, entry, ut, config, suppressedSpawnIDs, cachedNameDims, renderedBarSpawns))
            {
                auto [wl, bl] = getProfileLists(ut);
                FinalizeEntry(entry, config, buffBlacklist, remoteData, castTrackers, hpLerpState, deltaTime, wl, bl, loggedSpells);
                bars.push_back(entry);
            }
        }
    }

    // Current Target
    if (config.global.ShowTarget && pTarget && pTarget != pLocalPlayer)
    {
        UnitType ut = ClassifySpawn(pTarget, isGroupMember(pTarget));
        if (ut == UnitType::Player)
            ut = UnitType::Group;
        const UnitProfile& prof = config.GetProfile(ut);
        if (prof.Enabled)
        {
            BarEntry entry;
            bool ok = MakeBarEntry(pTarget, entry, ut, config, suppressedSpawnIDs, cachedNameDims, renderedBarSpawns);
            if (!ok)
                ok = MakeBarEntryFromProjection(pTarget, entry, ut, config, renderedBarSpawns);
            if (ok)
            {
                entry.isTarget = true;
                auto [wl, bl] = getProfileLists(ut);
                FinalizeEntry(entry, config, buffBlacklist, remoteData, castTrackers, hpLerpState, deltaTime, wl, bl, loggedSpells);
                bars.push_back(entry);
            }
        }
    }

    // Group Members
    if (config.global.ShowGroup && pLocalPC && pLocalPC->Group)
    {
        for (int i = 0; i < MAX_GROUP_SIZE; i++)
        {
            CGroupMember* member = pLocalPC->Group->GetGroupMember(i);
            if (!member || !member->pPlayer)
                continue;
            if (member->pPlayer == pLocalPlayer)
                continue;

            UnitType ut = ClassifySpawn(member->pPlayer, true);
            const UnitProfile& prof = config.GetProfile(ut);
            if (!prof.Enabled)
                continue;

            BarEntry entry;
            bool ok = MakeBarEntry(member->pPlayer, entry, ut, config, suppressedSpawnIDs, cachedNameDims, renderedBarSpawns);
            if (!ok)
                ok = MakeBarEntryFromProjection(member->pPlayer, entry, ut, config, renderedBarSpawns);
            if (ok)
            {
                auto [wl, bl] = getProfileLists(ut);
                FinalizeEntry(entry, config, buffBlacklist, remoteData, castTrackers, hpLerpState, deltaTime, wl, bl, loggedSpells);
                bars.push_back(entry);
            }
        }
    }

    // Extended Targets
    if (config.global.ShowXTarget && pLocalPC && pLocalPC->pExtendedTargetList)
    {
        int numSlots = pLocalPC->pExtendedTargetList->GetNumSlots();
        for (int i = 0; i < numSlots; i++)
        {
            ExtendedTargetSlot* slot = pLocalPC->pExtendedTargetList->GetSlot(i);
            if (!slot || slot->SpawnID == 0)
                continue;

            PlayerClient* p = GetSpawnByID(slot->SpawnID);
            if (!p)
                continue;
            if (config.global.ShowTarget && pTarget && p == pTarget)
                continue;

            UnitType ut = ClassifySpawn(p, isGroupMember(p));
            const UnitProfile& prof = config.GetProfile(ut);
            if (!prof.Enabled)
                continue;

            BarEntry entry;
            bool ok = MakeBarEntry(p, entry, ut, config, suppressedSpawnIDs, cachedNameDims, renderedBarSpawns);
            if (!ok)
                ok = MakeBarEntryFromProjection(p, entry, ut, config, renderedBarSpawns);
            if (ok)
            {
                auto [wl, bl] = getProfileLists(ut);
                FinalizeEntry(entry, config, buffBlacklist, remoteData, castTrackers, hpLerpState, deltaTime, wl, bl, loggedSpells);
                bars.push_back(entry);
            }
        }
    }

    // Prune stale lerp entries
    std::unordered_set<int> seenIDs;
    for (const auto& b : bars)
        seenIDs.insert(b.spawnID);
    for (auto it = hpLerpState.begin(); it != hpLerpState.end(); )
    {
        if (!seenIDs.count(it->first))
            it = hpLerpState.erase(it);
        else
            ++it;
    }
}
