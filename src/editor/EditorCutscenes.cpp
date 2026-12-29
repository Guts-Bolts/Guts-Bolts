// Tools > Cutscene Maker: make a camera fly-through without writing the camera code.
// A cutscene is a Model (attribute Cutscene = true) of "shot" parts: fly the Studio camera
// to a spot, press Add Shot, and the shot remembers where the camera is and which way it
// looks. Preview flies the Studio camera through them; in the game, CutsceneService:Play
// (or "Play when the game starts") does the same with the game's camera (ScriptEngine.cpp).
#include "Editor.h"
#include "panels/ViewportPanel.h"
#include "../core/Log.h"
#include "../core/Paths.h"
#include "../renderer/MeshLibrary.h"
#include "../renderer/PathTracer.h"
#include "../scene/FilmFrames.h"
#include "../scene/Scene.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtx/euler_angles.hpp>
#include <imgui.h>
#include <stb_image_write.h>   // (its code is in renderer/Textures.cpp)
#include <algorithm>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

namespace {
const Attribute* findAttr(const SceneNode* n, const char* name) {
    for (const Attribute& a : n->attributes) if (a.name == name) return &a;
    return nullptr;
}
double numAttr(const SceneNode* n, const char* name, double fallback) {
    const Attribute* a = findAttr(n, name);
    return a && a->type == Attribute::Number ? a->n : fallback;
}
bool boolAttr(const SceneNode* n, const char* name) {
    const Attribute* a = findAttr(n, name);
    return a && a->type == Attribute::Bool && a->b;
}
void setNum(SceneNode* n, const char* name, double v) {
    for (Attribute& a : n->attributes) if (a.name == name) { a.type = Attribute::Number; a.n = v; return; }
    Attribute a; a.name = name; a.type = Attribute::Number; a.n = v;
    n->attributes.push_back(a);
}
void setBool(SceneNode* n, const char* name, bool v) {
    for (Attribute& a : n->attributes) if (a.name == name) { a.type = Attribute::Bool; a.b = v; return; }
    Attribute a; a.name = name; a.type = Attribute::Bool; a.b = v;
    n->attributes.push_back(a);
}
bool isCutscene(const SceneNode* n) { return n->kind == NodeKind::Model && boolAttr(n, "Cutscene"); }

// The shots in play order: Order attribute, else the number at the end of the name (the same
// rule as CutsceneService in the game).
std::vector<SceneNode*> shotsOf(SceneNode* cut) {
    std::vector<SceneNode*> shots;
    for (auto& c : cut->children) if (c->kind == NodeKind::Part) shots.push_back(c.get());
    auto num = [](const SceneNode* s) {
        size_t i = s->name.size();
        while (i > 0 && std::isdigit((unsigned char)s->name[i - 1])) --i;
        return i < s->name.size() ? std::atoi(s->name.c_str() + i) : INT_MAX;
    };
    std::stable_sort(shots.begin(), shots.end(), [&](const SceneNode* a, const SceneNode* b) {
        const Attribute* oa = findAttr(a, "Order"); const Attribute* ob = findAttr(b, "Order");
        if (oa && ob && oa->n != ob->n) return oa->n < ob->n;
        if (num(a) != num(b)) return num(a) < num(b);
        return a->name < b->name;
    });
    return shots;
}
glm::mat4 shotFrame(const SceneNode* s) {
    glm::mat4 m = s->worldMatrix();
    for (int i = 0; i < 3; ++i) m[i] = glm::vec4(glm::normalize(glm::vec3(m[i])), 0.0f);
    return m;
}
glm::vec3 curve(glm::vec3 p0, glm::vec3 p1, glm::vec3 p2, glm::vec3 p3, float t) {
    const float t2 = t * t, t3 = t2 * t;
    return 0.5f * (2.0f * p1 + (p2 - p0) * t + (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2 + (3.0f * p1 - p0 - 3.0f * p2 + p3) * t3);
}
// Where the camera is `t` seconds into the cutscene. False once it's over.
bool cameraAt(const std::vector<SceneNode*>& shots, double t, float baseFov, glm::mat4& frame, float& fov) {
    if (shots.empty()) return false;
    auto fovOf = [&](const SceneNode* s, float f) { return (float)numAttr(s, "FieldOfView", f); };
    double at = std::max(0.0, numAttr(shots[0], "Hold", 0.0));
    frame = shotFrame(shots[0]);
    fov = fovOf(shots[0], baseFov);
    if (t < at) return true;
    for (size_t i = 1; i < shots.size(); ++i) {
        const SceneNode* a = shots[i - 1]; const SceneNode* b = shots[i];
        const double len = std::max(0.0, numAttr(b, "Time", 2.0)), hold = std::max(0.0, numAttr(b, "Hold", 0.0));
        const float fa = fovOf(a, baseFov), fb = fovOf(b, fa);
        if (t < at + len) {
            float e = (float)((t - at) / len);
            e = e * e * (3.0f - 2.0f * e);
            const glm::mat4 ma = shotFrame(a), mb = shotFrame(b);
            const glm::vec3 p0 = glm::vec3((i >= 2 ? shotFrame(shots[i - 2]) : ma)[3]);
            const glm::vec3 p3 = glm::vec3((i + 1 < shots.size() ? shotFrame(shots[i + 1]) : mb)[3]);
            const glm::quat q = glm::slerp(glm::quat_cast(glm::mat3(ma)), glm::quat_cast(glm::mat3(mb)), e);
            frame = glm::mat4_cast(q);
            frame[3] = glm::vec4(curve(p0, glm::vec3(ma[3]), glm::vec3(mb[3]), p3, e), 1.0f);
            fov = fa + (fb - fa) * e;
            return true;
        }
        at += len;
        frame = shotFrame(b);
        fov = fb;
        if (t < at + hold) return true;
        at += hold;
    }
    return false;
}
// How long the whole cutscene takes (seconds): every glide and every stay.
double lengthOf(const std::vector<SceneNode*>& shots) {
    double total = 0.0;
    for (size_t i = 0; i < shots.size(); ++i) total += (i ? numAttr(shots[i], "Time", 2.0) : 0.0) + numAttr(shots[i], "Hold", 0.0);
    return total;
}
// Put a shot where the Studio camera is, looking the same way.
void placeShot(SceneNode* s, const Camera& cam) {
    const glm::vec3 eye = cam.position(), fwd = cam.forward();
    const glm::mat4 m = glm::inverse(glm::lookAt(eye, eye + fwd, std::abs(fwd.y) > 0.99f ? glm::vec3(0, 0, -1) : glm::vec3(0, 1, 0)));
    float z, y, x;
    glm::extractEulerAngleZYX(m, z, y, x);
    s->transform.position = eye;
    s->transform.rotation = glm::degrees(glm::vec3(x, y, z));
}
} // namespace

void Editor::stopCutscenePreview() {
    if (!m_cutPreview) return;
    m_cutPreview = false;
    Camera& cam = m_viewport->camera();
    cam.clearScripted();
    cam.fov = m_cutPreviewFov;
}

// Render to pictures: a few frames each time round (about 40 ms of work), until all are saved.
void Editor::stepCutsceneRender() {
    CutRender& r = m_cutRender;
    if (!r.active) return;
    SceneNode* cut = m_scene->findById(r.cutscene);
    // (Filming with the game running: the game must still be running, in Simulate.)
    if (!cut || (m_playing != r.simulate)) {
        r.active = false;
        r.note = !cut ? "Stopped: the cutscene was deleted." : r.simulate ? "Stopped: the game was stopped." : "Stopped: Play started.";
        if (r.startedPlay && m_playing) togglePlay();
        return;
    }
    const std::vector<SceneNode*> shots = shotsOf(cut);
    const double end = lengthOf(shots);
    const auto started = std::chrono::steady_clock::now();
    // The shot markers are hidden in the pictures, like in the game (the camera sits inside them).
    std::vector<std::pair<SceneNode*, float>> hidden;
    m_scene->forEach([&](SceneNode* n) {
        if (isCutscene(n)) for (SceneNode* s : shotsOf(n)) { hidden.push_back({s, s->transparency}); s->transparency = 1.0f; }
    });
    struct Unhide {
        std::vector<std::pair<SceneNode*, float>>& h;
        ~Unhide() { for (auto& [n, t] : h) n->transparency = t; }
    } unhide{hidden};
    while (r.next < r.total) {
        // (The very last frame is a hair before the end, so it's still on the last shot.)
        const double t = std::min(FilmFrames::frameTime(r.next, r.fps), std::max(0.0, end - 1e-4));
        glm::mat4 frame = shotFrame(shots.back());
        float fov = (float)numAttr(shots.back(), "FieldOfView", r.fov);
        cameraAt(shots, t, r.fov, frame, fov);
        Camera cam = m_viewport->camera();
        cam.clearScripted();
        cam.useCFrame = true;
        cam.noInput = true;
        cam.cframe = frame;
        cam.fov = fov;
        const std::filesystem::path file = std::filesystem::path(r.folder) / FilmFrames::fileName(r.next);
        bool saved = false;
        if (r.pathTraced) {
            // Real light: copy the world as it is now (it moves when the game runs), then let the
            // picture get cleaner a little each time round until it has enough samples.
            if (!m_cutTracer) m_cutTracer = std::make_shared<PathTracer>();
            if (!r.frameBusy) {
                m_cutTracer->build(*m_scene);
                cam.resize(r.width, r.height);
                m_cutTracer->setCamera(cam.view(), cam.projection(), r.width, r.height);
                m_cutTracer->restart();
                r.frameBusy = true;
            }
            m_cutTracer->work(40.0f);
            if (m_cutTracer->samples() < r.samples) return;   // (more next time round)
            r.frameBusy = false;
            const auto& px = m_cutTracer->image();
            saved = stbi_write_png(file.string().c_str(), m_cutTracer->width(), m_cutTracer->height(), 4, px.data(),
                                   m_cutTracer->width() * 4) != 0;
        } else {
            const std::string png = m_viewport->snapshotPngFrom(cam, r.width, r.height);
            std::ofstream out(file, std::ios::binary | std::ios::trunc);
            out.write(png.data(), (std::streamsize)png.size());
            out.close();
            saved = !png.empty() && out.good();
        }
        if (!saved) {
            r.active = false;
            r.note = "Couldn't save " + file.string() + " (is the disk full, or the folder read-only?)";
            Log::warn("Cutscene render: " + r.note);
            return;
        }
        ++r.next;
        // With the game running (or real light), one picture per time round.
        if (r.simulate || r.pathTraced || std::chrono::steady_clock::now() - started > std::chrono::milliseconds(40)) {
            if (r.next < r.total) return;
            break;
        }
    }
    // All saved.
    r.active = false;
    const std::string cutName = cut->name;
    if (r.startedPlay && m_playing) togglePlay();   // (back to editing, everything as it was; `cut` may be a new copy now)
    r.note = "Saved " + std::to_string(r.total) + " pictures in " + r.folder;
    Log::info("Cutscene render: " + r.note);
    if (r.video && m_ffmpeg == 1) {
        r.videoPath = (std::filesystem::path(r.folder) / (FilmFrames::safeName(cutName) + ".mp4")).string();
        const std::string cmd = FilmFrames::videoCommand(r.folder, r.fps, r.videoPath);
        if (cmd.empty()) {
            r.note += ". (No video: the folder's name has characters a command can't take.)";
        } else {
            auto state = std::make_shared<std::atomic<int>>(0);
            r.videoState = state;
            std::thread([cmd, state] { state->store(std::system(cmd.c_str()) == 0 ? 1 : 2); }).detach();
        }
    }
}

void Editor::renderCutscenes() {
    // Tests: GB_TEST_RENDER_CUTSCENE=1 opens this and presses Render once (the first cutscene);
    // =sim does it with "Run the game while filming" ticked.
    static bool testRender = std::getenv("GB_TEST_RENDER_CUTSCENE") != nullptr;
    if (testRender) {
        m_showCutscenes = true;
        const std::string how = std::getenv("GB_TEST_RENDER_CUTSCENE");
        if (how.find("sim") != std::string::npos) m_cutWantSim = true;
        if (how.find("traced") != std::string::npos) { m_cutWantTraced = true; m_cutSamples = 16; m_cutSizePick = 0; }
    }
    stepCutsceneRender();
    SceneNode* cut = m_cutsceneId ? m_scene->findById(m_cutsceneId) : nullptr;
    if (cut && !isCutscene(cut)) cut = nullptr;
    // The preview runs even while the window is tucked away, until it ends or play starts.
    if (m_cutPreview) {
        Camera& cam = m_viewport->camera();
        glm::mat4 frame; float fov = m_cutPreviewFov;
        if (!cut || m_playing || !m_showCutscenes ||
            !cameraAt(shotsOf(cut), ImGui::GetTime() - m_cutPreviewStart, m_cutPreviewFov, frame, fov)) {
            stopCutscenePreview();
        } else {
            cam.useCFrame = true;
            cam.noInput = true;
            cam.cframe = frame;
            cam.fov = fov;
        }
    }
    if (!m_showCutscenes) return;
    ImGui::SetNextWindowSize(ImVec2(470, 480), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Cutscene Maker", &m_showCutscenes)) { ImGui::End(); return; }
    ImGui::TextWrapped("Fly the camera to a spot and press Add Shot. In the game, the camera glides from shot to shot in order.");
    ImGui::Spacing();

    std::vector<SceneNode*> cuts;
    m_scene->forEach([&](SceneNode* n) { if (isCutscene(n)) cuts.push_back(n); });
    if (!cut && !cuts.empty()) { cut = cuts.front(); m_cutsceneId = cut->id; }
    ImGui::SetNextItemWidth(220);
    if (ImGui::BeginCombo("##cut", cut ? cut->name.c_str() : "(no cutscenes yet)")) {
        for (SceneNode* c : cuts) {
            ImGui::PushID((int)c->id);
            if (ImGui::Selectable(c->name.c_str(), c == cut)) { stopCutscenePreview(); cut = c; m_cutsceneId = c->id; }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(m_playing);
    if (ImGui::Button("New cutscene")) {
        std::string name = "Cutscene";
        for (int i = 2; m_scene->root()->findChild(name); ++i) name = "Cutscene" + std::to_string(i);
        cut = m_scene->insert(std::make_unique<SceneNode>(name, NodeKind::Model), nullptr);
        setBool(cut, "Cutscene", true);
        m_cutsceneId = cut->id;
        m_scene->select(cut);
        m_dirty = true;
    }
    ImGui::EndDisabled();

    if (!cut) {
        ImGui::TextDisabled("Make one with New cutscene.");
        ImGui::End();
        return;
    }
    bool onStart = boolAttr(cut, "PlayOnStart");
    if (ImGui::Checkbox("Play when the game starts", &onStart)) { setBool(cut, "PlayOnStart", onStart); m_dirty = true; }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Or play it from a script any time:\nCutsceneService:Play(workspace.%s)", cut->name.c_str());

    std::vector<SceneNode*> shots = shotsOf(cut);
    Camera& cam = m_viewport->camera();
    ImGui::Separator();
    ImGui::BeginDisabled(m_playing || m_cutPreview);
    if (ImGui::Button("Add shot from camera")) {
        int n = (int)shots.size() + 1;
        while (cut->findChild("Shot" + std::to_string(n))) ++n;
        SceneNode* s = m_scene->addNode("Shot" + std::to_string(n), PrimitiveType::Cube, MeshLibrary::get(PrimitiveType::Cube));
        m_scene->reparent(s, cut);
        s->transform.scale = {1.0f, 0.8f, 1.6f};
        s->color = {1.0f, 0.8f, 0.2f};
        s->material = Material::Neon;
        s->transparency = 0.5f;
        s->anchored = true;
        s->canCollide = false;
        placeShot(s, cam);
        setNum(s, "Time", shots.empty() ? 0.0 : 2.0);
        shots = shotsOf(cut);
        m_dirty = true;
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(shots.size() < 2 || m_playing);
    if (!m_cutPreview) {
        if (ImGui::Button("Preview")) {
            m_cutPreview = true;
            m_cutPreviewStart = ImGui::GetTime();
            m_cutPreviewFov = cam.fov;
        }
    } else if (ImGui::Button("Stop preview")) {
        stopCutscenePreview();
    }
    ImGui::EndDisabled();

    const double total = lengthOf(shots);
    ImGui::TextDisabled("%d shots, %.1f seconds long", (int)shots.size(), total);

    if (ImGui::BeginTable("shots", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH)) {
        ImGui::TableSetupColumn("Shot");
        ImGui::TableSetupColumn("Seconds to get here", ImGuiTableColumnFlags_WidthFixed, 90);
        ImGui::TableSetupColumn("Stay", ImGuiTableColumnFlags_WidthFixed, 70);
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, 150);
        ImGui::TableHeadersRow();
        SceneNode* remove = nullptr;
        for (size_t i = 0; i < shots.size(); ++i) {
            SceneNode* s = shots[i];
            ImGui::PushID((int)s->id);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (ImGui::Selectable(s->name.c_str(), false)) m_scene->select(s);
            ImGui::TableNextColumn();
            if (i == 0) ImGui::TextDisabled("start");
            else {
                float t = (float)numAttr(s, "Time", 2.0);
                ImGui::SetNextItemWidth(-1);
                if (ImGui::DragFloat("##t", &t, 0.05f, 0.0f, 60.0f, "%.1f s")) { setNum(s, "Time", t); m_dirty = true; }
            }
            ImGui::TableNextColumn();
            float h = (float)numAttr(s, "Hold", 0.0);
            ImGui::SetNextItemWidth(-1);
            if (ImGui::DragFloat("##h", &h, 0.05f, 0.0f, 60.0f, "%.1f s")) { setNum(s, "Hold", h); m_dirty = true; }
            ImGui::TableNextColumn();
            ImGui::BeginDisabled(m_cutPreview);
            if (ImGui::SmallButton("Look")) {   // put the Studio camera at this shot
                const glm::mat4 f = shotFrame(s);
                const glm::vec3 eye(f[3]), fwd = -glm::normalize(glm::vec3(f[2]));
                cam.clearScripted();
                cam.pitch = glm::degrees(std::asin(std::clamp(-fwd.y, -1.0f, 1.0f)));
                cam.yaw = glm::degrees(std::atan2(-fwd.z, -fwd.x));
                cam.pivot = eye + fwd * cam.distance;
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Move the camera to this shot");
            ImGui::SameLine();
            if (ImGui::SmallButton("Retake")) { placeShot(s, cam); m_dirty = true; }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Move this shot to where the camera is now");
            ImGui::SameLine();
            if (ImGui::SmallButton("X")) remove = s;
            ImGui::EndDisabled();
            ImGui::PopID();
        }
        ImGui::EndTable();
        if (remove) { m_scene->deselect(); m_scene->removeNode(remove); m_dirty = true; }
    }
    ImGui::Spacing();
    ImGui::TextDisabled("Shots are only markers: they turn invisible when the game runs.");

    // ---- Render to pictures: the camera move as a picture sequence (and a video) -------------
    ImGui::Separator();
    ImGui::TextUnformatted("Render to pictures");
    ImGui::TextWrapped("Films the cutscene from Studio's camera, one picture per frame, for videos and trailers. "
                       "Edit it in any video editor, or let Studio make an .mp4.");
    static const int fpsList[] = {24, 30, 60};
    static const char* fpsNames[] = {"24 fps (film)", "30 fps", "60 fps"};
    static const int sizeW[] = {1280, 1920, 3840}, sizeH[] = {720, 1080, 2160};
    static const char* sizeNames[] = {"720p (1280x720)", "1080p (1920x1080)", "4K (3840x2160)"};
    CutRender& r = m_cutRender;
    ImGui::BeginDisabled(r.active);
    ImGui::SetNextItemWidth(150);
    ImGui::Combo("##fps", &m_cutFpsPick, fpsNames, 3);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(170);
    ImGui::Combo("##size", &m_cutSizePick, sizeNames, 3);
    if (m_ffmpeg < 0) {   // (looked for once, the first time this shows)
#ifdef _WIN32
        m_ffmpeg = std::system("ffmpeg -version >NUL 2>&1") == 0 ? 1 : 0;
#else
        m_ffmpeg = std::system("ffmpeg -version >/dev/null 2>&1") == 0 ? 1 : 0;
#endif
    }
    ImGui::Checkbox("Run the game while filming", &m_cutWantSim);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Physics, scripts and animations play while it films, moved on by exactly one\n"
                          "frame per picture: slow scenes still come out smooth. Everything goes back\n"
                          "to how it was when it's done, like pressing Stop.");
    ImGui::Checkbox("Path traced (real light)", &m_cutWantTraced);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Every frame drawn with light that really bounces, like the Path Traced picture:\n"
                          "soft shadows, glass, glowing Neon. Much slower: a frame can take seconds.");
    if (m_cutWantTraced) {
        ImGui::SameLine();
        ImGui::SetNextItemWidth(140);
        ImGui::SliderInt("##samples", &m_cutSamples, 16, 1024, "%d samples", ImGuiSliderFlags_Logarithmic);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("More samples: cleaner pictures (less grain), slower");
    }
    if (m_ffmpeg == 1) ImGui::Checkbox("Also make an .mp4 video", &m_cutWantVideo);
    else ImGui::TextDisabled("Install ffmpeg (free) and Studio makes an .mp4 too.");
    ImGui::EndDisabled();
    const int fps = fpsList[std::clamp(m_cutFpsPick, 0, 2)];
    const int frames = FilmFrames::frameCount(total, fps);
    if (!r.active) {
        ImGui::BeginDisabled(shots.size() < 2 || m_playing);
        const bool testGo = testRender && shots.size() >= 2 && !m_playing;
        if (ImGui::Button("Render") || testGo) {
            testRender = false;
            stopCutscenePreview();
            char stamp[32];
            const std::time_t now = std::time(nullptr);
            std::strftime(stamp, sizeof stamp, "%Y-%m-%d %H-%M-%S", std::localtime(&now));
            const std::filesystem::path folder = Paths::gamesFolder() / "Renders" / (FilmFrames::safeName(cut->name) + " " + stamp);
            std::error_code ec;
            std::filesystem::create_directories(folder, ec);
            r = CutRender{};
            if (ec) {
                r.note = "Couldn't make the folder " + folder.string();
            } else {
                r.active = true;
                r.cutscene = cut->id;
                r.fps = fps;
                r.total = frames;
                r.width = sizeW[std::clamp(m_cutSizePick, 0, 2)];
                r.height = sizeH[std::clamp(m_cutSizePick, 0, 2)];
                r.fov = cam.fov;
                r.video = m_cutWantVideo;
                r.folder = folder.string();
                r.simulate = m_cutWantSim;
                r.pathTraced = m_cutWantTraced;
                r.samples = std::clamp(m_cutSamples, 1, 4096);
                if (r.simulate) {   // Simulate: the game runs with no character
                    const uint64_t keep = cut->id;
                    startPlay(2);
                    r.startedPlay = m_playing;
                    if (!m_playing) { r.active = false; r.note = "Couldn't start the game to film it."; }
                    r.cutscene = keep;
                }
            }
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::TextDisabled("%d pictures", frames);
    } else {
        float done = r.total ? (float)r.next / (float)r.total : 0.0f;
        if (r.pathTraced && r.frameBusy && m_cutTracer && r.total)   // (and how far the frame it's on has got)
            done += std::min(1.0f, (float)m_cutTracer->samples() / (float)r.samples) / (float)r.total;
        ImGui::ProgressBar(done, ImVec2(-90, 0));
        ImGui::SameLine();
        if (ImGui::Button("Stop")) {
            r.active = false;
            r.note = "Stopped after " + std::to_string(r.next) + " pictures, in " + r.folder;
            if (r.startedPlay && m_playing) togglePlay();
        }
    }
    if (!r.note.empty()) ImGui::TextWrapped("%s", r.note.c_str());
    if (r.videoState) {
        const int v = r.videoState->load();
        if (v == 0) ImGui::TextDisabled("Making the video...");
        else if (v == 1) ImGui::TextWrapped("Video: %s", r.videoPath.c_str());
        else ImGui::TextWrapped("ffmpeg couldn't make the video; the pictures are still there.");
    }
    if (!r.folder.empty() && !r.active && ImGui::SmallButton("Copy folder path")) ImGui::SetClipboardText(r.folder.c_str());
    ImGui::End();
}
