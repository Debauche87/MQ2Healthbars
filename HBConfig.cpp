#include <mq/Plugin.h>
#include "HBConfig.h"
#include <vector>
#include <string>
#include <algorithm>
#include <thread>
#include <atomic>

static bool     s_dirty = false;
static ULONGLONG s_dirtyTime = 0;
static constexpr ULONGLONG DEBOUNCE_MS = 1000;
static std::atomic<bool> s_bgSaving{false};

// Reference to the shared config & blacklist — set by the main module
static HealthBarConfig*         s_pConfig = nullptr;
static std::unordered_set<int>* s_pBlacklist = nullptr;

//----------------------------------------------------------------------------
// Section name helper
//----------------------------------------------------------------------------

static const char* ProfileSectionName(UnitType t)
{
	static const char* names[] = {
		"Profile_Player", "Profile_Group", "Profile_NPC",
		"Profile_NamedNPC", "Profile_Pet", "Profile_Mercenary"
	};
	int idx = (int)t;
	if (idx < 0 || idx >= (int)UnitType::Count) idx = 0;
	return names[idx];
}

//----------------------------------------------------------------------------
// Declarative field descriptor system
//----------------------------------------------------------------------------

enum class FieldType { Bool, Int, Float, Float3, Float4 };

struct FieldDesc
{
	FieldType   type;
	const char* iniKey;
	size_t      offset;         // offsetof into UnitProfile
	float       defaultVal;     // for Bool/Int/Float (cast at load time)
	float       fDefaults[4];   // for Float3/Float4
};

#define FIELD(ftype, key, member, def) \
	{ FieldType::ftype, key, offsetof(UnitProfile, member), (float)(def), {} }
#define FIELD3(key, member, r, g, b) \
	{ FieldType::Float3, key, offsetof(UnitProfile, member), 0.0f, {r, g, b, 0.0f} }
#define FIELD4(key, member, r, g, b, a) \
	{ FieldType::Float4, key, offsetof(UnitProfile, member), 0.0f, {r, g, b, a} }

static const FieldDesc s_profileFields[] = {
	// Basic
	FIELD(Bool,  "Enabled",        Enabled,        1),
	FIELD(Bool,  "ShowHealthBar",  ShowHealthBar,  1),
	FIELD(Bool,  "AutoWidth",      AutoWidth,      1),
	FIELD(Float, "CharWidthScale", CharWidthScale, 1.0f),
	FIELD(Float, "BarHeightScale", BarHeightScale, 0.50f),
	FIELD(Int,   "BarWidth",       BarWidth,       60),
	FIELD(Int,   "BarHeight",      BarHeight,      6),
	FIELD(Int,   "MinBarWidth",    MinBarWidth,    40),
	FIELD(Int,   "MaxBarWidth",    MaxBarWidth,    250),
	FIELD(Int,   "MinBarHeight",   MinBarHeight,   4),
	FIELD(Bool,  "ScaleMinWidthWithZoom", ScaleMinWidthWithZoom, 1),
	// Combat
	FIELD(Bool,  "EnableCombatMode",     EnableCombatMode,     0),
	FIELD(Float, "CombatCharWidthScale", CombatCharWidthScale, 1.2f),
	FIELD(Float, "CombatBarHeightScale", CombatBarHeightScale, 0.65f),
	FIELD(Int,   "CombatBarWidth",       CombatBarWidth,       80),
	FIELD(Int,   "CombatBarHeight",      CombatBarHeight,      8),
	// Appearance
	FIELD(Int,   "BorderSize",      BorderSize,      1),
	FIELD(Float, "Opacity",         Opacity,         0.9f),
	FIELD(Float, "BgOpacity",       BgOpacity,       0.8f),
	FIELD(Bool,  "UseGradientFill", UseGradientFill, 0),
	// Color priority
	FIELD(Int,   "ColorPriority",   ColorPriority,   0),
	FIELD3("ColorCustom", ColorCustom, 0.2f, 0.6f, 0.9f),
	// HP thresholds
	FIELD(Float, "HighThreshold",   HighThreshold,   0.75f),
	FIELD(Float, "LowThreshold",    LowThreshold,    0.25f),
	// HP lerp
	FIELD(Bool,  "EnableHpLerp",    EnableHpLerp,    1),
	FIELD(Float, "HpLerpSpeed",     HpLerpSpeed,     3.0f),
	// Cutoff markers
	FIELD(Bool,  "ShowCutoffMarkers",  ShowCutoffMarkers,  0),
	FIELD(Int,   "NumCutoffMarkers",   NumCutoffMarkers,   1),
	// Note: CutoffThresholds[3] uses indexed keys — handled separately
	FIELD4("CutoffMarkerColor", CutoffMarkerColor, 1.0f, 1.0f, 1.0f, 0.6f),
	// Execute marker
	FIELD(Bool,  "ShowExecuteMarker",  ShowExecuteMarker,  0),
	FIELD(Float, "ExecuteThreshold",   ExecuteThreshold,   0.20f),
	FIELD4("ExecuteMarkerColor", ExecuteMarkerColor, 1.0f, 0.2f, 0.2f, 0.8f),
	// Colors
	FIELD3("ColorHigh",   ColorHigh,   0.0f, 0.9f, 0.0f),
	FIELD3("ColorMid",    ColorMid,    0.9f, 0.9f, 0.0f),
	FIELD3("ColorLow",    ColorLow,    0.9f, 0.0f, 0.0f),
	FIELD3("ColorBg",     ColorBg,     0.15f, 0.15f, 0.15f),
	FIELD3("ColorBorder", ColorBorder, 0.0f, 0.0f, 0.0f),
	// Target marker
	FIELD(Bool,  "ShowTargetMarker",     ShowTargetMarker,     1),
	FIELD(Int,   "TargetMarkerAnchor",   TargetMarkerAnchor,   7),
	FIELD(Float, "TargetMarkerOffsetX",  TargetMarkerOffsetX,  0.0f),
	FIELD(Float, "TargetMarkerOffsetY",  TargetMarkerOffsetY,  2.0f),
	FIELD(Int,   "TargetMarkerStyle",    TargetMarkerStyle,    0),
	FIELD4("TargetMarkerColor", TargetMarkerColor, 1.0f, 1.0f, 1.0f, 1.0f),
	FIELD(Float, "TargetMarkerSize",     TargetMarkerSize,     1.0f),
	// Buff icons
	FIELD(Bool,  "ShowBuffs",      ShowBuffs,      0),
	FIELD(Int,   "BuffAnchor",     BuffAnchor,     7),
	FIELD(Float, "BuffOffsetX",    BuffOffsetX,    0.0f),
	FIELD(Float, "BuffOffsetY",    BuffOffsetY,    4.0f),
	FIELD(Int,   "BuffIconSize",   BuffIconSize,   20),
	FIELD(Int,   "MaxBuffIcons",   MaxBuffIcons,   16),
	FIELD(Bool,  "BuffLogEnabled", BuffLogEnabled,  0),
	// Cast bar
	FIELD(Bool,  "ShowCastBar",    ShowCastBar,    0),
	FIELD(Int,   "CastBarAnchor",  CastBarAnchor,  7),
	FIELD(Float, "CastBarOffsetX", CastBarOffsetX, 0.0f),
	FIELD(Float, "CastBarOffsetY", CastBarOffsetY, 2.0f),
	FIELD(Int,   "CastBarHeight",  CastBarHeight,  4),
	FIELD3("CastBarColorNormal",    CastBarColorNormal,          0.90f, 0.59f, 0.12f),
	FIELD3("CastBarColorInterrupt", CastBarColorInterrupt,       0.90f, 0.10f, 0.10f),
	FIELD3("CastBarColorUnint",     CastBarColorUninterruptible, 0.20f, 0.60f, 0.90f),
	FIELD(Bool,  "CastBarShowIcon",    CastBarShowIcon,    1),
	FIELD(Float, "CastBarBgOpacity",   CastBarBgOpacity,   0.8f),
	// Nameplate color override
	FIELD(Int,   "NameplateColorMode",  NameplateColorMode,  0),
	FIELD3("NameplateCustomColor",      NameplateCustomColor, 1.0f, 1.0f, 1.0f),
};

