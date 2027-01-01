#include "Hud.h"
#include "../core/I18n.h"
#include "../scene/Scene.h"
#include "../scene/Player.h"
#include "../scripting/ScriptEngine.h"
#include "Badges.h"
#include "../core/Voice.h"
#include "../core/Audio.h"
#include "../core/Brand.h"
#include "CoreTheme.h"
#include "VoiceTag.h"

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <string>
#include <unordered_map>
#include <vector>

namespace Hud {

namespace {
void shadowText(ImDrawList* dl, ImFont* font, float size, ImVec2 pos, ImU32 col, const char* text, float wrap = 0.0f) {
    dl->AddText(font, size, ImVec2(pos.x + 2, pos.y + 2), IM_COL32(0, 0, 0, 160), text, nullptr, wrap);
    dl->AddText(font, size, pos, col, text, nullptr, wrap);
}

// --- Themes (CoreTheme.h): the game's look for the built-in UI -------------------------
using CoreTheme::Look;
using CoreTheme::Rect;
// Where the health bar and player list were last drawn, so the big message and the script
// labels can keep clear of them (they're drawn before the list, so this is last frame's).
Rect g_healthRect, g_listRect, g_hotbarRect;   // (g_hotbarRect: last frame's hotbar, for the player list)

ImU32 col3(const glm::vec3& c, float a = 1.0f) {
    auto b = [](float v) { return (int)std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f); };
    return IM_COL32(b(c.r), b(c.g), b(c.b), b(a));
}
ImU32 col4(const glm::vec4& c, float alphaMul = 1.0f) { return col3(glm::vec3(c), c.a * alphaMul); }
bool lightPanel(const Look& l) { return 0.299f * l.panel.r + 0.587f * l.panel.g + 0.114f * l.panel.b > 0.6f && l.panel.a > 0.6f; }
Look lookFor(const CoreUiStyle* ui, ImVec2 min, ImVec2 max, const PlayerListStyle* list = nullptr) {
    static const CoreUiStyle kDefault;
    return CoreTheme::resolve(ui ? *ui : kDefault, max.x - min.x, max.y - min.y, list);
}
Rect rectOf(ImVec2 a, ImVec2 b) { return {a.x, a.y, b.x, b.y}; }
float fontSize(const Look& l) { return std::floor(ImGui::GetFontSize() * l.scale); }

// Words in the theme: bold draws them twice, a hair apart.
void themeText(ImDrawList* dl, const Look& l, float size, ImVec2 pos, ImU32 col, const char* text, float wrap = 0.0f,
               bool shadow = false) {
    ImFont* font = ImGui::GetFont();
    if (shadow) dl->AddText(font, size, ImVec2(pos.x + 1, pos.y + 1.5f), IM_COL32(0, 0, 0, 150), text, nullptr, wrap);
    dl->AddText(font, size, pos, col, text, nullptr, wrap);
    if (l.bold) dl->AddText(font, size, ImVec2(pos.x + std::max(0.6f, size * 0.035f), pos.y), col, text, nullptr, wrap);
}
ImVec2 measure(const Look& l, float size, const char* text, float wrap = 0.0f) {
    ImVec2 s = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, wrap, text);
    if (l.bold) s.x += std::max(0.6f, size * 0.035f);
    return s;
}
std::string upperIf(const Look& l, std::string s) {
    if (l.upper) for (char& c : s) c = (char)std::toupper((unsigned char)c);
    return s;
}
// A box in the theme: soft shadow, fill, then the edge (glowing for Neon).
void panelBox(ImDrawList* dl, const Look& l, ImVec2 a, ImVec2 b, ImDrawFlags flags = ImDrawFlags_RoundCornersAll,
              bool hi = false, float alphaMul = 1.0f) {
    const float r = std::min(l.radius, std::min(b.x - a.x, b.y - a.y) * 0.5f);
    if (l.shadow && alphaMul > 0.5f) Brand::shadow(dl, a, b, r, 10.0f, lightPanel(l) ? 0.18f : 0.28f);
    dl->AddRectFilled(a, b, col4(hi ? l.panelHi : l.panel, alphaMul), r, flags);
    if (l.border.a > 0.0f) {
        if (l.glow)
            for (int i = 3; i >= 1; --i)
                dl->AddRect(ImVec2(a.x - i, a.y - i), ImVec2(b.x + i, b.y + i), col4(l.border, 0.12f * alphaMul), r + i, flags, 2.0f);
        dl->AddRect(a, b, col4(l.border, alphaMul), r, flags, l.borderWidth);
    }
}
// A small tip box (hovering a tool, a badge, the list's title).
void tipBox(ImDrawList* dl, const Look& l, ImVec2 at, const char* text, bool above = true) {
    const float fs = std::floor(ImGui::GetFontSize() * std::max(0.9f, l.scale * 0.9f));
    const ImVec2 ts = measure(l, fs, text);
    const ImVec2 a(std::floor(at.x - ts.x * 0.5f - 8), above ? at.y - ts.y - 14 : at.y + 4);
    const ImVec2 b(a.x + ts.x + 16, a.y + ts.y + 8);
    Look solid = l;
    solid.panel.a = std::max(0.92f, l.panel.a);
    solid.shadow = true;
    panelBox(dl, solid, a, b);
    themeText(dl, l, fs, ImVec2(a.x + 8, a.y + 4), col3(l.text), text);
}
// A heart (health bar).
void drawHeart(ImDrawList* dl, ImVec2 c, float size, ImU32 col) {
    const float r = size * 0.27f;
    dl->AddCircleFilled(ImVec2(c.x - r * 0.95f, c.y - r * 0.35f), r, col, 16);
    dl->AddCircleFilled(ImVec2(c.x + r * 0.95f, c.y - r * 0.35f), r, col, 16);
    dl->AddTriangleFilled(ImVec2(c.x - r * 1.9f, c.y - r * 0.05f), ImVec2(c.x + r * 1.9f, c.y - r * 0.05f),
                          ImVec2(c.x, c.y + size * 0.48f), col);
}
} // namespace

namespace { int hotbarCount(Scene& scene); }

namespace {
// The old health bar, exactly (Classic theme).
void classicHealth(ImDrawList* dl, const Look& l, const Rect& r, float frac, const Humanoid& h, bool numbers) {
    const ImVec2 a(r.x0, r.y0), b(r.x1, r.y1);
    const float w = r.w();
    dl->AddRectFilled(ImVec2(a.x - 3, a.y - 3), ImVec2(b.x + 3, b.y + 3), IM_COL32(0, 0, 0, 140), 6);
    ImU32 col = col3(frac > 0.5f ? l.healthHigh : frac > 0.2f ? l.healthMid : l.healthLow);
    dl->AddRectFilled(a, ImVec2(a.x + w * frac, b.y), col, 4);
    if (!numbers) return;
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.0f / %.0f", h.health, h.maxHealth);
    ImVec2 ts = ImGui::CalcTextSize(buf);
    dl->AddText(ImVec2(a.x + (w - ts.x) * 0.5f, a.y + (r.h() - ts.y) * 0.5f), IM_COL32(255, 255, 255, 230), buf);
}

// The themed health bar: a heart, a rounded bar that slides to the new health (with a pale
// "just lost" piece that drains after it), and the numbers. Pulses red when nearly dead.
void themedHealth(ImDrawList* dl, const Look& l, const Rect& r, float frac, const Humanoid& h, bool numbers, bool warn) {
    static float shown = -1.0f, ghost = -1.0f, ghostWait = 0.0f;
    if (!l.animations) { shown = ghost = frac; ghostWait = 0.0f; }
    const float dt = std::min(0.1f, ImGui::GetIO().DeltaTime);
    if (shown < 0.0f || frac > ghost) { shown = frac; ghost = frac; }
    if (frac < shown) ghostWait = 0.45f;   // just got hurt: hold the pale piece a moment
    shown += (frac - shown) * std::min(1.0f, dt * 12.0f);
    if (ghostWait > 0.0f) ghostWait -= dt;
    else ghost = std::max(frac, ghost - dt * 0.6f);
    if (frac > shown) shown = frac;

    const ImVec2 a(r.x0, r.y0), b(r.x1, r.y1);
    const float H = r.h(), pad = std::max(3.0f, H * 0.16f);
    const float t = (float)ImGui::GetTime();
    const bool low = frac > 0.0f && frac <= 0.25f;
    Look box = l;
    if (low && warn) box.border = glm::vec4(l.healthLow, l.animations ? 0.55f + 0.45f * std::sin(t * 8.0f) : 1.0f);
    panelBox(dl, box, a, b);
    float x0 = a.x + pad;
    if (l.heart) {   // the heart, beating faster when you're low
        const float beat = !l.animations ? 1.0f : 1.0f + (low ? 0.12f : 0.05f) * std::max(0.0f, std::sin(t * (low ? 10.0f : 3.0f)));
        drawHeart(dl, ImVec2(a.x + H * 0.55f, a.y + H * 0.5f), H * 0.62f * beat, col3(frac > 0.0f ? l.healthLow : l.muted));
        x0 = a.x + H * 1.05f;
    }
    const ImVec2 t0(x0, a.y + pad), t1(b.x - pad, b.y - pad);
    const float tw = t1.x - t0.x, tr = std::min(l.radius, (t1.y - t0.y) * 0.5f);
    dl->AddRectFilled(t0, t1, IM_COL32(0, 0, 0, lightPanel(l) ? 30 : 90), tr);
    const glm::vec3 c = frac > 0.5f ? l.healthHigh : frac > 0.25f ? l.healthMid : l.healthLow;
    if (ghost > shown + 0.002f)
        dl->AddRectFilled(ImVec2(t0.x + tw * shown - tr, t0.y), ImVec2(t0.x + tw * ghost, t1.y), col3(glm::mix(c, glm::vec3(1.0f), 0.65f), 0.85f), tr);
    if (shown > 0.001f) {
        const ImVec2 f1(t0.x + std::max(tw * shown, tr * 2.0f), t1.y);
        Brand::gradientRect(dl, t0, f1, col3(c * 0.78f), col3(glm::mix(c, glm::vec3(1.0f), 0.18f)), tr, false);
        // A thin shine along the top.
        dl->AddRectFilled(ImVec2(t0.x + tr * 0.5f, t0.y + 1), ImVec2(f1.x - tr * 0.5f, t0.y + std::max(2.0f, (t1.y - t0.y) * 0.28f)),
                          IM_COL32(255, 255, 255, 55), tr);
    }
    if (numbers) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%.0f / %.0f", std::max(0.0f, h.health), h.maxHealth);
        const float fs = std::max(11.0f, std::floor((t1.y - t0.y) * 0.95f));
        const ImVec2 ts = measure(l, fs, buf);
        themeText(dl, l, fs, ImVec2(std::floor(t0.x + (tw - ts.x) * 0.5f), std::floor(t0.y + (t1.y - t0.y - ts.y) * 0.5f)),
                  IM_COL32(255, 255, 255, 240), buf, 0.0f, true);
    }
}
} // namespace

