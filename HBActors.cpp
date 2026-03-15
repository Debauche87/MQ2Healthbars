#include <mq/Plugin.h>
#include <eqlib/game/Actors.h>
#include "HBActors.h"
#include <algorithm>

using namespace eqlib;

static postoffice::DropboxAPI s_dropbox;
static bool                   s_registered = false;
static std::unordered_map<std::string, RemoteCharData> s_remoteData;
static ULONGLONG              s_lastSendTime = 0;
static ULONGLONG              s_lastBuffSendTime = 0;
static ULONGLONG              s_lastCleanupTime = 0;
static int                    s_lastSentBuffIds[MAX_BUFF_DISPLAY] = {};
static int                    s_lastSentBuffCount = 0;

//----------------------------------------------------------------------------
// Message handler
//----------------------------------------------------------------------------

static void ActorMessageHandler(const std::shared_ptr<postoffice::Message>& message)
{
    if (!message->Payload || message->Payload->size() < sizeof(WireHeader))
        return;

    const char* data = message->Payload->data();
    size_t dataSize = message->Payload->size();

    const WireHeader* hdr = reinterpret_cast<const WireHeader*>(data);
    if (hdr->magic != HB_WIRE_MAGIC || hdr->version != HB_WIRE_VERSION)
        return;

    if (pLocalPlayer && _stricmp(hdr->charName, pLocalPlayer->Name) == 0)
        return;

    size_t expectedSize = sizeof(WireHeader)
        + hdr->buffCount * sizeof(WireBuff)
        + ((hdr->flags & 0x02) ? sizeof(WireCast) : 0);
    if (dataSize < expectedSize)
        return;

    std::string key(hdr->charName);
    std::transform(key.begin(), key.end(), key.begin(), ::tolower);

    ULONGLONG now = MQGetTickCount64();
    RemoteCharData& remote = s_remoteData[key];

    strncpy_s(remote.charName, hdr->charName, _TRUNCATE);
    strncpy_s(remote.serverName, hdr->serverName, _TRUNCATE);
    strncpy_s(remote.zoneName, hdr->zoneName, _TRUNCATE);
    remote.hpPct = hdr->hpPct;
    remote.level = hdr->level;
    remote.classId = hdr->classId;
    remote.lastUpdateTime = now;

    if (hdr->flags & 0x01)
    {
        const WireBuff* wireBuffs = reinterpret_cast<const WireBuff*>(data + sizeof(WireHeader));
        remote.buffCount = std::min((int)hdr->buffCount, MAX_BUFF_DISPLAY);
        for (int i = 0; i < remote.buffCount; i++)
        {
            remote.buffs[i].spellId = wireBuffs[i].spellId;
            remote.buffs[i].spellIcon = wireBuffs[i].spellIcon;
            remote.buffs[i].isBeneficial = wireBuffs[i].isBeneficial != 0;
            remote.buffs[i].remainSec = wireBuffs[i].remainSec;
            remote.buffs[i].totalSec = wireBuffs[i].totalSec;
            strncpy_s(remote.buffs[i].spellName, wireBuffs[i].spellName, _TRUNCATE);
        }
        remote.buffUpdateTime = now;
    }

    if (hdr->flags & 0x02)
    {
        size_t castOffset = sizeof(WireHeader) + hdr->buffCount * sizeof(WireBuff);
        const WireCast* wireCast = reinterpret_cast<const WireCast*>(data + castOffset);
        bool wasCasting = remote.castInfo.isCasting;
        int  prevSpellId = remote.castInfo.spellId;

        remote.castInfo.isCasting = wireCast->isCasting != 0;
        remote.castInfo.spellId = wireCast->spellId;
        remote.castInfo.castTimeMs = wireCast->castTimeMs;
        strncpy_s(remote.castInfo.spellName, wireCast->spellName, _TRUNCATE);

        if (remote.castInfo.isCasting && (!wasCasting || prevSpellId != wireCast->spellId))
            remote.castInfo.castStartTime = now;
        if (!remote.castInfo.isCasting)
            remote.castInfo.castStartTime = 0;
    }
}

