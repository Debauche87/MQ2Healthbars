#pragma once
#include "MQ2HealthBars.h"
#include <vector>
#include <unordered_set>
#include <unordered_map>

namespace eqlib { class PlayerClient; }

// Cast tracking: store when we first saw each spawn casting a particular spell
struct CastTracker
{
	int spellId = 0;
	ULONGLONG startTime = 0;
	bool wasInterrupted = false;
	float interruptTimer = 0.0f;
	float lastProgress = 0.0f;
};

namespace HBDataCollection
{
    UnitType ClassifySpawn(PlayerClient* pSpawn, bool isGroupMember);

    bool MakeBarEntry(PlayerClient* pSpawn, BarEntry& out, UnitType unitType,
        const HealthBarConfig& config,
        const std::unordered_set<int>& suppressedSpawnIDs,
        std::unordered_map<int, CachedNameDims>& cachedNameDims,
        std::unordered_set<PlayerClient*>& renderedBarSpawns);

    bool MakeBarEntryFromProjection(PlayerClient* pSpawn, BarEntry& out, UnitType unitType,
        const HealthBarConfig& config,
        std::unordered_set<PlayerClient*>& renderedBarSpawns);

    void ResolveBarVisuals(BarEntry& entry, const HealthBarConfig& config);

    void PopulateBuffs(BarEntry& entry, const HealthBarConfig& config,
        const std::unordered_set<int>& buffBlacklist,
        const std::unordered_map<std::string, RemoteCharData>& remoteData,
        const std::unordered_set<int>& profileWhitelist,
        const std::unordered_set<int>& profileBanlist,
        std::unordered_set<int>* loggedSpells);

    void PopulateCastInfo(BarEntry& entry, const HealthBarConfig& config,
        const std::unordered_map<std::string, RemoteCharData>& remoteData,
        std::unordered_map<int, CastTracker>& castTrackers);

    void FinalizeEntry(BarEntry& entry, const HealthBarConfig& config,
        const std::unordered_set<int>& buffBlacklist,
        const std::unordered_map<std::string, RemoteCharData>& remoteData,
        std::unordered_map<int, CastTracker>& castTrackers,
        std::unordered_map<int, float>& hpLerpState, float deltaTime,
        const std::unordered_set<int>& profileWhitelist,
        const std::unordered_set<int>& profileBanlist,
        std::unordered_set<int>* loggedSpells);

    void ResolveStacking(std::vector<BarEntry>& bars, float padding,
        std::unordered_map<int, float>& stackOffsets, float deltaTime, float lerpSpeed);

    void CollectBars(std::vector<BarEntry>& bars,
        const HealthBarConfig& config,
        const std::unordered_set<int>& suppressedSpawnIDs,
        std::unordered_map<int, CachedNameDims>& cachedNameDims,
        std::unordered_set<PlayerClient*>& renderedBarSpawns,
        const std::unordered_set<int>& buffBlacklist,
        const std::unordered_map<std::string, RemoteCharData>& remoteData,
        std::unordered_map<int, CastTracker>& castTrackers,
        std::unordered_map<int, float>& hpLerpState, float deltaTime,
        const ProfileBuffLists* profileBuffLists,
        std::unordered_set<int>* loggedSpells);
}
