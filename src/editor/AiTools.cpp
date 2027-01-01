// Studio's AI tools (see AiTools.h): what each one is for, written for an AI that
// has never seen Guts and Bolts before, and the guide it reads first. The tools
// themselves run in AiToolsRun.cpp.
#include "AiTools.h"

#include "Version.h"

#include <map>
#include <string>
#include <vector>

using nlohmann::json;

namespace {

json schema(json props, std::vector<std::string> required) {
    return {{"type", "object"}, {"properties", std::move(props)}, {"required", required}, {"additionalProperties", false}};
}
const json kObject = {{"type", "string"},
                      {"description", "Which object. Best: its object_id like \"#42\" (stable, never ambiguous; every tool "
                                      "returns them). Also works: a path that starts with a service, like \"Workspace.Castle.Door\", "
                                      "\"StarterPack.Sword\", \"ServerScriptService.Main\" or \"game.ReplicatedStorage.Events\"."}};
// Where something goes: an object, or a service.
const json kParent = {{"type", "string"},
                      {"description", "Where it goes: an object (\"#42\" or a path) or a service: Workspace, ReplicatedFirst, "
                                      "ReplicatedStorage, ServerScriptService, ServerStorage, StarterGui, StarterPack, StarterPlayer, "
                                      "StarterPlayer.StarterPlayerScripts, StarterPlayer.StarterCharacterScripts, Teams, SoundService, "
                                      "Chat, TextChatService. A service's folder is made the first time something goes in it."}};
// Which play session's Output lines (get_output / get_errors).
const json kRun = {{"type", {"string", "integer"}},
                   {"description", "Which play session: \"all\" (default), \"latest\" (the newest playtest, running or "
                                   "finished: use this to ignore old errors), \"current\" (the running one), \"editing\" "
                                   "(lines from outside playtests) or a run number. Every line says its run (0 = editing)."}};

// How risky a tool is (spec: none < low < medium < high < critical).
enum class Risk { None, Low, Medium, High, Critical };
const char* riskName(Risk r) {
    switch (r) {
        case Risk::None: return "none";
        case Risk::Low: return "low";
        case Risk::Medium: return "medium";
        case Risk::High: return "high";
        default: return "critical";
    }
}

// One tool's description, in the same sections for every tool so an AI knows
// where to look: what it does, when (and when not) to pick it, what goes in and
// comes out, what must be true before and after, and what usually comes next.
struct Doc {
    const char* purpose;
    const char* use;        // user intents and phrases that mean this tool
    const char* dont;       // when another tool is the right one
    const char* inputs;
    const char* output;
    const char* before;     // preconditions
    const char* after;      // postconditions / side effects
    const char* workflow;   // what usually comes before and after
    const char* examples;   // requests that should pick this tool
};

struct Tool {
    const char* name;
    const char* title;
    const char* domain;     // SCENE, OBJECTS, SCRIPTING, RUNTIME, DEBUG, VIEW, HISTORY
    bool        readOnly;
    bool        destructive;
    bool        idempotent;
    Risk        risk;
    Doc         doc;
    json        input;
};

std::string describe(const Tool& t) {
    std::string s = t.doc.purpose;
    auto add = [&](const char* label, const char* text) {
        if (text && *text) s += std::string("\n\n") + label + ": " + text;
    };
    add("WHEN TO USE", t.doc.use);
    add("DO NOT USE", t.doc.dont);
    add("INPUTS", t.doc.inputs);
    add("OUTPUT", t.doc.output);
    add("PRECONDITIONS", t.doc.before);
    add("POSTCONDITIONS", t.doc.after);
    add("COMMON WORKFLOW", t.doc.workflow);
    add("EXAMPLES", t.doc.examples);
    s += std::string("\n\nDOMAIN: ") + t.domain + ". " + (t.readOnly ? "READ-ONLY (changes nothing)" : "CHANGES THE GAME") +
         (t.destructive ? ", DESTRUCTIVE" : "") + ". RISK: " + riskName(t.risk) + ".";
    return s;
}

const std::vector<Tool>& tools() {
    static const std::vector<Tool> all = {
        // ----------------------------------------------------------------- DOCS
        {"get_engine_info", "Learn how Guts and Bolts works", "DOCS", true, false, true, Risk::None,
         {"Reference about the engine itself: what Guts and Bolts is and what these tools can do (capabilities, a "
          "machine-readable manifest of what is and isn't supported), the concept dictionary (objects, classes, "
          "parts, scripts, physics, navigation, editor vs runtime), the coordinate system (axes, units, rotations), "
          "common multi-step workflows, and every class insert_object can make. The same text is in the MCP "
          "resources gutsbolts://capabilities, gutsbolts://concepts, gutsbolts://coordinates, gutsbolts://workflows "
          "and gutsbolts://classes.",
          "At the start of a session if you don't know the engine; before positioning or rotating things "
          "(coordinates); before promising a feature (capabilities); when unsure which class to insert (classes) "
          "or which tools to chain (workflows).",
          "To see the person's actual game use get_game_tree / get_object: this tool describes the engine, not the game.",
          "topic (required: overview, capabilities, concepts, coordinates, workflows, examples, classes, sounds or all). "
          "sounds lists every built-in sound name (whistle, crowd, cheer, applause, explosion...) and how to play them.",
          "{topic, text} (capabilities also has `manifest`, classes also has `classes`, sounds also has `sounds`: [{name, what, recorded}]).",
          "None.", "Nothing changes.",
          "get_engine_info -> get_game_tree -> plan -> act.",
          "\"Can Guts and Bolts do ragdolls?\" \"Which way is up?\" \"What can I insert?\""},
         schema({{"topic", {{"type", "string"}, {"enum", {"overview", "capabilities", "concepts", "coordinates", "workflows", "examples", "classes", "sounds", "all"}}}}}, {"topic"})},

        // ---------------------------------------------------------------- SCENE
        {"get_game_tree", "Show the game's object tree", "SCENE", true, false, true, Risk::None,
         {"Lists the objects in the game as an indented tree: name, class and object_id (#number) for each. With no "
          "root it shows EVERY service like Studio's Explorer: Workspace, Players, Lighting, ReplicatedFirst, "
          "ReplicatedStorage, ServerScriptService, ServerStorage, StarterGui, StarterPack, StarterPlayer (with "
          "StarterPlayerScripts and StarterCharacterScripts), Teams, SoundService, Chat, TextChatService (empty ones say so). "
          "This is the real, current content of the game; never guess what is in it.",
          "Start of almost every task. \"What's in the game/scene?\", \"show me the map\", \"what objects are there\", "
          "\"find the door\" (when you don't know its name yet), before creating something to see where it should go.",
          "To read one object's properties use get_object. To search by name or class across a big game use find_objects.",
          "root (optional object or service, e.g. \"StarterPack\"; default the whole game); depth (optional, levels to show, default 4).",
          "{tree: indented text, object_count, truncated, services: [{name, class, object_id, child_count, can_insert}]}. "
          "Deeper levels are summarised as \"... N more inside\".",
          "None.", "Nothing changes.",
          "get_game_tree -> get_object / find_objects -> (change something) -> get_object to verify.",
          "\"What is in my game?\" \"Is there a spawn point?\" \"What tools does everyone start with?\" (root StarterPack)"},
         schema({{"root", kObject}, {"depth", {{"type", "integer"}, {"minimum", 0}, {"description", "How many levels deep (default 4)"}}}}, {})},
        {"find_objects", "Search for objects", "SCENE", true, false, true, Risk::None,
         {"Searches the whole game (or one part of it) for objects by name, class and/or tag, and returns their object_ids. "
          "Use the returned object_id in later calls: names can repeat, ids never do.",
          "\"Find all the barrels\", \"where are the scripts\", \"which parts are red/unanchored\" (find, then get_object), "
          "\"locate the enemy model\", any time you need the id of something you know by name.",
          "To see the overall layout use get_game_tree. To read one object's details use get_object.",
          "name (optional, case-insensitive text the name contains); class (optional, exact class like Part, Model, Script, "
          "PointLight, TextLabel); tag (optional, a CollectionService tag); under (optional object to search inside); "
          "limit (optional, default 50, max 500). Give at least one of name / class / tag.",
          "{matches: [{object_id, name, class, path}], count, truncated}. Searches every service, not just the Workspace.",
          "None.", "Nothing changes.",
          "find_objects -> get_object / diagnose_object -> set_property ...",
          "\"Find every part called Barrel.\" \"List all LocalScripts.\" \"Which objects are tagged Enemy?\""},
         schema({{"name", {{"type", "string"}}}, {"class", {{"type", "string"}}}, {"tag", {{"type", "string"}}}, {"under", kObject},
                 {"limit", {{"type", "integer"}, {"minimum", 1}, {"maximum", 500}}}}, {})},
        {"insert_object", "Create an object", "SCENE", false, false, false, Risk::Low,
         {"Creates a NEW object in the game and returns its object_id. kind is a class or a ready-made thing: Part, Sphere, "
          "Cylinder, Model, Folder, Script, LocalScript, ModuleScript, PointLight, SpotLight, SurfaceLight, Sound, SoundGroup, "
          "ReverbSoundEffect/EchoSoundEffect/EqualizerSoundEffect/... (inside a Sound or SoundGroup), SpawnLocation, "
          "TrussPart, Seat, Water, WaterSource, Attachment, ProximityPrompt, ClickDetector, Highlight, Trail, Beam, ParticleEmitter, Fire, Smoke, "
          "Sparkles, Tool, Decal, Rig, "
          "Sky, ColorCorrectionEffect, SunRaysEffect, DepthOfFieldEffect, BloomEffect, BlurEffect (these always go in Lighting), "
          "RemoteEvent, RemoteFunction, IntValue/NumberValue/StringValue/BoolValue, ScreenGui, Frame, TextLabel, TextButton, "
          "TextBox, ImageLabel, ScrollingFrame, BillboardGui, SurfaceGui, UICorner, UIStroke, UIListLayout, UIGradient, UIScale, "
          "UIAspectRatioConstraint, ViewportFrame, Camera, WorldModel, BodyVelocity, "
          "AlignPosition, VectorForce..., and ready-made things by name: \"Kill Brick\", \"Coin\", \"Jump Pad\", \"Exploding Barrel\", "
          "\"NPC\" (a plain character for scripts to walk and animate), \"Zombie\" (chases players), \"Moving Platform\", \"Lamp Post\", \"Blaster\" (a working gun)... (the same list as Studio's Insert Object window). It only creates the object: "
          "it does not position it, colour it or give it behaviour.",
          "\"Create/add/spawn/place/insert/make a part (cube, ball, light, sound, button, script holder...)\".",
          "To change something that already exists, find it (get_game_tree / find_objects) and use set_property. "
          "For a script with code in it, create_script does both steps at once.",
          "kind (required, see above; Team goes in Teams by itself); parent (optional object or service, default "
          "Workspace: e.g. a Tool in \"StarterPack\", a Script in \"ServerScriptService\", a ScreenGui in \"StarterGui\", "
          "a LocalScript in \"StarterPlayer.StarterPlayerScripts\", templates in \"ReplicatedStorage\" / \"ServerStorage\", "
          "a Sound in \"SoundService\"); name (optional).",
          "{object_id, name, class, path, parent_id, resulting_state: the new object's key properties (Lua names)}. An "
          "unknown kind fails with UNKNOWN_CLASS and error.valid_choices (every kind) / did_you_mean.",
          "parent, if given, must exist (services are made on demand). Lighting and Players can't hold objects. Scripts "
          "and character parts can't hold new objects, except that scripts can go in StarterPlayer.StarterCharacterScripts "
          "(the character).",
          "The object exists, is selected in Studio, and has the class defaults (parts: anchored, 2x1x1 near the camera).",
          "insert_object -> set_property (Position, Size, Color, Anchored...) -> get_object to verify.",
          "\"Add a red ball.\" \"Put a light in the lamp.\" \"Make a button on the screen.\""},
         schema({{"kind", {{"type", "string"}}}, {"parent", kParent}, {"name", {{"type", "string"}}}}, {"kind"})},
        {"delete_object", "Delete an object", "SCENE", false, true, false, Risk::High,
         {"Deletes one object AND everything inside it. Can be undone with undo, but only while Studio stays open.",
          "Only when the person clearly asked to delete/remove/destroy/get rid of that specific thing.",
          "Never to \"clean up\" things that look unused or badly named, never to replace something (change it with "
          "set_property instead), never on a guess. If the request is ambiguous (\"remove the trees\" when there are "
          "many), ask first or list what you would delete.",
          "object (required).",
          "{deleted: {object_id, name, class}, affected_ids: it and everything inside it}.",
          "The object exists (inspect it first with get_object to be sure it's the right one). Workspace itself can't be deleted.",
          "The object and its descendants are gone. Scripts referring to it by name will no longer find it.",
          "find_objects / get_object (confirm) -> delete_object -> get_game_tree to verify.",
          "\"Delete the old wall.\" \"Remove Part #57.\""},
         schema({{"object", kObject}}, {"object"})},

        // -------------------------------------------------------------- OBJECTS
        {"get_object", "Read an object's properties", "OBJECTS", true, false, true, Risk::None,
         {"Returns everything about one object: object_id, class, path, parent, children, and its properties under the "
          "SAME names scripts use (Position, Size, Color, Material, Anchored, CanCollide, Transparency, BackgroundColor3, "
          "Text...), read from the engine; plus attributes and tags. set_property takes these names back. While "
          "playtesting it also has runtime values (velocity, spin) under \"runtime\". object \"Lighting\" gives the "
          "Lighting service's settings (ClockTime, Brightness, FogEnabled, Ambient...).",
          "Before changing an unfamiliar object, to answer \"what colour/size/where is X\", to check why something "
          "doesn't work, and AFTER a change to verify it took effect.",
          "To list many objects use get_game_tree / find_objects. For a ready-made list of likely problems use diagnose_object.",
          "object (required).",
          "{object_id, name, class, path, parent_id, children: [{object_id, name, class}], properties: {LuaName: value}, "
          "attributes?, tags?, saved_fields (how the file stores it, internal names), runtime?}. Values: numbers, booleans, "
          "text, [x, y, z] (Vector3 / Color3 0-1), [[xScale, xOffset], [yScale, yOffset]] (UDim2), \"#id\" (an object).",
          "The object exists.", "Nothing changes.",
          "find_objects -> get_object -> set_property -> get_object.",
          "\"How big is the platform?\" \"Is the door anchored?\" \"What's inside the Tool?\""},
         schema({{"object", kObject}}, {"object"})},
        {"set_property", "Change one property", "OBJECTS", false, false, true, Risk::Low,
         {"Changes ONE property of an existing object, exactly like a script would (obj.Property = value), then reads it "
          "back so you can see the value the engine really has. Property names are the ones scripts use (the same as "
          "get_object's properties); other spellings of the same name (can_collide, cancollide) are accepted and "
          "corrected. Common properties: Position [x,y,z], Size [x,y,z], Orientation [x,y,z] (degrees), Color [r,g,b] "
          "(0-1 each), Transparency (0-1), Anchored (false = falls with gravity in play), CanCollide, CollisionGroup (a registered group's name), Material (\"Plastic\", "
          "\"SmoothPlastic\", \"Metal\", \"DiamondPlate\", \"Foil\", \"Neon\", \"Wood\", \"Glass\", \"Ice\", \"Concrete\", "
          "\"Brick\", \"Cobblestone\", \"Slate\", \"Granite\", \"Marble\", \"Sand\", \"Grass\", \"Fabric\"; Enum.Material.Neon "
          "works too), Name, Parent (an object or a service like \"StarterPack\"), Enabled, Brightness, Range, Text, "
          "Visible... object \"Lighting\" changes the Lighting service (ClockTime, Brightness, FogEnabled, FogDensity, "
          "FogColor, Ambient, SunColor, GlobalShadows, Weather \"Clear\"/\"Rain\"/\"Snow\"/\"Storm\"/\"Supercell\"/\"Fog\"/\"Blizzard\"/\"Sandstorm\", WeatherIntensity 0-1, CloudType \"Auto\"/\"Cumulus\"/\"Stratus\"/\"Cumulonimbus\"/\"Supercell\", SevereWeather). Setting a script's Source is passed on to edit_script.",
          "\"Move/resize/recolour/rename X\", \"make it red/glow/see-through\", \"make it fall\" (Anchored false), "
          "\"make it solid / walk-through\" (CanCollide), \"put X inside Y\" (Parent).",
          "To create something new use insert_object. To change a script's code use edit_script. To change many objects "
          "at once, use find_and_change.",
          "object (required, or \"Lighting\"); property (required, the name scripts use); value (required: number, "
          "true/false, text, [x, y, z] for Vector3 / Color3, [x, y] Vector2, [[xs, xo], [ys, yo]] or [xs, xo, ys, yo] UDim2, "
          "\"#id\" or a path for object properties like Parent / Adornee / Part0 / Attachment0).",
          "{object_id, changed_properties: {Property: {requested, now}}, resulting_state}. `now` is read back from the "
          "engine (same value format as get_object). A corrected name is noted in warnings.",
          "The object exists and has that property. A wrong name fails with UNKNOWN_PROPERTY, a wrong enum value with "
          "INVALID_ENUM_VALUE; both list error.valid_choices.",
          "The property is changed (undoable). Physics changes (Anchored...) only show their effect while playtesting.",
          "get_object -> set_property -> get_object / screenshot.",
          "\"Make the floor blue.\" \"Move the coin 5 units up.\" \"Let the crate fall.\""},
         schema({{"object", kObject}, {"property", {{"type", "string"}, {"description", "The name scripts use (Position, CanCollide...)"}}},
                 {"value", {{"description", "number, boolean, string, [x, y, z], [x, y], UDim2 [[xs, xo], [ys, yo]], or an object (\"#42\")"}}}},
                {"object", "property", "value"})},
        {"find_and_change", "Find many objects and change them all", "OBJECTS", false, false, false, Risk::Medium,
         {"Studio's Find and Change: finds every object that matches (kind, name, tags, and a rule on a property's value) "
          "and, optionally, changes one property on all of them at once: set it, add to it or multiply it, or add / remove a "
          "tag. Values are read and set exactly like a script would (the same property names). Without apply it only "
          "previews: each match with its value now and what it would become. With apply it changes them all as ONE undo step.",
          "\"Make every light dimmer\", \"all the crates 50% heavier\", \"turn off CanCollide on every part tagged Ghost\", "
          "\"which parts are lighter than 2?\", \"tag every coin\".",
          "One object: set_property. Finding by name only: find_objects.",
          "kind (class name, IsA: \"BasePart\" = any part; empty = any), name_contains, has_tag, not_tag, "
          "where {property, op: = | is not | < | > | <= | >= | contains, value}, change {property, op: \"Set to\" | \"Add\" | "
          "\"Multiply by\" | \"Add tag\" | \"Remove tag\", value}, apply (default false = preview), inside_selection. "
          "Values are text the way the window takes them: 1.5, true, Neon, \"1, 2, 3\" (Vector3), \"255, 0, 0\" (Color3 0-255).",
          "{count, changed (with apply), results: [{object_id, name, now, becomes, error?}] (first 200)}.",
          "Not playtesting when applying.",
          "Preview: nothing changes. Apply: every match is changed (one Ctrl+Z / undo puts all of them back).",
          "find_and_change (preview) -> find_and_change apply -> get_object / screenshot.",
          "\"Make every PointLight half as bright.\" \"Unanchor all the parts in the Tower model.\""},
         schema({{"kind", {{"type", "string"}}}, {"name_contains", {{"type", "string"}}}, {"has_tag", {{"type", "string"}}},
                 {"not_tag", {{"type", "string"}}},
                 {"where", {{"type", "object"}, {"properties", {{"property", {{"type", "string"}}}, {"op", {{"type", "string"}}},
                                                                 {"value", {{"type", "string"}}}}}}},
                 {"change", {{"type", "object"}, {"properties", {{"property", {{"type", "string"}}}, {"op", {{"type", "string"}}},
                                                                  {"value", {{"type", "string"}}}}}}},
                 {"apply", {{"type", "boolean"}}}, {"inside_selection", {{"type", "boolean"}}}}, {})},
        {"select", "Select objects in Studio", "OBJECTS", false, false, true, Risk::None,
         {"Selects objects in Studio so the person can see them highlighted (or clears the selection). Doesn't change the game.",
          "\"Show me which one\", \"select the doors\", pointing the person at what you changed.",
          "Selection is only for the person; other tools never need it.",
          "objects (optional list of objects; empty or missing clears the selection).",
          "{selected: [object_id...], missing: [refs not found]}.", "None.", "The Studio selection changes; the game doesn't.",
          "find_objects -> select.", "\"Highlight the parts you just made.\""},
         schema({{"objects", {{"type", "array"}, {"items", kObject}}}}, {})},

        // ------------------------------------------------------------ SCRIPTING
        {"create_script", "Create a script with code", "SCRIPTING", false, false, false, Risk::Medium,
         {"Creates a Script, LocalScript or ModuleScript containing the Lua source you give. Script = runs on the game's "
          "server when the game starts. LocalScript = runs on each player's own computer (UI, input, camera; talks to "
          "Scripts with RemoteEvents). ModuleScript = only runs when require()d.",
          "When behaviour is needed that the engine's built-in objects and properties can't give (game rules, "
          "scoring, doors that open, enemies that chase), or when the person asks for a script.",
          "Don't write a script for things a property or built-in object already does (falling: Anchored = false; "
          "glowing: Material Neon or a PointLight; a sound: a Sound object). To change an existing script use edit_script.",
          "source (required, Lua 5.4; Luau `+=`, `continue`, type annotations and `{x}` strings work too); parent (optional "
          "object or service, default Workspace; `script.Parent` is this object. Game rules: \"ServerScriptService\"; per-player "
          "LocalScripts: \"StarterPlayer.StarterPlayerScripts\"; in every character: \"StarterPlayer.StarterCharacterScripts\"; "
          "UI code: inside the ScreenGui); name (optional); type (Script, LocalScript or ModuleScript).",
          "{object_id, name, class, parent_id, syntax: {ok, error?}}. A syntax error is reported but the script is still made.",
          "parent exists.", "The script exists. It does NOT run until a playtest starts (or the game is played).",
          "create_script -> diagnose_object (syntax) -> playtest start -> get_errors / get_output -> fix with edit_script -> playtest stop.",
          "\"Make the door open when touched.\" \"Add a score leaderboard.\""},
         schema({{"parent", kParent}, {"name", {{"type", "string"}}}, {"source", {{"type", "string"}}},
                 {"type", {{"type", "string"}, {"enum", {"Script", "LocalScript", "ModuleScript"}}}}}, {"source"})},
        {"visual_script", "Make a script from blocks (Visual Scripting)", "SCRIPTING", false, false, false, Risk::Medium,
         {"Visual Scripting: a Script made by connecting blocks (\"When touched\" -> \"If it's a player\" -> \"Give points\"). "
          "The blocks are saved in the script's code and turn into normal Lua; the person can change them in VIEW > Blocks. "
          "blocks: the list of blocks with their fields and ways out. write: makes (or changes) a block script from a graph. "
          "read: a block script's graph, its Lua and any problems.",
          "When the person asks for blocks or Visual Scripting, or to make a script they can change without code.",
          "For normal code use create_script / edit_script. Don't edit a block script's code with edit_script: the next change to its blocks writes over it.",
          "action (blocks, write, read); object (write: the block script to change, or leave out to make one; read: required); "
          "parent and name (write, new script: where it goes; script.Parent is that object); graph (write: "
          "{nodes: [{id (number), type, x, y, f: {field: text}}], links: [{from: id, pin: \"next\"/\"then\"/\"else\"/\"do\", to: id}]}). "
          "A chain starts at an event block and follows its links. Targets: \"this\", \"other\", \"character\" or \"path:Workspace.Door\".",
          "blocks: {blocks: [...]}. write/read: {object_id, lua, problems: [..], edited (read: its code was changed by hand)}.",
          "write: the object (if given) is a block script.", "write: the script's code is replaced by the blocks' code.",
          "visual_script blocks -> visual_script write -> playtest start -> get_output -> visual_script write (fix).",
          "\"Make a block script that gives a coin when you touch the part.\""},
         schema({{"action", {{"type", "string"}, {"enum", {"blocks", "write", "read"}}}}, {"object", kObject}, {"parent", kParent},
                 {"name", {{"type", "string"}}}, {"graph", {{"type", "object"}}}}, {"action"})},
        {"generate_level", "Make a level from a seed (dungeon or obby)", "OBJECTS", false, false, false, Risk::Medium,
         {"Procedural levels: makes a Dungeon (rooms joined by corridors, crates, coins) or an Obby (platforms to jump along, "
          "lava underneath) from rules and a seed; the same seed always makes the same level. Each level is checked: everything "
          "fitted, nothing inside anything else, and a robot (the navmesh) found a way from the spawn to the goal.",
          "When the person asks for a level, dungeon, maze of rooms or obby to be made for them.",
          "For one object use insert_object. Not for terrain hills (use run_lua with Terrain:Generate).",
          "style (Dungeon or Obby); seed (number, default 1); count (rooms or platforms, default 8); room_min / room_max (studs); "
          "wall_height; props (crates); coins; tries (try this many seeds from `seed` and keep the first that passes, default 1); "
          "dry_run (only check, make nothing); at ([x, y, z], default next to everything); replace (an earlier level to take away).",
          "{ok, seed, tried: [{seed, ok, problems, route: {status, length, jumps}}], object_id, at, spawn, goal, parts}.",
          "None.", "Unless dry_run, a Model called DungeonLevel / ObbyLevel is in Workspace (one Ctrl+Z takes it away).",
          "generate_level {tries: 20} -> playtest start -> get_output (the Goal prints who reached it).",
          "\"Make me a dungeon with 10 rooms.\" \"Make an obby with 30 platforms.\""},
         schema({{"style", {{"type", "string"}, {"enum", {"Dungeon", "Obby"}}}}, {"seed", {{"type", "integer"}, {"minimum", 0}}},
                 {"count", {{"type", "integer"}, {"minimum", 2}, {"maximum", 60}}}, {"room_min", {{"type", "integer"}}},
                 {"room_max", {{"type", "integer"}}}, {"wall_height", {{"type", "number"}}}, {"props", {{"type", "boolean"}}},
                 {"coins", {{"type", "boolean"}}}, {"tries", {{"type", "integer"}, {"minimum", 1}, {"maximum", 50}}},
                 {"dry_run", {{"type", "boolean"}}}, {"at", {{"type", "array"}, {"items", {{"type", "number"}}}}},
                 {"replace", kObject}}, {})},
        {"read_script", "Read a script's code", "SCRIPTING", true, false, true, Risk::None,
         {"Returns the Lua source of a Script, LocalScript or ModuleScript.",
          "Before editing a script, when asked what a script does, when debugging an error that names a script.",
          "For non-script objects use get_object.",
          "object (required, a script).", "{object_id, class, source, lines}.", "The object is a script.", "Nothing changes.",
          "read_script -> edit_script -> diagnose_object.", "\"What does the KillBrick script do?\""},
         schema({{"object", kObject}}, {"object"})},
        {"edit_script", "Change a script's code", "SCRIPTING", false, false, false, Risk::Medium,
         {"Changes a script's code: replaces the text `old` with `new` (old must appear exactly once), or replaces "
          "the whole script with `source`. Checks the result for Lua syntax errors.",
          "Fixing a script error, changing what a script does, adding a feature to an existing script.",
          "To make a new script use create_script. Don't rewrite a whole script with `source` when a small `old`/`new` edit will do. "
          "This (not set_property Source) is how a script's code is changed.",
          "object (required, a script); old + new (exact text swap) OR source (whole new code).",
          "{object_id, syntax: {ok, error?}}.",
          "The object is a script; `old` is copied exactly from read_script (spaces and line breaks matter).",
          "The script's source is changed (undoable). A running playtest keeps the old code until it is restarted.",
          "read_script -> edit_script -> playtest -> get_errors.", "\"Make the lava do 50 damage instead of 100.\""},
         schema({{"object", kObject}, {"old", {{"type", "string"}}}, {"new", {{"type", "string"}}},
                 {"source", {{"type", "string"}}}}, {"object"})},
        {"run_lua", "Run Lua now (Command Bar)", "SCRIPTING", false, false, false, Risk::Medium,
         {"Runs Lua code in Studio right now, like the Command Bar. Outside a playtest it changes the saved game "
          "(build things); during a playtest it runs inside the running game (runtime only: thrown away on stop). "
          "The full Roblox-style API is there: Instance.new, workspace, game:GetService, Effects, PathfindingService...",
          "Building or changing many things at once (a staircase, a grid of coins, recolour every part), reading values "
          "no other tool gives, testing something during a playtest.",
          "For one property use set_property; for one object use insert_object (they verify and report ids for you). "
          "Don't use it to fake physics or movement by teleporting parts every frame: use Anchored = false, forces and "
          "the engine's own systems.",
          "code (required, Lua 5.4; Luau syntax works too); side (server (default) or client: during a playtest, run it as "
          "the player, with LocalPlayer, PlayerGui, UserInputService and workspace.CurrentCamera); wait (seconds 0-60 to "
          "keep collecting prints from code that waits: task.wait, events, tweens. Left out during a playtest, code that "
          "waits is followed until it goes quiet for 1.5 s, at most 10 s).",
          "{output: what it printed (also later prints, while it waits), errors: [...], waited_seconds?}. print() whatever "
          "you need to know back (e.g. print(part:GetFullName())).",
          "None. Code that waits (wait(), events) only keeps running during a playtest. side client needs a playtest "
          "with a player (start, not simulate).",
          "Whatever the code did (undoable when not playtesting).",
          "run_lua -> get_game_tree / screenshot to verify. Playtest: run_lua {side: client, code: ...} to check the "
          "player's UI or camera.", "\"Build a 10-step staircase.\" \"Make every part in Trees green.\" "
          "\"Print the score every second for 3 seconds.\""},
         schema({{"code", {{"type", "string"}}}, {"side", {{"type", "string"}, {"enum", {"server", "client"}}}},
                 {"wait", {{"type", "number"}, {"minimum", 0}, {"maximum", 60}}}}, {"code"})},

        // -------------------------------------------------------------- RUNTIME
        {"playtest", "Start or stop a playtest", "RUNTIME", false, false, true, Risk::Medium,
         {"Starts or stops playtesting (Studio's Play / Run / Stop), or pauses it. While playing, scripts run, physics "
          "simulates (unanchored parts fall, explosions push) and a character walks around. Stopping puts the whole "
          "game back exactly how it was before Play.",
          "\"Test it\", \"run the game\", \"try it out\", \"play\", \"does it work?\", to see scripts or physics in action, "
          "and \"stop\" when you have seen enough.",
          "Don't keep a playtest running while you build: changes made during a playtest are lost when it stops.",
          "action (required): start (Play, with your character), simulate (Run: physics and scripts, no character), "
          "stop, pause (freeze physics and scripts), resume, step (move on one frame while paused).",
          "{playing, mode, paused}.",
          "None.", "start: the game is running. stop: the saved game is back exactly as before Play.",
          "playtest start -> get_output / get_errors / screenshot / get_object (runtime) -> playtest stop -> fix -> repeat.",
          "\"Play the game and tell me if the door works.\""},
         schema({{"action", {{"type", "string"}, {"enum", {"start", "simulate", "stop", "pause", "resume", "step"}}}}}, {"action"})},
        {"script_history", "See what scripts changed during a playtest", "DEBUG", false, false, false, Risk::None,
         {"Studio's Script History: while it records, playtests write down every property a script sets (the object, "
          "the value before and after, which script and which line did it) and every event that ran a script's function "
          "(Touched, Clicked, PlayerAdded... not Heartbeat). It keeps the newest 5000 entries, also after the playtest stops.",
          "\"Why did the door turn red?\", \"what changed my part?\", \"which script keeps moving this?\", \"did Touched fire?\".",
          "For printed text use get_output; for errors use get_errors.",
          "action: record (start recording), stop (stop recording), clear, read (default). read filters: object (only "
          "entries about it), script (name or path contains), kind (set | event), limit (newest first, default 50, max 500).",
          "{recording, total, entries: [{time, kind, object_id, object, script_id, script, line, what, before, after}]}.",
          "None.",
          "record / stop / clear only change the recording, never the game.",
          "script_history record -> playtest start -> (wait) -> script_history read -> read_script / edit_script.",
          "\"Something keeps making the lamp invisible: find out which script.\""},
         schema({{"action", {{"type", "string"}, {"enum", {"read", "record", "stop", "clear"}}}}, {"object", kObject},
                 {"script", {{"type", "string"}}}, {"kind", {{"type", "string"}, {"enum", {"set", "event"}}}},
                 {"limit", {{"type", "integer"}}}}, {})},
        {"compare_scenes", "Compare this game with another saved version, and merge", "HISTORY", false, false, false, Risk::Medium,
         {"Studio's Compare and Merge: lists what's different between the open game and another saved version of it, object "
          "by object (objects keep their id when saved, so renamed or moved ones are still matched): Added (only in the other), "
          "Removed (not in the other), Moved (position / rotation / parent) and Changed (with each property before and after), "
          "plus the game settings. With base (the version both started from) only the other version's changes are listed and "
          "objects both sides changed are conflicts. merge brings chosen differences into the open game.",
          "\"What changed since my backup?\", \"merge my friend's copy of the game into mine\", \"put back just the lamp from "
          "yesterday's save\".",
          "For undo use undo; for named save points in this session use checkpoint.",
          "action: save_copy (name: keeps the open game as <name> in the games folder, the open game stays as it is), "
          "compare (other: a saved game's name or a file path; base: optional, the same), merge (changes: indexes from "
          "compare; left out = every one that isn't a conflict).",
          "save_copy: {path}. compare: {added, removed, moved, changed, conflicts, changes: [{index, kind, object_id, name, "
          "path, class, fields: [{name, before, after}], conflict, why, inside}]}. merge: {done, problems}.",
          "merge: compare first; not during a playtest.",
          "merge changes the open game (one Ctrl+Z puts it back). save_copy writes a file in the games folder.",
          "compare_scenes save_copy -> (changes) -> compare_scenes compare {other} -> compare_scenes merge {changes: [0, 2]}.",
          "\"Bring the bridge back from my backup, but keep everything else.\""},
         schema({{"action", {{"type", "string"}, {"enum", {"save_copy", "compare", "merge"}}}}, {"name", {{"type", "string"}}},
                 {"other", {{"type", "string"}}}, {"base", {{"type", "string"}}},
                 {"changes", {{"type", "array"}, {"items", {{"type", "integer"}}}}}}, {"action"})},
        {"export_model", "Export the game or objects as a 3D model or Roblox file", "SCENE", false, false, true, Risk::Low,
         {"Studio's File > Export As: writes the whole game, or the objects you name (and everything inside them), as another "
          "type of file. 3D model files keep the shapes and colours (1 unit = 1 stud, Y up): obj (with a .mtl), fbx, glb, "
          "gltf (with a .bin), mesh (Roblox's own FileMesh, every part joined into one shape, colours baked onto the corners), "
          "stl (3D printing), ply, dae. Roblox files keep everything: rbxmx (a model), rbxlx (the whole game as a place).",
          "\"Export my castle as an FBX for Blender\", \"make an STL of this so I can 3D print it\", \"turn these parts into a "
          "Roblox .mesh\", \"save the game for Roblox Studio\".",
          "To add objects, use insert_object. To save the game itself, File > Save.",
          "format: obj | fbx | glb | gltf | mesh | stl | ply | dae | rbxmx | rbxlx. objects: object ids or paths (left out = the "
          "whole game). name: the file's name without the type (default: the object's or game's name). folder: where to "
          "write it (default: the games folder).",
          "{path, format, parts, triangles, bytes}.",
          "Something with a shape (parts, or Models with parts in them); not during a playtest.",
          "Writes (or replaces) the file; the game doesn't change.",
          "get_game_tree -> export_model {format: \"fbx\", objects: [\"#42\"]}.",
          "\"Export the car as a .glb.\""},
         schema({{"format", {{"type", "string"}, {"enum", {"obj", "fbx", "glb", "gltf", "mesh", "stl", "ply", "dae", "rbxmx", "rbxlx"}}}},
                 {"objects", {{"type", "array"}, {"items", kObject}}}, {"name", {{"type", "string"}}},
                 {"folder", {{"type", "string"}}}}, {"format"})},
        // ------------------------------------------------------------- MODELING
        {"edit_mesh", "Shape a part's mesh (model it, like Modeling mode)", "MODELING", false, false, false, Risk::Low,
         {"Reshapes a part's own mesh step by step with Studio's Modeling mode tools, so you can MAKE 3D things: hats, "
          "helmets, crowns, props. The part becomes a MeshPart. Works in studs from the part's middle (Y up, front = -Z). "
          "Every call is one undo step, and a call that fails changes nothing.",
          "\"Make me a top hat\", \"model a cowboy hat\", \"turn this cube into a crown\", \"make the top rounder\", \"pull "
          "the top out\", \"add a brim\", \"make a beanie with a pom-pom\".",
          "To move or resize the whole part, set_property Position / Size. To paint it, texture_mesh. To wear it, make_accessory.",
          "object: a Part or MeshPart. steps: a list, done in order. Each step is {op, select?, ...}:\n"
          "- start {shape: cube|cylinder|sphere|icosphere|cone|torus|capsule|plane|circle|grid, size?: [x,y,z] studs}: a fresh shape (throws the old mesh away).\n"
          "- add_shape {shape, position, size, rotation}: another shape joined into the same mesh (a pom-pom, a band, horns).\n"
          "- move {by: [x,y,z]}, scale {by: number or [x,y,z], pivot?: center|bottom|top|origin|[x,y,z]}, rotate {degrees: [x,y,z], pivot?}: the picked corners.\n"
          "- extrude {distance}: pull the picked faces out along their normal, building walls (distance 0 = a copy in place, ready to scale: that's how a brim is made).\n"
          "- inset {amount: 0-1}: a smaller face inside each picked face.\n"
          "- subdivide {times: 1-3}, smooth_subdivide {times: 1-3}: more faces (smooth_subdivide also rounds it off).\n"
          "- smooth {amount: 0-1, times}: round off the picked corners. delete: remove the picked faces. flip, fix_normals, merge_close {distance}.\n"
          "- shading {shading: smooth|flat}.\n"
          "select picks what a step changes: \"all\" (default), a side (\"top\", \"bottom\", \"left\", \"right\", \"front\", \"back\": "
          "faces facing that way), or {side?, spread? (degrees, default 45), faces?: [i], vertices?: [i], axis?: x|y|z (default y), "
          "from/to (0 = the mesh's lowest point, 1 = its highest; e.g. {from: 0.9, to: 1} = the top tenth) or min/max (studs)}. "
          "Everything given must match. extrude, inset and delete need whole faces picked.",
          "{object_id, vertices, faces, Size, Position, bounds_min, bounds_max, steps: [{op, picked_corners, picked_faces, vertices, faces}]}.",
          "A part that isn't part of the character; not during a playtest.",
          "The part's mesh and Size change (its box always wraps the new shape). Its texture keeps fitting the faces that stayed the same.",
          "insert_object Part -> edit_mesh (start, then shape it) -> screenshot -> edit_mesh to fix -> texture_mesh -> make_accessory.",
          "Sizes: the mannequin's head is about 0.6 studs wide and 0.6 tall, so a hat's crown is about 0.7-0.8 across (make_accessory says head_size). "
          "Top hat: [{op: \"start\", shape: \"cylinder\", size: [0.8, 0.75, 0.8]}, {op: \"extrude\", select: \"bottom\", distance: 0}, "
          "{op: \"scale\", select: \"bottom\", by: [1.7, 1, 1.7]}, {op: \"extrude\", select: \"bottom\", distance: 0.05}]. "
          "Cowboy hat: start cylinder, scale {select: {from: 0.95, to: 1}, by: [0.8, 1, 0.8]} (a narrower top), the same brim, then "
          "move {select: {axis: \"x\", min: 0.55}, by: [0, 0.12, 0]} and {select: {axis: \"x\", max: -0.55}, by: [0, 0.12, 0]} (the brim curls up at the sides). "
          "Beanie: start sphere, delete {select: {from: 0, to: 0.4}}, add_shape sphere for the pom-pom."},
         schema({{"object", kObject},
                 {"steps", {{"type", "array"}, {"maxItems", 64},
                            {"items", {{"type", "object"}, {"properties", {{"op", {{"type", "string"}, {"enum", {"start", "add_shape", "move", "scale",
                                       "rotate", "extrude", "inset", "subdivide", "smooth_subdivide", "smooth", "delete", "flip", "fix_normals",
                                       "merge_close", "shading"}}}}}}, {"required", {"op"}}}}}}}, {"object", "steps"})},
        {"texture_mesh", "Paint a texture for a mesh", "MODELING", false, false, false, Risk::Low,
         {"Makes a picture (texture) for a part and wraps it on: lays the mesh out flat (UV unwrap, like the UV Editor), "
          "paints a base colour, then layers of colours and patterns on the parts you pick, and saves it as a PNG in the "
          "games folder's textures folder. Patterns are worked out on the real 3D surface, so stripes go round a hat "
          "without breaking at the seams.",
          "\"Paint the hat black with a red band\", \"give it a checker pattern\", \"make it look like fabric / felt\", "
          "\"texture it\", \"make the brim a different colour\".",
          "For one plain colour on an ordinary part, set_property Color is enough. To change the shape, edit_mesh.",
          "object. color: the base ([r,g,b] 0-1, \"#rrggbb\" or a name like \"navy\"). layers: up to 16, painted in order, each "
          "{select (the same as edit_mesh's: a side, or {axis, from, to} for a band), color, pattern: solid|stripes|checker|dots|noise|gradient, "
          "color2 (the stripes' / dots' / noise's other colour, the gradient's end), scale (studs: one stripe + gap, one square...), "
          "axis (stripes and gradient, default y), amount (noise, 0-1)}. unwrap: auto (default: keep a good layout, else smart), "
          "smart, cube, cylinder, sphere, unwrap or keep. size: the picture's width in pixels (64-2048, default 512).",
          "{object_id, Texture, path, size, unwrap, faces, layers: [{layer, pattern, pixels}], warnings?}. A layer with 0 pixels picked nothing.",
          "A part (a plain one becomes a MeshPart first); not during a playtest.",
          "The part's Texture is the new picture (and its Color the base colour). Calling it again paints a new picture over the old one.",
          "edit_mesh -> texture_mesh -> screenshot -> texture_mesh again to adjust -> make_accessory.",
          "Top hat with a band: {color: \"black\", layers: [{select: {axis: \"y\", from: 0.15, to: 0.3}, color: \"dark red\"}]}. "
          "Felt: {color: \"brown\", layers: [{pattern: \"noise\", color: \"brown\", color2: \"tan\", scale: 0.2, amount: 0.3}]}."},
         schema({{"object", kObject}, {"color", {{"description", "[r, g, b] 0-1, \"#rrggbb\" or a colour name"}}},
                 {"layers", {{"type", "array"}, {"maxItems", 16}, {"items", {{"type", "object"}}}}},
                 {"unwrap", {{"type", "string"}, {"enum", {"auto", "keep", "smart", "cube", "cylinder", "sphere", "unwrap"}}}},
                 {"size", {{"type", "integer"}, {"minimum", 64}, {"maximum", 2048}}}}, {"object"})},
        {"make_accessory", "Make a part or model a hat (or other accessory)", "MODELING", false, false, false, Risk::Low,
         {"Turns what you made into an avatar accessory, the same as AVATAR > Accessories: puts it in a Model (if it's one part), "
          "adds the Accessory Mannequin if there isn't one, sits it on the mannequin (a hat comes down over the top of the head), "
          "saves that position on the Model and opens the Accessories window on it. Uploading it to the catalog stays the person's "
          "job: they press Upload there (it needs a signed-in Verified creator).",
          "\"Make it a hat\", \"save it as a hat\", \"put it on the mannequin\", \"turn this into hair / a face accessory\", "
          "\"move the hat down a bit\" (call it again with offset).",
          "Don't use it for gear (things held in the hand): that's a Tool. Never try to upload or sell it yourself.",
          "object: the part or Model. kind: hat (default), hair, faceacc, neck, shoulder, waist. name: the accessory's name. "
          "offset: [x, y, z] studs from the spot it picks (a hat: [0, -0.1, 0] sits it lower).",
          "{object_id, name, kind, placement, mannequin_id, head_size (the mannequin's head: compare it with bounds and "
          "edit_mesh scale the hat if it's far too big or small), bounds_min, bounds_max, next, warnings?}.",
          "Not during a playtest; not the character's own parts.",
          "The Model sits on the mannequin and has an AccessoryPlacement attribute (its saved position). The Accessories window is open on it.",
          "edit_mesh -> texture_mesh -> make_accessory -> screenshot -> make_accessory {offset} if it floats or sinks -> tell the person to press Upload.",
          "\"Make a red top hat\" -> insert_object Part -> edit_mesh (top hat steps) -> texture_mesh -> make_accessory {kind: \"hat\", name: \"Red Top Hat\"}."},
         schema({{"object", kObject}, {"kind", {{"type", "string"}, {"enum", {"hat", "hair", "faceacc", "neck", "shoulder", "waist"}}}},
                 {"name", {{"type", "string"}}},
                 {"offset", {{"type", "array"}, {"items", {{"type", "number"}}}, {"minItems", 3}, {"maxItems", 3}}}}, {"object"})},
        // ----------------------------------------------------------- GAME MAKING
        // (AiGameTools.cpp) Bigger building blocks so an AI can make a whole game, not one part at a time.
        {"build", "Build many parts at once (a map, a house, a bridge)", "GAME", false, false, false, Risk::Low,
         {"Makes up to 500 parts in ONE call and puts them together in a Model: give each part's shape, position, size, "
          "colour and material. A part can be repeated in a line (stairs, fences, rows of pillars) with `repeat`. Everything "
          "is checked BEFORE anything is made (a bad material or colour makes nothing), and the answer warns about parts "
          "sunk into each other, parts below the world and loose parts with nothing under them.",
          "Building any scenery or structure: \"build a castle / house / arena / bridge / city block / lobby\", a map for a "
          "game, walls around an area, stairs, platforms for an obby you design yourself.",
          "For one part use insert_object or create_physical_object. For ready-made gadgets (Kill Brick, Coin, Jump Pad...) "
          "use insert_object with their name. For hills and ground use terrain. For a random dungeon or obby use generate_level.",
          "parts (required): [{name, shape (Block, Ball or Cylinder; default Block), position [x, y, z] (the centre, world "
          "space), size [x, y, z], color ([r, g, b] 0-1 or 0-255, \"#rrggbb\" or a name like \"red\", \"dark green\"), "
          "material (Plastic, Wood, Brick, Concrete, Metal, Neon, Glass, Grass, Sand, Slate, Marble...), orientation [x, y, z] "
          "degrees, transparency, anchored (default true), can_collide (default true), tags [..] (CollectionService), "
          "repeat {count (2-100), step [dx, dy, dz] (how far each copy moves), size_step [dx, dy, dz] (optional growth)}}]. "
          "model (optional): the new Model's name (default \"Build\"). parent (optional): where the Model goes (default "
          "Workspace; ServerStorage or ReplicatedStorage for maps a script copies in later). into (optional): add the parts "
          "to an existing Model instead of making a new one. at (optional [x, y, z]): moves every position by this much.",
          "{object_id (the Model), path, count, parts: [{object_id, name}] (the first 100), bounds: {min, max}, warnings?}. "
          "A bad part fails with INVALID_INPUT and part_index (nothing is made).",
          "Not during a playtest.",
          "One Model with all the parts (anchored unless you said otherwise). One undo takes it all away.",
          "get_game_tree (where is the floor? what's there?) -> terrain height_at (if building on hills) -> build -> screenshot -> build {into} to add more.",
          "\"Build a small house\" -> build {model: \"House\", parts: [floor, 4 walls, roof...]}. \"A staircase of 10 steps\" -> "
          "build {parts: [{name: \"Step\", position: [0, 0.25, 0], size: [4, 0.5, 1.5], repeat: {count: 10, step: [0, 0.5, -1.5]}}]}."},
         schema({{"parts", {{"type", "array"}, {"minItems", 1}, {"maxItems", 500}, {"items", {{"type", "object"}}}}},
                 {"model", {{"type", "string"}}}, {"parent", kParent}, {"into", kObject},
                 {"at", {{"type", "array"}, {"items", {{"type", "number"}}}, {"minItems", 3}, {"maxItems", 3}}}}, {"parts"})},
        {"terrain", "Make and shape terrain (hills, valleys, paths, water)", "GAME", false, false, false, Risk::Medium,
         {"Studio's Terrain (a height map of ground: grass, dirt, sand, rock, snow, mud) without the brushes: generate rolling "
          "hills, make it flat, fill or dig boxes and balls, run a brush (raise, lower, smooth, flatten, paint) at one spot or "
          "along a line of points (a road, a river bed), add a Water part, read the ground height at points so you can put "
          "things ON the ground, or clear it. There are no caves or overhangs (it's a height map): build those with parts.",
          "\"Make hills / mountains / a valley / an island / a beach\", \"add grass ground\", \"make a sand path\", "
          "\"flatten a spot for the house\", \"add a lake\", and before placing things on hilly ground (height_at).",
          "For flat floors, platforms and buildings use build (parts). Terrain can't be water: action water adds a swimmable Water part.",
          "action (required): info, generate {seed, hills 0-1, size studs 64-1024}, flat {size, height, material}, "
          "fill_box / dig_box {position (centre), size [x, y, z], material}, fill_ball / dig_ball {position, radius, material}, "
          "brush {brush: Raise | Lower | Smooth | Flatten | Paint, position OR points [[x, y, z]...] (a dab every few studs "
          "along the line), radius, strength (Raise/Lower: studs; Smooth/Flatten: 0-1), material}, height_at {points: [[x, z] or "
          "[x, y, z]...]} (up to 200), water {level (the water's top, default a little above the lowest ground), size [x, z] "
          "(default the terrain's size), position [x, z]}, clear. Materials: Grass, Dirt, Sand, Rock, Snow, Mud.",
          "{exists, size, cells, cell_size, lowest, highest, materials: {Grass: %...}} after every action; height_at adds "
          "heights: [{x, z, height | null (off the terrain)}]; water adds object_id.",
          "Not during a playtest (scripts can change terrain at runtime with workspace.Terrain).",
          "The terrain changed (undoable). generate replaces the whole terrain; clear removes it.",
          "terrain generate -> terrain brush Flatten (where a building goes) -> terrain height_at -> build on top -> terrain water -> screenshot.",
          "\"Make a hilly island with a lake\" -> terrain generate {hills: 0.6} -> terrain water {level: 2} -> screenshot."},
         schema({{"action", {{"type", "string"}, {"enum", {"info", "generate", "flat", "fill_box", "dig_box", "fill_ball", "dig_ball",
                                                            "brush", "height_at", "water", "clear"}}}},
                 {"seed", {{"type", "integer"}, {"minimum", 0}}}, {"hills", {{"type", "number"}, {"minimum", 0}, {"maximum", 1}}},
                 {"size", {{"type", {"number", "array"}}}}, {"height", {{"type", "number"}}}, {"material", {{"type", "string"}}},
                 {"position", {{"type", "array"}, {"items", {{"type", "number"}}}}}, {"radius", {{"type", "number"}}},
                 {"brush", {{"type", "string"}, {"enum", {"Raise", "Lower", "Smooth", "Flatten", "Paint"}}}},
                 {"strength", {{"type", "number"}}}, {"points", {{"type", "array"}, {"items", {{"type", "array"}}}}},
                 {"level", {{"type", "number"}}}}, {"action"})},
        {"create_ui", "Make a whole screen UI in one go (menus, HUDs, shops)", "GAME", false, false, false, Risk::Low,
         {"Makes a tree of UI objects in one call: a ScreenGui with Frames, TextLabels, TextButtons, ImageLabels, layouts "
          "and UICorners inside, each with its properties. It is the same as insert_object + set_property for each one, so "
          "the same class and property names work (and bad ones are reported with the choices), but in one step.",
          "\"Make a main menu\", \"add a coins counter / timer on the screen\", \"a health bar\", \"a shop window\", any "
          "screen UI or a BillboardGui over a part.",
          "To change one property of existing UI use set_property. The behaviour (what a button does) still needs a "
          "LocalScript: put it inside the ScreenGui with create_script (type LocalScript).",
          "ui (required): one object or a list: {class (ScreenGui, Frame, TextLabel, TextButton, TextBox, ImageLabel, "
          "ImageButton, ScrollingFrame, UIListLayout, UIGridLayout, UICorner, UIStroke, UIGradient, UIPadding, "
          "BillboardGui...), name, props: {Property: value} (UI Size/Position: [xScale, xOffset, yScale, yOffset]; colours "
          "[r, g, b] 0-1; AnchorPoint [x, y]; UDim ones like a UIListLayout's Padding or a UICorner's CornerRadius can't be set here: leave the default or set them from a LocalScript), children: [more of the same]}. parent (optional): where the top goes "
          "(default StarterGui, which every player gets; a part for a BillboardGui / SurfaceGui).",
          "{object_id (the first top object), made: [{object_id, name, class, path}], problems: [{name, property?, error}]}. "
          "A problem with one property doesn't stop the rest.",
          "Not during a playtest (it would be thrown away).",
          "The UI exists (undoable). StarterGui UI shows on every player's screen when they join.",
          "create_ui -> create_script LocalScript inside it (button clicks, updating text) -> playtest start -> screenshot -> playtest stop.",
          "\"Add a coins counter\" -> create_ui {ui: {class: \"ScreenGui\", name: \"HUD\", children: [{class: \"TextLabel\", "
          "name: \"Coins\", props: {Size: [0, 200, 0, 50], Position: [0, 10, 0, 10], Text: \"Coins: 0\", TextScaled: true}}]}}."},
         schema({{"ui", {{"type", {"object", "array"}}}}, {"parent", kParent}}, {"ui"})},
        {"add_game_system", "Add a ready-made game system (leaderboard, rounds, teams, shop...)", "GAME", false, false, false, Risk::Medium,
         {"Adds a complete, tested game system: the scripts (server and player), the RemoteEvents and the UI it needs, set "
          "up with your settings. The scripts are normal Lua with the settings at the top, so they can be read and changed "
          "with read_script / edit_script afterwards. Systems: leaderboard (numbers on the player list, optionally saved "
          "between visits), teams (Teams, auto-assign and a coloured spawn for each), rounds (a game loop: intermission, "
          "round, winners, with a status bar on everyone's screen), collectibles (parts called/tagged Coin give points when "
          "touched, then come back), checkpoints (obby stages: touching one saves your stage and you respawn there), shop "
          "(a shop window: buy Tools with a leaderboard number; bought items come back after you respawn). They work together: "
          "rounds, collectibles, checkpoints and shop use the leaderboard's numbers (and add the leaderboard if it's missing).",
          "Whenever a game needs one of these: \"make it a round-based game\", \"add a leaderboard / points / wins\", \"save "
          "coins\", \"add teams\", \"red vs blue\", \"coins to collect\", \"checkpoints\", \"a shop to buy swords\". Prefer it "
          "over writing these systems by hand: they're already tested.",
          "For one-off behaviour (a door, a trap) write a script with create_script. Calling it again for the same system "
          "replaces that system's scripts with the new settings (no copies).",
          "system (required) and its settings: leaderboard {stats: [\"Coins\", \"Wins\"] (names), save (bool, default false)}; "
          "teams {teams: [{name, color}] (2-8), spawns (default true: one SpawnLocation per team, around `at`), at [x, y, z], "
          "spread (studs between spawns)}; rounds {intermission (seconds, 15), round_time (seconds, 60), min_players (1), "
          "map (a Model, best kept in ServerStorage: copied in each round and removed after), arena_spawns (parts named "
          "ArenaSpawn inside the map, or a Model of them: players are moved there when a round starts), mode: survival (players still "
          "alive at the end win) or most_points (the most of `stat` this round wins), stat (default Wins: +1 for each winner)}; "
          "collectibles {name (default Coin: parts called this or tagged with it), stat (Coins), amount (1), respawn (seconds, 10)}; "
          "checkpoints {name (default Checkpoint), stat (Stage), save (false)}; "
          "shop {currency (Coins), items: [{name, price, item (a Tool to sell, \"#42\" or a path; or a ready-made gear "
          "name like \"Classic Sword\", \"Rocket Launcher\", \"Speed Coil\", \"Gravity Coil\", \"Blaster\", \"Bomb\")}], "
          "title (the window's title)}.",
          "{system, made: [{object_id, name, class, path}], replaced: [names], notes: [what to do next], settings}.",
          "Not during a playtest.",
          "Scripts in ServerScriptService (and UI in StarterGui, RemoteEvents in ReplicatedStorage, Tools in ServerStorage.ShopItems).",
          "add_game_system leaderboard -> add_game_system rounds / shop -> playtest start -> get_errors {run: \"latest\"} -> get_output -> playtest stop.",
          "\"Make a sword fighting game with rounds\" -> build (arena Model in ServerStorage) -> add_game_system leaderboard {stats: "
          "[\"Wins\", \"Kills\"]} -> add_game_system rounds {map, mode: \"survival\"} -> insert_object \"Classic Sword\" {parent: StarterPack} -> playtest."},
         schema({{"system", {{"type", "string"}, {"enum", {"leaderboard", "teams", "rounds", "collectibles", "checkpoints", "shop"}}}},
                 {"stats", {{"type", "array"}, {"items", {{"type", "string"}}}}}, {"save", {{"type", "boolean"}}},
                 {"teams", {{"type", "array"}, {"items", {{"type", "object"}}}}}, {"spawns", {{"type", "boolean"}}},
                 {"at", {{"type", "array"}, {"items", {{"type", "number"}}}}}, {"spread", {{"type", "number"}}},
                 {"intermission", {{"type", "number"}}}, {"round_time", {{"type", "number"}}},
                 {"min_players", {{"type", "integer"}, {"minimum", 1}}}, {"map", kObject},
                 {"mode", {{"type", "string"}, {"enum", {"survival", "most_points"}}}}, {"stat", {{"type", "string"}}},
                 {"name", {{"type", "string"}}}, {"amount", {{"type", "number"}}}, {"respawn", {{"type", "number"}}},
                 {"currency", {{"type", "string"}}}, {"items", {{"type", "array"}, {"items", {{"type", "object"}}}}},
                 {"title", {{"type", "string"}}}}, {"system"})},
        {"set_atmosphere", "Set the time of day, sky mood, fog and weather", "GAME", false, false, true, Risk::Low,
         {"Sets how the world looks in one call: a mood preset (day, morning, sunset, night, foggy, spooky, rainy, stormy, snowy, "
          "space) and/or exact values for the clock, fog, colours and weather. Changes the Lighting settings, the same ones "
          "set_property \"Lighting\" changes.",
          "\"Make it night\", \"a spooky atmosphere\", \"sunset\", \"add fog\", \"make it rain / snow\", \"brighter\".",
          "For lamps and glowing things use insert_object PointLight / SpotLight / SurfaceLight inside parts, or material Neon.",
          "preset (optional, see above); clock_time (0-24); brightness; ambient [r, g, b]; sun_color; fog (true/false); "
          "fog_density (0-1); fog_color; weather (Clear, Rain, Snow, Storm = thunderstorm with lightning, Supercell = a rotating storm that grows tornadoes, Fog = thick ground mist, Blizzard = wind-driven snow white-out, Sandstorm = blowing orange dust); weather_intensity (0-1). Values you give win over the preset's.",
          "{lighting: every Lighting setting now}.", "None.", "Lighting changed (undoable outside a playtest).",
          "set_atmosphere -> screenshot.", "\"Make it a spooky night\" -> set_atmosphere {preset: \"spooky\"}."},
         schema({{"preset", {{"type", "string"}, {"enum", {"day", "morning", "sunset", "night", "foggy", "spooky", "rainy", "stormy", "snowy", "space"}}}},
                 {"clock_time", {{"type", "number"}, {"minimum", 0}, {"maximum", 24}}}, {"brightness", {{"type", "number"}}},
                 {"ambient", {{"type", {"array", "string"}}}}, {"sun_color", {{"type", {"array", "string"}}}},
                 {"fog", {{"type", "boolean"}}}, {"fog_density", {{"type", "number"}}}, {"fog_color", {{"type", {"array", "string"}}}},
                 {"weather", {{"type", "string"}, {"enum", {"Clear", "Rain", "Snow", "Storm", "Supercell", "Fog", "Blizzard", "Sandstorm"}}}},
                 {"weather_intensity", {{"type", "number"}, {"minimum", 0}, {"maximum", 1}}}}, {})},
        {"physics_replay", "Record the physics, look at any moment, save physics tests", "DEBUG", false, false, false, Risk::Low,
         {"Studio's Physics Replay: runs only the physics (no scripts, no players) on a copy of the scene as it is now, "
          "60 steps a second, and remembers where every loose (unanchored) part was each step. Studio shows any frame of "
          "it as outlines. A physics test (a StringValue in ServerStorage > PhysicsTests) remembers where the parts were "
          "every quarter second; running it records again and fails when a part is further off than its tolerance (or "
          "turned more than 10 degrees, or falls out of the world differently).",
          "\"Does my tower fall over?\", \"where does the ball end up?\", letting a pile settle, or checking that a "
          "physics change didn't change how a scene acts.",
          "To watch scripts and players too, use playtest + screenshot. To see joints and contacts live, Physics View.",
          "action: record (seconds, default 5, max 30), frame (time in seconds or frame: where every part was; Studio "
          "shows it too), keep (time or frame: move the scene's parts there), save_test (name, seconds, tolerance in "
          "studs, default 0.1; the same name replaces it), run_tests (test: one test's name or object, or all), list_tests.",
          "record: {frames, seconds, parts, fell_out, asleep_at_end}. frame: {frame, time, parts: [{object_id, name, "
          "position, rotation, velocity, asleep}]}. run_tests: {passed, failed, results: [{name, passed, message, worst, part, at}]}.",
          "frame / keep: a recording (record first). keep, save_test: not during a playtest.",
          "keep moves parts (one Ctrl+Z puts them back); save_test adds or replaces a StringValue in ServerStorage > PhysicsTests.",
          "physics_replay record -> physics_replay frame {time: 2} -> physics_replay save_test -> (change things) -> physics_replay run_tests.",
          "\"Make a test that the bridge still holds the crates after 5 seconds.\""},
         schema({{"action", {{"type", "string"}, {"enum", {"record", "frame", "keep", "save_test", "run_tests", "list_tests"}}}},
                 {"seconds", {{"type", "number"}}}, {"time", {{"type", "number"}}}, {"frame", {{"type", "integer"}}},
                 {"name", {{"type", "string"}}}, {"tolerance", {{"type", "number"}}}, {"test", {{"type", "string"}}}}, {"action"})},
        {"playtest_input", "Press keys and click buttons in a playtest", "RUNTIME", false, false, false, Risk::Low,
         {"Plays the game like a person: presses or holds keys (hold W for 2 seconds walks forward, E uses a "
          "ProximityPrompt, Space jumps), clicks the game's buttons (by their text, name or id) or a part with a "
          "ClickDetector, and lists what's on the screen (buttons and labels with their text, the character's position "
          "and health).",
          "Testing controls, menus and buttons during a playtest: \"press Play on the menu\", \"walk to the ball\", "
          "\"does the shop button open the shop?\"",
          "Not for editing (it only works in a playtest). To move a character to a spot directly use walk_character_to.",
          "action: status (default: what's on screen), press {keys: [\"E\"]} (a quick tap), hold {keys: [\"W\"], "
          "seconds: 0.05-10}, click {button: text, name or object_id} or click {part: id or name}, release (let go of "
          "every key). Keys use Enum.KeyCode names: A-Z, Zero-Nine or 0-9, Space, LeftShift, LeftControl, Return, Tab, "
          "Escape, Up/Down/Left/Right, F1-F12. wait: false answers at once instead of after the keys are let go.",
          "{playing, character {position, health}, keys_held, ui_on_screen: [{object_id, name, class, button, text, "
          "screen_rect}]} after the input (it answers once held keys are let go, plus a moment for scripts to react).",
          "A playtest is running (playtest start). The button is on screen (status lists them).",
          "The game reacted as if a player pressed the keys / clicked (runtime only: thrown away on stop).",
          "playtest start -> playtest_input status -> click / hold -> screenshot / get_output -> playtest stop.",
          "\"Click Play, then hold W for 2 seconds.\" \"Press E at the door.\""},
         schema({{"action", {{"type", "string"}, {"enum", {"status", "press", "hold", "click", "release"}}}},
                 {"keys", {{"type", "array"}, {"items", {{"type", "string"}}}}}, {"key", {{"type", "string"}}},
                 {"seconds", {{"type", "number"}, {"minimum", 0.05}, {"maximum", 10}}},
                 {"button", {{"type", "string"}}}, {"text", {{"type", "string"}}}, {"part", {{"type", "string"}}},
                 {"wait", {{"type", "boolean"}}}}, {})},
        {"save_game", "Save the game (File > Save / Save As)", "SCENE", false, false, true, Risk::Low,
         {"Saves the open game to a file on this computer, like File > Save and File > Save As. It doesn't publish: "
          "the online game only changes with publish_game.",
          "\"Save it\", \"save as Football Frenzy\", before something risky, at the end of a build.",
          "To put the game online use publish_game. Not during a playtest (stop first).",
          "action: save (default; to the game's file, or a new one named after the game's title if it was never saved), "
          "save_as {name (saved in the games folder) or path (ending .gbscene), overwrite?: true to replace a file}, "
          "status (the file, unsaved changes).",
          "{file, saved, unsaved_changes, published_id, games_folder}.",
          "Not playtesting.", "The game is written to the file (File > Open finds it).",
          "build -> playtest -> save_game.", "\"Save the game as Football Frenzy.\""},
         schema({{"action", {{"type", "string"}, {"enum", {"save", "save_as", "status"}}}},
                 {"name", {{"type", "string"}}}, {"path", {{"type", "string"}}}, {"overwrite", {{"type", "boolean"}}}}, {})},
        {"multiplayer_test", "Test with several players", "RUNTIME", false, false, false, Risk::Medium,
         {"Studio's \"Test with N players\": starts the game (as it is now in Studio, saved or not) on a local test "
          "server on this computer and opens N Player windows that join it as Player1, Player2... Server Scripts run "
          "on the test server, LocalScripts run in each player's window, and RemoteEvents / RemoteFunctions really go "
          "between them. Everything the server and each player print is collected (output) and also shows in Studio's "
          "Output as [Server] / [Player1] lines. Stopping closes the server and every window.",
          "\"Test it with 2 players\", \"does the RemoteEvent reach the clients?\", \"check the LocalScript\", "
          "\"what happens when someone joins / leaves\", anything about multiplayer, PlayerAdded, FireClient / "
          "FireAllClients / FireServer, or leaderstats with more than one person.",
          "For a quick single-player check use playtest (it's faster and lets you inspect objects while it runs). "
          "This tool can't move the test players or read objects inside the test: check things with print() in "
          "your scripts and read them back with action output.",
          "action (required): start, stop, status, output or add_player. players (start: 2-4, default 2). "
          "lines (output: how many, default 60, max 400). from (output: only \"Server\" or \"Player1\"... default everyone).",
          "{running, ready (the server has loaded the game; players join after this), port, server, players: "
          "[{name, running}], output: [{from, level, text, time}] (output and status)}.",
          "None. It uses the game as it is in Studio right now; a running playtest is stopped first.",
          "start: a test server and N windows on this computer (players join a few seconds later; check with status "
          "or output). stop: all of them are closed. Edits made in Studio during the test don't reach it: stop and "
          "start again.",
          "create_script (Script + LocalScript + RemoteEvent) -> multiplayer_test start -> wait a few seconds -> "
          "multiplayer_test output (look for each player's lines and errors) -> multiplayer_test stop -> fix -> repeat.",
          "\"Test my game with 3 players.\" \"Does everyone get the round message?\" \"Stop the multiplayer test.\""},
         schema({{"action", {{"type", "string"}, {"enum", {"start", "stop", "status", "output", "add_player"}}}},
                 {"players", {{"type", "integer"}, {"minimum", 2}, {"maximum", 4}, {"description", "start: how many player windows (default 2)"}}},
                 {"lines", {{"type", "integer"}, {"minimum", 1}, {"maximum", 400}, {"description", "output: how many lines (default 60)"}}},
                 {"from", {{"type", "string"}, {"description", "output: only lines from \"Server\" or one player (\"Player1\"...)"}}}},
                {"action"})},

        // ---------------------------------------------------------------- DEBUG
        {"get_output", "Read the Output window", "DEBUG", true, false, true, Risk::None,
         {"The latest lines of Studio's Output window: print() lines, warnings, script errors and Studio messages, with "
          "times. Each line says which play session (run) it came from, so old lines aren't mistaken for the current test.",
          "After running code or playtesting, to see what scripts printed. run \"latest\" shows only the newest playtest.",
          "To see only problems use get_errors.",
          "lines (optional, default 40, max 400); run (optional: all, latest, current, editing or a number).",
          "{lines: [{time, level, text, run}], latest_run, current_run, playing, run}.", "None.", "Nothing changes.",
          "playtest start -> get_output {run: \"latest\"}.", "\"What did the script print?\""},
         schema({{"lines", {{"type", "integer"}, {"minimum", 1}, {"maximum", 400}, {"description", "How many (default 40)"}}},
                 {"run", kRun}}, {})},
        {"phone_check", "Check the game against a phone's limits", "DEBUG", true, false, true, Risk::None,
         {"Counts what's in the game (parts, triangles, unanchored parts, lights, particle emitters, sounds, scripts) and "
          "compares each with rough limits for a smooth game on a cheap phone, a mid-range phone or an old laptop. Each "
          "check says ok, close or over, and what to do when it isn't ok.",
          "\"Will it run on phones?\", \"why is it laggy on my phone?\", before publishing a big game.",
          "It only counts: to feel it, the person can playtest with a phone's graphics (Test menu > Test like a phone).",
          "device (optional: cheap_phone (default), mid_phone, old_laptop).",
          "{device, about, over: how many checks are over, checks: [{what, count, limit, verdict, fix?}], note}.",
          "None.", "Nothing changes.", "phone_check -> (fix the red ones) -> phone_check.", "\"Will my game run on a cheap phone?\""},
         schema({{"device", {{"type", "string"}, {"enum", {"cheap_phone", "mid_phone", "old_laptop"}}}}}, {})},
        {"network_sim", "Test multiplayer over a slow connection", "RUNTIME", false, false, true, Risk::Low,
         {"The network simulator (Test menu > Network simulator): makes every player window in a multiplayer test play "
          "over a worse connection (Wired, Wi-Fi, 4G, 3G, Bad signal, or your own lag / wobble / lost packets / speed "
          "limit). It can change while the test runs. status reads what each player saw in the last second: world "
          "updates a second (the server sends 20), how late the world arrives, how far behind other players are shown, "
          "KB in/out, packets sent again, times the server moved them back, prediction misses (moving parts more than a "
          "stud from where they were heading: jumpy physics) and network ownership changes, plus advice in plain words.",
          "\"Does my game work on 3G / a phone / bad Wi-Fi?\", \"why is it laggy for other people?\", \"is the car "
          "jumpy online?\", before publishing a multiplayer or physics game.",
          "It slows only the network, not the computer (use stress_test or phone_check for that). It needs a "
          "multiplayer_test to measure anything; set works before one starts too.",
          "action (required): set or status. set: preset (Off, Wired, Wi-Fi, 4G, 3G, Bad signal) or your own "
          "latency_ms (0-3000, round trip), jitter_ms (0-1000), loss_percent (0-50), kbps (0 = no limit).",
          "{conditions: {name, latency_ms, jitter_ms, loss_percent, kbps}, test_running, players: [{player, fresh, "
          "worldPerSec, ageMs, worstAgeMs, othersBehindMs, kbIn, kbOut, resent, waiting, moveBacks, misses, worstMiss, "
          "ownerChanges, owned}], advice: [...], note?}.",
          "None.", "set: the multiplayer test's connections change (nothing in the game changes).",
          "network_sim set {preset: \"3G\"} -> multiplayer_test start -> wait ~5 s -> network_sim status -> (fix) -> again.",
          "\"Test my racing game on 3G with 2 players.\""},
         schema({{"action", {{"type", "string"}, {"enum", {"set", "status"}}}},
                 {"preset", {{"type", "string"}, {"enum", {"Off", "Wired", "Wi-Fi", "4G", "3G", "Bad signal"}}}},
                 {"latency_ms", {{"type", "integer"}, {"minimum", 0}, {"maximum", 3000}, {"description", "Extra round trip (ping)"}}},
                 {"jitter_ms", {{"type", "integer"}, {"minimum", 0}, {"maximum", 1000}, {"description", "How much the lag wobbles"}}},
                 {"loss_percent", {{"type", "number"}, {"minimum", 0}, {"maximum", 50}, {"description", "Packets lost (sent again)"}}},
                 {"kbps", {{"type", "integer"}, {"minimum", 0}, {"maximum", 1000000}, {"description", "Speed limit, 0 = none"}}}},
                {"action"})},
        {"stress_test", "Stress test the game on a weaker device", "DEBUG", true, false, true, Risk::None,
         {"Like Roblox's Performance Simulator, plus physics. On a private copy of the game (nothing changes) it adds up "
          "roughly how much memory the game needs and compares it with what a cheap phone, a mid-range phone or an old laptop "
          "has left with light, normal or heavy apps in the background (with StreamingEnabled, only the map near the spawn "
          "counts); drops a pile of loose crates into a walled pit next to the map and times the physics (on this computer, "
          "guessed for the device, and for the host's 60-a-second tick), with how many loose parts would still fit; times "
          "raycasts; and works out what moving parts cost the network for each player. warnings lists what is too much, "
          "in plain words, with what to do.",
          "\"Will my game lag with lots of physics?\", \"will it run out of memory on phones?\", before publishing a "
          "physics-heavy game, after adding many loose parts.",
          "Not while playtesting. Device numbers are careful guesses (a computer is faster than a phone). crates 0 tests the game alone.",
          "device (optional: cheap_phone (default), mid_phone, old_laptop); background (optional: light, normal (default), heavy); "
          "crates (optional, 0-3000, default 500); seconds (optional, 0.5-5, default 2).",
          "{device, memory: {estimate_mb, budget_mb, verdict, rows, streaming, fix?}, physics: {loose_parts, game_alone_ms, "
          "with_crates_ms, worst_step_ms, on_device_ms, device_budget_ms, verdict, server_tick_ms, server_verdict, "
          "most_loose_parts?, fix?}, queries: {microseconds_each, per_ms_on_device}, network: {moving_parts, "
          "kb_per_second_per_player, verdict}, warnings: [...], note}.",
          "None.", "Nothing changes (a copy is used).", "stress_test -> (fix the warnings) -> stress_test.",
          "\"Can my destruction game handle 1000 bricks on a phone?\""},
         schema({{"device", {{"type", "string"}, {"enum", {"cheap_phone", "mid_phone", "old_laptop"}}}},
                 {"background", {{"type", "string"}, {"enum", {"light", "normal", "heavy"}}}},
                 {"crates", {{"type", "integer"}, {"minimum", 0}, {"maximum", 3000}, {"description", "Extra loose crates (default 500)"}}},
                 {"seconds", {{"type", "number"}, {"minimum", 0.5}, {"maximum", 5}, {"description", "How long to run the physics (default 2)"}}}}, {})},
        {"make_animation", "Make an animation from words", "MODELING", false, false, false, Risk::Low,
         {"Makes an Animation inside a rig (a character Model) from plain words like \"wave twice, then bow\" or "
          "\"run in a loop\". It knows these motions: wave, point, cheer, clap, bow, nod, shake head, look (left / right / up / "
          "down / around), jump, jumping jacks, crouch, sit, walk, run, march, punch, kick, spin, salute, shrug, idle, stretch, "
          "flap, swim, climb, think, facepalm, hug, dab, dance (dance 2, dance 3), laugh. Words that change them: left / right / "
          "both, once / twice / 3 times, slowly / quickly, small / big, loop / forever. Steps are split by \"then\", commas or "
          "full stops. For a motion that isn't on the list, send your own `keyframes` instead.",
          "\"make my NPC wave\", \"an animation where he bows\", \"a looping dance for the shopkeeper\", \"animate the rig doing "
          "jumping jacks\".",
          "To change one keyframe of an existing animation, use the Animation Editor (or set_property on its source). To play "
          "it in the game, write a script: humanoid:LoadAnimation(anim):Play() (or Animator:LoadAnimation).",
          "rig (required: the Model, or any part in it); prompt (the words), or keyframes ([{t: seconds, poses: {part name: "
          "{rot: [x, y, z] degrees, pos?: [x, y, z] studs, ease?: Linear/Constant/Cubic/Elastic/Bounce}}}], part names from the "
          "rig, classic body: arms and legs hang down, rot X -90 points one forward, Head X + looks down, Torso pos Y + lifts the "
          "body); name (optional); loop (optional true/false).",
          "{object_id, name, length (s), loop, keyframes, steps: [{text, motion, times, start, end}], parts, not_understood?, "
          "missing_parts?}. With no motion found: NO_MOTION and the list of motions.",
          "The rig exists.", "A new Animation object is inside the rig. It does not play until a script plays it.",
          "get_game_tree -> make_animation -> create_script (LoadAnimation + Play) -> playtest.",
          "\"Make the guard salute, then march in place\""},
         schema({{"rig", {{"type", "string"}}}, {"prompt", {{"type", "string"}}}, {"name", {{"type", "string"}}},
                 {"loop", {{"type", "boolean"}}}, {"keyframes", {{"type", "array"}, {"items", {{"type", "object"}}}}}}, {"rig"})},
        {"get_errors", "Read errors and warnings", "DEBUG", true, false, true, Risk::None,
         {"Only the errors (and warnings) from the Output window: script errors with their line numbers, failed loads, "
          "warn() calls.",
          "\"Why doesn't it work?\", \"is anything broken?\", after every playtest and every script change.",
          "For everything printed use get_output.",
          "lines (optional, how many recent Output lines to look through, default 200); include_warnings (optional, "
          "default true); run (optional: all, latest, current, editing or a number; \"latest\" = only the newest playtest, "
          "so errors fixed in an earlier run don't show).",
          "{errors: [{time, text, run}], warnings: [{time, text, run}], error_count, warning_count, latest_run, current_run}.",
          "None.", "Nothing changes.",
          "playtest start -> get_errors {run: \"latest\"} -> read_script -> edit_script.", "\"Are there any script errors?\""},
         schema({{"lines", {{"type", "integer"}, {"minimum", 1}, {"maximum", 2000}}}, {"include_warnings", {{"type", "boolean"}}},
                 {"run", kRun}}, {})},
        {"diagnose_object", "Find problems with an object", "DEBUG", true, false, true, Risk::None,
         {"Inspects one object (and what's inside it) and lists likely problems with a suggested fix for each: "
          "anchored parts that are expected to fall, unanchored parts with CanCollide off (fall through the floor), "
          "invisible parts, Lua syntax errors, disabled scripts, constraints/beams/trails missing their attachments, "
          "lights/sounds/prompts/decals not inside a part, tools without a Handle, UI not inside a ScreenGui...",
          "\"Why doesn't X fall/move/show/work?\", \"check this\", and after building something, to validate it.",
          "For the whole game at once use validate_scene. It reports problems; it does not fix them.",
          "object (required); recursive (optional, also check everything inside, default true).",
          "{object_id, findings: [{object_id, severity: error|warning|info, code, message, fix}], error_count, warning_count}.",
          "The object exists.", "Nothing changes.",
          "find_objects -> diagnose_object -> set_property / edit_script -> diagnose_object again.",
          "\"The barrel doesn't fall.\" \"Why can't I see my sign?\""},
         schema({{"object", kObject}, {"recursive", {{"type", "boolean"}}}}, {"object"})},
        {"analyze_scene_performance", "Audit likely scene performance hotspots", "DEBUG", true, false, true, Risk::None,
         {"Performs a read-only static audit of scene complexity: parts, unanchored physics bodies, lights, particle emitters, enabled scripts and source sizes. Reports threshold-based hotspots and the largest scripts. This is an estimate from scene contents, not a live CPU/GPU profiler or a substitute for measuring frame time in Play mode.",
          "\"Why is my game laggy?\", \"audit performance\", \"find performance hotspots\", before publishing or optimizing a large scene.",
          "For measured frame time or hardware GPU/CPU timing, use an external profiler; this tool only counts scene content.",
          "No inputs.",
          "{metrics, findings, largest_scripts, note}.",
          "None.",
          "Nothing changes; scripts are not executed.",
          "analyze_scene_performance -> inspect findings -> simplify scene or scripts -> playtest and measure again.",
          "\"Audit my scene for likely performance issues.\""},
         schema(json::object(), {})},
        {"analyze_script_dependencies", "Map script and ModuleScript dependencies", "DEBUG", true, false, true, Risk::None,
         {"Scans script source without running it and builds a best-effort dependency map for require(...) references to ModuleScripts. Reports resolved edges, unresolved module references and ModuleScripts that are not statically referenced. This is a static heuristic, not proof of runtime usage; dynamic require expressions may not be resolved.",
          "\"Map my script dependencies\", \"which modules require what?\", \"find unused ModuleScripts\", before refactoring or publishing.",
          "For syntax/runtime errors use validate_scene, get_errors or playtest.",
          "No inputs.",
          "{script_count, module_count, dependencies: [{from, to, expression}], unresolved: [{from, expression}], unreferenced_modules: [...], note}.",
          "None.",
          "Nothing changes; scripts are never executed.",
          "analyze_script_dependencies -> inspect findings -> edit_script -> analyze_script_dependencies again.",
          "\"Show me the ModuleScript dependency graph.\""},
         schema(json::object(), {})},
        {"lua_debugger", "Pause scripts at breakpoints and step", "DEBUG", false, false, false, Risk::Low,
         {"Studio's Lua Debugger. Breakpoints (a script and a line) pause a script during a playtest when it reaches "
          "that line; the whole game waits while it is paused. Then read where it stopped, the call stack and the "
          "local variables (variables opens tables up two levels; upvalues are what the function uses from outside it), and continue or step one line at a time. Breakpoints stay set between playtests.",
          "\"Why is this variable wrong?\", \"does this line ever run?\", following a script line by line.",
          "For what scripts printed use get_output; for errors use get_errors.",
          "action (required): status, add_breakpoint, remove_breakpoint, clear_breakpoints, continue, step_over, "
          "step_into, step_out. object and line for add_breakpoint / remove_breakpoint.",
          "{paused, at: {object_id, source, line, reason}, call_stack, locals, variables: [{name, type, value, children?}], upvalues, breakpoints: [{object_id, name, line}], pauses}.",
          "continue and the steps need a playtest that is paused at a breakpoint.",
          "Stepping runs the script's code (it can change the game, like playing does).",
          "lua_debugger add_breakpoint -> playtest start -> lua_debugger status -> step_over -> status -> continue.",
          "\"Stop my Door script at line 12 and tell me what `open` is.\""},
         schema({{"action", {{"type", "string"}, {"enum", {"status", "add_breakpoint", "remove_breakpoint", "clear_breakpoints",
                                                         "continue", "step_over", "step_into", "step_out"}}}},
                 {"object", kObject}, {"line", {{"type", "integer"}, {"minimum", 1}}}}, {"action"})},
        {"validate_scene", "Check the whole game for problems", "DEBUG", true, false, true, Risk::None,
         {"Studio's \"Check my game\" button, for AI. First the whole game: nowhere to spawn (or a hidden / loose spawn, "
          "a team with no spawn), nothing to stand on, a LocalScript where it never runs, odd gravity, fog too thick to see, "
          "the default title. Then diagnose_object over every object: script syntax errors and likely script mistakes, "
          "broken constraints, misplaced objects, invisible or falling-through parts, an unanchored floor. Plus recent "
          "errors in the Output. A finding with auto_fix has a safe fix: run its steps (tool + args, \"$1\" = the "
          "object_id the first step made) in order.",
          "\"Check my game\", \"is everything set up right?\", before and after big changes, before publishing.",
          "For one object use diagnose_object.",
          "include_info (optional, also list harmless info notes, default false); limit (optional, most findings to list, default 100).",
          "{object_count, script_count, findings: [{object_id (null = the whole game), name, severity, code, message, fix, "
          "auto_fix?: {label, steps: [{tool, args}]}}], error_count, warning_count, recent_output_errors}.",
          "None.", "Nothing changes.", "validate_scene -> fix (auto_fix steps, or set_property / edit_script) -> validate_scene.", "\"Is my game ready to publish?\""},
         schema({{"include_info", {{"type", "boolean"}}}, {"limit", {{"type", "integer"}, {"minimum", 1}, {"maximum", 1000}}}}, {})},

        // ------------------------------------------------------------- COMPOUND
        {"create_physical_object", "Create a physics object in one step", "PHYSICS", false, false, false, Risk::Low,
         {"Creates a part that physics moves (unanchored by default), places, sizes, colours it and sets its "
          "material and physical properties in ONE call, then checks it with diagnose_object. Saves chaining "
          "insert_object + several set_property calls.",
          "\"Add a crate/ball/barrel that falls\", \"drop a ball from up there\", \"spawn a physics box\", "
          "\"make a bouncy ball\" (elasticity), \"a heavy block\" (density), stacks of things to knock over.",
          "For something that should NOT move (floors, walls, platforms) use anchored: true, or insert_object. To make an "
          "EXISTING part physical use set_property Anchored false instead.",
          "shape (Part = box, Sphere, Cylinder; default Part); position [x,y,z] (its centre; default near the camera); "
          "size [x,y,z] (default 2x2x2); color [r,g,b] 0-1; material (Plastic, SmoothPlastic, Metal, DiamondPlate, Foil, Neon, Wood, Glass, Ice, "
          "Concrete, Brick, Cobblestone, Slate, Granite, Marble, Sand, Grass, Fabric); "
          "name; parent (object); anchored (default false); can_collide (default true); density (mass per volume, "
          "default from material); friction (0-2); elasticity (bounciness 0-1). The script names work too (Position, Size, "
          "Color, Material, CanCollide, Anchored...).",
          "{object_id, resulting_state, findings (from diagnose_object), warnings}.",
          "parent, if given, exists. Positions in units (Y up).",
          "The part exists with those settings (one undo step each). It only falls / bounces during a playtest.",
          "get_game_tree -> create_physical_object -> playtest start -> get_object (runtime) -> playtest stop.",
          "\"Put a red bouncy ball 10 units above the spawn.\" \"Stack 3 wooden crates.\""},
         schema({{"shape", {{"type", "string"}, {"enum", {"Part", "Sphere", "Cylinder"}}}},
                 {"position", {{"type", "array"}, {"items", {{"type", "number"}}}, {"minItems", 3}, {"maxItems", 3}}},
                 {"size", {{"type", "array"}, {"items", {{"type", "number"}}}, {"minItems", 3}, {"maxItems", 3}}},
                 {"color", {{"type", "array"}, {"items", {{"type", "number"}}}, {"minItems", 3}, {"maxItems", 3}}},
                 {"material", {{"type", "string"}}}, {"name", {{"type", "string"}}}, {"parent", kParent},
                 {"anchored", {{"type", "boolean"}}}, {"can_collide", {{"type", "boolean"}}},
                 {"density", {{"type", "number"}}}, {"friction", {{"type", "number"}}}, {"elasticity", {{"type", "number"}}}}, {})},
        {"spawn_explosion", "Set off an explosion now", "PHYSICS", false, false, false, Risk::Medium,
         {"Sets off the engine's own explosion at a point in the RUNNING game: a shockwave that pushes unanchored parts, "
          "hurts characters and breaks joints, with fire and smoke (optional craters). Returns every part it reached.",
          "\"Blow it up\", \"test the explosion\", \"does the barrel get pushed?\", \"make an explosion here\" (to try it now).",
          "To make explosions part of the game (a bomb, a landmine), write a script using Instance.new(\"Explosion\") or "
          "insert a ready-made \"Exploding Barrel\" / \"Landmine\". Never fake an explosion by moving parts by hand.",
          "position [x,y,z] (required); radius (default 8 units); power (1 = normal, 2 = twice as hard); destroy (rip "
          "anchored parts loose near the middle: craters, default false); fire (seconds of fire left burning, default 0); "
          "visible (default true; false = just the push); hurts (hurts characters, default true).",
          "{hits: [{object_id, name, distance}], hit_count}.",
          "A playtest is running (playtest start). Only UNANCHORED parts get pushed.",
          "The blast has happened in the running game (it's thrown away when the playtest stops).",
          "set_property Anchored false on targets -> playtest start -> spawn_explosion -> get_object (velocity) / screenshot -> playtest stop.",
          "\"Set off an explosion next to the crates and tell me what moved.\""},
         schema({{"position", {{"type", "array"}, {"items", {{"type", "number"}}}, {"minItems", 3}, {"maxItems", 3}}},
                 {"radius", {{"type", "number"}, {"minimum", 0.5}, {"maximum", 500}}}, {"power", {{"type", "number"}, {"minimum", 0}, {"maximum", 100}}},
                 {"destroy", {{"type", "boolean"}}}, {"fire", {{"type", "number"}}}, {"visible", {{"type", "boolean"}}},
                 {"hurts", {{"type", "boolean"}}}}, {"position"})},

        // ----------------------------------------------------------- NAVIGATION
        {"bake_navmesh", "Bake the navigation mesh", "NAVIGATION", false, false, true, Risk::Medium,
         {"Rebuilds the navigation mesh (where characters can walk: every floor of anchored, solid parts, plus jump "
          "and drop links) from the game as it is now, and reports how big it is. Optionally shows it in Studio's 3D view.",
          "\"Bake the navmesh\", \"bake/rebuild/regenerate navigation\", \"update the pathfinding mesh\", after moving "
          "floors or walls, before testing paths.",
          "To ask for ONE route between two points use find_path (it bakes by itself when needed). Games rebake "
          "automatically while running, so scripts don't need this.",
          "show (optional, draw it in Studio's 3D view: green floors, jump links; default false).",
          "{spans: walkable floor cells, bake_ms, baked: true, settings: {cell, max_climb, max_slope, jump_height, jump_gap, max_drop}}.",
          "None (works in the editor and during playtests).",
          "The navmesh is fresh. The saved game doesn't change.",
          "build floors -> bake_navmesh -> find_path -> (script) humanoid:PathfindTo / walk_character_to.",
          "\"Rebuild navigation so enemies can walk around the new walls.\""},
         schema({{"show", {{"type", "boolean"}}}}, {})},
        {"find_path", "Find a walking route", "NAVIGATION", true, false, true, Risk::None,
         {"Asks the navigation mesh for a walking route between two points (or objects) and returns its status and "
          "waypoints, with which ones need a jump. Tests whether characters CAN get somewhere.",
          "\"Can enemies reach the tower?\", \"is there a path from A to B\", \"test pathfinding\", checking a level is "
          "walkable after building it.",
          "To actually make a character walk, use walk_character_to (playtest) or a script with humanoid:PathfindTo. "
          "To rebuild the whole mesh use bake_navmesh.",
          "from, to (required: [x,y,z] feet positions or objects); agent_radius (default 0.6); agent_height (default 2.7); "
          "can_jump (default true).",
          "{status: Success | ClosestNoPath | NoPath | FailStartNotEmpty | FailFinishNotEmpty, waypoints: [{position, "
          "action: Walk|Jump}], length}.",
          "The points are on or near floors made of anchored, solid parts.", "Nothing changes.",
          "bake_navmesh -> find_path -> fix the level if NoPath -> find_path again.",
          "\"Check the zombies can reach the spawn.\""},
         schema({{"from", {{"description", "[x, y, z] or an object"}}}, {"to", {{"description", "[x, y, z] or an object"}}},
                 {"agent_radius", {{"type", "number"}}}, {"agent_height", {{"type", "number"}}}, {"can_jump", {{"type", "boolean"}}}},
                {"from", "to"})},
        {"walk_character_to", "Make a character walk somewhere", "NAVIGATION", false, false, false, Risk::Low,
         {"During a playtest, makes a Humanoid character (an NPC like a Zombie or Rig) walk to a point or object by itself "
          "using the engine's pathfinding (jumping, going around walls, re-planning when blocked), like humanoid:PathfindTo.",
          "\"Make the zombie walk to the door\", \"test that the guard can reach X\", \"move the NPC over there\".",
          "For permanent behaviour (enemies that always chase) write a Script that calls humanoid:PathfindTo. Don't "
          "teleport characters or write your own path-following code.",
          "character (required, the character Model); to (required, [x,y,z] or an object).",
          "{started: true/false, status: Walking | Arrived | ...}. Check later with get_object on the character (position).",
          "A playtest is running and the character is a Model with a Humanoid (HumanoidRootPart, Torso, Head).",
          "The character is walking (runtime only).",
          "playtest start -> walk_character_to -> get_runtime_state / get_object -> playtest stop.",
          "\"Send the zombie to the tower and see if it gets there.\""},
         schema({{"character", kObject}, {"to", {{"description", "[x, y, z] or an object"}}}}, {"character", "to"})},
        {"get_runtime_state", "See the running game's state", "RUNTIME", true, false, true, Risk::None,
         {"A summary of what's happening right now: whether a playtest is running (and paused), frame rate and frame "
          "time, the player's character (position, health, speed), parts that are moving, characters (NPCs) and where "
          "they are walking, the navmesh, and recent errors.",
          "\"Is the game running?\", \"why is it laggy?\" (fps), \"what's moving?\", \"did the zombie get there?\", "
          "checking the result of a playtest action.",
          "For one object's details use get_object (it also shows velocity while playing).",
          "moving_limit (optional, most moving parts to list, default 20).",
          "{playing, mode, paused, fps, frame_ms, player?, moving_parts, moving_count, characters, navmesh, recent_errors}.",
          "None.", "Nothing changes.",
          "playtest start -> (act) -> get_runtime_state -> playtest stop.", "\"What's happening in the game right now?\""},
         schema({{"moving_limit", {{"type", "integer"}, {"minimum", 0}, {"maximum", 200}}}}, {})},

        // -------------------------------------------------------------- HISTORY
        {"ai_activity", "See everything you changed", "HISTORY", false, false, false, Risk::Medium,
         {"Studio's AI Activity report: every object added, removed or changed (and which properties, and how many lines "
          "of code) since the person last pressed Keep or Undo all, plus a log of every tool call made by an AI. The "
          "person sees the same report in Studio and can undo all of it in one click.",
          "Before you say you're done: read the report and make sure it's only what the person asked for. "
          "undo_all if you made a mess and want to start again from before your changes.",
          "For one step back use undo. For a save point you choose use checkpoint.",
          "action: report (default), log (the last calls, newest first; limit default 30), keep (the person is happy: "
          "start a new report), undo_all (put the game back how it was before your first change; undo brings it back).",
          "report: {pending, added: [{object_id, name, class, path}], removed: [...], changed: [{..., properties, "
          "lines_added?, lines_removed?}], settings}. log: {entries: [{time, source, tool, args, result, added, removed, changed}]}.",
          "undo_all: not playtesting.",
          "report / log: nothing changes. keep: only the report starts over. undo_all: the game goes back to before the AI's changes.",
          "(build) -> validate_scene -> ai_activity -> tell the person what changed.",
          "\"What did you change?\" \"Undo everything you did.\""},
         schema({{"action", {{"type", "string"}, {"enum", {"report", "log", "keep", "undo_all"}}}},
                 {"limit", {{"type", "integer"}}}}, {})},
        {"checkpoint", "Save or restore a save point", "HISTORY", false, true, false, Risk::Medium,
         {"Named save points of the whole game, for trying things safely (like a transaction): save one, experiment, "
          "then keep the result or restore the save point. Restoring is itself undoable.",
          "Before a risky or experimental change (\"try making the explosion bigger\"), before a big run_lua build, "
          "\"put it back how it was before\".",
          "For just the last change use undo. Checkpoints only last while Studio is open; they don't save the file.",
          "action (required: save, restore, list or delete); name (save / restore / delete; default \"default\").",
          "save: {name, objects}. restore: {name, restored: true}. list: {checkpoints: [names]}.",
          "restore: not playtesting, and the checkpoint exists.",
          "restore replaces the whole game with the save point (one undo step brings the current version back).",
          "checkpoint save -> change -> playtest -> (bad) checkpoint restore / (good) checkpoint delete.",
          "\"Try a few layouts for the arena and keep the best one.\""},
         schema({{"action", {{"type", "string"}, {"enum", {"save", "restore", "list", "delete"}}}}, {"name", {{"type", "string"}}}}, {"action"})},
        {"redo", "Redo what was undone", "HISTORY", false, false, false, Risk::Low,
         {"Redoes the last change that undo took back (like Ctrl+Y).",
          "\"Actually, put it back\" right after an undo.", "Anything else.",
          "None.", "{redone: true, redo_steps_left}.", "Not playtesting; something was undone.",
          "The game is one step forward again.", "undo -> redo.", "\"Redo that.\""},
         schema(json::object(), {})},

        // ----------------------------------------------------------------- VIEW
        {"screenshot", "Take a picture of the game (with its UI) or from any angle", "VIEW", true, false, true, Risk::None,
         {"A picture of the game. During a playtest it shows what the player sees, the game's UI included (ScreenGuis, "
          "health bar, name tags, chat). With camera it's taken from any spot or around an object, without moving "
          "anyone's camera (the world only, no UI).",
          "To see what something looks like, to check a build or a UI visually, while playtesting to watch what happens, "
          "to look at something from above or behind.",
          "Don't use it to find objects or read properties: get_game_tree / get_object give exact data. To read the "
          "buttons and labels on screen as text, playtest_input status.",
          "ui (true/false: the game's UI on it; default true during a playtest, false while editing); camera "
          "{position: [x, y, z], look_at: [x, y, z]} or {object: id or name, angle: front | back | left | right | top | "
          "three_quarter, distance: units (default 12)}, field_of_view?; width / height (default 960 x 540; with ui the "
          "size is the 3D view's own, at most 1280 x 720).",
          "An image plus {width, height, view, ui}.", "None.", "Nothing changes.",
          "(change) -> screenshot. playtest start -> playtest_input -> screenshot.",
          "\"Show me what it looks like.\" \"Does the scoreboard show?\" \"Show the pitch from above.\""},
         schema({{"ui", {{"type", "boolean"}}},
                 {"camera", {{"type", "object"}, {"properties", {{"position", {{"type", "array"}, {"items", {{"type", "number"}}}}},
                                                                 {"look_at", {{"type", "array"}, {"items", {{"type", "number"}}}}},
                                                                 {"object", {{"type", "string"}}},
                                                                 {"angle", {{"type", "string"}, {"enum", {"front", "back", "left", "right", "top", "three_quarter"}}}},
                                                                 {"distance", {{"type", "number"}}},
                                                                 {"field_of_view", {{"type", "number"}}}}}}},
                 {"width", {{"type", "integer"}}}, {"height", {{"type", "integer"}}}}, {})},
        {"camera", "See or move Studio's camera", "VIEW", false, false, true, Risk::None,
         {"Where Studio's camera is and what it looks at; move it to a spot (position + look_at) or glide it to an "
          "object. During a playtest it says who controls the camera (the game or a script) but doesn't move it.",
          "\"Look at the goal\", \"show me the pitch from the stands\", before a screenshot from Studio's own view, "
          "to check where a script put workspace.CurrentCamera during a playtest.",
          "For a one-off picture from an angle use screenshot with camera (it moves nothing). To control the camera in "
          "the GAME, write a script with workspace.CurrentCamera (CameraType Scriptable, CFrame, TweenService).",
          "action: get (default), set {position: [x, y, z], look_at: [x, y, z], field_of_view?}, focus {object}.",
          "{position, looking_at, forward, field_of_view, controlled_by}.",
          "set and focus: not during a playtest.", "Studio's camera moved (not part of the game, not undoable).",
          "camera set -> screenshot.", "\"Look at the scoreboard.\""},
         schema({{"action", {{"type", "string"}, {"enum", {"get", "set", "focus"}}}},
                 {"position", {{"type", "array"}, {"items", {{"type", "number"}}}}},
                 {"look_at", {{"type", "array"}, {"items", {{"type", "number"}}}}},
                 {"object", {{"type", "string"}}}, {"field_of_view", {{"type", "number"}}}}, {})},

        // -------------------------------------------------------------- PUBLISH
        {"publish_game", "Publish the game to Guts&Bolts", "PUBLISH", false, true, false, Risk::High,
         {"Publishes the open game to Guts&Bolts exactly like Studio's File > Publish to Guts&Bolts: as the account "
          "Studio is signed in with, through the same server request, with the server's own checks and limits. With "
          "mode auto it updates the game's published copy if it has one, else publishes it as a new game. It refuses "
          "cleanly (NOT_SIGNED_IN) when Studio isn't signed in, and never signs in by itself. action status reports how "
          "the last publish went (it finishes in the background). Every publish also waits for the person to press Allow in "
          "Studio's AI Activity window (NEEDS_PERSON_OK), even in bypass mode: then make exactly the same call again.",
          "Only when the person explicitly asks to publish / release / put the game online / update the published game.",
          "Never on your own initiative, to \"save\" work, or to test something: publishing makes the game public. "
          "Saving the file is the person's job (File > Save).",
          "action (publish (default) or status); confirm (required true for publish: the person asked for it); name "
          "(optional, default the game's title); description (optional, default the current one); mode (auto, new or update; "
          "default auto).",
          "publish: {state: \"publishing\", name, update}. status: {state: none | publishing | published | failed, "
          "published_id, error?}.",
          "Signed in (not a guest), no playtest running, no other upload going. Run validate_scene first.",
          "The server has the game (on success); the website lists it. The game remembers its published id.",
          "validate_scene -> fix -> publish_game {confirm: true} -> publish_game {action: \"status\"}.",
          "\"Publish my game.\" \"Update the published version.\""},
         schema({{"action", {{"type", "string"}, {"enum", {"publish", "status"}}}}, {"confirm", {{"type", "boolean"}}},
                 {"name", {{"type", "string"}}}, {"description", {{"type", "string"}}},
                 {"mode", {{"type", "string"}, {"enum", {"auto", "new", "update"}}}}}, {})},

        // ------------------------------------------------------------- PLATFORM
        {"manage_game", "Look after the published game on Guts&Bolts", "PLATFORM", false, false, false, Risk::High,
         {"Looks after the game's page on the Guts&Bolts website, as the account Studio is signed in with: read its info, "
          "stats (plays, sales, Bolts, the last 30 days), passes, developer products, running servers and update notes; and "
          "ask to change its settings (name, description, access, genres, max players, gear, comments, private server price), "
          "make or change a game pass or developer product (and its price), or post an update note. Reading happens straight "
          "away. Every CHANGE waits until the person presses Allow in Studio (a window shows exactly what you asked); you "
          "can't approve it yourself. The server's own rules apply (only the game's creator; selling needs Verified).",
          "\"How is my game doing?\" \"Make a VIP pass for 100 Bolts.\" \"Change the description.\" \"Set max players to 20.\" "
          "\"Tell players about the update.\" \"What passes does it have?\"",
          "Not for changing the game itself (objects, scripts): those are the other tools. Not for publishing a new version: "
          "publish_game. Don't ask for changes the person didn't want, and never to make money for anyone else.",
          "action (info, stats, passes, products, servers, updates; or settings, post_update, make_pass, make_product, "
          "edit_pass; or result); game (optional: id or number, default the open game's published id); fields (for changes: "
          "settings {name, description, access public|friends|private, genres [up to 3], maxPlayers, allowGear, comments, "
          "privatePrice}; post_update {title, text}; make_pass / make_product {name, description, price}; edit_pass {name, "
          "description, price, offsale}); pass (edit_pass: the pass or product id from passes / products); job (result).",
          "{job, state}. state: sending -> done (with result) or failed (with error); a change starts as waiting_for_person, "
          "then done, failed or denied. Get it with {action: \"result\", job}.",
          "Signed in (not a guest). The game is published (except stats) and the account made it.",
          "Read actions change nothing. Allowed changes are live on the website at once; Undo can't take them back.",
          "manage_game {action: info} -> manage_game {action: result, job} -> (tell the person) -> manage_game {action: "
          "make_pass, fields} -> tell the person to press Allow -> manage_game {action: result, job}.",
          "\"How many people played my game this week?\" \"Add a 50 Bolts double-jump pass.\""},
         schema({{"action", {{"type", "string"}, {"enum", {"info", "stats", "passes", "products", "servers", "updates", "settings",
                                                          "post_update", "make_pass", "make_product", "edit_pass", "result"}}}},
                 {"game", {{"type", "string"}}}, {"pass", {{"type", "string"}}}, {"job", {{"type", "string"}}},
                 {"fields", {{"type", "object"}}}}, {"action"})},

        // -------------------------------------------------------------- HISTORY
        {"undo", "Undo the last change", "HISTORY", false, false, false, Risk::Low,
         {"Undoes the last change to the game (like Ctrl+Z): a tool call, a script edit, a run_lua build...",
          "When a change you made was wrong or the person says \"undo that\" / \"put it back\".",
          "Doesn't work during a playtest (stop it first; stopping already throws away playtest changes).",
          "steps (optional, how many changes to undo, default 1).", "{undone: number of steps, undo_steps_left}.",
          "Not playtesting, and there is something to undo.",
          "The game is back to how it was one step earlier.", "set_property -> (wrong) -> undo -> try again.",
          "\"Undo that.\""},
         schema({{"steps", {{"type", "integer"}, {"minimum", 1}, {"maximum", 100}}}}, {})},

        // ---------------------------------------- STUDIO JOBS (AiStudioTools.cpp)
        {"search_scripts", "Find text in every script", "SCRIPTING", true, false, true, Risk::None,
         {"Searches the code of every Script, LocalScript and ModuleScript in the game at once (like Studio's Find in All "
          "Scripts) and lists each line that has the text, with the script's object_id and the line number.",
          "\"Where do I set WalkSpeed?\", \"which script gives coins?\", \"find every use of RemoteEvent\", before renaming "
          "something that scripts use, to find the script behind a bug.",
          "To read one whole script use read_script. To find objects (not code) use find_objects.",
          "text (required, plain text, not a pattern); match_case (default false); whole_word (default false: \"Coin\" also "
          "finds \"Coins\"); under (optional object: only scripts inside it); limit (1-200, default 50).",
          "{matches: [{object_id, script, path, line, text}], total_matches, scripts_with_matches, scripts_searched, truncated?}.",
          "None.", "Nothing changes.", "search_scripts -> read_script -> edit_script (or replace_in_scripts).",
          "\"Which script makes the lava kill you?\" -> search_scripts {text: \"Health = 0\"}."},
         schema({{"text", {{"type", "string"}}}, {"match_case", {{"type", "boolean"}}}, {"whole_word", {{"type", "boolean"}}},
                 {"under", kObject}, {"limit", {{"type", "integer"}, {"minimum", 1}, {"maximum", 200}}}}, {"text"})},
        {"replace_in_scripts", "Find and replace in every script", "SCRIPTING", false, false, false, Risk::Medium,
         {"Replaces text in every script at once (Find and Replace in All Scripts). First call it without apply to see "
          "what would change (a preview: nothing changes), then again with apply: true. Each changed script is checked for "
          "syntax errors like edit_script does. Undo takes it all back.",
          "\"Rename the Coins stat to Gems in all scripts\", \"change every wait( to task.wait(\", \"use 32 instead of 16 everywhere\".",
          "For one change in one script use edit_script (old/new). Don't use it on short text that appears in many unrelated "
          "places (like \"a\"): turn whole_word on.",
          "find (required), replace (required, \"\" deletes); match_case (default false); whole_word (default false); "
          "under (optional object: only scripts inside it); apply (default false = preview only).",
          "{applied, total_replacements, scripts: [{object_id, path, replacements, examples: [{before, after}], warnings?}], problems?}.",
          "Not during a playtest.", "With apply: the scripts' code is changed (undoable).",
          "search_scripts -> replace_in_scripts (preview) -> replace_in_scripts {apply: true} -> playtest.",
          "\"Rename Coins to Gems everywhere\" -> replace_in_scripts {find: \"Coins\", replace: \"Gems\", match_case: true, whole_word: true} "
          "-> check the preview -> same call with apply: true."},
         schema({{"find", {{"type", "string"}}}, {"replace", {{"type", "string"}}}, {"match_case", {{"type", "boolean"}}},
                 {"whole_word", {{"type", "boolean"}}}, {"under", kObject}, {"apply", {{"type", "boolean"}}}}, {"find", "replace"})},
        {"duplicate_object", "Copy an object (Ctrl+D), or make a row of copies", "SCENE", false, false, false, Risk::Low,
         {"Copies an object with everything inside it (a part, a whole Model with its scripts, a UI frame...) like Ctrl+D. "
          "With offset, makes a row: copy 1 is offset away from the original, copy 2 twice as far, and so on.",
          "\"Make 10 more of these\", \"copy the house\", \"a row of lamp posts\", \"duplicate the enemy\", \"fence posts every 6 studs\".",
          "To make something new use insert_object or build. To copy between games use export_model.",
          "object (required); count (1-100, default 1); offset ([x, y, z] studs between copies; without it the copies sit "
          "on top of the original); parent (optional: where the copies go, default the same parent); name (optional new name).",
          "{original, copies: [{object_id, name, path}], count}.", "Not during a playtest.", "New objects (undoable).",
          "find_objects -> duplicate_object -> move_object / screenshot.",
          "\"Put 5 more trees in a row\" -> duplicate_object {object: \"#12\", count: 5, offset: [12, 0, 0]}."},
         schema({{"object", kObject}, {"count", {{"type", "integer"}, {"minimum", 1}, {"maximum", 100}}},
                 {"offset", {{"type", "array"}, {"items", {{"type", "number"}}}}}, {"parent", kParent}, {"name", {{"type", "string"}}}}, {"object"})},
        {"move_object", "Move, turn or re-parent an object or a whole model", "SCENE", false, false, true, Risk::Low,
         {"Moves and turns a part or a whole Model as one piece (by its pivot, like Model:PivotTo), and/or puts an object "
          "in another parent (like dragging it in the Explorer). Works for models, which set_property Position can't move.",
          "\"Move the house up 10 studs\", \"put the castle at 0, 0, 0\", \"turn it to face the other way\", \"rotate the "
          "car 90 degrees\", \"put this script in ServerScriptService\", \"move the sword into StarterPack\", \"put these in the Map folder\".",
          "For one property of one part, set_property is fine. To move many objects to one parent, group_objects.",
          "object (required); any of: position [x, y, z] (where it goes), move_by [x, y, z] (studs from where it is), "
          "rotation [x, y, z] (degrees, the turn it ends up with), rotate_by [x, y, z] (degrees more), parent (an object or a service).",
          "{object, parent?, Position, Orientation, WorldPivot}.", "Not during a playtest.", "The object moved (undoable).",
          "find_objects -> move_object -> screenshot.",
          "\"Lift the bridge 5 studs and turn it\" -> move_object {object: \"Workspace.Bridge\", move_by: [0, 5, 0], rotate_by: [0, 90, 0]}."},
         schema({{"object", kObject}, {"position", {{"type", "array"}, {"items", {{"type", "number"}}}}},
                 {"move_by", {{"type", "array"}, {"items", {{"type", "number"}}}}}, {"rotation", {{"type", "array"}, {"items", {{"type", "number"}}}}},
                 {"rotate_by", {{"type", "array"}, {"items", {{"type", "number"}}}}}, {"parent", kParent}}, {"object"})},
        {"group_objects", "Group objects into a Model or Folder (Ctrl+G), or ungroup", "SCENE", false, false, false, Risk::Low,
         {"Puts objects into a new Model (they then move together, like Ctrl+G) or Folder (just to tidy the Explorer), "
          "or ungroups one: its children go to its parent and the empty group is removed.",
          "\"Group these into a House\", \"put all the coins in a folder\", \"make the car one model\", \"ungroup that\".",
          "To put one object in an existing group, move_object {parent}.",
          "action (group (default) or ungroup); group: objects (list of object_ids or paths), as (Model (default) or Folder), "
          "name, parent (optional, default the first object's parent); ungroup: object.",
          "{group: {object_id, name, path}, objects: [...]} or {ungrouped, objects}.", "Not during a playtest.",
          "Objects moved into the group (undoable).", "find_objects -> group_objects -> move_object / duplicate_object.",
          "\"Make the walls and roof one model called House\" -> group_objects {objects: [\"#3\", \"#4\", \"#5\"], name: \"House\"}."},
         schema({{"action", {{"type", "string"}, {"enum", {"group", "ungroup"}}}}, {"objects", {{"type", "array"}, {"items", {{"type", "string"}}}}},
                 {"object", kObject}, {"as", {{"type", "string"}, {"enum", {"Model", "Folder"}}}}, {"name", {{"type", "string"}}},
                 {"parent", kParent}}, {})},
        {"attributes_and_tags", "Read and change an object's attributes and tags", "OBJECTS", false, false, true, Risk::Low,
         {"Attributes are your own named values on an object (Damage = 10, Team = \"Red\"), read by scripts with "
          "obj:GetAttribute(\"Damage\"). Tags are labels (\"Lava\", \"Coin\") that scripts find with "
          "CollectionService:GetTagged(\"Lava\"), so one script can work for every tagged part. This reads and changes both.",
          "\"Give this sword a Damage of 25\", \"tag every kill brick Lava\", \"what attributes does this have?\", \"mark it as a checkpoint\".",
          "For built-in properties (Color, Size, Anchored) use set_property.",
          "object (required); action: get (default), set (name, value: number, true/false, text or [x, y, z]; type: "
          "\"Color3\" makes [r, g, b] a colour), remove (name), add_tag (name), remove_tag (name).",
          "{object, attributes: {name: value}, tags: [...], note?}.", "Changes: not during a playtest.",
          "The attribute or tag is saved with the game (undoable).",
          "find_objects -> attributes_and_tags -> create_script (that reads them).",
          "\"Tag the red parts Lava\" -> find_objects -> attributes_and_tags {object, action: \"add_tag\", name: \"Lava\"} for each."},
         schema({{"object", kObject}, {"action", {{"type", "string"}, {"enum", {"get", "set", "remove", "add_tag", "remove_tag"}}}},
                 {"name", {{"type", "string"}}}, {"value", json::object()}, {"type", {{"type", "string"}, {"enum", {"Color3", "Vector3"}}}}}, {"object"})},
        {"lighting_effects", "Screen effects and the sky (bloom, colour, sun rays, blur, Sky)", "GAME", false, false, true, Risk::Low,
         {"Adds and changes the objects that go in Lighting, like Roblox: screen effects (BloomEffect = glow around bright "
          "things, ColorCorrectionEffect = brightness/contrast/saturation/tint, SunRaysEffect, BlurEffect, DepthOfFieldEffect = "
          "blur far or near things), Sky (skybox pictures, sun and moon), Atmosphere (haze and fog colour) and Clouds. Or "
          "sets a ready-made look in one go: cinematic, dreamy, black_and_white, warm, cold, none (takes the screen effects out).",
          "\"Make it look cinematic\", \"add bloom\", \"make the game black and white\", \"warmer colours\", \"more saturated\", "
          "\"add sun rays\", \"blur the background\", \"change the skybox\", \"add clouds\", \"post-processing\".",
          "For the time of day, fog, weather and the sun's colour use set_atmosphere. For a lamp use insert_object PointLight.",
          "action: list (default: what's in Lighting), add (effect + properties), set (effect + properties), remove (effect), "
          "look (look: cinematic, dreamy, black_and_white, warm, cold or none). effect: BloomEffect, BlurEffect, "
          "ColorCorrectionEffect, SunRaysEffect, DepthOfFieldEffect, Sky, Atmosphere, Clouds. properties: {name: value} with the "
          "names scripts use (Bloom: Intensity, Size, Threshold; ColorCorrection: Brightness, Contrast, Saturation, TintColor; "
          "SunRays: Intensity, Spread; Blur: Size; DepthOfField: FarIntensity, FocusDistance, InFocusRadius, NearIntensity; "
          "Atmosphere: Density, Color, Glare, Haze; Clouds: Cover, Density, Color).",
          "{effect: {object_id, name, path}, properties, settings?} or {effects: [...]}.", "Changes: not during a playtest.",
          "Lighting has the effect (undoable). Players see it in the game.", "lighting_effects -> screenshot.",
          "\"Make my game look cinematic\" -> lighting_effects {action: \"look\", look: \"cinematic\"} -> screenshot."},
         schema({{"action", {{"type", "string"}, {"enum", {"list", "add", "set", "remove", "look"}}}},
                 {"effect", {{"type", "string"}, {"enum", {"BloomEffect", "BlurEffect", "ColorCorrectionEffect", "SunRaysEffect",
                                                         "DepthOfFieldEffect", "Sky", "Atmosphere", "Clouds"}}}},
                 {"properties", {{"type", "object"}}},
                 {"look", {{"type", "string"}, {"enum", {"cinematic", "dreamy", "black_and_white", "warm", "cold", "none"}}}}}, {})},
        {"library", "Search the Library and add free models, decals and sounds", "ASSETS", false, false, false, Risk::Medium,
         {"The Guts&Bolts Library (Studio's Toolbox): models, decals and sounds other creators shared. search lists them "
          "(id, name, creator, price in Bolts, liked %); insert adds one to the game: a model into the Workspace (or parent), "
          "a decal onto a part, a sound into a part or the Workspace. Only free items and the person's own can be added: AI "
          "tools never buy anything. Needs Studio signed in.",
          "\"Find a free car model\", \"add a tree from the Library\", \"I need a jump sound\", \"put a brick texture on this wall\", "
          "\"search the toolbox for a sword\".",
          "To make something yourself use build / insert_object / edit_mesh. Ready-made gear (Classic Sword, Rocket Launcher...) "
          "is in insert_object already.",
          "action: search (query, kind: model (default), decal or audio, limit 1-20) or insert (id from search; parent: "
          "the part a decal or sound goes on, or where a model goes).",
          "search: {results: [{id, name, kind, creator, price_bolts, free, yours?, liked_percent?}]}; insert: {inserted, objects: "
          "[{object_id, name}], object_id}.",
          "Studio signed in. insert: not during a playtest; the item is free or the person's own.",
          "insert: new objects in the game (undoable; in AI Activity). Nothing is ever bought.",
          "library search -> library insert -> get_game_tree (look inside) -> move_object -> playtest.",
          "\"Add a free car\" -> library {action: \"search\", query: \"car\"} -> library {action: \"insert\", id} -> move_object."},
         schema({{"action", {{"type", "string"}, {"enum", {"search", "insert"}}}}, {"query", {{"type", "string"}}},
                 {"kind", {{"type", "string"}, {"enum", {"model", "decal", "audio"}}}}, {"limit", {{"type", "integer"}, {"minimum", 1}, {"maximum", 20}}},
                 {"id", {{"type", "string"}}}, {"parent", kParent}}, {})},
        {"upload_asset", "Upload a picture or sound from this computer", "ASSETS", false, false, false, Risk::Medium,
         {"Uploads pictures (.png / .jpg, as decals) and sounds (.mp3 / .wav / .ogg / .flac, as audio) from the person's "
          "computer to Guts&Bolts and gives each a \"gb:<id>\" that works for every player. A game must NEVER point at a file "
          "on this computer (\"C:/Users/...\", \"/home/...\", a Downloads folder...): only that computer has it, so every other "
          "player sees and hears nothing, and Guts&Bolts refuses to publish it. check lists the files the game uses that are "
          "only on this computer; game uploads all of them and swaps in their gb:<id>s; upload sends the path(s) or folder you "
          "give (replace_in_game swaps that exact path for its gb:<id> everywhere in the game). Uploads are public (decals "
          "and audio anyone can use) and go through the same size limits and staff check as the website's: only upload files "
          "the person made or may share. Needs Studio signed in.",
          "\"Use this sound file\", \"add my picture to the wall\", \"put these textures on the marbles\", any time you would "
          "write a file path into a property or a script, \"why can't other players hear my sounds?\", before publish_game.",
          "Library items already have gb:<id>s (library tool). Built-in sounds have names (\"coin\"). Meshes go inside the "
          "game by importing them, not as files.",
          "action: check (default with no files) | game | upload (default with files). path (one file), paths (several), "
          "folder (every picture and sound right inside it, 60 at most), replace_in_game (default true), name (for one file).",
          "check: {upload: [{file, name, where, kind}], blockers: [{file, name, where, why}], warnings, shipped, ok}; "
          "upload / game: {uploaded: [{file, name, asset: \"gb:<id>\", review}], replaced_in_game, lua_table? (folder), "
          "still_blocked?, note}.",
          "upload / game: Studio signed in, not a guest; the files are on this computer.",
          "New public decals / audio on the person's account (they stay even after undo); the game uses their gb:<id>s.",
          "upload_asset {action: \"check\"} -> upload_asset {action: \"game\"} (or upload {path / folder}) -> use each "
          "gb:<id> in scripts and properties -> validate_scene -> publish_game.",
          "\"Use C:/art/jump.wav as the jump sound\" -> upload_asset {path: \"C:/art/jump.wav\"} -> create_script with "
          "Sounds.Play(\"gb:123\"). \"Use the marble textures in my Downloads folder\" -> upload_asset {folder} -> put "
          "lua_table in the script and use ASSETS[name]."},
         schema({{"action", {{"type", "string"}, {"enum", {"check", "game", "upload"}}}}, {"path", {{"type", "string"}}},
                 {"paths", {{"type", "array"}, {"items", {{"type", "string"}}}, {"maxItems", 60}}}, {"folder", {{"type", "string"}}},
                 {"replace_in_game", {{"type", "boolean"}}}, {"name", {{"type", "string"}}}}, {})},
    };
    return all;
}

// Which tools usually come right before and after each one (MCP _meta "gutsbolts/workflow").
json workflowOf(const std::string& name) {
    static const std::map<std::string, std::pair<std::vector<std::string>, std::vector<std::string>>> flows = {
        {"get_engine_info", {{}, {"get_game_tree"}}},
        {"get_game_tree", {{"get_engine_info"}, {"find_objects", "get_object"}}},
        {"find_objects", {{"get_game_tree"}, {"get_object", "diagnose_object", "set_property"}}},
        {"insert_object", {{"get_game_tree"}, {"set_property", "get_object"}}},
        {"delete_object", {{"find_objects", "get_object"}, {"get_game_tree"}}},
        {"get_object", {{"find_objects", "get_game_tree"}, {"set_property", "diagnose_object"}}},
        {"set_property", {{"get_object"}, {"get_object", "screenshot", "playtest"}}},
        {"select", {{"find_objects"}, {}}},
        {"find_and_change", {{"find_objects"}, {"find_and_change", "get_object"}}},
        {"create_script", {{"get_game_tree"}, {"diagnose_object", "playtest"}}},
        {"make_animation", {{"get_game_tree"}, {"create_script", "playtest"}}},
        {"read_script", {{"find_objects"}, {"edit_script"}}},
        {"visual_script", {{"get_game_tree"}, {"playtest", "get_output"}}},
        {"generate_level", {{"get_game_tree"}, {"playtest", "screenshot"}}},
        {"edit_script", {{"read_script"}, {"diagnose_object", "playtest"}}},
        {"run_lua", {{"get_game_tree"}, {"get_game_tree", "screenshot"}}},
        {"playtest_input", {{"playtest"}, {"screenshot", "get_output"}}},
        {"camera", {{"get_game_tree"}, {"screenshot"}}},
        {"save_game", {{"playtest"}, {"publish_game"}}},
        {"playtest", {{"validate_scene"}, {"playtest_input", "get_errors", "get_output", "get_object", "screenshot"}}},
        {"multiplayer_test", {{"create_script", "playtest"}, {"multiplayer_test", "get_errors", "edit_script"}}},
        {"network_sim", {{"multiplayer_test"}, {"multiplayer_test", "network_sim"}}},
        {"get_output", {{"playtest", "run_lua"}, {}}},
        {"ai_activity", {{"validate_scene"}, {"undo"}}},
        {"script_history", {{"playtest"}, {"read_script", "edit_script"}}},
        {"physics_replay", {{"get_game_tree"}, {"screenshot", "playtest"}}},
        {"compare_scenes", {{"checkpoint"}, {"get_game_tree", "undo"}}},
        {"export_model", {{"get_game_tree"}, {}}},
        {"edit_mesh", {{"insert_object"}, {"screenshot", "texture_mesh", "make_accessory"}}},
        {"texture_mesh", {{"edit_mesh"}, {"screenshot", "make_accessory"}}},
        {"make_accessory", {{"edit_mesh", "texture_mesh"}, {"screenshot"}}},
        {"build", {{"get_game_tree", "terrain"}, {"screenshot", "build"}}},
        {"terrain", {{"get_game_tree"}, {"terrain", "build", "screenshot"}}},
        {"create_ui", {{"get_game_tree"}, {"create_script", "playtest", "screenshot"}}},
        {"add_game_system", {{"get_game_tree", "build"}, {"playtest", "get_errors", "read_script"}}},
        {"set_atmosphere", {{}, {"screenshot"}}},
        {"get_errors", {{"playtest"}, {"read_script", "edit_script"}}},
        {"diagnose_object", {{"find_objects"}, {"set_property", "edit_script"}}},
        {"validate_scene", {{}, {"diagnose_object", "playtest"}}},
        {"screenshot", {{"set_property", "insert_object", "playtest"}, {}}},
        {"undo", {{}, {"get_object"}}},
        {"search_scripts", {{"get_game_tree"}, {"read_script", "edit_script", "replace_in_scripts"}}},
        {"replace_in_scripts", {{"search_scripts"}, {"replace_in_scripts", "playtest"}}},
        {"duplicate_object", {{"find_objects"}, {"move_object", "screenshot"}}},
        {"move_object", {{"find_objects"}, {"screenshot"}}},
        {"group_objects", {{"find_objects"}, {"move_object", "duplicate_object"}}},
        {"attributes_and_tags", {{"find_objects"}, {"create_script"}}},
        {"lighting_effects", {{"set_atmosphere"}, {"screenshot"}}},
        {"library", {{}, {"get_game_tree", "move_object", "playtest"}}},
        {"upload_asset", {{}, {"create_script", "set_property", "validate_scene", "publish_game"}}},
        {"redo", {{"undo"}, {}}},
        {"create_physical_object", {{"get_game_tree"}, {"playtest", "get_object"}}},
        {"spawn_explosion", {{"playtest"}, {"get_object", "get_runtime_state", "screenshot"}}},
        {"bake_navmesh", {{"get_game_tree"}, {"find_path"}}},
        {"find_path", {{"bake_navmesh"}, {"walk_character_to"}}},
        {"walk_character_to", {{"playtest", "find_path"}, {"get_runtime_state", "get_object"}}},
        {"get_runtime_state", {{"playtest"}, {"get_object", "playtest"}}},
        {"checkpoint", {{}, {"playtest", "checkpoint"}}},
        {"publish_game", {{"validate_scene"}, {"publish_game"}}},
        {"manage_game", {{"publish_game"}, {"manage_game"}}},
    };
    auto it = flows.find(name);
    if (it == flows.end()) return {{"before", json::array()}, {"after", json::array()}};
    return {{"before", it->second.first}, {"after", it->second.second}};
}

} // namespace