//----------------------------------------------------------------------------
// Helpers
//----------------------------------------------------------------------------

static void CleanupStaleRemoteData(ULONGLONG now)
{
    for (auto it = s_remoteData.begin(); it != s_remoteData.end(); )
    {
        if (now - it->second.lastUpdateTime > 30000)
            it = s_remoteData.erase(it);
        else
            ++it;
    }
}

static bool BuffsChanged()
{
    if (!pBuffWnd)
        return true;

    int ids[MAX_BUFF_DISPLAY] = {};
    int count = 0;

    auto checkWindow = [&](CBuffWindow* wnd) {
        if (!wnd) return;
        int maxBuffs = wnd->GetMaxBuffs();
        for (int i = 0; i < maxBuffs && count < MAX_BUFF_DISPLAY; i++)
        {
            int spellId = wnd->GetBuff(i);
            if (spellId > 0)
                ids[count++] = spellId;
        }
    };
    checkWindow(pBuffWnd.get());
    checkWindow(pSongWnd.get());

    if (count != s_lastSentBuffCount)
        return true;
    return memcmp(ids, s_lastSentBuffIds, sizeof(int) * count) != 0;
}

static void SnapshotBuffIds()
{
    s_lastSentBuffCount = 0;
    memset(s_lastSentBuffIds, 0, sizeof(s_lastSentBuffIds));

    auto checkWindow = [](CBuffWindow* wnd) {
        if (!wnd) return;
        int maxBuffs = wnd->GetMaxBuffs();
        for (int i = 0; i < maxBuffs && s_lastSentBuffCount < MAX_BUFF_DISPLAY; i++)
        {
            int spellId = wnd->GetBuff(i);
            if (spellId > 0)
                s_lastSentBuffIds[s_lastSentBuffCount++] = spellId;
        }
    };
    checkWindow(pBuffWnd.get());
    checkWindow(pSongWnd.get());
}