#undef FIELD
#undef FIELD3
#undef FIELD4

//----------------------------------------------------------------------------
// Table-driven load/save helpers
//----------------------------------------------------------------------------

static void LoadFieldFromIni(const char* section, const FieldDesc& fd, UnitProfile& p)
{
	void* ptr = reinterpret_cast<char*>(&p) + fd.offset;
	switch (fd.type)
	{
	case FieldType::Bool:
		*static_cast<bool*>(ptr) = GetPrivateProfileBool(section, fd.iniKey, fd.defaultVal != 0.0f, INIFileName);
		break;
	case FieldType::Int:
		*static_cast<int*>(ptr) = GetPrivateProfileInt(section, fd.iniKey, (int)fd.defaultVal, INIFileName);
		break;
	case FieldType::Float:
		*static_cast<float*>(ptr) = GetPrivateProfileFloat(section, fd.iniKey, fd.defaultVal, INIFileName);
		break;
	case FieldType::Float3:
	{
		float* fp = static_cast<float*>(ptr);
		char keyBuf[64];
		snprintf(keyBuf, sizeof(keyBuf), "%sR", fd.iniKey);
		fp[0] = GetPrivateProfileFloat(section, keyBuf, fd.fDefaults[0], INIFileName);
		snprintf(keyBuf, sizeof(keyBuf), "%sG", fd.iniKey);
		fp[1] = GetPrivateProfileFloat(section, keyBuf, fd.fDefaults[1], INIFileName);
		snprintf(keyBuf, sizeof(keyBuf), "%sB", fd.iniKey);
		fp[2] = GetPrivateProfileFloat(section, keyBuf, fd.fDefaults[2], INIFileName);
		break;
	}
	case FieldType::Float4:
	{
		float* fp = static_cast<float*>(ptr);
		char keyBuf[64];
		snprintf(keyBuf, sizeof(keyBuf), "%sR", fd.iniKey);
		fp[0] = GetPrivateProfileFloat(section, keyBuf, fd.fDefaults[0], INIFileName);
		snprintf(keyBuf, sizeof(keyBuf), "%sG", fd.iniKey);
		fp[1] = GetPrivateProfileFloat(section, keyBuf, fd.fDefaults[1], INIFileName);
		snprintf(keyBuf, sizeof(keyBuf), "%sB", fd.iniKey);
		fp[2] = GetPrivateProfileFloat(section, keyBuf, fd.fDefaults[2], INIFileName);
		snprintf(keyBuf, sizeof(keyBuf), "%sA", fd.iniKey);
		fp[3] = GetPrivateProfileFloat(section, keyBuf, fd.fDefaults[3], INIFileName);
		break;
	}
	}
}

