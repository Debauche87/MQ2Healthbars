#pragma once

#include "MQ2HealthBars.h"
#include <mq/api/ActorAPI.h>
#include <unordered_map>
#include <string>

namespace HBActors
{
    void Register(const HealthBarConfig& config);
    void Unregister();
    bool IsRegistered();

    void OnPulse(const HealthBarConfig& config);

    std::unordered_map<std::string, RemoteCharData>& GetRemoteData();
}
