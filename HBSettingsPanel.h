#pragma once

#include "MQ2HealthBars.h"
#include <unordered_set>
#include <unordered_map>
#include <string>

namespace HBSettingsPanel
{
    void DrawSettingsPanel(HealthBarConfig& config,
        std::unordered_set<int>& buffBlacklist,
        ProfileBuffLists* profileBuffLists,
        std::unordered_map<std::string, RemoteCharData>& remoteData,
        bool& actorRegistered,
        void (*RegisterActor)(),
        void (*UnregisterActor)());
}