static void SaveFieldToIni(const char* section, const FieldDesc& fd, const UnitProfile& p)
{
	const void* ptr = reinterpret_cast<const char*>(&p) + fd.offset;
	switch (fd.type)
	{
	case FieldType::Bool:
		WritePrivateProfileBool(section, fd.iniKey, *static_cast<const bool*>(ptr), INIFileName);
		break;
	case FieldType::Int:
		WritePrivateProfileInt(section, fd.iniKey, *static_cast<const int*>(ptr), INIFileName);
		break;
	case FieldType::Float:
		WritePrivateProfileFloat(section, fd.iniKey, *static_cast<const float*>(ptr), INIFileName);
		break;
	case FieldType::Float3:
	{
		const float* fp = static_cast<const float*>(ptr);
		char keyBuf[64];
		snprintf(keyBuf, sizeof(keyBuf), "%sR", fd.iniKey);
		WritePrivateProfileFloat(section, keyBuf, fp[0], INIFileName);
		snprintf(keyBuf, sizeof(keyBuf), "%sG", fd.iniKey);
		WritePrivateProfileFloat(section, keyBuf, fp[1], INIFileName);
		snprintf(keyBuf, sizeof(keyBuf), "%sB", fd.iniKey);
		WritePrivateProfileFloat(section, keyBuf, fp[2], INIFileName);
		break;
	}
	case FieldType::Float4:
	{
		const float* fp = static_cast<const float*>(ptr);
		char keyBuf[64];
		snprintf(keyBuf, sizeof(keyBuf), "%sR", fd.iniKey);
		WritePrivateProfileFloat(section, keyBuf, fp[0], INIFileName);
		snprintf(keyBuf, sizeof(keyBuf), "%sG", fd.iniKey);
		WritePrivateProfileFloat(section, keyBuf, fp[1], INIFileName);
		snprintf(keyBuf, sizeof(keyBuf), "%sB", fd.iniKey);
		WritePrivateProfileFloat(section, keyBuf, fp[2], INIFileName);
		snprintf(keyBuf, sizeof(keyBuf), "%sA", fd.iniKey);
		WritePrivateProfileFloat(section, keyBuf, fp[3], INIFileName);
		break;
	}
	}
}

//----------------------------------------------------------------------------
// Profile load/save
//----------------------------------------------------------------------------

static void LoadProfile(const char* section, UnitProfile& p)
{
	// Table-driven fields
	for (const auto& fd : s_profileFields)
		LoadFieldFromIni(section, fd, p);

	// Fields that need special handling (indexed keys, nested members)
	p.CutoffThresholds[0] = GetPrivateProfileFloat(section, "CutoffThreshold0", 0.50f, INIFileName);
	p.CutoffThresholds[1] = GetPrivateProfileFloat(section, "CutoffThreshold1", 0.25f, INIFileName);
	p.CutoffThresholds[2] = GetPrivateProfileFloat(section, "CutoffThreshold2", 0.10f, INIFileName);

	p.buffFilter.mode = GetPrivateProfileInt(section, "BuffFilterMode", 0, INIFileName);

	// Text layers (use sub-sections)
	for (int li = 0; li < MAX_TEXT_LAYERS; li++)
	{
		char layerSection[128];
		snprintf(layerSection, sizeof(layerSection), "%s_TextLayer%d", section, li);
		TextLayer& tl = p.textLayers[li];
		tl.enabled   = GetPrivateProfileBool(layerSection, "Enabled", tl.enabled, INIFileName);
		GetPrivateProfileStringA(layerSection, "Format", tl.formatString, tl.formatString, sizeof(tl.formatString), INIFileName);
		tl.anchor    = GetPrivateProfileInt(layerSection,  "Anchor",    tl.anchor,    INIFileName);
		tl.offsetX   = GetPrivateProfileFloat(layerSection,"OffsetX",   tl.offsetX,   INIFileName);
		tl.offsetY   = GetPrivateProfileFloat(layerSection,"OffsetY",   tl.offsetY,   INIFileName);
		tl.fontSize  = GetPrivateProfileFloat(layerSection,"FontSize",  tl.fontSize,  INIFileName);
		tl.fontScale = GetPrivateProfileFloat(layerSection,"FontScale", tl.fontScale, INIFileName);
		tl.fontIndex = GetPrivateProfileInt(layerSection,  "FontIndex", tl.fontIndex, INIFileName);
		tl.colorMode = GetPrivateProfileInt(layerSection,  "ColorMode", tl.colorMode, INIFileName);
		tl.color[0]  = GetPrivateProfileFloat(layerSection,"ColorR",    tl.color[0],  INIFileName);
		tl.color[1]  = GetPrivateProfileFloat(layerSection,"ColorG",    tl.color[1],  INIFileName);
		tl.color[2]  = GetPrivateProfileFloat(layerSection,"ColorB",    tl.color[2],  INIFileName);
		tl.color[3]  = GetPrivateProfileFloat(layerSection,"ColorA",    tl.color[3],  INIFileName);
		tl.style     = GetPrivateProfileInt(layerSection,  "Style",     tl.style,     INIFileName);
	}
}

static void SaveProfile(const char* section, const UnitProfile& p)
{
	// Table-driven fields
	for (const auto& fd : s_profileFields)
		SaveFieldToIni(section, fd, p);

	// Fields that need special handling (indexed keys, nested members)
	WritePrivateProfileFloat(section, "CutoffThreshold0", p.CutoffThresholds[0], INIFileName);
	WritePrivateProfileFloat(section, "CutoffThreshold1", p.CutoffThresholds[1], INIFileName);
	WritePrivateProfileFloat(section, "CutoffThreshold2", p.CutoffThresholds[2], INIFileName);

	WritePrivateProfileInt(section, "BuffFilterMode", p.buffFilter.mode, INIFileName);

	// Text layers (use sub-sections)
	for (int li = 0; li < MAX_TEXT_LAYERS; li++)
	{
		char layerSection[128];
		snprintf(layerSection, sizeof(layerSection), "%s_TextLayer%d", section, li);
		const TextLayer& tl = p.textLayers[li];
		WritePrivateProfileBool(layerSection, "Enabled",   tl.enabled,   INIFileName);
		WritePrivateProfileStringA(layerSection, "Format", tl.formatString, INIFileName);
		WritePrivateProfileInt(layerSection,  "Anchor",    tl.anchor,    INIFileName);
		WritePrivateProfileFloat(layerSection,"OffsetX",   tl.offsetX,   INIFileName);
		WritePrivateProfileFloat(layerSection,"OffsetY",   tl.offsetY,   INIFileName);
		WritePrivateProfileFloat(layerSection,"FontSize",  tl.fontSize,  INIFileName);
		WritePrivateProfileFloat(layerSection,"FontScale", tl.fontScale, INIFileName);
		WritePrivateProfileInt(layerSection,  "FontIndex", tl.fontIndex, INIFileName);
		WritePrivateProfileInt(layerSection,  "ColorMode", tl.colorMode, INIFileName);
		WritePrivateProfileFloat(layerSection,"ColorR",    tl.color[0],  INIFileName);
		WritePrivateProfileFloat(layerSection,"ColorG",    tl.color[1],  INIFileName);
		WritePrivateProfileFloat(layerSection,"ColorB",    tl.color[2],  INIFileName);
		WritePrivateProfileFloat(layerSection,"ColorA",    tl.color[3],  INIFileName);
		WritePrivateProfileInt(layerSection,  "Style",     tl.style,     INIFileName);
	}
}

