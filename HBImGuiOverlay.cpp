#include <mq/Plugin.h>
#include <mq/imgui/Widgets.h>
#include <mq/imgui/ImGuiUtils.h>
#include "HBImGuiOverlay.h"
#include <imgui/imgui.h>
#include <unordered_set>
#include <cmath>

using namespace eqlib;

static CTextureAnimation* s_pSpellIconAnim = nullptr;
static CTextureAnimation* s_pIconFallback = nullptr;

// Resolve font index to ImFont pointer
static ImFont* ResolveFont(int fontIndex)
{
    switch (fontIndex)
    {
    case 0:  return mq::imgui::DefaultFont ? mq::imgui::DefaultFont : ImGui::GetFont();
    case 1:  return mq::imgui::LargeTextFont ? mq::imgui::LargeTextFont : ImGui::GetFont();
    case 2:  return mq::imgui::ConsoleFont ? mq::imgui::ConsoleFont : ImGui::GetFont();
    default: return ImGui::GetFont();
    }
}

//----------------------------------------------------------------------------
// Text rendering helpers
//----------------------------------------------------------------------------

static void DrawShadowedText(ImDrawList* drawList, ImFont* font, float fontSize,
                              float x, float y, ImU32 color, const char* text,
                              bool centerH = true)
{
    ImVec2 textSize = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, text);
    float tx = centerH ? x - textSize.x * 0.5f : x;
    float ty = y;

    ImU32 shadow = IM_COL32(0, 0, 0, 220);
    for (int dx = -1; dx <= 1; dx++)
        for (int dy = -1; dy <= 1; dy++)
            if (dx || dy)
                drawList->AddText(font, fontSize, ImVec2(tx + dx, ty + dy), shadow, text);
    drawList->AddText(font, fontSize, ImVec2(tx, ty), color, text);
}

//----------------------------------------------------------------------------
// Text template expansion
//----------------------------------------------------------------------------

static void ExpandTextTemplate(const char* fmt, const BarEntry& bar, char* out, int outSize)
{
    out[0] = '\0';
    int pos = 0;
    const char* p = fmt;

    while (*p && pos < outSize - 1)
    {
        if (*p == '{')
        {
            const char* end = strchr(p + 1, '}');
            if (!end) { out[pos++] = *p++; continue; }

            int tokenLen = (int)(end - p - 1);
            char token[32] = {};
            if (tokenLen > 0 && tokenLen < (int)sizeof(token))
                memcpy(token, p + 1, tokenLen);

            const char* replacement = nullptr;
            char numBuf[16] = {};

            if (_stricmp(token, "Name") == 0)        replacement = bar.displayName;
            else if (_stricmp(token, "HP") == 0)      { snprintf(numBuf, sizeof(numBuf), "%d", (int)(bar.hpPct * 100.0f)); replacement = numBuf; }
            else if (_stricmp(token, "Lvl") == 0 || _stricmp(token, "Level") == 0)
                                                       { snprintf(numBuf, sizeof(numBuf), "%d", bar.level); replacement = numBuf; }
            else if (_stricmp(token, "Class") == 0)    replacement = bar.className;
            else if (_stricmp(token, "ClassFull") == 0 && bar.pSpawn)
                                                       replacement = bar.pSpawn->GetClassString();
            else if (_stricmp(token, "Race") == 0 && bar.pSpawn)
                                                       replacement = bar.pSpawn->GetRaceString();
            else if (_stricmp(token, "Guild") == 0)    replacement = bar.guildName;
            else if (_stricmp(token, "Surname") == 0)  replacement = bar.surname;
            else if (_stricmp(token, "Title") == 0)    replacement = bar.title;

            if (replacement && replacement[0])
            {
                int rlen = (int)strlen(replacement);
                int copyLen = std::min(rlen, outSize - 1 - pos);
                memcpy(out + pos, replacement, copyLen);
                pos += copyLen;
            }
            p = end + 1;
        }
        else
        {
            out[pos++] = *p++;
        }
    }
    out[pos] = '\0';
}

//----------------------------------------------------------------------------
// Color helpers
//----------------------------------------------------------------------------

