#pragma once
#include "../scene/UndoNote.h"
#include "../scene/PlaySnapshot.h"
#include "AiTools.h"
#include <functional>
#include <atomic>
#include <memory>
#include <set>
#include <string>
#include <vector>
#include <map>
#include <nlohmann/json.hpp>
#include "EditorState.h"
#include "Premades.h"
#include "LevelGen.h"
#include "PhysicsReplay.h"
#include "../net/NetSim.h"
#include "SceneDiff.h"
#include "../scene/SceneNode.h"
#include "../game/GuiDesign.h"
#include "../scene/LinkedModels.h"
#include "ChangeWatch.h"
#include "../scene/MaterialGraph.h"
#include <imgui.h>

struct GLFWwindow;
struct GraphicsSettings;
class Scene;
class GameSession;
class ViewportPanel;
class AssistantPanel;
class OutlinerPanel;
class PropertiesPanel;
class EnvironmentPanel;
class ToolboxPanel;
struct ToolboxTile;
class Thumbnailer;
class PlayerPanel;
class OutputPanel;
class ScriptEditorPanel;
class AnimationEditor;
class TeamCreate;
class Plugins;
class MultiTest;

class Physics;

class Editor {
public:
    Editor(GLFWwindow* window, Scene* scene);
    ~Editor();
    void render(float dt);
    void openFile(const std::string& path);
    void startLearnLesson(const std::string& id);
    // Bring files in: 3D models, Roblox files, games, pictures, sounds and scripts
    // (File > Import, the Import button, or dragged from the computer onto Studio).
    // `mouse`: where they were dropped (the part under it gets pictures / sounds / scripts).
    void importFiles(const std::vector<std::string>& paths, ImVec2 mouse, bool dropped);
    void importDialog();                          // the computer's Open window, then importFiles
    void togglePlay();
    void runCommand(const std::string& code);   // Command Bar
    // Put a Library model, decal (on the selected part) or sound in the game. Models are
    // downloaded first, so `done` may come a moment later. Buying is the caller's job.
    void insertLibraryAsset(const nlohmann::json& asset, std::function<void(bool ok, const std::string& message)> done);
    // The same for an AI (source: "Fyxa"): logged in AI Activity, so Undo all covers it.
    void insertLibraryAssetFrom(const std::string& source, const nlohmann::json& asset,
                                std::function<void(bool ok, const std::string& message)> done);
    // AI helpers (Assistant tab and MCP): run one of Studio's tools (see AiTools.h).
    AiToolResult runAiTool(const std::string& name, const nlohmann::json& args);
    // The same, for a call from an AI (source: "Assistant" or "AI app"): it goes in the AI
    // Activity log, its changes in the change report, and risky ones wait for the
    // person's OK first (EditorAiActivity.cpp).
    AiToolResult runAiToolFrom(const std::string& source, const std::string& name, const nlohmann::json& args);
    void showAiActivity() { m_showAiActivity = true; }
    // Fyxa's "bypass permissions" mode (turned on in Fyxa settings, off again every time Studio
    // starts): Fyxa's own calls skip the Allow steps (deleting, save points, game page changes).
    // Other AI apps and connected apps still ask. Everything still goes in AI Activity.
    bool fyxaBypass() const { return m_fyxaBypass; }
    void setFyxaBypass(bool on);
    const std::string& filePath() const { return m_path; }   // the open game's file ("" = never saved)
    // Studio's AI playtesting (AiPlayTools.cpp). The app calls these each frame: before ImGui's
    // frame (the keys the AI holds down in a playtest) and once the UI is drawn (screenshots with the game's UI).
    void aiInputBeforeImGui();
    void afterUi();
    bool aiHasChanges() const { return !m_aiBaseline.empty(); }
    static std::vector<std::string> insertKinds();   // what insert_object / Insert Object can make
    // Test / command-line helpers.
    void startTeamCreate(bool host, const std::string& address);
    void testAddPart(const std::string& name);
    void testInsert(const std::string& names);   // Insert Object, each one into the one before
    void testPremades(const std::string& list);
    void testToolStep(const std::string& step);
    // File > Upload Missing Item Pictures: your hats/gear that still point at picture files on
    // this computer (like imported Roblox hats) get those pictures uploaded, so everyone sees them.
    void fixItemPictures();
    void testAnalysis();   // --test-analysis   // --test-tools: "1".. hold a slot, "click", "print"
    void testSelect(const std::string& names);
    void testSnapshot(const std::string& file);   // --test-snapshot
    void testExportRoblox(const std::string& path);
    void testMesh(const std::string& steps);    // --test-mesh "enter,face,top,extrude"
    void testAnimation(int frame);               // --test-anim
    void testCollisions();                       // --test-collide
    void testDrop(const std::string& files);     // --test-drop "a.fbx;b.png": dropped in the middle of the 3D view
    void setMode(StudioMode mode);               // Build / Modeling / Simulate / Play
    // TEST > Players: "Test with N players" (see MultiTest.h). Starts a local test server
    // with the game as it is now, and N Player windows that join it. False if it couldn't.
    bool startMultiTest(int players, std::string& error);
    void stopMultiTest();
    MultiTest& multiTest() { return *m_multiTest; }

private:
    void buildDockspace();
    void renderStudioLogin();
    void renderMenuBar();
    void renderToolbar();
    void renderStatusBar();
    void renderDialogs();
    void renderTeamPanel();
    void renderPerformanceWindow();
    void renderAvatarLineup();          // its picture: who could turn up in this game
    void avatarBodyTab(SceneNode* custom, SceneNode* editing, bool building);
    void avatarClothingTab(bool custom);
    void avatarMovementTab();
    void renderAvatarSettings();        // Avatar Settings: B6, B15 or the game's own StarterCharacter (EditorAvatar.cpp)
    void hideCharacterWhileBuilding();  // like Roblox: no character in the world until the game runs
    void renderLearn();
    void loadLearnProgress();
    void saveLearnProgress();
    void renderPerformanceDoctor();
    void renderLuaDebugger();
    void renderSceneValidator();
    void renderProjectTimeMachine();
    void renderBlocks();                       // Visual Scripting (EditorBlocks.cpp)
    void renderMaterialEditor();    // EditorMaterials.cpp
    void renderMaterialGraph();     // EditorMaterialGraph.cpp
    void renderScriptHistory();     // EditorScriptHistory.cpp
    void renderLevelGenerator();               // (EditorLevelGen.cpp)
    void renderTemplates();                    // the New Game window: File > New Game / New from Template (EditorTemplates.cpp)
    void newFromTemplate(int kind);            // -1 = the empty baseplate
    void openNewGame();
    void renderCutscenes();                    // Tools > Cutscene Maker (EditorCutscenes.cpp)
    void stopCutscenePreview();
    void renderPhysicsReplay();     // EditorPhysicsReplay.cpp
    void renderCompare();           // Compare and Merge (EditorCompare.cpp)
    // Compares the open game with a saved one (and the version both started from, if given).
    nlohmann::json compareWith(const std::string& otherPath, const std::string* basePath);
    nlohmann::json mergeChosen(const std::vector<int>& chosen);   // indexes into m_compare.changes
    // Physics Replay: records `seconds` of physics from the scene as it is now.
    nlohmann::json recordPhysics(float seconds);
    void           showReplayFrame(int frame);   // the ghosts in the viewport (-1 = none)
    // Physics tests: the StringValues in ServerStorage > PhysicsTests.
    std::vector<SceneNode*> physicsTests();
    SceneNode*              savePhysicsTest(const std::string& name, float seconds, float tolerance, std::string* error);
    nlohmann::json          runPhysicsTest(SceneNode* test);
    void handleShortcuts();

