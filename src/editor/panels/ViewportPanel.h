#pragma once
#include "../../game/GameGui.h"
#include "../../scene/SceneNode.h"
#include <functional>
#include <string>
#include <cstdint>
#include <vector>
#include <memory>
#include <glm/glm.hpp>
#include "../../renderer/Camera.h"
#include "../../renderer/Framebuffer.h"
#include "../../renderer/SceneRenderer.h"
#include "../EditorState.h"
#include "../../scene/Physics.h"
#include <imgui.h>

struct GLFWwindow;
class Scene;
class GameSession;
class TeamCreate;
class SceneNode;
class Player;
struct Transform;
struct EditMesh;

// 3D viewport: renders the scene to an off-screen framebuffer and displays it
// as an ImGui image. In edit mode it handles camera navigation, click-to-select
// and transform gizmos; in Play mode it follows the character, forwards clicks
// to scripts and draws the in-game HUD.
class ViewportPanel {
public:
    // `number` 1 is the main "Viewport"; 2, 3... are extra views you open yourself
    // ("Viewport 2"...), each with its own camera and view style (EditorWorkspace.cpp).
    ViewportPanel(GLFWwindow* window, Scene* scene, EditorState* state, int number = 1);
    ~ViewportPanel();

    void render(float dt);
    void resetCamera();

    // --- More than one view (like Blender's) ---
    int         number() const { return m_number; }
    const char* title() const { return m_title.c_str(); }
    bool        isOpen() const { return m_open; }          // an extra view's X closes it
    // The view the mouse was last in: Blender's keys (G / R / S, Z, Alt+Z) work there.
    static ViewportPanel* active();
    bool        isActive() const { return active() == this; }
    // While a game plays in the main Viewport, the extra ones just watch it.
    void        setWatching(bool watching) { m_watching = watching; }
    // How it draws: Material (the real look), Solid, Flat colours or Wireframe; and X-ray.
    SceneRenderer::Shading shading = SceneRenderer::Shading::Material;
    bool        xray = false;
    bool        orthographic() const;
    void        setOrthographic(bool on);
    // Look from a side: 0 front, 1 back, 2 right, 3 left, 4 top, 5 bottom (orthographic,
    // like Blender's numpad 1 / 3 / 7).
    void        lookFrom(int side);
    // Z (Blender): the view style menu, opened at the mouse.
    void        openShadingMenu() { m_openShadingMenu = true; }
    void        shadingMenuItems();   // the view styles and X-ray, as menu items

    float     cameraYaw() const;                  // for camera-relative controls
    float     swimLook() const;                   // (and swimming up / down)
    glm::vec3 cameraPivot() const { return m_camera.pivot; }
    glm::vec3 cameraPosition() const { return m_camera.position(); }
    Camera&   camera() { return m_camera; }           // (the Cutscene Maker's preview drives it)
    glm::mat4 cameraViewProj() const { return m_camera.projection() * m_camera.view(); }   // world -> screen
    void      frameOn(const glm::vec3& target);   // point the camera at a target
    void      followPlayer(Player& p, float dt);   // Play: the camera follows the head (first person too)
    bool      hovered() const { return m_hovered; }
    // Where the mouse points in the 3D view: the part under it (or null) and the
    // spot it touches (on the part, else on the ground). False if the mouse
    // isn't over the 3D view.
    bool      pointAt(ImVec2 mouse, glm::vec3& point, SceneNode*& part);
    // A picture of the game from its spawn point, as a PNG file (for publishing).
    // `fromView`: from where the Studio camera is now (else a nice view of the spawn).
    std::string snapshotPng(int width, int height, bool fromView = false);
    // The same picture from any camera (Studio's AI: screenshot from an angle).
    std::string snapshotPngFrom(Camera cam, int width, int height);
    // Where the 3D view was drawn on the window last frame (empty if it wasn't).
    void viewRect(ImVec2& a, ImVec2& b) const { a = m_viewMin; b = m_viewMax; }
    // A picture framed on a box (a Library model's thumbnail).
    std::string snapshotAround(int width, int height, glm::vec3 center, float radius);
    bool      gizmoInUse() const;
    // F: glide the camera to the selected things (only ones with a body:
    // parts, and models / tools with parts in them). False if none.
    bool      focusSelected();
    // Collisions: the parts `movers` go into, and after a move, pull them
    // back to where they only just touch (sliding) or undo it (turning).
    static std::vector<uint64_t> collisionsOf(Scene& scene, const std::vector<SceneNode*>& movers);
    static void stopAtCollisions(Scene& scene, const std::vector<SceneNode*>& movers,
                                 const std::vector<Transform>& before, const std::vector<uint64_t>& hitBefore,
                                 bool sliding);

