#include <mq/Plugin.h>
#include <eqlib/graphics/CameraInterface.h>
#include <algorithm>
#include "MQ2HealthBars.h"
#include "HealthBarRenderer.h"
#include "HBConfig.h"
#include "HBDataCollection.h"
#include "HBImGuiOverlay.h"
#include "HBSettingsPanel.h"
#include "HBActors.h"
#include "HBNameplate.h"

PreSetup("MQ2HealthBars");
PLUGIN_VERSION(2.0);

//----------------------------------------------------------------------------
// Shared state
//----------------------------------------------------------------------------

static HealthBarConfig          g_config;
static HealthBarRenderer        g_renderer;
static bool                     g_initialized = false;
static int                      g_renderCallbacksId = -1;
static std::vector<BarEntry>    g_lastBars;
static std::unordered_set<int>  g_buffBlacklist;
static ProfileBuffLists         g_profileBuffLists[(int)UnitType::Count];
static std::unordered_set<int>  g_loggedSpells;  // track already-logged spell IDs for buff log

// Per-frame tracking
static std::unordered_set<PlayerClient*> g_renderedBarSpawns;
static std::unordered_set<int>           g_suppressedSpawnIDs;
static std::unordered_map<int, CachedNameDims> g_cachedNameDims;
static std::unordered_map<int, CastTracker>    g_castTrackers;
static std::unordered_map<int, CTextureAnimation*> g_iconCache;
static std::unordered_map<int, float> g_hpLerpState;
static std::unordered_map<int, float> g_stackOffsets;  // per-spawn lerped stacking Y offset
static ULONGLONG g_lastFrameTime = 0;

//----------------------------------------------------------------------------
// Render callback (D3D11 bar geometry)
//----------------------------------------------------------------------------

static void RenderCallback()
{
	if (!g_config.global.Enabled)
		return;
	if (!pDisplay || !pDisplay->pCamera)
		return;

	g_renderedBarSpawns.clear();

	ULONGLONG now = MQGetTickCount64();
	float deltaTime = (g_lastFrameTime > 0) ? (now - g_lastFrameTime) / 1000.0f : 0.016f;
	deltaTime = std::clamp(deltaTime, 0.001f, 0.1f);
	g_lastFrameTime = now;

	std::vector<BarEntry> bars;
	HBDataCollection::CollectBars(bars, g_config, g_suppressedSpawnIDs,
		g_cachedNameDims, g_renderedBarSpawns, g_buffBlacklist,
		HBActors::GetRemoteData(), g_castTrackers,
		g_hpLerpState, deltaTime,
		g_profileBuffLists, &g_loggedSpells);
	g_lastBars = std::move(bars);

	// Remove spawns with hidden HP bars from the rendered set so their
	// native nameplates aren't suppressed.
	for (const auto& bar : g_lastBars)
	{
		if (!bar.showHealthBar && bar.pSpawn)
			g_renderedBarSpawns.erase(bar.pSpawn);
	}

	if (g_config.global.EnableStacking && g_lastBars.size() > 1)
		HBDataCollection::ResolveStacking(g_lastBars, g_config.global.StackPadding,
			g_stackOffsets, deltaTime, g_config.global.StackLerpSpeed);

	// Compute depthZ for depth-based inter-bar occlusion
	if (pDisplay && pDisplay->pCamera && g_lastBars.size() > 1)
	{
		CVector3 camPos;
		pDisplay->pCamera->GetPosition(&camPos);

		float maxDist = 1.0f;
		for (auto& bar : g_lastBars)
		{
			if (bar.pSpawn)
			{
				float dx = bar.pSpawn->Y - camPos.X;
				float dy = bar.pSpawn->X - camPos.Y;
				float dz = bar.pSpawn->Z - camPos.Z;
				bar.depthZ = sqrtf(dx * dx + dy * dy + dz * dz);
			}
			else
				bar.depthZ = 9999.0f;
			if (bar.depthZ > maxDist) maxDist = bar.depthZ;
		}
		float invMax = 1.0f / maxDist;
		for (auto& bar : g_lastBars)
			bar.depthZ *= invMax;

		// Sort near-to-far: near bars draw first and write depth,
		// far bars fail depth test at overlapping pixels
		std::sort(g_lastBars.begin(), g_lastBars.end(),
			[](const BarEntry& a, const BarEntry& b) { return a.depthZ < b.depthZ; });
	}

	if (g_initialized && !g_lastBars.empty() && pDisplay && pDisplay->pCamera)
	{
		float screenW = (float)pDisplay->pCamera->GetRenderBufferWidth();
		float screenH = (float)pDisplay->pCamera->GetRenderBufferHeight();
		g_renderer.DrawBars(g_lastBars, screenW, screenH);

		// ProjectWorldCoordinatesToScreen returns coords relative to the 3D
		// viewport, which may be offset within the backbuffer (e.g. by 217px).
		// D3D11 handles this via the viewport transform, but ImGui draws in
		// window-local coords.  Shift bar entries by the viewport offset so
		// ImGui renders in the correct position.
		D3D11_VIEWPORT vp = {};
		UINT numVP = 1;
		if (auto* ctx = g_renderer.GetContext())
			ctx->RSGetViewports(&numVP, &vp);

		if (vp.TopLeftX != 0.0f || vp.TopLeftY != 0.0f)
		{
			for (auto& bar : g_lastBars)
			{
				bar.screenX += vp.TopLeftX;
				bar.screenY += vp.TopLeftY;
			}
		}
	}
}

