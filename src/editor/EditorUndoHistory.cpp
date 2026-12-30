// The Undo History window: every undo step in a list, oldest first, with what it changed
// and how long ago. Click a step to go back (or forward) to just after it; "Start" goes
// back to before all of them. It undoes / redoes the steps in between, so Ctrl+Z and
// Ctrl+Y still work the same way afterwards (src/scene/UndoNote.h does the counting).
#include "Editor.h"
#include "../scene/UndoNote.h"

#include <imgui.h>

#include <cstdio>
#include <string>

namespace {

std::string ago(double then) {
    if (then <= 0.0) return "";
    const double s = ImGui::GetTime() - then;
    char buf[32];
    if (s < 60.0) std::snprintf(buf, sizeof(buf), "%ds ago", (int)s);
    else if (s < 3600.0) std::snprintf(buf, sizeof(buf), "%dm ago", (int)(s / 60.0));
    else std::snprintf(buf, sizeof(buf), "%dh ago", (int)(s / 3600.0));
    return buf;
}

} // namespace

void Editor::renderUndoHistory() {
    if (!m_showUndoHistory) return;
    ImGui::SetNextWindowSize(ImVec2(320, 380), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Undo History", &m_showUndoHistory)) { ImGui::End(); return; }
    const int undone = (int)m_undo.size(), redoable = (int)m_redo.size();
    if (m_playing) {
        ImGui::TextDisabled("Stop the playtest to go back to an earlier step.");
        ImGui::End();
        return;
    }
    ImGui::TextDisabled("Click a step to go back to just after it.");
    ImGui::Separator();
    int goTo = -1;
    ImGui::BeginChild("##steps");
    if (ImGui::Selectable("Start (before these steps)", undone == 0)) goTo = 0;
    // The steps that are done, oldest first (the last one is where you are now)...
    for (int i = 0; i < undone; ++i) {
        const UndoNote note = i < (int)m_undoNotes.size() ? m_undoNotes[(size_t)i] : UndoNote{"Change", 0.0};
        ImGui::PushID(i);
        const bool here = i == undone - 1;
        std::string label = note.label;
        if (here) label += "   (now)";
        if (ImGui::Selectable(label.c_str(), here)) goTo = i + 1;
        const std::string when = ago(note.time);
        if (!when.empty()) {
            ImGui::SameLine(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX() - ImGui::CalcTextSize(when.c_str()).x - 4);
            ImGui::TextDisabled("%s", when.c_str());
        }
        ImGui::PopID();
    }
    // ...then the ones you undid (Redo brings them back), greyed.
    for (int k = 0; k < redoable; ++k) {
        const int r = redoable - 1 - k;   // (the redo list's last one is the next step)
        const UndoNote note = r < (int)m_redoNotes.size() ? m_redoNotes[(size_t)r] : UndoNote{"Change", 0.0};
        ImGui::PushID(1000000 + k);
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        if (ImGui::Selectable(note.label.c_str(), false)) goTo = undone + k + 1;
        ImGui::PopStyleColor();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Undone: click to bring it (and the steps before it) back");
        ImGui::PopID();
    }
    if (undone == 0 && redoable == 0) ImGui::TextDisabled("Nothing to undo yet.");
    ImGui::EndChild();
    ImGui::End();
    if (goTo >= 0) {
        const int steps = UndoNotes::stepsTo(goTo, undone, redoable);
        for (int i = 0; i < -steps; ++i) undo();
        for (int i = 0; i < steps; ++i) redo();
    }
}
