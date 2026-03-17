#pragma once

#include <cstdint>
#include <unordered_set>

namespace eqlib { class PlayerClient; class CTextureAnimation; }

//----------------------------------------------------------------------------
// Anchor point system
//----------------------------------------------------------------------------

enum class AnchorPoint
{
	TopLeft,    Top,    TopRight,
	Left,       Center, Right,
	BottomLeft, Bottom, BottomRight,
	Count
};

inline void ResolveAnchor(AnchorPoint anchor, float cx, float cy, float w, float h,
                          float& outX, float& outY)
{
	float halfW = w * 0.5f;
	float halfH = h * 0.5f;

	switch (anchor)
	{
	case AnchorPoint::TopLeft:     outX = cx - halfW; outY = cy - halfH; break;
	case AnchorPoint::Top:         outX = cx;         outY = cy - halfH; break;
	case AnchorPoint::TopRight:    outX = cx + halfW; outY = cy - halfH; break;
	case AnchorPoint::Left:        outX = cx - halfW; outY = cy;         break;
	case AnchorPoint::Center:      outX = cx;         outY = cy;         break;
	case AnchorPoint::Right:       outX = cx + halfW; outY = cy;         break;
	case AnchorPoint::BottomLeft:  outX = cx - halfW; outY = cy + halfH; break;
	case AnchorPoint::Bottom:      outX = cx;         outY = cy + halfH; break;
	case AnchorPoint::BottomRight: outX = cx + halfW; outY = cy + halfH; break;
	default:                       outX = cx;         outY = cy;         break;
	}
}

//----------------------------------------------------------------------------
// Unit classification
//----------------------------------------------------------------------------

enum class UnitType : int
{
	Player = 0,
	Group,
	NPC,
	NamedNPC,
	Pet,
	Mercenary,
	Count
};

inline const char* UnitTypeName(UnitType t)
{
	switch (t)
	{
	case UnitType::Player:    return "Player";
	case UnitType::Group:     return "Group";
	case UnitType::NPC:       return "NPC";
	case UnitType::NamedNPC:  return "Named NPC";
	case UnitType::Pet:       return "Pet";
	case UnitType::Mercenary: return "Mercenary";
	default:                  return "Unknown";
	}
}

//----------------------------------------------------------------------------
// Text layer system
//----------------------------------------------------------------------------

static constexpr int MAX_TEXT_LAYERS = 4;

enum class TextColorMode : int { Custom = 0, HpBased, ClassColor, White };
enum class TextStyle : int { Outline = 0, Shadow, Plain };

// Font indices: 0=Default, 1=Large, 2=Console, 3+=EQ Font IDs
enum class FontChoice : int { Default = 0, Large, Console, EQFont0 };

struct TextLayer
{
	bool  enabled        = false;
	char  formatString[128] = "";     // e.g. "{Name}", "{HP}%", "{Lvl} {Class}"
	int   anchor         = (int)AnchorPoint::Center;
	float offsetX        = 0.0f;
	float offsetY        = 0.0f;
	float fontSize       = 0.0f;      // 0 = auto-scale from bar height
	float fontScale      = 1.0f;      // multiplier for auto-scale mode
	int   fontIndex      = 0;         // 0=Default, 1=Large, 2=Console, 3+=EQ Fonts
	int   colorMode      = (int)TextColorMode::Custom;
	float color[4]       = {1.f, 1.f, 1.f, 1.f}; // RGBA for Custom mode
	int   style          = (int)TextStyle::Outline;
};

//----------------------------------------------------------------------------
// Buff filter configuration (per-profile)
//----------------------------------------------------------------------------

struct BuffFilterConfig
{
	int mode = 0;  // 0=All, 1=WhitelistOnly, 2=BanList, 3=MineOnly
};

//----------------------------------------------------------------------------
// Per-profile buff list storage (whitelist + banlist sets)
//----------------------------------------------------------------------------