//----------------------------------------------------------------------------
// Settings panel wrapper
//----------------------------------------------------------------------------

static void ActorsRegisterWrapper()   { HBActors::Register(g_config); }
static void ActorsUnregisterWrapper() { HBActors::Unregister(); }

static void DrawSettingsPanel()
{
	bool actorRegistered = HBActors::IsRegistered();
	HBSettingsPanel::DrawSettingsPanel(g_config, g_buffBlacklist,
		g_profileBuffLists,
		HBActors::GetRemoteData(), actorRegistered,
		ActorsRegisterWrapper, ActorsUnregisterWrapper);
}

//----------------------------------------------------------------------------
// Camera distance override
//----------------------------------------------------------------------------

// Addresses resolved from eqlib — auto-update each patch
static float* s_pZoomCap = nullptr;     // ProcessCameraZoom scroll wheel cap (default 53.0)
static float* s_pMaxCamDist = nullptr;  // hard cap used by all camera modes (default 200.0)

static void InitCameraPointers()
{
	if (!s_pZoomCap)
		s_pZoomCap = (float*)eqlib::FixEQGameOffset(__gfMaxZoomCameraDistance_x);
	if (!s_pMaxCamDist)
		s_pMaxCamDist = (float*)eqlib::FixEQGameOffset(__gfMaxCameraDistance_x);
}

static constexpr float DEFAULT_ZOOM_CAP    = 53.0f;
static constexpr float DEFAULT_MAX_CAM     = 200.0f;

static void WriteFloat(float* addr, float value)
{
	DWORD oldProtect = 0;
	if (VirtualProtect(addr, sizeof(float), PAGE_EXECUTE_READWRITE, &oldProtect))
	{
		*addr = value;
		VirtualProtect(addr, sizeof(float), oldProtect, &oldProtect);
	}
}

static void ApplyCameraDistance(float dist)
{
	InitCameraPointers();
	if (s_pZoomCap) WriteFloat(s_pZoomCap, dist);
	if (s_pMaxCamDist && dist > *s_pMaxCamDist)
		WriteFloat(s_pMaxCamDist, dist + 50.0f);
}

static void ResetCameraDistance()
{
	InitCameraPointers();
	if (s_pZoomCap) WriteFloat(s_pZoomCap, DEFAULT_ZOOM_CAP);
	if (s_pMaxCamDist) WriteFloat(s_pMaxCamDist, DEFAULT_MAX_CAM);
}