    // Creating / removing things
    SceneNode* addPrimitive(const char* label, PrimitiveType type);
    void       spawnPrimitive(PrimitiveType type);
    void       spawnPremade(Premade kind);
    void       addScript(SceneNode* parent, bool local = false);
    void       addModel();
    void       addLight(LightType type);
    void       addSound();
    void       connectParts(int type, SceneNode* a, glm::vec3 pa, SceneNode* b, glm::vec3 pb);
    void       openScript(SceneNode* script);
    void       openBlocks(SceneNode* script);    // Visual Scripting, showing this block script
    SceneNode* newBlockScript();                 // a Script made with blocks, in the selected part
    // Procedural levels: tries `tries` seeds from settings.seed and keeps the first that passes
    // the checks (else the last); builds it (at `at`, or next to everything) when buildIt.
    nlohmann::json generateLevel(const LevelGen::Settings& settings, int tries, bool buildIt, const glm::vec3* at,
                                 SceneNode* replace, SceneNode** made);
    void       duplicateSelected();
    void       deleteSelected();
    void       copySelected();
    void       paste();
    void       groupSelected();
    // Solid modeling (EditorSolid.cpp): Union / Intersect, Negate, Separate
    void       unionSelected(int mode);   // 0 union, 1 intersect
    void       negateSelected();
    void       separateSelected();
    void       cutSelected();
    void       pasteInto();
    void       toggleLocked();
    void       toggleAnchored();
    void       centerModelPivot();
    void       alignSelected(int axis, int where);
    void       placeOnSurface(SceneNode* node);  // a new part sits on what's in the middle of the view
    void       dropSelected();                   // End: picked things fall onto what's below them
    void       spreadSelected(int axis);        // even gaps along one axis (MODEL > Align > Spread)
    void       startPlay(int mode);       // 0 Play, 1 Play Here, 2 Simulate
    // Modeling mode (EditorModes.cpp)
public:   // (the menu tables in EditorMeshMenus.cpp name these)
    enum class MeshOp {
        Extrude, Inset, Subdivide, Delete, Merge, Fill, Flip, Smooth, SelectAll, SelectNone, Invert,
        // Blender-style ones (EditorMeshMenus.cpp has their menus)
        Grab, Rotate, Scale, ExtrudeMove, DuplicateMove, InsetMove, LoopCut,
        DeleteVerts, DeleteEdges, DeleteFaces, DissolveVerts, DissolveEdges, DissolveFaces,
        Bridge, Triangulate, TrisToQuads, NormalsOut, NormalsIn, SmoothVerts, MergeByDistance, Collapse,
        SubdivideSmooth, MirrorX, MirrorY, MirrorZ, Spin, ShadeSmooth, ShadeFlat, Separate,
        SelectLinked, SelectGrow, SelectShrink, SelectBoundary, SelectNonManifold, SelectLoop, SelectRing,
        Hide, HideOthers, Reveal, Proportional,
    };
private:
    void       enterModeling();
    void       exitModeling();
    void       checkModeling();
    void       meshOp(MeshOp op);
    void       sculptAddDetail();   // SCULPT: cut every face into four (more corners to shape)
    void       handleModelingKeys();
    // Modeling mode's menus (EditorMeshMenus.cpp): right-click, X delete, M merge,
    // Shift+A add, Ctrl+V / E / F vertex / edge / face, F3 search, Alt+N normals.
    void       renderModelingMenus();
    void       modelingContextMenu();             // the right-click menu (inside the viewport's popup)
    bool       meshMenuItems(int menu);           // one menu's items; true if one was clicked
    void       addMeshShape(int shape);           // Shift+A: a new shape into the mesh being modelled
    void       joinSelected();                    // Ctrl+J (Build mode): picked mesh parts -> one
    bool       meshOpNamed(const std::string& name);   // --test-mesh "op:loop-cut": a menu action by its name
    std::string m_meshMenu;                       // a menu to open at the mouse next frame
    std::string m_meshSearch;                     // F3: what's typed
    void       addMeshPart();
    // Armatures: bones inside MeshParts (EditorArmature.cpp)
    void       renderArmature();
    SceneNode* armaturePart();                          // the part the Armature window shows
    SceneNode* addBone(SceneNode* where, int chain);    // in a part or bone; `chain` bones in a row
    // A ready-made rig in a part: 0 jiggle chain, 1 IK arm, 2 look-at, 3 humanoid skeleton.
    SceneNode* addRig(SceneNode* part, int kind, int chain);
    // UV mapping: the UV Editor window and the U menu (EditorUV.cpp)
    void       renderUVEditor();
    void       unwrapMesh(int how);          // a MeshEdit::Unwrap
    void       markSeams(bool on);
    void       clothingUnwrap(const std::string& rigPart);   // lay it out on the shirt / pants template
    SceneNode* uvNode();                     // the MeshPart the UV Editor shows
    // Online: the Guts&Bolts server, publishing and the Library (EditorOnline.cpp)
    void       renderServerDialog();
    bool       requireStudioLogin(const char* action);
    void       renderPublishDialog();
    void       renderPluginLibrary();
    void       renderPublishModelDialog();   // File > Publish Selection to Library
    void       publishMenuItem();            // right-click: "Publish to Guts&Bolts..." (opens the dialog above)
    void       selectionMenuItems(bool inViewport);   // the rest of the right-click menu (Explorer and 3D view)
    void       renderMakeGearDialog();
    std::string m_fixPicturesMsg;
    // Pictures on parts that only live on this computer (an imported Roblox hat's texture) go up
    // as decals first, so the website and everyone else's game see them too. Then `done` runs
    // with the node's "texture"s pointing at them ("gb:<number>").
    // Files the game uses that are only on this computer ("C:/Users/me/jump.wav", often written by
    // an AI agent), so nobody else would see or hear them (EditorLocalFiles.cpp, LocalAssets.h).
    // The report: {upload: [...], blockers: [...], warnings: [...], shipped, uploaded_before, ok}.
    nlohmann::json localFilesReport();
    // Uploads them (pictures as decals, sounds as audio, all public so every player gets them) and
    // puts their "gb:<id>" in their place, one at a time. Stops before uploading anything if one
    // can't be uploaded as it is (a folder a script adds names to, a missing file, a .tga...).
    void       uploadGameFiles(const std::string& gameName,
                               std::function<void(bool ok, const std::string& message, const nlohmann::json& report)> done);
    // One file from this computer, uploaded as it is. `done(ok, "gb:<id>" or the error, waits for a staff check)`.
    void       uploadOneFile(const std::string& file, const std::string& name, const std::string& description,
                             std::function<void(bool ok, const std::string& result, bool review)> done);
    // Puts the new value in for each old one, on every object (pictures, sounds, scripts' strings).
    int        applyFileSwaps(const std::map<std::string, std::string>& to);
    // The game data with every file uploaded this session in place of its old reference.
    std::string withUploadedFiles(const std::string& gameJson) const;
    // The publish itself, once the files are up (publishGame does both).
    void       sendPublishedGame(const std::string& name, const std::string& description, bool update,
                                 std::function<void(const nlohmann::json&)> done);
    // Why it can't be published yet, in plain words, from a report's blockers.
    static std::string localFilesMessage(const nlohmann::json& report);
    // The pictures and sounds right inside a folder on this computer (not its subfolders), sorted;
    // `error` says why there are none.
    static std::vector<std::string> localFolderFiles(const std::string& folder, std::string& error);
    static bool localFileExists(const std::string& file);   // a full path, or one in the games folder
    std::map<std::string, std::string> m_uploadedFiles;   // old reference -> "gb:<id>", this session
    nlohmann::json                     m_publishFiles;    // the Publish window's report (made when it opens)
    void       uploadLocalTextures(nlohmann::json node, const std::string& name,
                                   std::function<void(nlohmann::json node, std::string error)> done);       // File > Make Gear (staff): start from a ready-made Tool, sell it in the catalog
    // The Toolbox's Library tiles (everyone's public models, decals and audio, or your own).
    std::vector<ToolboxTile> libraryTiles(bool mine, int kind, const std::string& query, bool bestRated, bool reload, std::string& status);
    unsigned   libraryPicture(const nlohmann::json& asset);
    void       useLibraryAsset(const nlohmann::json& asset);
    void       renderAccessoryWindow();      // AVATAR > Accessories (Verified creators)
    // Studio's AI making hats (AiMeshTools.cpp): edit_mesh, texture_mesh and make_accessory.
    AiToolResult   runMeshAiTool(const std::string& name, const nlohmann::json& args);
    // Studio's AI making whole games (AiGameTools.cpp): build, terrain, create_ui, add_game_system, set_atmosphere.
    AiToolResult   runGameAiTool(const std::string& name, const nlohmann::json& args);
    // Studio's AI playtesting (AiPlayTools.cpp): playtest_input, camera, save_game, screenshot
    // (with the game's UI, or from any angle) and run_lua (server or client side, waits for prints).
    AiToolResult   runPlayAiTool(const std::string& name, const nlohmann::json& args);
    // Studio jobs AI apps asked for (AiStudioTools.cpp): search_scripts, replace_in_scripts, duplicate_object,
    // move_object, group_objects, attributes_and_tags, lighting_effects, library and upload_asset.
    AiToolResult   runStudioAiTool(const std::string& name, const nlohmann::json& args);
    // Put a Model on the Accessory Mannequin as a `kind` ("hat", "hair"...), remember where
    // it sits (like Save position) and open the Accessories window on it. {} + `error` if it can't.
    nlohmann::json aiPlaceAccessory(SceneNode* model, const std::string& kind, glm::vec3 offset, std::string& error);
    void       renderBundleWindow();         // AVATAR > Bundles (staff): bundles with a new body
    void       renderPluginsTab();
    // Making and sharing plugins (EditorPluginPublish.cpp): the Publish Plugin window, writing a
    // plugin as a Script in Studio, and the right-click "Save as Plugin" / "Publish as Plugin".
    void       renderPublishPluginWindow();
    void       openPublishPlugin(const std::string& file);   // a file name in the plugins folder ("" = keep)
    void       newPluginScript();                            // a ready-to-change plugin, as a Script
    void       editPluginInStudio(const std::string& file);  // a plugin file, as a Script you can change
    bool       savePluginScript(SceneNode* script, std::string& file, std::string& error);
    void       pluginMenuItems();                            // right-click on a Script
    void       pickPluginToPublish(const std::string& file);
    void       insertObject(const std::string& what, SceneNode* parent);
    // "#42", "Workspace.Castle.Door" or a service path like "StarterPack" / "game.ServerScriptService.Main".
    // `create`: make a service's folder (StarterPack, StarterPlayer.StarterPlayerScripts...) if it isn't there yet.
    SceneNode* aiFind(const std::string& ref, bool create = false);
    // File > Publish (the dialog and the AI tools' publish_game): sends the game to the
    // Guts&Bolts server as the signed-in account. `update` replaces the published copy.
    // `done` gets the server's reply ({ok, error?, asset?}).
    void       publishGame(const std::string& name, const std::string& description, bool update,
                           std::function<void(const nlohmann::json&)> done);
    void       renderInsertObject();
    void       renderCommandBar();
    void       ungroupSelected();
    void       selectAll();
    void       selectParent();
    void       selectChildren();
    void       toggleHidden();
    // Blender-style (EditorBlender.cpp): hide things while you build (the Explorer's eye,
    // H / Shift+H / Alt+H, / to look at just the selection), G / R / S / Shift+D, M move to, Ctrl+P / Alt+P.
    std::set<uint64_t> m_editorHidden;          // hidden while building (ids; not saved)
    std::set<uint64_t> m_localView;             // what "/" hid (so "/" again shows just those)
    bool       m_openMoveTo = false;            // M: the "Move to" menu
    void       applyEditorHidden();             // once a frame: hidden things stay hidden after undo / Stop
    void       setEditorHidden(SceneNode* n, bool hide);
    void       eyeClicked(SceneNode* n, bool isolate);
    void       hideSelected();
    void       hideUnselected();
    void       unhideAll();
    void       toggleLocalView();
    bool       handleBlenderKeys();             // true if it used the key
    void       startObjectModal(ObjectModal m);
    void       parentToActive();
    void       clearParent();
    void       renderMoveTo();
    void       renderBlenderKeysToggle();       // the "Blender keys" switch (F1 window, View menu)
    void       testBlender(const std::string& step);   // --test-mesh "blender:..." steps
    // The workspace (EditorWorkspace.cpp): extra 3D views, Quad View, Reset Workspace,
    // and remembering it all in the layout file.
    ViewportPanel* activeView();                // the 3D view the mouse was last in
    ViewportPanel* addViewport();
    void       renderMoreViews(float dt);
    void       quadView();
    void       resetWorkspace();
    void       applyWorkspaceRequests(unsigned dockspaceId);
    void       renderWorkspaceMenu();
    void       registerWorkspaceSettings();
    bool       handleViewKeys();                // Z, Shift+Z, Alt+Z
    void       testWorkspace(const std::string& step);   // --test-mesh "workspace:..." steps
    // The Simple layout and Search Studio (EditorSimple.cpp).
    bool       simpleLayout() const;            // fewer buttons and panels (the rest behind More); off = Advanced
    void       setSimpleLayout(bool simple);
    void       applyLayoutPanels();             // the panels a fresh workspace shows in this layout
    void       openSearch();                    // Ctrl+Shift+P: find any tool, window or object by name
    void       renderSearch();
    void       testSimple(const std::string& step);   // --test-mesh "simple:..." steps
    void       testAvatar(const std::string& step);   // --test-mesh "avatar:open|b15|make|done|report" (EditorAvatar.cpp)
    bool        m_searchOpen = false, m_searchFocus = false;
    std::string m_searchText;
    int         m_searchPick = 0;
    bool        m_openRibbonMore = false;       // (tests: open the ribbon's More window)
    std::vector<std::unique_ptr<ViewportPanel>> m_moreViews;
    std::vector<std::pair<int, unsigned>> m_dockNewView;   // a new view (its number) -> the dock to open in
    bool        m_wantQuadView = false;
    bool        m_workspaceLoaded = false;
    std::string m_workspaceSaved;
    void       renderShortcuts();
    void       renderCollisionGroups();   // the Collision Groups editor (PhysicsService's table)
public:
    // Find and Change (EditorBulkEdit.cpp): find objects by kind / name / tag / value and change them all at once.
    struct BulkQuery {
        std::string name, cls, nameHas, tag, notTag, whereProp, whereOp = "=", whereVal, setProp, op = "Set to", value;
        bool        inSelection = false;
    };
private:
    struct BulkRow { uint64_t id; std::string old, now, error; };
    void       renderBulkEdit();
    void       bulkRun(bool apply);
    bool                   m_showBulkEdit = false, m_bulkPreviewed = false, m_bulkLoaded = false;
    BulkQuery              m_bulk;
    std::vector<BulkRow>   m_bulkRows;
    std::vector<BulkQuery> m_bulkSaved;
    std::string            m_bulkStatus, m_bulkSaveName;
    int                    m_bulkChanged = -1, m_bulkBad = 0;   // after Apply
    bool       canEdit(const SceneNode* n) const;
    glm::vec3  spawnPoint() const;