//----------------------------------------------------------------------------
// Global config load/save
//----------------------------------------------------------------------------

static void LoadGlobalConfig(HealthBarConfig& config)
{
	config.global.Enabled        = GetPrivateProfileBool("Global", "Enabled",        true,  INIFileName);
	config.global.AnchorMode     = GetPrivateProfileInt("Global",  "AnchorMode",      3,     INIFileName);
	config.global.VerticalOffset = GetPrivateProfileFloat("Global","VerticalOffset",  0.0f,  INIFileName);
	config.global.ShowPlayer     = GetPrivateProfileBool("Global", "ShowPlayer",      true,  INIFileName);
	config.global.ShowTarget     = GetPrivateProfileBool("Global", "ShowTarget",      true,  INIFileName);
	config.global.ShowGroup      = GetPrivateProfileBool("Global", "ShowGroup",       true,  INIFileName);
	config.global.ShowXTarget    = GetPrivateProfileBool("Global", "ShowXTarget",     true,  INIFileName);
	config.global.SuppressNativeNames = GetPrivateProfileBool("Global", "SuppressNativeNames", false, INIFileName);
	config.global.SuppressionMode = GetPrivateProfileInt("Global", "SuppressionMode", 0, INIFileName);
	if (config.global.SuppressionMode > 1) config.global.SuppressionMode = 0; // Tint (2) was removed
	config.global.EnableStacking  = GetPrivateProfileBool("Global", "EnableStacking",  true,  INIFileName);
	config.global.StackPadding    = GetPrivateProfileFloat("Global","StackPadding",    20.0f, INIFileName);
	config.global.StackLerpSpeed  = GetPrivateProfileFloat("Global","StackLerpSpeed",  6.0f,  INIFileName);

	// Reaction colors
	config.global.ReactionFriendlyColor[0] = GetPrivateProfileFloat("Global", "ReactionFriendlyR", 0.2f, INIFileName);
	config.global.ReactionFriendlyColor[1] = GetPrivateProfileFloat("Global", "ReactionFriendlyG", 0.8f, INIFileName);
	config.global.ReactionFriendlyColor[2] = GetPrivateProfileFloat("Global", "ReactionFriendlyB", 0.2f, INIFileName);
	config.global.ReactionNeutralColor[0]  = GetPrivateProfileFloat("Global", "ReactionNeutralR",  0.8f, INIFileName);
	config.global.ReactionNeutralColor[1]  = GetPrivateProfileFloat("Global", "ReactionNeutralG",  0.8f, INIFileName);
	config.global.ReactionNeutralColor[2]  = GetPrivateProfileFloat("Global", "ReactionNeutralB",  0.2f, INIFileName);
	config.global.ReactionHostileColor[0]  = GetPrivateProfileFloat("Global", "ReactionHostileR",  0.8f, INIFileName);
	config.global.ReactionHostileColor[1]  = GetPrivateProfileFloat("Global", "ReactionHostileG",  0.2f, INIFileName);
	config.global.ReactionHostileColor[2]  = GetPrivateProfileFloat("Global", "ReactionHostileB",  0.2f, INIFileName);

	// Actors IPC
	config.global.actors.enabled        = GetPrivateProfileBool("Actors", "Enabled",       false, INIFileName);
	config.global.actors.sendIntervalMs = GetPrivateProfileInt("Actors",  "SendIntervalMs", 250,   INIFileName);
	config.global.actors.buffIntervalMs = GetPrivateProfileInt("Actors",  "BuffIntervalMs", 2000,  INIFileName);
	config.global.actors.stalenessMs    = GetPrivateProfileInt("Actors",  "StalenessMs",    5000,  INIFileName);
	config.global.actors.shareHp        = GetPrivateProfileBool("Actors", "ShareHp",        true,  INIFileName);
	config.global.actors.shareBuffs     = GetPrivateProfileBool("Actors", "ShareBuffs",     true,  INIFileName);
	config.global.actors.shareCast      = GetPrivateProfileBool("Actors", "ShareCast",      true,  INIFileName);
}

