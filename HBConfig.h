#pragma once

#include "MQ2HealthBars.h"
#include <unordered_set>
#include <string>

namespace HBConfig
{
	void LoadConfig(HealthBarConfig& config);
	void SaveConfig(const HealthBarConfig& config);

	void LoadBuffBlacklist(std::unordered_set<int>& blacklist);
	void SaveBuffBlacklist(const std::unordered_set<int>& blacklist);

	void LoadProfileBuffLists(UnitType type, std::unordered_set<int>& whitelist, std::unordered_set<int>& banlist);
	void SaveProfileBuffLists(UnitType type, const std::unordered_set<int>& whitelist, const std::unordered_set<int>& banlist);

	// Profile import/export (base64 serialization)
	std::string ExportProfile(const UnitProfile& profile);
	bool ImportProfile(const std::string& data, UnitProfile& outProfile);

	// Deferred save support
	void MarkDirty();
	void FlushIfDirty();   // called from OnPulse, saves after 500ms debounce
	void FlushNow();       // called from ShutdownPlugin, saves immediately
}
