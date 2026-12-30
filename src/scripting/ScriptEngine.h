#pragma once
#include <set>
#include <cstdint>
#include <functional>
#include <deque>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <nlohmann/json.hpp>
#include <filesystem>
#include <unordered_set>
#include <vector>
#include <glm/glm.hpp>
#include "../game/PlayerEntry.h"

struct lua_State;
struct lua_Debug;
class Scene;
class SceneNode;
class Physics;
enum class SignalKind : int;

// Things scripts can show on screen during Play (see the Gui table in Lua).
struct GuiState {
    std::map<std::string, std::string> labels;   // Gui.Label(key, text)
    std::string message;                         // Gui.Message(text, seconds)
    float       messageTime = 0.0f;
};

// Runs the Lua code in every Script object while the game is in Play mode.
//
// Each script body — and every event callback — runs in its own coroutine, so
// wait() can pause it without freezing the rest of the game. A per-resume
// time limit catches accidental infinite loops (e.g. `while true do end`).
class ScriptEngine {
public:
    explicit ScriptEngine(Scene* scene);
    ~ScriptEngine();

    void start(bool runScripts = true);   // create a fresh Lua world (and run all Scripts)
    // Studio's Command Bar: run some Lua right now (the engine must be started).
    bool runCommand(const std::string& code, std::string& error);
    // Studio plugins: run a whole file, and later call functions it handed us (registry refs).
    bool runChunk(const std::string& code, const std::string& chunkName, std::string& error);
    bool callRef(int ref, std::string& error);
    struct lua_State* lua() { return m_L; }
    // The game's physics world (PathfindingService looks at it). Null outside a game.
    void setPhysics(const Physics* p) { m_physics = p; }
    const Physics* physics() const { return m_physics; }
    void stop();                  // tear everything down
    bool running() const { return m_L != nullptr; }

    // Studio's Lua Debugger (View > Lua Debugger). Breakpoints are a script's ID and a line;
    // they stay set between playtests. A breakpoint pauses the coroutine that reached it (the
    // game waits too, see Editor::update) until Continue or a step resumes that same coroutine.
    void debugSetBreakpoint(uint64_t scriptId, int line, bool enabled);
    bool debugHasBreakpoint(uint64_t scriptId, int line) const { return m_debugBreakpoints.count({scriptId, line}) != 0; }
    void debugClearBreakpoints();
    const std::set<std::pair<uint64_t, int>>& debugBreakpoints() const { return m_debugBreakpoints; }
    bool debugPaused() const { return m_debugPaused; }
    uint64_t debugScript() const { return m_debugScript; }   // 0 = code that isn't a script's (the Command Bar)
    int debugLine() const { return m_debugLine; }
    const std::string& debugSourceForUi() const { return m_debugSource; }
    const std::string& debugReason() const { return m_debugReason; }   // "breakpoint" or "step"
    int debugPauses() const { return m_debugPauses; }                  // how many times it has paused
    void debugContinue() { debugResume(0); }
    void debugStepInto() { debugResume(1); }   // the next line, even inside a function it calls
    void debugStepOver() { debugResume(2); }   // the next line here (calls run without pausing)
    void debugStepOut()  { debugResume(3); }   // back in whatever called this function
    std::vector<std::string> debugCallStack();
    std::vector<std::string> debugLocals();
    // The variables view (DebugVariables.cpp): one variable, with what's inside it when it's a
    // table (two levels deep). `level` is the call stack row (0 = where it paused); `outside`
    // gives the variables the function uses from outside it (Lua calls them upvalues).
    struct DebugVar {
        std::string name, type, value;   // value is a short preview, e.g. "5", "\"hi\"", "{3 items}"
        std::vector<DebugVar> children;  // a table's keys and values
        int notShown = 0;                // a big table: how many more there are
    };
    std::vector<DebugVar> debugVariables(int level = 0, bool outside = false);

