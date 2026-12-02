// Roblox UI properties that used to be kept but did nothing now work (the "Fits Like a
// Glove" update): AutomaticSize, TextTruncate, MaxVisibleGraphemes, Interactable,
// HoverImage / PressedImage, ImageRectOffset / ImageRectSize, ScaleType, SliceCenter,
// SliceScale and TileSize. Checks the script side, saving, layout, drawing and clicks.
//
//   UiPropsTests <a game file>
#include "core/Log.h"
#include "game/GameGui.h"
#include "game/GameSession.h"
#include "renderer/Mesh.h"
#include "scene/Scene.h"
#include "scene/SceneNode.h"
#include "scene/Serializer.h"

#include <imgui.h>
#include <functional>
#include <iostream>
#include <string>

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    std::cout << (ok ? "ok    " : "FAIL  ") << what << "\n";
    if (!ok) ++failures;
}

std::string run(GameSession& session, const std::string& code) {
    std::vector<Log::Entry> lines;
    Log::setCapture(&lines);
    std::string err;
    const bool ok = session.scripts().runCommand(code, err);
    Log::setCapture(nullptr);
    std::string out = ok ? "" : "ERROR " + err;
    for (const Log::Entry& e : lines) {
        if (e.level == Log::Level::Error) out += "ERROR " + e.text;
        else if (e.level == Log::Level::Warn) out += "WARN " + e.text;
        else if (e.text.rfind("> ", 0) != 0) out += e.text;
    }
    return out;
}

SceneNode* named(SceneNode* n, const std::string& name) {
    if (n->name == name) return n;
    for (auto& c : n->children) if (SceneNode* f = named(c.get(), name)) return f;
    return nullptr;
}

const ImVec2 kMin(0, 0), kMax(1280, 720);

ImVec2 sizeOf(Scene& scene, const std::string& name) {
    SceneNode* n = named(scene.root(), name);
    ImVec2 a, b;
    if (!n || !GameGui::rectOf(scene, kMin, kMax, n, a, b)) return ImVec2(-1, -1);
    return ImVec2(b.x - a.x, b.y - a.y);
}

// Draw the UI into a fresh list; how far right any letter of `name` reaches, and how many
// vertices it took.
struct Drawn { float right = 0.0f; int verts = 0; };
Drawn draw(Scene& scene) {
    ImDrawList dl(ImGui::GetDrawListSharedData());
    dl._ResetForNewFrame();
    dl.PushTexture(ImGui::GetIO().Fonts->TexRef);
    dl.PushClipRect(kMin, kMax);
    GameGui::draw(&dl, kMin, kMax, scene);
    Drawn d;
    d.verts = dl.VtxBuffer.Size;
    for (const ImDrawVert& v : dl.VtxBuffer) d.right = std::max(d.right, v.pos.x);
    return d;
}

// Hide every ScreenGui but `keep` (so one thing at a time is drawn).
void only(Scene& scene, const std::string& keep) {
    std::function<void(SceneNode*)> walk = [&](SceneNode* n) {
        if (n->isGui() && n->gui.type == GuiType::ScreenGui) n->enabled = n->name == keep;
        for (auto& c : n->children) walk(c.get());
    };
    walk(scene.root());
}
} // namespace

