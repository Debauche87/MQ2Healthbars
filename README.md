# MQ2HealthBars

A MacroQuest plugin that renders health bars, cast bars, buff icons, and target markers above spawns using DX11 overlay rendering.

## Features

- **Health bars** above PCs, NPCs, pets, mercs, group members, and named mobs
- **Per-unit-type profiles** — separate size, color, and behavior settings for each category (Player, Group, NPC, Named NPC, Pet, Mercenary)
- **Cast bars** with interrupt detection and uninterruptible spell indicators
- **Buff icons** with whitelist/banlist filtering, duration tracking, and optional buff logging
- **Target markers** — diamond, arrows, glow, brackets, or underline styles
- **HP cutoff and execute markers** for visual threshold indicators
- **Text layers** — up to 4 configurable text overlays per profile with format strings (`{Name}`, `{HP}%`, `{Lvl} {Class}`, etc.)
- **HP lerp animation** — smooth health bar transitions
- **Overlap stacking** — bars that overlap on screen are automatically repositioned with smooth lerp
- **Nameplate suppression** — optionally hide EQ's native nameplates for spawns with health bars
- **Nameplate color override** — recolor EQ's native name sprites per unit type
- **Actors IPC** — share HP, buffs, and cast info across MQ instances via the MQ Actor system
- **Combat mode** — separate bar dimensions when in combat
- **Auto-width** — bar width scales with the spawn's on-screen character width
- **Color modes** — HP threshold, reaction (con color), class color, or custom per profile
- **ImGui settings panel** — full configuration UI accessible via `/healthbars settings`

## Commands

| Command | Description |
|---------|-------------|
| `/healthbars` | Toggle health bars on/off |
| `/healthbars settings` | Open the ImGui settings panel |
| `/healthbars reload` | Reload configuration from INI |

## Configuration

Settings are stored in `MQ2HealthBars.ini` using the standard MQ config path. The ImGui settings panel provides full access to all options — profiles, text layers, buff filters, colors, anchoring, and actors IPC.

## Architecture

| File | Purpose |
|------|---------|
| `MQ2HealthBars.cpp` | Plugin entry point, render callback, command handlers |
| `MQ2HealthBars.h` | Shared types: `UnitProfile`, `BarEntry`, `TextLayer`, wire format |
| `HealthBarRenderer.cpp/h` | DX11 geometry rendering (bars, gradients, borders) |
| `HBDataCollection.cpp/h` | Per-frame spawn collection, HP lerp, stacking resolution |
| `HBConfig.cpp/h` | INI load/save for all profiles and global settings |
| `HBImGuiOverlay.cpp/h` | ImGui draw pass: text layers, buff icons, cast bars, markers |
| `HBSettingsPanel.cpp/h` | ImGui settings window UI |
| `HBActors.cpp/h` | MQ Actor IPC for cross-instance HP/buff/cast sharing |
| `HBNameplate.cpp/h` | EQ nameplate suppression and color override hooks |

## Requirements

- MacroQuest (Next) with DX11 rendering support
- EQ live or TLP server
