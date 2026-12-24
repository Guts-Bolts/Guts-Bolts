// Menus with a game controller (core/PadNav.h, core/Pad.h).
//  * LB / RB step through a menu's tabs and wrap around at both ends; nothing happens
//    without a pad, or with only one tab.
//  * Plugging a pad in and pulling it out is noticed once each (Pad::justChanged), and
//    a pad that was already there when the game started isn't "plugged in".
//  * Pulling the pad out hands the hints back to the keyboard and mouse (Pad::inUse).
//  * The selection ring sits a little outside the selected button and breathes a bit.
//  * Button hints: the right labels, round face buttons and pill-shaped shoulders, and
//    a hint with text is wider than the picture alone.
//  * The ring only draws while the controller is what's being used.
//  * The emote wheel: a stick pushed up / right / down / left points at the top / right /
//    bottom / left emote, and a small push points at none.
//
//   PadNavTests
#include "core/Pad.h"
#include "core/PadNav.h"
#include "game/EmoteMenu.h"

#include <imgui.h>
#include <imgui_internal.h>
#include <cstring>
#include <functional>
#include <iostream>
#include <string>

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    std::cout << (ok ? "ok    " : "FAIL  ") << what << "\n";
    if (!ok) ++failures;
}

// One frame, like AppWindow::beginFrame / endFrame (without a screen).
void frame(const std::function<void()>& body = {}) {
    ImGuiIO& io = ImGui::GetIO();
    io.DeltaTime = 1.0f / 60.0f;
    Pad::injectApply();
    ImGui::NewFrame();
    Pad::update();
    if (body) body();
    PadNav::drawFocusRing();
    ImGui::Render();
}
} // namespace

