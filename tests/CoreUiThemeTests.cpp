// The built-in game UI themes (game/CoreTheme.h, scene/CoreUiStyle.h): the ready-made looks,
// the game's own colours on top, old player-list colours still winning, words growing on big
// screens, and the layout that keeps the health bar, player list and big messages apart
// (the marble game's "Nut turned Player into a zombie!" used to sit on top of the list).
// Also: saving with the place, StarterGui:SetCore("CoreUiStyle"), and drawing every theme.
//
//   CoreUiThemeTests <a game file with a baseplate>
#include "core/Log.h"
#include "game/CoreTheme.h"
#include "game/GameSession.h"
#include "game/Hud.h"
#include "renderer/Mesh.h"
#include "scene/Scene.h"
#include "scene/Serializer.h"

#include <imgui.h>
#include <cmath>
#include <cstdio>
#include <vector>
#include <iostream>
#include <string>

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    std::cout << (ok ? "ok    " : "FAIL  ") << what << "\n";
    if (!ok) ++failures;
}
bool near(float a, float b, float e = 0.01f) { return std::abs(a - b) <= e; }
std::string run(GameSession& session, const std::string& code) {
    std::vector<Log::Entry> lines;
    Log::setCapture(&lines);
    std::string err;
    const bool ok = session.scripts().runCommand(code, err);
    Log::setCapture(nullptr);
    std::string out = ok ? "" : "ERROR " + err;
    for (const Log::Entry& e : lines) {
        if (e.level == Log::Level::Error) out += "ERROR " + e.text;
        else if (e.text.rfind("> ", 0) != 0) out += e.text;
    }
    return out;
}
// Every setting changed away from how a new game starts (through the list of settings).
CoreUiStyle everythingChanged() {
    using F = CoreTheme::Field;
    CoreUiStyle u;
    const CoreUiStyle d;
    for (const F& f : CoreTheme::fields()) {
        switch (f.kind) {
        case F::Color: u.*f.color = glm::vec3(0.2f, 0.4f, 0.6f); break;
        case F::Number: u.*f.number = std::round((f.lo + (f.hi - f.lo) * 0.3f) * 100.0f) / 100.0f; break;
        case F::Integer: u.*f.integer = 7; break;
        case F::Tri: u.*f.integer = 0; break;
        case F::Toggle: u.*f.toggle = !(d.*f.toggle); break;
        case F::Choice: u.*f.word = f.choices[f.choiceCount - 1] == d.*f.word ? f.choices[0] : f.choices[f.choiceCount - 1]; break;
        case F::Text: u.*f.word = "Wasted"; break;
        }
    }
    return u;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) { std::cerr << "usage: CoreUiThemeTests <game file>\n"; return 2; }
    using namespace CoreTheme;

    // --- Themes ---
    {
        CoreUiStyle s;
        const Look m = resolve(s, 1280, 720);
        check(s.theme == "Modern" && m.theme == "Modern" && !m.classic, "the default theme is Modern");
        check(m.radius > 6.0f && m.shadow && m.bold, "Modern: rounder corners, soft shadow, bold words");
        for (int i = 0; i < kThemeCount; ++i) check(known(kThemes[i]) && std::string(describe(kThemes[i])).size() > 10, std::string("theme ") + kThemes[i] + " is known and described");
        check(!known("Comic Sans"), "an unknown theme isn't");
        s.theme = "Nonsense";
        check(resolve(s, 1280, 720).theme == "Modern", "an unknown theme draws as Modern");

        CoreUiStyle c;
        c.theme = "Classic";
        const Look cl = resolve(c, 1920, 1080);
        check(cl.classic && near(cl.panel.a, 0.5f) && near(cl.scale, 1.0f) && near(cl.radius, 6.0f), "Classic = the old look, and it never grows");

        // Big screens grow the words; small ones never go below 90%.
        CoreUiStyle d;
        const float big = resolve(d, 1920, 1080).scale, small = resolve(d, 790, 365).scale;
        check(big > 1.4f && near(small, 1.0f), "words grow on a big screen (" + std::to_string(big) + "), never shrink on a small one (" + std::to_string(small) + ")");
        d.autoScale = false;
        d.textScale = 1.5f;
        check(near(resolve(d, 1920, 1080).scale, 1.5f), "AutoScale off: just the game's text size");
        d.textScale = 9.0f;
        check(near(resolve(d, 0, 0).scale, 1.75f), "text size is capped at 1.75");

        // The game's own colours on top of the theme.
        CoreUiStyle o;
        o.theme = "Neon";
        o.accent = glm::vec3(1, 0, 0);
        o.panelTransparency = 0.0f;
        o.cornerRadius = 20.0f;
        o.boldText = 0;
        const Look n = resolve(o, 1280, 720);
        check(n.accent == glm::vec3(1, 0, 0) && near(n.panel.a, 1.0f) && near(n.radius, 20.0f) && !n.bold && n.glow,
              "the game's accent, see-through, corners and bold go on top of Neon (which still glows)");

        // A game that set the player list's colours before themes keeps them.
        PlayerListStyle pl;
        pl.background = glm::vec3(0, 0, 0.5f);
        pl.titleColor = glm::vec3(0, 1, 0);
        const Look withOld = resolve(CoreUiStyle{}, 1280, 720, &pl);
        check(withOld.panel.b > 0.49f && withOld.title == glm::vec3(0, 1, 0), "old PlayerListStyle colours still win");
        check(near(withOld.panel.a, resolve(CoreUiStyle{}, 1280, 720).panel.a), "...but only the ones it changed");
    }

    // --- Layout ---
    {
        const Rect screen{0, 0, 790, 365};   // the marble game's screenshot
        CoreUiStyle s;
        const Look l = resolve(s, screen.w(), screen.h());
        const Rect health = healthRect(l, s, screen, true);
        const Rect list = listRect(l, s, screen, 260, 90, health);
        check(!health.overlaps(list) && list.y0 > health.y1 && near(list.x1, health.x1), "the player list sits under the health bar, lined up");
        // The big message wants to be at 22% of the height, right where the list is: it moves under it.
        const Rect msg = messageRect(screen, 520, 50, screen.h() * 0.22f, {list, health});
        check(!msg.overlaps(list) && !msg.overlaps(health), "the big message keeps clear of the player list (top " + std::to_string(msg.y0) + ")");
        check(near((msg.x0 + msg.x1) * 0.5f, 395.0f), "...and stays in the middle");
        // A message that's clear already doesn't move.
        const Rect free = messageRect(screen, 200, 40, 200, {list});
        check(near(free.y0, 180), "a message with room stays where it wanted to be");
        // An enormous list: the message doesn't get pushed off the screen.
        const Rect tall = listRect(l, s, screen, 700, 330, health);
        const Rect msg2 = messageRect(screen, 300, 50, 80, {tall});
        check(msg2.y1 <= screen.y1, "a huge list never pushes the message off the screen");

        // Moving things around.
        s.playerListPosition = "TopLeft";
        s.healthPosition = "BottomCenter";
        const Rect h2 = healthRect(l, s, screen, true);
        check(h2.y1 <= hotbarTop(l, screen, true) && near((h2.x0 + h2.x1) * 0.5f, 395.0f, 1.0f), "BottomCenter health sits above the hotbar, in the middle");
        const Rect l2 = listRect(l, s, screen, 200, 120, h2);
        check(l2.x0 < 40 && l2.y0 < 40, "TopLeft list goes top-left");
        check(labelsTop(screen, 0, {l2}) > l2.y1, "script labels start under a top-left player list");
        check(labelsTop(screen, 0, {list}) < 40, "...but not under a top-right one");
        s.playerListPosition = "BottomRight";
        s.healthPosition = "BottomRight";
        const Rect h3 = healthRect(l, s, screen, true), l3 = listRect(l, s, screen, 200, 100, h3);
        check(l3.y1 <= h3.y0 && !l3.overlaps(h3), "bottom-right: the list stacks above the health bar");

        CoreUiStyle c;
        c.theme = "Classic";
        const Look cl = resolve(c, 1280, 720);
        const Rect ch = healthRect(cl, c, Rect{0, 0, 1280, 720}, true);
        check(near(ch.x0, 1280 - 196) && near(ch.y0, 16) && near(ch.w(), 180), "Classic health bar is exactly where it always was");

        check(visibleRows(30, 10, 20, 1000) == 10 && visibleRows(30, 0, 20, 200) == 10 && visibleRows(3, 10, 20, 1000) == 3,
              "the list shows up to the game's row limit, or what fits");
        check(knownListPosition("TopLeft") && !knownListPosition("Middle") && knownHealthPosition("BottomCenter"), "places are checked");
    }

    // --- Saved with the place, scripts, drawing ---
    Mesh::headless = true;
    // --- Every setting (CoreTheme::fields): names, and what each one does ---
    {
        std::vector<std::string> lua, json;
        bool unique = true, described = true;
        for (const Field& f : fields()) {
            for (const std::string& n : lua) if (n == f.lua) unique = false;
            for (const std::string& n : json) if (n == f.json) unique = false;
            lua.push_back(f.lua);
            json.push_back(f.json);
            if (std::string(f.help).size() < 10) described = false;
            if (f.kind == Field::Color && !f.lookColor) described = false;
            if (f.kind == Field::Tri && !f.lookTri) described = false;
        }
        check(fields().size() >= 45, "lots of settings (" + std::to_string(fields().size()) + ")");
        check(unique, "every setting has its own script name and saved name");
        check(described, "every setting says what it does (and what the theme uses)");
        check(field("BackgroundColor") == field("PanelColor") && field("PanelColor") && !field("Wobble"), "old names still find their setting");
        check(!(everythingChanged() == CoreUiStyle{}), "(the test changes every setting)");

        CoreUiStyle s;
        s.title = glm::vec3(1, 0, 0); s.subtext = glm::vec3(0, 1, 0); s.healthColor = glm::vec3(0, 0, 1);
        s.healthMid = glm::vec3(1, 1, 0); s.healthLow = glm::vec3(1, 0, 1); s.border = glm::vec3(0, 1, 1);
        Look l = resolve(s, 1280, 720);
        check(l.title == glm::vec3(1, 0, 0) && l.muted == glm::vec3(0, 1, 0), "title and small text colours");
        check(l.healthHigh == glm::vec3(0, 0, 1) && l.healthMid == glm::vec3(1, 1, 0) && l.healthLow == glm::vec3(1, 0, 1), "health bar colours");
        check(glm::vec3(l.border) == glm::vec3(0, 1, 1) && l.border.a > 0.5f, "edge colour");
        s = CoreUiStyle{};
        s.borderThickness = 0.0f;
        check(resolve(s, 1280, 720).border.a == 0.0f, "edge thickness 0 = no edge");
        s.theme = "Classic"; s.borderThickness = 3.0f;
        l = resolve(s, 1280, 720);
        check(l.border.a > 0.0f && near(l.borderWidth, 3.0f), "an edge on a theme that has none");
        s = CoreUiStyle{};
        s.shadows = 0; s.stripedRows = 0; s.healthIcon = 0; s.uppercaseTitles = 1; s.glow = 1; s.animations = false;
        l = resolve(s, 1280, 720);
        check(!l.shadow && !l.zebra && !l.heart && l.upper && l.glow && l.border.a > 0.5f && !l.animations, "the on/off switches beat the theme");
        s = CoreUiStyle{};
        s.textScale = 1.0f;
        const Rect screen{0, 0, 1280, 720};
        const Rect h0 = healthRect(resolve(s, 1280, 720), s, screen, true);
        s.edgeMargin = 40.0f;
        const Rect h1 = healthRect(resolve(s, 1280, 720), s, screen, true);
        check(near(h1.y0, 40.0f) && near(1280.0f - h1.x1, 40.0f) && h0.y0 < h1.y0, "gap from the screen edge moves things in");
        s = CoreUiStyle{};
        s.healthBarWidth = 2.0f;
        check(healthRect(resolve(s, 1280, 720), s, screen, true).w() > h0.w() * 1.8f, "a wider health bar");
        s.healthBarWidth = 1.0f;
        s.healthPosition = "TopCenter";
        const Rect tc = healthRect(resolve(s, 1280, 720), s, screen, true);
        check(near((tc.x0 + tc.x1) * 0.5f, 640.0f, 1.0f) && tc.y0 < 40, "health bar at the top middle");
        s.healthPosition = "BottomLeft"; s.playerListPosition = "BottomLeft";
        Look lk = resolve(s, 1280, 720);
        const Rect bl = healthRect(lk, s, screen, true);
        const Rect lb = listRect(lk, s, screen, 300, 200, bl);
        check(bl.x0 < 40 && bl.y1 > 680 && lb.x0 < 40 && !lb.overlaps(bl) && lb.y1 <= bl.y0, "bottom-left: the list sits above the health bar");
        s = CoreUiStyle{};
        check(near(hotbarLeft(s, screen, 3, 58, 6, 16) + (3 * 58 + 12) * 0.5f, 640.0f, 1.0f), "hotbar in the middle");
        s.hotbarPosition = "BottomLeft";
        check(near(hotbarLeft(s, screen, 3, 58, 6, 16), 16.0f), "hotbar on the left");
        s.hotbarPosition = "BottomRight";
        check(near(hotbarLeft(s, screen, 3, 58, 6, 16) + 3 * 58 + 12, 1264.0f, 1.0f), "hotbar on the right");
        s = CoreUiStyle{};
        s.hotbarSize = 1.5f;
        check(hotbarTop(resolve(s, 1280, 720), screen, true) < hotbarTop(resolve(CoreUiStyle{}, 1280, 720), screen, true), "a bigger hotbar is taller");
        s = CoreUiStyle{};
        const float top = messageY(s, screen, false);
        s.messagePosition = "Middle";
        const float mid = messageY(s, screen, false);
        s.messagePosition = "Bottom";
        check(top < mid && mid < messageY(s, screen, false), "message at the top, middle or bottom");
        CoreUiStyle r = everythingChanged();
        r.theme = "Neon";
        resetLook(r);
        check(!r.accent && !r.healthLow && r.cornerRadius < 0 && r.shadows < 0 && r.theme == "Neon" && r.hotbarPosition != "BottomCenter",
              "\"Theme's colours and sizes\" resets the look but keeps places");
    }

    ImGui::CreateContext();
    ImGui::GetIO().DisplaySize = ImVec2(1280, 720);
    unsigned char* pixels = nullptr;
    int pw = 0, ph = 0;
    ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&pixels, &pw, &ph);

    Scene scene;
    std::string err;
    if (!Serializer::loadGameFile(scene, argv[1], &err)) { std::cerr << "couldn't load: " << err << "\n"; return 1; }
    check(scene.world().coreUi == CoreUiStyle{}, "an old game loads with the default (Modern) UI look");
    {
        std::string saved = Serializer::saveScene(scene);
        check(saved.find("coreUi") == std::string::npos, "an unchanged look isn't saved");
        CoreUiStyle& u = scene.world().coreUi;
        u.theme = "Arcade";
        u.accent = glm::vec3(0.1f, 0.2f, 0.3f);
        u.cornerRadius = 3.0f;
        u.textScale = 1.25f;
        u.playerListPosition = "TopLeft";
        u.healthPosition = "BottomCenter";
        u.healthNumbers = false;
        u.playerListMaxRows = 6;
        u.boldText = 0;
        saved = Serializer::saveScene(scene);
        Scene back;
        check(Serializer::loadScene(back, saved, &err), "saves and loads again");
        const CoreUiStyle& b = back.world().coreUi;
        check(b == u, "every UI look setting comes back (theme " + b.theme + ", list " + b.playerListPosition + ")");
        check(!b.panel && !b.text && b.panelTransparency < 0.0f, "...and the colours it didn't set stay the theme's");
        u = CoreUiStyle{};
    }

    {   // every setting saves and loads
        CoreUiStyle& u = scene.world().coreUi;
        u = everythingChanged();
        const std::string saved = Serializer::saveScene(scene);
        Scene back;
        check(Serializer::loadScene(back, saved, &err), "a place with every UI setting changed loads");
        check(back.world().coreUi == u, "every one of the " + std::to_string(fields().size()) + " UI settings comes back");
        u = CoreUiStyle{};
    }

    GameSession session(&scene);
    session.start();
    {
        std::string out = run(session, R"(
            local sg = game:GetService("StarterGui")
            sg:SetCore("CoreUiTheme", "Glass")
            print(sg:GetCore("CoreUiTheme"))
            sg:SetCore("CoreUiStyle", { AccentColor = Color3.fromRGB(255, 200, 0), PlayerListPosition = "TopLeft",
                                        HealthBarPosition = "BottomCenter", TextScale = 1.3, ShowHealthNumbers = false })
            local st = sg:GetCore("CoreUiStyle")
            print(st.Theme, st.PlayerListPosition, st.HealthBarPosition, st.ShowHealthNumbers, math.floor(st.AccentColor.G * 255 + 0.5))
            print(pcall(function() sg:SetCore("CoreUiTheme", "Comic") end))
            print(pcall(function() sg:SetCore("CoreUiStyle", { PlayerListPosition = "Middle" }) end))
            sg:SetCore("PlayerListStyle", { Position = "BottomRight" })
            print(sg:GetCore("CoreUiStyle").PlayerListPosition)
            sg:SetCore("CoreUiStyle", { ResetColors = true })
            print(sg:GetCore("CoreUiStyle").Theme)
        )");
        const CoreUiStyle& u = scene.world().coreUi;
        check(out.find("Glass") == 0 && u.theme == "Glass", "SetCore(\"CoreUiTheme\") picks a theme (" + out + ")");
        check(out.find("Glass TopLeft BottomCenter false 200") != std::string::npos, "SetCore / GetCore(\"CoreUiStyle\")");
        check(out.find("false") != std::string::npos && out.find("isn't a theme") != std::string::npos, "an unknown theme is a clear error");
        check(out.find("can't be 'Middle'") != std::string::npos, "an unknown place is a clear error");
        check(u.playerListPosition == "BottomRight", "PlayerListStyle.Position moves the list too");
        check(!u.accent && u.theme == "Glass" && near(u.textScale, 1.3f), "ResetColors puts the theme's colours back, keeps the rest");
        scene.world().coreUi = CoreUiStyle{};
    }
    {   // every setting through SetCore and back through GetCore
        const CoreUiStyle want = everythingChanged();
        std::string code = "local sg = game:GetService('StarterGui')\nsg:SetCore('CoreUiStyle', {\n";
        using F = CoreTheme::Field;
        for (const F& f : fields()) {
            char v[160] = "";
            switch (f.kind) {
            case F::Color: { const glm::vec3 c = *(want.*f.color); std::snprintf(v, sizeof(v), "Color3.new(%g, %g, %g)", c.r, c.g, c.b); break; }
            case F::Number: std::snprintf(v, sizeof(v), "%g", want.*f.number); break;
            case F::Integer: std::snprintf(v, sizeof(v), "%d", want.*f.integer); break;
            case F::Tri: std::snprintf(v, sizeof(v), "%s", want.*f.integer ? "true" : "false"); break;
            case F::Toggle: std::snprintf(v, sizeof(v), "%s", want.*f.toggle ? "true" : "false"); break;
            case F::Choice: case F::Text: std::snprintf(v, sizeof(v), "'%s'", (want.*f.word).c_str()); break;
            }
            code += std::string("  ") + f.lua + " = " + v + ",\n";
        }
        code += "})\nlocal st = sg:GetCore('CoreUiStyle')\nlocal n = 0\nfor _ in pairs(st) do n = n + 1 end\n"
                "print(n, st.DeathText, st.HotbarPosition, st.Shadows, st.ChatPosition)\n"
                "print(pcall(function() sg:SetCore('CoreUiStyle', { HotbarPosition = 'Sky' }) end))\n"
                "print(pcall(function() sg:SetCore('CoreUiStyle', { Wobble = 1 }) end))\n"
                "sg:SetCore('CoreUiStyle', { AccentColor = false })\n";
        const std::string out = run(session, code);
        const CoreUiStyle& u = scene.world().coreUi;
        CoreUiStyle expect = want;
        expect.accent.reset();
        check(u == expect, "SetCore sets every UI setting (" + out.substr(0, 120) + ")");
        check(out.find(std::to_string(fields().size()) + " Wasted") == 0, "GetCore gives every setting back");
        check(out.find("can't be 'Sky'") != std::string::npos && out.find("has no 'Wobble'") != std::string::npos, "wrong names and places are clear errors");
        scene.world().coreUi = CoreUiStyle{};
    }

    // Every theme draws without trouble; with 30 players the list stays a sensible height.
    {
        std::vector<PlayerEntry> people(30);
        for (int i = 0; i < 30; ++i) {
            people[i].name = "Player" + std::to_string(i);
            people[i].stats = {{"Wins", std::to_string(i % 7)}, {"Score", std::to_string(i * 13)}};
            people[i].team = i % 2 ? "Red" : "Blue";
        }
        people[3].me = true;
        for (int t = 0; t < kThemeCount; ++t) {
            CoreUiStyle u;
            u.theme = kThemes[t];
            ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
            ImGui::NewFrame();
            ImDrawList* dl = ImGui::GetForegroundDrawList();
            bool open = true;
            Hud::drawPlayerList(dl, ImVec2(0, 0), ImVec2(1280, 720), people, open, nullptr, nullptr, nullptr, &u);
            const CoreTheme::Rect r = Hud::listArea();
            const Hud::PreviewBoxes pv = Hud::drawBuiltInPreview(dl, ImVec2(0, 0), ImVec2(844, 390), u, PlayerListStyle{});
            ImGui::EndFrame();
            check(!r.empty() && r.h() <= 720 * 0.75f && r.x1 <= 1280, std::string(kThemes[t]) + ": 30 players fit (list " + std::to_string((int)r.h()) + " tall)");
            check(!pv.list.overlaps(pv.health) && !pv.list.overlaps(pv.hotbar) && !pv.health.overlaps(pv.hotbar),
                  std::string(kThemes[t]) + ": on a sideways phone the list, health bar and hotbar don't overlap");
            check(Hud::listArea().x0 == r.x0 && Hud::listArea().y1 == r.y1, std::string(kThemes[t]) + ": the preview leaves the game's own boxes alone");
        }
        // Folded away: just the title bar.
        ImGui::NewFrame();
        bool open = false;
        Hud::drawPlayerList(ImGui::GetForegroundDrawList(), ImVec2(0, 0), ImVec2(1280, 720), people, open);
        ImGui::EndFrame();
        check(Hud::listArea().h() < 60, "folded, the list is just its title bar");
    }

    // Every place and every switch draws without trouble, and the boxes stay on the screen.
    {
        std::vector<PlayerEntry> people(6);
        for (int i = 0; i < 6; ++i) { people[i].name = "P" + std::to_string(i); people[i].stats = {{"Wins", "1"}}; people[i].verified = true; }
        int bad = 0, runs = 0;
        std::string firstBad;
        const ImVec2 screens[] = {ImVec2(1280, 720), ImVec2(844, 390)};   // a computer, a phone held sideways
        for (const ImVec2& sc : screens)
        for (int lp = 0; lp < kListPositionCount; ++lp)
            for (int hp = 0; hp < kHealthPositionCount; ++hp)
                for (int bp = 0; bp < kHotbarPositionCount; ++bp)
                for (int t = 0; t < kThemeCount; t += 2) {
                    CoreUiStyle u = (lp + hp + bp) % 2 ? everythingChanged() : CoreUiStyle{};
                    u.theme = kThemes[t];
                    u.playerListPosition = kListPositions[lp];
                    u.healthPosition = kHealthPositions[hp];
                    u.hotbarPosition = kHotbarPositions[bp];
                    if (t == 2) { u.playerListWidth = 1.8f; u.healthBarWidth = 1.8f; }
                    ImGui::NewFrame();
                    ImDrawList* dl = ImGui::GetForegroundDrawList();
                    const Hud::PreviewBoxes pv = Hud::drawBuiltInPreview(dl, ImVec2(0, 0), sc, u, PlayerListStyle{});
                    ImGui::EndFrame();
                    ++runs;
                    const auto onScreen = [&](const Rect& b) { return b.x0 >= -1 && b.y0 >= -1 && b.x1 <= sc.x + 1 && b.y1 <= sc.y + 1; };
                    if (!onScreen(pv.list) || !onScreen(pv.health) || !onScreen(pv.hotbar) || pv.list.overlaps(pv.health) ||
                        pv.list.overlaps(pv.hotbar) || pv.health.overlaps(pv.hotbar)) {
                        if (!bad) firstBad = std::string(" first: ") + u.theme + " " + u.playerListPosition + " " + u.healthPosition + " " + u.hotbarPosition + " " + std::to_string((int)sc.x);
                        ++bad;
                    }
                }
        check(bad == 0, "every place for the list, health bar and hotbar, in " + std::to_string(runs) + " looks and two screens: on screen, not on top of each other (" + std::to_string(bad) + " bad" + firstBad + ")");
        CoreUiStyle wide;
        wide.playerListWidth = 1.8f;
        ImGui::NewFrame();
        bool open = true;
        Hud::drawPlayerList(ImGui::GetForegroundDrawList(), ImVec2(0, 0), ImVec2(1280, 720), people, open, nullptr, nullptr, nullptr, nullptr);
        const float normalW = Hud::listArea().w();
        Hud::drawPlayerList(ImGui::GetForegroundDrawList(), ImVec2(0, 0), ImVec2(1280, 720), people, open, nullptr, nullptr, nullptr, &wide);
        ImGui::EndFrame();
        check(Hud::listArea().w() > normalW * 1.4f, "a wider player list");
    }

    std::cout << (failures ? "FAILED: " : "all passed") << (failures ? std::to_string(failures) : "") << "\n";
    return failures ? 1 : 0;
}
