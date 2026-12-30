// Face animation (scene/Animation.h kFaceChannels): keyframes can key a character's eyes,
// mouth, where the eyes look and the brows; they save, play on the Head and go away when
// the animation stops. And blinking can be turned off: Workspace.AutoBlink for the whole
// game, Humanoid.AutoBlink for one character.
//
//   FaceAnimationTests <game file>
#include "core/Log.h"
#include "game/GameSession.h"
#include "renderer/Mesh.h"
#include "renderer/MeshLibrary.h"
#include "scene/Animation.h"
#include "scene/Scene.h"
#include "scene/SceneNode.h"
#include "scene/Serializer.h"

#include <imgui.h>

#include <cmath>
#include <iostream>
#include <memory>
#include <string>

namespace {
int failures = 0;
void check(bool ok, const std::string& what, const std::string& got = "") {
    std::cout << (ok ? "ok    " : "FAIL  ") << what;
    if (!ok && !got.empty()) std::cout << "   (got: " << got << ")";
    std::cout << "\n";
    if (!ok) ++failures;
}
bool near(float a, float b) { return std::fabs(a - b) < 1e-3f; }

std::string run(GameSession& session, const std::string& code) {
    std::vector<Log::Entry> lines;
    Log::setCapture(&lines);
    std::string err;
    const bool ok = session.scripts().runCommand(code, err);
    Log::setCapture(nullptr);
    std::string out = ok ? "" : "ERROR " + err;
    for (const Log::Entry& e : lines) {
        if (e.level == Log::Level::Error) out += "ERROR " + e.text;
        else if (e.text.rfind("> ", 0) != 0) out += (out.empty() ? "" : "\n") + e.text;
    }
    return out;
}
} // namespace

int main(int argc, char** argv) {
    if (argc < 2) { std::cerr << "usage: FaceAnimationTests <game file>\n"; return 2; }
    Mesh::headless = true;

    // --- keys, saving and in-betweens ---
    Anim::Clip clip;
    clip.addKey(0.0f).face["EyesClosed"] = 0.0f;
    clip.addKey(1.0f).face["EyesClosed"] = 1.0f;
    clip.addKey(1.0f).face["LookX"] = -0.5f;
    clip.addKey(2.0f).face["MouthOpen"] = 0.8f;
    const Anim::Clip back = Anim::parse(Anim::dump(clip));
    check(back.keys.size() == 3 && back.keys[1].face.size() == 2 && near(back.keys[1].face.at("LookX"), -0.5f),
          "face keys save and load");
    check(!back.keys[0].empty() && back.keys[0].poses.empty(), "a keyframe with only a face key is kept");
    const Anim::Clip odd = Anim::parse(R"({"keys":[{"t":0,"poses":{},"face":{"EyesClosed":5,"Nose":1,"Brows":-3}}]})");
    check(odd.keys.size() == 1 && near(odd.keys[0].face.at("EyesClosed"), 1.0f) && near(odd.keys[0].face.at("Brows"), -1.0f) &&
          !odd.keys[0].face.count("Nose"), "values are kept in range, and unknown names are left out");
    Anim::FaceSample f;
    Anim::sampleFace(clip, 0.5f, f);
    check(f.has[0] && near(f.v[0], 0.5f), "halfway between keys the eyes are half shut");
    check(f.has[1] && near(f.v[1], 0.8f), "before its first key a channel holds that key");
    check(!f.has[4], "a channel the clip never keys isn't touched");
    Anim::sampleFace(clip, 5.0f, f);
    check(near(f.v[0], 1.0f) && near(f.v[2], -0.5f), "after the last key it holds");
    check(Anim::faceIndex("MouthOpen") == 1 && Anim::faceIndex("Smile") == -1, "channel names");

    // --- playing on a character ---
    {
        Scene scene;
        auto rig = std::make_unique<SceneNode>("Dummy", NodeKind::Model);
        SceneNode* model = scene.insert(std::move(rig));
        SceneNode* torso = scene.addNode("Torso", PrimitiveType::Cube, MeshLibrary::get(PrimitiveType::Cube));
        SceneNode* head = scene.addNode("Head", PrimitiveType::Cube, MeshLibrary::get(PrimitiveType::Cube));
        scene.insert(scene.detach(torso), model);
        scene.insert(scene.detach(head), model);
        auto anim = std::make_unique<SceneNode>("Talk", NodeKind::Animation);
        anim->source = Anim::dump(clip);
        SceneNode* a = scene.insert(std::move(anim), model);
        Anim::Animator animator;
        const int track = animator.load(model->id, *a);
        check(track != 0, "the animation loads on the dummy");
        animator.play(track, 0.0f, 1.0f, 1.0f);
        for (int i = 0; i < 30; ++i) animator.update(1.0f / 60.0f, scene);   // half a second
        check(head->animFaceOn, "playing it shows a face on the Head");
        check(head->animFace[0] > 0.4f && head->animFace[0] < 0.6f, "with the eyes half shut at 0.5 s", std::to_string(head->animFace[0]));
        check(near(head->animFace[1], 0.8f), "and the mouth open");
        animator.stopRig(model->id, true, scene);
        check(!head->animFaceOn && near(head->animFace[0], 0.0f), "stopping it gives the face back");
        Anim::FaceSample one;
        Anim::sampleFace(clip, 1.0f, one);
        Anim::showFace(model, &one);
        check(head->animFaceOn && near(head->animFace[2], -0.5f), "the editor shows the face at the playhead");
        Anim::showFace(model, nullptr);
        check(!head->animFaceOn, "and closing it puts it back");
    }

    // --- turning blinking off ---
    {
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
        for (int i = 0; i < 5; ++i) session.update(1.0f / 60.0f, 0.0f, false);
        std::string got = run(session, "print(workspace.AutoBlink) workspace.AutoBlink = false print(workspace.AutoBlink)");
        check(got == "true\nfalse", "Workspace.AutoBlink is on to start with, and a script turns it off", got);
        check(!scene.world().autoBlink, "for the whole game");
        got = run(session,
            "local hum for _, d in ipairs(workspace:GetDescendants()) do if d:IsA('Humanoid') then hum = d break end end "
            "print(hum.AutoBlink) hum.AutoBlink = false print(hum.AutoBlink, hum.Parent:GetAttribute('AutoBlink'))");
        check(got == "true\nfalse false", "Humanoid.AutoBlink turns it off for one character", got);
        session.stop();
        ImGui::DestroyContext();

        Scene saved;
        saved.world().autoBlink = false;
        Scene loaded;
        check(Serializer::loadScene(loaded, Serializer::saveScene(saved), &err) && !loaded.world().autoBlink,
              "the game remembers blinking is off");
    }

    std::cout << (failures ? "FAILED: " + std::to_string(failures) : std::string("all passed")) << "\n";
    return failures ? 1 : 0;
}