int main() {
    // Pure helpers first.
    check(PadNav::nextTab(0, 3, 1) == 1, "RB: tab 1 -> 2");
    check(PadNav::nextTab(2, 3, 1) == 0, "RB on the last tab wraps to the first");
    check(PadNav::nextTab(0, 3, -1) == 2, "LB on the first tab wraps to the last");
    check(PadNav::nextTab(5, 0, 1) == 0, "no tabs: stays at 0");

    check(std::strcmp(PadNav::label(PadNav::Button::A), "A") == 0, "A is labelled A");
    check(std::strcmp(PadNav::label(PadNav::Button::RB), "RB") == 0, "RB is labelled RB");
    check(std::strcmp(PadNav::label(PadNav::Button::Menu), "Menu") == 0, "the Menu button is labelled Menu");
    check(PadNav::round(PadNav::Button::B) && PadNav::round(PadNav::Button::DpadRight), "face buttons and the D-pad are round");
    check(!PadNav::round(PadNav::Button::LB) && !PadNav::round(PadNav::Button::View), "shoulders and View are pills");

    ImVec2 lo, hi;
    PadNav::ringRect(ImVec2(100, 100), ImVec2(200, 140), 0.0f, &lo, &hi);
    check(lo.x < 100 && lo.y < 100 && hi.x > 200 && hi.y > 140, "the ring sits outside the button");
    ImVec2 lo2, hi2;
    PadNav::ringRect(ImVec2(100, 100), ImVec2(200, 140), 1.0f, &lo2, &hi2);
    check(lo2.x < lo.x && hi2.x > hi.x, "the ring breathes out a little at the top of its pulse");

    check(EmoteMenu::slotForStick(0, 1, 8) == 0, "emote wheel: stick up picks the top emote");
    check(EmoteMenu::slotForStick(1, 0, 8) == 2, "emote wheel: stick right picks the right one");
    check(EmoteMenu::slotForStick(0, -1, 8) == 4, "emote wheel: stick down picks the bottom one");
    check(EmoteMenu::slotForStick(-1, 0, 8) == 6, "emote wheel: stick left picks the left one");
    check(EmoteMenu::slotForStick(0.7f, 0.7f, 8) == 1, "emote wheel: up and right picks the one between");
    check(EmoteMenu::slotForStick(0.1f, 0.1f, 8) == -1, "emote wheel: a small push picks nothing");

    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1280, 720);
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad | ImGuiConfigFlags_NavEnableKeyboard;
    io.Fonts->Build();

    // No pad: LB / RB do nothing; nothing "plugged in" on the first frame.
    int tab = 0;
    bool stepped = true;
    frame([&] { stepped = PadNav::tabStep(tab, 3); });
    check(!stepped && tab == 0, "no controller: no tab change");
    check(Pad::justChanged() == 0, "the first frame isn't a plug-in");

    // Plug one in (it's noticed once), press RB: next tab.
    Pad::inject(ImGuiKey_GamepadR1, 1.0f);
    int change = 0;
    frame([&] { change = Pad::justChanged(); stepped = PadNav::tabStep(tab, 3); });
    check(change == 1, "plugging a controller in is noticed");
    check(stepped && tab == 1, "RB moves to the next tab");
    frame([&] { change = Pad::justChanged(); });
    check(change == 0, "...and only noticed once");

    // Let go, then LB twice: back past the first tab to the last.
    Pad::inject(ImGuiKey_GamepadR1, 0.0f);
    frame();
    Pad::inject(ImGuiKey_GamepadL1, 1.0f);
    frame([&] { PadNav::tabStep(tab, 3); });
    check(tab == 0, "LB moves back a tab");
    Pad::inject(ImGuiKey_GamepadL1, 0.0f);
    frame();
    Pad::inject(ImGuiKey_GamepadL1, 1.0f);
    frame([&] { PadNav::tabStep(tab, 3); });
    check(tab == 2, "LB on the first tab wraps to the last");
    int one = 0;
    frame([&] { stepped = PadNav::tabStep(one, 1); });
    check(!stepped && one == 0, "one tab: nothing to flip to");
    check(Pad::inUse(), "the pad was used last");

    // Hints: wider with text than without; drawing returns the same width it measured.
    float drawn = 0.0f, measured = 0.0f, bare = 0.0f;
    frame([&] {
        measured = PadNav::hintWidth(PadNav::Button::A, "Select", 24.0f);
        bare = PadNav::hintWidth(PadNav::Button::A, nullptr, 24.0f);
        drawn = PadNav::drawHint(ImGui::GetForegroundDrawList(), ImVec2(10, 10), PadNav::Button::A, "Select", 24.0f);
    });
    check(measured > bare && bare >= 24.0f, "a hint with text is wider than the button picture");
    check(drawn == measured, "drawing a hint is as wide as it measured");

    // The ring: a menu with a selected button, the controller in use -> it draws.
    auto ringFrame = [&](bool* drew) {
        frame([&] {
            ImGui::SetNextWindowPos(ImVec2(100, 100));
            ImGui::SetNextWindowSize(ImVec2(300, 200));
            ImGui::Begin("menu");
            ImGui::SetWindowFocus();
            ImGui::Button("One", ImVec2(200, 40));
            ImGui::Button("Two", ImVec2(200, 40));
            ImGui::End();
            ImGui::SetNavCursorVisible(true);
            ImGui::GetCurrentContext()->NavCursorVisible = true;
        });
        *drew = ImGui::GetForegroundDrawList(ImGui::GetMainViewport())->VtxBuffer.Size > 0;
    };
    Pad::inject(ImGuiKey_GamepadL1, 0.0f);
    Pad::inject(ImGuiKey_GamepadDpadDown, 1.0f);   // (a nav move: picks a button and shows the cursor)
    bool drew = false;
    ringFrame(&drew);
    Pad::inject(ImGuiKey_GamepadDpadDown, 0.0f);
    ringFrame(&drew);
    ringFrame(&drew);
    check(ImGui::GetCurrentContext()->NavId != 0, "a button is selected");
    check(drew, "with the controller in use, the ring is drawn");

    // Pull the pad out: noticed once, and the hints go back to the keyboard and mouse.
    Pad::injectClear();
    frame([&] { change = Pad::justChanged(); });
    check(change == -1, "pulling the controller out is noticed");
    check(!Pad::inUse(), "...and the keyboard and mouse take over");
    ringFrame(&drew);
    check(!drew, "no controller: no ring");

    ImGui::DestroyContext();
    std::cout << (failures ? "FAILED" : "all passed") << "\n";
    return failures ? 1 : 0;
}