    // Called once per frame in Play mode.
    void update(float dt);
    void fireTouched(uint64_t partId, uint64_t otherId);
    void fireTouchEnded(uint64_t partId, uint64_t otherId);
    void fireClicked(uint64_t partId);
    void fireDied(uint64_t characterRootId);
    void fireMoveToFinished(uint64_t characterRootId, bool reached);
    void fireAttributeChanged(uint64_t id, const std::string& name);
    void fireTag(bool added, uint64_t id, const std::string& tag);
    void fireTool(SignalKind kind, uint64_t toolId);   // Activated / Deactivated / Equipped / Unequipped
    void fireValueChanged(uint64_t valueId);            // an IntValue etc. changed (.Changed)
    void fireGui(SignalKind kind, uint64_t id);         // game UI: GuiClick / GuiEnter / GuiLeave / GuiFocused
    void fireFocusLost(uint64_t id, bool enter);        // textBox.FocusLost(enterPressed)
    // A ProximityPrompt event (SignalKind::Prompt*), by the player with this UserId (0 = ours).
    void firePrompt(SignalKind kind, uint64_t promptId, int userId = 0);
    // A ClickDetector event (SignalKind::Click*), by the player with this UserId (0 = ours).
    void fireClickDetector(SignalKind kind, uint64_t detectorId, int userId = 0);
    void firePropertyChanged(uint64_t id, const char* property);   // obj.Changed(property) (a TextBox's Text...)
    // obj.Changed with any arguments (a stand-in ObjectValue gives its new Value, see StandIns.h).
    void fireChanged(uint64_t id, const std::function<int(lua_State*)>& pushArgs);
    void fireAnimationEvents();                         // AnimationTracks: Stopped, KeyframeReached...
    // DataStoreService's saved data for this game (a file in the player's account folder).
    const nlohmann::json& saveData();
    void setSaveData(const std::string& store, const std::string& key, const nlohmann::json& value);
    // DataStores on the Guts&Bolts server, so every server of a game sees the same data. Used when
    // the app turns it on (playing or hosting a published game; never in Studio) and the server
    // trusts this account with the game's data (game server machines, staff, the creator).
    // Otherwise they're the file above, as before.
    void setOnlineData(bool on, const std::string& gameId) { m_onlineData = on; m_dataGame = gameId; }
    // Script calls (they wait in Lua until done(ticket) is true): "get" or "inc".
    int  dataStart(const std::string& kind, const std::string& store, const std::string& key, double delta, bool ordered = false);
    int  dataSorted(const std::string& store, const nlohmann::json& query);   // OrderedDataStore:GetSortedAsync
    static nlohmann::json sortedLocal(const nlohmann::json& all, const std::string& store, const nlohmann::json& query);
    bool dataDone(int ticket, nlohmann::json& value);
    void dataSet(const std::string& store, const std::string& key, const nlohmann::json& value, bool ordered = false);
    // MessagingService: messages between the running servers of this game (each one gets every
    // message, the sender too). Online - through the Guts&Bolts server - when setOnlineData is on
    // and the server says we're running a server of the game; otherwise on this computer (a
    // folder that Studio's play test, its multiplayer test server and any other local server of
    // the same game share). Limits like Roblox's: topics 1-80 letters, messages 1 KB as JSON,
    // 150 + 60 per player sends a minute, 20 + 8 per player subscriptions.
    static constexpr size_t kMsgTopic = 80, kMsgSize = 1024;
    // A send (the Lua side checked the topic and size): ticket, or 0 with `error` (too many).
    int  msgPublish(const std::string& topic, const nlohmann::json& data, int players, std::string& error);
    bool msgDone(int ticket, std::string& error);   // finished? (error "" = sent)
    void msgSubscribe(const std::string& topic, bool on);
    struct MsgIn { std::string topic; nlohmann::json data; double sent = 0.0; };
    std::vector<MsgIn> takeMessages() { std::vector<MsgIn> out; out.swap(m_msgIn); return out; }
    // MemoryStoreService: quick, short-lived data every server of this game shares (see
    // src/online/MemoryStore.h for the requests). Online through the Guts&Bolts server when
    // setOnlineData is on and we're running a server of the published game; otherwise kept
    // in this program (Studio's play test and anything else running here).
    // A request (op "mem.get" ... with its args): ticket; memDone gives the reply when it's back.
    int  memStart(const std::string& op, nlohmann::json args, int players);
    bool memDone(int ticket, nlohmann::json& reply);
    // HttpService web requests (Scripts on the server): always through the Guts&Bolts server's
    // http.request, which only reaches sites on its list and puts in the game's secrets itself.
    int  httpStart(nlohmann::json request);   // {url, method, headers, body} -> ticket
    bool httpDone(int ticket, nlohmann::json& reply);
    // Chat: someone in the game said something (Players.PlayerChatted, player.Chatted). The host
    // (or playing alone) calls it with what they said after the chat filter.
    void fireChatted(const std::string& playerName, const std::string& text);
    // TextChatService:DisplaySystemMessage: grey chat lines the app shows. From a server Script the
    // host shows it to everyone; from a LocalScript (or StarterGui:SetCore("ChatMakeSystemMessage"))
    // only on this computer, like Roblox (takeLocalChat).
    static constexpr size_t kSystemChatLength = 200, kSystemChatPer10s = 20;
    bool queueSystemChat(const std::string& text, std::string& error, bool localOnly = false);
    std::vector<std::string> takeSystemChat() { std::vector<std::string> out; out.swap(m_systemChat); return out; }
    std::vector<std::string> takeLocalChat() { std::vector<std::string> out; out.swap(m_localChat); return out; }
    bool currentScriptIsLocal() const;
    // TextChannel:SendAsync: our player says something (the app sends it like typed chat).
    void queueSay(const std::string& text) { if (m_say.size() < 20 && !text.empty()) m_say.push_back(text.substr(0, 200)); }
    std::vector<std::string> takeSay() { std::vector<std::string> out; out.swap(m_say); return out; }
    // A TextChatCommand ("/kick bob"): the app doesn't show the line in the chat, scripts get it.
    bool isChatCommand(const std::string& text);
    // TextChatService.OnIncomingMessage: what a chat line from `name` shows (its PrefixText, then its Text).
    void decorateChat(const std::string& name, std::string& text);
    // RunService:IsStudio() (a Studio play test) and game.JobId (this server's own ID; "" in Studio).
    void setInStudio(bool on) { m_inStudio = on; }
    bool inStudio() const { return m_inStudio; }
    const std::string& jobId();
    // require(ID): a model from the Library, fetched once per game. 0 = still getting it,
    // 1 = ready (module = its MainModule), 2 = couldn't (error says why).
    int  libraryModule(const std::string& assetId, uint64_t& module, std::string& error);
    // LoadAnimation of an Animation whose AnimationId is a published animation ("gb:1234"):
    // its keyframes are fetched once per game. The track comes back at once; until they
    // arrive it has no keyframes (Length 0), and they're filled in when they do. Problems
    // (private, not an animation, offline) go to Output. Gives the track's id.
    int  publishedAnimationTrack(const std::string& assetId, uint64_t rig, uint64_t animation, const std::string& name);
    // TeleportService: players a script sent to another game. The app moves them (only the
    // Player does; elsewhere, like Studio's play test, scripts just get a note in Output).
    struct Teleport { std::string player, place; nlohmann::json data; };
    void setTeleportsWork(bool on) { m_teleportsWork = on; }
    bool teleportsWork() const { return m_teleportsWork; }
    void queueTeleport(Teleport t) { m_teleports.push_back(std::move(t)); }
    std::vector<Teleport> takeTeleports() { return std::move(m_teleports); }
    // What a player brought along when they were teleported here: {"data": ..., "from": "123"}
    // (player:GetJoinData(), TeleportService:GetLocalPlayerTeleportData()). Kept across start().
    void setJoinData(const std::string& player, const nlohmann::json& joinData) { m_joinData[player] = joinData; }
    void clearJoinData() { m_joinData.clear(); }
    const nlohmann::json* joinData(const std::string& player) const {
        auto it = m_joinData.find(player);
        return it == m_joinData.end() ? nullptr : &it->second;
    }
    // BadgeService:AwardBadge calls waiting to be sent to the server: (player name, badge id).
    // The app sends them (only the host of a published game's server can award).
    std::vector<std::pair<std::string, std::string>> takeBadgeAwards() { return std::move(m_badgeAwards); }
    // Badges we know a player has (awarded this session, or looked up by the app).
    void markBadge(const std::string& player, const std::string& badge) { m_knownBadges.insert(player + "\n" + badge); }
    bool knowsBadge(const std::string& player, const std::string& badge) const { return m_knownBadges.count(player + "\n" + badge) > 0; }
    void queueBadge(const std::string& player, const std::string& badge) { m_badgeAwards.push_back({player, badge}); }
    // Game passes (MarketplaceService). The engine asks the server who owns which by
    // itself; a purchase prompt needs the app: it takes them, shows the player a Buy
    // window (or sends it to that player's computer) and says how it went.
    // Players:GetHumanoidDescriptionFromUserId: what somebody wears on the website.
    struct AvatarLook { bool ready = false; nlohmann::json look; std::string error; };
    void lookUpAvatar(long long userId);
    const AvatarLook* avatarLook(long long userId) const { auto it = m_avatars.find(userId); return it == m_avatars.end() ? nullptr : &it->second; }
    void lookUpPasses(int userId);                       // ask the server (once per player)
    std::string onlineGameId() const;
    void setPlayerAccount(int userId, const std::string& accountId) { m_playerAccounts[userId] = accountId; }
    bool passesReady(int userId) const { return m_passReady.count(userId) > 0; }
    bool ownsPass(int userId, const std::string& pass) const;
    void queuePassPrompt(int userId, const std::string& pass) { m_passPrompts.push_back({userId, pass}); }
    std::vector<std::pair<int, std::string>> takePassPrompts() { return std::move(m_passPrompts); }
    void passPromptDone(int userId, const std::string& pass, bool bought);   // fires PromptGamePassPurchaseFinished
    struct PassResult { int userId; std::string pass; bool bought; };
    std::vector<PassResult> takePassResults() { return std::move(m_passResults); }
    // Developer products: the prompt is a pass prompt for "product:<id>". Purchases are
    // receipts on the server; ProcessReceipt hands each out, then the server is told.
    void checkReceipts(int userId);                                   // fetch a player's waiting receipts
    void receiptDone(int userId, const std::string& receipt, bool granted);
    struct Receipt { int userId; std::string id, product; long long price; };
    std::vector<Receipt> takeReceipts() { return std::move(m_receipts); }
    // Players' objects (outside the world) and what's in their leaderstats folder.
    uint64_t playerNode(const std::string& name);
    // player.PlayerGui: UI only that player sees (outside the world, inside their player
    // object). create = false: null when it hasn't been made yet.
    SceneNode* playerGui(const std::string& name, bool create);
    SceneNode* localPlayerGui();            // ours (null on a game server machine)
    static bool isPlayerGui(const SceneNode* n);
    SceneNode* starterGui();                // the world's StarterGui folder (null if none)
    // Which team a player is on (for the player list): false = none (Neutral).
    bool playerTeam(const std::string& name, std::string& team, glm::vec3& color);
    void fillTeam(PlayerEntry& e, const std::string& name);   // sets e.team / e.teamColor
    std::vector<std::pair<std::string, std::string>> leaderstats(const std::string& playerName);
    // Start the scripts inside `root` that haven't run yet (objects that just
    // arrived in the world, like a cloned tool).
    void runScriptsIn(SceneNode* root);
    // Multiplayer: other players joining / leaving (Players.PlayerAdded etc.).
    void addPlayer(const std::string& name, uint64_t characterRootId, int userId, uint64_t backpackId = 0);
    void removePlayer(const std::string& name);
    // Player.CharacterAdded / CharacterRemoving for the player whose character this is. Added
    // can wait for the next update (a character that's there as the game starts or someone
    // joins: their scripts' PlayerAdded has run by then).
    void fireCharacter(bool added, uint64_t characterRootId);
    void queueCharacterAdded(uint64_t characterRootId) { m_charsAdded.push_back(characterRootId); }
    // A character touched a SpawnLocation with AllowTeamChangeOnTouch: onto its team.
    void spawnTouched(uint64_t characterRootId, const SceneNode* spawn);
    // A joined player's computer: the host put us on this team (0 + neutral = none).
    void setLocalTeam(uint64_t teamId, bool neutral, float r, float g, float b);