static void CamDistCmd(PlayerClient* pChar, const char* szLine)
{
	char arg[MAX_STRING] = {};
	GetArg(arg, szLine, 1);

	InitCameraPointers();

	if (!arg[0])
	{
		float zoomCap = s_pZoomCap ? *s_pZoomCap : 0.0f;
		float maxCam = s_pMaxCamDist ? *s_pMaxCamDist : 0.0f;
		WriteChatf("\ag[MQ2HealthBars]\ax Camera zoom cap: \ay%.0f\ax  Hard cap: \ay%.0f\ax  (defaults: %.0f / %.0f)",
			zoomCap, maxCam, DEFAULT_ZOOM_CAP, DEFAULT_MAX_CAM);
		return;
	}

	if (!_stricmp(arg, "reset"))
	{
		ResetCameraDistance();
		WriteChatf("\ag[MQ2HealthBars]\ax Camera distance reset to defaults (%.0f / %.0f)",
			DEFAULT_ZOOM_CAP, DEFAULT_MAX_CAM);
		WritePrivateProfileFloat("Global", "CameraDistance", 0.0f, INIFileName);
		return;
	}

	float val = (float)atof(arg);
	if (val < 10.0f || val > 500.0f)
	{
		WriteChatf("\ar[MQ2HealthBars]\ax Usage: /camdist <10-500> | reset");
		return;
	}

	ApplyCameraDistance(val);
	WritePrivateProfileFloat("Global", "CameraDistance", val, INIFileName);
	WriteChatf("\ag[MQ2HealthBars]\ax Camera zoom cap set to \ay%.0f\ax", val);
}

//----------------------------------------------------------------------------
// Command handler
//----------------------------------------------------------------------------