static void SaveGlobalConfig(const HealthBarConfig& config)
{
	WritePrivateProfileBool("Global", "Enabled",        config.global.Enabled,        INIFileName);
	WritePrivateProfileInt("Global",  "AnchorMode",     config.global.AnchorMode,     INIFileName);
	WritePrivateProfileFloat("Global","VerticalOffset", config.global.VerticalOffset, INIFileName);
	WritePrivateProfileBool("Global", "ShowPlayer",     config.global.ShowPlayer,     INIFileName);
	WritePrivateProfileBool("Global", "ShowTarget",     config.global.ShowTarget,     INIFileName);
	WritePrivateProfileBool("Global", "ShowGroup",      config.global.ShowGroup,      INIFileName);
	WritePrivateProfileBool("Global", "ShowXTarget",    config.global.ShowXTarget,    INIFileName);
	WritePrivateProfileBool("Global", "SuppressNativeNames", config.global.SuppressNativeNames, INIFileName);
	WritePrivateProfileInt("Global", "SuppressionMode", config.global.SuppressionMode, INIFileName);
	WritePrivateProfileBool("Global", "EnableStacking",  config.global.EnableStacking,  INIFileName);
	WritePrivateProfileFloat("Global","StackPadding",    config.global.StackPadding,   INIFileName);
	WritePrivateProfileFloat("Global","StackLerpSpeed",  config.global.StackLerpSpeed, INIFileName);

	// Reaction colors
	WritePrivateProfileFloat("Global", "ReactionFriendlyR", config.global.ReactionFriendlyColor[0], INIFileName);
	WritePrivateProfileFloat("Global", "ReactionFriendlyG", config.global.ReactionFriendlyColor[1], INIFileName);
	WritePrivateProfileFloat("Global", "ReactionFriendlyB", config.global.ReactionFriendlyColor[2], INIFileName);
	WritePrivateProfileFloat("Global", "ReactionNeutralR",  config.global.ReactionNeutralColor[0],  INIFileName);
	WritePrivateProfileFloat("Global", "ReactionNeutralG",  config.global.ReactionNeutralColor[1],  INIFileName);
	WritePrivateProfileFloat("Global", "ReactionNeutralB",  config.global.ReactionNeutralColor[2],  INIFileName);
	WritePrivateProfileFloat("Global", "ReactionHostileR",  config.global.ReactionHostileColor[0],  INIFileName);
	WritePrivateProfileFloat("Global", "ReactionHostileG",  config.global.ReactionHostileColor[1],  INIFileName);
	WritePrivateProfileFloat("Global", "ReactionHostileB",  config.global.ReactionHostileColor[2],  INIFileName);

	// Actors IPC
	WritePrivateProfileBool("Actors", "Enabled",        config.global.actors.enabled,        INIFileName);
	WritePrivateProfileInt("Actors",  "SendIntervalMs",  config.global.actors.sendIntervalMs, INIFileName);
	WritePrivateProfileInt("Actors",  "BuffIntervalMs",  config.global.actors.buffIntervalMs, INIFileName);
	WritePrivateProfileInt("Actors",  "StalenessMs",     config.global.actors.stalenessMs,    INIFileName);
	WritePrivateProfileBool("Actors", "ShareHp",         config.global.actors.shareHp,        INIFileName);
	WritePrivateProfileBool("Actors", "ShareBuffs",      config.global.actors.shareBuffs,     INIFileName);
	WritePrivateProfileBool("Actors", "ShareCast",       config.global.actors.shareCast,      INIFileName);
}

//----------------------------------------------------------------------------
// Migration from old [HealthBars] section
//----------------------------------------------------------------------------

