// Studio's UI Designer maths (game/GuiDesign.h): snapping to the parent and to other
// boxes, the 8 resize handles, and writing a moved box back into Position / Size the
// way it was already written (scale stays scale, pixels stay pixels). Also lays out a
// real ScreenGui on a phone and a big screen to check "Fit every screen".
//
//   UiDesignerTests
#include "game/GameGui.h"
#include "game/GuiDesign.h"
#include "renderer/Mesh.h"
#include "scene/Scene.h"
#include "scene/SceneNode.h"

#include <imgui.h>
#include <cmath>
#include <iostream>
#include <memory>
#include <string>

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    std::cout << (ok ? "ok    " : "FAIL  ") << what << "\n";
    if (!ok) ++failures;
}
bool near(float a, float b, float e = 0.01f) { return std::abs(a - b) <= e; }
std::string s(float v) { return std::to_string(v); }
}  // namespace

int main() {
    Mesh::headless = true;
    using namespace GuiDesign;
    const Box screen{0, 0, 800, 400};

    // --- Snapping a moved box ---
    {
        // 100 wide box whose middle is 3 pixels off the screen's middle: snaps to it.
        Snapped m = snapMove({347, 100, 447, 150}, screen, {});
        check(near(m.box.x0, 350) && near(m.box.x1, 450), "snaps to the middle of the screen (x0 " + s(m.box.x0) + ")");
        check(!m.guides.empty() && m.guides[0].vertical && near(m.guides[0].at, 400), "...and shows a guide line there");
        check(near(m.box.y0, 100), "...without moving up or down");

        // Lines up its left edge with the box next to it.
        Box other{120, 250, 220, 300};
        Snapped n = snapMove({124, 40, 184, 80}, screen, {other});
        check(near(n.box.x0, 120), "lines up with the left edge of the box below (" + s(n.box.x0) + ")");
        bool spans = false;
        for (const Guide& g : n.guides) if (g.vertical && near(g.at, 120) && g.from <= 40 && g.to >= 300) spans = true;
        check(spans, "...with a guide reaching both boxes");

        // Too far away: doesn't snap.
        Snapped f = snapMove({60, 60, 110, 110}, screen, {other}, 6.0f);
        check(near(f.box.x0, 60) && near(f.box.y0, 60) && f.guides.empty(), "nothing close: stays where you put it");

        // Edge of the screen.
        Snapped e = snapMove({-4, 2, 96, 52}, screen, {});
        check(near(e.box.x0, 0) && near(e.box.y0, 0), "snaps flat against the screen's top-left corner");
    }

    // --- Handles and resizing ---
    {
        Box b{100, 100, 200, 160};
        check(handleAt(b, 100, 100) == 0 && handleAt(b, 200, 160) == 4 && handleAt(b, 150, 100) == 1 &&
              handleAt(b, 100, 130) == 7 && handleAt(b, 150, 130) == -1, "finds the 8 handles (and not the middle)");

        Snapped r = resize(b, 3, 37, 0, screen, {}, 0.0f);   // right handle, no snapping
        check(near(r.box.x0, 100) && near(r.box.x1, 237) && near(r.box.y1, 160), "the right handle only moves the right edge");
        Snapped r3 = resize(b, 3, 198, 0, screen, {});
        check(near(r3.box.x1, 400), "...to the middle line when within 6 pixels (" + s(r3.box.x1) + ")");
        Snapped tl = resize(b, 0, -20, -10, screen, {}, 0.0f);
        check(near(tl.box.x0, 80) && near(tl.box.y0, 90) && near(tl.box.x1, 200), "the top-left handle moves the top-left corner");
        Snapped tiny = resize(b, 4, -500, -500, screen, {}, 0.0f);
        check(near(tiny.box.w(), 4) && near(tiny.box.h(), 4), "never smaller than 4 x 4 or inside out");
        Snapped keep = resize(b, 4, 100, 0, screen, {}, 0.0f, true);
        check(near(keep.box.w(), 200) && near(keep.box.h(), 120), "Shift keeps its shape (" + s(keep.box.w()) + " x " + s(keep.box.h()) + ")");
    }

    // --- Writing it back ---
    {
        // Written in pixels: stays pixels.
        UDim2 pos{0, 100, 0, 100}, size{0, 100, 0, 60};
        place(pos, size, {0, 0}, {100, 100, 200, 160}, {130, 90, 250, 160}, 800, 400);
        check(pos == UDim2{0, 130, 0, 90} && size == UDim2{0, 120, 0, 70}, "pixel UI stays pixels");

        // Written in scale: stays scale.
        UDim2 ps{0.125f, 0, 0.25f, 0}, ss{0.125f, 0, 0.15f, 0};
        place(ps, ss, {0, 0}, {100, 100, 200, 160}, {200, 100, 400, 160}, 800, 400);
        check(near(ps.xs, 0.25f, 1e-4f) && ps.xo == 0 && near(ss.xs, 0.25f, 1e-4f) && ss.xo == 0, "scale UI stays scale");

        // Middle anchor: Position is its middle.
        UDim2 pm{0.5f, 0, 0.5f, 0}, sm{0, 100, 0, 50};
        place(pm, sm, {0.5f, 0.5f}, {350, 175, 450, 225}, {350, 175, 450, 225 + 50}, 800, 400);
        check(near(pm.ys, 0.5625f, 1e-4f) && near(sm.yo, 100), "middle-anchored: grows both ways around Position (" + s(pm.ys) + ")");

        UDim2 a{0, 200, 0, 100}, b{0, 400, 0, 100};
        toScale(a, b, 800, 400);
        check(near(a.xs, 0.25f) && near(a.ys, 0.25f) && near(b.xs, 0.5f) && a.xo == 0 && b.yo == 0, "Fit every screen turns pixels into scale");
        toPixels(a, b, 800, 400);
        check(a == UDim2{0, 200, 0, 100} && b == UDim2{0, 400, 0, 100}, "...and back to pixels");
    }

    // --- A real ScreenGui on two screens ---
    {
        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.DisplaySize = ImVec2(1920, 1080);
        unsigned char* px; int w, h;
        io.Fonts->GetTexDataAsRGBA32(&px, &w, &h);
        ImGui::NewFrame();

        Scene scene;
        SceneNode* folder = scene.insert(std::make_unique<SceneNode>("StarterGui", NodeKind::Model), scene.root());
        auto screenGui = std::make_unique<SceneNode>("ScreenGui", NodeKind::Gui);
        screenGui->gui.type = GuiType::ScreenGui;
        SceneNode* sg = scene.insert(std::move(screenGui), folder);
        auto frame = std::make_unique<SceneNode>("Frame", NodeKind::Gui);
        frame->gui.type = GuiType::Frame;
        frame->gui.pos = {0, 211, 0, 97};
        frame->gui.size = {0, 422, 0, 195};
        SceneNode* f = scene.insert(std::move(frame), sg);

        ImVec2 a, b;
        bool onPhone = GameGui::rectOf(scene, ImVec2(0, 0), ImVec2(844, 390), f, a, b);
        check(onPhone && near(b.x - a.x, 422, 1), "a 422-wide frame on a phone (" + s(b.x - a.x) + ")");
        GameGui::rectOf(scene, ImVec2(0, 0), ImVec2(1920, 1080), f, a, b);
        check(near(b.x - a.x, 422, 1), "in pixels it stays 422 wide on a big screen (looks tiny there)");

        toScale(f->gui.pos, f->gui.size, 844, 390);
        GameGui::rectOf(scene, ImVec2(0, 0), ImVec2(1920, 1080), f, a, b);
        check(near(b.x - a.x, 960, 2) && near(a.x, 480, 2), "after Fit every screen it takes half a big screen too (" + s(b.x - a.x) + ")");
        ImGui::EndFrame();
        ImGui::DestroyContext();
    }

    std::cout << (failures ? "FAILED" : "all passed") << "\n";
    return failures ? 1 : 0;
}