static ImU32 GetClassColor(int classId)
{
    switch (classId)
    {
    case 1:  return IM_COL32(180, 130,  80, 255);
    case 2:  return IM_COL32(240, 240, 240, 255);
    case 3:  return IM_COL32(100, 200, 100, 255);
    case 4:  return IM_COL32(120, 120, 200, 255);
    case 5:  return IM_COL32(200,  60,  60, 255);
    case 6:  return IM_COL32(100, 200, 200, 255);
    case 7:  return IM_COL32(200, 200, 100, 255);
    case 8:  return IM_COL32(255, 140,   0, 255);
    case 9:  return IM_COL32(180,  80, 180, 255);
    case 10: return IM_COL32(160, 160, 220, 255);
    case 11: return IM_COL32(200,  50,  50, 255);
    case 12: return IM_COL32(130, 130, 255, 255);
    case 13: return IM_COL32(220, 140, 220, 255);
    case 14: return IM_COL32(200, 180, 100, 255);
    case 15: return IM_COL32(220, 220, 180, 255);
    case 16: return IM_COL32(200, 100,  50, 255);
    default: return IM_COL32(200, 200, 200, 255);
    }
}

static ImU32 ResolveLayerColor(const TextLayer& layer, const BarEntry& bar, const UnitProfile& prof)
{
    switch ((TextColorMode)layer.colorMode)
    {
    case TextColorMode::HpBased:
    {
        float r, g, b;
        if (bar.hpPct > prof.HighThreshold)
            { r = prof.ColorHigh[0]; g = prof.ColorHigh[1]; b = prof.ColorHigh[2]; }
        else if (bar.hpPct > prof.LowThreshold)
            { r = prof.ColorMid[0]; g = prof.ColorMid[1]; b = prof.ColorMid[2]; }
        else
            { r = prof.ColorLow[0]; g = prof.ColorLow[1]; b = prof.ColorLow[2]; }
        return IM_COL32((int)(r * 255), (int)(g * 255), (int)(b * 255), 255);
    }
    case TextColorMode::ClassColor:
        return GetClassColor(bar.classId);
    case TextColorMode::White:
        return IM_COL32(255, 255, 255, 255);
    case TextColorMode::Custom:
    default:
        return IM_COL32(
            (int)(layer.color[0] * 255),
            (int)(layer.color[1] * 255),
            (int)(layer.color[2] * 255),
            (int)(layer.color[3] * 255));
    }
}

//----------------------------------------------------------------------------
// Spell icon management
//----------------------------------------------------------------------------

void HBImGuiOverlay::AcquireSpellIconAnim()
{
    if (!s_pSpellIconAnim && pSidlMgr)
        s_pSpellIconAnim = pSidlMgr->FindAnimation("A_SpellIcons");
}

void HBImGuiOverlay::ReleaseSpellIconAnim(std::unordered_map<int, CTextureAnimation*>& iconCache)
{
    s_pSpellIconAnim = nullptr;
    delete s_pIconFallback;
    s_pIconFallback = nullptr;
    for (auto& [key, pAnim] : iconCache)
        delete pAnim;
    iconCache.clear();
}

CTextureAnimation* HBImGuiOverlay::GetCachedSpellIcon(int spellIcon,
    std::unordered_map<int, CTextureAnimation*>& iconCache)
{
    auto it = iconCache.find(spellIcon);
    if (it != iconCache.end())
        return it->second;

    if (!pSidlMgr)
        return nullptr;
    CTextureAnimation* temp = pSidlMgr->FindAnimation("A_SpellGems");
    if (!temp)
        return nullptr;

    CTextureAnimation* icon = new CTextureAnimation(*temp);
    icon->SetCurCell(spellIcon);
    iconCache[spellIcon] = icon;
    return icon;
}

bool HBImGuiOverlay::IsBarRenderedForSpawn(PlayerClient* pSpawn,
    const std::unordered_set<PlayerClient*>& renderedBarSpawns)
{
    return renderedBarSpawns.count(pSpawn) > 0;
}

//----------------------------------------------------------------------------
// Main draw function
//----------------------------------------------------------------------------