    // While a session is set, the viewport is in Play mode.
    // (Stop: the editing camera again, whatever the game's scripts did to it, back where
    // it was before Play, like Roblox Studio.)
    void setSession(GameSession* session) {
        if (session && !m_session) {
            m_editView = {m_camera.yaw, m_camera.pitch, m_camera.distance, m_camera.pivot,
                          m_camera.fov, m_camera.orthographic, m_camera.orthoSize, true};
        }
        m_session = session;
        if (!session) {
            m_camera.clip = -1.0f; m_camera.clearScripted(); m_camera.fov = 60.0f;
            if (m_editView.saved) {
                m_camera.yaw = m_editView.yaw; m_camera.pitch = m_editView.pitch;
                m_camera.distance = m_editView.distance; m_camera.pivot = m_editView.pivot;
                m_camera.fov = m_editView.fov; m_camera.orthographic = m_editView.ortho;
                m_camera.orthoSize = m_editView.orthoSize;
                m_editView.saved = false;
            }
        }
    }
    void focus() { m_wantFocus = true; }
    void setTeam(TeamCreate* t) { m_team = t; }
    // Called when the connect tool has picked two parts (and the clicked points).
    std::function<void(SceneNode*, glm::vec3, SceneNode*, glm::vec3)> onConnect;
    // The mode menu in the Viewport's corner asks for a new mode.
    std::function<void(StudioMode)> onMode;
    // Right-clicking the view (without turning the camera): draws the menu's items.
    std::function<void()> contextMenu;

private:
    // Where the editing camera was when Play started (Stop puts it back).
    struct EditView { float yaw = 0, pitch = 0, distance = 0; glm::vec3 pivot{0.0f}; float fov = 60; bool ortho = false; float orthoSize = 0; bool saved = false; };
    EditView m_editView;
    // The navmesh view: its own look at the parts, rebaked when they change.
    void updateNavOverlay();
    // Dragging the move / scale / rotate handles: where it started (for the readout
    // by the mouse: "4 studs", "45 deg", like Roblox Studio).
    bool      m_gizmoDragging = false;
    bool      m_partBox = false;         // Build mode: dragging a selection box from empty space
    ImVec2    m_boxFrom{0, 0};
    Transform m_dragStart;
    glm::vec3 m_dragStartPivot{0.0f};
    glm::vec3 m_dragLocalPivot{0.0f};   // the model's pivot, held still for the whole drag
    uint64_t  m_dragNode = 0;
    Physics  m_navPhysics;
    uint32_t m_navDrawn = 0;
    double   m_navGather = 0.0;
    bool     m_navShown = false;

    void handleInput(float dt);
    void drawGizmo(const glm::mat4& view, const glm::mat4& proj,
                   const glm::vec2& imgMin, const glm::vec2& imgSize);
    void drawPhysicsView(const glm::mat4& view, const glm::mat4& proj,
                         const glm::vec2& imgMin, const glm::vec2& imgSize, bool running);
    void drawSelectionBoxes(const glm::mat4& view, const glm::mat4& proj,
                            const glm::vec2& imgMin, const glm::vec2& imgSize);
    void drawReplayGhosts(const glm::mat4& view, const glm::mat4& proj,
                          const glm::vec2& imgMin, const glm::vec2& imgSize);   // Physics Replay
    // Roblox-style handles on each of the 6 sides. Scale: orbs, drag one to move just that side.
    // Move: arrows, drag one to slide everything selected along that way.
    bool scaleHandles(SceneNode* sel, const glm::mat4& view, const glm::mat4& proj,
                      const glm::vec2& imgMin, const glm::vec2& imgSize, bool move = false);
    std::vector<SceneNode*> m_moveNodes;
    std::vector<Transform>  m_moveStart;
    std::vector<uint64_t>   m_moveHits;
    int       m_scaleHover = -1, m_scaleDrag = -1;   // handle 0..5 (axis * 2 + side)
    float     m_scaleT0 = 0.0f, m_scaleLastT = 0.0f;
    Transform m_scaleStart;
    // Where the part's middle and the dragged axis were when the drag started. The math
    // measures from these, not from the part as it is now (it moves while you drag).
    glm::vec3 m_scaleC0{0.0f}, m_scaleDir{0.0f, 1.0f, 0.0f};
    void mouseRay(const glm::vec2& mouse, const glm::vec2& imgMin, const glm::vec2& imgSize,
                  const glm::mat4& view, const glm::mat4& proj, glm::vec3& ro, glm::vec3& rd) const;
    void modelingView(const glm::mat4& view, const glm::mat4& proj,
                      const glm::vec2& imgMin, const glm::vec2& imgSize);   // ViewportModeling.cpp
    // A Blender-style tool that follows the mouse (G / R / S / I / Ctrl+R). True while one runs.
    bool modelingModal(SceneNode& node, const glm::mat4& view, const glm::mat4& proj,
                       const glm::vec2& imgMin, const glm::vec2& imgSize);
    // Build mode's Blender keys: G / R / S move, turn or stretch the selection with the
    // mouse. True while one runs. ViewportObjectModal.cpp.
    bool objectModal(const glm::mat4& view, const glm::mat4& proj, const glm::vec2& imgMin, const glm::vec2& imgSize);
    struct ObjectModalItem { uint64_t id; Transform start; glm::mat4 world; };
    std::vector<ObjectModalItem> m_objItems;
    std::vector<uint64_t> m_objHits;   // what the moved things already touched (Collisions)
    bool m_objOn = false;
    bool drawModeMenu(ImVec2 imgPos);   // true while the mouse is on it
    // Armatures: bones drawn over the view; returns the bone whose joint is under the mouse.
    // `onlyPart`: just that part's (Modeling mode). ViewportBones.cpp.
    SceneNode* drawBones(const glm::mat4& view, const glm::mat4& proj, const glm::vec2& imgMin, const glm::vec2& imgSize,
                         uint64_t onlyPart = 0);
    // The TERRAIN tab's brushes: drag on the ground to sculpt it. ViewportTerrain.cpp.
    void terrainView(const glm::mat4& view, const glm::mat4& proj, const glm::vec2& imgMin, const glm::vec2& imgSize, float dt);
    bool  m_sculpting = false;     // the mouse is down with a brush (one undo step)
    float m_sculptLevel = 0.0f;    // Flatten: the height where the stroke started
    // Modeling mode's SCULPT brushes: drag over a mesh part to shape it. ViewportSculpt.cpp.
    bool  meshSculptView(SceneNode& node, const glm::mat4& view, const glm::mat4& proj,
                         const glm::vec2& imgMin, const glm::vec2& imgSize);
    bool  m_meshSculpting = false;          // the mouse is down with a sculpt brush (one undo step)
    std::vector<float> m_sculptGrabWeights; // Grab: what the stroke took hold of
    glm::vec3 m_sculptGrabAt{0.0f}, m_sculptGrabFacing{0.0f};

