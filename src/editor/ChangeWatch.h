#pragma once
// Noticing changes for undo without slowing Studio down on big games.
//
// Studio finds out that you changed something by saving the whole game to text and comparing
// it with the last copy (Editor::trackChanges). That's simple and never misses anything, but
// it costs time for every object: with a whole imported game (20,000 parts) it took over a
// tenth of a second, every frame, so Studio crawled even when you did nothing.
//
// ChangeWatch decides when that full check is worth doing:
//   - Small games (the check takes under kCheapMs): every frame, as before.
//   - Big games: when a quick fingerprint of the game changes, and otherwise now and then
//     while you aren't touching anything (a safety net for rare changes the fingerprint
//     doesn't cover). The fingerprint covers what's usually edited: the tree (adding,
//     deleting, moving things in the Explorer), names, where things are, sizes, colours,
//     see-through-ness, materials, the usual switches, meshes, scripts, pictures,
//     attributes and tags, the game's settings and terrain, and everything about the
//     selected objects (what the Properties panel edits).
// Undo, Redo and saving always do the full check first (Editor), so nothing is ever lost.
#include <cstdint>

class Scene;

class ChangeWatch {
public:
    static constexpr double kCheapMs = 3.0;     // a full check this quick runs every frame
    static constexpr int    kMostSelected = 32; // selected objects fingerprinted in full

    // A quick sum of the game (see above). Equal sums: almost certainly nothing changed.
    static uint64_t fingerprint(Scene& scene);

    // Should Studio do the full check this frame? `now` in seconds; `quiet` = no mouse or
    // keyboard for a moment (the safety-net check waits for that, so it never lands while
    // you fly the camera or drag something).
    bool due(Scene& scene, double now, bool quiet);
    // A full check just ran and took `costMs`.
    void checked(Scene& scene, double now, double costMs);
    // Forget everything (a new game was opened): the next frame does the full check.
    void reset() { m_known = false; }

    // How long the safety net waits between full checks for a check this slow (about 60
    // times as long as the check takes, 2 to 30 seconds): rare enough to cost under 2% of
    // Studio's time. Undo, Redo and saving don't wait for it.
    static double safetyInterval(double costMs);

    double lastCostMs() const { return m_costMs; }

private:
    bool     m_known = false;      // a full check has run since the last reset
    uint64_t m_print = 0;          // the fingerprint at the last full check
    uint64_t m_pending = 0;        // the fingerprint worked out by due() this frame
    bool     m_havePending = false;
    double   m_lastFull = 0.0;     // when (seconds)
    double   m_costMs = 0.0;       // how long it took
};
