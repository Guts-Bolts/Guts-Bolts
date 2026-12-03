#pragma once

#include <string>

// Fyxa's eyes: helps Fyxa look at what it built.
//  - LookCheck notices when a request changed the scene but Fyxa never looked at a picture of it
//    afterwards, so Studio can ask it once to take a screenshot and fix what looks wrong.
//  - smallJpeg makes screenshots small enough for the Guts&Bolts cloud (which counts every word-piece).
// Nothing here talks to a model or draws anything, so it can be tested on its own.
namespace FyxaEyes {

// Does this Studio tool change how the game looks (build, insert_object, terrain...)?
bool changesLook(const std::string& tool);

// One request's "did Fyxa look at what it made?" check.
struct LookCheck {
    bool changed = false;   // a tool changed the scene...
    bool looked = false;    // ...and a picture came back after that
    int reminders = 0;

    void reset() { *this = LookCheck(); }
    // After each Studio tool runs: ok = it worked, picture = its result had a picture.
    void sawTool(const std::string& tool, bool ok, bool picture);
    // Should Studio remind Fyxa to look before it finishes? (Only once a request, and only for
    // a model that can see pictures.)
    bool needsLook(bool canSee) const { return canSee && changed && !looked && reminders < 1; }
};

// What Studio tells Fyxa when it should look before finishing.
std::string lookReminder();

// A PNG screenshot as a smaller JPEG (longest side at most maxSide, quality 1-100), or "" if the
// PNG can't be read.
std::string smallJpeg(const std::string& png, int maxSide = 768, int quality = 70);

}
