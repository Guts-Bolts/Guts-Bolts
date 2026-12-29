// The Roblox stand-in classes that used to only keep their properties now do their job
// (scripting/StandInsLive.cpp, game/GameGui.cpp, game/Adornments.cpp, scene/NavMesh.cpp).
//
//   StandInsLiveTests <a game file with a player>
#include "core/Log.h"
#include "game/GameGui.h"
#include "game/GameSession.h"
#include "renderer/Mesh.h"
#include "scene/Player.h"
#include "scene/Scene.h"
#include "scene/SceneNode.h"
#include "scene/Serializer.h"
#include "scripting/StandIns.h"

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

std::string run(GameSession& session, const std::string& code) {
    std::vector<Log::Entry> lines;
    Log::setCapture(&lines);
    std::string err;
    const bool ok = session.scripts().runCommand(code, err);
    Log::setCapture(nullptr);
    std::string out = ok ? "" : "ERROR " + err;
    for (const Log::Entry& e : lines) {
        if (e.level == Log::Level::Error) out += "ERROR " + e.text;
        else if (e.level == Log::Level::Warn) out += "WARN " + e.text + "\n";
        else if (e.text.rfind("> ", 0) != 0) out += e.text + "\n";
    }
    return out;
}

std::vector<Log::Entry> g_lines;
void play(GameSession& session, float seconds) {
    Log::setCapture(&g_lines);
    for (int i = 0; i < (int)(seconds * 60.0f); ++i) {
        ImGui::NewFrame();
        session.update(1.0f / 60.0f, 0.0f, false);
        ImGui::EndFrame();
    }
    Log::setCapture(nullptr);
}
bool has(const std::string& out, const std::string& what) { return out.find(what) != std::string::npos; }
std::string playWarnings() {
    std::string w;
    for (const Log::Entry& e : g_lines) if (e.level != Log::Level::Info) w += e.text + "\n";
    g_lines.clear();
    return w;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) { std::cerr << "usage: StandInsLiveTests <game file>\n"; return 2; }
    Mesh::headless = true;
    ImGui::CreateContext();
    ImGui::GetIO().DisplaySize = ImVec2(1280, 720);
    unsigned char* pixels = nullptr;
    int pw = 0, ph = 0;
    ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&pixels, &pw, &ph);

    Scene scene;
    GameSession session(&scene);
    std::string err;
    if (!Serializer::loadGameFile(scene, argv[1], &err)) { std::cerr << "couldn't load: " << err << "\n"; return 1; }
    session.start();
    Player* me = scene.player();
    if (!me || !me->root()) { std::cerr << "no player\n"; return 1; }
    play(session, 0.5f);
    playWarnings();

    // Every stand-in works now: none of them says it does nothing.
    int broken = 0;
    for (const StandIns::Class& c : StandIns::all()) if (!c.works) ++broken;
    check(broken == 0, "every stand-in class is marked as working");
    std::string out = run(session, R"(
        for _, n in ipairs({"Shirt", "Accessory", "SelectionBox", "UISizeConstraint", "Dialog", "KeyframeSequence"}) do
            local o = Instance.new(n) o:Destroy()
        end
        print("made")
    )");
    check(has(out, "made") && !has(out, "doesn't do anything"), "making them prints no 'does nothing' warning");

    // --- Accessory: put on a character, its Handle goes on the head and stays welded ---
    out = run(session, R"(
        local ch = game.Players.LocalPlayer.Character
        local acc = Instance.new("Accessory")
        acc.Name = "TestHat"
        local h = Instance.new("Part") h.Name = "Handle" h.Size = Vector3.new(1, 0.4, 1) h.Position = Vector3.new(50, 50, 50) h.Parent = acc
        local a = Instance.new("Attachment") a.Name = "HatAttachment" a.Parent = h
        if not ch.Head:FindFirstChild("HatAttachment") then
            local ha = Instance.new("Attachment") ha.Name = "HatAttachment" ha.Position = Vector3.new(0, 0.3, 0) ha.Parent = ch.Head
        end
        ch.Humanoid:AddAccessory(acc)
        print("weld", h:FindFirstChild("AccessoryWeld") ~= nil)
        print("dist", (h.Position - ch.Head.HatAttachment.WorldPosition).Magnitude)
    )");
    check(has(out, "weld true"), "Humanoid:AddAccessory welds the Handle on (" + out + ")");
    {
        const size_t d = out.find("dist ");
        const float dist = d == std::string::npos ? 99.0f : std::stof(out.substr(d + 5));
        check(dist < 0.05f, "the Handle sits on the head's HatAttachment");
    }
    play(session, 0.3f);
    out = run(session, R"(
        local ch = game.Players.LocalPlayer.Character
        print("follows", (ch.TestHat.Handle.Position - ch.Head.HatAttachment.WorldPosition).Magnitude < 0.2)
    )");
    check(has(out, "follows true"), "the hat stays on the head as the character moves");

    // --- Shirt: dresses the character ---
    out = run(session, R"(
        local s = Instance.new("Shirt")
        s.ShirtTemplate = "rbxassetid://4242"
        s.Parent = game.Players.LocalPlayer.Character
    )");
    play(session, 0.1f);
    check(Player::lookOf(scene, me->root()).value("shirtImage", std::string()) == "gb:4242", "a Shirt in a character dresses it");

    // --- KeyframeSequence: registered and played on the character ---
    out = run(session, R"(
        local seq = Instance.new("KeyframeSequence")
        seq.Loop = true
        for i, t in ipairs({0, 0.5, 1}) do
            local k = Instance.new("Keyframe") k.Time = t k.Parent = seq
            local root = Instance.new("Pose") root.Name = "HumanoidRootPart" root.Parent = k
            local torso = Instance.new("Pose") torso.Name = "Torso" torso.Parent = root
            local arm = Instance.new("Pose") arm.Name = "Right Arm"
            arm.CFrame = CFrame.Angles(0, 0, (i == 2) and 1.5 or 0)
            arm.Parent = torso
        end
        local id = game:GetService("KeyframeSequenceProvider"):RegisterKeyframeSequence(seq)
        local anim = Instance.new("Animation")
        anim.AnimationId = id
        print("id", anim.AnimationId == id, "length", anim.Length)
        _G.kfsTrack = game.Players.LocalPlayer.Character.Humanoid:LoadAnimation(anim)
        _G.kfsTrack:Play()
    )");
    check(has(out, "id true") && has(out, "length 1"), "RegisterKeyframeSequence gives an id an Animation plays (" + out + ")");
    {
        SceneNode* arm = me->root()->findChild("Right Arm");
        const glm::vec3 before = arm ? arm->transform.rotation : glm::vec3(0.0f);
        play(session, 0.5f);
        const glm::vec3 after = arm ? arm->transform.rotation : glm::vec3(0.0f);
        check(arm && glm::length(after - before) > 10.0f, "the KeyframeSequence turns the arm");
        run(session, "_G.kfsTrack:Stop()");
    }

    // --- Dialog: a Talk prompt on the NPC part, and choices that fire DialogChoiceSelected ---
    out = run(session, R"(
        local npc = Instance.new("Part") npc.Name = "Shopkeeper" npc.Anchored = true npc.Position = Vector3.new(0, 3, 6) npc.Parent = workspace
        local d = Instance.new("Dialog") d.InitialPrompt = "Hello there!" d.Parent = npc
        local c = Instance.new("DialogChoice") c.UserDialog = "Hi!" c.ResponseDialog = "Nice to meet you." c.Parent = d
        _G.dialogPicked = nil
        d.DialogChoiceSelected:Connect(function(player, choice) _G.dialogPicked = choice.UserDialog end)
    )");
    play(session, 0.1f);
    out = run(session, R"(
        local pp = workspace.Shopkeeper:FindFirstChild("DialogPrompt")
        print("prompt", pp ~= nil and pp.ActionText)
    )");
    check(has(out, "prompt Talk"), "a Dialog puts a Talk prompt on its part (" + out + ")");

    // --- TextChatCommand ---
    out = run(session, R"(
        local cmd = Instance.new("TextChatCommand")
        cmd.PrimaryAlias = "/heal"
        cmd.Parent = game:GetService("TextChatService")
        _G.healed = nil
        cmd.Triggered:Connect(function(source, text) _G.healed = text end)
    )");
    check(session.scripts().isChatCommand("/heal me"), "a TextChatCommand's alias is a chat command");
    check(!session.scripts().isChatCommand("/dance"), "other lines aren't");
    session.scripts().fireChatted(session.scripts().playerName(), "/heal me");
    play(session, 0.05f);
    out = run(session, "print('healed', _G.healed)");
    check(has(out, "healed /heal me"), "saying it fires Triggered (" + out + ")");

    // --- sensors and moving joints ---
    out = run(session, R"(
        local p = Instance.new("Part") p.Name = "SensorPart" p.Anchored = true p.Position = Vector3.new(0, 1.6, 0) p.Parent = workspace
        Instance.new("ControllerPartSensor", p).SearchDistance = 10
        Instance.new("AtmosphereSensor", p)
        local base = Instance.new("Part") base.Name = "MotorBase" base.Anchored = true base.Position = Vector3.new(10, 5, 0) base.Parent = workspace
        local arm = Instance.new("Part") arm.Name = "MotorArm" arm.Anchored = true arm.Position = Vector3.new(12, 5, 0) arm.Parent = workspace
        local m = Instance.new("VelocityMotor") m.Part0 = base m.Part1 = arm m.MaxVelocity = 0.1 m.DesiredAngle = math.pi / 2 m.Parent = base
    )");
    play(session, 1.0f);
    out = run(session, R"(
        local p = workspace.SensorPart
        local s = p.ControllerPartSensor
        print("sensed", s.SensedPart ~= nil)
        print("air", p.AtmosphereSensor.AirDensity > 0)
        print("motor", math.abs(workspace.MotorBase.VelocityMotor.CurrentAngle - math.pi / 2) < 0.01,
              (workspace.MotorArm.Position - Vector3.new(10, 7, 0)).Magnitude < 0.1)
    )");
    check(has(out, "sensed true"), "ControllerPartSensor finds the floor under its part (" + out + ")");
    check(has(out, "air true"), "AtmosphereSensor reads the air");
    check(has(out, "motor true true"), "VelocityMotor turns its part to DesiredAngle");

    // --- InputAction ---
    out = run(session, R"(
        local ctx = Instance.new("InputContext") ctx.Parent = workspace
        local a = Instance.new("InputAction") a.Name = "Jumpy" a.Parent = ctx
        local b = Instance.new("InputBinding") b.KeyCode = Enum.KeyCode.F b.Parent = a
        _G.actionPressed = 0
        a.Pressed:Connect(function() _G.actionPressed += 1 end)
        a:Fire(true)
    )");
    play(session, 0.05f);
    out += run(session, "print('action', workspace.InputContext.Jumpy:GetState(), _G.actionPressed)");
    check(has(out, "action true 1"), "InputAction:Fire sets its state and fires Pressed (" + out + ")");

    // --- LocalizationTable ---
    out = run(session, R"(
        local t = Instance.new("LocalizationTable")
        t:SetEntries({ { Key = "Greeting", Source = "Hello {name}", Context = "", Values = { es = "Hola {name}" } } })
        t.Parent = game:GetService("LocalizationService")
        local tr = t:GetTranslator("es-es")
        print("es", tr:FormatByKey("Greeting", { name = "Ana" }))
        print("en", t:GetTranslator("en-us"):FormatByKey("Greeting", { name = "Ana" }))
    )");
    check(has(out, "es Hola Ana") && has(out, "en Hello Ana"), "LocalizationTable translates (" + out + ")");

    // --- Path2D and WireframeHandleAdornment keep their shapes for the screen ---
    out = run(session, R"(
        local gui = Instance.new("ScreenGui") gui.Parent = game.Players.LocalPlayer.PlayerGui
        local f = Instance.new("Frame") f.Size = UDim2.new(0, 200, 0, 100) f.Parent = gui
        local path = Instance.new("Path2D") path.Parent = f
        path:SetControlPoints({ Path2DControlPoint.new(UDim2.new(0, 0, 0, 0)), Path2DControlPoint.new(UDim2.new(1, 0, 1, 0)) })
        print("points", #path:GetControlPoints(), path:GetPositionOnCurve(0.5).X.Scale)
        local w = Instance.new("WireframeHandleAdornment") w.Adornee = workspace.SensorPart w.Parent = workspace
        w:AddLine(Vector3.new(0, 0, 0), Vector3.new(0, 5, 0))
        print("attrs", next(path:GetAttributes()) == nil)
    )");
    check(has(out, "points 2 0.5"), "Path2D keeps its points (" + out + ")");
    check(has(out, "attrs true"), "the engine's own notes don't show in GetAttributes");

    // --- game UI: UISizeConstraint, UIPageLayout, UITableLayout, UIFlexItem ---
    out = run(session, R"(
        local gui = Instance.new("ScreenGui") gui.Name = "LayoutTest" gui.Parent = game.Players.LocalPlayer.PlayerGui
        local big = Instance.new("Frame") big.Name = "Big" big.Size = UDim2.new(1, 0, 1, 0) big.Parent = gui
        local c = Instance.new("UISizeConstraint") c.MaxSize = Vector2.new(300, 200) c.Parent = big
        local pages = Instance.new("Frame") pages.Name = "Pages" pages.Size = UDim2.new(0, 400, 0, 300) pages.Position = UDim2.new(0, 500, 0, 0) pages.Parent = gui
        local pl = Instance.new("UIPageLayout") pl.Animated = false pl.Parent = pages
        for i = 1, 3 do local p = Instance.new("Frame") p.Name = "Page" .. i p.LayoutOrder = i p.Size = UDim2.new(1, 0, 1, 0) p.Parent = pages end
        local tbl = Instance.new("Frame") tbl.Name = "Table" tbl.Size = UDim2.new(0, 300, 0, 200) tbl.Position = UDim2.new(0, 0, 0, 400) tbl.Parent = gui
        Instance.new("UITableLayout", tbl)
        for r = 1, 2 do
            local row = Instance.new("Frame") row.Name = "Row" .. r row.LayoutOrder = r row.Parent = tbl
            for k = 1, 3 do local cell = Instance.new("TextLabel") cell.Name = "C" .. k cell.LayoutOrder = k cell.Size = UDim2.new(0, 40 + k * 10, 0, 20) cell.Parent = row end
        end
        local list = Instance.new("Frame") list.Name = "List" list.Size = UDim2.new(0, 300, 0, 50) list.Position = UDim2.new(0, 0, 0, 650) list.Parent = gui
        local ll = Instance.new("UIListLayout") ll.FillDirection = Enum.FillDirection.Horizontal ll.Parent = list
        local a = Instance.new("Frame") a.Name = "A" a.Size = UDim2.new(0, 50, 1, 0) a.Parent = list
        local b = Instance.new("Frame") b.Name = "B" b.Size = UDim2.new(0, 50, 1, 0) b.Parent = list
        Instance.new("UIFlexItem", b).FlexMode = Enum.UIFlexMode.Fill
    )");
    play(session, 0.1f);
    out = run(session, R"(
        local gui = game.Players.LocalPlayer.PlayerGui.LayoutTest
        print("size", gui.Big.AbsoluteSize.X, gui.Big.AbsoluteSize.Y)
        print("page1", gui.Pages.Page1.AbsolutePosition.X - gui.Pages.AbsolutePosition.X)
        gui.Pages.UIPageLayout:Next()
        print("current", gui.Pages.UIPageLayout.CurrentPage.Name)
        print("cell", gui.Table.Row2.C3.AbsolutePosition.X - gui.Table.AbsolutePosition.X, gui.Table.Row2.AbsolutePosition.Y - gui.Table.AbsolutePosition.Y)
        print("flex", gui.List.B.AbsoluteSize.X)
    )");
    check(has(out, "size 300 200"), "UISizeConstraint keeps a frame within MaxSize (" + out + ")");
    check(has(out, "page1 0"), "UIPageLayout shows the first page in place");
    check(has(out, "current Page2"), "UIPageLayout:Next() goes to the next page");
    check(has(out, "cell 110 20"), "UITableLayout puts cells in columns and rows");
    check(has(out, "flex 250"), "UIFlexItem Fill grows into the space left");
    play(session, 0.1f);
    out = run(session, R"(
        local gui = game.Players.LocalPlayer.PlayerGui.LayoutTest
        print("page2", gui.Pages.Page2.AbsolutePosition.X - gui.Pages.AbsolutePosition.X)
    )");
    check(has(out, "page2 0"), "after Next() the second page slides into place (" + out + ")");

    // Nothing above made the stand-in code fail.
    const std::string warnings = playWarnings();
    check(warnings.find("StandInsLive") == std::string::npos && warnings.find(": attempt") == std::string::npos,
          "no errors from the stand-ins while playing (" + warnings + ")");

    std::cout << (failures ? "FAILED\n" : "all passed\n");
    return failures ? 1 : 0;
}