void draw(ImDrawList* dl, ImVec2 min, ImVec2 max, Scene& scene, const GuiState& gui, float topOffset, bool character) {
    I18n::Pause keep;   // text the game made stays as it is
    ImFont* font = ImGui::GetFont();
    float   base = ImGui::GetFontSize();
    const CoreUiStyle& ui = scene.world().coreUi;
    const Look L = lookFor(&ui, min, max);
    const Rect screen = rectOf(min, max);
    g_healthRect = Rect{};

    // --- Health bar (top-right unless the game moved it) --- (StarterGui:SetCoreGuiEnabled(Enum.CoreGuiType.Health, false) hides it)
    if (Player* p = character ? scene.player() : nullptr) {
        const Humanoid& h = p->humanoid();
        const bool showBar = scene.coreGui().enabled("Health");
        float frac = h.maxHealth > 0 ? std::clamp(h.health / h.maxHealth, 0.0f, 1.0f) : 0.0f;
        if (showBar) {
            const int tools = hotbarCount(scene);
            const Rect r = CoreTheme::healthRect(L, ui, screen, tools > 0, tools > 0 ? g_hotbarRect : Rect{});
            if (L.classic) classicHealth(dl, L, r, frac, h, ui.healthNumbers);
            else themedHealth(dl, L, r, frac, h, ui.healthNumbers, ui.lowHealthWarning);
            g_healthRect = r;
        }

        if (p->isDead() && ui.showDeathScreen) {
            const char* oof = ui.deathText.empty() ? I18n::tr("You died!") : ui.deathText.c_str();
            float big = base * 3.0f * (L.classic ? 1.0f : L.scale);
            ImVec2 s = font->CalcTextSizeA(big, FLT_MAX, 0, oof);
            ImVec2 c((min.x + max.x) * 0.5f, (min.y + max.y) * 0.4f);
            char r[48];
            std::snprintf(r, sizeof(r), I18n::tr("Respawning in %.0f..."), std::max(0.0f, p->respawnIn()) + 0.49f);
            if (L.classic) {
                shadowText(dl, font, big, ImVec2(c.x - s.x * 0.5f, c.y - s.y * 0.5f), ui.healthLow ? col3(*ui.healthLow) : IM_COL32(255, 90, 80, 255), oof);
                ImVec2 rs = ImGui::CalcTextSize(r);
                shadowText(dl, font, base, ImVec2(c.x - rs.x * 0.5f, c.y + s.y * 0.6f), IM_COL32(255, 255, 255, 230), r);
            } else {
                const float fs = fontSize(L);
                const std::string title = upperIf(L, oof);
                s = measure(L, big, title.c_str());
                const ImVec2 rs = measure(L, fs, r);
                const float w = std::max(s.x, rs.x) + 60.0f * L.scale, hgt = s.y + rs.y + 34.0f * L.scale;
                const ImVec2 a(c.x - w * 0.5f, c.y - s.y * 0.5f - 14.0f * L.scale);
                panelBox(dl, L, a, ImVec2(a.x + w, a.y + hgt));
                dl->AddRectFilled(ImVec2(a.x + 18, a.y), ImVec2(a.x + w - 18, a.y + 3), col3(L.healthLow), 2.0f);
                themeText(dl, L, big, ImVec2(c.x - s.x * 0.5f, a.y + 12.0f * L.scale), col3(L.healthLow), title.c_str(), 0.0f, true);
                themeText(dl, L, fs, ImVec2(c.x - rs.x * 0.5f, a.y + 16.0f * L.scale + s.y), col3(L.text), r);
            }
        }
    }

    // --- Script labels (top-left, under a health bar or player list there) ---
    float y = CoreTheme::labelsTop(screen, topOffset, {g_healthRect, g_listRect});
    const float lfs = L.classic ? base : fontSize(L);
    for (const auto& [key, text] : gui.labels) {
        if (L.classic) {
            ImVec2 ts = ImGui::CalcTextSize(text.c_str());
            dl->AddRectFilled(ImVec2(min.x + 12, y - 4), ImVec2(min.x + 24 + ts.x, y + ts.y + 4),
                              IM_COL32(0, 0, 0, 130), 5);
            dl->AddText(ImVec2(min.x + 18, y), IM_COL32(255, 255, 255, 240), text.c_str());
            y += ts.y + 12;
            continue;
        }
        const ImVec2 ts = measure(L, lfs, text.c_str());
        const float px = 12.0f * L.scale, py = 6.0f * L.scale;
        const ImVec2 a(min.x + 16, y), b(min.x + 16 + ts.x + px * 2, y + ts.y + py * 2);
        panelBox(dl, L, a, b);
        dl->AddRectFilled(ImVec2(a.x, a.y + 5), ImVec2(a.x + 3, b.y - 5), col3(L.accent), 1.5f);
        themeText(dl, L, lfs, ImVec2(a.x + px, a.y + py), col3(L.text), text.c_str());
        y = b.y + 8.0f * L.scale;
    }

    // --- Big message (centre, kept clear of the player list and health bar) ---
    if (!gui.message.empty()) {
        // Big, but never wider than the screen: long messages wrap onto more
        // lines, and very long ones get smaller (phones held sideways are narrow).
        const float wrap = std::max(120.0f, (max.x - min.x) - 80.0f);
        const float ms = std::clamp(ui.messageScale, 0.6f, 2.0f);
        float big = std::floor(base * 2.0f * (L.classic ? 1.0f : std::min(L.scale, 1.4f)) * ms);
        ImVec2 s = font->CalcTextSizeA(big, FLT_MAX, wrap, gui.message.c_str());
        if (s.y > big * 2.6f) { big = std::floor(base * 1.4f * ms); s = font->CalcTextSizeA(big, FLT_MAX, wrap, gui.message.c_str()); }
        if (L.bold && !L.classic) s.x += std::max(0.6f, big * 0.035f);
        // Touch screens: a bit lower, clear of the buttons and the player list.
        const float wantY = CoreTheme::messageY(ui, screen, topOffset > 0.0f);
        const float px = L.classic ? 18.0f : 24.0f * L.scale, py = L.classic ? 10.0f : 14.0f * L.scale;
        const Rect box = CoreTheme::messageRect(screen, s.x + px * 2, s.y + py * 2, wantY, {g_listRect, g_healthRect});
        if (L.classic) {
            dl->AddRectFilled(ImVec2(box.x0, box.y0), ImVec2(box.x1, box.y1), IM_COL32(0, 0, 0, 140), 8);
            shadowText(dl, font, big, ImVec2(box.x0 + px, box.y0 + py), IM_COL32(255, 255, 255, 255), gui.message.c_str(), wrap);
        } else {
            panelBox(dl, L, ImVec2(box.x0, box.y0), ImVec2(box.x1, box.y1));
            dl->AddRectFilled(ImVec2(box.x0 + 20, box.y0), ImVec2(box.x1 - 20, box.y0 + 3), col3(L.accent), 2.0f);
            themeText(dl, L, big, ImVec2(box.x0 + px, box.y0 + py), col3(L.text), gui.message.c_str(), wrap, !lightPanel(L));
        }
    }
}

void drawBubbles(ImDrawList* dl, ImVec2 min, ImVec2 max, Scene& scene, const glm::mat4& viewProj,
                 const std::unordered_map<std::string, std::pair<std::string, float>>& bubbles) {
    if (bubbles.empty()) return;
    I18n::Pause keep;   // what people said stays as it is
    auto drawFor = [&](SceneNode* root) {
        if (!root) return;
        auto it = bubbles.find(root->name);
        if (it == bubbles.end()) return;
        SceneNode* head = root->findChild("Head");
        glm::vec3 p = head ? glm::vec3(head->worldMatrix()[3]) : root->transform.position + glm::vec3(0, 2.4f, 0);
        glm::vec4 c = viewProj * glm::vec4(p + glm::vec3(0, 1.45f, 0), 1.0f);   // above the name tag
        if (c.w <= 0.1f) return;
        glm::vec2 ndc = glm::vec2(c) / c.w;
        ImVec2 sp(min.x + (ndc.x * 0.5f + 0.5f) * (max.x - min.x), min.y + (0.5f - ndc.y * 0.5f) * (max.y - min.y));
        const std::string& text = it->second.first;
        float wrap = 220.0f;
        ImVec2 ts = ImGui::CalcTextSize(text.c_str(), nullptr, false, wrap);
        float alpha = std::min(1.0f, it->second.second);
        ImVec2 a(sp.x - ts.x * 0.5f - 10, sp.y - ts.y - 16), b(sp.x + ts.x * 0.5f + 10, sp.y - 6);
        dl->AddRectFilled(a, b, IM_COL32(255, 255, 255, (int)(235 * alpha)), 10.0f);
        dl->AddTriangleFilled(ImVec2(sp.x - 7, b.y), ImVec2(sp.x + 7, b.y), ImVec2(sp.x, b.y + 8),
                              IM_COL32(255, 255, 255, (int)(235 * alpha)));
        dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(a.x + 10, a.y + 5),
                    IM_COL32(20, 20, 25, (int)(255 * alpha)), text.c_str(), nullptr, wrap);
    };
    if (Player* p = scene.player()) drawFor(p->root());
    for (auto& rc : scene.remotes()) drawFor(scene.findById(rc.rootId));
}