    // The view style buttons and the View menu in the top-right corner; true while
    // the mouse is on them. Viewport's Z menu too.
    bool drawViewHeader(ImVec2 imgPos, ImVec2 imgMax);
    int         m_number = 1;
    std::string m_title = "Viewport";
    bool        m_open = true;
    bool        m_watching = false;
    bool        m_ortho = false;            // an extra view's own (the main one uses EditorState's)
    bool        m_looking = false;          // right-dragging to look around
    bool        m_openShadingMenu = false;

    GLFWwindow*  m_window;
    Scene*       m_scene;
    EditorState* m_state;
    GameSession* m_session = nullptr;
    TeamCreate*  m_team = nullptr;

    Camera        m_camera;
    Framebuffer   m_fbo;
    SceneRenderer m_renderer;

    int  m_viewW = 0, m_viewH = 0;
    bool m_hovered = false;
    bool m_shiftLock = false;   // play test: Roblox Shift Lock
    bool m_aimSnapshot = false; glm::vec3 m_aimCenter{0.0f}; float m_aimRadius = 1.0f;   // snapshotAround
    // Game UI: pointer state in Play, and dragging a UI object while building.
    GameGui::Input m_guiInput;
    int       m_guiDrag = 0;                  // 1 = moving, 2 = resizing
    uint64_t  m_guiDragId = 0;
    ImVec2    m_guiDragFrom{0, 0};
    UDim2     m_guiDragStart;
    bool m_wantFocus = false;

    // F "zoom to": the camera glides from -> to over a moment.
    float     m_glide = -1.0f;              // seconds in (negative = not gliding)
    glm::vec3 m_glideFrom{0.0f}, m_glideTo{0.0f};
    float     m_glideDistFrom = 8.0f, m_glideDistTo = 8.0f;

    // Modeling mode
    std::shared_ptr<EditMesh> m_modalBefore;   // the mesh when the modal tool started (Esc puts it back)
    std::vector<char> m_modalSel;
    bool      m_modalOn = false;
    ImVec2    m_modalMouse0{0, 0};
    glm::vec3 m_modalPivot{0.0f};
    int       m_modalAxis = -1;                // 0..2 = X / Y / Z, 3 = the extrude direction, -1 = free
    bool      m_modalPlane = false, m_modalLocal = false;
    float     m_modalAngle = 0.0f, m_modalLastAngle = 0.0f;
    std::string m_modalTyped;                  // a number typed while moving
    std::vector<float> m_modalWeight;          // proportional editing: how much each corner moves
    float     m_modalWeightRadius = -1.0f;
    int       m_loopCuts = 1;
    bool      m_eatRightClick = false;         // a right-click that cancelled a tool (no menu)
    glm::mat4 m_meshGizmo{1.0f};
    bool      m_meshDragging = false;
    bool      m_boxing = false;
    bool      m_weightPainting = false;   // dragging the weight brush (one undo step)
    ImVec2    m_boxStart{0, 0};
    ImVec2    m_viewMin{0, 0}, m_viewMax{0, 0};   // where the 3D view was drawn last frame
};