static void MigrateOldConfig(HealthBarConfig& config)
{
	UnitProfile p;
	p.BarWidth       = GetPrivateProfileInt("HealthBars",  "BarWidth",        60,    INIFileName);
	p.BarHeight      = GetPrivateProfileInt("HealthBars",  "BarHeight",       6,     INIFileName);
	p.MinBarWidth    = GetPrivateProfileInt("HealthBars",  "MinBarWidth",     40,    INIFileName);
	p.AutoWidth      = GetPrivateProfileBool("HealthBars", "AutoWidth",       true,  INIFileName);
	p.CharWidthScale = GetPrivateProfileFloat("HealthBars","CharWidthScale",  1.0f,  INIFileName);
	p.BarHeightScale = GetPrivateProfileFloat("HealthBars","BarHeightScale",  0.15f, INIFileName);
	p.BorderSize     = GetPrivateProfileInt("HealthBars",  "BorderSize",      1,     INIFileName);
	p.Opacity        = GetPrivateProfileFloat("HealthBars","Opacity",         0.9f,  INIFileName);
	p.BgOpacity      = GetPrivateProfileFloat("HealthBars","BgOpacity",       0.8f,  INIFileName);
	p.HighThreshold  = GetPrivateProfileFloat("HealthBars","HighThreshold",   0.75f, INIFileName);
	p.LowThreshold   = GetPrivateProfileFloat("HealthBars","LowThreshold",    0.25f, INIFileName);
	p.ColorHigh[0]   = GetPrivateProfileFloat("HealthBars","ColorHighR",      0.0f,  INIFileName);
	p.ColorHigh[1]   = GetPrivateProfileFloat("HealthBars","ColorHighG",      0.9f,  INIFileName);
	p.ColorHigh[2]   = GetPrivateProfileFloat("HealthBars","ColorHighB",      0.0f,  INIFileName);
	p.ColorMid[0]    = GetPrivateProfileFloat("HealthBars","ColorMidR",       0.9f,  INIFileName);
	p.ColorMid[1]    = GetPrivateProfileFloat("HealthBars","ColorMidG",       0.9f,  INIFileName);
	p.ColorMid[2]    = GetPrivateProfileFloat("HealthBars","ColorMidB",       0.0f,  INIFileName);
	p.ColorLow[0]    = GetPrivateProfileFloat("HealthBars","ColorLowR",       0.9f,  INIFileName);
	p.ColorLow[1]    = GetPrivateProfileFloat("HealthBars","ColorLowG",       0.0f,  INIFileName);
	p.ColorLow[2]    = GetPrivateProfileFloat("HealthBars","ColorLowB",       0.0f,  INIFileName);
	p.ColorBg[0]     = GetPrivateProfileFloat("HealthBars","ColorBgR",        0.15f, INIFileName);
	p.ColorBg[1]     = GetPrivateProfileFloat("HealthBars","ColorBgG",        0.15f, INIFileName);
	p.ColorBg[2]     = GetPrivateProfileFloat("HealthBars","ColorBgB",        0.15f, INIFileName);
	p.ColorBorder[0] = GetPrivateProfileFloat("HealthBars","ColorBorderR",    0.0f,  INIFileName);
	p.ColorBorder[1] = GetPrivateProfileFloat("HealthBars","ColorBorderG",    0.0f,  INIFileName);
	p.ColorBorder[2] = GetPrivateProfileFloat("HealthBars","ColorBorderB",    0.0f,  INIFileName);

	{
		TextLayer& hp = p.textLayers[0];
		hp.enabled = GetPrivateProfileBool("HealthBars", "ShowHpPct", true, INIFileName);
		strncpy_s(hp.formatString, "{HP}%", _TRUNCATE);
		hp.anchor  = GetPrivateProfileInt("HealthBars", "HpPctAnchor", 4, INIFileName);
		hp.offsetX = GetPrivateProfileFloat("HealthBars", "HpPctOffsetX", 0.0f, INIFileName);
		hp.offsetY = GetPrivateProfileFloat("HealthBars", "HpPctOffsetY", 0.0f, INIFileName);
		hp.colorMode = (int)TextColorMode::White;

		TextLayer& nm = p.textLayers[1];
		nm.enabled = GetPrivateProfileBool("HealthBars", "ShowName", false, INIFileName);
		strncpy_s(nm.formatString, "{Name}", _TRUNCATE);
		nm.anchor  = GetPrivateProfileInt("HealthBars", "NameAnchor", 1, INIFileName);
		nm.offsetX = GetPrivateProfileFloat("HealthBars", "NameOffsetX", 0.0f, INIFileName);
		nm.offsetY = GetPrivateProfileFloat("HealthBars", "NameOffsetY", -2.0f, INIFileName);
		nm.colorMode = (int)TextColorMode::White;

		TextLayer& lv = p.textLayers[2];
		lv.enabled = GetPrivateProfileBool("HealthBars", "ShowLevel", false, INIFileName);
		strncpy_s(lv.formatString, "{Lvl}", _TRUNCATE);
		lv.anchor  = GetPrivateProfileInt("HealthBars", "LevelAnchor", 3, INIFileName);
		lv.offsetX = GetPrivateProfileFloat("HealthBars", "LevelOffsetX", -2.0f, INIFileName);
		lv.offsetY = GetPrivateProfileFloat("HealthBars", "LevelOffsetY", 0.0f, INIFileName);
		lv.fontScale = 0.8f;
		lv.colorMode = (int)TextColorMode::Custom;
		lv.color[0] = 1.0f; lv.color[1] = 1.0f; lv.color[2] = 0.39f; lv.color[3] = 1.0f;
	}
	p.ShowTargetMarker = GetPrivateProfileBool("HealthBars","ShowTargetMarker", true,  INIFileName);
	p.TargetMarkerAnchor = GetPrivateProfileInt("HealthBars","TargetMarkerAnchor", 7,  INIFileName);
	p.TargetMarkerOffsetX = GetPrivateProfileFloat("HealthBars","TargetMarkerOffsetX", 0.0f, INIFileName);
	p.TargetMarkerOffsetY = GetPrivateProfileFloat("HealthBars","TargetMarkerOffsetY", 2.0f, INIFileName);

	for (int i = 0; i < (int)UnitType::Count; i++)
		config.profiles[i] = p;

	config.global.Enabled        = GetPrivateProfileBool("HealthBars", "Enabled",    true,  INIFileName);
	config.global.AnchorMode     = GetPrivateProfileInt("HealthBars",  "AnchorMode",  3,     INIFileName);
	config.global.VerticalOffset = GetPrivateProfileFloat("HealthBars","VerticalOffset", 0.0f, INIFileName);
	config.global.ShowPlayer     = GetPrivateProfileBool("HealthBars", "ShowPlayer",  true,  INIFileName);
	config.global.ShowTarget     = GetPrivateProfileBool("HealthBars", "ShowTarget",  true,  INIFileName);
	config.global.ShowGroup      = GetPrivateProfileBool("HealthBars", "ShowGroup",   true,  INIFileName);
	config.global.ShowXTarget    = GetPrivateProfileBool("HealthBars", "ShowXTarget", true,  INIFileName);
}

//----------------------------------------------------------------------------
// Public API
//----------------------------------------------------------------------------