static std::string BuildBroadcastMessage(const HealthBarConfig& config, bool includeBuffs, bool includeCast)
{
    uint8_t flags = 0;
    if (includeBuffs) flags |= 0x01;
    if (includeCast)  flags |= 0x02;

    int buffCount = 0;
    WireBuff wireBuffs[MAX_BUFF_DISPLAY] = {};

    if (includeBuffs)
    {
        auto addFromWindow = [&](CBuffWindow* wnd) {
            if (!wnd) return;
            int maxBuffs = wnd->GetMaxBuffs();
            for (int i = 0; i < maxBuffs && buffCount < MAX_BUFF_DISPLAY; i++)
            {
                int spellId = wnd->GetBuff(i);
                if (spellId <= 0) continue;
                EQ_Spell* pSpell = GetSpellByID(spellId);
                if (!pSpell) continue;

                WireBuff& wb = wireBuffs[buffCount++];
                wb.spellId = spellId;
                wb.spellIcon = pSpell->SpellIcon;
                wb.isBeneficial = (pSpell->SpellType != 0) ? 1 : 0;
                int timerMs = wnd->GetBuffTimer(i);
                wb.remainSec = (timerMs > 0) ? (timerMs / 1000.0f) : -1.0f;
                wb.totalSec = -1.0f;
                if (timerMs > 0 && pLocalPlayer)
                {
                    auto optBuff = GetCachedBuffAtSlot(pLocalPlayer, i);
                    if (optBuff.has_value() && optBuff->duration > 0)
                        wb.totalSec = optBuff->duration * 6.0f;
                }
                strncpy_s(wb.spellName, pSpell->Name, _TRUNCATE);
            }
        };
        addFromWindow(pBuffWnd.get());
        addFromWindow(pSongWnd.get());
    }

    WireHeader hdr = {};
    hdr.magic = HB_WIRE_MAGIC;
    hdr.version = HB_WIRE_VERSION;
    hdr.flags = flags;
    strncpy_s(hdr.charName, pLocalPlayer->Name, _TRUNCATE);
    strncpy_s(hdr.serverName, GetServerShortName(), _TRUNCATE);
    if (pZoneInfo)
        strncpy_s(hdr.zoneName, pZoneInfo->LongName, _TRUNCATE);

    float hp = 0.0f;
    if (pLocalPlayer->HPMax > 0)
        hp = std::clamp((float)pLocalPlayer->HPCurrent / (float)pLocalPlayer->HPMax, 0.0f, 1.0f);
    hdr.hpPct = hp;
    hdr.level = pLocalPlayer->Level;
    hdr.classId = pLocalPlayer->mActorClient.Class;
    hdr.buffCount = (uint8_t)buffCount;

    size_t totalSize = sizeof(WireHeader)
        + buffCount * sizeof(WireBuff)
        + (includeCast ? sizeof(WireCast) : 0);
    std::string payload(totalSize, '\0');
    char* ptr = payload.data();

    memcpy(ptr, &hdr, sizeof(WireHeader));
    ptr += sizeof(WireHeader);

    if (buffCount > 0)
    {
        memcpy(ptr, wireBuffs, buffCount * sizeof(WireBuff));
        ptr += buffCount * sizeof(WireBuff);
    }

    if (includeCast)
    {
        WireCast wc = {};
        const LaunchSpellData& cd = pLocalPlayer->CastingData;
        if (cd.IsCasting())
        {
            EQ_Spell* pSpell = GetSpellByID(cd.SpellID);
            if (pSpell && pSpell->CastTime > 0)
            {
                wc.isCasting = 1;
                wc.spellId = cd.SpellID;

                ItemPtr focusItem;
                int aaMod = GetCastingTimeModifier(pSpell);
                int focusMod = GetFocusCastingTimeModifier(pSpell, focusItem, false);
                int64_t adjusted = (int64_t)pSpell->CastTime + aaMod + focusMod;
                int64_t minCast = (int64_t)pSpell->CastTime / 2;
                wc.castTimeMs = (uint32_t)std::max(minCast, adjusted);

                strncpy_s(wc.spellName, pSpell->Name, _TRUNCATE);
            }
        }
        memcpy(ptr, &wc, sizeof(WireCast));
    }

    return payload;
}

//----------------------------------------------------------------------------
// Public API
//----------------------------------------------------------------------------

void HBActors::Register(const HealthBarConfig& config)
{
    if (!s_registered && config.global.actors.enabled)
    {
        s_dropbox = postoffice::AddActor("healthbars", ActorMessageHandler);
        s_registered = true;
    }
}

void HBActors::Unregister()
{
    if (s_registered)
    {
        s_dropbox.Remove();
        s_registered = false;
        s_remoteData.clear();
    }
}

bool HBActors::IsRegistered()
{
    return s_registered;
}

std::unordered_map<std::string, RemoteCharData>& HBActors::GetRemoteData()
{
    return s_remoteData;
}

void HBActors::OnPulse(const HealthBarConfig& config)
{
    if (!config.global.actors.enabled || !s_registered)
        return;
    if (!pLocalPlayer || !pLocalPC)
        return;

    ULONGLONG now = MQGetTickCount64();

    if (now - s_lastCleanupTime > 10000)
    {
        s_lastCleanupTime = now;
        CleanupStaleRemoteData(now);
    }

    if (now - s_lastSendTime < (ULONGLONG)config.global.actors.sendIntervalMs)
        return;
    s_lastSendTime = now;

    bool includeBuffs = false;
    if (config.global.actors.shareBuffs)
    {
        if (BuffsChanged() || (now - s_lastBuffSendTime > (ULONGLONG)config.global.actors.buffIntervalMs))
        {
            includeBuffs = true;
            s_lastBuffSendTime = now;
            SnapshotBuffIds();
        }
    }
    bool includeCast = config.global.actors.shareCast;

    std::string payload = BuildBroadcastMessage(config, includeBuffs, includeCast);

    postoffice::Address addr;
    addr.Mailbox = "healthbars";
    s_dropbox.Post(addr, payload);
}