int main(int argc, char** argv) {
    if (argc < 2) { std::cerr << "usage: UiPropsTests <game file>\n"; return 2; }
    Mesh::headless = true;
    ImGui::CreateContext();
    ImGui::GetIO().DisplaySize = ImVec2(1280, 720);
    unsigned char* pixels = nullptr;
    int pw = 0, ph = 0;
    ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&pixels, &pw, &ph);
    ImGui::NewFrame();

    Scene scene;
    GameSession session(&scene);
    std::string err;
    if (!Serializer::loadGameFile(scene, argv[1], &err)) { std::cerr << "couldn't load: " << err << "\n"; return 1; }
    session.start();

    // --- The script side: they read back what was set, with no "kept" warning ---------
    std::string out = run(session, R"(
        local sg = Instance.new("ScreenGui") sg.Name = "Props" sg.Parent = game:GetService("StarterGui")
        local l = Instance.new("TextLabel") l.Name = "L" l.Parent = sg
        l.AutomaticSize = Enum.AutomaticSize.XY
        l.TextTruncate = Enum.TextTruncate.AtEnd
        l.MaxVisibleGraphemes = 5
        local b = Instance.new("ImageButton") b.Name = "B" b.Parent = sg
        b.Interactable = false
        b.HoverImage = "rbxassetid://123" b.PressedImage = "gb:7"
        b.ImageRectOffset = Vector2.new(32, 64) b.ImageRectSize = Vector2.new(16, 16)
        b.ScaleType = Enum.ScaleType.Slice
        b.SliceCenter = Rect.new(4, 4, 12, 12)
        b.SliceScale = 2
        b.TileSize = UDim2.new(0, 8, 0, 8)
        print(l.AutomaticSize, l.TextTruncate, l.MaxVisibleGraphemes, b.Interactable, b.HoverImage, b.PressedImage)
        print(b.ImageRectOffset.X, b.ImageRectSize.Y, b.ScaleType, b.SliceCenter.Min.X, b.SliceCenter.Max.Y, b.SliceCenter.Width,
              b.SliceScale, b.TileSize.X.Offset)
    )");
    check(out.find("XY AtEnd 5 false rbxassetid://123 gb:7") != std::string::npos, "AutomaticSize, TextTruncate, MaxVisibleGraphemes, Interactable, Hover/PressedImage (" + out + ")");
    check(out.find("32 16 Slice 4 12 8 2 8") != std::string::npos, "ImageRect*, ScaleType, SliceCenter (a Rect), SliceScale, TileSize (" + out + ")");
    check(out.find("WARN") == std::string::npos, "no \"kept but doesn't change anything\" warnings any more");

    // --- Saved and loaded with the game ------------------------------------------------
    {
        SceneNode* b = named(scene.root(), "B");
        nlohmann::json j = Serializer::guiToJson(b->gui);
        GuiProps back;
        Serializer::guiFromJson(back, j);
        check(!back.interactable && back.hoverImage == "rbxassetid://123" && back.pressedImage == "gb:7" && back.rectOffset == glm::vec2(32, 64) &&
              back.rectSize == glm::vec2(16, 16) && back.scaleType == 1 && back.sliceCenter == glm::vec4(4, 4, 12, 12) &&
              back.sliceScale == 2.0f && back.tileSize.xo == 8.0f, "an ImageButton's new properties are saved");
        SceneNode* l = named(scene.root(), "L");
        GuiProps lb;
        Serializer::guiFromJson(lb, Serializer::guiToJson(l->gui));
        check(lb.autoSize == 3 && lb.truncate && lb.maxGraphemes == 5, "a TextLabel's are too");
        GuiProps plain;
        const nlohmann::json pj = Serializer::guiToJson(plain);
        check(!pj.contains("autoSize") && !pj.contains("interactable") && !pj.contains("scaleType"), "(untouched ones add nothing to the file)");
    }

    // --- AutomaticSize ------------------------------------------------------------------
    out = run(session, R"(
        local sg = Instance.new("ScreenGui") sg.Name = "Auto" sg.Parent = game:GetService("StarterGui")
        local t = Instance.new("TextLabel") t.Name = "Grows" t.Parent = sg
        t.Size = UDim2.new(0, 10, 0, 10) t.TextSize = 20
        t.Text = "A long line of text that needs room" t.AutomaticSize = Enum.AutomaticSize.XY
        local s = Instance.new("TextLabel") s.Name = "Stays" s.Parent = sg
        s.Size = UDim2.new(0, 10, 0, 10) s.Text = t.Text s.TextSize = 20
        local w = Instance.new("TextLabel") w.Name = "Tall" w.Parent = sg
        w.Size = UDim2.new(0, 120, 0, 10) w.TextSize = 20 w.TextWrapped = true
        w.Text = "Wrapped text grows downwards, keeping its width the same" w.AutomaticSize = Enum.AutomaticSize.Y
        local f = Instance.new("Frame") f.Name = "List" f.Parent = sg
        f.Size = UDim2.new(0, 200, 0, 0) f.AutomaticSize = Enum.AutomaticSize.Y
        Instance.new("UIListLayout", f)
        for i = 1, 4 do
            local c = Instance.new("Frame") c.Size = UDim2.new(1, 0, 0, 30) c.Parent = f
        end
        local p = Instance.new("Frame") p.Name = "Padded" p.Parent = sg
        p.Size = UDim2.new(0, 0, 0, 0) p.AutomaticSize = Enum.AutomaticSize.XY
        local pad = Instance.new("UIPadding", p) pad.PaddingLeft = UDim.new(0, 10) pad.PaddingBottom = UDim.new(0, 5)
        local c = Instance.new("Frame") c.Size = UDim2.new(0, 50, 0, 40) c.Position = UDim2.new(0, 0, 0, 0) c.Parent = p
    )");
    check(out.find("ERROR") == std::string::npos, "built the AutomaticSize UI (" + out + ")");
    const ImVec2 grows = sizeOf(scene, "Grows"), stays = sizeOf(scene, "Stays"), tall = sizeOf(scene, "Tall");
    const ImVec2 list = sizeOf(scene, "List"), padded = sizeOf(scene, "Padded");
    check(grows.x > 200 && grows.y >= 18, "AutomaticSize XY: a label grows to fit its text (" + std::to_string((int)grows.x) + " x " + std::to_string((int)grows.y) + ")");
    check(stays.x == 10 && stays.y == 10, "without it, it stays its Size");
    check(tall.x == 120 && tall.y > 40, "AutomaticSize Y with TextWrapped: same width, taller (" + std::to_string((int)tall.y) + ")");
    check(list.x == 200 && list.y >= 119 && list.y <= 121, "a Frame with a UIListLayout grows to fit what's in it (" + std::to_string((int)list.y) + ")");
    check(padded.x >= 59 && padded.x <= 61 && padded.y >= 44 && padded.y <= 46, "UIPadding counts too (" + std::to_string((int)padded.x) + " x " + std::to_string((int)padded.y) + ")");

    // --- TextTruncate and MaxVisibleGraphemes (drawn) ------------------------------------
    run(session, R"(
        local sg = Instance.new("ScreenGui") sg.Name = "Cut" sg.Parent = game:GetService("StarterGui")
        local t = Instance.new("TextLabel") t.Name = "Cut" t.Parent = sg
        t.Size = UDim2.new(0, 100, 0, 30) t.Position = UDim2.new(0, 0, 0, 0)
        t.BackgroundTransparency = 1 t.TextXAlignment = Enum.TextXAlignment.Left
        t.Text = "This sentence is much too long for a little label"
    )");
    only(scene, "Cut");
    const Drawn spills = draw(scene);
    run(session, R"(game:GetService("StarterGui").Cut.Cut.TextTruncate = Enum.TextTruncate.AtEnd)");
    const Drawn cut = draw(scene);
    check(spills.right > 150, "without TextTruncate, long text runs out of its box (to x " + std::to_string((int)spills.right) + ")");
    check(cut.right <= 100.5f && cut.verts > 0, "with TextTruncate AtEnd it stops inside it, ending in ... (to x " + std::to_string((int)cut.right) + ")");
    run(session, R"(local t = game:GetService("StarterGui").Cut.Cut t.TextTruncate = Enum.TextTruncate.None t.Text = "Typewriter" t.MaxVisibleGraphemes = -1)");
    const Drawn all = draw(scene);
    run(session, R"(game:GetService("StarterGui").Cut.Cut.MaxVisibleGraphemes = 4)");
    const Drawn four = draw(scene);
    run(session, R"(game:GetService("StarterGui").Cut.Cut.MaxVisibleGraphemes = 0)");
    const Drawn none = draw(scene);
    check(four.verts > 0 && four.verts < all.verts && four.right < all.right, "MaxVisibleGraphemes 4 shows only the first letters");
    check(none.verts == 0, "MaxVisibleGraphemes 0 shows none");

    // --- Interactable -------------------------------------------------------------------
    run(session, R"(
        local sg = Instance.new("ScreenGui") sg.Name = "Btn" sg.Parent = game:GetService("StarterGui")
        local b = Instance.new("TextButton") b.Name = "Press" b.Parent = sg
        b.Size = UDim2.new(0, 100, 0, 50) b.Position = UDim2.new(0, 0, 0, 0)
    )");
    only(scene, "Btn");
    auto click = [&]() {
        GameGui::Input in;
        std::vector<GameGui::Event> ev;
        const bool caught = GameGui::handle(scene, kMin, kMax, ImVec2(50, 25), true, true, false, false, in, ev);
        GameGui::handle(scene, kMin, kMax, ImVec2(50, 25), true, false, true, false, in, ev);
        int clicks = 0;
        for (auto& e : ev) if (e.kind == GameGui::EventKind::Click) ++clicks;
        return std::make_pair(caught, clicks);
    };
    auto on = click();
    check(on.first && on.second == 1, "a normal button is clicked");
    run(session, R"(game:GetService("StarterGui").Btn.Press.Interactable = false)");
    auto off = click();
    check(off.first && off.second == 0, "Interactable = false: no click, and the click still doesn't go through to the world");

    ImGui::EndFrame();
    ImGui::DestroyContext();
    std::cout << (failures ? "\nSOME CHECKS FAILED\n" : "\nall good\n");
    return failures ? 1 : 0;
}
