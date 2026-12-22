// Studio's Path Traced picture (Window > Path Traced picture...): what the 3D view sees,
// lit the way real light works (renderer/PathTracer.h), for key art, thumbnails and
// trailers. It gets cleaner every frame; move the camera or change the world and it
// starts again. Save it as a PNG when it looks right.
#include "Editor.h"
#include "panels/ViewportPanel.h"
#include "../core/Log.h"
#include "../core/Paths.h"
#include "../renderer/Camera.h"
#include "../renderer/GL.h"
#include "../renderer/PathTracer.h"
#include "../scene/Scene.h"

#include <stb_image_write.h>   // (its code is in renderer/Textures.cpp)
#include <imgui.h>
#include <chrono>
#include <ctime>
#include <filesystem>

void Editor::renderPathTracer() {
    if (!m_showPathTracer) {
        if (m_pathTracer) {   // closed: let the memory go
            m_pathTracer.reset();
            if (m_pathTex) { glDeleteTextures(1, &m_pathTex); m_pathTex = 0; }
        }
        return;
    }
    ImGui::SetNextWindowSize(ImVec2(720, 560), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Path Traced picture", &m_showPathTracer)) { ImGui::End(); return; }

    // The scene changed (an edit, undo, redo): copy it again.
    const size_t key = m_committed.size() * 1000003u + m_undo.size() * 31u + m_redo.size();
    bool rebuild = !m_pathTracer || key != m_pathSceneKey;
    ImGui::TextWrapped("A picture of what the 3D view sees, with light that really bounces: soft shadows, glass, shiny "
                       "metal, glowing Neon and lamps. It gets cleaner the longer you wait. For key art and trailers, not "
                       "for playing.");
    static const char* sizes[] = {"Small (480 wide)", "Medium (960 wide)", "Large (1920 wide)"};
    ImGui::SetNextItemWidth(170);
    ImGui::Combo("Size", &m_pathSize, sizes, 3);   // (a new size starts the picture again: setCamera)
    ImGui::SameLine();
    ImGui::SetNextItemWidth(120);
    int bounces = m_pathTracer ? m_pathTracer->maxBounces : 5;
    const bool bouncesChanged = ImGui::SliderInt("Bounces", &bounces, 1, 12);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(120);
    ImGui::SliderInt("Stop at", &m_pathTarget, 16, 4096, "%d samples", ImGuiSliderFlags_Logarithmic);

    if (rebuild) {
        if (!m_pathTracer) m_pathTracer = std::make_shared<PathTracer>();
        m_pathTracer->build(*m_scene);
        m_pathSceneKey = key;
        m_pathSaved.clear();
    }
    PathTracer& pt = *m_pathTracer;
    if (bouncesChanged) { pt.maxBounces = bounces; pt.restart(); }

    // Follow the 3D view's camera, at the chosen size and the view's shape.
    const Camera& cam = m_viewport->camera();
    static const int widths[] = {480, 960, 1920};
    const int w = widths[std::clamp(m_pathSize, 0, 2)];
    const int h = std::max(1, (int)std::lround((float)w * (float)cam.height() / (float)std::max(1, cam.width())));
    pt.setCamera(cam.view(), cam.projection(), w, h);

    // A little time each frame (Studio stays usable), until it's clean enough.
    bool changed = rebuild || bouncesChanged || pt.samples() == 0;
    if (!m_pathPaused && pt.samples() < m_pathTarget) changed = pt.work(24.0f) || changed;

    if (ImGui::Button(m_pathPaused ? "Go on" : "Pause")) m_pathPaused = !m_pathPaused;
    ImGui::SameLine();
    if (ImGui::Button("Start again")) { pt.build(*m_scene); m_pathSaved.clear(); }
    ImGui::SameLine();
    if (ImGui::Button("Save picture...")) {
        std::error_code ec;
        const std::filesystem::path folder = Paths::gamesFolder() / "Renders";
        std::filesystem::create_directories(folder, ec);
        char stamp[32];
        const std::time_t now = std::time(nullptr);
        std::strftime(stamp, sizeof stamp, "%Y-%m-%d %H-%M-%S", std::localtime(&now));
        const std::string path = (folder / (std::string("Render ") + stamp + ".png")).string();
        const auto& px = pt.image();
        if (stbi_write_png(path.c_str(), pt.width(), pt.height(), 4, px.data(), pt.width() * 4)) {
            m_pathSaved = path;
            Log::info("Saved the path-traced picture: " + path);
        } else {
            m_pathSaved = "Couldn't save it (is the games folder writable?)";
        }
    }
    ImGui::SameLine();
    ImGui::TextDisabled("%d samples  -  %dx%d  -  %zu parts, %zu triangles%s", pt.samples(), pt.width(), pt.height(), pt.parts(),
                        pt.triangles(), pt.samples() >= m_pathTarget ? "  -  done" : "");
    if (!m_pathSaved.empty()) ImGui::TextWrapped("%s", m_pathSaved.c_str());

    // Show it, fitted to the window.
    const auto& px = pt.image();
    const bool fresh = !m_pathTex;
    if (!m_pathTex) {
        glGenTextures(1, &m_pathTex);
        glBindTexture(GL_TEXTURE_2D, m_pathTex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    if (changed || fresh) {   // (only when the picture moved on: a big one is several megabytes)
        glBindTexture(GL_TEXTURE_2D, m_pathTex);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, pt.width(), pt.height(), 0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    const ImVec2 room = ImGui::GetContentRegionAvail();
    const float scale = std::min(room.x / (float)pt.width(), std::max(60.0f, room.y) / (float)pt.height());
    ImGui::Image((ImTextureID)(intptr_t)m_pathTex, ImVec2(pt.width() * scale, pt.height() * scale));
    ImGui::End();
}
