// Ball Bearing Bash's own screen (its HUD) fits phones, tablets and computers: plays the game
// on each screen size, with bots, through the lobby and into the first round, and checks the
// boxes it draws (mode and clock, status, vote cards, scoreboard, feed, banner) stay on the
// screen, don't sit on top of each other and, on a touch screen, stay clear of the touch
// stick and the jump button. On 0.8.3 test phones the HUD used to be about three times too
// big: it went by the camera's ViewportSize, which counts every real pixel, while the UI is
// already drawn bigger on phones.
//
//   MarbleHudFitTests <"Ball Bearing Bash.gbscene">
#include "core/Log.h"
#include "game/GameGui.h"
#include "game/GameSession.h"
#include "renderer/Mesh.h"
#include "scene/Scene.h"
#include "scene/Serializer.h"
#include "scripting/ScriptEngine.h"

#include <imgui.h>
#include <algorithm>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    std::cout << (ok ? "ok    " : "FAIL  ") << what << "\n";
    if (!ok) ++failures;
}

struct Box {
    std::string name;
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool overlaps(const Box& o) const { return x0 < o.x1 - 1 && o.x0 < x1 - 1 && y0 < o.y1 - 1 && o.y0 < y1 - 1; }
    std::string str() const {
        std::ostringstream s;
        s << name << " [" << (int)x0 << "," << (int)y0 << " - " << (int)x1 << "," << (int)y1 << "]";
        return s.str();
    }
};

// Where each visible box of the HUD is (in UI pixels), read the way a game script would.
const char* kProbe = R"(
    local gui = game:GetService("Players").LocalPlayer.PlayerGui:FindFirstChild("BashHud")
    if not gui then print("NOHUD") return end
    for _, f in ipairs(gui:GetChildren()) do
        if f:IsA("GuiObject") and f.Visible then
            local p, s = f.AbsolutePosition, f.AbsoluteSize
            print(string.format("BOX %s %.1f %.1f %.1f %.1f", f.Name, p.X, p.Y, s.X, s.Y))
        end
    end
)";

struct Screen {
    const char* what;
    float w, h;
    bool touch;
};

std::vector<Box> probe(GameSession& session, bool& hud) {
    std::vector<Log::Entry> lines;
    Log::setCapture(&lines);
    std::string err;
    session.scripts().runCommand(kProbe, err);
    Log::setCapture(nullptr);
    std::vector<Box> boxes;
    hud = true;
    for (const Log::Entry& e : lines) {
        if (e.text.find("NOHUD") != std::string::npos) hud = false;
        const size_t at = e.text.find("BOX ");
        if (at == std::string::npos) continue;
        std::istringstream in(e.text.substr(at + 4));
        Box b;
        float w = 0, h = 0;
        in >> b.name >> b.x0 >> b.y0 >> w >> h;
        b.x1 = b.x0 + w;
        b.y1 = b.y0 + h;
        boxes.push_back(b);
    }
    return boxes;
}

// Check one moment of the game on one screen; returns the names of the boxes it saw.
std::string checkBoxes(const Screen& sc, const char* when, const std::vector<Box>& boxes) {
    const std::string tag = std::string(sc.what) + ", " + when + ": ";
    std::string names, offScreen, onTop, onControls;
    // The touch stick (bottom left), and the jump button with a script's USE button to its
    // left (bottom right), as game/TouchControls.cpp draws them at the normal size.
    const Box stick{"stick", 50, sc.h - 190, 190, sc.h};
    const Box jump{"jump", sc.w - 240, sc.h - 160, sc.w, sc.h};
    for (size_t i = 0; i < boxes.size(); ++i) {
        const Box& b = boxes[i];
        names += b.name + " ";
        if (b.x0 < -1 || b.y0 < -1 || b.x1 > sc.w + 1 || b.y1 > sc.h + 1) offScreen += b.str() + " ";
        for (size_t j = i + 1; j < boxes.size(); ++j)
            if (b.overlaps(boxes[j])) onTop += b.str() + " on " + boxes[j].str() + " ";
        if (sc.touch && (b.overlaps(stick) || b.overlaps(jump))) onControls += b.str() + " ";
    }
    check(offScreen.empty(), tag + "every box is on the screen " + offScreen);
    check(onTop.empty(), tag + "no box sits on another " + onTop);
    if (sc.touch) check(onControls.empty(), tag + "nothing covers the touch stick or the jump button " + onControls);
    for (const Box& b : boxes) {
        if (b.name == "Scoreboard") check(b.y1 - b.y0 <= sc.h * 0.45f, tag + "the scoreboard is less than half the screen tall " + b.str());
        if (b.name == "Banner") check(b.x1 - b.x0 <= sc.w * 0.6f, tag + "the banner leaves the sides of the screen free " + b.str());
    }
    return names;
}