    // Files
    void newScene();
    // Save to a file. A game that's published is sent to the server too (`sync`), so the
    // website always has the newest version.
    void saveFile(const std::string& path, bool sync = true);
    void save();
    void updateTitle();
    // AutoSave / Auto-Recovery (EditorAutosave.cpp)
    void        autoSaveTick();
    void        dropAutoSave();
    void        renderRecoverDialog();
    double      m_lastAutoSave = 0.0;
    long long   m_autoSavedAt = 0, m_recoverTime = 0;
    bool        m_openRecover = false, m_recoverPending = false;   // (pending: keep the old backup until they choose)
    std::string m_recoverFrom;
    // File > Export As (EditorExport.cpp): Roblox files, or 3D model files (.obj .fbx .glb ...).
    void openExportAs(bool selectionOnly);
    void renderExportDialog();
    // `picked` empty = the whole game. `message` says what happened (or what went wrong).
    bool exportTo(const std::string& path, std::vector<SceneNode*> picked, std::string& message,
                  int* parts = nullptr, int* triangles = nullptr);
    bool        m_openExportAs = false, m_exportSelection = false;
    int         m_exportFormat = 0;               // in ModelExport::formats()
    std::string m_exportName, m_exportFolder;

    // Undo / redo (whole-scene snapshots)
    void trackChanges();
    void watchChanges();      // once a frame: trackChanges() when ChangeWatch says it's worth it
    bool unsavedChanges();    // m_dirty, after catching up on any change not noticed yet
    ChangeWatch m_changeWatch;
    double      m_lastInputTime = 0.0;   // (ImGui time) the mouse or a key was last used
    void undo();
    void redo();
    void restore(const std::string& snapshot);
    void resetHistory();


