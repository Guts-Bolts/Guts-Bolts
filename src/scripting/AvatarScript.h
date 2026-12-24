#pragma once
// Characters and outfits from scripts, on top of humanoid:ApplyDescription:
//   Players:GetHumanoidDescriptionFromUserId(id)          what somebody wears on the website
//   Players:CreateHumanoidModelFromDescription(d, rig)    a character nobody plays (an NPC)
//   Players:CreateHumanoidModelFromUserId(id)             ... dressed like that person
//   player:LoadCharacterWithHumanoidDescription(d)        spawn again, in this outfit
//   description:SetAccessories(list) / GetAccessories()
//   humanoid.BodyHeightScale.Value (and the other five)   the character's size
//   StarterPlayer.CharacterWalkSpeed, .CameraMode, .LoadCharacterAppearance...   how everyone starts
struct lua_State;
namespace AvatarScript {
// Runs after RobloxMembers. `host`: this computer runs the game's server scripts.
void install(lua_State* L, bool host);
}
