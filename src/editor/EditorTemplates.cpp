// The New Game window (File > New Game, Ctrl+N, or File > New from Template): start from an
// empty baseplate or pick Obby, Tycoon, Sword Fight, Racing, Disaster Survival or Shooter and
// get a game that already works (see GameTemplates.h). Made for people new to making games:
// every card says what's inside and what to try changing first.
#include "Editor.h"
#include "GameTemplates.h"
#include "../core/Log.h"
#include "../scene/Scene.h"

#include <imgui.h>
#include <cfloat>
#include <string>

void Editor::newFromTemplate(int kind) {
    m_showTemplates = false;
    if (kind < 0) {   // the empty baseplate
        newScene();
        return;
    }
    const auto& list = GameTemplates::list();
    if (kind >= (int)list.size()) return;
    newScene();
    GameTemplates::build(*m_scene, list[(size_t)kind].kind);
    m_dirty = true;
    Log::system(std::string("Started a new ") + list[(size_t)kind].name + " game from a template. Press Play to try it, then make it yours.");
    Log::system(std::string("How it works: ") + list[(size_t)kind].howTo);
}

void Editor::openNewGame() {
    m_showTemplates = true;
}

void Editor::renderTemplates() {
    if (!m_showTemplates) return;
    ImGui::SetNextWindowSize(ImVec2(560, 0), ImGuiCond_Appearing);
    const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    // (Never taller than the screen: the list scrolls instead.)
    ImGui::SetNextWindowSizeConstraints(ImVec2(0, 0), ImVec2(FLT_MAX, ImGui::GetMainViewport()->WorkSize.y * 0.92f));
    if (!ImGui::Begin("New Game", &m_showTemplates, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::End();
        return;
    }
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 530);
    ImGui::TextWrapped("Start with an empty baseplate, or with a game that already works. Templates are normal parts and short scripts with notes in them, so you can open any of it and change it.");
    ImGui::PopTextWrapPos();
    ImGui::Spacing();

    auto pick = [this](int kind) {
        m_templateKind = kind;
        if (unsavedChanges()) { m_pending = Pending::Template; m_openDiscard = true; }
        else newFromTemplate(kind);
    };
    auto card = [&](int id, const char* name, const char* tip, const char* howTo) {
        ImGui::PushID(id);
        ImGui::Separator();
        ImGui::TextUnformatted(name);
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 420);
        ImGui::TextDisabled("%s", tip);
        ImGui::PopTextWrapPos();
        ImGui::SameLine(450);
        if (ImGui::Button(id < 0 ? "Start" : "Use", ImVec2(90, 0))) pick(id);
        if (howTo && ImGui::TreeNode("How it works")) {
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 500);
            ImGui::TextWrapped("%s", howTo);
            ImGui::PopTextWrapPos();
            ImGui::TreePop();
        }
        ImGui::PopID();
    };
    card(-1, "Empty Baseplate", "A flat grey floor and a spawn. Build anything you like from nothing.", nullptr);
    const auto& list = GameTemplates::list();
    for (int i = 0; i < (int)list.size(); ++i) card(i, list[(size_t)i].name, list[(size_t)i].tip, list[(size_t)i].howTo);
    ImGui::Separator();
    ImGui::TextDisabled("New to scripts? View > Lua Debugger lets you pause a script and look inside it.");
    ImGui::End();
}