void drawNameTags(ImDrawList* dl, ImVec2 min, ImVec2 max, Scene& scene, const glm::mat4& viewProj,
                  const glm::vec3& cameraPos) {
    I18n::Pause keep;   // text the game made stays as it is
    constexpr float kShowUntil = 60.0f, kFadeFrom = 45.0f;   // units away (with the default distances)
    ImFont* font = ImGui::GetFont();
    const float size = ImGui::GetFontSize();
    // How far away a tag shows (units): Roblox's NameDisplayDistance is in studs (2 studs =
    // 1 unit here); the default 100 keeps the usual 60 units.
    auto reach = [](float studs) { return studs == 100.0f ? kShowUntil : studs * 0.5f; };
    Player* viewer = scene.player();
    const Humanoid* viewerHum = viewer && viewer->root() ? &viewer->humanoid() : nullptr;
    auto drawFor = [&](SceneNode* root, std::string name, const Humanoid* hum, bool me) {
        if (!root) return;
        float nameUntil = kShowUntil, healthUntil = kShowUntil;
        bool showName = true, showHealth = true;
        if (hum) {
            // DisplayDistanceType None, NameDisplayDistance 0 or a DisplayName of spaces: no name tag.
            if (!hum->displayName.empty()) name = hum->displayName;
            if (hum->displayDistanceType == "None") showName = showHealth = false;
            const bool viewerRule = hum->displayDistanceType == "Viewer" && viewerHum && !me;
            nameUntil = reach(viewerRule ? std::min(hum->nameDisplayDistance, viewerHum->nameDisplayDistance) : hum->nameDisplayDistance);
            healthUntil = reach(viewerRule ? std::min(hum->healthDisplayDistance, viewerHum->healthDisplayDistance) : hum->healthDisplayDistance);
            if (hum->nameDisplayDistance <= 0.0f) showName = false;
            if (hum->healthDisplayDistance <= 0.0f || hum->healthDisplayType == "AlwaysOff") showHealth = false;
        }
        if (name.find_first_not_of(" \t") == std::string::npos) showName = false;
        if (!showName && !showHealth) return;
        SceneNode* head = root->findChild("Head");
        if (!head || head->shownTransparency() > 0.5f) return;   // faded out (first person), or headless
        glm::vec3 top = glm::vec3(head->worldMatrix()[3]) + glm::vec3(0.0f, 0.75f, 0.0f);
        float dist = glm::length(top - cameraPos);
        if (dist > nameUntil) showName = false;
        if (dist > healthUntil) showHealth = false;
        if (!showName && !showHealth) return;
        const float until = std::max(showName ? nameUntil : 0.0f, showHealth ? healthUntil : 0.0f);
        const float fadeFrom = until * (kFadeFrom / kShowUntil);
        float alpha = until > fadeFrom ? std::clamp((until - dist) / (until - fadeFrom), 0.0f, 1.0f) : 1.0f;
        glm::vec4 c = viewProj * glm::vec4(top, 1.0f);
        if (c.w <= 0.1f) return;
        glm::vec2 ndc = glm::vec2(c) / c.w;
        if (std::abs(ndc.x) > 1.2f || std::abs(ndc.y) > 1.2f) return;
        ImVec2 sp(min.x + (ndc.x * 0.5f + 0.5f) * (max.x - min.x), min.y + (0.5f - ndc.y * 0.5f) * (max.y - min.y));
        ImVec2 ts = font->CalcTextSizeA(size, FLT_MAX, 0.0f, name.c_str());
        ImVec2 at(std::floor(sp.x - ts.x * 0.5f), std::floor(sp.y - ts.y));
        if (showName) {
            // White with a dark outline, readable on any background.
            const ImU32 edge = IM_COL32(0, 0, 0, (int)(200 * alpha));
            for (int dx = -1; dx <= 1; ++dx)
                for (int dy = -1; dy <= 1; ++dy)
                    if (dx || dy) dl->AddText(font, size, ImVec2(at.x + dx, at.y + dy), edge, name.c_str());
            dl->AddText(font, size, at, IM_COL32(255, 255, 255, (int)(255 * alpha)), name.c_str());
        } else {
            ts.x = 0.0f;   // (just the health bar, where the name would be)
        }
        // Someone else's health: when they've been hurt (DisplayWhenDamaged), or always (AlwaysOn).
        const bool hurt = hum && hum->health < hum->maxHealth;
        if (!me && hum && showHealth && hum->maxHealth > 0.0f && (hurt || hum->healthDisplayType == "AlwaysOn")) {
            float f = std::clamp(hum->health / hum->maxHealth, 0.0f, 1.0f);
            float w = std::max(40.0f, ts.x), y = at.y + ts.y + 2.0f;
            ImVec2 a(std::floor(sp.x - w * 0.5f), y), b(a.x + w, y + 5.0f);
            dl->AddRectFilled(a, b, IM_COL32(40, 0, 0, (int)(200 * alpha)), 2.0f);
            ImU32 col = f > 0.5f ? IM_COL32(60, 220, 80, (int)(255 * alpha))
                      : f > 0.25f ? IM_COL32(240, 200, 40, (int)(255 * alpha)) : IM_COL32(240, 60, 50, (int)(255 * alpha));
            dl->AddRectFilled(a, ImVec2(a.x + w * f, b.y), col, 2.0f);
        }
    };
    if (Player* p = scene.player(); p && !p->isDead()) drawFor(p->root(), p->root() ? p->root()->name : "", &p->humanoid(), true);
    for (auto& rc : scene.remotes())
        if (rc.alive) drawFor(scene.findById(rc.rootId), rc.name, &rc.humanoid, false);
    for (const auto& n : scene.npcs().all())
        if (!n->dead)
            if (SceneNode* r = scene.findById(n->rootId)) drawFor(r, r->name, &n->humanoid, false);
}

namespace {
constexpr float kSlotBase = 58.0f, kGapBase = 6.0f;
// The hotbar's size: the theme's scale (Classic stays 58 pixels), but never wider than the screen.
float g_hs = 1.0f;
CoreUiStyle g_hotbarUi;   // (this frame's settings, for where the hotbar goes)
float g_hotbarMargin = 16.0f;
float kSlotF() { return kSlotBase * g_hs; }
float kGapF() { return kGapBase * g_hs; }
#define kSlot (kSlotF())
#define kGap (kGapF())
bool g_backpackOpen = false;
float g_backpackScroll = 0.0f;
bool inRect(ImVec2 p, ImVec2 a, ImVec2 b) { return p.x >= a.x && p.x <= b.x && p.y >= a.y && p.y <= b.y; }
ImVec2 hotbarStart(ImVec2 min, ImVec2 max, int n) {
    return ImVec2(CoreTheme::hotbarLeft(g_hotbarUi, rectOf(min, max), n, kSlot, kGap, g_hotbarMargin), max.y - kSlot - 14.0f);
}
// The Backpack button sits just above the middle of the hotbar (the corners belong to the
// touch thumbstick and jump button), and its list opens above that.
constexpr float kPackWBase = 110.0f, kPackHBase = 28.0f, kPanelWBase = 290.0f, kPanelMaxHBase = 290.0f, kRowHBase = 31.0f;
#define kPackW (kPackWBase * g_hs)
#define kPackH (kPackHBase * g_hs)
#define kPanelW (kPanelWBase * g_hs)
#define kPanelMaxH (kPanelMaxHBase * g_hs)
#define kRowH (kRowHBase * g_hs)
void backpackButton(ImVec2 min, ImVec2 max, ImVec2& a, ImVec2& b) {
    // Over the middle of the hotbar (wherever the game put it).
    const int n = Player::kHotbarTools;
    const float left = hotbarStart(min, max, n).x, w = n * kSlot + (n - 1) * kGap;
    const float cx = g_hotbarUi.hotbarPosition == "BottomCenter" ? std::floor((min.x + max.x) * 0.5f)
                   : std::floor(std::clamp(left + w * 0.5f, min.x + kPackW * 0.5f + 4.0f, max.x - kPackW * 0.5f - 4.0f));
    const float bottom = max.y - kSlot - 14.0f - kGap;
    a = ImVec2(cx - kPackW * 0.5f, bottom - kPackH);
    b = ImVec2(cx + kPackW * 0.5f, bottom);
}
// (Tall enough for the extra tools, up to kPanelMaxH; more than that scrolls.)
void backpackPanel(ImVec2 min, ImVec2 max, int extra, ImVec2& a, ImVec2& b) {
    ImVec2 ba, bb;
    backpackButton(min, max, ba, bb);
    const float cx = (ba.x + bb.x) * 0.5f, h = std::min(kPanelMaxH, 50.0f * g_hs + extra * kRowH);
    a = ImVec2(cx - kPanelW * 0.5f, std::max(min.y + 8.0f, ba.y - kGap - h));
    b = ImVec2(cx + kPanelW * 0.5f, ba.y - kGap);
}
// StarterGui:SetCoreGuiEnabled(Enum.CoreGuiType.Backpack, false) hides the hotbar and the Backpack.
int hotbarCount(Scene& scene) {
    Player* p = scene.player();
    if (!scene.coreGui().enabled("Backpack")) return 0;
    return p && !p->isDead() ? std::min((int)p->tools().size(), Player::kHotbarTools) : 0;
}
// More tools than the hotbar holds: only then is there a Backpack to open.
bool hasBackpack(Scene& scene) {
    Player* p = scene.player();
    if (!scene.coreGui().enabled("Backpack")) return false;
    return p && !p->isDead() && (int)p->tools().size() > Player::kHotbarTools;
}
// Works out g_hs (and gives the look) for this frame's hotbar.
Look hotbarLook(Scene& scene, ImVec2 min, ImVec2 max) {
    const Look l = lookFor(&scene.world().coreUi, min, max);
    g_hotbarUi = scene.world().coreUi;
    g_hotbarMargin = l.margin;
    g_hs = (l.classic ? 1.0f : l.scale) * l.hotbar;
    const int n = std::max(1, hotbarCount(scene));
    const float fit = ((max.x - min.x) - 24.0f) / (n * (kSlotBase + kGapBase));   // all slots across the screen
    g_hs = std::max(0.5f, std::min(g_hs, fit));
    return l;
}

// The game creator's hammer: a wooden handle leaning right, with a steel head on top.
void drawHammer(ImDrawList* dl, ImVec2 c, float size) {
    const float u = size / 14.0f;
    auto P = [&](float x, float y) { return ImVec2(c.x + x * u, c.y + y * u); };
    dl->AddLine(P(-5, 6), P(2, -1), IM_COL32(0, 0, 0, 110), 3.6f * u);         // shadow so it reads on bright skies
    dl->AddLine(P(-5, 6), P(2, -1), IM_COL32(214, 150, 84, 255), 2.4f * u);     // handle
    ImVec2 head[] = {P(7.6f, -0.2f), P(4.8f, 2.6f), P(-1.6f, -3.8f), P(1.2f, -6.6f)};   // the head, across the handle
    dl->AddConvexPolyFilled(head, 4, IM_COL32(205, 212, 222, 255));
    dl->AddPolyline(head, 4, IM_COL32(0, 0, 0, 140), ImDrawFlags_Closed, 1.0f * u);
}
} // namespace

void drawSpeaker(ImDrawList* dl, ImVec2 c, float size, bool talking, bool muted, float alpha) {
    const float u = size / 14.0f;
    const float k = std::clamp(alpha, 0.0f, 1.0f);
    auto A = [&](int a) { return (int)std::lround(a * k); };
    auto P = [&](float x, float y) { return ImVec2(c.x + x * u, c.y + y * u); };
    const ImU32 body = muted ? IM_COL32(170, 170, 175, A(255)) : talking ? IM_COL32(120, 235, 140, A(255)) : IM_COL32(235, 235, 240, A(255));
    ImVec2 cone[] = {P(-6, -2.2f), P(-3, -2.2f), P(1, -6), P(1, 6), P(-3, 2.2f), P(-6, 2.2f)};
    dl->AddConvexPolyFilled(cone, 6, IM_COL32(0, 0, 0, A(120)));   // (a soft shadow first, so it reads on bright skies)
    for (ImVec2& v : cone) v.x -= 0.6f * u, v.y -= 0.6f * u;
    dl->AddConvexPolyFilled(cone, 6, body);
    if (talking && !muted) {   // waves that pulse while they talk
        const float t = (float)ImGui::GetTime();
        for (int i = 0; i < 2; ++i) {
            const float a = 0.55f + 0.45f * std::sin(t * 9.0f - i * 1.3f);
            dl->PathArcTo(P(1, 0), (3.5f + i * 3.0f) * u, -0.9f, 0.9f, 10);
            dl->PathStroke(IM_COL32(120, 235, 140, A((int)(255 * a))), 0, 1.6f * u);
        }
    }
    if (muted) dl->AddLine(P(-7, 6), P(6, -6), IM_COL32(230, 70, 70, A(255)), 2.0f * u);
}

