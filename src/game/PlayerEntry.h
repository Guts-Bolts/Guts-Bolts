#pragma once
#include <string>
#include <utility>
#include <vector>

// One row of the in-game player list.
struct PlayerEntry {
    std::string name;
    bool        admin = false;   // the official staff account (checked with its signature)
    bool        verified = false;   // has the (signed) Verified badge
    std::vector<std::pair<std::string, std::string>> stats;   // leaderstats: ("Coins", "12")...
    bool        creator = false;   // made this game (a little hammer shows next to their name)
    int         voice = 0;         // voice chat: 0 quiet, 1 talking right now, 2 muted by you
    bool        voiceOn = false;   // voice chat works here: their speaker icon shows (click it to mute them)
    float       voiceLevel = 0.0f; // how loud they're talking right now, 0..1 (the icon's green glow)
    std::string team;              // their team's name ("" = no team / Neutral)
    float       teamColor[3] = {1.0f, 1.0f, 1.0f};
    int         club = 0;          // Boltworks Club tier: 0 none, 1 BWC, 2 TBC, 3 OBC (a little icon by the name)
    bool        me = false;        // this computer's own player (their row is highlighted)
};
