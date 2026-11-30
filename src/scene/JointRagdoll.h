#pragma once

class Scene;
class SceneNode;

// Roblox-style ragdolls: a script switches a character's Motor6D joints off and the body
// goes floppy; it switches them back on and the character gets up.
//
// In Roblox a character's body is held together by Motor6Ds (Neck, Left Shoulder, Right Hip...).
// The usual ragdoll script turns each one off (motor.Enabled = false, motor:Destroy() or
// motor.Part1 = nil) and puts a BallSocketConstraint in its place so the limb can swing.
// Here the engine sees the joints go off and lets its own ragdoll take the body (the same
// floppy one PlatformStand and the Ragdoll state use), with its built-in shoulders, hips and
// neck, so the BallSocketConstraints are welcome but not needed. Switch the motors back on
// (or make new ones) and the character stands up again.
//
// Works for the player's own character, for NPCs, and (in multiplayer) for another
// player's character when the server's script does it: the host tells their computer.
namespace JointRagdoll {

// How many of the body's joints (Neck, both shoulders, both hips) are switched off: the limb
// is there but nothing that holds it stiff (an enabled Motor6D / Motor / Weld / WeldConstraint)
// joins it to the rest of the body any more. `present` gets how many of those limbs there are.
int jointsOff(const SceneNode* rig, int* present = nullptr);

// Keeps an eye on one character's joints.
struct Watch {
    bool joined = false;   // it has had its joints on (a rig built with no joints at all never goes limp)
    bool limp = false;     // most of them are off now (at least 3 of the 5: a script that skips
                           // the Neck, so the character doesn't die, still counts; one dangling arm doesn't)
    // Look again (every frame is fine: it's a walk over the character's few parts). Returns limp.
    bool update(const SceneNode* rig);
    void reset() { joined = false; limp = false; }
};

// A fresh body (respawning): if a script switched any of the character's own joints off,
// cut them loose or deleted them, put new ones in (like Roblox, which gives you a new
// character). Call it once the limbs are back in their places. Returns true if it did.
bool restore(Scene& scene, SceneNode* rig);

}  // namespace JointRagdoll
