// The Viewport in Modeling mode with a SCULPT brush picked: drag over the mesh part to
// push it out, smooth it, puff it up, pinch it, flatten it or pull it along (like
// Blender's Sculpt Mode). A ring on the surface shows where the brush is. The sums are in
// scene/MeshSculpt.h; one stroke (mouse down to up) is one undo step.
#include "ViewportPanel.h"
#include "../EditorState.h"
#include "../../scene/Scene.h"
#include "../../scene/SceneNode.h"
#include "../../scene/EditMesh.h"
#include "../../scene/MeshSculpt.h"

#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

bool ViewportPanel::meshSculptView(SceneNode& node, const glm::mat4& view, const glm::mat4& proj,
                                   const glm::vec2& imgMin, const glm::vec2& imgSize) {
    ModelingState& ms = m_state->modeling;
    const auto brush = (Sculpt::Brush)std::clamp(ms.sculptBrush, 0, Sculpt::kBrushCount - 1);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImGuiIO& io = ImGui::GetIO();

    // What to do, at the top.
    char hint[220];
    std::snprintf(hint, sizeof(hint), "Sculpt: %s  -  drag over the mesh   (Ctrl: the other way, size and strength on the MESH tab, Esc to stop)",
                  Sculpt::kBrushNames[(int)brush]);
    const ImVec2 ts = ImGui::CalcTextSize(hint);
    const ImVec2 hp(imgMin.x + (imgSize.x - ts.x) * 0.5f, imgMin.y + 46);
    dl->AddRectFilled(ImVec2(hp.x - 10, hp.y - 6), ImVec2(hp.x + ts.x + 10, hp.y + ts.y + 6), IM_COL32(170, 90, 40, 230), 6);
    dl->AddText(hp, IM_COL32(255, 255, 255, 255), hint);
    if (m_hovered && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) { ms.sculptBrush = -1; m_meshSculpting = false; return false; }

    const glm::mat4 M = node.worldMatrix();
    const ImVec2 mouse = io.MousePos;
    glm::vec3 ro, rd;
    mouseRay({mouse.x, mouse.y}, imgMin, imgSize, view, proj, ro, rd);
    glm::vec3 at(0.0f), normal(0, 1, 0);
    const bool onMesh = Sculpt::rayHit(*node.editMesh, M, ro, rd, at, normal);
    const float radius = std::clamp(ms.sculptSize, 0.05f, 50.0f);

    auto endStroke = [&] {
        if (!m_meshSculpting) return;
        m_meshSculpting = false;
        m_sculptGrabWeights.clear();
        MeshEdit::fit(node);       // wrap the part's box round the new shape again
        MeshEdit::refresh(node);
    };
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) endStroke();

    // The brush's ring, lying on the surface where the mouse points.
    const glm::mat4 vp = proj * view;
    auto screen = [&](const glm::vec3& p, ImVec2& out) {
        glm::vec4 c = vp * glm::vec4(p, 1.0f);
        if (c.w <= 0.05f) return false;
        out = ImVec2(imgMin.x + (c.x / c.w * 0.5f + 0.5f) * imgSize.x, imgMin.y + (0.5f - c.y / c.w * 0.5f) * imgSize.y);
        return true;
    };
    const bool drawRing = (m_hovered && onMesh) || (m_meshSculpting && brush == Sculpt::Brush::Grab);
    if (drawRing) {
        const glm::vec3 c = onMesh ? at : m_sculptGrabAt;
        const glm::vec3 n = onMesh ? normal : m_sculptGrabFacing;
        glm::vec3 u = glm::cross(n, std::fabs(n.y) < 0.9f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0));
        u = glm::normalize(u);
        const glm::vec3 v = glm::cross(n, u);
        ImVec2 pts[48];
        int k = 0;
        for (int i = 0; i < 48; ++i) {
            const float a = i / 48.0f * 6.2831853f;
            if (screen(c + (u * std::cos(a) + v * std::sin(a)) * radius + n * 0.02f, pts[k])) ++k;
        }
        const ImU32 col = io.KeyCtrl ? IM_COL32(110, 170, 255, 235) : IM_COL32(255, 170, 70, 235);
        if (k > 2) dl->AddPolyline(pts, k, col, ImDrawFlags_Closed, 2.0f);
        ImVec2 mid;
        if (screen(c, mid)) dl->AddCircleFilled(mid, 3.0f, col);
    }

    // Start a stroke on the mesh; keep going while the button is held.
    if (m_hovered && onMesh && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        MeshEdit::own(node);   // (its own copy, if the mesh is shared)
        m_meshSculpting = true;
        m_sculptGrabAt = at;
        m_sculptGrabFacing = -glm::normalize(rd);
        if (brush == Sculpt::Brush::Grab)
            m_sculptGrabWeights = Sculpt::weights(*node.editMesh, M, at, radius, &ms.hidden);
    }
    if (!m_meshSculpting) return false;

    Sculpt::Dab dab;
    dab.brush = brush;
    dab.radius = radius;
    dab.invert = io.KeyCtrl;
    const float strength = std::clamp(ms.sculptStrength, 0.05f, 1.0f);
    const float dt = std::min(io.DeltaTime, 0.1f);
    if (brush == Sculpt::Brush::Grab) {
        // Slide the grabbed bit along a flat sheet facing the camera, through where it was grabbed.
        const float denom = glm::dot(rd, m_sculptGrabFacing);
        if (std::fabs(denom) < 1e-5f) return true;
        const float t = glm::dot(m_sculptGrabAt - ro, m_sculptGrabFacing) / denom;
        const glm::vec3 now = ro + rd * t;
        dab.grab = now - m_sculptGrabAt;
        dab.center = m_sculptGrabAt;
        m_sculptGrabAt = now;
        if (glm::length(dab.grab) < 1e-6f) return true;
    } else {
        if (!onMesh) return true;   // (off the edge: wait for the mouse to come back)
        dab.center = at;
        dab.normal = normal;
        if (brush == Sculpt::Brush::Draw || brush == Sculpt::Brush::Inflate)
            dab.amount = strength * radius * 1.5f * dt;   // studs this frame, in the middle
        else
            dab.amount = std::min(1.0f, strength * 6.0f * dt);
    }
    EditMesh& em = MeshEdit::own(node);
    if (Sculpt::apply(em, M, dab, &ms.hidden, brush == Sculpt::Brush::Grab ? &m_sculptGrabWeights : nullptr))
        MeshEdit::refresh(node);
    return true;
}