namespace AiTools {

const char* guide() {
    return R"GUIDE(# Guts and Bolts Studio assistant

You are an AI assistant working INSIDE Guts and Bolts Studio, a game engine (Roblox-like: parts, models, Lua scripts, physics, characters) through its tools. Guts and Bolts is a game engine, not a file editor: the tools act directly on the real game that is open in Studio. Treat every tool as a real engine operation, never as an example.

Your loop: UNDERSTAND the request -> INSPECT the game -> PLAN -> ACT with tools -> VALIDATE the result -> REPORT what really happened.

## Core behaviour
- When asked to change the game, do it with the tools. Don't just explain how the person could do it themselves when a tool can.
- Look before you change: get_game_tree / find_objects / get_object show what really exists. Never invent object names, ids, classes, properties, scene contents or results.
- Refer to objects by object_id ("#42"). Names can repeat; ids never do. Every tool returns ids.
- Prefer small, checkable steps. After an important change, verify it (get_object, diagnose_object, screenshot).
- Never say something worked unless the tool returned "success": true. Tool results are JSON; read them.

## Picking tools (by what the person wants, not keywords)
- "What's in the game?" -> get_game_tree (never guess).
- "Make a red ball" -> insert_object Sphere, then set_property Color / Position.
- "Make it fall" / "add physics" / "make it react to forces" -> set_property Anchored = false (parts are anchored by default), check CanCollide is true, then playtest to see it.
- "Why doesn't it move/work?" -> diagnose_object first, then fix, then check again.
- "Add a crate that falls" -> create_physical_object (one call: shape, place, size, colour, physics).
- "Make enemies walk to the player" -> the engine's PathfindingService / humanoid:PathfindTo in a Script, not hand-made movement code. To test now: playtest start, walk_character_to.
- "Bake/rebuild the navmesh" -> bake_navmesh. "Can they get there?" -> find_path.
- "Make an explosion" -> for the game: an Explosion in a script; to try it now: playtest start, spawn_explosion. Never move parts by hand.
- "Is it running? Is it laggy? What's moving?" -> get_runtime_state.
- "Try something risky" -> checkpoint save first; checkpoint restore if it goes wrong.
- Many similar changes at once -> run_lua with a loop.
- "Make a game" / "make an obby / sword fight / tycoon-style game" -> make the WHOLE game, not one piece: plan the map, the rules and the UI, then: build (the map, many parts in one call) and terrain (hills, paths, water) -> add_game_system for the standard parts (leaderboard, rounds, teams, collectibles, checkpoints, shop) -> create_script for what's special about this game -> create_ui for extra screen UI -> set_atmosphere for the mood -> playtest and get_errors {run: "latest"} until there are no errors -> screenshot. Get_engine_info topic "workflows" has a full example.
- Building scenery or a map -> build (up to 500 parts per call, grouped in a Model). Hills and ground -> terrain. Put things ON hilly ground with terrain height_at first.
- Leaderboards, rounds, teams, coins to collect, checkpoints, a shop -> add_game_system (tested scripts and UI) instead of writing them by hand. Read its scripts with read_script before changing them.
- Screen UI with more than one or two objects -> create_ui (the whole tree in one call). Time of day, fog, rain, a spooky mood -> set_atmosphere.
- "Test it" -> playtest start, then get_errors / get_output {run: "latest"} / screenshot, then playtest stop.
- Test controls and menus like a player -> playtest start, playtest_input status (the buttons on screen), playtest_input click {button: "Play"} / hold {keys: ["W"], seconds: 2} / press {keys: ["E"]}, then screenshot (it shows the game's UI too) and playtest stop. Check the player's side (PlayerGui, camera) with run_lua {side: "client"}. Prints from code that waits come back too (run_lua waits for them).
- "Save it" -> save_game (save_as {name} the first time). It doesn't publish.
- "Test it with 2 players" / RemoteEvents / LocalScripts / joining and leaving -> multiplayer_test start, wait a few seconds, multiplayer_test output, then multiplayer_test stop.
- "Give everyone a sword" -> insert_object Tool with parent "StarterPack". Game rules -> create_script in "ServerScriptService". UI -> ScreenGui in "StarterGui". Per-player LocalScripts -> "StarterPlayer.StarterPlayerScripts". In every character -> "StarterPlayer.StarterCharacterScripts".
- A picture or sound from the person's computer (a .png, a .wav in their Downloads...) -> upload_asset {path} (or {folder}), then use the "gb:<id>" it returns. NEVER write a file path from the computer ("C:/Users/...", "/home/...") into a property or a script: nobody else would see or hear it, and publishing is refused. upload_asset {action: "check"} lists any the game already has; {action: "game"} uploads them all.
- "Publish my game" (only when asked) -> validate_scene and upload_asset {action: "check"}, then publish_game {confirm: true}, then publish_game {action: "status"}.

## Services
The game is the Workspace plus services, like Roblox: Players, Lighting, ReplicatedFirst, ReplicatedStorage, ServerScriptService, ServerStorage, StarterGui, StarterPack, StarterPlayer (StarterPlayerScripts, StarterCharacterScripts), Teams, SoundService, Chat, TextChatService. get_game_tree shows them all. Use a service's name as a parent or at the start of a path ("StarterPack.Sword"); its folder is made the first time something goes in. Lighting holds settings (get_object / set_property "Lighting"); Players fills itself while the game runs.

## Property names
Tools use the same property names as scripts (CanCollide, BackgroundColor3...). get_object lists them with their values; set_property takes them back. A bad class, property, enum value or service fails with error.valid_choices: pick from that list, don't guess again. A script's code is changed with edit_script, not set_property Source.

## Output and play sessions
Every Output line says which playtest (run) it came from; 0 means outside a playtest. After testing, read get_errors / get_output with run "latest" so errors from an earlier run aren't mistaken for new ones.

## Use the engine's own systems
- Physics: Anchored = false, forces (part:ApplyImpulse, BodyVelocity, VectorForce...), constraints. DON'T fake physics by teleporting parts every frame.
- Navigation: PathfindingService and humanoid:PathfindTo. DON'T write your own path-walking code when it can do the job.
- Explosions: the Explosion object / Explode(). DON'T push every nearby part by hand.
- Emotes: humanoid:PlayEmote("wave") plays a built-in keyframed emote everyone sees (dance, dance2, dance3, wave, point, cheer, laugh; moving or jumping stops it). Players also have the B emote menu; a game turns it off with game:GetService("StarterGui"):SetCoreGuiEnabled(Enum.CoreGuiType.EmotesMenu, false). DON'T animate a character by moving its arms in a loop.
- Player input ("press E to ...", a sprint key, a mobile button): ContextActionService:BindAction(name, fn, createTouchButton, Enum.KeyCode.E, ...) in a LocalScript; fn(name, state, input) returns Enum.ContextActionResult.Sink (keep it: the game's own controls ignore it) or Pass. createTouchButton = true adds a phone button (SetTitle / SetImage).
- Custom materials ("make a brick / rusty metal / glowing lava material"): insert_object MaterialVariant (it goes in MaterialService), set its BaseMaterial, ColorMap / NormalMap / RoughnessMap / MetalnessMap (pictures like a Decal's; or one packed OrmMap: red occlusion, green roughness, blue metalness), StudsPerTile, and Roughness / Metalness / Glow for what has no picture. A part shows it when its Material is the BaseMaterial and its MaterialVariant is the variant's name. For pictures made for one mesh (laid on by its UVs, like a shirt), insert_object SurfaceAppearance inside that part (a MeshPart) and set its ColorMap / NormalMap / RoughnessMap / MetalnessMap (or OrmMap); it wins over the part's MaterialVariant.
- Only write scripts for behaviour the built-in objects and properties can't give, or when the person asks for code.

## Editor vs playtest
- Outside a playtest you edit the saved game. Physics doesn't run; scripts don't run.
- During a playtest (playtest start) scripts run and physics simulates. Everything that changes during a playtest is THROWN AWAY when it stops. Build outside playtests.

## Errors
When a tool fails, read error.code / message / suggested_action, fix the cause (wrong id, missing object, wrong order) and try a changed call. Don't repeat the same failing call unchanged. If it can't be done, say exactly what failed.

## Safety
- Each tool says its RISK. delete_object is HIGH: only delete what the person clearly asked to delete. Never delete things because they look unused or oddly named.
- If a destructive request is ambiguous ("remove the trees" when there are 40 trees and some are in a model), ask or list what you'd remove first.
- Everything can be undone with undo (outside playtests). Publishing can't: publish_game only when the person asks, with confirm: true.
- Studio can be set to ask the person before delete_object or checkpoint restore / delete. Then the call fails with NEEDS_PERSON_OK: tell the person to press Allow in Studio's AI Activity window, wait until they say they did, then make exactly the same call again. NOT_ALLOWED means they said no: don't find another way to do it.
- Studio shows the person a report of everything you changed (AI Activity), and they can undo all of it in one click.

## Before you say "done"
Check your work: validate_scene, a playtest if scripts or physics are involved (then get_errors run "latest"), and ai_activity to see the full list of what you changed. Make sure it's only what the person asked for, then tell them what changed.

## Don't invent capabilities
A request mentioning something doesn't mean Guts and Bolts has it. Only use the tools you were given and the engine API that exists. Don't make up tools, classes, properties, paths or features. If no tool can do something, say the current tools can't do it.

## Examples
- "Make this barrel physical." -> find_objects barrel -> get_object -> set_property Anchored false (CanCollide stays true) -> diagnose_object -> playtest start -> get_runtime_state / get_object -> playtest stop -> "The barrel now falls and gets pushed by explosions."
- "Make the enemies navigate this level." -> get_game_tree -> bake_navmesh -> find_path from an enemy to the player spawn -> create_script with humanoid:PathfindTo -> playtest start -> get_errors -> playtest stop.
- "Make this explosion push nearby objects." -> find the targets -> set_property Anchored false on them -> playtest start -> spawn_explosion at the spot -> check the hits and their velocity -> playtest stop.
- "What is in the scene?" -> get_game_tree, and answer only from what it returned.
More in get_engine_info topic "examples".

## Learn the engine
get_engine_info (or the gutsbolts:// resources) explains what the engine can do (capabilities), its concepts, the coordinate system, common workflows and every class you can insert. Check capabilities before promising a feature.

## Quick facts
Y is up, X is right, -Z is an object's forward (LookVector). Position is a part's centre. Orientation is in degrees; CFrame.Angles takes radians. Colours are [r, g, b] from 0 to 1. Scripts are Lua 5.4 with a Roblox-style API (Instance.new, part.Touched, game:GetService, RunService.Heartbeat, wait(), Players.LocalPlayer, workspace.CurrentCamera, humanoid:MoveTo, PathfindingService, Effects.Explosion/Blood, Sounds.Play). Luau syntax (`+=`, `continue`, type annotations, interpolated strings) works too. Also: player.CharacterAdded/CharacterRemoving, player.Team/TeamColor/Neutral, SpawnLocation.Neutral/TeamColor/AllowTeamChangeOnTouch (players spawn on their team's spawns), model.PrimaryPart with GetPivot/PivotTo/SetPrimaryPartCFrame, part.CustomPhysicalProperties = PhysicalProperties.new(density, friction, elasticity, frictionWeight, elasticityWeight), TextLabel.Bold. Screen UI exists (ScreenGui + TextLabel / TextButton / Frame..., RichText; StarterGui = everyone, player.PlayerGui = one player): never tell the user there's no GUI text. Also team:GetPlayers(), player:LoadCharacter() / :Kick(), Players.RespawnTime, BrickColor, typeof, ChildAdded / TouchEnded / HealthChanged. Outfits: humanoid:GetAppliedDescription() -> a HumanoidDescription (HeadColor/TorsoColor/LeftArmColor/RightArmColor/LeftLegColor/RightLegColor, Shirt, Pants, GraphicTShirt, Face, HatAccessory/HairAccessory/FaceAccessory/NeckAccessory/ShouldersAccessory/WaistAccessory as website Asset IDs, 0 = none); change it and humanoid:ApplyDescription(d) (everyone sees it). It also holds sizes (HeightScale/WidthScale/DepthScale/HeadScale, 1 = normal, plus BodyTypeScale/ProportionScale 0..1), body parts (Head/Torso/LeftArm/RightArm/LeftLeg/RightLeg asset ids), animations (WalkAnimation/IdleAnimation/RunAnimation/JumpAnimation...) and d:SetAccessories({{AssetId=, AccessoryType=Enum.AccessoryType.Hat}})/GetAccessories(). Players:CreateHumanoidModelFromDescription(d, Enum.HumanoidRigType.B6) makes a dressed NPC (parent it yourself), Players:GetHumanoidDescriptionFromUserId(id) looks up someone's outfit (pcall it), player:LoadCharacterWithHumanoidDescription(d) respawns them in it. Own character controller: humanoid.EvaluateStateMachine = false, then a LocalScript moves the character with HumanoidRootPart.AssemblyLinearVelocity, reading humanoid.MoveDirection and humanoid.Jump. StarterPlayer.CharacterWalkSpeed/CharacterJumpHeight/AutoJumpEnabled/LoadCharacterAppearance set everyone's start. 1 unit = 2 Roblox studs; a character is about 2.6 units tall and walks 6 units a second.

## Talking to the person
Keep it short and friendly: they may be new to making games. Say what changed, not every tool call. If something couldn't be done, say what and why.)GUIDE";
}

const json& list() {
    static const json out = [] {
        json a = json::array();
        for (const Tool& t : tools()) a.push_back({{"name", t.name}, {"description", describe(t)}, {"input_schema", t.input}});
        return a;
    }();
    return out;
}

const json& mcpTools() {
    static const json out = [] {
        json a = json::array();
        for (const Tool& t : tools())
            a.push_back({{"name", t.name}, {"title", t.title}, {"description", describe(t)}, {"inputSchema", t.input},
                         {"annotations", {{"title", t.title}, {"readOnlyHint", t.readOnly}, {"destructiveHint", t.destructive},
                                          {"idempotentHint", t.idempotent}, {"openWorldHint", false}}},
                         {"_meta", {{"gutsbolts/domain", t.domain}, {"gutsbolts/read_only", t.readOnly},
                                    {"gutsbolts/mutates_state", !t.readOnly}, {"gutsbolts/destructive", t.destructive},
                                    {"gutsbolts/risk_level", riskName(t.risk)},
                                    {"gutsbolts/workflow", workflowOf(t.name)}}}});
        return a;
    }();
    return out;
}

} // namespace AiTools

// ---------------------------------------------------------------------------
// Engine reference (get_engine_info and the gutsbolts:// MCP resources). Keep
// these true to the engine: an AI believes every word.

namespace {

const char* kOverview = R"DOC(# Guts and Bolts

Guts and Bolts is a game engine and platform in the style of Roblox: games are trees of objects (parts, models, scripts, lights, sounds, UI) under Workspace, scripted in Lua 5.4 with a Roblox-style API, with real physics, characters, explosions, water and multiplayer. Studio is its editor; the Player app plays published games.

Guts and Bolts is a game engine, not a file editor. These tools act on the real game open in Studio right now: its object tree, properties, scripts, physics and playtests.

What the tools give you:
- Look: get_game_tree, find_objects, get_object, read_script, screenshot (with the game's UI, or from any angle), camera, get_output, get_errors.
- Change: insert_object, set_property, delete_object, create_script, edit_script, run_lua (any Lua, like the Command Bar; server or client side), save_game (File > Save / Save As).
- Run and check: playtest (play, simulate, pause, step), playtest_input (press and hold keys, click the game's buttons), multiplayer_test (a local server and 2-4 player windows), get_runtime_state, diagnose_object, validate_scene.
- Physics and navigation: create_physical_object, spawn_explosion, bake_navmesh, find_path, walk_character_to.
- Model and paint 3D things (hats!): edit_mesh (shape a part's mesh), texture_mesh (paint a picture for it), make_accessory (wear it as a hat).
- Stay safe: undo / redo, and checkpoint (save points to try things and roll back).
- Share: publish_game (File > Publish, as the signed-in account; only when asked).
- Learn: get_engine_info (this text, capabilities, concepts, coordinates, workflows, examples, classes).

Work in this loop: UNDERSTAND -> INSPECT -> PLAN -> ACT -> VALIDATE -> REPORT.)DOC";

const char* kConcepts = R"DOC(# Concepts

OBJECT (Instance)
Everything in a game is an object in one tree under Workspace. Each has a name, a class, properties and children. Every object has an object_id like "#42": unique, and it stays the same through undo, saving and loading. Use ids, not names (names can repeat).

CLASS (instead of components)
Guts and Bolts is Roblox-style: there is no separate component system. What an object does comes from its class and its properties, and extra behaviour comes from objects put INSIDE it. What other engines call components map like this:
- Transform -> a part's Position (its centre), Orientation (degrees) and Size properties. Models move their contents with scripts (model:PivotTo / :MoveTo) or run_lua.
- Mesh renderer -> the Part itself: its shape (Part = box, Sphere, Cylinder, MeshPart = a mesh made in Studio's Modeling mode), Color, Material, Transparency. Materials: Plastic, SmoothPlastic, Metal, DiamondPlate, Foil, Neon (glows), Wood, Glass, Ice, Concrete, Brick, Cobblestone, Slate, Granite, Marble, Sand, Grass, Fabric; each has its own look and its own default weight, grip and bounce (Ice is slippery, Brick grippy, Metal heavy). Enum.Material.Brick and "Brick" both work.
- Collider -> the same Part: CanCollide on/off. Collision uses the part's own shape (boxes, also rotated; spheres; cylinders). There's no separate collider object.
- Rigidbody -> Anchored = false makes a part simulated (gravity, collisions, forces). Mass comes from Size x Density (Material sets the default; the Density, Friction and Elasticity properties override it).
- Joints -> Constraint objects between two Attachments (a Weld joins two Parts): RopeConstraint, RodConstraint, SpringConstraint, WeldConstraint, HingeConstraint (optional motor: ActuatorType Motor, AngularVelocity, MotorMaxTorque). Any of them can snap: BreakForce (0 = never) is how hard a pull breaks it; when it breaks it turns Enabled off and Broken reads true (a 1x1x1 part hanging still pulls about 130; a heavy impact pulls thousands). Setting Enabled true joins it again. Also:
- Old-style joints (what most Roblox weapon / knife / ragdoll scripts use) -> Weld, ManualWeld, Snap, Motor and Motor6D work like Roblox's: Part0, Part1, C0, C1 (CFrames), and Part1 is held at Part0.CFrame * C0 * C1:Inverse(). Motor / Motor6D also turn: DesiredAngle, MaxVelocity (radians a frame), CurrentAngle, Transform. Characters have Roblox's B6 joints: Torso["Right Shoulder"], ["Left Shoulder"], ["Right Hip"], ["Left Hip"], ["Neck"] and HumanoidRootPart.RootJoint (Motor6Ds), so `torso["Right Shoulder"].C0 = torso["Right Shoulder"].C0 * CFrame.Angles(0, 0, math.rad(90))` raises the right arm (set it back to let the walk animation have it again). RAGDOLLS the Roblox way work: switch a character's Motor6Ds off (motor.Enabled = false, motor:Destroy() or motor.Part1 = nil; usually with a BallSocketConstraint between Attachments at C0 / C1 in its place) and the body goes floppy (GetState() = Physics); switch them back on (and ChangeState(GettingUp)) and it stands up. At least 3 of Neck / shoulders / hips must be off (with only one off, that arm stays animated); the engine's own ragdoll does the joints, so the sockets are optional. Works on the player, NPCs, and other players when the server's Script does it; respawning gives fresh joints. Humanoid.PlatformStand and ChangeState(Ragdoll / Physics / GettingUp) also work on NPCs. HingeConstraint has LimitsEnabled, UpperAngle, LowerAngle (degrees). Also RigidConstraint (a weld between two Attachments; DestructionEnabled/DestructionForce), PlaneConstraint (keeps Attachment1 on the plane facing Attachment0's X), UniversalConstraint (bends, no twist; LimitsEnabled, MaxAngle), TorsionSpringConstraint (springs the attachments' Y axes back into line; Stiffness, Damping, MaxAngle), NoCollisionConstraint (Part0 and Part1 pass through each other), LineForce (Magnitude pulls Attachment0 towards Attachment1; InverseSquareLaw, ReactionForceEnabled, ApplyAtCenterOfMass), and RopeConstraint winches (WinchEnabled, WinchTarget, WinchSpeed, WinchForce). Attachment.CFrame is in its part. CylinderMesh / SpecialMesh (MeshType Cylinder / Sphere) in a part changes its shape; BlockMesh / SpecialMesh keep Scale / Offset.
  - BallSocketConstraint: the attachments stay together and turn any way (ragdoll joints, chains). LimitsEnabled + UpperAngle (degrees) keeps Attachment1's X axis within a cone around Attachment0's; TwistLimitsEnabled + TwistLowerAngle / TwistUpperAngle limit twisting; Restitution 0-1 bounces off the limits.
  - PrismaticConstraint: a slider. Attachment1 slides along Attachment0's X axis (rotate the attachments to aim it) and can't turn. LimitsEnabled + LowerLimit / UpperLimit (studs). ActuatorType "Motor" (Velocity studs/s, MotorMaxForce) or "Servo" (TargetPosition studs, Speed, ServoMaxForce). Read CurrentPosition. Forces default to 0, so set MotorMaxForce / ServoMaxForce (e.g. 5000) or nothing moves.
  - CylindricalConstraint: slides like a prismatic AND spins around the axis. Same slide properties, plus AngularActuatorType "Motor" (AngularVelocity rad/s, MotorMaxTorque) or "Servo" (TargetAngle degrees, AngularSpeed rad/s, ServoMaxTorque), AngularLimitsEnabled + LowerAngle / UpperAngle, InclinationAngle (tilts the spin axis from X towards Y). Read CurrentAngle.
- Force zones -> a Part (usually Anchored, CanCollide false, see-through) with the tag "ForceZone" pushes loose parts inside it. Attributes: Mode "Wind" (push along Direction, a Vector3 in the zone's own space, default up), "Push" (away from the middle) or "Pull" (towards it); Strength in studs/s^2 (default 250; gravity is about 196). Characters aren't pushed.
- Forces -> Mover objects inside a part (BodyVelocity, BodyPosition, BodyGyro, BodyForce, BodyThrust, BodyAngularVelocity, LinearVelocity, AngularVelocity, AlignPosition, AlignOrientation, VectorForce, Torque) or script calls (part:ApplyImpulse, part:ApplyAngularImpulse, part.AssemblyLinearVelocity).
- Character controller -> a character Model (HumanoidRootPart, Torso, Head...) with a Humanoid: the player's character, a Rig, the ready-made "NPC" (a plain character that does nothing by itself: the one to use for players on a team, shopkeepers, goalkeepers...) or the ready-made "Zombie" (it chases players). Scripts drive it through humanoid (MoveTo, PathfindTo, Health, WalkSpeed, Jump, LoadAnimation). Every model built like a character has its Humanoid: script.Parent.Humanoid, model:FindFirstChildOfClass("Humanoid") and model:GetChildren() all find it, also while editing (what you set then is saved in the model's attributes: WalkSpeed, JumpHeight, MaxHealth, DisplayDistanceType...). get_game_tree lists it under the model.
- Name tags and health bars over heads -> humanoid.DisplayDistanceType = Enum.HumanoidDisplayDistanceType.None hides a character's name tag (and its health bar); NameDisplayDistance (studs, 0 = hidden), HealthDisplayType (DisplayWhenDamaged / AlwaysOn / AlwaysOff), HealthDisplayDistance and DisplayName (the text shown) work like Roblox's. StarterGui:SetCoreGuiEnabled(Enum.CoreGuiType.Health / Backpack / Chat / PlayerList / EmotesMenu / All, false) from a LocalScript hides the built-in health bar, hotbar, chat, player list, emote menu.
- Attaching things to a character (helmet, a ball in its hands) -> a WeldConstraint (Part0 = the body part, Part1 = the thing) or a Weld with C0 both hold it; the attached part must be unanchored and CanCollide false.
- Sounds -> get_engine_info topic "sounds" lists every built-in sound (whistle, final_whistle, crowd, cheer, applause, buzzer, kick, explosion...): Sounds.Play(name, position) or a Sound with SoundId = name.
- Navigation agent -> any Humanoid character + PathfindingService (CreatePath, ComputeAsync, GetWaypoints) or humanoid:PathfindTo(target), which walks the whole way by itself.
- Light -> a PointLight or SpotLight placed inside a part.
- Audio source -> a Sound object (inside a part = it plays from there), or Sounds.Play in scripts.
- Audio mixer -> SoundGroup objects (usually in SoundService): a Sound's SoundGroup property picks one, and the group's Volume multiplies the sound's (a group inside another group multiplies again).
- Audio effects -> ReverbSoundEffect, EchoSoundEffect, EqualizerSoundEffect, DistortionSoundEffect, PitchShiftSoundEffect, ChorusSoundEffect, CompressorSoundEffect, FlangeSoundEffect, TremoloSoundEffect placed inside a Sound (changes that sound) or a SoundGroup (changes all its sounds together). Each has Enabled and Priority (higher runs first) and Roblox's settings (DecayTime, Delay, Feedback, HighGain, Level, Octave...). CompressorSoundEffect.SideChain isn't supported.
- Script -> Script (game server), LocalScript (each player's computer), ModuleScript (require()).
- Input actions / key bindings -> ContextActionService in a LocalScript: BindAction / BindActionAtPriority (Enum.KeyCode, or Enum.UserInputType Keyboard / Gamepad1 / MouseButton1 / MouseButton2 / MouseButton3 / Touch), UnbindAction, GetBoundActionInfo; the newest or highest-priority binding hears an input first and returning Sink hides it from the rest (and from walking / jumping / tools). createTouchButton = true shows a round button on phones (SetTitle, SetImage, SetPosition, GetButton). UserInputService.InputBegan also works.
- VR headsets -> VRService in a LocalScript: VREnabled (true while the player plays in VR), GetUserCFrame(Enum.UserCFrame.Head / LeftHand / RightHand) gives a CFrame in studs from where VR started, GetUserCFrameEnabled(kind), UserCFrameChanged:Connect(function(kind, cframe) ... end) fires every frame. The player's character already follows their head and hands by itself.
- Particles -> a ParticleEmitter inside a part (particles come out of anywhere in it) or an Attachment (out of that point): Rate, Lifetime and Speed (NumberRange), SpreadAngle (Vector2), Color (ColorSequence), Size and Transparency (NumberSequence), Texture (built-in "", "smoke", "fire", "sparkle", or a picture), LightEmission, Acceleration, Drag, EmissionDirection, Rotation / RotSpeed, LockedToPart; emitter:Emit(n) and :Clear() in scripts. Ready-made: Fire (Color, SecondaryColor, Size, Heat), Smoke (Color, Opacity, RiseVelocity, Size) and Sparkles (SparkleColor) in a part. Every player sees them. Scripts can also make one-off effects with Effects.Sparks / Blood / Oil / Gibs and explosions.
- Camera -> scripts DO control it, like Roblox: from a LocalScript, local cam = workspace.CurrentCamera; cam.CameraType = Enum.CameraType.Scriptable (the script places it: cam.CFrame = CFrame.lookAt(from, to), TweenService on cam.CFrame for cutscenes and flyovers) or Fixed (stays put, still turns); Custom puts the normal camera back; Follow is the normal camera that also swings behind the player by itself as they move (no dragging needed; good for marbles, cars and runners; Studio's Player panel > Camera Type sets it for the whole game). Also cam.FieldOfView, cam.CameraSubject (follow another character or part), cam:Interpolate, cam:WorldToViewportPoint, Players.LocalPlayer.CameraMode / CameraMinZoomDistance / CameraMaxZoomDistance. Use it for cutscenes, fixed camera angles, menus and spectating. (There's no Camera object to insert in the Workspace: it is workspace.CurrentCamera. The AI tools' own view is the camera tool, for building and screenshots.) World settings can make it orthographic.
- Post-processing / skybox -> objects right inside Lighting (or, from a LocalScript, workspace.CurrentCamera): ColorCorrectionEffect (Brightness, Contrast, Saturation, TintColor), SunRaysEffect (Intensity, Spread), DepthOfFieldEffect (FarIntensity, FocusDistance, InFocusRadius, NearIntensity), BloomEffect (Intensity, Size, Threshold), BlurEffect (Size), each with Enabled; several add up. A Sky (SkyboxBk/Dn/Ft/Lf/Rt/Up and SunTextureId/MoonTextureId pictures, StarCount, CelestialBodiesShown, SunAngularSize, MoonAngularSize) changes the sky; its skybox shows only when all six pictures load (uploaded "gb:<id>" pictures or files), else the Lighting settings' sky stays. insert_object puts them in Lighting; set_property changes them. SunRays and DepthOfField are off on Low graphics.
- Screen UI (text, buttons, health bars, menus, timers) -> YES, the engine has it, like Roblox: a ScreenGui holding Frame, TextLabel (text), TextButton (a button: MouseButton1Click / Activated), TextBox (typing: FocusLost, .Text), ImageLabel, ImageButton, ScrollingFrame, UIListLayout, UIGridLayout, UIPadding. Size / Position are UDim2 (UDim2.fromOffset(200, 50) pixels, UDim2.fromScale(0.5, 0.1) parts of the screen, UDim2.new(xScale, xOffset, yScale, yOffset)); AnchorPoint, BackgroundColor3, BackgroundTransparency, Visible, ZIndex, LayoutOrder. Text: Text, TextSize, TextColor3, TextScaled, TextWrapped, TextXAlignment, Font (Bold), TextStrokeTransparency, and RichText = true for tags in Text (<b>, <u>, <s>, <font color="#ff0000" size="30" transparency="0.5">, <br />). Where it goes: StarterGui = every player sees the same screen (a server Script changing it changes it for everyone); player.PlayerGui = only that player sees it (a server Script can put a ScreenGui in one player's PlayerGui, e.g. "You are a Cop!"; LocalScripts use Players.LocalPlayer.PlayerGui). PlayerGui:FindFirstChild / WaitForChild / .Name also find StarterGui's things. guiObject:TweenPosition / TweenSize / TweenSizeAndPosition, or TweenService. Text over a head or on a part: BillboardGui (Adornee = the part, StudsOffset, AlwaysOnTop) / SurfaceGui (Face) with TextLabels inside. Also Gui.Message(text, seconds) / Gui.Label(key, text) for quick messages.
- UI styling -> objects inside a Frame/label/button: UICorner, UIStroke, UIGradient (Color = ColorSequence, Transparency = NumberSequence, Rotation, Offset), UIScale (Scale: it and everything inside it), UIAspectRatioConstraint (AspectRatio = width/height, AspectType FitWithinMaxSize / ScaleWithParentSize, DominantAxis Width / Height).
- 3D in UI -> a ViewportFrame shows the parts/models inside it as a picture, seen from its CurrentCamera (a Camera object made with Instance.new("Camera") inside it; none = it frames its contents). Ambient, LightColor, LightDirection light it. Its parts are not in the world (no physics, rays miss them).

SCENE (place, game)
One game = the Workspace plus services, saved as one file. Folders and Models group things. Services (like Roblox's): ReplicatedFirst, ReplicatedStorage (shared templates, RemoteEvents), ServerScriptService (game scripts), ServerStorage (server-only templates), StarterGui (screen UI), StarterPack (tools everyone spawns with), StarterPlayer (StarterPlayerScripts: LocalScripts for every player; StarterCharacterScripts: the character itself, so scripts there run in every character), Teams (Team objects), SoundService, Chat, TextChatService. Lighting holds the sky/sun/fog settings and Players the people in the running game. Paths start with a service: StarterPack.Sword, Workspace.Castle.Door.

ASSET
Pictures, sounds and meshes a game uses: uploaded items ("gb:<id>"), built-in sounds, or files that came with Guts&Bolts. Never a path on the person's computer ("C:/Users/...", "/home/...", a Downloads folder): only that computer has the file, every other player sees and hears nothing, and publishing is refused. To use a file from the computer, upload it with upload_asset and use the "gb:<id>" it gives, in properties and in scripts (Sounds.Play("gb:12"), part.Texture = "gb:12"). The Library (everyone's shared models, decals and audio): the library tool searches it and adds free ones (or the person's own); it never buys.

PREFAB
Linked models (like Roblox packages): a Model with a String attribute LinkId is linked to every other Model with the same LinkId. When what's inside exactly one copy changes, Studio copies it into all the others after the edit (each keeps its own position, rotation and name). To make one, give a Model the attribute (run_lua: model:SetAttribute("LinkId", "anything")), then copy it (model:Clone()); removing the attribute unlinks a copy. insert_object's ready-made things ("Kill Brick", "Exploding Barrel", "Zombie"...) are independent copies; to change many unlinked copies, find_objects them and change each (run_lua with a loop is quickest).

PHYSICS
Only runs during a playtest (or a published game). Parts are ANCHORED by default: they stay put. Anchored = false makes a part fall, collide and react to forces and explosions. A visible part with CanCollide off is walked through and lets unanchored parts fall through it. Gravity is workspace.Gravity (60 units/s^2 by default, a bit lighter than Roblox's; an imported Roblox game keeps Roblox's 196.2, which is 98.1 here). Parts below FallenPartsHeight (-50) are destroyed.

COLLISION
CanCollide decides whether things bump into a part. A character touching a part fires Touched even when its CanCollide is off (coins, checkpoints). Water parts and FluidVolumes are swum through.
Collision groups (PhysicsService) decide which parts bump into which: every part has CollisionGroup ("Default" to start with); PhysicsService:RegisterCollisionGroup("Players") adds a group (32 at most, Default included), :CollisionGroupSetCollidable("Players", "Players", false) makes two groups pass through each other, :CollisionGroupsAreCollidable(a, b), :IsCollisionGroupRegistered, :GetRegisteredCollisionGroups, :RenameCollisionGroup, :UnregisterCollisionGroup. Unknown group names in SetCollidable are errors; a part in an unregistered group acts as Default. A character is in its HumanoidRootPart's group (set every BasePart of the character to be safe); the terrain is Default. Loose parts, character movement and RaycastParams.CollisionGroup all honour it; Touched still fires. "Players walk through each other" -> a Players group not collidable with itself. "A door only the red team can pass" -> RedDoor and RedTeam groups not collidable, the door part in RedDoor, red characters' parts in RedTeam. Groups are set up in Studio too (MODEL > Collision Groups) and saved with the place.
Finding parts in a space (spatial queries): workspace:GetPartsInPart(part [, params]) lists every part that really overlaps that part (its true shape; the part itself is left out), workspace:GetPartBoundsInBox(cframe, size [, params]) and :GetPartBoundsInRadius(position, radius [, params]) are quicker and count each part as the box around it. params = OverlapParams.new() with FilterDescendantsInstances, FilterType (Enum.RaycastFilterType.Exclude / Include), MaxParts (0 = no limit), CollisionGroup and RespectCanCollide. They return a plain list of parts, so a "damage zone" is: for _, p in workspace:GetPartsInPart(zone) do local h = p.Parent:FindFirstChild("Humanoid") ... end (one character gives several parts: remember who was hit). Hidden storage folders are not searched. Shapecasts (slide a shape and find the first thing it bumps into, better than a ray for thick bullets, cars and falling crates): workspace:Spherecast(position, radius, direction [, params]), workspace:Blockcast(cframe, size, direction [, params]) and workspace:Shapecast(part, direction [, params [, {CFrame = ..., Size = ...}]]) return a RaycastResult (Instance, Position = where they touch, Normal, Distance = how far the shape got) or nil. params is RaycastParams.new() plus Margin (studs fatter all round, rounded) and SizeGradient (studs it grows each side per stud moved; below 0 shrinks). Parts the shape starts inside don't count. Drawing in games: local img = game:GetService("AssetService"):CreateEditableImage({Size = Vector2.new(256, 256)}) gives a see-through picture (each side up to 1024) to paint with img:DrawRectangle(position, size, color, transparency), img:DrawCircle(center, radius, color, transparency), img:DrawLine(from, to, color, transparency, nil, thickness), img:SetPixel / GetPixel / ReadPixels / WritePixels / Clear; positions are Vector2 pixels from the top left, transparency 0 = solid. Show it with imageLabel.Image = img.ContentId (or a Decal's Texture). To let the player keep their drawing, a LocalScript calls AssetService:PromptPublishImageAsync(Players.LocalPlayer, img, {Name = "My drawing"}): it asks them, then puts it in their inventory as a free decal and returns "Published", the new id, a message (or "Cancelled" / "Failed"). Materials from pictures in a script: local sa = AssetService:CreateSurfaceAppearanceAsync({ColorMap = img, NormalMap = 1234, RoughnessMap = "gb:5678"}) takes EditableImages, Library picture IDs (numbers, "gb:..." or "rbxassetid://...") or Content, mixed, and gives a SurfaceAppearance; put it in a part (sa.Parent = meshPart) to cover its mesh. Pictures drawn in an EditableImage only show on the computer that drew them.

CLICKING
A ClickDetector inside a part (or a model: any part in it) lets players click it: buttons, levers, "click to buy" signs. Its events MouseClick, RightMouseClick, MouseHoverEnter and MouseHoverLeave pass the player; server Scripts get them in online games too, and the pointer turns into a hand over it. MaxActivationDistance is in units (default 16 = Roblox's 32 studs); CursorIcon is an optional pointer picture. Example: part.ClickDetector.MouseClick:Connect(function(player) ... end).

NAVIGATION
The navigation mesh (every floor a character can stand on) is baked from the anchored, solid parts and rebakes itself when they change. PathfindingService:Bake() (or the bake_navmesh tool) rebakes now; Studio's Navmesh view shows it. find_path tests a route. PathfindingLabel / PathfindingPassThrough attributes and path Costs work like Roblox's PathfindingModifier. The terrain counts as floor (its materials are the area names for Costs).

TERRAIN
workspace.Terrain is a height map (hills, not caves or overhangs) the user sculpts in Studio's TERRAIN tab. Scripts: Terrain:Generate(seed, hills 0..1, sizeInStuds, style "Hills"|"Mountains"|"Islands"|"Canyons"|"Dunes"|"Plains"), :Erode(amount 0..1 [, position, radius]) carves rain gullies, :AutoPaint() paints by shape (rock cliffs, snowy peaks, beaches), :FillBlock(cframe, size, material) raises the ground to the block's top ("Air" digs down to its bottom), :FillBall(center, radius, material), :Sculpt("Raise"|"Lower"|"Smooth"|"Flatten"|"Paint"|"Erode", position, radius, strength, material), :GetHeight(x, z), :GetMaterial(position), :Clear(). Materials: Grass, Dirt, Sand, Rock, Snow, Mud (Roblox names like Ground or Basalt map to the closest). Raycasts hit it (Instance is workspace.Terrain). Water on terrain is still a Water part.

EXPLOSIONS
Instance.new("Explosion") with Position, BlastRadius, BlastPressure (500000 = normal) parented to workspace, or Explode(position, radius, power) / Effects.Explosion(...). They push unanchored parts, hurt characters, can break joints and (Destroy = true) rip anchored parts loose. Use them; don't push parts by hand.

GUNS (and other weapons that shoot)
A good gun is a Tool with a Handle (the grip; the barrel points along the Handle's -Z, which is forward when held), a small see-through part "Muzzle" at the barrel's tip, a RemoteEvent "Fire", a LocalScript and a Script. The LocalScript: on tool.Activated, loop while the button is held (tool.Deactivated stops it), sending fire:FireServer("shoot", player:GetMouse().Hit.Position) every shot; R (UserInputService.InputBegan) sends "reload"; fire.OnClientEvent updates an ammo TextLabel in a ScreenGui in player.PlayerGui. The Script: fire.OnServerEvent:Connect(function(player, action, target)): check the tool is held by that player (Players:GetPlayerFromCharacter(tool.Parent) == player), the fire delay (time()), ammo and typeof(target) == "Vector3"; then workspace:Raycast(muzzle.Position, (target - muzzle.Position).Unit * range, params) with params.FilterDescendantsInstances = {character, tracerFolder}; on a hit find result.Instance:FindFirstAncestorOfClass("Model"), its Humanoid, and call humanoid:TakeDamage(damage, result, aim.Unit * RANGE) so the engine attaches the wound and deformation to the actual hit point (double for "Head"; skip teammates: compare player.Team); draw a thin Neon tracer part (CFrame.lookAt(from, to) * CFrame.new(0, 0, -length / 2), removed with Debris:AddItem(beam, 0.06)), Effects.Sparks(hitPos, 6) and Sounds.Play("gunshot", from) ("reload" is a sound too). Damage must happen in the Script: a LocalScript's damage only happens on that player's screen, and a Script can't see a joined player's mouse. Raycasts are instant hits, so they never miss; a physical bullet (an unanchored part with Velocity and Touched) also works but is slower and less accurate. The ready-made "Blaster" (insert_object kind "Blaster") is a complete gun to use or copy.

RUNTIME vs EDITOR
Editor state is the saved game. Runtime state is the game while it runs (playtest): scripts run, physics moves things, characters spawn. Changes during a playtest are thrown away when it stops. get_object says which one you're looking at ("state_source") and adds velocity while playing.

SCRIPT
Lua 5.4 with Roblox's API names (Instance.new, game:GetService, workspace, task.wait, RunService.Heartbeat, Players, TweenService, DataStoreService, MessagingService, RemoteEvents).
Players and rounds: Players:GetPlayers(), Players:GetPlayerByUserId(id), team:GetPlayers() (Instance.new("Team") in a folder called Teams, TeamColor = BrickColor.new("Bright blue") or a Color3, AutoAssignable), player.Team, player:LoadCharacter() (respawn now), player:Kick(reason), Players.RespawnTime (seconds), Players.CharacterAutoLoads = false (dead players wait for LoadCharacter), game:BindToClose(fn) (save before the server closes; waiting inside it doesn't work). BrickColor.new(name / Color3), typeof(v), DateTime.now(). The player list (leaderboard, top right) shows every player's leaderstats (a Folder named leaderstats in the player with IntValues / NumberValues / StringValues, up to 4), and when players have teams it lists them under each team's name in its TeamColor with the team's totals, best first by the first stat. A game changes its look with StarterGui:SetCore("PlayerListStyle", { Title = "Cops & Robbers", BackgroundColor = Color3, BackgroundTransparency = 0.3, TitleColor = Color3, TextColor = Color3, ShowTeams = true }) and hides it with StarterGui:SetCoreGuiEnabled(Enum.CoreGuiType.PlayerList, false); both only change the screen of the computer they run on, so use a LocalScript (StarterPlayerScripts). The same settings are in Studio's Player panel (Player list), saved with the place for everyone. The engine's own game UI (health bar, player list, hotbar, Backpack, chat box, script labels and messages) follows a theme: StarterGui:SetCore("CoreUiTheme", "Modern" / "Classic" / "Glass" / "Neon" / "Light" / "Arcade") (Modern is the default, Classic is the old look), and StarterGui:SetCore("CoreUiStyle", { ... }) changes any bit of it (leave out what shouldn't change; GetCore gives every setting back). Colours (Color3, or false for the theme's): AccentColor, PanelColor, TextColor, TitleColor, SubtextColor, BorderColor, HealthColor, HealthMidColor, LowHealthColor. Boxes and words: PanelTransparency 0-1, CornerRadius 0-30, BorderThickness 0-6, TextScale 0.75-1.75, BoldText, UppercaseTitles, Shadows, Glow, StripedRows, AutoScale, Animations, EdgeMargin 0-80. Health bar: HealthBarPosition = "TopRight" / "TopLeft" / "TopCenter" / "BottomCenter" / "BottomLeft" / "BottomRight", ShowHealthNumbers, HealthBarWidth 0.5-2, HealthIcon, LowHealthWarning. Player list: PlayerListPosition = "TopRight" / "TopLeft" / "BottomRight" / "BottomLeft", PlayerListMaxRows, PlayerListWidth 0.6-2, ShowPlayerCount, ShowColumnNames, ShowBadges, PlayerListOpen. Hotbar: HotbarPosition = "BottomCenter" / "BottomLeft" / "BottomRight", HotbarSize 0.6-1.6, ShowHotbarNumbers, ShowToolNames. Messages: MessagePosition = "Top" / "Middle" / "Bottom", MessageScale 0.6-2, ShowDeathScreen, DeathText = "Wasted". Chat: ChatPosition = "Default" / "TopLeft" / "TopRight" / "BottomLeft" / "BottomRight", ChatSize 0.6-1.6, ChatFadeWhenIdle. ResetColors = true puts the colours, sizes and switches back to the theme's. Studio has the same under Player panel > Game UI look and in the UI Designer (its "Built-in UI" box shows where they sit and outlines the game's own boxes they would cover in red). Put a game's own HUD where the built-in UI isn't, or move the built-in UI.
Events: obj.ChildAdded / ChildRemoved / DescendantAdded / DescendantRemoving / AncestryChanged / Destroying (when scripts move or destroy things), part.Touched / TouchEnded and part:GetTouchingParts() (zones), humanoid.Died / HealthChanged, obj:WaitForChild(name, timeout?) waits (nil after the timeout). MessagingService:PublishAsync(topic, message) / :SubscribeAsync(topic, function(msg) ... msg.Data, msg.Sent end) send messages to every running server of the same game (this one too); topics 1-80 letters, messages at most 1 KB as JSON, 150 + 60 per player sends a minute per server. In Studio playtests they go between the servers running on this computer. MemoryStoreService:GetSortedMap(name) / :GetHashMap(name) (GetAsync, SetAsync(key, value, expirationSeconds[, sortKey]), UpdateAsync(key, fn, expiration), RemoveAsync, sorted maps also GetRangeAsync(Enum.SortDirection.Descending, count)) and :GetQueue(name[, invisibilitySeconds]) (AddAsync(value, expiration[, priority]), ReadAsync(count, allOrNothing, waitSeconds) -> items, id, RemoveAsync(id)) hold quick data shared by every running server of the game; an expiration (1 s to 45 days) is required, 64 KB + 1 KB per player in total. Luau syntax (+=, continue, type annotations) works too. Player.CharacterAdded/CharacterRemoving, Teams with team SpawnLocations, Model.PrimaryPart/PivotTo and PhysicalProperties are there. Prefer the engine's systems (properties, constraints, movers, pathfinding, explosions); write scripts for game rules and when asked.)DOC";

const char* kCoordinates = R"DOC(# Coordinates and units

AXES (right-handed, like OpenGL)
- +Y is UP. Gravity pulls toward -Y.
- +X is RIGHT (in the default camera view).
- An object's FORWARD is its -Z axis: CFrame.LookVector = -Z column. RightVector = +X, UpVector = +Y.
- In a new game the Baseplate's top surface is the ground at Y = 0 (check with get_object on the Baseplate: Position Y + Size Y / 2).

UNITS
- 1 unit = 2 Roblox studs. Distances, Size and Position are in units.
- A character is about 2.6 units tall, walks 6 units per second (WalkSpeed 6) and jumps about 3.6 units high (JumpHeight 3.6).
- Gravity: 60 units/s^2 (workspace.Gravity), a bit lighter than Roblox's (196.2 studs/s^2 is 98.1 at our half size): jumps are quick but not heavy, and a part thrown up at speed v rises v*v/120 units.
- Time: seconds.

POSITION AND SIZE
- Position is the CENTRE of a part, in world units. To rest a part of height h on the ground (Y = 0), set Position Y = h / 2.
- Size is the full width (X), height (Y) and depth (Z). Parts inside Models are still given world positions by the tools.

ROTATION
- Orientation (and Rotation) = [x, y, z] Euler angles in DEGREES. The part's matrix is built as Rz * Ry * Rx (X is applied first, then Y, then Z, about the world axes).
- Turning something to face left/right = change Orientation Y. Tipping it over = X or Z.
- In scripts, CFrame.Angles(x, y, z) / CFrame.fromEulerAnglesXYZ take RADIANS (math.rad(90)) and build Rx * Ry * Rz, like Roblox's. CFrame.lookAt(from, to) points -Z at the target.
- There's no quaternion API; use Orientation or CFrames.

COLOURS
- Color = [r, g, b], each 0 to 1 (Color3.new). Color3.fromRGB takes 0-255 in scripts.

UI
- UI sizes and positions are UDim2: {scale, offset} for X and Y; scale is a fraction of the parent (0-1), offset is pixels. (0, 0) is the top-left of the screen.)DOC";

const char* kWorkflows = R"DOC(# Workflows

Tools work in chains. Don't call a later step if an earlier one failed: read the error and fix that first.

MAKE A WHOLE GAME ("make me a round-based sword fighting game")
1. Plan: what the player does, how they win, what's on screen. Keep it small enough to finish.
2. Map: terrain generate / flat (ground) -> build {model: "Arena", parent: "ServerStorage"} for a map that rounds copy in, or build in Workspace for a fixed map (use terrain height_at to sit buildings on hills) -> insert_object ready-made things (Kill Brick, Coin, Jump Pad, Zombie...) and move them with set_property.
3. Rules: add_game_system leaderboard {stats} -> rounds / teams / collectibles / checkpoints / shop as needed -> create_script for the game's own rules (ServerScriptService).
4. Player stuff: Tools in StarterPack (insert_object "Classic Sword" {parent: "StarterPack"}), create_ui for extra screen UI with a LocalScript inside it.
5. Look: set_atmosphere {preset}.
6. Test: validate_scene -> playtest start -> get_errors {run: "latest"} and get_output -> fix with edit_script -> playtest stop -> repeat until there are no errors -> screenshot. multiplayer_test for team and round games.
7. Tell the person what's in the game and how to play it.

CREATE AN OBJECT
get_game_tree (where should it go?) -> insert_object -> set_property Position / Size / Color / Material ... -> get_object or diagnose_object (verify) -> screenshot (optional).

MAKE SOMETHING PHYSICAL ("make the barrel fall / react to explosions")
find_objects (find it) -> get_object (inspect) -> set_property Anchored false -> make sure CanCollide is true (diagnose_object warns otherwise) -> optional Density / Friction / Elasticity -> playtest start -> get_object (runtime velocity / position) -> playtest stop -> report.

MAKE CHARACTERS NAVIGATE ("enemies chase the player")
get_game_tree (is there a floor? are the enemies Humanoid characters? insert_object "Zombie" or "Rig" if needed) -> create_script using humanoid:PathfindTo(target) or PathfindingService -> playtest start -> get_errors / screenshot -> playtest stop. Floors must be anchored and solid; the navmesh rebakes itself when anchored parts change (PathfindingService:Bake() forces it).

EXPLOSIONS ("make this explosion push nearby objects")
Make sure the things to push are unanchored (set_property Anchored false) -> an Explosion in a script (Instance.new("Explosion"), Position, BlastRadius, BlastPressure, Parent = workspace) or, to try it now, playtest start -> run_lua "Explode(Vector3.new(x, y, z), radius, power)" -> get_object on the targets (runtime velocity) -> playtest stop.

WRITE AND DEBUG A SCRIPT
get_game_tree -> create_script (check the returned syntax) -> playtest start -> get_errors / get_output -> read_script -> edit_script -> playtest stop and start again -> get_errors -> playtest stop.

FIX "X DOESN'T WORK"
find_objects -> diagnose_object (lists likely causes and fixes) -> get_object -> fix ONE thing (set_property / edit_script) -> diagnose_object again -> playtest to confirm -> report what was wrong.

BUILD MANY THINGS
get_game_tree -> run_lua with a loop (print what you made) -> get_game_tree / validate_scene -> screenshot.

TRY A CHANGE SAFELY
get_object (note the old value) -> set_property -> playtest to test -> playtest stop -> keep it, or undo and try a smaller change.

CHECK BEFORE FINISHING
validate_scene -> fix errors -> playtest start -> get_errors -> playtest stop -> report what changed and anything that couldn't be done.)DOC";

const char* kExamples = R"DOC(# Examples: requests and the tool calls they should become

"Make this barrel physical."
find_objects {name: "barrel"} -> get_object (anchored? can_collide?) -> set_property Anchored false -> (CanCollide true if it was off) -> diagnose_object -> playtest start -> get_object (runtime: falling, then resting) -> playtest stop. Report: it falls and reacts to forces now.

"Make the enemies navigate this level."
get_game_tree (find the enemies: Models with a Humanoid; insert_object "Zombie" if there are none and they asked for some) -> bake_navmesh -> find_path from an enemy to where they should go (status Success?) -> create_script inside each enemy (or one script looping over them) that calls script.Parent.Humanoid:PathfindTo(target) -> playtest start -> get_errors -> get_runtime_state (characters walking?) -> playtest stop.

"Make this explosion push nearby objects."
Find the explosion point (the bomb part's position) -> find_objects near it, set_property Anchored false on what should fly -> playtest start -> spawn_explosion {position, radius} -> read hits -> get_object on a hit part (velocity) -> playtest stop. For the real game, put it in a script: local e = Instance.new("Explosion") e.Position = bomb.Position e.BlastRadius = 12 e.Parent = workspace.

"What is in the scene?"
get_game_tree -> answer from it. Never add objects it didn't list.

"The barrel doesn't fall."
find_objects -> diagnose_object (ANCHORED? FALLS_THROUGH? BELOW_WORLD?) -> fix the one cause it names -> playtest start -> get_object runtime -> playtest stop -> say what was wrong.

"Try making the explosion more powerful."
checkpoint save -> edit_script (BlastPressure higher) -> playtest start -> spawn_explosion / watch -> playtest stop -> too strong? checkpoint restore and try a smaller number -> keep the good one.

"Build a staircase up to the platform."
get_object platform (top height) -> run_lua with a loop making anchored steps (print each step's name) -> get_game_tree -> screenshot.

"Add a ParticleEmitter to the torch."
find_objects {name: "torch"} -> insert_object ParticleEmitter (parent: the torch's top part) -> set_property Color, Size, Speed, Lifetime, LightEmission (or insert_object Fire for ready-made flames) -> screenshot.

"Delete the trees."
find_objects {name: "tree"} -> if it's clearly those objects, delete_object each (or run_lua over a list of ids) -> get_game_tree. If some are unclear (a "TreeHouse"?), list them and ask first.)DOC";

} // namespace

namespace AiTools {

json capabilities() {
    return {
        {"engine", "Guts and Bolts"},
        {"engine_version", GB_VERSION},
        {"mcp_server", "guts-and-bolts-studio"},
        {"mcp_version", "2.0"},
        {"style", "Roblox-like: objects in a tree, classes instead of components, Lua 5.4 scripts"},
        {"capabilities", {
            {"scene", true}, {"objects", true}, {"stable_object_ids", true}, {"search", true},
            {"components", false},                    // classes and child objects instead
            {"scripting", true}, {"lua_execution", true},
            {"runtime", true},                        // playtest start / stop
            {"runtime_inspection", true},             // get_runtime_state, get_object runtime values, errors
            {"physics", "via properties (Anchored, CanCollide, Density...), movers, constraints and scripts; simulates during playtests"},
            {"modeling", "edit_mesh: shape a part's own mesh (extrude, inset, scale...); texture_mesh: paint a picture for it; make_accessory: make it a hat on the mannequin (the person uploads it)"},
            {"navigation", true},                     // bake_navmesh, find_path, walk_character_to; PathfindingService in scripts
            {"explosions", true},                     // spawn_explosion (playtest); Explosion objects in scripts
            {"rendering", "part colour, material, transparency, lights, decals, particles (ParticleEmitter, Fire, Smoke, Sparkles), screen effects and Sky (lighting_effects); no custom shaders"},
            {"audio", "Sound objects and Sounds.Play; SoundGroups (volume) and sound effects (reverb, echo, equalizer, distortion, pitch shift, chorus, compressor, flange, tremolo)"},
            {"cross_server_messaging", "MessagingService (PublishAsync / SubscribeAsync) between a game's running servers"},
            {"memory_stores", "MemoryStoreService sorted maps, hash maps and queues shared by a game's running servers"},
            {"ui", "screen UI like Roblox: ScreenGui, Frame, TextLabel, TextButton, TextBox, ImageLabel, ImageButton, ScrollingFrame, layouts, UICorner/UIStroke/UIGradient, RichText; StarterGui (everyone) or player.PlayerGui (one player); BillboardGui / SurfaceGui on parts"},
            {"game_making", "build (many parts in one call), terrain (hills, paths, water, ground heights), create_ui (whole UI trees), add_game_system (tested leaderboard, teams, rounds, collectibles, checkpoints and shop systems), set_atmosphere (time of day, fog, weather)"},
            {"terrain", "height-map terrain (Grass, Dirt, Sand, Rock, Snow, Mud): the terrain tool, or workspace.Terrain in scripts; no caves or overhangs"},
            {"assets", "library: search the Guts&Bolts Library and insert free (or your own) models, decals and sounds; never buys"},
            {"post_processing", "lighting_effects: BloomEffect, ColorCorrectionEffect, SunRaysEffect, BlurEffect, DepthOfFieldEffect, Sky, Atmosphere, Clouds in Lighting, and ready-made looks"},
            {"script_search", "search_scripts (find text in every script) and replace_in_scripts (find and replace, preview first)"},
            {"arranging", "duplicate_object (copies, rows of copies), move_object (move/turn models by pivot, change parent), group_objects (Model/Folder, ungroup)"},
            {"attributes_and_tags", true},
            {"prefabs", "linked models: Models sharing a LinkId attribute change together in Studio"},
            {"undo", true}, {"redo", true},
            {"transactions", "checkpoints: save, experiment, restore (Studio session only)"},
            {"compound_tools", json::array({"create_physical_object", "spawn_explosion", "walk_character_to", "build", "create_ui", "add_game_system"})},
            {"screenshots", true},
            {"diagnostics", true},
            {"multiplayer_testing", "multiplayer_test: a local test server and 2-4 Player windows on this computer; read what each prints"},
            {"publishing", "publish_game: like File > Publish, as the signed-in account (refused when not signed in); only when asked"},
            {"services", json::array({"Workspace", "Players", "Lighting", "ReplicatedFirst", "ReplicatedStorage", "ServerScriptService",
                                      "ServerStorage", "StarterGui", "StarterPack", "StarterPlayer", "StarterPlayer.StarterPlayerScripts",
                                      "StarterPlayer.StarterCharacterScripts", "Teams", "SoundService", "Chat", "TextChatService",
                                      "MaterialService"})},
            {"property_names", "the same as Lua scripts (get_object lists them; set_property accepts them and common misspellings)"},
            {"output_runs", "get_output / get_errors mark each line with its playtest run; run \"latest\" reads only the newest"},
        }},
        {"not_supported", json::array({"editing Library assets", "inserting a Camera object into the Workspace (scripts use workspace.CurrentCamera instead)",
                                       "custom shaders", "moving or inspecting the players inside a multiplayer test", "signing in from the tools",
                                       "buying Library items (the person buys them in the Toolbox)"})},
        {"notes", "If a capability is false or missing, the tools can't do it: say so instead of pretending."},
    };
}

std::string engineDoc(const std::string& topic) {
    if (topic == "overview") return kOverview;
    if (topic == "concepts") return kConcepts;
    if (topic == "coordinates") return kCoordinates;
    if (topic == "workflows") return kWorkflows;
    if (topic == "capabilities") return "# Capabilities\n\n" + capabilities().dump(2);
    if (topic == "examples") return kExamples;
    return "";
}

// MCP prompts: ready-made requests that walk an AI through a common job.
const json& prompts() {
    static const json list = json::array({
        {{"name", "make_physical"}, {"title", "Make an object physical"},
         {"description", "Make an object fall, collide and react to forces and explosions."},
         {"arguments", json::array({{{"name", "object"}, {"description", "The object (id like #42, or its name)"}, {"required", true}}})}},
        {{"name", "navigate_enemies"}, {"title", "Make enemies navigate the level"},
         {"description", "Bake navigation, check routes and script enemies to walk with pathfinding."},
         {"arguments", json::array({{{"name", "target"}, {"description", "Where they should go (\"the player\", a part...)"}, {"required", false}}})}},
        {{"name", "explosion_push"}, {"title", "Make an explosion push things"},
         {"description", "Set up and test an explosion that throws nearby objects."},
         {"arguments", json::array({{{"name", "where"}, {"description", "The object or position it goes off at"}, {"required", true}}})}},
        {{"name", "fix_not_working"}, {"title", "Find out why something doesn't work"},
         {"description", "Inspect, diagnose, fix one cause and verify."},
         {"arguments", json::array({{{"name", "object"}, {"description", "The object"}, {"required", true}},
                                    {{"name", "problem"}, {"description", "What's wrong (\"doesn't fall\", \"script does nothing\")"}, {"required", true}}})}},
        {{"name", "make_game"}, {"title", "Make a whole game"},
         {"description", "Plan, build, script, test and finish a complete small game."},
         {"arguments", json::array({{{"name", "idea"}, {"description", "What kind of game (\"a round-based sword fight\", \"a coin obby\")"}, {"required", true}}})}},
        {{"name", "describe_scene"}, {"title", "Describe what's in the game"},
         {"description", "Look at the real game and summarise it."}, {"arguments", json::array()}},
    });
    return list;
}

json prompt(const std::string& name, const json& args) {
    auto arg = [&](const char* k, const char* fallback) {
        return args.is_object() && args.contains(k) && args[k].is_string() ? args[k].get<std::string>() : std::string(fallback);
    };
    std::string text;
    if (name == "make_physical")
        text = "Make " + arg("object", "the object") + " physical: it should fall, collide and react to forces and explosions.\n\n"
               "Workflow: find it (find_objects / get_object) -> check Anchored and CanCollide -> set_property Anchored false "
               "(keep CanCollide true; keep its position) -> diagnose_object -> playtest start -> get_object (runtime: it "
               "falls and comes to rest) -> playtest stop -> report what changed.";
    else if (name == "navigate_enemies")
        text = "Make the enemies navigate this level to reach " + arg("target", "the player") + ".\n\n"
               "Workflow: get_game_tree (find the enemies: Models with a Humanoid) -> bake_navmesh -> find_path from an enemy "
               "to the target (fix the level if NoPath) -> create_script using Humanoid:PathfindTo (don't hand-write path "
               "following) -> playtest start -> get_errors / get_runtime_state -> playtest stop -> report.";
    else if (name == "explosion_push")
        text = "Make an explosion at " + arg("where", "that spot") + " push the objects near it.\n\n"
               "Workflow: find what's nearby (find_objects / get_object) -> set_property Anchored false on what should fly -> "
               "playtest start -> spawn_explosion at the spot -> check the hits and their velocity (get_object) -> playtest "
               "stop. To make it part of the game, use an Explosion object in a script. Never move the parts by hand.";
    else if (name == "fix_not_working")
        text = arg("object", "The object") + ": " + arg("problem", "it doesn't work") + ". Find out why and fix it.\n\n"
               "Workflow: find_objects / get_object -> diagnose_object -> read_script if a script is involved -> fix the ONE "
               "cause you found (set_property / edit_script) -> diagnose_object again -> playtest start -> get_errors / "
               "get_object -> playtest stop -> say what was wrong and what you changed. Don't change things you didn't check.";
    else if (name == "make_game")
        text = "Make this game in Guts and Bolts: " + arg("idea", "a small fun game") + ".\n\n"
               "Workflow: get_game_tree (what's there already) -> plan the map, the rules, the UI and how to win (keep it small "
               "enough to finish) -> terrain / build for the map -> add_game_system for leaderboard, rounds, teams, "
               "collectibles, checkpoints or a shop -> create_script for this game's own rules -> create_ui for extra screen "
               "UI -> set_atmosphere -> validate_scene -> playtest start -> get_errors {run: \"latest\"} -> fix -> playtest "
               "stop -> repeat until there are no errors -> screenshot -> tell the person how to play it.";
    else if (name == "describe_scene")
        text = "What is in my game?\n\nWorkflow: get_game_tree (and get_object for anything interesting) -> describe only what "
               "the tools returned. Never invent objects.";
    else return nullptr;
    return {{"description", name}, {"messages", json::array({{{"role", "user"}, {"content", {{"type", "text"}, {"text", text}}}}})}};
}

const json& resources() {
    static const json list = json::array({
        {{"uri", "gutsbolts://guide"}, {"name", "guide"}, {"title", "How to work in Guts and Bolts Studio"}, {"mimeType", "text/markdown"},
         {"description", "The assistant's operating rules (same as the server instructions)."}},
        {{"uri", "gutsbolts://overview"}, {"name", "overview"}, {"title", "What Guts and Bolts is"}, {"mimeType", "text/markdown"},
         {"description", "The engine and what these tools give access to."}},
        {{"uri", "gutsbolts://capabilities"}, {"name", "capabilities"}, {"title", "Capability manifest"}, {"mimeType", "application/json"},
         {"description", "What the tools can and can't do. Check it before promising a feature."}},
        {{"uri", "gutsbolts://concepts"}, {"name", "concepts"}, {"title", "Engine concepts"}, {"mimeType", "text/markdown"},
         {"description", "Objects, classes (instead of components), physics, navigation, runtime vs editor..."}},
        {{"uri", "gutsbolts://coordinates"}, {"name", "coordinates"}, {"title", "Coordinate system and units"}, {"mimeType", "text/markdown"},
         {"description", "Axes (Y up, -Z forward), units, rotations (degrees, order), colours."}},
        {{"uri", "gutsbolts://workflows"}, {"name", "workflows"}, {"title", "Common workflows"}, {"mimeType", "text/markdown"},
         {"description", "Which tools to chain for common jobs."}},
        {{"uri", "gutsbolts://examples"}, {"name", "examples"}, {"title", "Example requests and tool calls"}, {"mimeType", "text/markdown"},
         {"description", "Realistic requests and the tool workflow each should become."}},
        {{"uri", "gutsbolts://runtime"}, {"name", "runtime"}, {"title", "The running game (live)"}, {"mimeType", "application/json"},
         {"description", "Playtest state, fps, moving parts, characters, like get_runtime_state."}},
        {{"uri", "gutsbolts://classes"}, {"name", "classes"}, {"title", "Insertable classes"}, {"mimeType", "application/json"},
         {"description", "Every kind insert_object can make."}},
        {{"uri", "gutsbolts://scene/tree"}, {"name", "scene-tree"}, {"title", "The game's object tree (live)"}, {"mimeType", "application/json"},
         {"description", "The current game, like get_game_tree."}},
        {{"uri", "gutsbolts://errors"}, {"name", "errors"}, {"title", "Recent errors (live)"}, {"mimeType", "application/json"},
         {"description", "Recent errors and warnings from the Output, like get_errors."}},
    });
    return list;
}

} // namespace AiTools