void HBImGuiOverlay::Draw(const std::vector<BarEntry>& bars, const HealthBarConfig& config,
    std::unordered_map<int, CTextureAnimation*>& iconCache)
{
    if (!config.global.Enabled || bars.empty())
        return;

    ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImDrawList* drawList = ImGui::GetBackgroundDrawList(viewport);
    float vpX = viewport->Pos.x;
    float vpY = viewport->Pos.y;
    ImFont* font = ImGui::GetFont();

    for (const auto& bar : bars)
    {
        const UnitProfile& prof = config.GetProfile(bar.unitType);

        // Text layers
        for (int li = 0; li < MAX_TEXT_LAYERS; li++)
        {
            const TextLayer& tl = prof.textLayers[li];
            if (!tl.enabled || tl.formatString[0] == '\0') continue;

            char text[256];
            ExpandTextTemplate(tl.formatString, bar, text, sizeof(text));
            if (text[0] == '\0') continue;

            ImFont* font = ResolveFont(tl.fontIndex);

            float ax, ay;
            ResolveAnchor((AnchorPoint)tl.anchor,
                bar.screenX, bar.screenY, bar.screenWidth, bar.screenHeight, ax, ay);
            ax += tl.offsetX + vpX;
            ay += tl.offsetY + vpY;

            float fs = tl.fontSize > 0.0f ? tl.fontSize
                     : std::clamp(bar.screenHeight * tl.fontScale, 8.0f, 24.0f);

            ImU32 color = ResolveLayerColor(tl, bar, prof);
            ImVec2 textSize = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, text);

            // Derive text alignment from the anchor point so text sits
            // outside the bar edge rather than straddling it.
            float textX;
            switch ((AnchorPoint)tl.anchor)
            {
            case AnchorPoint::TopLeft:  case AnchorPoint::Left:  case AnchorPoint::BottomLeft:
                textX = ax; break;
            case AnchorPoint::TopRight: case AnchorPoint::Right: case AnchorPoint::BottomRight:
                textX = ax - textSize.x; break;
            default:
                textX = ax - textSize.x * 0.5f; break;
            }
            float textY;
            switch ((AnchorPoint)tl.anchor)
            {
            case AnchorPoint::TopLeft:  case AnchorPoint::Top:  case AnchorPoint::TopRight:
                textY = ay - textSize.y; break;
            case AnchorPoint::BottomLeft: case AnchorPoint::Bottom: case AnchorPoint::BottomRight:
                textY = ay; break;
            default:
                textY = ay - textSize.y * 0.5f; break;
            }

            switch ((TextStyle)tl.style)
            {
            case TextStyle::Outline:
                DrawShadowedText(drawList, font, fs, textX, textY, color, text, false);
                break;
            case TextStyle::Shadow:
                drawList->AddText(font, fs, ImVec2(textX + 1, textY + 1),
                    IM_COL32(0, 0, 0, 180), text);
                drawList->AddText(font, fs, ImVec2(textX, textY), color, text);
                break;
            case TextStyle::Plain:
                drawList->AddText(font, fs, ImVec2(textX, textY), color, text);
                break;
            }
        }

        // Health cutoff markers
        if (prof.ShowCutoffMarkers)
        {
            float halfW = bar.screenWidth * 0.5f;
            float halfH = bar.screenHeight * 0.5f;
            float cx0 = bar.screenX - halfW + vpX;
            float cy0 = bar.screenY - halfH + vpY;
            float cy1 = cy0 + bar.screenHeight;

            ImU32 lineColor = IM_COL32(
                (int)(prof.CutoffMarkerColor[0] * 255),
                (int)(prof.CutoffMarkerColor[1] * 255),
                (int)(prof.CutoffMarkerColor[2] * 255),
                (int)(prof.CutoffMarkerColor[3] * 255));

            for (int m = 0; m < prof.NumCutoffMarkers && m < 3; m++)
            {
                float t = prof.CutoffThresholds[m];
                if (t <= 0.0f || t >= 1.0f) continue;
                float lineX = cx0 + bar.screenWidth * t;
                drawList->AddLine(ImVec2(lineX, cy0), ImVec2(lineX, cy1), lineColor, 1.0f);
            }
        }

        // Execute marker (pulse border when HP below threshold)
        if (prof.ShowExecuteMarker && bar.hpPct <= prof.ExecuteThreshold && bar.hpPct > 0.0f)
        {
            float halfW = bar.screenWidth * 0.5f;
            float halfH = bar.screenHeight * 0.5f;
            float ex0 = bar.screenX - halfW + vpX;
            float ey0 = bar.screenY - halfH + vpY;
            float ex1 = ex0 + bar.screenWidth;
            float ey1 = ey0 + bar.screenHeight;

            // Pulsing effect based on time
            float time = (float)ImGui::GetTime();
            float pulse = sinf(time * 6.0f) * 0.5f + 0.5f;
            int alpha = (int)(prof.ExecuteMarkerColor[3] * 255 * (0.3f + 0.7f * pulse));
            ImU32 execColor = IM_COL32(
                (int)(prof.ExecuteMarkerColor[0] * 255),
                (int)(prof.ExecuteMarkerColor[1] * 255),
                (int)(prof.ExecuteMarkerColor[2] * 255),
                alpha);

            // Draw pulsing border around bar
            float border = 2.0f;
            drawList->AddRect(ImVec2(ex0 - border, ey0 - border), ImVec2(ex1 + border, ey1 + border),
                execColor, 0.0f, 0, border);
        }

        // Target marker
        if (prof.ShowTargetMarker && bar.isTarget)
        {
            float ax, ay;
            ResolveAnchor((AnchorPoint)prof.TargetMarkerAnchor,
                bar.screenX, bar.screenY, bar.screenWidth, bar.screenHeight, ax, ay);
            ax += prof.TargetMarkerOffsetX + vpX;
            ay += prof.TargetMarkerOffsetY + vpY;

            float baseSz = std::clamp(bar.screenHeight * 0.4f, 3.0f, 8.0f) * prof.TargetMarkerSize;
            ImU32 markerColor = IM_COL32(
                (int)(prof.TargetMarkerColor[0] * 255),
                (int)(prof.TargetMarkerColor[1] * 255),
                (int)(prof.TargetMarkerColor[2] * 255),
                (int)(prof.TargetMarkerColor[3] * 255));
            ImU32 outlineColor = IM_COL32(0, 0, 0, 200);

            switch (prof.TargetMarkerStyle)
            {
            case 0: // Diamond (existing)
            {
                ImVec2 pts[4] = {
                    { ax, ay - baseSz }, { ax + baseSz, ay }, { ax, ay + baseSz }, { ax - baseSz, ay }
                };
                drawList->AddConvexPolyFilled(pts, 4, markerColor);
                drawList->AddPolyline(pts, 4, outlineColor, ImDrawFlags_Closed, 1.0f);
                break;
            }
            case 1: // Arrows (two triangles pointing inward)
            {
                float hw = bar.screenWidth * 0.5f + baseSz * 2;
                // Left arrow pointing right
                ImVec2 lpts[3] = {
                    { ax - hw - baseSz, ay },
                    { ax - hw, ay - baseSz },
                    { ax - hw, ay + baseSz }
                };
                drawList->AddTriangleFilled(lpts[0], lpts[1], lpts[2], markerColor);
                drawList->AddTriangle(lpts[0], lpts[1], lpts[2], outlineColor, 1.0f);
                // Right arrow pointing left
                ImVec2 rpts[3] = {
                    { ax + hw + baseSz, ay },
                    { ax + hw, ay - baseSz },
                    { ax + hw, ay + baseSz }
                };
                drawList->AddTriangleFilled(rpts[0], rpts[1], rpts[2], markerColor);
                drawList->AddTriangle(rpts[0], rpts[1], rpts[2], outlineColor, 1.0f);
                break;
            }
            case 2: // Glow (rounded rect outline)
            {
                float hw = bar.screenWidth * 0.5f + baseSz;
                float hh = bar.screenHeight * 0.5f + baseSz;
                float rounding = baseSz * 0.5f;
                // Use bar center for glow
                float cx = bar.screenX + vpX;
                float cy = bar.screenY + vpY;
                drawList->AddRect(ImVec2(cx - hw, cy - hh), ImVec2(cx + hw, cy + hh),
                    markerColor, rounding, 0, baseSz * 0.5f);
                break;
            }
            case 3: // Brackets [ ] at bar edges
            {
                float hw = bar.screenWidth * 0.5f + 2;
                float hh = bar.screenHeight * 0.5f + 2;
                float cx = bar.screenX + vpX;
                float cy = bar.screenY + vpY;
                float bracketW = baseSz * 1.5f;
                float thick = std::max(1.0f, baseSz * 0.3f);
                // Left bracket [
                drawList->AddLine(ImVec2(cx - hw, cy - hh), ImVec2(cx - hw + bracketW, cy - hh), markerColor, thick);
                drawList->AddLine(ImVec2(cx - hw, cy - hh), ImVec2(cx - hw, cy + hh), markerColor, thick);
                drawList->AddLine(ImVec2(cx - hw, cy + hh), ImVec2(cx - hw + bracketW, cy + hh), markerColor, thick);
                // Right bracket ]
                drawList->AddLine(ImVec2(cx + hw - bracketW, cy - hh), ImVec2(cx + hw, cy - hh), markerColor, thick);
                drawList->AddLine(ImVec2(cx + hw, cy - hh), ImVec2(cx + hw, cy + hh), markerColor, thick);
                drawList->AddLine(ImVec2(cx + hw - bracketW, cy + hh), ImVec2(cx + hw, cy + hh), markerColor, thick);
                break;
            }
            case 4: // Underline
            {
                float hw = bar.screenWidth * 0.5f;
                float cx = bar.screenX + vpX;
                float cy = bar.screenY + vpY;
                float bottomY = cy + bar.screenHeight * 0.5f + 1;
                float thick = std::max(2.0f, baseSz * 0.5f);
                drawList->AddLine(ImVec2(cx - hw, bottomY), ImVec2(cx + hw, bottomY), markerColor, thick);
                break;
            }
            }
        }

        // Cast bar (show when casting or during interrupt flash)
        if (prof.ShowCastBar && (bar.castInfo.isCasting || bar.castInfo.wasInterrupted))
        {
            float ax, ay;
            ResolveAnchor((AnchorPoint)prof.CastBarAnchor,
                bar.screenX, bar.screenY, bar.screenWidth, bar.screenHeight, ax, ay);
            ax += prof.CastBarOffsetX + vpX;
            ay += prof.CastBarOffsetY + vpY;

            float cbW = bar.screenWidth;
            float cbH = (float)prof.CastBarHeight;

            AnchorPoint cbAp = (AnchorPoint)prof.CastBarAnchor;
            float x0;
            switch (cbAp)
            {
            case AnchorPoint::TopLeft:  case AnchorPoint::Left:  case AnchorPoint::BottomLeft:
                x0 = ax; break;
            case AnchorPoint::TopRight: case AnchorPoint::Right: case AnchorPoint::BottomRight:
                x0 = ax - cbW; break;
            default:
                x0 = ax - cbW * 0.5f; break;
            }

            float y0;
            switch (cbAp)
            {
            case AnchorPoint::TopLeft:  case AnchorPoint::Top:  case AnchorPoint::TopRight:
                y0 = ay - cbH; break;
            case AnchorPoint::BottomLeft: case AnchorPoint::Bottom: case AnchorPoint::BottomRight:
                y0 = ay; break;
            default:
                y0 = ay - cbH * 0.5f; break;
            }

            // Select color based on state
            float cr, cg, cb;
            if (bar.castInfo.wasInterrupted)
                { cr = prof.CastBarColorInterrupt[0]; cg = prof.CastBarColorInterrupt[1]; cb = prof.CastBarColorInterrupt[2]; }
            else if (bar.castInfo.isUninterruptible)
                { cr = prof.CastBarColorUninterruptible[0]; cg = prof.CastBarColorUninterruptible[1]; cb = prof.CastBarColorUninterruptible[2]; }
            else
                { cr = prof.CastBarColorNormal[0]; cg = prof.CastBarColorNormal[1]; cb = prof.CastBarColorNormal[2]; }

            ImU32 fillColor = IM_COL32((int)(cr * 255), (int)(cg * 255), (int)(cb * 255), 230);

            // Interrupt flash: pulse the alpha
            if (bar.castInfo.wasInterrupted && bar.castInfo.interruptFlashTimer > 0)
            {
                float pulse = sinf(bar.castInfo.interruptFlashTimer * 20.0f) * 0.5f + 0.5f;
                int alpha = (int)(100 + pulse * 155);
                fillColor = IM_COL32((int)(cr * 255), (int)(cg * 255), (int)(cb * 255), alpha);
            }

            // Border
            drawList->AddRectFilled(ImVec2(x0 - 1, y0 - 1), ImVec2(x0 + cbW + 1, y0 + cbH + 1),
                IM_COL32(0, 0, 0, 180));
            // Background with configurable opacity
            drawList->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + cbW, y0 + cbH),
                IM_COL32(30, 30, 30, (int)(prof.CastBarBgOpacity * 255)));

            // Fill bar (for interrupt flash, show full bar width)
            float fillW = bar.castInfo.wasInterrupted ? cbW : cbW * bar.castInfo.progress;
            if (fillW > 0.5f)
            {
                drawList->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + fillW, y0 + cbH),
                    fillColor);
            }

            // Spell icon to the left of cast bar
            if (prof.CastBarShowIcon && bar.castInfo.spellId > 0)
            {
                EQ_Spell* pSpell = GetSpellByID(bar.castInfo.spellId);
                if (pSpell && pSpell->SpellIcon > 0)
                {
                    float iconSz = std::max(cbH, 12.0f);
                    CTextureAnimation* castIcon = GetCachedSpellIcon(pSpell->SpellIcon, iconCache);
                    if (castIcon)
                    {
                        // Need a small ImGui window context for DrawTextureAnimation
                        char iconWinName[32];
                        snprintf(iconWinName, sizeof(iconWinName), "##HBCastIcon%d", bar.spawnID);
                        ImGui::SetNextWindowPos(ImVec2(x0 - iconSz - 2, y0));
                        ImGui::SetNextWindowSize(ImVec2(iconSz, iconSz));
                        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
                        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
                        if (ImGui::Begin(iconWinName, nullptr,
                            ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
                            ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBringToFrontOnFocus |
                            ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBackground |
                            ImGuiWindowFlags_NoSavedSettings))
                        {
                            ImGui::SetCursorScreenPos(ImVec2(x0 - iconSz - 2, y0));
                            mq::imgui::DrawTextureAnimation(castIcon, CXSize((int)iconSz, (int)iconSz), MQColor(255, 255, 255));
                        }
                        ImGui::End();
                        ImGui::PopStyleColor();
                        ImGui::PopStyleVar();
                    }
                }
            }

            // Spell name text
            if (bar.castInfo.spellName[0] != '\0')
            {
                float fs = std::clamp(cbH * 0.9f, 8.0f, 14.0f);
                DrawShadowedText(drawList, font, fs, ax, y0 + (cbH - fs) * 0.5f,
                    IM_COL32(255, 255, 255, 255), bar.castInfo.spellName);
            }
        }

        // Mez/Stun state overlay
        if (bar.isMezzed)
        {
            float ax, ay;
            ResolveAnchor(AnchorPoint::Top,
                bar.screenX, bar.screenY, bar.screenWidth, bar.screenHeight, ax, ay);
            ax += vpX;
            ay += vpY - 2.0f; // slightly above the bar

            const char* ccText = "MEZZED";
            float fs = std::clamp(bar.screenHeight * 1.2f, 10.0f, 16.0f);

            // Pulsing alpha for visibility
            float pulse = sinf((float)MQGetTickCount64() / 200.0f) * 0.3f + 0.7f;
            int alpha = (int)(pulse * 255.0f);
            ImU32 ccColor = IM_COL32(255, 100, 255, alpha); // magenta pulse

            DrawShadowedText(drawList, font, fs, ax, ay - fs,
                ccColor, ccText);
        }
    }

    // Buff icons
    if (!s_pIconFallback && pSidlMgr)
    {
        if (CTextureAnimation* temp = pSidlMgr->FindAnimation("A_SpellGems"))
            s_pIconFallback = new CTextureAnimation(*temp);
    }

    {
        int buffBarIdx = 0;
        for (const auto& bar : bars)
        {
            if (bar.buffCount <= 0) continue;
            const UnitProfile& prof = config.GetProfile(bar.unitType);
            if (!prof.ShowBuffs) continue;

            float iconSize = (float)prof.BuffIconSize;
            float totalW = bar.buffCount * iconSize;

            float ax, ay;
            ResolveAnchor((AnchorPoint)prof.BuffAnchor,
                bar.screenX, bar.screenY, bar.screenWidth, bar.screenHeight, ax, ay);
            ax += prof.BuffOffsetX + vpX;
            ay += prof.BuffOffsetY + vpY;

            AnchorPoint ap = (AnchorPoint)prof.BuffAnchor;
            float startX, startY;
            switch (ap)
            {
            case AnchorPoint::TopLeft:  case AnchorPoint::Left:  case AnchorPoint::BottomLeft:
                startX = ax; break;
            case AnchorPoint::TopRight: case AnchorPoint::Right: case AnchorPoint::BottomRight:
                startX = ax - totalW; break;
            default:
                startX = ax - totalW * 0.5f; break;
            }
            switch (ap)
            {
            case AnchorPoint::TopLeft:  case AnchorPoint::Top:  case AnchorPoint::TopRight:
                startY = ay - iconSize; break;
            case AnchorPoint::BottomLeft: case AnchorPoint::Bottom: case AnchorPoint::BottomRight:
                startY = ay; break;
            default:
                startY = ay - iconSize * 0.5f; break;
            }

            ImGui::SetNextWindowPos(ImVec2(startX, startY));
            ImGui::SetNextWindowSize(ImVec2(totalW, iconSize));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
            ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));

            char winName[32];
            snprintf(winName, sizeof(winName), "##HBBuff%d", buffBarIdx++);
            if (ImGui::Begin(winName, nullptr,
                ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
                ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBringToFrontOnFocus |
                ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBackground |
                ImGuiWindowFlags_NoSavedSettings))
            {
                ImDrawList* wdl = ImGui::GetWindowDrawList();

                for (int i = 0; i < bar.buffCount; i++)
                {
                    float ix = startX + i * iconSize;
                    float iy = startY;
                    const BuffIconInfo& bi = bar.buffs[i];

                    ImGui::SetCursorScreenPos(ImVec2(ix, iy));
                    MQColor tint = bi.isBeneficial
                        ? MQColor(255, 255, 255)
                        : MQColor(255, 128, 128);
                    CXSize drawSize((int)iconSize, (int)iconSize);

                    if (bi.pIcon)
                    {
                        mq::imgui::DrawTextureAnimation(bi.pIcon, drawSize, tint);
                    }
                    else if (CTextureAnimation* cachedIcon = GetCachedSpellIcon(bi.spellIcon, iconCache))
                    {
                        mq::imgui::DrawTextureAnimation(cachedIcon, drawSize, tint);
                    }

                    // Spiral cooldown overlay
                    if (bi.totalSec > 0 && bi.remainSec >= 0)
                    {
                        float elapsed = 1.0f - (bi.remainSec / bi.totalSec);
                        elapsed = std::clamp(elapsed, 0.0f, 1.0f);

                        if (elapsed > 0.001f)
                        {
                            float cx = ix + iconSize * 0.5f;
                            float cy = iy + iconSize * 0.5f;
                            float radius = iconSize * 0.5f;

                            if (elapsed >= 0.999f)
                            {
                                wdl->AddCircleFilled(ImVec2(cx, cy), radius, IM_COL32(0, 0, 0, 140), 32);
                            }
                            else
                            {
                                float startAng = -3.14159265f * 0.5f;
                                float endAng = startAng + elapsed * 3.14159265f * 2.0f;
                                wdl->PathClear();
                                wdl->PathLineTo(ImVec2(cx, cy));
                                wdl->PathArcTo(ImVec2(cx, cy), radius, startAng, endAng, 32);
                                wdl->PathFillConvex(IM_COL32(0, 0, 0, 140));
                            }
                        }
                    }

                    // Timer text
                    if (bi.remainSec > 0)
                    {
                        int secs = (int)(bi.remainSec + 0.5f);
                        if (secs > 0)
                        {
                            char timeBuf[16];
                            if (secs >= 3600)
                                snprintf(timeBuf, sizeof(timeBuf), "%dh", secs / 3600);
                            else if (secs >= 60)
                                snprintf(timeBuf, sizeof(timeBuf), "%dm", secs / 60);
                            else
                                snprintf(timeBuf, sizeof(timeBuf), "%d", secs);

                            float fs = std::max(iconSize * 0.45f, 8.0f);
                            ImVec2 tsz = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, timeBuf);
                            float tx = ix + (iconSize - tsz.x) * 0.5f;
                            float ty = iy + iconSize - tsz.y - 1.0f;

                            wdl->AddText(font, fs, ImVec2(tx + 1, ty + 1), IM_COL32(0, 0, 0, 220), timeBuf);
                            wdl->AddText(font, fs, ImVec2(tx, ty), IM_COL32(255, 255, 255, 255), timeBuf);
                        }
                    }
                }
            }
            ImGui::End();
            ImGui::PopStyleColor();
            ImGui::PopStyleVar();
        }
    }
}