namespace {
// Each speaker's glow, smoothed (VoiceTag::glowStep), once a frame.
struct Glow { float shown = 0.0f; int frame = -1; };
std::unordered_map<std::string, Glow> g_glow;
int g_glowTidied = 0;   // the frame the old ones were last cleared out
float glowOf(const std::string& who, float level) {
    Glow& g = g_glow[who];
    const int frame = ImGui::GetFrameCount();
    if (g.frame != frame) {
        g.shown = VoiceTag::glowStep(g.shown, level, g.frame < 0 ? 1.0f : ImGui::GetIO().DeltaTime);
        g.frame = frame;
    }
    const float shown = g.shown;
    if (VoiceTag::timeToTidy(g_glow.size(), frame, g_glowTidied)) {   // (forget the ones not drawn lately, now and then)
        g_glowTidied = frame;
        for (auto it = g_glow.begin(); it != g_glow.end();)
            it = frame - it->second.frame > VoiceTag::kTidyEvery ? g_glow.erase(it) : std::next(it);
    }
    return shown;
}
} // namespace

void drawVoiceBadge(ImDrawList* dl, ImVec2 c, float size, const std::string& who, float level, bool talking,
                    bool muted, float fade, bool hover, bool disc) {
    const float r = size * 0.82f;
    const float glow = glowOf(who, talking && !muted ? level : 0.0f);
    if (talking && !muted) {   // the green glow: bigger and brighter the louder they talk
        const float R = VoiceTag::glowRadius(r, glow);
        const int a = VoiceTag::glowAlpha(glow, fade);
        for (int i = 3; i >= 1; --i)   // soft edge: three rings, faint outside, strong inside
            dl->AddCircleFilled(c, r + (R - r) * (float)i / 3.0f, IM_COL32(120, 235, 140, a / (i + 1)), 28);
        dl->AddCircle(c, r + 1.0f, IM_COL32(120, 235, 140, (int)(a * 0.9f)), 28, 1.5f + 1.5f * glow);
    }
    if (disc) dl->AddCircleFilled(c, r, IM_COL32(0, 0, 0, (int)(130 * fade)), 24);
    if (hover) dl->AddCircle(c, r + 2.0f, IM_COL32(255, 255, 255, (int)(230 * fade)), 24, 2.0f);
    drawSpeaker(dl, ImVec2(c.x - size * 0.06f, c.y), size, talking, muted, fade);
}

void drawCaptions(ImDrawList* dl, ImVec2 min, ImVec2 max) {
    const std::vector<Audio::Caption> list = Audio::captions(3.0);
    if (list.empty()) return;
    const double now = Audio::captionClock();
    ImFont* font = ImGui::GetFont();
    const float size = ImGui::GetFontSize() * 1.15f, lineH = size + 10.0f;
    float y = max.y - 110.0f - lineH * (float)std::min<size_t>(list.size(), 5);
    for (size_t i = list.size() > 5 ? list.size() - 5 : 0; i < list.size(); ++i) {
        const Audio::Caption& c = list[i];
        std::string text = "[" + c.text + "]";
        if (c.count > 1) text += " x" + std::to_string(c.count);
        if (c.side < 0) text = "<  " + text;
        if (c.side > 0) text += "  >";
        const float fade = (float)std::clamp(3.0 - (now - c.at), 0.0, 1.0);   // fades out in its last second
        const ImVec2 ts = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text.c_str());
        const ImVec2 at((min.x + max.x - ts.x) * 0.5f, y);
        dl->AddRectFilled(ImVec2(at.x - 8, at.y - 4), ImVec2(at.x + ts.x + 8, at.y + ts.y + 4), IM_COL32(0, 0, 0, (int)(170 * fade)), 4.0f);
        dl->AddText(font, size, at, IM_COL32(255, 255, 255, (int)(255 * fade)), text.c_str());
        y += lineH;
    }
}

namespace {
constexpr float kTagSize = 16.0f;   // the speaker over a head (its glow reaches further)
// Where a speaker's icon goes on the screen: above their name tag.
bool tagSpot(const Voice::Tag& t, ImVec2 min, ImVec2 max, const glm::mat4& viewProj, ImVec2& at) {
    const glm::vec4 c = viewProj * glm::vec4(t.pos + glm::vec3(0.0f, 2.0f, 0.0f), 1.0f);
    return VoiceTag::toScreen(c.x, c.y, c.w, min.x, min.y, max.x, max.y, at.x, at.y);
}
} // namespace

std::string voiceTagAt(ImVec2 min, ImVec2 max, const glm::mat4& viewProj, ImVec2 p) {
    std::string best;
    float bestD = FLT_MAX;
    Voice::eachTag([&](const Voice::Tag& t) {
        ImVec2 at;
        if (!tagSpot(t, min, max, viewProj, at) || !VoiceTag::hits(at.x, at.y, kTagSize * 0.82f, p.x, p.y)) return;
        const float d = (at.x - p.x) * (at.x - p.x) + (at.y - p.y) * (at.y - p.y);
        if (d < bestD) { bestD = d; best = t.name; }   // (two close together: the nearer one)
    });
    return best;
}

void drawVoiceTags(ImDrawList* dl, ImVec2 min, ImVec2 max, const glm::mat4& viewProj, const ImVec2* pointer) {
    const std::string under = pointer ? voiceTagAt(min, max, viewProj, *pointer) : std::string();
    Voice::eachTag([&](const Voice::Tag& t) {
        ImVec2 sp;
        if (!tagSpot(t, min, max, viewProj, sp)) return;
        const bool hover = !under.empty() && t.name == under;
        drawVoiceBadge(dl, sp, kTagSize, t.name, t.level, t.talking, t.muted, t.fade, hover, true);
        if (hover) {   // "Mute" / "Unmute" under it
            const char* text = I18n::tr(t.muted ? "Unmute" : "Mute");
            const ImVec2 ts = ImGui::CalcTextSize(text);
            const ImVec2 a(sp.x - ts.x * 0.5f - 6, sp.y + kTagSize + 4);
            dl->AddRectFilled(a, ImVec2(a.x + ts.x + 12, a.y + ts.y + 6), IM_COL32(20, 22, 28, 220), 4.0f);
            dl->AddText(ImVec2(a.x + 6, a.y + 3), IM_COL32(255, 255, 255, 255), text);
        }
    });
}

bool overHotbar(ImVec2 min, ImVec2 max, Scene& scene, ImVec2 p) {
    hotbarLook(scene, min, max);
    if (hasBackpack(scene)) {
        ImVec2 a, b;
        backpackButton(min, max, a, b);
        if (inRect(p, a, b)) return true;
        backpackPanel(min, max, (int)scene.player()->tools().size() - Player::kHotbarTools, a, b);
        if (g_backpackOpen && inRect(p, a, b)) return true;
    }
    int n = hotbarCount(scene);
    if (!n) return false;
    ImVec2 a = hotbarStart(min, max, n);
    return p.x >= a.x && p.x <= a.x + n * (kSlot + kGap) && p.y >= a.y && p.y <= a.y + kSlot;
}

int drawHotbar(ImDrawList* dl, ImVec2 min, ImVec2 max, Scene& scene, const ImVec2* tap) {
    const Look L = hotbarLook(scene, min, max);
    Player* p = scene.player();
    int n = hotbarCount(scene);
    g_hotbarRect = Rect{};
    if (!n) return -1;
    {
        const ImVec2 h0 = hotbarStart(min, max, n);
        g_hotbarRect = Rect{h0.x, h0.y - 6.0f * g_hs, h0.x + n * kSlot + (n - 1) * kGap, h0.y + kSlot};
    }
    std::vector<SceneNode*> list = p->tools();
    SceneNode* held = p->equippedTool();
    ImVec2 a = hotbarStart(min, max, n);
    ImVec2 mouse = ImGui::GetIO().MousePos;
    int clicked = -1;
    ImFont* font = ImGui::GetFont();
    const float fs = L.classic ? ImGui::GetFontSize() : std::floor(ImGui::GetFontSize() * std::min(g_hs, 1.3f) * 0.85f);
    for (int i = 0; i < n; ++i) {
        SceneNode* t = list[(size_t)i];
        ImVec2 s0(a.x + i * (kSlot + kGap), a.y), s1(s0.x + kSlot, s0.y + kSlot);
        bool on = t == held;
        bool hover = mouse.x >= s0.x && mouse.x < s1.x && mouse.y >= s0.y && mouse.y < s1.y;
        const char* num = i == 9 ? "0" : (i == 8 ? "9" : nullptr);
        char numBuf[4];
        if (i < 8) { std::snprintf(numBuf, sizeof(numBuf), "%d", i + 1); num = numBuf; }
        std::string name = t->name;
        if (L.classic) {
            dl->AddRectFilled(s0, s1, on ? IM_COL32(245, 245, 245, 215) : IM_COL32(20, 22, 28, hover ? 200 : 160), 7.0f);
            dl->AddRect(s0, s1, on ? IM_COL32(40, 140, 255, 255) : IM_COL32(255, 255, 255, 60), 7.0f, 0, on ? 3.0f : 1.0f);
            // A little picture: the Handle's colour as a diagonal stick.
            if (SceneNode* h = t->findChild("Handle")) {
                ImU32 col = ImGui::ColorConvertFloat4ToU32(ImVec4(h->color.r, h->color.g, h->color.b, 1.0f));
                dl->AddLine(ImVec2(s0.x + kSlot * 0.3f, s1.y - kSlot * 0.3f), ImVec2(s1.x - kSlot * 0.28f, s0.y + kSlot * 0.26f), col, 6.0f);
            }
            if (g_hotbarUi.showHotbarNumbers) dl->AddText(ImVec2(s0.x + 5, s0.y + 3), on ? IM_COL32(30, 30, 40, 255) : IM_COL32(255, 255, 255, 200), num);
            // The name along the bottom, cut to fit.
            if (!g_hotbarUi.showToolNames) name.clear();
            while (name.size() > 1 && ImGui::CalcTextSize(name.c_str()).x > kSlot - 6) name.pop_back();
            ImVec2 ts = ImGui::CalcTextSize(name.c_str());
            dl->AddText(font, ImGui::GetFontSize(), ImVec2(s0.x + (kSlot - ts.x) * 0.5f, s1.y - ts.y - 3),
                        on ? IM_COL32(20, 20, 30, 255) : IM_COL32(255, 255, 255, 235), name.c_str());
            if (hover) {
                const std::string& tip = t->toolTip.empty() ? t->name : t->toolTip;
                ImVec2 tt = ImGui::CalcTextSize(tip.c_str());
                ImVec2 b0(s0.x + (kSlot - tt.x) * 0.5f - 6, s0.y - tt.y - 12);
                dl->AddRectFilled(b0, ImVec2(b0.x + tt.x + 12, b0.y + tt.y + 6), IM_COL32(20, 22, 28, 220), 4.0f);
                dl->AddText(ImVec2(b0.x + 6, b0.y + 3), IM_COL32(255, 255, 255, 255), tip.c_str());
            }
        } else {
            // The picked tool lifts up a little, in the accent colour.
            const float lift = on ? std::floor(4.0f * g_hs) : 0.0f;
            s0.y -= lift; s1.y -= lift;
            panelBox(dl, L, s0, s1, ImDrawFlags_RoundCornersAll, on || hover);
            if (on) {
                const float r = std::min(L.radius, kSlot * 0.5f);
                dl->AddRect(s0, s1, col3(L.accent), r, 0, std::max(2.0f, 2.5f * g_hs));
                dl->AddRectFilled(ImVec2(s0.x + kSlot * 0.3f, s1.y + 3), ImVec2(s1.x - kSlot * 0.3f, s1.y + 6), col3(L.accent), 2.0f);
            }
            if (SceneNode* h = t->findChild("Handle")) {
                ImU32 col = ImGui::ColorConvertFloat4ToU32(ImVec4(h->color.r, h->color.g, h->color.b, 1.0f));
                dl->AddLine(ImVec2(s0.x + kSlot * 0.32f, s1.y - kSlot * 0.38f), ImVec2(s1.x - kSlot * 0.3f, s0.y + kSlot * 0.22f), IM_COL32(0, 0, 0, 90), 8.0f * g_hs);
                dl->AddLine(ImVec2(s0.x + kSlot * 0.32f, s1.y - kSlot * 0.38f), ImVec2(s1.x - kSlot * 0.3f, s0.y + kSlot * 0.22f), col, 6.0f * g_hs);
            }
            // The key number in a little round badge.
            if (g_hotbarUi.showHotbarNumbers) {
                const float nr = std::floor(8.0f * g_hs);
                const ImVec2 nc(s0.x + nr + 4, s0.y + nr + 4);
                dl->AddCircleFilled(nc, nr, on ? col3(L.accent) : IM_COL32(0, 0, 0, lightPanel(L) ? 40 : 110), 16);
                const float nfs = std::floor(fs * 0.85f);
                const ImVec2 nts = font->CalcTextSizeA(nfs, FLT_MAX, 0.0f, num);
                dl->AddText(font, nfs, ImVec2(std::floor(nc.x - nts.x * 0.5f), std::floor(nc.y - nts.y * 0.5f)),
                            on ? IM_COL32(255, 255, 255, 255) : col3(L.text, 0.85f), num);
            }
            if (!g_hotbarUi.showToolNames) name.clear();
            while (name.size() > 1 && font->CalcTextSizeA(fs, FLT_MAX, 0.0f, name.c_str()).x > kSlot - 8) name.pop_back();
            const ImVec2 ts = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, name.c_str());
            dl->AddText(font, fs, ImVec2(std::floor(s0.x + (kSlot - ts.x) * 0.5f), s1.y - ts.y - 4 * g_hs), col3(L.text), name.c_str());
            if (hover) {
                const std::string& tip = t->toolTip.empty() ? t->name : t->toolTip;
                tipBox(dl, L, ImVec2((s0.x + s1.x) * 0.5f, s0.y), tip.c_str());
            }
        }
        if (hover && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) clicked = i;
        if (tap && tap->x >= s0.x && tap->x < s1.x && tap->y >= s0.y - 6 && tap->y < s1.y + 6) clicked = i;
    }
    return clicked;
}