void HBConfig::LoadConfig(HealthBarConfig& config)
{
	s_pConfig = &config;

	char buf[32] = {};
	GetPrivateProfileStringA("Profile_Player", "Enabled", "", buf, sizeof(buf), INIFileName);
	if (buf[0] == '\0')
	{
		char oldBuf[32] = {};
		GetPrivateProfileStringA("HealthBars", "Enabled", "", oldBuf, sizeof(oldBuf), INIFileName);
		if (oldBuf[0] != '\0')
			MigrateOldConfig(config);
		SaveGlobalConfig(config);
		for (int i = 0; i < (int)UnitType::Count; i++)
			SaveProfile(ProfileSectionName((UnitType)i), config.profiles[i]);
		return;
	}

	LoadGlobalConfig(config);
	for (int i = 0; i < (int)UnitType::Count; i++)
		::LoadProfile(ProfileSectionName((UnitType)i), config.profiles[i]);

	// Migration: if text layers have no Format set but old ShowHpPct key exists, migrate
	for (int i = 0; i < (int)UnitType::Count; i++)
	{
		const char* section = ProfileSectionName((UnitType)i);
		char layerCheck[128];
		snprintf(layerCheck, sizeof(layerCheck), "%s_TextLayer0", section);
		char checkBuf[32] = {};
		GetPrivateProfileStringA(layerCheck, "Format", "", checkBuf, sizeof(checkBuf), INIFileName);
		if (checkBuf[0] == '\0')
		{
			char oldCheck[32] = {};
			GetPrivateProfileStringA(section, "ShowHpPct", "", oldCheck, sizeof(oldCheck), INIFileName);
			if (oldCheck[0] != '\0')
			{
				UnitProfile& p = config.profiles[i];
				TextLayer& hp = p.textLayers[0];
				hp.enabled = GetPrivateProfileBool(section, "ShowHpPct", true, INIFileName);
				strncpy_s(hp.formatString, "{HP}%", _TRUNCATE);
				hp.anchor  = GetPrivateProfileInt(section, "HpPctAnchor", 4, INIFileName);
				hp.offsetX = GetPrivateProfileFloat(section, "HpPctOffsetX", 0.0f, INIFileName);
				hp.offsetY = GetPrivateProfileFloat(section, "HpPctOffsetY", 0.0f, INIFileName);
				hp.colorMode = (int)TextColorMode::White;

				TextLayer& nm = p.textLayers[1];
				nm.enabled = GetPrivateProfileBool(section, "ShowName", false, INIFileName);
				strncpy_s(nm.formatString, "{Name}", _TRUNCATE);
				nm.anchor  = GetPrivateProfileInt(section, "NameAnchor", 1, INIFileName);
				nm.offsetX = GetPrivateProfileFloat(section, "NameOffsetX", 0.0f, INIFileName);
				nm.offsetY = GetPrivateProfileFloat(section, "NameOffsetY", -2.0f, INIFileName);
				nm.colorMode = (int)TextColorMode::White;

				TextLayer& lv = p.textLayers[2];
				lv.enabled = GetPrivateProfileBool(section, "ShowLevel", false, INIFileName);
				strncpy_s(lv.formatString, "{Lvl}", _TRUNCATE);
				lv.anchor  = GetPrivateProfileInt(section, "LevelAnchor", 3, INIFileName);
				lv.offsetX = GetPrivateProfileFloat(section, "LevelOffsetX", -2.0f, INIFileName);
				lv.offsetY = GetPrivateProfileFloat(section, "LevelOffsetY", 0.0f, INIFileName);
				lv.fontScale = 0.8f;
				lv.colorMode = (int)TextColorMode::Custom;
				lv.color[0] = 1.0f; lv.color[1] = 1.0f; lv.color[2] = 0.39f; lv.color[3] = 1.0f;
			}
			else
			{
				UnitProfile& p = config.profiles[i];
				TextLayer& hp = p.textLayers[0];
				hp.enabled = true;
				strncpy_s(hp.formatString, "{HP}%", _TRUNCATE);
				hp.anchor = (int)AnchorPoint::Center;
				hp.colorMode = (int)TextColorMode::White;
			}
			SaveProfile(section, config.profiles[i]);
		}
	}
}

void HBConfig::SaveConfig(const HealthBarConfig& config)
{
	SaveGlobalConfig(config);
	for (int i = 0; i < (int)UnitType::Count; i++)
		SaveProfile(ProfileSectionName((UnitType)i), config.profiles[i]);
	if (s_pBlacklist)
		SaveBuffBlacklist(*s_pBlacklist);
}

void HBConfig::LoadBuffBlacklist(std::unordered_set<int>& blacklist)
{
	s_pBlacklist = &blacklist;
	blacklist.clear();
	int count = GetPrivateProfileInt("BuffBlacklist", "Count", 0, INIFileName);
	for (int i = 0; i < count; i++)
	{
		char key[32];
		snprintf(key, sizeof(key), "Spell%d", i);
		int id = GetPrivateProfileInt("BuffBlacklist", key, 0, INIFileName);
		if (id != 0)
			blacklist.insert(id);
	}
}

void HBConfig::SaveBuffBlacklist(const std::unordered_set<int>& blacklist)
{
	WritePrivateProfileStringA("BuffBlacklist", nullptr, nullptr, INIFileName);
	WritePrivateProfileInt("BuffBlacklist", "Count", (int)blacklist.size(), INIFileName);
	int idx = 0;
	for (int id : blacklist)
	{
		char key[32];
		snprintf(key, sizeof(key), "Spell%d", idx++);
		WritePrivateProfileInt("BuffBlacklist", key, id, INIFileName);
	}
}

void HBConfig::LoadProfileBuffLists(UnitType type, std::unordered_set<int>& whitelist, std::unordered_set<int>& banlist)
{
	const char* profName = ProfileSectionName(type);

	char section[128];
	snprintf(section, sizeof(section), "%s_BuffWhitelist", profName);
	whitelist.clear();
	int count = GetPrivateProfileInt(section, "Count", 0, INIFileName);
	for (int i = 0; i < count; i++)
	{
		char key[16];
		snprintf(key, sizeof(key), "ID%d", i);
		int id = GetPrivateProfileInt(section, key, 0, INIFileName);
		if (id > 0) whitelist.insert(id);
	}

	snprintf(section, sizeof(section), "%s_BuffBanlist", profName);
	banlist.clear();
	count = GetPrivateProfileInt(section, "Count", 0, INIFileName);
	for (int i = 0; i < count; i++)
	{
		char key[16];
		snprintf(key, sizeof(key), "ID%d", i);
		int id = GetPrivateProfileInt(section, key, 0, INIFileName);
		if (id > 0) banlist.insert(id);
	}
}

void HBConfig::SaveProfileBuffLists(UnitType type, const std::unordered_set<int>& whitelist, const std::unordered_set<int>& banlist)
{
	const char* profName = ProfileSectionName(type);

	char section[128];
	snprintf(section, sizeof(section), "%s_BuffWhitelist", profName);
	WritePrivateProfileStringA(section, nullptr, nullptr, INIFileName); // clear section
	WritePrivateProfileInt(section, "Count", (int)whitelist.size(), INIFileName);
	int idx = 0;
	for (int id : whitelist)
	{
		char key[16];
		snprintf(key, sizeof(key), "ID%d", idx++);
		WritePrivateProfileInt(section, key, id, INIFileName);
	}

	snprintf(section, sizeof(section), "%s_BuffBanlist", profName);
	WritePrivateProfileStringA(section, nullptr, nullptr, INIFileName);
	WritePrivateProfileInt(section, "Count", (int)banlist.size(), INIFileName);
	idx = 0;
	for (int id : banlist)
	{
		char key[16];
		snprintf(key, sizeof(key), "ID%d", idx++);
		WritePrivateProfileInt(section, key, id, INIFileName);
	}
}

