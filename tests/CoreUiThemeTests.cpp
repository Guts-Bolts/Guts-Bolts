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

    std::cout << (failures ? "FAILED: " : "all passed") << (failures ? std::to_string(failures) : "") << "\n";
    return failures ? 1 : 0;
}