int drawBackpack(ImDrawList* dl, ImVec2 min, ImVec2 max, Scene& scene, const ImVec2* tap) {
    const Look L = hotbarLook(scene, min, max);
    Player* p = scene.player();
    if (!hasBackpack(scene)) { g_backpackOpen = false; return -1; }
    const auto tools = p->tools();
    ImVec2 button, buttonMax;
    backpackButton(min, max, button, buttonMax);
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const bool buttonHover = inRect(mouse, button, buttonMax);
    const bool buttonTap = tap && inRect(*tap, button, buttonMax);
    const char* label = I18n::tr("Backpack");
    const float fs = L.classic ? ImGui::GetFontSize() : std::floor(ImGui::GetFontSize() * std::min(g_hs, 1.3f));
    if (L.classic) {
        dl->AddRectFilled(button, buttonMax, g_backpackOpen ? IM_COL32(45, 112, 190, 235) : IM_COL32(20, 22, 28, buttonHover ? 230 : 185), 7.0f);
        dl->AddRect(button, buttonMax, IM_COL32(255, 255, 255, 95), 7.0f);
    } else {
        panelBox(dl, L, button, buttonMax, ImDrawFlags_RoundCornersAll, buttonHover);
        if (g_backpackOpen) dl->AddRect(button, buttonMax, col3(L.accent), std::min(L.radius, kPackH * 0.5f), 0, 2.0f);
    }
    const ImVec2 labelSize = L.classic ? ImGui::CalcTextSize(label) : measure(L, fs, label);
    const ImVec2 labelAt(button.x + (buttonMax.x - button.x - labelSize.x) * 0.5f, button.y + (buttonMax.y - button.y - labelSize.y) * 0.5f);
    if (L.classic) dl->AddText(labelAt, IM_COL32(255,255,255,255), label);
    else themeText(dl, L, fs, labelAt, col3(L.text), label);
    if ((buttonHover && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) || buttonTap) g_backpackOpen = !g_backpackOpen;
    if (!g_backpackOpen) return -1;

    ImVec2 panel, panelMax;
    backpackPanel(min, max, (int)tools.size() - Player::kHotbarTools, panel, panelMax);
    char count[64]; std::snprintf(count, sizeof(count), I18n::tr("%zu tools"), tools.size());
    if (L.classic) {
        dl->AddRectFilled(panel, panelMax, IM_COL32(20, 22, 28, 242), 9.0f);
        dl->AddRect(panel, panelMax, IM_COL32(255, 255, 255, 95), 9.0f);
        dl->AddText(ImVec2(panel.x + 12.0f, panel.y + 10.0f), IM_COL32(255,255,255,255), I18n::tr("Backpack"));
        dl->AddText(ImVec2(panelMax.x - 12.0f - ImGui::CalcTextSize(count).x, panel.y + 10.0f), IM_COL32(190,195,205,255), count);
    } else {
        Look solid = L;
        solid.panel.a = std::max(0.9f, L.panel.a);
        panelBox(dl, solid, panel, panelMax);
        const std::string title = upperIf(L, I18n::tr("Backpack"));
        themeText(dl, L, fs, ImVec2(panel.x + 12.0f * g_hs, panel.y + 10.0f * g_hs), col3(L.title), title.c_str());
        const float cfs = std::floor(fs * 0.85f);
        dl->AddText(ImGui::GetFont(), cfs, ImVec2(panelMax.x - 12.0f * g_hs - ImGui::GetFont()->CalcTextSizeA(cfs, FLT_MAX, 0, count).x, panel.y + 12.0f * g_hs),
                    col3(L.muted), count);
    }
    const float rowH = kRowH, top = panel.y + 40.0f * g_hs, bottom = panelMax.y - 10.0f * g_hs;
    const float visibleH = bottom - top;
    const float extraCount = (float)(tools.size() > Player::kHotbarTools ? tools.size() - Player::kHotbarTools : 0);
    const float maxScroll = std::max(0.0f, extraCount * rowH - visibleH);
    if (inRect(mouse, ImVec2(panel.x, top), ImVec2(panelMax.x, bottom)) && ImGui::GetIO().MouseWheel != 0.0f)
        g_backpackScroll = std::clamp(g_backpackScroll - ImGui::GetIO().MouseWheel * rowH * 2.0f, 0.0f, maxScroll);
    else g_backpackScroll = std::clamp(g_backpackScroll, 0.0f, maxScroll);
    int selected = -1;
    const float rfs = L.classic ? ImGui::GetFontSize() : std::floor(fs * 0.95f);
    for (size_t i = Player::kHotbarTools; i < tools.size(); ++i) {
        const float y = top + (float)(i - Player::kHotbarTools) * rowH - g_backpackScroll;
        if (y + rowH < top || y > bottom) continue;
        ImVec2 a(panel.x + 8.0f, y), b(panelMax.x - 8.0f, y + rowH - 2.0f);
        const bool hover = inRect(mouse, a, b);
        if (hover) dl->AddRectFilled(a, b, L.classic ? IM_COL32(70, 90, 120, 180) : col3(L.accent, 0.22f), L.classic ? 4.0f : std::min(L.radius, 8.0f));
        char index[16]; std::snprintf(index, sizeof(index), "%zu.", i + 1);
        dl->AddText(ImGui::GetFont(), rfs, ImVec2(a.x + 7.0f, a.y + 6.0f * g_hs), L.classic ? IM_COL32(180,190,205,255) : col3(L.muted), index);
        std::string name = tools[i]->name;
        while (name.size() > 1 && ImGui::GetFont()->CalcTextSizeA(rfs, FLT_MAX, 0, name.c_str()).x > b.x - a.x - 55.0f * g_hs) name.pop_back();
        dl->AddText(ImGui::GetFont(), rfs, ImVec2(a.x + 38.0f * g_hs, a.y + 6.0f * g_hs), L.classic ? IM_COL32(255,255,255,255) : col3(L.text), name.c_str());
        if ((hover && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) || (tap && inRect(*tap, a, b))) selected = (int)i;
    }
    return selected;
}

namespace {
ImU32 rgba(const glm::vec3& c, float a) {
    auto b = [](float v) { return (int)std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f); };
    return IM_COL32(b(c.r), b(c.g), b(c.b), b(a));
}
// "12" -> 12; anything that isn't a number -> nothing (so it isn't added up or sorted).
bool statNumber(const std::string& s, double& out) {
    if (s.empty()) return false;
    char* end = nullptr;
    out = std::strtod(s.c_str(), &end);
    return end && *end == 0;
}
std::string statText(double v) {
    char buf[32];
    if (v == std::floor(v) && std::fabs(v) < 1e15) std::snprintf(buf, sizeof(buf), "%.0f", v);
    else std::snprintf(buf, sizeof(buf), "%.2f", v);
    return buf;
}
} // namespace

std::vector<PlayerListGroup> groupPlayers(const std::vector<PlayerEntry>& players, bool teams) {
    std::vector<PlayerListGroup> groups;
    bool anyTeam = false;
    for (const auto& p : players) anyTeam = anyTeam || !p.team.empty();
    for (size_t i = 0; i < players.size(); ++i) {
        const std::string key = teams && anyTeam ? players[i].team : std::string();
        auto g = std::find_if(groups.begin(), groups.end(), [&](const PlayerListGroup& x) { return x.team == key; });
        if (g == groups.end()) {
            groups.push_back({key, {}});
            g = groups.end() - 1;
            if (!key.empty()) for (int k = 0; k < 3; ++k) g->color[k] = players[i].teamColor[k];
        }
        g->rows.push_back(i);
    }
    // Neutral players (no team) go last, under their own "Neutral" heading.
    std::stable_partition(groups.begin(), groups.end(), [](const PlayerListGroup& g) { return !g.team.empty(); });
    // Within each group, the best first by the first stat (like Roblox), when it's a number.
    for (auto& g : groups)
        std::stable_sort(g.rows.begin(), g.rows.end(), [&](size_t a, size_t b) {
            double x = 0, y = 0;
            const bool hx = !players[a].stats.empty() && statNumber(players[a].stats[0].second, x);
            const bool hy = !players[b].stats.empty() && statNumber(players[b].stats[0].second, y);
            if (hx != hy) return hx;
            return hx && x > y;
        });
    return groups;
}