    // Which scripts run here. LocalScripts run on each player's own computer:
    //   All    - playing by yourself, or hosting from the app (you're a player too)
    //   Server - a game server machine: Scripts only (nobody plays on it)
    //   Client - you joined someone's game: only LocalScripts (the host runs the Scripts)
    enum class RunMode { All, Server, Client };
    void    setRunMode(RunMode m) { m_runMode = m; }
    RunMode runMode() const { return m_runMode; }
    bool    wantsScript(const SceneNode* script) const;
    void    setLocalUserId(int id) { m_localUserId = id; }   // our player's UserId (the server picks it)

    // RemoteEvents / RemoteFunctions between computers (ScriptRemotes.cpp). What scripts
    // want sent, for the app to pass on: `to` = a player's UserId, 0 = every joined
    // player, -1 = the server.
    struct RemoteOut { int to; nlohmann::json msg; };
    std::vector<RemoteOut> takeRemoteOut() { return std::move(m_remoteOut); }
    // A message from the other side ("remote", "invoke" or "invoked"); on the server,
    // `fromUserId` is the player who sent it.
    void remoteIn(const nlohmann::json& msg, int fromUserId = 0);
    // On a joined player's computer our own character has different ids from the
    // server's copy of it: these swap them (unset: ids are the same everywhere).
    std::function<uint64_t(uint64_t)> idToServer, idFromServer;
    // Tests only (the app was started with --test-command): pretend the player pointed at or
    // clicked a part. Lua: __gb_testInput("hover" | "click" | "right" | "pad", part). Returns
    // whether it was on something clickable. Unset (and no __gb_testInput) otherwise.
    static bool testHooks;
    std::function<bool(const std::string& what, uint64_t part)> testInput;