struct ProfileBuffLists
{
	std::unordered_set<int> whitelist;
	std::unordered_set<int> banlist;
};

//----------------------------------------------------------------------------
// Per-unit-type visual profile
//----------------------------------------------------------------------------

struct UnitProfile
{
	bool  Enabled         = true;
	bool  ShowHealthBar   = true;   // false = hide HP bar but still show text/cast/buffs

	// Bar dimensions
	bool  AutoWidth       = true;
	float CharWidthScale  = 1.0f;
	float BarHeightScale  = 0.50f;
	int   BarWidth        = 60;
	int   BarHeight       = 6;
	int   MinBarWidth     = 40;
	int   MaxBarWidth     = 250;
	int   MinBarHeight    = 4;
	bool  ScaleMinWidthWithZoom = true;  // boost MinBarWidth when camera is close

	// Combat mode dimensions
	bool  EnableCombatMode     = false;
	float CombatCharWidthScale = 1.2f;
	float CombatBarHeightScale = 0.65f;
	int   CombatBarWidth       = 80;
	int   CombatBarHeight      = 8;

	// Appearance
	int   BorderSize      = 1;
	float Opacity         = 0.9f;
	float BgOpacity       = 0.8f;
	bool  UseGradientFill = false;

	// Color priority
	int   ColorPriority    = 0;   // 0=HPThreshold, 1=Reaction, 2=ClassColor, 3=Custom
	float ColorCustom[3]   = { 0.2f, 0.6f, 0.9f };   // solid color for Custom mode

	// HP thresholds
	float HighThreshold   = 0.75f;
	float LowThreshold    = 0.25f;

	// HP lerp animation
	bool  EnableHpLerp    = true;
	float HpLerpSpeed     = 3.0f;   // units per second (higher = faster)

	// Health cutoff indicators
	bool  ShowCutoffMarkers   = false;
	int   NumCutoffMarkers    = 1;       // 1-3 markers
	float CutoffThresholds[3] = { 0.50f, 0.25f, 0.10f };
	float CutoffMarkerColor[4] = { 1.0f, 1.0f, 1.0f, 0.6f };  // RGBA

	// Execute marker
	bool  ShowExecuteMarker    = false;
	float ExecuteThreshold     = 0.20f;
	float ExecuteMarkerColor[4] = { 1.0f, 0.2f, 0.2f, 0.8f };

	// Colors
	float ColorHigh[3]    = { 0.0f, 0.9f, 0.0f };
	float ColorMid[3]     = { 0.9f, 0.9f, 0.0f };
	float ColorLow[3]     = { 0.9f, 0.0f, 0.0f };
	float ColorBg[3]      = { 0.15f, 0.15f, 0.15f };
	float ColorBorder[3]  = { 0.0f, 0.0f, 0.0f };

	// Text layers (replaces old ShowHpPct/ShowName/ShowLevel)
	TextLayer textLayers[MAX_TEXT_LAYERS];

	// Target marker
	bool  ShowTargetMarker = true;
	int   TargetMarkerAnchor = (int)AnchorPoint::Bottom;
	float TargetMarkerOffsetX = 0.0f;
	float TargetMarkerOffsetY = 2.0f;
	int   TargetMarkerStyle     = 0;   // 0=Diamond, 1=Arrows, 2=Glow, 3=Brackets, 4=Underline
	float TargetMarkerColor[4]  = { 1.0f, 1.0f, 1.0f, 1.0f };  // RGBA
	float TargetMarkerSize      = 1.0f; // multiplier

	// Buff icons
	bool  ShowBuffs       = false;
	int   BuffAnchor      = (int)AnchorPoint::Bottom;
	float BuffOffsetX     = 0.0f;
	float BuffOffsetY     = 4.0f;
	int   BuffIconSize    = 20;
	int   MaxBuffIcons    = 16;
	BuffFilterConfig buffFilter;
	bool  BuffLogEnabled  = false;   // log newly seen buffs to file