namespace {
// The player list as it looked before themes (the Classic theme), exactly.
std::string classicPlayerList(ImDrawList* dl, ImVec2 min, ImVec2 max, const std::vector<PlayerEntry>& players,
                              bool& open, ImVec2* clickedAt, const ImVec2* tap, const PlayerListStyle& style,
                              std::string* muteToggle) {
    std::string picked;
    // leaderstats columns (like Roblox's leaderboard): every stat name anyone has, in order.
    std::vector<std::string> cols;
    for (const auto& p : players)
        for (const auto& [k, v] : p.stats)
            if (std::find(cols.begin(), cols.end(), k) == cols.end() && cols.size() < 4) cols.push_back(k);
    const std::vector<PlayerListGroup> groups = groupPlayers(players, style.teams);
    const bool headings = groups.size() > 1 || (!groups.empty() && !groups[0].team.empty());
    const size_t lines = players.size() + (headings ? groups.size() : 0);

    const float rowH = 22.0f, nameW = 170.0f, colW = 64.0f;
    const float w = nameW + colW * (float)cols.size() + (cols.empty() ? 30.0f : 0.0f);
    float y = min.y + 50;
    float x = max.x - w - 16;
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    auto inside = [&](ImVec2 a, ImVec2 b) {
        bool m = mouse.x >= a.x && mouse.x < b.x && mouse.y >= a.y && mouse.y < b.y;
        bool t = tap && tap->x >= a.x && tap->x < b.x && tap->y >= a.y && tap->y < b.y;
        return std::make_pair(m, t || (m && ImGui::IsMouseClicked(ImGuiMouseButton_Left)));
    };
    const float bgAlpha = 1.0f - std::clamp(style.transparency, 0.0f, 1.0f);
    const ImU32 titleCol = rgba(style.titleColor, 1.0f), textCol = rgba(style.textColor, 0.92f);
    const std::string title = style.title.empty() ? std::string("Players") : style.title;

    // The title bar, with the fold arrow on its left. Folded, only a small tab shows.
    const float headW = open ? w + 8 : std::max(92.0f, ImGui::CalcTextSize(title.c_str()).x + 34.0f);
    const ImVec2 h0(max.x - headW - 12, y - 4), h1(max.x - 12, y + 20);
    auto [headHover, headClick] = inside(h0, h1);
    dl->AddRectFilled(h0, h1, rgba(style.background, std::min(1.0f, bgAlpha + (headHover ? 0.2f : 0.05f))), 6.0f,
                      open ? ImDrawFlags_RoundCornersTop : ImDrawFlags_RoundCornersAll);
    {   // the arrow: pointing down when open, left when folded away
        const ImVec2 c(h0.x + 11, y + 8);
        if (open) dl->AddTriangleFilled(ImVec2(c.x - 5, c.y - 3), ImVec2(c.x + 5, c.y - 3), ImVec2(c.x, c.y + 4), titleCol);
        else dl->AddTriangleFilled(ImVec2(c.x + 3, c.y - 5), ImVec2(c.x + 3, c.y + 5), ImVec2(c.x - 4, c.y), titleCol);
    }
    {
        std::string t = title;   // (a long title is cut to fit)
        while (t.size() > 1 && ImGui::CalcTextSize(t.c_str()).x > h1.x - h0.x - 30) t.pop_back();
        dl->AddText(ImVec2(h0.x + 22, y), titleCol, t.c_str());
    }
    if (headHover) {
        const char* tip = open ? "Hide (Tab)" : "Show players (Tab)";
        ImVec2 ts = ImGui::CalcTextSize(tip);
        dl->AddRectFilled(ImVec2(h1.x - ts.x - 12, h1.y + 4), ImVec2(h1.x, h1.y + ts.y + 10), IM_COL32(20, 22, 28, 220), 4.0f);
        dl->AddText(ImVec2(h1.x - ts.x - 6, h1.y + 7), IM_COL32(255, 255, 255, 255), tip);
    }
    if (headClick) open = !open;
    g_listRect = open ? Rect{std::min(h0.x, x - 4), h0.y, max.x - 8, y + 24 + lines * rowH} : rectOf(h0, h1);
    if (!open) return picked;

    dl->AddRectFilled(ImVec2(x - 4, y + 20), ImVec2(x + w + 4, y + 24 + lines * rowH),
                      rgba(style.background, bgAlpha * 0.92f), 6.0f, ImDrawFlags_RoundCornersBottom);
    auto rightText = [&](float colRight, float ty, const std::string& text, ImU32 col) {
        std::string t = text;
        while (t.size() > 1 && ImGui::CalcTextSize(t.c_str()).x > colW - 6) t.pop_back();
        dl->AddText(ImVec2(colRight - ImGui::CalcTextSize(t.c_str()).x, ty), col, t.c_str());
    };
    for (size_t c = 0; c < cols.size(); ++c)
        rightText(x + nameW + colW * (float)(c + 1), y, cols[c], titleCol);
    y += 24;
    float t = (float)ImGui::GetTime();
    for (const PlayerListGroup& g : groups) {
        glm::vec3 tc(g.color[0], g.color[1], g.color[2]);
        if (headings) {
            // The team's heading: its name on a bar in its colour, and the team's totals.
            if (g.team.empty()) tc = glm::vec3(0.55f);
            dl->AddRectFilled(ImVec2(x - 2, y), ImVec2(x + w + 2, y + rowH - 3), rgba(tc, 0.85f), 4.0f);
            const float lum = 0.299f * tc.r + 0.587f * tc.g + 0.114f * tc.b;
            const ImU32 on = lum > 0.6f ? IM_COL32(20, 20, 25, 255) : IM_COL32(255, 255, 255, 255);
            dl->AddText(ImVec2(x + 6, y + 1), on, g.team.empty() ? "Neutral" : g.team.c_str());
            for (size_t c = 0; c < cols.size(); ++c) {
                double sum = 0;
                bool any = false, numbers = true;
                for (size_t r : g.rows)
                    for (const auto& [k, v] : players[r].stats)
                        if (k == cols[c]) { double n; if (statNumber(v, n)) { sum += n; any = true; } else numbers = false; }
                if (any && numbers) rightText(x + nameW + colW * (float)(c + 1), y + 1, statText(sum), on);
            }
            y += rowH;
        }
        for (size_t row : g.rows) {
            const PlayerEntry& p = players[row];
            // The whole row is a button: click someone's name to friend or follow them.
            auto [hover, click] = inside(ImVec2(x - 4, y - 1), ImVec2(x + w + 4, y + rowH - 1));
            if (hover) dl->AddRectFilled(ImVec2(x - 2, y - 1), ImVec2(x + w + 2, y + rowH - 2), IM_COL32(255, 255, 255, 40), 4.0f);
            if (click) { picked = p.name; if (clickedAt) *clickedAt = ImVec2(x - 4, y + rowH); }
            if (headings && !g.team.empty())   // a thin stripe in the team's colour
                dl->AddRectFilled(ImVec2(x - 2, y + 1), ImVec2(x + 1, y + rowH - 4), rgba(tc, 1.0f), 1.0f);
            float tx = x + 4;
            if (p.admin) {
                // The Administrator badge bobs gently next to the name.
                float bob = std::sin(t * 2.4f + (float)row) * 2.0f;
                ImVec2 c(x + 12, y + 8 + bob);
                dl->AddCircleFilled(c, 11.0f, IM_COL32(255, 60, 60, 40), 20);   // soft glow
                Badges::drawIcon(dl, c, 17.0f, Badges::Id::Administrator);
                tx = x + 26;
            }
            dl->AddText(ImVec2(tx, y), p.admin ? IM_COL32(255, 225, 120, 255) : textCol, p.name.c_str());
            float after = tx + ImGui::CalcTextSize(p.name.c_str()).x + 3;   // where the next little icon goes
            if (p.verified || p.admin) {   // blue check after Verified names (staff are always verified)
                Badges::drawCheck(dl, ImVec2(after + 6, y + ImGui::GetFontSize() * 0.5f + 1), 13.0f);
                after += 15;
            }
            if (p.club > 0) {   // Boltworks Club tier: a little hex bolt head with 1-3 stripes
                const ImVec2 c(after + 8, y + ImGui::GetFontSize() * 0.5f + 1);
                Badges::drawClub(dl, c, 14.0f, p.club);
                if (ImGui::IsMouseHoveringRect(ImVec2(c.x - 7, c.y - 7), ImVec2(c.x + 7, c.y + 7))) {
                    static const char* names[] = {"Boltworks Club", "Turbo Boltworks Club", "Overclocked Boltworks Club"};
                    const char* tip = names[p.club - 1];
                    ImVec2 ts = ImGui::CalcTextSize(tip);
                    ImVec2 t0(c.x - ts.x * 0.5f - 6, c.y - ts.y - 18);
                    dl->AddRectFilled(t0, ImVec2(t0.x + ts.x + 12, t0.y + ts.y + 6), IM_COL32(20, 22, 28, 230), 4.0f);
                    dl->AddText(ImVec2(t0.x + 6, t0.y + 3), IM_COL32(255, 255, 255, 255), tip);
                }
                after += 17;
            }
            if (p.creator) {   // a little hammer: they made this game
                const ImVec2 c(after + 8, y + ImGui::GetFontSize() * 0.5f + 1);
                drawHammer(dl, c, 14.0f);
                if (ImGui::IsMouseHoveringRect(ImVec2(c.x - 7, c.y - 7), ImVec2(c.x + 7, c.y + 7))) {
                    const char* tip = "Made this game";
                    ImVec2 ts = ImGui::CalcTextSize(tip);
                    ImVec2 t0(c.x - ts.x * 0.5f - 6, c.y - ts.y - 18);
                    dl->AddRectFilled(t0, ImVec2(t0.x + ts.x + 12, t0.y + ts.y + 6), IM_COL32(20, 22, 28, 230), 4.0f);
                    dl->AddText(ImVec2(t0.x + 6, t0.y + 3), IM_COL32(255, 255, 255, 255), tip);
                }
                after += 18;
            }
            if (p.voice || p.voiceOn) {   // voice chat: glows while they talk; click it to mute them
                const ImVec2 c(after + 10, y + ImGui::GetFontSize() * 0.5f + 1);
                bool iconHover = false;
                if (!p.me && muteToggle) {
                    auto [ih, ic] = inside(ImVec2(c.x - 9, y - 1), ImVec2(c.x + 9, y + rowH - 1));
                    iconHover = ih;
                    if (ic) {   // (the icon, not the row: no friend menu)
                        *muteToggle = p.name;
                        if (picked == p.name) picked.clear();
                    }
                    if (ih) {
                        const char* tip = I18n::tr(p.voice == 2 ? "Unmute" : "Mute");
                        ImVec2 ts = ImGui::CalcTextSize(tip);
                        ImVec2 t0(c.x - ts.x * 0.5f - 6, c.y - ts.y - 18);
                        dl->AddRectFilled(t0, ImVec2(t0.x + ts.x + 12, t0.y + ts.y + 6), IM_COL32(20, 22, 28, 230), 4.0f);
                        dl->AddText(ImVec2(t0.x + 6, t0.y + 3), IM_COL32(255, 255, 255, 255), tip);
                    }
                }
                drawVoiceBadge(dl, c, 13.0f, p.name, p.voiceLevel, p.voice == 1, p.voice == 2,
                               p.voice ? 1.0f : 0.6f, iconHover);
                after += 18;
            }
            for (size_t c = 0; c < cols.size(); ++c)
                for (const auto& [k, v] : p.stats)
                    if (k == cols[c]) rightText(x + nameW + colW * (float)(c + 1), y, v, textCol);
            y += rowH;
        }
    }
    return picked;
}
} // namespace