    // ContextActionService (key bindings; ScriptActions.cpp). Every key, mouse press and
    // finger goes through the bound actions first, newest / highest priority first; an
    // action that sinks it hides it from lower ones, from the game's own controls (ask
    // inputSunk) and makes UserInputService's gameProcessedEvent true.
    struct ActionButton {          // an action's round on-screen button (touch screens)
        std::string name, title, image, description;
        bool  hasPosition = false; // SetPosition: UDim2 on the game view, else stacked round the jump button
        float xScale = 0, xOffset = 0, yScale = 0, yOffset = 0;
        bool  pressed = false;
    };
    // A key, mouse button or finger, by its KeyCode and UserInputType names ("Space" /
    // "Keyboard", "Unknown" / "MouseButton1"...); state is Begin / Change / End. True = sunk.
    // UserInputService.InputBegan / InputEnded fire after, with gameProcessedEvent = sunk.
    // key tells fingers apart ("Touch#3"); for keys and buttons it's the KeyCode / type.
    bool input(const std::string& key, const std::string& keyCode, const std::string& inputType,
               const char* state, glm::vec2 position);
    bool touchInput(int finger, const char* state, glm::vec2 position);   // UserInputType Touch
    bool inputSunk(int imguiKey) const;                  // a key the game's controls should ignore now
    bool pointerDown(bool down, glm::vec2 position);     // MouseButton1 in the game view (true = sunk)
    // A mouse button pressed in the game view: 1 = left, 2 = right, 3 = the wheel (middle).
    // Letting go is noticed by updateActions. True = an action sank it.
    bool mouseButton(int button, bool down, glm::vec2 position);
    std::vector<ActionButton> actionButtons() const;     // the touch buttons to show, oldest first
    void actionButtonInput(const std::string& name, bool down, glm::vec2 position);   // one was pressed / let go
    // Tests (--test-command only): __gb_testInput pretends keys, clicks and touch buttons.
    static bool s_testHooks;
    bool takeTestClick() { bool c = m_testClick; m_testClick = false; return c; }

