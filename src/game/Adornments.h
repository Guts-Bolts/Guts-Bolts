#pragma once
#include <imgui.h>
#include <glm/glm.hpp>

class Scene;
class SceneNode;

// Roblox's 3D adornments (stand-ins, see scripting/StandIns.h), drawn over the world by the
// game UI: SelectionBox, SelectionSphere, SurfaceSelection, the HandleAdornments (Box,
// Sphere, Cylinder, Cone, Line, Image, Pyramid, Wireframe) and the Handles / ArcHandles
// that can be pulled with the mouse. Each shows on its Adornee (a part or a model) when
// Visible, wherever it is (the Workspace, or our PlayerGui).
namespace Adornments {

void draw(ImDrawList* dl, ImVec2 min, ImVec2 max, Scene& scene, SceneNode* privateRoot,
          const glm::mat4& viewProj, const glm::vec3& camPos);

// The mouse on Handles / ArcHandles knobs and HandleAdornments: raises their events
// (scene/StandInEvents.h). True while a knob is being pulled (the pointer is theirs).
bool handle(Scene& scene, ImVec2 min, ImVec2 max, SceneNode* privateRoot, const glm::mat4& viewProj,
            const glm::vec3& camPos, ImVec2 pointer, bool inside, bool down, bool up);

} // namespace Adornments