namespace {
float g_listScroll = 0.0f;

// The themed player list: a rounded card with a title bar (fold arrow, title, how many
// players), column names, then everyone, best first, under their team's heading. Your own
// row is highlighted in the accent colour. Past `playerListMaxRows` rows it scrolls.
std::string themedPlayerList(ImDrawList* dl, ImVec2 min, ImVec2 max, const std::vector<PlayerEntry>& players,
                             bool& open, ImVec2* clickedAt, const ImVec2* tap, const PlayerListStyle& style,
                             const CoreUiStyle& ui, const Look& L, std::string* muteToggle) {
    std::string picked;
    std::vector<std::string> cols;
    for (const auto& p : players)
        for (const auto& [k, v] : p.stats)
            if (std::find(cols.begin(), cols.end(), k) == cols.end() && cols.size() < 4) cols.push_back(k);
    const std::vector<PlayerListGroup> groups = groupPlayers(players, style.teams);
    const bool headings = groups.size() > 1 || (!groups.empty() && !groups[0].team.empty());
    struct Line { int group; long row; };   // row -1 = the team's heading
    std::vector<Line> lines;
    for (size_t gi = 0; gi < groups.size(); ++gi) {
        if (headings) lines.push_back({(int)gi, -1});
        for (size_t r : groups[gi].rows) lines.push_back({(int)gi, (long)r});
    }

    const float s = L.scale, fs = fontSize(L), small = std::floor(fs * 0.8f);
    const float rowH = std::floor(fs * 1.55f), pad = std::floor(10.0f * s), headH = std::floor(fs * 2.0f);
    const float colH = cols.empty() || !ui.showColumnNames ? 0.0f : std::floor(small * 1.6f);
    const float ws = std::clamp(ui.playerListWidth, 0.6f, 2.0f);
    const float nameW = std::floor(178.0f * s * ws), colW = std::floor(70.0f * s * std::sqrt(ws));
    const float fullW = pad * 2 + nameW + colW * (float)cols.size() + (cols.empty() ? 20.0f * s : 0.0f);
    const std::string title = upperIf(L, style.title.empty() ? std::string("Players") : style.title);
    const std::string count = std::to_string(players.size());
    const ImVec2 titleSize = measure(L, fs, title.c_str()), countSize = measure(L, small, count.c_str());
    const float chipW = ui.showPlayerCount ? countSize.x + 14.0f * s : 0.0f;
    const float foldedW = pad + 16.0f * s + titleSize.x + 10.0f * s + chipW + pad;
    const float w = std::min(open ? std::max(fullW, foldedW) : foldedW, (max.x - min.x) * (ws > 1.0f ? 0.8f : 0.6f));

    // How many lines fit: the game's limit, and no taller than about 60% of the screen.
    const float roomH = (max.y - min.y) * 0.6f - headH - colH - pad;
    const int shown = CoreTheme::visibleRows((int)lines.size(), ui.playerListMaxRows, rowH, roomH);
    const float bodyH = colH + shown * rowH + pad * 0.6f;
    const float h = open ? headH + bodyH : headH;
    const Rect r = CoreTheme::listRect(L, ui, rectOf(min, max), w, h, g_healthRect, g_hotbarRect);
    g_listRect = r;
    const ImVec2 a(r.x0, r.y0), b(r.x1, r.y1);

    const ImVec2 mouse = ImGui::GetIO().MousePos;
    auto inside = [&](ImVec2 p0, ImVec2 p1) {
        bool m = mouse.x >= p0.x && mouse.x < p1.x && mouse.y >= p0.y && mouse.y < p1.y;
        bool t = tap && tap->x >= p0.x && tap->x < p1.x && tap->y >= p0.y && tap->y < p1.y;
        return std::make_pair(m, t || (m && ImGui::IsMouseClicked(ImGuiMouseButton_Left)));
    };

    // The card and its title bar.
    panelBox(dl, L, a, b);
    const ImVec2 h0 = a, h1(b.x, a.y + headH);
    auto [headHover, headClick] = inside(h0, h1);
    const float rad = std::min(L.radius, headH * 0.5f);
    dl->AddRectFilled(h0, h1, col4(L.panelHi, headHover ? 1.0f : 0.85f), rad, open ? ImDrawFlags_RoundCornersTop : ImDrawFlags_RoundCornersAll);
    if (open) dl->AddRectFilled(ImVec2(h0.x + (rad > 4 ? 0 : 0), h1.y - 2), ImVec2(h1.x, h1.y), col3(L.accent, 0.9f));
    {   // the fold arrow: a chevron pointing down when open, right when folded
        const ImVec2 c(h0.x + pad + 5.0f * s, (h0.y + h1.y) * 0.5f);
        const float k = 4.0f * s;
        const ImU32 ac = col3(L.title, 0.9f);
        if (open) { dl->AddLine(ImVec2(c.x - k, c.y - k * 0.5f), ImVec2(c.x, c.y + k * 0.5f), ac, 2.0f * s); dl->AddLine(ImVec2(c.x, c.y + k * 0.5f), ImVec2(c.x + k, c.y - k * 0.5f), ac, 2.0f * s); }
        else { dl->AddLine(ImVec2(c.x - k * 0.5f, c.y - k), ImVec2(c.x + k * 0.5f, c.y), ac, 2.0f * s); dl->AddLine(ImVec2(c.x + k * 0.5f, c.y), ImVec2(c.x - k * 0.5f, c.y + k), ac, 2.0f * s); }
    }
    {
        std::string t = title;
        const float room = (h1.x - h0.x) - (pad + 16.0f * s) - chipW - pad - 8.0f * s;
        while (t.size() > 1 && measure(L, fs, t.c_str()).x > room) t.pop_back();
        themeText(dl, L, fs, ImVec2(h0.x + pad + 16.0f * s, std::floor((h0.y + h1.y - titleSize.y) * 0.5f)), col3(L.title), t.c_str());
    }
    if (ui.showPlayerCount) {   // how many players, in a little pill
        const ImVec2 c1(h1.x - pad, (h0.y + h1.y) * 0.5f + countSize.y * 0.5f + 2.0f * s);
        const ImVec2 c0(c1.x - chipW, c1.y - countSize.y - 4.0f * s);
        dl->AddRectFilled(c0, c1, col3(L.accent, 0.25f), 999.0f);
        dl->AddText(ImGui::GetFont(), small, ImVec2(std::floor(c0.x + (chipW - countSize.x) * 0.5f), c0.y + 2.0f * s), col3(L.text), count.c_str());
    }
    if (headHover) tipBox(dl, L, ImVec2((h0.x + h1.x) * 0.5f, h1.y), open ? "Hide (Tab)" : "Show players (Tab)", false);
    if (headClick) open = !open;
    if (!open) return picked;

    auto rightText = [&](float colRight, float ty, const std::string& text, ImU32 col, float size) {
        std::string t = text;
        while (t.size() > 1 && ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0, t.c_str()).x > colW - 6) t.pop_back();
        dl->AddText(ImGui::GetFont(), size, ImVec2(colRight - ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0, t.c_str()).x, ty), col, t.c_str());
    };
    const float x = a.x + pad;
    float y = h1.y;
    if (colH > 0.0f) {   // the column names, small and grey
        for (size_t c = 0; c < cols.size(); ++c)
            rightText(x + nameW + colW * (float)(c + 1), y + (colH - small) * 0.5f, upperIf(L, cols[c]), col3(L.muted), small);
        y += colH;
    }

    // The rows (scrolling when there are more than fit).
    const float rowsTop = y, rowsBottom = y + shown * rowH;
    const float maxScroll = std::max(0.0f, (float)lines.size() * rowH - shown * rowH);
    if (inside(ImVec2(a.x, rowsTop), ImVec2(b.x, rowsBottom)).first && ImGui::GetIO().MouseWheel != 0.0f)
        g_listScroll -= ImGui::GetIO().MouseWheel * rowH * 2.0f;
    g_listScroll = std::clamp(g_listScroll, 0.0f, maxScroll);
    dl->PushClipRect(ImVec2(a.x, rowsTop), ImVec2(b.x, rowsBottom), true);
    const float t = (float)ImGui::GetTime();
    const float icon = std::floor(fs * 0.85f);
    const bool light = lightPanel(L);
    for (size_t li = 0; li < lines.size(); ++li) {
        const float ry = rowsTop + li * rowH - g_listScroll;
        if (ry + rowH < rowsTop || ry > rowsBottom) continue;
        const PlayerListGroup& g = groups[(size_t)lines[li].group];
        glm::vec3 tc(g.color[0], g.color[1], g.color[2]);
        const float ty = std::floor(ry + (rowH - fs) * 0.5f);
        if (lines[li].row < 0) {
            // The team's heading: a bar in its colour, its name, and its totals.
            if (g.team.empty()) tc = glm::vec3(0.55f);
            dl->AddRectFilled(ImVec2(x - pad * 0.5f, ry + 2), ImVec2(b.x - pad * 0.5f, ry + rowH - 2), col3(tc, 0.85f), std::min(L.radius, rowH * 0.3f));
            const float lum = 0.299f * tc.r + 0.587f * tc.g + 0.114f * tc.b;
            const ImU32 on = lum > 0.6f ? IM_COL32(20, 20, 25, 255) : IM_COL32(255, 255, 255, 255);
            Look hl = L;
            hl.bold = true;
            themeText(dl, hl, fs, ImVec2(x + 2, ty), on, upperIf(L, g.team.empty() ? "Neutral" : g.team).c_str());
            for (size_t c = 0; c < cols.size(); ++c) {
                double sum = 0;
                bool any = false, numbers = true;
                for (size_t rr : g.rows)
                    for (const auto& [k, v] : players[rr].stats)
                        if (k == cols[c]) { double n; if (statNumber(v, n)) { sum += n; any = true; } else numbers = false; }
                if (any && numbers) rightText(x + nameW + colW * (float)(c + 1), ty, statText(sum), on, fs);
            }
            continue;
        }
        const size_t row = (size_t)lines[li].row;
        const PlayerEntry& p = players[row];
        auto [hover, click] = inside(ImVec2(a.x, std::max(ry, rowsTop)), ImVec2(b.x, std::min(ry + rowH, rowsBottom)));
        const ImVec2 r0(a.x + 4, ry + 1), r1(b.x - 4, ry + rowH - 1);
        const float rr = std::min(L.radius * 0.6f, rowH * 0.3f);
        if (L.zebra && li % 2 == 1) dl->AddRectFilled(r0, r1, light ? IM_COL32(0, 0, 0, 10) : IM_COL32(255, 255, 255, 9), rr);
        if (p.me) {
            dl->AddRectFilled(r0, r1, col3(L.accent, 0.2f), rr);
            dl->AddRectFilled(ImVec2(r0.x, r0.y + 3), ImVec2(r0.x + 3, r1.y - 3), col3(L.accent), 1.5f);
        }
        if (hover) dl->AddRectFilled(r0, r1, light ? IM_COL32(0, 0, 0, 18) : IM_COL32(255, 255, 255, 26), rr);
        if (click) { picked = p.name; if (clickedAt) *clickedAt = ImVec2(a.x, ry + rowH); }
        if (headings && !g.team.empty())   // a dot in the team's colour
            dl->AddCircleFilled(ImVec2(x + 3.0f * s, ry + rowH * 0.5f), 3.0f * s, col3(tc), 12);
        float tx = x + (headings ? 11.0f * s : 2.0f);
        if (p.admin) {
            const float bob = L.animations ? std::sin(t * 2.4f + (float)row) * 2.0f : 0.0f;
            const ImVec2 c(tx + icon * 0.55f, ry + rowH * 0.5f + bob);
            dl->AddCircleFilled(c, icon * 0.65f, IM_COL32(255, 60, 60, 40), 20);
            Badges::drawIcon(dl, c, icon * 1.05f, Badges::Id::Administrator);
            tx += icon * 1.3f;
        }
        std::string name = p.name;
        while (name.size() > 1 && measure(L, fs, name.c_str()).x > nameW - (tx - x) - icon * 3.5f) name.pop_back();
        Look nl = L;
        nl.bold = L.bold && p.me;
        themeText(dl, nl, fs, ImVec2(tx, ty), p.admin ? IM_COL32(255, 210, 90, 255) : col3(L.text), name.c_str());
        float after = tx + measure(nl, fs, name.c_str()).x + 3.0f * s;
        const float cy = ry + rowH * 0.5f;
        const bool badges = ui.showBadges;
        if (badges && (p.verified || p.admin)) { Badges::drawCheck(dl, ImVec2(after + icon * 0.45f, cy), icon * 0.8f); after += icon * 0.95f; }
        if (badges && p.club > 0) {
            const ImVec2 c(after + icon * 0.5f, cy);
            Badges::drawClub(dl, c, icon * 0.85f, p.club);
            if (ImGui::IsMouseHoveringRect(ImVec2(c.x - icon * 0.45f, c.y - icon * 0.45f), ImVec2(c.x + icon * 0.45f, c.y + icon * 0.45f))) {
                static const char* names[] = {"Boltworks Club", "Turbo Boltworks Club", "Overclocked Boltworks Club"};
                tipBox(dl, L, ImVec2(c.x, c.y - icon * 0.5f), names[p.club - 1]);
            }
            after += icon * 1.05f;
        }
        if (badges && p.creator) {
            const ImVec2 c(after + icon * 0.5f, cy);
            drawHammer(dl, c, icon * 0.85f);
            if (ImGui::IsMouseHoveringRect(ImVec2(c.x - icon * 0.45f, c.y - icon * 0.45f), ImVec2(c.x + icon * 0.45f, c.y + icon * 0.45f)))
                tipBox(dl, L, ImVec2(c.x, c.y - icon * 0.5f), "Made this game");
            after += icon * 1.1f;
        }
        if (p.voice || p.voiceOn) {   // voice chat: glows while they talk; click it to mute them
            const ImVec2 c(after + icon * 0.6f, cy);
            bool iconHover = false;
            if (!p.me && muteToggle) {
                auto [ih, ic] = inside(ImVec2(c.x - icon * 0.6f, std::max(ry, rowsTop)), ImVec2(c.x + icon * 0.6f, std::min(ry + rowH, rowsBottom)));
                iconHover = ih;
                if (ic) {   // (the icon, not the row: no friend menu)
                    *muteToggle = p.name;
                    if (picked == p.name) picked.clear();
                }
                if (ih) tipBox(dl, L, ImVec2(c.x, c.y - icon * 0.5f), I18n::tr(p.voice == 2 ? "Unmute" : "Mute"));
            }
            drawVoiceBadge(dl, c, icon * 0.8f, p.name, p.voiceLevel, p.voice == 1, p.voice == 2, p.voice ? 1.0f : 0.6f, iconHover);
            after += icon * 1.1f;
        }
        for (size_t c = 0; c < cols.size(); ++c)
            for (const auto& [k, v] : p.stats)
                if (k == cols[c]) rightText(x + nameW + colW * (float)(c + 1), ty, v, col3(L.text), fs);
    }
    dl->PopClipRect();
    if (maxScroll > 0.0f) {   // a thin scroll bar, and how many more are below
        const float trackH = rowsBottom - rowsTop, barH = std::max(12.0f, trackH * (shown * rowH) / (lines.size() * rowH));
        const float by = rowsTop + (trackH - barH) * (g_listScroll / maxScroll);
        dl->AddRectFilled(ImVec2(b.x - 5, by), ImVec2(b.x - 2, by + barH), col3(L.muted, 0.6f), 2.0f);
        const int below = (int)std::ceil((maxScroll - g_listScroll) / rowH);
        if (below > 0) {
            char more[32];
            std::snprintf(more, sizeof(more), "+%d more", below);
            const ImVec2 ms = ImGui::GetFont()->CalcTextSizeA(small, FLT_MAX, 0, more);
            dl->AddText(ImGui::GetFont(), small, ImVec2(b.x - pad - ms.x, b.y - ms.y - 2), col3(L.muted), more);
        }
    }
    return picked;
}
} // namespace