    GuiState& gui() { return m_gui; }
    void setPlayerName(const std::string& n) { m_playerName = n; }
    // A game server machine: nobody plays here, so there's no LocalPlayer (only people who join).
    void setNoLocalPlayer(bool on) { m_noLocalPlayer = on; }
    bool noLocalPlayer() const { return m_noLocalPlayer; }
    // UserInputService.TouchEnabled: the Player app says whether this is a phone / tablet.
    static bool touchScreen() { return s_touchScreen; }
    static void setTouchScreen(bool on) { s_touchScreen = on; }
    // Players.RespawnTime / CharacterAutoLoads (the host sends them to everyone who joins).
    float respawnTime() const { return m_respawnTime; }
    bool  autoLoads() const { return m_autoLoads; }
    void  setRespawnRules(float time, bool autoLoads);
    // player:Kick(reason) on our own player: the game should end with this message.
    bool takeKick(std::string& reason) { if (!m_kicked) return false; m_kicked = false; reason = std::move(m_kickReason); return true; }
    void kickLocal(const std::string& reason) { m_kicked = true; m_kickReason = reason; }
    // While set, events only reach Scripts, not LocalScripts: on the host, a joined
    // player's clicks and typing are theirs, not the host's.
    void setJoinerEvent(bool on) { m_joinerEvent = on; }
    // Hosting or joined (remote messages to other computers are kept for sending).
    void setNetworked(bool on) { m_networked = on; if (!on) m_remoteOut.clear(); }
    const std::string& playerName() const { return m_playerName; }

    // Compile without running — used by the script editor for live error checks.
    static bool checkSyntax(const std::string& source, std::string& error, int& line);