static void HealthBarsCmd(PlayerClient* pChar, const char* szLine)
{
	char arg[MAX_STRING] = {};
	GetArg(arg, szLine, 1);

	if (!_stricmp(arg, "on"))
		g_config.global.Enabled = true;
	else if (!_stricmp(arg, "off"))
		g_config.global.Enabled = false;
	else if (!_stricmp(arg, "settings"))
	{
		DoCommand(pChar, "/mqsettings plugins/HealthBars");
		return;
	}
	else if (!_stricmp(arg, "blacklist"))
	{
		char sub[MAX_STRING] = {};
		GetArg(sub, szLine, 2);

		if (!_stricmp(sub, "add"))
		{
			char idStr[MAX_STRING] = {};
			GetArg(idStr, szLine, 3);
			int id = atoi(idStr);
			if (id > 0)
			{
				g_buffBlacklist.insert(id);
				HBConfig::SaveBuffBlacklist(g_buffBlacklist);
				const char* name = GetSpellNameByID(id);
				WriteChatf("\ag[MQ2HealthBars]\ax Blacklisted spell %d (%s)", id, name ? name : "Unknown");
			}
			else
				WriteChatf("\ar[MQ2HealthBars]\ax Usage: /healthbars blacklist add <spellID>");
		}
		else if (!_stricmp(sub, "remove"))
		{
			char idStr[MAX_STRING] = {};
			GetArg(idStr, szLine, 3);
			int id = atoi(idStr);
			if (g_buffBlacklist.erase(id))
			{
				HBConfig::SaveBuffBlacklist(g_buffBlacklist);
				WriteChatf("\ag[MQ2HealthBars]\ax Removed spell %d from blacklist", id);
			}
			else
				WriteChatf("\ar[MQ2HealthBars]\ax Spell %d not in blacklist", id);
		}
		else if (!_stricmp(sub, "list"))
		{
			WriteChatf("\ag[MQ2HealthBars]\ax Blacklist (%d spells):", (int)g_buffBlacklist.size());
			for (int id : g_buffBlacklist)
			{
				const char* name = GetSpellNameByID(id);
				WriteChatf("  %d: %s", id, name ? name : "Unknown");
			}
		}
		else if (!_stricmp(sub, "clear"))
		{
			g_buffBlacklist.clear();
			HBConfig::SaveBuffBlacklist(g_buffBlacklist);
			WriteChatf("\ag[MQ2HealthBars]\ax Blacklist cleared");
		}
		else
			WriteChatf("\ar[MQ2HealthBars]\ax Usage: /healthbars blacklist add|remove|list|clear");
		return;
	}
	else if (!_stricmp(arg, "actors"))
	{
		g_config.global.actors.enabled = !g_config.global.actors.enabled;
		if (g_config.global.actors.enabled)
			HBActors::Register(g_config);
		else
			HBActors::Unregister();
		WriteChatf("\ag[MQ2HealthBars]\ax Actors IPC %s",
			g_config.global.actors.enabled ? "enabled" : "disabled");
		HBConfig::SaveConfig(g_config);
		return;
	}
	else if (!_stricmp(arg, "debug"))
	{
		PlayerClient* t = pTarget;
		if (!t) { WriteChatf("\ar[MQ2HealthBars]\ax No target"); return; }

		bool isGrp = false;
		if (pLocalPC && pLocalPC->Group)
		{
			for (int i = 0; i < MAX_GROUP_SIZE; i++)
			{
				CGroupMember* m = pLocalPC->Group->GetGroupMember(i);
				if (m && m->pPlayer == t) { isGrp = true; break; }
			}
		}

		UnitType ut = HBDataCollection::ClassifySpawn(t, isGrp);
		WriteChatf("\ag[MQ2HealthBars]\ax Debug: %s", t->Name);
		WriteChatf("  UnitType: %s  Level: %d  SpawnID: %d", UnitTypeName(ut), t->Level, t->SpawnID);
		WriteChatf("  Type=%d  Mercenary=%d  MasterID=%d", t->Type, t->Mercenary, t->MasterID);

		DWORD buffCount = GetCachedBuffCount(t);
		WriteChatf("  CachedBuffs: %d", buffCount);

		if (t->CastingData.IsCasting())
		{
			EQ_Spell* pSpell = GetSpellByID(t->CastingData.SpellID);
			WriteChatf("  Casting: %s (ID %d)", pSpell ? pSpell->Name : "Unknown", t->CastingData.SpellID);
		}

		WriteChatf("  Spawn XYZ: %.1f, %.1f, %.1f", t->X, t->Y, t->Z);

		CActorInterface* pActor = t->GetActor();
		if (pActor)
		{
			uintptr_t wp = *(uintptr_t*)((uintptr_t)pActor + 0x2F0);
			if (wp)
			{
				float wx = *(float*)(wp + 0x98);
				float wy = *(float*)(wp + 0x9C);
				float wz = *(float*)(wp + 0xA0);
				WriteChatf("  Wrapper XYZ: %.1f, %.1f, %.1f", wx, wy, wz);

				int left   = *(int*)(wp + 0x1C);
				int top    = *(int*)(wp + 0x20);
				int right  = *(int*)(wp + 0x24);
				int bottom = *(int*)(wp + 0x28);
				WriteChatf("  NameRect: L=%d T=%d R=%d B=%d (%dx%d)",
					left, top, right, bottom, right - left, bottom - top);
			}
			else
				WriteChatf("  Wrapper: NULL");
		}
		else
			WriteChatf("  Actor: NULL");

		if (pDisplay && pDisplay->pCamera)
		{
			CVector3 camPos;
			pDisplay->pCamera->GetPosition(&camPos);
			WriteChatf("  Camera XYZ: %.1f, %.1f, %.1f  Heading: %.2f",
				camPos.X, camPos.Y, camPos.Z, pDisplay->pCamera->GetHeading());
		}
		return;
	}
	else
		g_config.global.Enabled = !g_config.global.Enabled;

	WriteChatf("\ag[MQ2HealthBars]\ax Health bars %s", g_config.global.Enabled ? "enabled" : "disabled");
	HBConfig::SaveConfig(g_config);
}

//----------------------------------------------------------------------------
// Plugin lifecycle
//----------------------------------------------------------------------------

static void LoadAllProfileBuffLists()
{
	for (int i = 0; i < (int)UnitType::Count; i++)
		HBConfig::LoadProfileBuffLists((UnitType)i, g_profileBuffLists[i].whitelist, g_profileBuffLists[i].banlist);
}