void play(const char* file, const Screen& sc) {
    ScriptEngine::setTouchScreen(sc.touch);
    Scene scene;
    std::string err;
    if (!Serializer::loadGameFile(scene, file, &err)) { check(false, std::string("load ") + file + ": " + err); return; }
    std::vector<Log::Entry> errors;
    Log::setCapture(&errors);
    GameSession session(&scene);
    session.start();
    Log::setCapture(nullptr);
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(sc.w, sc.h);
    constexpr float kStep = 1.0f / 30.0f;
    auto frame = [&](bool keys = false) {
        io.DeltaTime = kStep;
        ImGui::NewFrame();
        Log::setCapture(&errors);
        session.update(kStep, 0.0f, keys);
        GameGui::draw(ImGui::GetForegroundDrawList(), ImVec2(0, 0), ImVec2(sc.w, sc.h), scene);
        Log::setCapture(nullptr);
        ImGui::EndFrame();
    };
    // The lobby: votes, scoreboard, the clock.
    for (int i = 0; i < 30 * 8; ++i) frame();
    bool hud = false;
    std::vector<Box> lobby = probe(session, hud);
    check(hud, std::string(sc.what) + ": the game's screen is up");
    const std::string lobbyNames = checkBoxes(sc, "in the lobby", lobby);
    check(lobbyNames.find("Scoreboard") != std::string::npos && lobbyNames.find("Mode") != std::string::npos,
          std::string(sc.what) + ": the lobby shows the clock and the scoreboard (" + lobbyNames + ")");
    // Tab folds the scoreboard away, and back.
    auto boardHeight = [&] {
        for (const Box& b : probe(session, hud))
            if (b.name == "Scoreboard") return b.y1 - b.y0;
        return -1.0f;
    };
    auto tab = [&] {
        io.AddKeyEvent(ImGuiKey_Tab, true);
        frame(true);
        io.AddKeyEvent(ImGuiKey_Tab, false);
        frame(true);
        frame();
    };
    const float open = boardHeight();
    tab();
    const float folded = boardHeight();
    tab();
    const float again = boardHeight();
    check(folded > 0 && folded < open * 0.5f && folded < 90, std::string(sc.what) + ": Tab folds the scoreboard down to its title and button (" +
          std::to_string((int)open) + " -> " + std::to_string((int)folded) + ")");
    check(again > open - 1 && again < open + 1, std::string(sc.what) + ": and Tab opens it again (" + std::to_string((int)again) + ")");
    // Into the first round: its big banner pops up.
    bool sawBanner = false;
    for (int i = 0; i < 30 * 12 && !sawBanner; ++i) {
        frame();
        if (i % 15) continue;
        const std::vector<Box> now = probe(session, hud);
        for (const Box& b : now)
            if (b.name == "Banner") sawBanner = true;
        if (sawBanner) checkBoxes(sc, "as a round starts", now);
    }
    check(sawBanner, std::string(sc.what) + ": a round started and showed its banner");
    std::string problems;
    for (const Log::Entry& e : errors)
        if (e.level == Log::Level::Error) problems += e.text + "; ";
    check(problems.empty(), std::string(sc.what) + ": the game's scripts ran without errors " + problems);
    session.stop();
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) { std::cerr << "usage: MarbleHudFitTests <Ball Bearing Bash.gbscene>\n"; return 2; }
    Mesh::headless = true;
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1280, 720);
    io.IniFilename = nullptr;
    unsigned char* pixels = nullptr;
    int pw = 0, ph = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &pw, &ph);

    const Screen screens[] = {
        {"a phone held sideways (844 x 390)", 844, 390, true},
        {"a big phone held sideways (900 x 405)", 900, 405, true},
        {"a tablet (1180 x 820)", 1180, 820, true},
        {"a computer (1280 x 720)", 1280, 720, false},
        {"a big monitor (1920 x 1080)", 1920, 1080, false},
    };
    for (const Screen& sc : screens) play(argv[1], sc);
    ScriptEngine::setTouchScreen(false);
    ImGui::DestroyContext();
    std::cout << (failures ? "FAILED: " : "all passed") << (failures ? std::to_string(failures) : "") << "\n";
    return failures ? 1 : 0;
}