CoreTheme::Rect listArea() { return g_listRect; }
CoreTheme::Rect healthArea() { return g_healthRect; }

std::string drawPlayerList(ImDrawList* dl, ImVec2 min, ImVec2 max, const std::vector<PlayerEntry>& players,
                           bool& open, ImVec2* clickedAt, const ImVec2* tap, const PlayerListStyle* styleIn,
                           const CoreUiStyle* ui, std::string* muteToggle) {
    static const PlayerListStyle kDefault;
    static const CoreUiStyle kDefaultUi;
    const PlayerListStyle& style = styleIn ? *styleIn : kDefault;
    const CoreUiStyle& u = ui ? *ui : kDefaultUi;
    g_listRect = Rect{};
    if (players.empty() || !style.show) return {};
    const Look L = CoreTheme::resolve(u, max.x - min.x, max.y - min.y, &style);
    // Classic draws exactly as before, unless there are more players than fit (or than the game's
    // row limit): then it's the same look, but in the list that scrolls.
    // (A game that changed the list's finer settings gets the list that has them, in the same look.)
    const bool plain = u.playerListWidth == 1.0f && u.showColumnNames && u.showBadges && u.edgeMargin < 0.0f;
    if (L.classic && plain && u.playerListPosition == "TopRight") {
        const std::vector<PlayerListGroup> groups = groupPlayers(players, style.teams);
        const bool headings = groups.size() > 1 || (!groups.empty() && !groups[0].team.empty());
        const int lines = (int)players.size() + (headings ? (int)groups.size() : 0);
        if (lines <= CoreTheme::visibleRows(lines, u.playerListMaxRows, 22.0f, (max.y - min.y) * 0.6f))
            return classicPlayerList(dl, min, max, players, open, clickedAt, tap, style, muteToggle);
    }
    return themedPlayerList(dl, min, max, players, open, clickedAt, tap, style, u, L, muteToggle);
}

PreviewBoxes drawBuiltInPreview(ImDrawList* dl, ImVec2 min, ImVec2 max, const CoreUiStyle& ui, const PlayerListStyle& list) {
    const Rect keepHealth = g_healthRect, keepList = g_listRect, keepHotbar = g_hotbarRect;   // (the real game's, left as they were)
    const float keepScroll = g_listScroll;
    PreviewBoxes out;
    const Look L = lookFor(&ui, min, max);
    const Rect screen = rectOf(min, max);
    // The hotbar: three made-up tools, the first one picked.
    {
        const CoreUiStyle keepUi = g_hotbarUi;
        const float keepMargin = g_hotbarMargin;
        g_hotbarUi = ui;
        g_hotbarMargin = L.margin;
        g_hs = (L.classic ? 1.0f : L.scale) * L.hotbar;
        const int n = 3;
        const ImVec2 a = hotbarStart(min, max, n);
        const char* names[] = {"Sword", "Bomb", "Flag"};
        for (int i = 0; i < n; ++i) {
            ImVec2 s0(a.x + i * (kSlot + kGap), a.y), s1(s0.x + kSlot, s0.y + kSlot);
            if (L.classic) {
                dl->AddRectFilled(s0, s1, i == 0 ? IM_COL32(245, 245, 245, 215) : IM_COL32(20, 22, 28, 160), 7.0f);
                dl->AddRect(s0, s1, i == 0 ? IM_COL32(40, 140, 255, 255) : IM_COL32(255, 255, 255, 60), 7.0f, 0, i == 0 ? 3.0f : 1.0f);
            } else {
                if (i == 0) { s0.y -= 4 * g_hs; s1.y -= 4 * g_hs; }
                panelBox(dl, L, s0, s1, ImDrawFlags_RoundCornersAll, i == 0);
                if (i == 0) dl->AddRect(s0, s1, col3(L.accent), std::min(L.radius, kSlot * 0.5f), 0, 2.5f * g_hs);
            }
            if (ui.showToolNames) {
                const ImVec2 ts = ImGui::CalcTextSize(names[i]);
                dl->AddText(ImVec2(s0.x + (kSlot - ts.x) * 0.5f, s1.y - ts.y - 4), i == 0 && L.classic ? IM_COL32(20, 20, 30, 255) : col3(L.text), names[i]);
            }
        }
        out.hotbar = Rect{a.x, a.y - 4 * g_hs, a.x + n * kSlot + (n - 1) * kGap, a.y + kSlot};
        g_hotbarUi = keepUi;
        g_hotbarMargin = keepMargin;
        g_hotbarRect = out.hotbar;
    }
    // The health bar, at three quarters.
    {
        Humanoid h;
        h.maxHealth = 100.0f;
        h.health = 75.0f;
        const Rect r = CoreTheme::healthRect(L, ui, screen, true, out.hotbar);
        if (L.classic) classicHealth(dl, L, r, 0.75f, h, ui.healthNumbers);
        else themedHealth(dl, L, r, 0.75f, h, ui.healthNumbers, ui.lowHealthWarning);
        out.health = r;
        g_healthRect = r;
    }
    // The player list: you and three others with made-up leaderstats.
    {
        std::vector<PlayerEntry> people(4);
        const char* who[] = {"You", "Nut", "Bolt", "Piston"};
        const char* wins[] = {"3", "5", "1", "0"};
        const char* score[] = {"120", "210", "45", "12"};
        for (int i = 0; i < 4; ++i) {
            people[i].name = who[i];
            people[i].stats = {{"Wins", wins[i]}, {"Score", score[i]}};
        }
        people[0].me = true;
        people[1].creator = true;
        bool open = true;
        drawPlayerList(dl, min, max, people, open, nullptr, nullptr, &list, &ui);
        out.list = g_listRect;
    }
    g_healthRect = keepHealth;
    g_listRect = keepList;
    g_hotbarRect = keepHotbar;
    g_listScroll = keepScroll;
    return out;
}

#undef kSlot
#undef kGap
#undef kPackW
#undef kPackH
#undef kPanelW
#undef kPanelMaxH
#undef kRowH


} // namespace Hud