    GLFWwindow*                        m_window;
    Scene*                             m_scene;
    EditorState                        m_state;
    std::unique_ptr<GameSession>       m_session;
    std::unique_ptr<ViewportPanel>     m_viewport;
    std::unique_ptr<OutlinerPanel>     m_outliner;
    std::unique_ptr<PropertiesPanel>   m_properties;
    std::unique_ptr<EnvironmentPanel>  m_environment;
    std::unique_ptr<ToolboxPanel>      m_toolbox;
    std::unique_ptr<Thumbnailer>       m_thumbnailer;   // pictures of objects on their own
    std::unique_ptr<PlayerPanel>       m_player;
    std::unique_ptr<AssistantPanel>    m_assistant;   // AI chat + MCP for outside AI apps
    std::unique_ptr<OutputPanel>       m_output;
    std::unique_ptr<ScriptEditorPanel> m_scriptEditor;
    std::unique_ptr<AnimationEditor>   m_animEditor;
    std::unique_ptr<TeamCreate>        m_team;
    std::unique_ptr<Plugins>           m_plugins;
    std::unique_ptr<MultiTest>         m_multiTest;     // TEST > Players: Test with N players
    // Online
    bool        m_openServer = false, m_openPublish = false, m_showPluginLibrary = false;
    std::string m_serverInput, m_publishName, m_publishDesc, m_publishMsg, m_marketMsg, m_marketQuery;
    int         m_marketTab = 0, m_publishPluginIndex = 0, m_publishPluginPrice = 0;
    bool        m_marketLoaded = false, m_onlineBusy = false;
    // The Publish Plugin window (EditorPluginPublish.cpp)
    bool        m_showPublishPlugin = false, m_ppMineLoaded = false, m_ppBad = false, m_ppFilled = false;
    std::string m_ppFile, m_ppName, m_ppDesc, m_ppVersion, m_ppPicture, m_ppTarget, m_ppMsg;
    nlohmann::json m_ppMine = nlohmann::json::array();   // your plugins in the Library
    // Library: publishing a model (public or private) and browsing everyone's public ones.
    bool        m_openPublishModel = false, m_modelPublic = false, m_libraryLoaded = false;
    bool        m_modelAsGear = false;   // staff: sell a Tool in the catalog as Gear
    bool        m_openMakeGear = false, m_openPublishGear = false;
    int         m_gearPrice = 0;
    std::string m_modelName, m_modelDesc, m_modelMsg, m_libraryQuery, m_libraryMsg;
    int         m_libraryKind = 0;   // 0 models, 1 decals, 2 audio
    bool        m_showAccessory = false;
    bool        m_showArmature = false;
    bool        m_showAvatarSettings = false;
    std::string m_avatarTab;                    // switch to this tab next frame
    uint64_t    m_armBone = 0;   // the bone picked in the Armature window
    bool        m_armPreview = false;   // Jiggle / LookAt / IK bones move in Studio too (not just playing)
    struct UVEditorState {
        bool      show = false;
        bool      hovered = false;      // the mouse was over it last frame: keys go to it
        bool      openUnwrap = false;   // U: open the Unwrap menu
        bool      checker = true;       // a checker picture behind the layout when the part has no texture
        int       clothing = 0;         // or behind it: 1 the shirt template, 2 the pants template
        float     zoom = 0.9f;
        glm::vec2 pan{0.5f, 0.5f};      // the UV point in the middle of the view
        uint64_t  node = 0;
        std::vector<std::vector<char>> sel;   // picked UV corners (per face, per corner)
        int       modal = 0;            // 0 none, 1 move (G), 2 rotate (R), 3 scale (S)
        int       axis = -1;            // -1 free, 0 only U, 1 only V
        glm::vec2 startMouse{0.0f}, pivot{0.0f};
        std::vector<std::vector<glm::vec2>> before;
        bool      boxing = false;
        glm::vec2 boxStart{0.0f};
    } m_uv;
    int         m_accessoryKind = 0, m_accessoryPrice = 0;
    std::string m_accessoryName, m_accessoryDesc, m_accessoryMsg, m_accessoryEditId;
    bool        m_showBundles = false, m_bundleHeadless = false;
    bool        m_bundleAutoUV = true;    // new body parts get clothing UVs (the template layout)
    bool        m_bundleBend = false;     // arms and legs bend softly at the elbows and knees
    int         m_bundleTryOn = 0;        // the mannequin wears: 0 nothing, 1 shirt template, 2 pants template
    int         m_bundlePrice = 0;
    std::string m_bundleName, m_bundleDesc, m_bundleItems, m_bundleMsg;
    nlohmann::json m_library = nlohmann::json::array();
    std::map<std::string, std::string> m_libraryThumbs;   // asset id -> picture file ("" = still coming)
    std::string m_libraryKey;                              // what m_library holds (mine/all, kind, search)
    std::vector<nlohmann::json> m_thumbJobs;               // downloaded models waiting for a picture
    nlohmann::json m_marketPlugins = nlohmann::json::array(), m_marketAudio = nlohmann::json::array();
    bool        m_openTeam = false;
    std::string m_teamAddress;
    std::string m_teamCloudCode;
    std::string m_teamChat;
    std::string m_teamError;

