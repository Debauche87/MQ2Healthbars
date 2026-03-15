#include <mq/Plugin.h>
#include "HBSettingsPanel.h"
#include "HBConfig.h"
#include "HBNameplate.h"
#include <imgui/imgui.h>

using namespace eqlib;

//----------------------------------------------------------------------------
// Helpers
//----------------------------------------------------------------------------

static const char* s_anchorNames[] = {
    "Top Left", "Top", "Top Right",
    "Left", "Center", "Right",
    "Bottom Left", "Bottom", "Bottom Right"
};

static bool DrawAnchorCombo(const char* label, int& anchor)
{
    ImGui::SetNextItemWidth(100);
    return ImGui::Combo(label, &anchor, s_anchorNames, IM_ARRAYSIZE(s_anchorNames));
}

// Slider wrappers with right-click popup for typing exact values
static bool SliderFloatRC(const char* label, float* v, float vMin, float vMax, const char* fmt = "%.2f")
{
    bool changed = ImGui::SliderFloat(label, v, vMin, vMax, fmt);
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right))
        ImGui::OpenPopup(label);
    if (ImGui::BeginPopup(label))
    {
        ImGui::SetNextItemWidth(120);
        if (ImGui::InputFloat("##val", v, 0, 0, fmt, ImGuiInputTextFlags_EnterReturnsTrue))
        {
            *v = std::clamp(*v, vMin, vMax);
            changed = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    return changed;
}

static bool SliderIntRC(const char* label, int* v, int vMin, int vMax)
{
    bool changed = ImGui::SliderInt(label, v, vMin, vMax);
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right))
        ImGui::OpenPopup(label);
    if (ImGui::BeginPopup(label))
    {
        ImGui::SetNextItemWidth(120);
        if (ImGui::InputInt("##val", v, 0, 0, ImGuiInputTextFlags_EnterReturnsTrue))
        {
            *v = std::clamp(*v, vMin, vMax);
            changed = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    return changed;
}

//----------------------------------------------------------------------------
// Profile editor
//----------------------------------------------------------------------------

static void DrawProfileEditor(UnitProfile& p)
{
    bool changed = false;

    // Profile export/import buttons
    if (ImGui::Button("Export to Clipboard"))
    {
        std::string exported = HBConfig::ExportProfile(p);
        ImGui::SetClipboardText(exported.c_str());
        WriteChatf("\ag[MQ2HealthBars]\ax Profile exported to clipboard");
    }
    ImGui::SameLine();
    if (ImGui::Button("Import from Clipboard"))
    {
        const char* clip = ImGui::GetClipboardText();
        if (clip)
        {
            UnitProfile imported;
            if (HBConfig::ImportProfile(clip, imported))
            {
                p = imported;
                HBConfig::MarkDirty();
                WriteChatf("\ag[MQ2HealthBars]\ax Profile imported from clipboard");
            }
            else
            {
                WriteChatf("\ar[MQ2HealthBars]\ax Invalid profile data in clipboard");
            }
        }
    }

    ImGui::Separator();

    changed |= ImGui::Checkbox("Enabled##prof", &p.Enabled);
    ImGui::SameLine();
    changed |= ImGui::Checkbox("Show Health Bar##prof", &p.ShowHealthBar);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Uncheck to hide the HP bar but still show\ntext layers, cast bar, buffs, and markers");

    if (ImGui::CollapsingHeader("Nameplate Color"))
    {
        ImGui::SetNextItemWidth(160);
        if (ImGui::BeginCombo("Name Sprite Color", g_nameplatePresets[p.NameplateColorMode].name))
        {
            for (int i = 0; i < NUM_NAMEPLATE_PRESETS; i++)
            {
                bool selected = (p.NameplateColorMode == i);
                // Show color swatch next to preset name
                if (i > 0 && i < 12)
                {
                    ImVec4 col(g_nameplatePresets[i].r / 255.0f, g_nameplatePresets[i].g / 255.0f,
                               g_nameplatePresets[i].b / 255.0f, 1.0f);
                    ImGui::ColorButton(("##np" + std::to_string(i)).c_str(), col,
                        ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoPicker, ImVec2(12, 12));
                    ImGui::SameLine();
                }
                if (ImGui::Selectable(g_nameplatePresets[i].name, selected))
                {
                    p.NameplateColorMode = i;
                    changed = true;
                }
                if (selected)
                    ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Override the color of EQ's native name sprite.\nDefault lets EQ decide based on con/type.");

        if (p.NameplateColorMode == 12 || p.NameplateColorMode == 14) // Custom or Pulse (uses custom as base)
        {
            changed |= ImGui::ColorEdit3("Custom Nameplate Color", p.NameplateCustomColor);
            if (p.NameplateColorMode == 14 && ImGui::IsItemHovered())
                ImGui::SetTooltip("Base color for the pulse effect.\nPulses between this color and white.");
        }
    }

    if (ImGui::CollapsingHeader("Size & Position", ImGuiTreeNodeFlags_DefaultOpen))
    {
        changed |= ImGui::Checkbox("Auto-Size to Name", &p.AutoWidth);
        if (p.AutoWidth)
        {
            ImGui::SetNextItemWidth(120);
            changed |= SliderFloatRC("Width Scale", &p.CharWidthScale, 0.1f, 2.0f, "%.2f");
            ImGui::SetNextItemWidth(120);
            changed |= SliderFloatRC("Height Ratio", &p.BarHeightScale, 0.1f, 3.0f, "%.2f");
            ImGui::SetNextItemWidth(120);
            changed |= SliderIntRC("Min Width", &p.MinBarWidth, 10, 200);
            ImGui::SameLine();
            changed |= ImGui::Checkbox("Zoom Scale", &p.ScaleMinWidthWithZoom);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Increase Min Width when camera is zoomed in close\nso bars stay proportional to the character model");
            ImGui::SetNextItemWidth(120);
            changed |= SliderIntRC("Max Width", &p.MaxBarWidth, 50, 500);
            ImGui::SetNextItemWidth(120);
            changed |= SliderIntRC("Min Height", &p.MinBarHeight, 2, 20);
        }
        else
        {
            ImGui::SetNextItemWidth(120);
            changed |= SliderIntRC("Bar Width", &p.BarWidth, 20, 200);
            ImGui::SetNextItemWidth(120);
            changed |= SliderIntRC("Bar Height", &p.BarHeight, 2, 30);
        }

        changed |= ImGui::Checkbox("Combat Mode Sizing", &p.EnableCombatMode);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Use larger bar dimensions while in combat");
        if (p.EnableCombatMode)
        {
            ImGui::Indent(16);
            ImGui::Text("Combat Dimensions:");
            if (p.AutoWidth)
            {
                ImGui::SetNextItemWidth(120);
                changed |= SliderFloatRC("Combat Width Scale", &p.CombatCharWidthScale, 0.5f, 3.0f, "%.2f");
                ImGui::SetNextItemWidth(120);
                changed |= SliderFloatRC("Combat Height Scale", &p.CombatBarHeightScale, 0.1f, 2.0f, "%.2f");
            }
            else
            {
                ImGui::SetNextItemWidth(100);
                changed |= ImGui::DragInt("Combat Width", &p.CombatBarWidth, 1, 20, 400);
                ImGui::SetNextItemWidth(100);
                changed |= ImGui::DragInt("Combat Height", &p.CombatBarHeight, 1, 2, 40);
            }
            ImGui::Unindent(16);
        }

        ImGui::SetNextItemWidth(120);
        changed |= SliderIntRC("Border Size", &p.BorderSize, 0, 5);
        ImGui::SetNextItemWidth(120);
        changed |= SliderFloatRC("Fill Opacity", &p.Opacity, 0.0f, 1.0f, "%.2f");
        ImGui::SetNextItemWidth(120);
        changed |= SliderFloatRC("BG Opacity", &p.BgOpacity, 0.0f, 1.0f, "%.2f");
        changed |= ImGui::Checkbox("Gradient Fill", &p.UseGradientFill);
    }

    if (ImGui::CollapsingHeader("Colors"))
    {
        static const char* colorModes[] = { "HP Threshold", "Reaction", "Class Color", "Custom" };
        ImGui::SetNextItemWidth(140);
        changed |= ImGui::Combo("Color Mode", &p.ColorPriority, colorModes, IM_ARRAYSIZE(colorModes));

        if (p.ColorPriority == 0) // HP Threshold
        {
            changed |= ImGui::ColorEdit3("High HP", p.ColorHigh);
            changed |= ImGui::ColorEdit3("Mid HP", p.ColorMid);
            changed |= ImGui::ColorEdit3("Low HP", p.ColorLow);
        }
        else if (p.ColorPriority == 3) // Custom
        {
            changed |= ImGui::ColorEdit3("Bar Color", p.ColorCustom);
        }

        changed |= ImGui::ColorEdit3("Background", p.ColorBg);
        changed |= ImGui::ColorEdit3("Border", p.ColorBorder);
    }

    if (ImGui::CollapsingHeader("HP Thresholds"))
    {
        ImGui::SetNextItemWidth(120);
        changed |= SliderFloatRC("High %", &p.HighThreshold, 0.5f, 1.0f, "%.0f%%");
        ImGui::SetNextItemWidth(120);
        changed |= SliderFloatRC("Low %", &p.LowThreshold, 0.0f, 0.5f, "%.0f%%");

        changed |= ImGui::Checkbox("Smooth HP Animation", &p.EnableHpLerp);
        if (p.EnableHpLerp)
        {
            ImGui::SameLine();
            ImGui::SetNextItemWidth(100);
            changed |= SliderFloatRC("Anim Speed", &p.HpLerpSpeed, 0.5f, 10.0f, "%.1f");
        }
    }

    if (ImGui::CollapsingHeader("Cutoff Markers"))
    {
        changed |= ImGui::Checkbox("Show Cutoff Lines", &p.ShowCutoffMarkers);
        if (p.ShowCutoffMarkers)
        {
            ImGui::SetNextItemWidth(80);
            changed |= SliderIntRC("Num Markers", &p.NumCutoffMarkers, 1, 3);
            for (int m = 0; m < p.NumCutoffMarkers && m < 3; m++)
            {
                char label[32];
                snprintf(label, sizeof(label), "Threshold %d", m + 1);
                ImGui::SetNextItemWidth(100);
                changed |= SliderFloatRC(label, &p.CutoffThresholds[m], 0.01f, 0.99f, "%.0f%%");
            }
            changed |= ImGui::ColorEdit4("Line Color", p.CutoffMarkerColor);
        }

        ImGui::Separator();
        changed |= ImGui::Checkbox("Show Execute Marker", &p.ShowExecuteMarker);
        if (p.ShowExecuteMarker)
        {
            ImGui::SetNextItemWidth(100);
            changed |= SliderFloatRC("Execute %", &p.ExecuteThreshold, 0.05f, 0.50f, "%.0f%%");
            changed |= ImGui::ColorEdit4("Execute Color", p.ExecuteMarkerColor);
        }
    }

    if (ImGui::CollapsingHeader("Text Layers"))
    {
        if (ImGui::SmallButton("Classic"))
        {
            for (int li = 0; li < MAX_TEXT_LAYERS; li++)
                p.textLayers[li] = TextLayer{};
            TextLayer& hp = p.textLayers[0];
            hp.enabled = true; strncpy_s(hp.formatString, "{HP}%", _TRUNCATE);
            hp.anchor = (int)AnchorPoint::Center; hp.colorMode = (int)TextColorMode::White;
            TextLayer& nm = p.textLayers[1];
            nm.enabled = true; strncpy_s(nm.formatString, "{Name}", _TRUNCATE);
            nm.anchor = (int)AnchorPoint::Top; nm.offsetY = -2.0f; nm.colorMode = (int)TextColorMode::White;
            TextLayer& lv = p.textLayers[2];
            lv.enabled = true; strncpy_s(lv.formatString, "{Lvl}", _TRUNCATE);
            lv.anchor = (int)AnchorPoint::Left; lv.offsetX = -2.0f; lv.fontScale = 0.8f;
            lv.colorMode = (int)TextColorMode::Custom;
            lv.color[0] = 1.0f; lv.color[1] = 1.0f; lv.color[2] = 0.39f; lv.color[3] = 1.0f;
            changed = true;
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Plater Style"))
        {
            for (int li = 0; li < MAX_TEXT_LAYERS; li++)
                p.textLayers[li] = TextLayer{};
            TextLayer& nm = p.textLayers[0];
            nm.enabled = true; strncpy_s(nm.formatString, "{Name}", _TRUNCATE);
            nm.anchor = (int)AnchorPoint::Left; nm.offsetX = 2.0f; nm.colorMode = (int)TextColorMode::White;
            TextLayer& hp = p.textLayers[1];
            hp.enabled = true; strncpy_s(hp.formatString, "{HP}%", _TRUNCATE);
            hp.anchor = (int)AnchorPoint::Right; hp.offsetX = -2.0f; hp.colorMode = (int)TextColorMode::White;
            changed = true;
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Minimal"))
        {
            for (int li = 0; li < MAX_TEXT_LAYERS; li++)
                p.textLayers[li] = TextLayer{};
            TextLayer& hp = p.textLayers[0];
            hp.enabled = true; strncpy_s(hp.formatString, "{HP}%", _TRUNCATE);
            hp.anchor = (int)AnchorPoint::Center; hp.colorMode = (int)TextColorMode::White;
            changed = true;
        }

        ImGui::Separator();

        static const char* s_colorModes[] = { "Custom", "HP-Based", "Class Color", "White" };
        static const char* s_styles[] = { "Outline", "Shadow", "Plain" };

        for (int li = 0; li < MAX_TEXT_LAYERS; li++)
        {
            TextLayer& tl = p.textLayers[li];
            ImGui::PushID(li);

            char layerLabel[64];
            snprintf(layerLabel, sizeof(layerLabel), "Layer %d: \"%s\"", li,
                tl.formatString[0] ? tl.formatString : "(empty)");
            bool open = ImGui::CollapsingHeader(layerLabel, ImGuiTreeNodeFlags_AllowOverlap);

            ImGui::SameLine(ImGui::GetContentRegionAvail().x - 20);
            changed |= ImGui::Checkbox("##en", &tl.enabled);

            if (open)
            {
                ImGui::SetNextItemWidth(200);
                changed |= ImGui::InputText("Format", tl.formatString, sizeof(tl.formatString));
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Tokens: {Name} {HP} {Lvl} {Level} {Class} {ClassFull}\n{Race} {Guild} {Surname} {Title}");

                changed |= DrawAnchorCombo("Anchor##tl", tl.anchor);
                ImGui::SetNextItemWidth(80);
                changed |= ImGui::DragFloat("X##tl", &tl.offsetX, 0.5f, -100, 100, "%.0f");
                ImGui::SameLine(); ImGui::SetNextItemWidth(80);
                changed |= ImGui::DragFloat("Y##tl", &tl.offsetY, 0.5f, -100, 100, "%.0f");

                bool autoSize = (tl.fontSize <= 0.0f);
                if (ImGui::Checkbox("Auto Font Size", &autoSize))
                {
                    tl.fontSize = autoSize ? 0.0f : 12.0f;
                    changed = true;
                }
                if (autoSize)
                {
                    ImGui::SameLine(); ImGui::SetNextItemWidth(80);
                    changed |= ImGui::DragFloat("Scale##fs", &tl.fontScale, 0.05f, 0.1f, 3.0f, "%.2f");
                }
                else
                {
                    ImGui::SameLine(); ImGui::SetNextItemWidth(80);
                    changed |= ImGui::DragFloat("Size##fs", &tl.fontSize, 0.5f, 4.0f, 48.0f, "%.0fpx");
                }

                static const char* fontNames[] = { "Default", "Large", "Console" };
                ImGui::SetNextItemWidth(100);
                changed |= ImGui::Combo("Font##tl", &tl.fontIndex, fontNames, IM_ARRAYSIZE(fontNames));

                ImGui::SetNextItemWidth(100);
                changed |= ImGui::Combo("Color##tl", &tl.colorMode, s_colorModes, IM_ARRAYSIZE(s_colorModes));
                if ((TextColorMode)tl.colorMode == TextColorMode::Custom)
                {
                    ImGui::SameLine();
                    changed |= ImGui::ColorEdit4("##clr", tl.color, ImGuiColorEditFlags_NoInputs);
                }

                ImGui::SetNextItemWidth(100);
                changed |= ImGui::Combo("Style##tl", &tl.style, s_styles, IM_ARRAYSIZE(s_styles));
            }

            ImGui::PopID();
        }
    }

    if (ImGui::CollapsingHeader("Target Marker"))
    {
        changed |= ImGui::Checkbox("Show Target Marker", &p.ShowTargetMarker);
        if (p.ShowTargetMarker)
        {
            static const char* markerStyles[] = { "Diamond", "Arrows", "Glow", "Brackets", "Underline" };
            ImGui::SetNextItemWidth(120);
            changed |= ImGui::Combo("Marker Style", &p.TargetMarkerStyle, markerStyles, IM_ARRAYSIZE(markerStyles));
            changed |= ImGui::ColorEdit4("Marker Color", p.TargetMarkerColor);
            ImGui::SetNextItemWidth(100);
            changed |= SliderFloatRC("Marker Size", &p.TargetMarkerSize, 0.3f, 3.0f, "%.1f");
            changed |= DrawAnchorCombo("##TgtAnc", p.TargetMarkerAnchor);
            ImGui::SetNextItemWidth(80);
            changed |= ImGui::DragFloat("Marker X", &p.TargetMarkerOffsetX, 0.5f, -50, 50, "%.0f");
            ImGui::SameLine(); ImGui::SetNextItemWidth(80);
            changed |= ImGui::DragFloat("Marker Y", &p.TargetMarkerOffsetY, 0.5f, -50, 50, "%.0f");
        }
    }

    if (ImGui::CollapsingHeader("Buff Icons"))
    {
        changed |= ImGui::Checkbox("Show Buffs", &p.ShowBuffs);
        if (p.ShowBuffs)
        {
            changed |= DrawAnchorCombo("##BuffAnc", p.BuffAnchor);
            ImGui::SetNextItemWidth(80);
            changed |= ImGui::DragFloat("Buff X", &p.BuffOffsetX, 0.5f, -50, 50, "%.0f");
            ImGui::SameLine(); ImGui::SetNextItemWidth(80);
            changed |= ImGui::DragFloat("Buff Y", &p.BuffOffsetY, 0.5f, -50, 50, "%.0f");
            ImGui::SetNextItemWidth(80);
            changed |= ImGui::DragInt("Icon Size", &p.BuffIconSize, 1.0f, 8, 48);
            ImGui::SetNextItemWidth(80);
            changed |= ImGui::DragInt("Max Icons", &p.MaxBuffIcons, 1.0f, 1, MAX_BUFF_DISPLAY);
        }
    }

    if (ImGui::CollapsingHeader("Cast Bar"))
    {
        changed |= ImGui::Checkbox("Show Cast Bar", &p.ShowCastBar);
        if (p.ShowCastBar)
        {
            changed |= DrawAnchorCombo("##CastAnc", p.CastBarAnchor);
            ImGui::SetNextItemWidth(80);
            changed |= ImGui::DragFloat("Cast X", &p.CastBarOffsetX, 0.5f, -50, 50, "%.0f");
            ImGui::SameLine(); ImGui::SetNextItemWidth(80);
            changed |= ImGui::DragFloat("Cast Y", &p.CastBarOffsetY, 0.5f, -50, 50, "%.0f");
            ImGui::SetNextItemWidth(80);
            changed |= ImGui::DragInt("Cast Height", &p.CastBarHeight, 1.0f, 2, 20);
            changed |= ImGui::Checkbox("Show Spell Icon", &p.CastBarShowIcon);
            ImGui::SetNextItemWidth(120);
            changed |= SliderFloatRC("Cast BG Opacity", &p.CastBarBgOpacity, 0.0f, 1.0f, "%.2f");
            changed |= ImGui::ColorEdit3("Normal Color", p.CastBarColorNormal);
            changed |= ImGui::ColorEdit3("Interrupt Color", p.CastBarColorInterrupt);
            changed |= ImGui::ColorEdit3("Uninterruptible", p.CastBarColorUninterruptible);
        }
    }

    if (changed)
        HBConfig::MarkDirty();
}

//----------------------------------------------------------------------------
// Spell set editor helper
//----------------------------------------------------------------------------

static void DrawSpellSetEditor(const char* label, std::unordered_set<int>& spellSet,
    const char* idSuffix, bool& needsSave)
{
    ImGui::Text("%s (%d spells)", label, (int)spellSet.size());

    static int s_addIds[16] = {}; // up to 16 different editors
    int slotIdx = idSuffix[0] % 16; // simple hash for unique static storage

    char addLabel[64];
    snprintf(addLabel, sizeof(addLabel), "Spell ID##add%s", idSuffix);
    ImGui::SetNextItemWidth(100);
    ImGui::InputInt(addLabel, &s_addIds[slotIdx]);
    ImGui::SameLine();
    char btnLabel[64];
    snprintf(btnLabel, sizeof(btnLabel), "Add##add%s", idSuffix);
    if (ImGui::Button(btnLabel) && s_addIds[slotIdx] > 0)
    {
        spellSet.insert(s_addIds[slotIdx]);
        s_addIds[slotIdx] = 0;
        needsSave = true;
    }

    if (!spellSet.empty())
    {
        char childId[64];
        snprintf(childId, sizeof(childId), "##list%s", idSuffix);
        ImGui::BeginChild(childId, ImVec2(0, 120), true);
        int removeId = 0;
        for (int id : spellSet)
        {
            const char* name = GetSpellNameByID(id);
            ImGui::Text("%d: %s", id, name ? name : "Unknown");
            ImGui::SameLine();
            char xLabel[32];
            snprintf(xLabel, sizeof(xLabel), "X##%s%d", idSuffix, id);
            if (ImGui::SmallButton(xLabel))
                removeId = id;
        }
        ImGui::EndChild();

        if (removeId)
        {
            spellSet.erase(removeId);
            needsSave = true;
        }
    }

    char clearLabel[64];
    snprintf(clearLabel, sizeof(clearLabel), "Clear##clr%s", idSuffix);
    if (ImGui::Button(clearLabel) && !spellSet.empty())
    {
        spellSet.clear();
        needsSave = true;
    }
}

//----------------------------------------------------------------------------
// Buff filter panel (replaces old blacklist panel)
//----------------------------------------------------------------------------

static void DrawBuffFilterPanel(HealthBarConfig& config,
    std::unordered_set<int>& buffBlacklist,
    ProfileBuffLists* profileBuffLists)
{
    // Global blacklist section
    if (ImGui::CollapsingHeader("Global Blacklist", ImGuiTreeNodeFlags_DefaultOpen))
    {
        ImGui::TextWrapped("Spells in the global blacklist are hidden from ALL profiles regardless of filter mode.");
        ImGui::Separator();

        bool needsSave = false;
        DrawSpellSetEditor("Global Blacklist", buffBlacklist, "gbl", needsSave);
        if (needsSave)
            HBConfig::MarkDirty();
    }

    ImGui::Spacing();

    // Per-profile filter settings
    if (ImGui::CollapsingHeader("Per-Profile Buff Filters", ImGuiTreeNodeFlags_DefaultOpen))
    {
        ImGui::TextWrapped("Each profile type can have its own filter mode and spell lists.");
        ImGui::Separator();

        static const char* filterModes[] = { "All (global blacklist only)", "Whitelist Only", "Ban List", "Smart (buffs on friends, debuffs on NPCs)", "Debuffs Only" };

        for (int i = 0; i < (int)UnitType::Count; i++)
        {
            UnitType ut = (UnitType)i;
            UnitProfile& prof = config.profiles[i];

            ImGui::PushID(i);
            bool open = ImGui::CollapsingHeader(UnitTypeName(ut));

            if (open)
            {
                bool changed = false;

                ImGui::SetNextItemWidth(200);
                if (ImGui::Combo("Filter Mode", &prof.buffFilter.mode, filterModes, IM_ARRAYSIZE(filterModes)))
                    changed = true;

                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "All: Only global blacklist applies\n"
                        "Whitelist Only: Show ONLY spells in the whitelist\n"
                        "Ban List: Hide spells in the per-profile ban list\n"
                        "Smart: On NPCs shows debuffs, on friendlies shows buffs\n"
                        "Debuffs Only: Show only non-beneficial (debuff) spells");
                }

                bool needsListSave = false;

                if (prof.buffFilter.mode == 1) // Whitelist
                {
                    char wlId[16];
                    snprintf(wlId, sizeof(wlId), "wl%d", i);
                    DrawSpellSetEditor("Whitelist", profileBuffLists[i].whitelist, wlId, needsListSave);
                }
                else if (prof.buffFilter.mode == 2) // Ban List
                {
                    char blId[16];
                    snprintf(blId, sizeof(blId), "pbl%d", i);
                    DrawSpellSetEditor("Ban List", profileBuffLists[i].banlist, blId, needsListSave);
                }

                if (ImGui::Checkbox("Log Buffs to File", &prof.BuffLogEnabled))
                    changed = true;
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Log newly-seen buff spell IDs to MQ2HealthBars_BuffLog.txt\nUseful for discovering spell IDs to add to filters");

                if (needsListSave)
                    HBConfig::SaveProfileBuffLists(ut, profileBuffLists[i].whitelist, profileBuffLists[i].banlist);
                if (changed)
                    HBConfig::MarkDirty();
            }

            ImGui::PopID();
        }
    }
}

//----------------------------------------------------------------------------
// Actors panel
//----------------------------------------------------------------------------

static void DrawActorsPanel(HealthBarConfig& config,
    std::unordered_map<std::string, RemoteCharData>& remoteData,
    bool& actorRegistered,
    void (*RegisterActor)(),
    void (*UnregisterActor)())
{
    bool changed = false;

    bool wasEnabled = config.global.actors.enabled;
    changed |= ImGui::Checkbox("Enable Actor IPC", &config.global.actors.enabled);

    if (changed && config.global.actors.enabled != wasEnabled)
    {
        if (config.global.actors.enabled)
            RegisterActor();
        else
            UnregisterActor();
    }

    if (config.global.actors.enabled)
    {
        ImGui::Separator();
        ImGui::Text("Data Sharing");
        changed |= ImGui::Checkbox("Share HP", &config.global.actors.shareHp);
        ImGui::SameLine();
        changed |= ImGui::Checkbox("Share Buffs", &config.global.actors.shareBuffs);
        ImGui::SameLine();
        changed |= ImGui::Checkbox("Share Cast", &config.global.actors.shareCast);

        ImGui::Separator();
        ImGui::Text("Timing");
        ImGui::SetNextItemWidth(120);
        changed |= ImGui::DragInt("Send Interval (ms)", &config.global.actors.sendIntervalMs, 10, 100, 2000);
        ImGui::SetNextItemWidth(120);
        changed |= ImGui::DragInt("Buff Interval (ms)", &config.global.actors.buffIntervalMs, 100, 500, 10000);
        ImGui::SetNextItemWidth(120);
        changed |= ImGui::DragInt("Staleness (ms)", &config.global.actors.stalenessMs, 100, 1000, 30000);

        ImGui::Separator();
        ImGui::Text("Connected peers: %d", (int)remoteData.size());

        if (!remoteData.empty() && ImGui::CollapsingHeader("Remote Characters"))
        {
            ULONGLONG now = MQGetTickCount64();
            for (const auto& [key, remote] : remoteData)
            {
                float ageSec = (now - remote.lastUpdateTime) / 1000.0f;
                bool stale = (now - remote.lastUpdateTime) > (ULONGLONG)config.global.actors.stalenessMs;

                ImGui::TextColored(
                    stale ? ImVec4(1, 0.3f, 0.3f, 1) : ImVec4(0.3f, 1, 0.3f, 1),
                    "%s [%s] HP:%.0f%% Buffs:%d Cast:%s (%.1fs ago)",
                    remote.charName, remote.zoneName,
                    remote.hpPct * 100.0f, remote.buffCount,
                    remote.castInfo.isCasting ? remote.castInfo.spellName : "None",
                    ageSec);
            }
        }
    }

    if (changed)
        HBConfig::MarkDirty();
}

//----------------------------------------------------------------------------
// Main settings panel
//----------------------------------------------------------------------------

void HBSettingsPanel::DrawSettingsPanel(HealthBarConfig& config,
    std::unordered_set<int>& buffBlacklist,
    ProfileBuffLists* profileBuffLists,
    std::unordered_map<std::string, RemoteCharData>& remoteData,
    bool& actorRegistered,
    void (*RegisterActor)(),
    void (*UnregisterActor)())
{
    if (ImGui::Checkbox("Enable Health Bars", &config.global.Enabled))
        HBConfig::MarkDirty();

    if (ImGui::CollapsingHeader("Global Settings", ImGuiTreeNodeFlags_DefaultOpen))
    {
        bool changed = false;
        changed |= ImGui::Checkbox("Show Player", &config.global.ShowPlayer);
        ImGui::SameLine();
        changed |= ImGui::Checkbox("Show Target", &config.global.ShowTarget);
        ImGui::SameLine();
        changed |= ImGui::Checkbox("Show Group", &config.global.ShowGroup);
        ImGui::SameLine();
        changed |= ImGui::Checkbox("Show XTargets", &config.global.ShowXTarget);

        static const char* anchorModes[] = { "Rect Top", "Rect Center", "Rect Bottom", "Text Bottom" };
        ImGui::SetNextItemWidth(140);
        changed |= ImGui::Combo("Anchor Point", &config.global.AnchorMode, anchorModes, IM_ARRAYSIZE(anchorModes));
        ImGui::SetNextItemWidth(120);
        changed |= ImGui::DragFloat("Vertical Offset (px)", &config.global.VerticalOffset, 1.0f, -50, 50, "%.0f");
        changed |= ImGui::Checkbox("Suppress Native Nameplates", &config.global.SuppressNativeNames);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Hide EQ's native nameplate for spawns that have a health bar rendered");
        if (config.global.SuppressNativeNames)
        {
            ImGui::SameLine();
            static const char* suppressModes[] = { "Space Text", "Set Visible" };
            ImGui::SetNextItemWidth(120);
            changed |= ImGui::Combo("Suppression Mode", &config.global.SuppressionMode, suppressModes, IM_ARRAYSIZE(suppressModes));
        }

        changed |= ImGui::Checkbox("Enable Stacking", &config.global.EnableStacking);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Push overlapping bars apart vertically (like Plater)");
        if (config.global.EnableStacking)
        {
            ImGui::SameLine(); ImGui::SetNextItemWidth(80);
            changed |= ImGui::DragFloat("Stack Padding", &config.global.StackPadding, 1.0f, 0, 60, "%.0fpx");
            ImGui::SetNextItemWidth(120);
            changed |= SliderFloatRC("Stack Smoothing", &config.global.StackLerpSpeed, 1.0f, 20.0f, "%.1f");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("How fast bars drift to their stacked positions.\nLower = more gradual drift, Higher = snappier.");
        }

        if (ImGui::CollapsingHeader("Reaction Colors"))
        {
            changed |= ImGui::ColorEdit3("Friendly", config.global.ReactionFriendlyColor);
            changed |= ImGui::ColorEdit3("Neutral",  config.global.ReactionNeutralColor);
            changed |= ImGui::ColorEdit3("Hostile",  config.global.ReactionHostileColor);
        }

        if (changed)
            HBConfig::MarkDirty();
    }

    ImGui::Separator();

    if (ImGui::BeginTabBar("ProfileTabs"))
    {
        for (int i = 0; i < (int)UnitType::Count; i++)
        {
            if (ImGui::BeginTabItem(UnitTypeName((UnitType)i)))
            {
                DrawProfileEditor(config.profiles[i]);

                // Copy profile to another unit type
                ImGui::Separator();
                ImGui::PushID(i + 100); // avoid ID collision with profile editor widgets
                if (ImGui::BeginCombo("Copy to...", "Select"))
                {
                    for (int j = 0; j < (int)UnitType::Count; j++)
                    {
                        if (j == i) continue;
                        if (ImGui::Selectable(UnitTypeName((UnitType)j)))
                        {
                            config.profiles[j] = config.profiles[i];
                            HBConfig::MarkDirty();
                            WriteChatf("\ag[MQ2HealthBars]\ax Copied %s profile to %s",
                                UnitTypeName((UnitType)i), UnitTypeName((UnitType)j));
                        }
                    }
                    ImGui::EndCombo();
                }
                ImGui::PopID();

                ImGui::EndTabItem();
            }
        }

        if (ImGui::BeginTabItem("Buff Filters"))
        {
            DrawBuffFilterPanel(config, buffBlacklist, profileBuffLists);
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Actors"))
        {
            DrawActorsPanel(config, remoteData, actorRegistered, RegisterActor, UnregisterActor);
            ImGui::EndTabItem();
        }

        ImGui::EndTabBar();
    }

    ImGui::Separator();
    if (ImGui::Button("Reset All Defaults"))
    {
        config = HealthBarConfig{};
        HBConfig::MarkDirty();
    }
}