    // ---- used by the Lua bindings --------------------------------------------
    Scene*     scene() { return m_scene; }
    double     time() const { return m_time; }
    uint64_t   currentScript() const { return m_current; }   // the Script running now (0 = the command bar, a plugin)
    // Script History (ScriptHistory.h): only Studio's playtest engine writes it, not plugins.
    void       setHistory(bool on) { m_history = on; }
    bool       historyOn() const;
    SceneNode* resolve(uint64_t id);                 // scene or detached (Parent = nil)
    SceneNode* adopt(std::unique_ptr<SceneNode> n);  // new object with Parent = nil
    bool       setParent(SceneNode* node, SceneNode* newParent, std::string& err);
    bool       destroy(SceneNode* node, std::string& err);
    // ChildAdded / ChildRemoved / DescendantAdded / DescendantRemoving / AncestryChanged /
    // Destroying, when a script moves or destroys something.
    std::set<uint64_t> listeners(SignalKind kind) const;
    void treeLeaving(uint64_t id, bool destroying);
    void treeArrived(uint64_t id);
    int        connect(SignalKind kind, uint64_t id, int fnRef, bool once);
    int        connectWaiter(SignalKind kind, uint64_t id, lua_State* thread);
    void       disconnect(int index);
    bool       connected(int index) const;
    // result: the thread's first return value as text ("" for nil, or if it waited / failed).
    void       resume(lua_State* co, int ref, int nargs, lua_State* from = nullptr, std::string* result = nullptr);
    void       schedule(lua_State* co, int ref, double delay, int startArgs);
    // task.cancel(thread): forget a thread that is waiting (wait(), task.delay, :Wait()).
    void       cancelThread(lua_State* co);
    void       checkTimeout(lua_State* L);
    float&     clockTime();
    void       applyClockTime();
    bool       isKeyDown(const std::string& key) const;
    // VRService: this player's VR headset, this frame (the Player app keeps it up to
    // date). Positions are in studs from where VR started, turned with the snap turns.
    struct VrPose {
        bool on = false;                       // playing in a headset (VRService.VREnabled)
        glm::mat4 head{1.0f};
        glm::mat4 hand[2] = {glm::mat4(1.0f), glm::mat4(1.0f)};   // 0 = left, 1 = right
        bool handOk[2] = {false, false};       // the headset can see that controller
    };
    void          setVr(const VrPose& v) { m_vr = v; }
    const VrPose& vr() const { return m_vr; }
    // Stop (or restart) every script in this part of the tree, like
    // Destroy() / Disabled in Roblox.
    void       stopScripts(SceneNode* root);
    void       setScriptEnabled(SceneNode* script, bool on);

private:
    void openRemotes();                       // the Lua side of RemoteEvents (ScriptRemotes.cpp)
    RunMode m_runMode = RunMode::All;
    bool    m_joinerEvent = false;
    bool    m_networked = false;
    int     m_localUserId = 1;
    std::vector<RemoteOut> m_remoteOut;
    struct InvokeIn { uint64_t remote; int from; int call; nlohmann::json args; };
    std::vector<InvokeIn> m_invokesIn;        // RemoteFunction calls waiting for the server's scripts
    std::map<int, nlohmann::json> m_invokeResults;   // our InvokeServer calls the server has answered
    int     m_nextCall = 1;
    friend struct RemoteLua;
    std::unordered_set<uint64_t> m_started;   // scripts that have run (so nothing runs twice)
    static inline bool s_touchScreen = false;
    bool  m_closing = false;
    float m_respawnTime = 4.0f;
    bool  m_autoLoads = true;
    bool  m_kicked = false;
    std::string m_kickReason;
    std::map<uint64_t, float> m_healthSeen;   // Humanoid.HealthChanged: the health each listened-to humanoid had
    std::vector<uint64_t> m_charsAdded;       // characters whose CharacterAdded fires next update
    uint64_t m_playersRoot = 0;               // "Players": one object per player (detached)
    nlohmann::json m_saveData;                // loaded on first use
    std::vector<std::pair<std::string, std::string>> m_badgeAwards;
    std::set<std::string> m_knownBadges;      // "player\nbadge"
    std::map<int, std::set<std::string>> m_passOwned;   // user number -> pass ids and numbers they own
    std::map<long long, AvatarLook> m_avatars;
    std::set<int> m_passReady, m_passAsked;
    std::map<int, std::string> m_playerAccounts;   // script UserId -> account (the local player is 1: us)
    std::vector<std::pair<int, std::string>> m_passPrompts;
    std::vector<PassResult> m_passResults;
    std::vector<Receipt> m_receipts;
    std::set<std::string> m_receiptsBusy;   // handed to ProcessReceipt and not answered yet
    std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);   // replies after the engine is gone are ignored
    bool     m_saveLoaded = false;
    // Online DataStores (see setOnlineData).
    enum class DataMode { Unknown, Asking, Local, Online };
    struct DataJob { int ticket = 0; std::string kind, store, key; double delta = 0.0; nlohmann::json value; bool ordered = false; };
    struct DataCached { nlohmann::json value; double at = 0.0; int writing = 0; };
    void dataDecide();                  // local file or the server?
    void dataRun(const DataJob& job);
    bool        m_onlineData = false;
    std::string m_dataGame;
    DataMode    m_dataMode = DataMode::Unknown;
    int         m_dataNext = 1, m_dataGen = 0;
    std::vector<DataJob> m_dataQueue;              // waiting for dataDecide
    std::map<int, nlohmann::json> m_dataDone;      // ticket -> value
    bool m_teleportsWork = false;
    std::vector<Teleport> m_teleports;
    std::map<std::string, nlohmann::json> m_joinData;
    struct LibraryModule { int state = 0; uint64_t module = 0; std::string error; };
    std::map<std::string, LibraryModule> m_libraryModules;   // require(ID): asset ID -> what we got
    struct PublishedAnim { int state = 0; std::string error; std::string clipText; std::vector<int> waiting; };
    std::map<std::string, PublishedAnim> m_publishedAnims;   // AnimationId: asset ID -> its keyframes (clipText)
    std::map<std::string, DataCached> m_dataCache; // "store\nkey" -> what we last saw or wrote
    // MemoryStoreService (see memStart).
    enum class MemMode { Unknown, Local, Online };
    nlohmann::json memLocal(const std::string& op, const nlohmann::json& args, int players);
    MemMode m_memMode = MemMode::Unknown;
    int     m_memNext = 1;
    std::map<int, nlohmann::json> m_memDone;         // ticket -> reply
    int     m_httpNext = 1;
    std::map<int, nlohmann::json> m_httpDone;        // web requests: ticket -> reply
    std::vector<std::string> m_systemChat;           // DisplaySystemMessage lines waiting for the app
    std::vector<std::string> m_say;                  // TextChannel:SendAsync lines waiting for the app
    std::vector<std::string> m_localChat;            // ...the ones only for this computer
    bool        m_inStudio = false;
    std::string m_jobId;
    std::deque<double> m_systemChatAt;               // when the last ones were sent (the limit)
    // MessagingService (see msgPublish).
    enum class MsgMode { Unknown, Asking, Local, Online };
    struct MsgOut { int ticket = 0; std::string topic; nlohmann::json data; };
    void msgStep();                                  // every frame: ask for / read new messages
    void msgSync();                                  // online: find out where the game's messages are up to
    void msgSend(const MsgOut& m);
    std::filesystem::path msgFolder() const;
    MsgMode     m_msgMode = MsgMode::Unknown;
    std::map<std::string, double> m_msgTopics;       // subscribed topic -> since when (unix seconds)
    std::vector<MsgIn>  m_msgIn;                     // arrived, for the scripts
    std::vector<MsgOut> m_msgQueue;                  // waiting while we ask the server
    std::map<int, std::string> m_msgDone;            // ticket -> error ("" = sent)
    std::vector<double> m_msgSentAt;                 // the rate limit
    std::set<std::string> m_msgSeen;                 // local message files already read
    std::string m_msgToken;                          // this engine's part of local file names
    long long   m_msgAfter = -1, m_msgCount = 0;
    int         m_msgNext = 1;
    bool        m_msgPolling = false;
    double      m_msgNextPoll = 0.0, m_msgPruned = 0.0;
    std::filesystem::path saveFile() const;
    struct Waiting {
        int        ref;
        lua_State* co;
        double     wakeAt;
        double     since;
        int        startArgs;   // >= 0: not started yet (task.delay), else a wait()
        uint64_t   owner = 0;   // the Script that started this thread
    };
    struct Connection {
        SignalKind kind;
        uint64_t   id;
        int        fnRef     = -2;       // LUA_NOREF
        int        threadRef = -2;       // for :Wait()
        lua_State* waiter    = nullptr;
        bool       once      = false;
        bool       alive     = true;
        uint64_t   owner     = 0;
    };

    static void debugHook(lua_State* L, lua_Debug* ar);
    bool debugShouldPause(lua_State* L, lua_Debug* ar);
    int debugStackDepth(lua_State* L) const;
    void debugResume(int mode);   // 0 continue, 1 into, 2 over, 3 out
    void debugRefresh();
    void debugForget();
    void openLibraries();
    void runScript(SceneNode* script);
    void fire(SignalKind kind, uint64_t id, const std::function<int(lua_State*)>& pushArgs);
    void reportError(lua_State* co);

    Scene*     m_scene;
    const Physics* m_physics = nullptr;
    lua_State* m_L = nullptr;
    double     m_time = 0.0;
    double     m_resumeStart = 0.0;
    int        m_depth = 0;
    bool       m_history = false;
    uint64_t   m_current = 0;              // the Script whose code is running right now
    // Lua Debugger
    std::set<std::pair<uint64_t, int>> m_debugBreakpoints;
    bool       m_debugEnabled = false, m_debugPaused = false;
    lua_State* m_debugThread = nullptr;       // the paused coroutine
    lua_State* m_debugStepThread = nullptr;   // the coroutine a step follows
    int        m_debugRef = -2 /* LUA_NOREF */, m_debugLine = 0, m_debugMode = 0, m_debugStepDepth = 0, m_debugPauses = 0;
    uint64_t   m_debugScript = 0, m_debugOwner = 0;
    std::string m_debugSource, m_debugReason, m_debugCantPause;
    std::vector<lua_State*> m_resumeStack;    // coroutines resume() is running, innermost last
    // Live Profiler: which script each coroutine belongs to, and the time its code runs
    // (its own time: code it starts in another script counts for that one).
    std::unordered_map<lua_State*, std::string> m_profName;
    struct ProfRun { double start; double inner; };
    std::vector<ProfRun> m_profStack;
    std::string profNameOf(lua_State* co, int nargs);
    std::unordered_set<uint64_t> m_stopped;

    std::vector<Waiting>                    m_waiting;
    std::vector<Connection>                 m_conns;
    std::vector<std::unique_ptr<SceneNode>> m_detached;
    GuiState                                m_gui;
    std::string                             m_playerName = "Player";
    bool                                    m_noLocalPlayer = false;
    bool m_padSeen = false;   // a controller was plugged in (UserInputService.GamepadEnabled)
    VrPose m_vr;
    bool m_vrSeen = false;    // VRService.VREnabled, as the scripts last heard it

    // ContextActionService (ScriptActions.cpp)
    friend struct ActionLua;
    struct ActionBinding {
        std::string name;
        int         fnRef = -2;
        bool        touchButton = false;
        std::vector<std::string> inputs;   // KeyCode / UserInputType names
        int         priority = 2000;       // Enum.ContextActionPriority.Default
        uint64_t    seq = 0;               // newer wins a tie
        uint64_t    owner = 0;             // the LocalScript that bound it
        ActionButton button;
    };
    void openActions();                                  // the Lua side
    bool routeInput(const std::string& key, const std::string& keyCode, const std::string& inputType,
                    const char* state, glm::vec2 position);
    void unbindAction(const std::string& name, bool cancel);
    void forgetActions(const std::unordered_set<uint64_t>& owners);   // their scripts stopped
    std::string callAction(uint64_t seq, const char* state, const std::string& keyCode,
                           const std::string& inputType, glm::vec2 position);
    ActionBinding* findAction(const std::string& name);
    ActionBinding* actionBySeq(uint64_t seq);
    void updateActions();                                // keys / mouse let go while nobody looked
    std::vector<ActionBinding>                 m_actions;
    uint64_t                                   m_actionSeq = 0;
    struct Held { std::string keyCode, inputType; std::vector<uint64_t> actions; };
    std::map<std::string, Held>                m_holders;    // input -> the actions that got its Begin
    std::set<std::string>                      m_sunk;       // inputs an action sank (until let go)
    bool                                       m_mouseHeld[3] = {false, false, false};   // MouseButton1 / 2 / 3
    struct TestInput { std::string kind, name; bool down; };
    std::vector<TestInput>                     m_testInputs;
    bool                                       m_testClick = false;
};