	// Nameplate color override (applied to EQ's native name sprite)
	int   NameplateColorMode = 0;   // 0=Default(EQ), 1-11=presets, 12=Custom
	float NameplateCustomColor[3] = { 1.0f, 1.0f, 1.0f };

	// Cast bar
	bool  ShowCastBar     = false;
	int   CastBarAnchor   = (int)AnchorPoint::Bottom;
	float CastBarOffsetX  = 0.0f;
	float CastBarOffsetY  = 2.0f;
	int   CastBarHeight   = 4;
	float CastBarColorNormal[3]  = { 0.90f, 0.59f, 0.12f };  // orange
	float CastBarColorInterrupt[3] = { 0.90f, 0.10f, 0.10f }; // red
	float CastBarColorUninterruptible[3] = { 0.20f, 0.60f, 0.90f }; // blue
	bool  CastBarShowIcon        = true;
	float CastBarBgOpacity       = 0.8f;
};

//----------------------------------------------------------------------------
// Global config
//----------------------------------------------------------------------------

struct ActorsConfig
{
	bool  enabled        = false;  // off by default
	int   sendIntervalMs = 250;
	int   buffIntervalMs = 2000;   // resend buffs even if unchanged
	int   stalenessMs    = 5000;   // ignore data older than this
	bool  shareHp        = true;
	bool  shareBuffs     = true;
	bool  shareCast      = true;
};

struct GlobalConfig
{
	bool  Enabled         = true;
	int   AnchorMode      = 3;     // 0=RectTop, 1=RectCenter, 2=RectBottom, 3=TextBottom
	float VerticalOffset  = 0.0f;
	bool  ShowPlayer      = true;
	bool  ShowTarget      = true;
	bool  ShowGroup       = true;
	bool  ShowXTarget     = true;
	bool  SuppressNativeNames = false;
	int   SuppressionMode    = 0;     // 0=SpaceText, 1=SetVisible, 2=Tint
	float ReactionFriendlyColor[3] = { 0.2f, 0.8f, 0.2f };
	float ReactionNeutralColor[3]  = { 0.8f, 0.8f, 0.2f };
	float ReactionHostileColor[3]  = { 0.8f, 0.2f, 0.2f };
	bool  EnableStacking  = true;
	float StackPadding    = 20.0f;  // extra vertical gap between stacked plates
	float StackLerpSpeed  = 6.0f;   // how fast bars drift to stacked positions (higher = faster)
	ActorsConfig actors;
};

//----------------------------------------------------------------------------
// Main config container
//----------------------------------------------------------------------------

struct HealthBarConfig
{
	GlobalConfig global;
	UnitProfile  profiles[(int)UnitType::Count];

	const UnitProfile& GetProfile(UnitType t) const
	{
		int idx = (int)t;
		if (idx < 0 || idx >= (int)UnitType::Count) idx = (int)UnitType::NPC;
		return profiles[idx];
	}

	UnitProfile& GetProfileMut(UnitType t)
	{
		int idx = (int)t;
		if (idx < 0 || idx >= (int)UnitType::Count) idx = (int)UnitType::NPC;
		return profiles[idx];
	}
};

//----------------------------------------------------------------------------
// Buff / Cast info
//----------------------------------------------------------------------------

static constexpr int MAX_BUFF_DISPLAY = 32;

struct BuffIconInfo
{
	int   spellId;
	int   spellIcon;
	bool  isBeneficial;
	float remainSec;       // seconds remaining, <0 = permanent
	float totalSec;        // total buff duration seconds, <0 = permanent
	char  spellName[64];
	CTextureAnimation* pIcon = nullptr; // pre-configured icon from EQ window (valid this frame only)
};

struct CastInfo
{
	bool  isCasting;
	int   spellId;
	float progress;   // 0..1
	char  spellName[64];
	bool  wasInterrupted;
	bool  isUninterruptible;
	float interruptFlashTimer;   // counts down from 0.5, pulsing alpha
};