    bool m_firstLayout = true;
    bool m_showSettings = false;
    bool m_showPerformance = false;
    bool m_showLiveProfiler = false;   // View > Live Profiler (game/LiveProfiler.h)
    bool m_showLearn = false, m_learnLoaded = false, m_learnHasSavedCurrent = false, m_learnSyncReady = false, m_learnExplicitLaunch = false;
    bool m_learnPaused = false, m_learnDemoActionDone = false;
    long long m_learnProgressUpdatedAt = 0;
    double m_learnSyncRetryAt = 0.0;
    long long m_learnSyncUserId = 0;
    int m_learnLesson = 0, m_learnDemoStep = 0, m_learnHint = 0;
    bool m_learnPractice = false, m_learnSawPlay = false, m_learnSawPublish = false, m_learnWasPlaying = false;
    int m_learnPlayStarts = 0;
    std::string m_learnStatus;
    std::map<uint64_t, std::string> m_learnBaselineNodes, m_learnFirstPlayNodes;
    bool m_learnFirstPlayEnded = false, m_learnEditedAfterFirstPlay = false, m_learnSecondPlayAfterEdit = false, m_learnSawScriptError = false;
    int m_learnFirstPlayRun = 0, m_learnSecondPlayRun = 0;
    uint64_t m_learnBaselineTerrainVersion = 0;
    bool m_learnBaselineReady = false;   // a practice snapshot was taken (a resumed practice takes one first)
    std::set<int> m_learnCompleted;
    bool m_showPerformanceDoctor = false;
    // Test like a phone (EditorPhoneTest.cpp)
    bool m_showPhoneTest = false;
    int  m_phonePick = 0;                              // which device the window shows
    int  m_phoneTesting = 0;                           // 1 + that device while its playtest runs, else 0
    std::unique_ptr<GraphicsSettings> m_phoneSaved;    // Studio's own settings, back when the test stops
    void renderPhoneTest();
    void startPhoneTest(int profile);
    void endPhoneTest();
public:
    nlohmann::json phoneCheck(int profile) const;      // the budget table (also the phone_check AI tool)
private:
    // Path Traced view (EditorPathTrace.cpp): a clean, real-light picture of what the 3D view
    // sees, for key art and trailers (renderer/PathTracer.h). Saved as a PNG.
    void renderPathTracer();
    bool m_showPathTracer = false;
    std::shared_ptr<class PathTracer> m_pathTracer;
    unsigned m_pathTex = 0;
    int  m_pathSize = 1;          // 0 small (480), 1 medium (960), 2 large (1920 wide)
    bool m_pathPaused = false;
    int  m_pathTarget = 256;      // stops by itself after this many samples
    size_t m_pathSceneKey = 0;    // what the scene was when it was copied (changes = start again)
    std::string m_pathSaved;
    // UI Designer (EditorUiDesigner.cpp): drag-and-drop game UI on a phone / tablet /
    // computer sized screen, with snapping and resize handles (game/GuiDesign.h).
    void renderUiDesigner();
    bool m_showUiDesigner = false;
    int  m_uiDevice = 0;
    bool m_uiSnap = true;
    int  m_uiDrag = 0, m_uiHandle = -1;   // 1 moving, 2 resizing with a handle
    uint64_t m_uiDragId = 0;
    float m_uiDragFrom[2] = {0, 0};
    GuiDesign::Box m_uiDragBox;
    UDim2 m_uiDragPos, m_uiDragSize;
    // Stress test (EditorStressTest.cpp): memory on a weaker device, a pile of crates for the physics
    bool m_showStressTest = false;
    int  m_stressDevice = 0, m_stressBackground = 1, m_stressCrates = 500;
    float m_stressSeconds = 2.0f;
    nlohmann::json m_stressResult;
    void renderStressTest();
public:
    nlohmann::json stressTest(int device, int background, int crates, float seconds);   // (also the stress_test AI tool)
    static int stressDeviceIndex(const std::string& key);   // "cheap_phone" -> 0, -1 = no such device
private:
    // Network simulator (EditorNetSim.cpp): the multiplayer test's players over a worse connection
    bool m_showNetSim = false;
    int  m_netPreset = 0;               // NetSim::presets() index; presets().size() = your own numbers
    NetSim::Conditions m_netCustom{"Custom", 150, 30, 1.0f, 2000};
    void renderNetSim();
public:
    nlohmann::json networkSim(const nlohmann::json& args);   // (also the network_sim AI tool)
    static nlohmann::json networkAdvice(const nlohmann::json& players, const NetSim::Conditions& c);
private:
    bool m_showLuaDebugger = false;
    int m_debugLineInput = 1;
    int m_debugSeenPauses = 0;   // the Lua Debugger's pause count we've already jumped to
    int m_debugFrame = 0;        // the call stack row whose variables the Lua Debugger shows
    int m_debugFramePauses = -1; // (back to row 0 after each new pause)
    bool m_debugWasPaused = false;
    void addDebuggerPractice();  // the Lua Debugger's "Try it" script (Editor.cpp)
    bool m_showSceneValidator = false;
    // Check my game (EditorGameCheck.cpp): the whole place at once, in plain words, with Fix it buttons
    bool m_showGameCheck = false, m_gameCheckTips = false;
    double m_gameCheckAt = -1.0;          // when it last checked (-1 = check when the window opens)
    nlohmann::json m_gameCheck;           // validate_scene's answer
    std::string m_gameCheckMsg;           // "Fixed 3 things."
    void renderCheckMyGame();
    void runGameCheck();
    bool applyGameCheckFix(const nlohmann::json& fix, std::string& error);
public:
    nlohmann::json gameWideFindings();    // the whole-game checks (validate_scene adds them first)
private:
    bool m_showProjectTimeMachine = false;
    // Visual Scripting: the block script being shown and its blocks (EditorBlocks.cpp)
    bool m_showBlocks = false, m_blocksEdited = false, m_blocksMoving = false;
    uint64_t m_blocksScript = 0;
    nlohmann::json m_blocksGraph;
    std::string m_blocksWritten, m_blocksLua;
    std::vector<std::string> m_blocksProblems;
    int m_blocksSelected = 0, m_blocksSelectNext = 0, m_blocksMenuNode = 0;
    ImVec2 m_blocksPan{0, 0}, m_blocksMenuAt{0, 0};
    bool m_showMaterialEditor = false;
    uint64_t    m_materialEditing = 0;    // the MaterialVariant shown in the Material Editor
    std::string m_materialOldName;        // its name before a rename (parts follow it)
    // The Material Graph window (nodes that make a material's pictures; EditorMaterialGraph.cpp).
    struct GraphUi;
    std::shared_ptr<GraphUi> m_graphUi;   // (shared_ptr: GraphUi is only known in its own file)
    void openMaterialGraph(uint64_t variant);
    bool applyMaterialGraph(SceneNode* variant, const MaterialGraph::Graph& graph, int size);
    bool m_showScriptHistory = false;
    std::string m_historyFilter;
    int  m_historyKind = 0;           // 0 every entry, 1 property changes, 2 events
    bool m_historySelected = false;   // only the selected object's
    // Level Generator (EditorLevelGen.cpp)
    // Cutscene Maker (EditorCutscenes.cpp)
    bool     m_showCutscenes = false, m_cutPreview = false;
    uint64_t m_cutsceneId = 0;
    double   m_cutPreviewStart = 0.0;
    float    m_cutPreviewFov = 60.0f;
    // Render to pictures: the cutscene, one PNG per frame, into a folder in Renders (and an
    // .mp4 when ffmpeg is on this computer). A few frames each time round, so Studio stays usable.
    struct CutRender {
        bool        active = false;
        uint64_t    cutscene = 0;
        int         next = 0, total = 0, fps = 30, width = 1920, height = 1080;
        float       fov = 60.0f;
        bool        video = true;
        // Run the game while filming (physics, scripts, animations): Simulate mode, moved on by
        // exactly one frame (1 / fps seconds) per picture, so a heavy scene still comes out smooth.
        bool        simulate = false, startedPlay = false;
        // Path traced: each frame drawn with real light (PathTracer.h) to `samples` samples, on the
        // processor: much slower, much nicer. frameBusy: a frame is still getting cleaner (the
        // game waits for it).
        bool        pathTraced = false, frameBusy = false;
        int         samples = 64;
        std::string folder, videoPath, note;
        std::shared_ptr<std::atomic<int>> videoState;   // 0 making it, 1 done, 2 failed (ffmpeg runs on its own thread)
    };
    CutRender m_cutRender;
    int      m_cutFpsPick = 1, m_cutSizePick = 1;   // 24 / 30 / 60 fps; 720p / 1080p / 4K
    bool     m_cutWantVideo = true, m_cutWantSim = false, m_cutWantTraced = false;
    int      m_cutSamples = 64;
    std::shared_ptr<class PathTracer> m_cutTracer;   // (the render's own, apart from the Path Traced window's)
    int      m_ffmpeg = -1;                          // is ffmpeg on this computer? (-1 = not looked yet)
    void     stepCutsceneRender();
    // New from Template (EditorTemplates.cpp)
    bool m_showTemplates = false;
    int  m_templateKind = 0;
    bool m_showLevelGen = false, m_levelGenReplace = true, m_levelGenBrowse = false;
    LevelGen::Settings m_levelGen;
    uint64_t m_levelGenLast = 0;
    nlohmann::json m_levelGenResult;
    // Physics Replay (EditorPhysicsReplay.cpp)
    // Compare and Merge (EditorCompare.cpp)
    bool m_showCompare = false, m_compareUseBase = false;
    std::string m_compareOther, m_compareBase, m_compareMessage;
    SceneDiff::Comparison m_compare;
    std::vector<char> m_compareTicked;
    bool  m_showReplay = false, m_replayPlaying = false, m_replayTrail = true;
    PhysicsReplay::Recording m_replay;
    int   m_replayFrame = 0;
    float m_replaySeconds = 5.0f, m_replaySpeed = 1.0f, m_replayClock = 0.0f, m_replayTolerance = 0.1f;
    char  m_replayTestName[64] = "Tower falls";
    std::map<uint64_t, nlohmann::json> m_replayResults;   // test object id -> its last run
    bool m_timeMachineLoaded = false;
    std::string m_timeMachineProjectKey, m_timeMachineCheckpointName;
    int m_timeMachineSelected = -1;
    struct TimeMachineCheckpoint { std::string project, name, snapshot; long long time = 0; };
    std::vector<TimeMachineCheckpoint> m_timeMachineCheckpoints;
    int m_sceneValidatorSeverityFilter = 0; // 0 = all, 1 = errors, 2 = warnings, 3 = info
    std::string m_sceneValidatorSearch;
    double m_sceneValidatorLastScan = -100.0;
    struct SceneValidationIssue {
        uint64_t nodeId = 0;
        int severity = 1; // 2 = error, 1 = warning, 0 = info
        std::string path, category, message, recommendation;
    };
    std::vector<SceneValidationIssue> m_sceneValidationIssues;
    int m_sceneValidatorObjectCount = 0;
    struct PerformanceDoctorScript { uint64_t id = 0; std::string path; std::size_t sourceBytes = 0; };
    double m_perfDoctorLastScan = -100.0;
    int m_perfDoctorObjects = 0, m_perfDoctorParts = 0, m_perfDoctorDynamicParts = 0;
    int m_perfDoctorLights = 0, m_perfDoctorEmitters = 0, m_perfDoctorScriptsCount = 0;
    std::size_t m_perfDoctorTotalScriptBytes = 0;
    std::vector<PerformanceDoctorScript> m_perfDoctorLargestScripts;
    float m_perfCpuFrameMs = 0.0f, m_perfViewportMs = 0.0f, m_perfSimulationMs = 0.0f;
    bool m_perfSampleMode = false; // last mode represented by the rolling frame samples
    std::vector<float> m_perfFrameSamples; // rolling frame-delta samples in milliseconds
    int m_perfHitchCount = 0; // frames over 33 ms in the current rolling sample window
    bool m_playing     = false;
    int  m_objCounter  = 0;
    int  m_frame       = 0;

