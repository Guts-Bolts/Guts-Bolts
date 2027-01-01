#pragma once
struct lua_State;

// Makes the Roblox stand-in classes (StandIns.h) do their job while a game runs: accessories
// and clothing go on characters, KeyframeSequences play, Dialogs talk, TextChatCommands run,
// sensors read the world, InputActions follow the keys, UIPageLayout / Path2D / Wireframe
// methods, the events the game UI raises on UIDragDetectors and Handles (scene/StandInEvents.h)...
// Most of it is Lua (in StandInsLive.cpp), on top of the engine's own objects.
namespace StandInsLive {

void install(lua_State* L);   // after RobloxMembers::install

} // namespace StandInsLive