//----------------------------------------------------------------------------
// BarEntry - per-spawn data collected each frame
//----------------------------------------------------------------------------

struct BarEntry
{
	// Screen position + size
	float screenX;
	float screenY;
	float screenWidth;
	float screenHeight;
	float depthZ;          // 0 = near camera, 1 = far — for inter-bar depth occlusion

	// HP
	float hpPct;
	float displayHpPct;   // lerped value used for rendering

	// Visibility
	bool      showHealthBar;   // false = skip D3D11 bar geometry, still render overlays

	// Identity
	bool      isTarget;
	char      displayName[64];
	UnitType  unitType;
	int       spawnID;
	int       level;
	int       classId;       // EQClass enum value
	int       raceId;        // EQRace enum value
	char      className[4];  // 3-letter code + null, e.g. "WAR"
	char      surname[32];
	char      title[80];
	char      guildName[64];
	eqlib::PlayerClient* pSpawn;   // valid only during current frame

	// Resolved visual params (from profile)
	float fillR, fillG, fillB;
	float bgR, bgG, bgB;
	float borderR, borderG, borderB;
	float fillOpacity;
	float bgOpacity;
	int   borderSize;

	// Gradient
	bool  useGradient;
	float gradientR0, gradientG0, gradientB0;  // left edge (Low color)
	float gradientR1, gradientG1, gradientB1;  // right edge (High color)

	// Buffs
	int          buffCount;
	BuffIconInfo buffs[MAX_BUFF_DISPLAY];

	// Casting
	CastInfo     castInfo;

	// CC State
	bool         isMezzed;        // PlayerState & 0x20 (Stunned/Mezzed)
	bool         ccStateChanged;  // true on frame where mez state transitioned
};

//----------------------------------------------------------------------------
// Actors IPC wire format
//----------------------------------------------------------------------------

static constexpr uint32_t HB_WIRE_MAGIC   = 0x48425243; // "HBRC"
static constexpr uint8_t  HB_WIRE_VERSION = 1;

#pragma pack(push, 1)
struct WireHeader
{
	uint32_t magic;
	uint8_t  version;
	uint8_t  flags;           // bit 0: has buffs, bit 1: has cast
	char     charName[64];
	char     serverName[32];
	char     zoneName[64];
	float    hpPct;
	int      level;
	int      classId;
	uint8_t  buffCount;
};

struct WireBuff
{
	int32_t  spellId;
	int32_t  spellIcon;
	uint8_t  isBeneficial;
	float    remainSec;
	float    totalSec;
	char     spellName[64];
};

struct WireCast
{
	uint8_t  isCasting;
	int32_t  spellId;
	uint32_t castTimeMs;      // haste-adjusted total cast time in ms
	char     spellName[64];
};
#pragma pack(pop)

//----------------------------------------------------------------------------
// Remote character data (received via actors IPC)
//----------------------------------------------------------------------------

struct RemoteBuffInfo
{
	int   spellId;
	int   spellIcon;
	bool  isBeneficial;
	float remainSec;
	float totalSec;
	char  spellName[64];
};

struct RemoteCastInfo
{
	bool     isCasting   = false;
	int      spellId     = -1;
	uint32_t castTimeMs  = 0;       // total haste-adjusted cast time
	uint64_t castStartTime = 0;     // local timestamp when we first saw this cast
	char     spellName[64] = {};
};

struct RemoteCharData
{
	char           charName[64]   = {};
	char           serverName[32] = {};
	char           zoneName[64]   = {};
	float          hpPct          = 1.0f;
	int            level          = 0;
	int            classId        = 0;

	int            buffCount      = 0;
	RemoteBuffInfo buffs[MAX_BUFF_DISPLAY] = {};

	RemoteCastInfo castInfo;

	uint64_t       lastUpdateTime = 0;
	uint64_t       buffUpdateTime = 0;
};

// Cached nameplate dimensions for suppression
struct CachedNameDims { float width; float height; };