//----------------------------------------------------------------------------
// Base64 encode/decode helpers
//----------------------------------------------------------------------------

static const char b64chars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static std::string Base64Encode(const void* data, size_t len)
{
	const uint8_t* p = (const uint8_t*)data;
	std::string out;
	out.reserve((len + 2) / 3 * 4);
	for (size_t i = 0; i < len; i += 3)
	{
		uint32_t n = (uint32_t)p[i] << 16;
		if (i + 1 < len) n |= (uint32_t)p[i + 1] << 8;
		if (i + 2 < len) n |= (uint32_t)p[i + 2];
		out += b64chars[(n >> 18) & 63];
		out += b64chars[(n >> 12) & 63];
		out += (i + 1 < len) ? b64chars[(n >> 6) & 63] : '=';
		out += (i + 2 < len) ? b64chars[n & 63] : '=';
	}
	return out;
}

static int B64CharVal(char c)
{
	if (c >= 'A' && c <= 'Z') return c - 'A';
	if (c >= 'a' && c <= 'z') return c - 'a' + 26;
	if (c >= '0' && c <= '9') return c - '0' + 52;
	if (c == '+') return 62;
	if (c == '/') return 63;
	return -1;
}

static std::vector<uint8_t> Base64Decode(const std::string& in)
{
	std::vector<uint8_t> out;
	out.reserve(in.size() * 3 / 4);
	uint32_t buf = 0;
	int bits = 0;
	for (char c : in)
	{
		if (c == '=' || c == '\n' || c == '\r') continue;
		int val = B64CharVal(c);
		if (val < 0) continue;
		buf = (buf << 6) | val;
		bits += 6;
		if (bits >= 8)
		{
			bits -= 8;
			out.push_back((uint8_t)(buf >> bits));
			buf &= (1 << bits) - 1;
		}
	}
	return out;
}

//----------------------------------------------------------------------------
// Profile export/import
//----------------------------------------------------------------------------

static constexpr uint32_t PROFILE_EXPORT_MAGIC = 0x48425045; // "HBPE"
static constexpr uint32_t PROFILE_EXPORT_VERSION = 1;

std::string HBConfig::ExportProfile(const UnitProfile& profile)
{
	// Header: magic (4) + version (4) + sizeof(UnitProfile) (4) = 12 bytes
	size_t headerSize = 12;
	size_t totalSize = headerSize + sizeof(UnitProfile);
	std::vector<uint8_t> buf(totalSize);

	uint8_t* p = buf.data();
	memcpy(p, &PROFILE_EXPORT_MAGIC, 4); p += 4;
	memcpy(p, &PROFILE_EXPORT_VERSION, 4); p += 4;
	uint32_t profSize = (uint32_t)sizeof(UnitProfile);
	memcpy(p, &profSize, 4); p += 4;
	memcpy(p, &profile, sizeof(UnitProfile));

	return Base64Encode(buf.data(), buf.size());
}

bool HBConfig::ImportProfile(const std::string& data, UnitProfile& outProfile)
{
	auto decoded = Base64Decode(data);
	if (decoded.size() < 12)
		return false;

	const uint8_t* p = decoded.data();
	uint32_t magic, version, profSize;
	memcpy(&magic, p, 4); p += 4;
	memcpy(&version, p, 4); p += 4;
	memcpy(&profSize, p, 4); p += 4;

	if (magic != PROFILE_EXPORT_MAGIC)
		return false;
	if (version != PROFILE_EXPORT_VERSION)
		return false;

	// Allow importing even if sizes don't match exactly (for forward compatibility)
	// Copy only the minimum of saved size and current struct size
	size_t copySize = std::min((size_t)profSize, sizeof(UnitProfile));
	if (decoded.size() < 12 + profSize)
		return false;

	// Start with defaults, then overlay
	outProfile = UnitProfile{};
	memcpy(&outProfile, p, copySize);

	return true;
}

//----------------------------------------------------------------------------

void HBConfig::MarkDirty()
{
	s_dirty = true;
	s_dirtyTime = MQGetTickCount64();
}

void HBConfig::FlushIfDirty()
{
	if (s_dirty && !s_bgSaving.load() && (MQGetTickCount64() - s_dirtyTime >= DEBOUNCE_MS))
	{
		s_dirty = false;
		if (!s_pConfig)
			return;

		// Snapshot data for the background thread
		HealthBarConfig configSnap = *s_pConfig;
		std::unordered_set<int> blSnap;
		if (s_pBlacklist)
			blSnap = *s_pBlacklist;

		s_bgSaving.store(true);
		std::thread([configSnap = std::move(configSnap), blSnap = std::move(blSnap)]() {
			SaveGlobalConfig(configSnap);
			for (int i = 0; i < (int)UnitType::Count; i++)
				SaveProfile(ProfileSectionName((UnitType)i), configSnap.profiles[i]);
			if (!blSnap.empty())
			{
				WritePrivateProfileStringA("BuffBlacklist", nullptr, nullptr, INIFileName);
				WritePrivateProfileInt("BuffBlacklist", "Count", (int)blSnap.size(), INIFileName);
				int idx = 0;
				for (int id : blSnap)
				{
					char key[32];
					snprintf(key, sizeof(key), "Spell%d", idx++);
					WritePrivateProfileInt("BuffBlacklist", key, id, INIFileName);
				}
			}
			s_bgSaving.store(false);
		}).detach();
	}
}

void HBConfig::FlushNow()
{
	// Wait for any in-flight background save to finish
	while (s_bgSaving.load())
		Sleep(1);

	// Only save if there are pending unsaved changes
	if (s_dirty && s_pConfig)
	{
		SaveConfig(*s_pConfig);
		s_dirty = false;
	}
}