    PlaySnapshot             m_playSnapshot;   // the world before Play, put back exactly on Stop
    // AI tools: named save points (checkpoint tool) and a navmesh baked from the
    // game as it is (bake_navmesh / find_path work outside playtests too).
    std::map<std::string, std::string> m_aiCheckpoints;
    std::unique_ptr<Physics>           m_aiNav;
    nlohmann::json                     m_aiPublish;   // the publish_game tool's last publish: {state, name, ...}
    // manage_game (EditorPlatform.cpp): its jobs (number -> {action, state, result/error...}) and the
    // changes waiting for the person's Allow, oldest first.
    nlohmann::json                     m_platformJobs = nlohmann::json::object();
    std::vector<std::string>           m_platformWaiting;
    int                                m_platformNext = 1;
    // AI Activity (EditorAiActivity.cpp): every AI tool call, and what the AI changed since
    // the person last pressed Keep / Undo all (the game before its first change).
    struct AiLogEntry {
        long long   time = 0;
        std::string source, tool, args, result;   // result: "" = it worked, else the error
        int added = 0, removed = 0, changed = 0;  // what this call did to the game
        bool        settings = false;             // ...and to Lighting / game settings
    };
    std::vector<AiLogEntry> m_aiLog;
    bool        m_aiLogLoaded = false;
    std::string m_aiBaseline, m_aiBaselinePath;   // the game before the AI's changes ("" = none)
    bool        m_aiAskFirst = true;              // ask before deleting / restoring
    bool        m_fyxaBypass = false;             // Fyxa bypass permissions mode (never saved)
    std::string m_aiSource;                       // who is calling runAiTool right now (runAiToolFrom), "" = the person
    struct AiAsk { std::string source, tool, summary; nlohmann::json args; };
    std::vector<AiAsk>    m_aiAsks;               // waiting for Allow / Don't allow
    std::set<std::string> m_aiAllowed, m_aiRefused;   // tool + args the person answered (used once)
    bool        m_showAiActivity = false;
    void        loadAiLog();
    void        saveAiLog() const;
    void        aiKeepChanges();
    bool        aiUndoChanges();                  // false = nothing to undo / playtesting
    nlohmann::json aiChangeReport();
    void        renderAiActivity();
    AiToolResult runPlatformTool(const nlohmann::json& args);   // EditorPlatform.cpp: the manage_game tool
    void        sendPlatformJob(const std::string& job, const std::string& op, const nlohmann::json& req);
    void        renderPlatformApprovals();
    std::vector<std::string> m_undo, m_redo;
    std::vector<UndoNote>    m_undoNotes, m_redoNotes;   // what each step changed (Undo History), kept with m_undo / m_redo
    size_t                   m_committedCount = 0;       // how many things m_committed holds (for the notes)
    bool                     m_showUndoHistory = false;
    void        pushUndo(std::string snapshot, const std::string& label);   // a new undo step (clears Redo)
    void        clearUndo();                               // forget every undo / redo step
    size_t      countThings() const;
    std::string undoNoteNow() const;                       // a note for the change since m_committed
    void        renderUndoHistory();                       // EditorUndoHistory.cpp
    std::string              m_committed;      // last known scene state
    LinkedModels::Tracker    m_links;          // linked models: what each copy held at the last edit
    void linkSelected();                       // Make Linked Model (or link several copies together)
    void unlinkSelected();
    void selectLinkedCopies();
    std::vector<std::string> m_clipboard;
    bool                     m_showShortcuts = false;
    bool                     m_showCollisionGroups = false;
    std::string              m_newGroupName, m_groupError;
    int                      m_renamingGroup = -1;      // the slot whose name is being edited
    std::string              m_renameText;
    int                      m_ribbonTab = 0;           // HOME / MODEL / TEST / VIEW (/ MESH in Modeling mode)
    int                      m_playMode = 0;
    bool                     m_openInsert = false;
    SceneNode*               m_insertParent = nullptr;
    std::string              m_insertFilter;
    std::string              m_cmdInput;
    std::vector<std::string> m_cmdHistory;
    int                      m_cmdHistoryPos = -1;
    enum Panel { kPanelExplorer, kPanelProperties, kPanelToolbox, kPanelOutput, kPanelCommandBar, kPanelScript,
                 kPanelLighting, kPanelPlayer, kPanelTeam, kPanelAnimation, kPanelAssistant, kPanelCount };
    bool                     m_showPanel[kPanelCount] = {true, true, true, true, true, true, true, true, true, false, true};
    void                     openAnimationEditor();
    bool                     m_focusAnim = false;
    std::function<void()>    m_deferred;       // tree changes asked for while the Explorer was drawing