PLUGIN_API void InitializePlugin()
{
	AddCommand("/healthbars", HealthBarsCmd);
	AddCommand("/camdist", CamDistCmd);
	AddSettingsPanel("plugins/HealthBars", DrawSettingsPanel);

	if (gpD3D11Device)
	{
		if (g_renderer.Initialize(gpD3D11Device))
		{
			g_initialized = true;
			WriteChatf("\ag[MQ2HealthBars]\ax DX11 renderer initialized OK");
		}
		else
		{
			WriteChatf("\ar[MQ2HealthBars]\ax DX11 renderer init FAILED");
		}
	}

	MQRenderCallbacks cbs;
	cbs.GraphicsSceneRender = RenderCallback;
	g_renderCallbacksId = AddRenderCallbacks(cbs);

	HBConfig::LoadConfig(g_config);
	HBConfig::LoadBuffBlacklist(g_buffBlacklist);
	LoadAllProfileBuffLists();
	HBImGuiOverlay::AcquireSpellIconAnim();
	HBActors::Register(g_config);
}

PLUGIN_API void ShutdownPlugin()
{
	g_suppressedSpawnIDs.clear();
	g_cachedNameDims.clear();

	HBActors::Unregister();

	if (g_renderCallbacksId >= 0)
	{
		RemoveRenderCallbacks(g_renderCallbacksId);
		g_renderCallbacksId = -1;
	}

	RemoveSettingsPanel("plugins/HealthBars");
	RemoveCommand("/camdist");
	RemoveCommand("/healthbars");
	HBConfig::FlushNow();
	HBImGuiOverlay::ReleaseSpellIconAnim(g_iconCache);

	if (g_initialized)
	{
		g_renderer.Shutdown();
		g_initialized = false;
	}
}

PLUGIN_API void SetGameState(int GameState)
{
	if (GameState == GAMESTATE_INGAME)
	{
		HBConfig::LoadConfig(g_config);
		HBConfig::LoadBuffBlacklist(g_buffBlacklist);
		LoadAllProfileBuffLists();
		g_loggedSpells.clear();
		HBImGuiOverlay::AcquireSpellIconAnim();
		if (g_config.global.actors.enabled && !HBActors::IsRegistered())
			HBActors::Register(g_config);

		// Restore saved camera distance override
		float savedCamDist = GetPrivateProfileFloat("Global", "CameraDistance", 0.0f, INIFileName);
		if (savedCamDist >= 10.0f)
			ApplyCameraDistance(savedCamDist);

		if (!g_initialized && gpD3D11Device)
		{
			if (g_renderer.Initialize(gpD3D11Device))
				g_initialized = true;
		}
	}
}

PLUGIN_API void OnPulse()
{
	HBConfig::FlushIfDirty();

	if (g_config.global.SuppressNativeNames && g_config.global.Enabled)
		HBNameplate::SuppressNameplates(g_renderedBarSpawns, g_suppressedSpawnIDs, g_config.global.SuppressionMode);
	else if (!g_suppressedSpawnIDs.empty())
		HBNameplate::ClearSuppression(g_suppressedSpawnIDs, g_config.global.SuppressionMode);

	// Apply nameplate color overrides (works whether suppression is on or off)
	if (g_config.global.Enabled && !g_lastBars.empty())
		HBNameplate::ApplyNameplateColors(g_lastBars, g_config);

	HBActors::OnPulse(g_config);
}

PLUGIN_API void OnUpdateImGui()
{
	HBImGuiOverlay::Draw(g_lastBars, g_config, g_iconCache);
}

PLUGIN_API void OnCleanUI()
{
	// Clear all stale spawn pointers before zone transition destroys spawns
	g_lastBars.clear();
	g_renderedBarSpawns.clear();
	g_suppressedSpawnIDs.clear();
	g_cachedNameDims.clear();
	g_castTrackers.clear();
	g_hpLerpState.clear();
	g_stackOffsets.clear();

	HBImGuiOverlay::ReleaseSpellIconAnim(g_iconCache);

	if (g_initialized)
	{
		g_renderer.Shutdown();
		g_initialized = false;
	}
}

PLUGIN_API void OnReloadUI()
{
	HBImGuiOverlay::AcquireSpellIconAnim();

	if (!g_initialized && gpD3D11Device)
	{
		if (g_renderer.Initialize(gpD3D11Device))
			g_initialized = true;
	}
}