    std::string m_path;                         // current file ("" = never saved)
    // Keys Studio's AI holds down in a playtest (playtest_input), and a screen grab it's waiting for.
    struct AiKeyHold { int key = 0; double until = 0.0; bool down = false; };
    std::vector<AiKeyHold> m_aiKeys;
    bool        m_aiGrabWanted = false;
    std::string m_aiGrab;                       // (the grabbed PNG, once afterUi() took it)
    int         m_aiGrabW = 0, m_aiGrabH = 0;
    bool        m_dirty = false;
    std::string m_shownTitle;

    // Optional account sign-in. Studio remains fully usable offline; this is opened
    // only when the user chooses a publishing action or asks to sign in.
    bool        m_openStudioLogin = false;
    bool        m_studioLoginBusy = false;
    bool        m_studioLoginNeedCode = false;
    bool        m_studioLoginAppCode = false;
    bool        m_studioLoginFinishing = false;
    std::string m_studioLoginUser, m_studioLoginPass, m_studioLoginCode, m_studioLoginMessage;

    // Dialogs
    enum class Pending { None, New, Open, OpenDropped, Template };
    Pending     m_pending = Pending::None;      // waiting on "discard changes?"
    bool        m_openSaveAs = false, m_openOpen = false, m_openDiscard = false,
                m_openInfo = false;
    std::string m_nameInput;
    std::string m_openPathInput;
    std::string m_droppedGame;                  // a game file dropped on Studio, opened after "discard changes?"
    SceneNode*  importModel(const std::string& path, glm::vec3 at, glm::vec3* size = nullptr);   // EditorImport.cpp
};
