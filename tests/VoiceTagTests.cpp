// Voice chat's speaker icon (game/VoiceTag.h, core/Voice.h): it glows green with how loud
// someone talks, it's easy to hit with a finger, it sits on the screen where their head is,
// the host's "(host)" name still finds their voice, and someone you muted keeps a greyed
// icon while they talk (so you can unmute them from it) without their voice being played.
#include "core/Voice.h"
#include "game/VoiceTag.h"

#include <cmath>
#include <iostream>
#include <string>
#include <vector>

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    std::cout << (ok ? "ok    " : "FAIL  ") << what << "\n";
    if (!ok) ++failures;
}
std::vector<Voice::Tag> tags() {
    std::vector<Voice::Tag> out;
    Voice::eachTag([&](const Voice::Tag& t) { out.push_back(t); });
    return out;
}
} // namespace

int main() {
    // The glow: up fast when they talk, down slower, never past 0..1.
    float g = 0.0f;
    for (int i = 0; i < 6; ++i) g = VoiceTag::glowStep(g, 1.0f, 1.0f / 60.0f);
    check(g > 0.8f, "the glow comes up within a tenth of a second of loud talking");
    float down = g;
    for (int i = 0; i < 6; ++i) down = VoiceTag::glowStep(down, 0.0f, 1.0f / 60.0f);
    check(down < g && down > 0.3f, "and goes down a little slower, so it doesn't flicker");
    check(VoiceTag::glowStep(0.5f, 7.0f, 10.0f) <= 1.0f && VoiceTag::glowStep(0.5f, -3.0f, 10.0f) >= 0.0f,
          "the glow stays between 0 and 1");
    check(VoiceTag::glowStep(0.4f, 1.0f, 0.0f) == 0.4f, "no time passing changes nothing");

    // Louder = a bigger, brighter glow.
    check(VoiceTag::glowRadius(10.0f, 1.0f) > VoiceTag::glowRadius(10.0f, 0.2f), "louder talking makes a bigger glow");
    check(VoiceTag::glowAlpha(1.0f, 1.0f) > VoiceTag::glowAlpha(0.1f, 1.0f), "and a brighter one");
    check(VoiceTag::glowAlpha(1.0f, 0.0f) == 0, "a faded-out icon has no glow");
    check(VoiceTag::glowAlpha(0.0f, 1.0f) > 0, "someone talking quietly still glows a little");

    // Easy to hit: at least a finger wide.
    check(VoiceTag::hits(100, 100, 8, 118, 100), "a tap just beside a small icon still counts");
    check(!VoiceTag::hits(100, 100, 8, 130, 100), "a tap well away doesn't");
    check(VoiceTag::hits(100, 100, 40, 135, 100), "a big icon counts out to its own edge");

    // On the screen where their head is.
    float sx = 0, sy = 0;
    check(VoiceTag::toScreen(0, 0, 1, 0, 0, 800, 600, sx, sy) && sx == 400 && sy == 300, "straight ahead is the middle of the screen");
    check(VoiceTag::toScreen(1, 1, 1, 0, 0, 800, 600, sx, sy) && sx == 800 && sy == 0, "top right is top right");
    check(!VoiceTag::toScreen(0, 0, -1, 0, 0, 800, 600, sx, sy), "behind the camera: no icon");
    check(!VoiceTag::toScreen(3, 0, 1, 0, 0, 800, 600, sx, sy), "far off the side: no icon");

    // The remembered glows are tidied now and then, not on every draw.
    check(!VoiceTag::timeToTidy(100, 5000, 0), "a few names: nothing to tidy");
    check(VoiceTag::timeToTidy(300, 5000, 0), "many names: tidy");
    check(!VoiceTag::timeToTidy(300, 5001, 5000), "and not again on the very next draw");
    check(VoiceTag::timeToTidy(300, 5600, 5000), "but again once they've had time to go stale");

    // The host is "Name (host)" on the player list, "Name" in voice chat.
    check(VoiceTag::voiceName("Ada (host)") == "Ada", "the host's list name finds their voice");
    check(VoiceTag::voiceName("Ada") == "Ada", "other names stay as they are");
    check(VoiceTag::voiceName(" (host)") == " (host)", "a name that's only the word host isn't emptied");
    // Nobody joining can call themselves "Name (host)" and pass for the host.
    check(VoiceTag::joinName("Ada (host)") == "Ada", "a joiner's (host) mark is taken off");
    check(VoiceTag::joinName("Ada (host) (host)") == "Ada", "however many times");
    check(VoiceTag::joinName(" (host)") == "Player" && VoiceTag::joinName("") == "Player", "a name that's nothing else becomes Player");
    check(VoiceTag::joinName("Host") == "Host" && VoiceTag::joinName("Ada (hosting)") == "Ada (hosting)", "other names stay as they are");

    // Muted: their voice isn't played (no sound here at all), but their greyed icon shows.
    Voice::forgetAll();
    const std::string bytes = Voice::pack(nullptr, 0);
    Voice::receive("Bob", bytes, glm::vec3(1, 2, 3));
    check(tags().empty(), "with no sound device, a voice that can't play shows no icon");
    Voice::setMuted("Bob", true);
    check(Voice::muted("Bob"), "Bob is muted");
    Voice::receive("Bob", bytes, glm::vec3(4, 5, 6));
    std::vector<Voice::Tag> t = tags();
    check(t.size() == 1 && t[0].name == "Bob" && t[0].muted && t[0].talking, "muted Bob talking keeps a greyed icon");
    check(!t.empty() && t[0].pos == glm::vec3(4, 5, 6) && t[0].level == 0.0f, "over his head, with no glow");
    check(!Voice::speaking("Bob"), "but his voice isn't counted as heard");
    Voice::setMuted("Bob", false);
    check(!Voice::muted("Bob") && tags().empty(), "unmuting him takes the greyed icon away until he talks again");
    Voice::setMuted("Cy", true);
    Voice::receive("Cy", bytes, glm::vec3(0));
    Voice::forget("Cy");
    check(tags().empty() && Voice::muted("Cy"), "someone leaving takes their icon (and you keep them muted)");
    Voice::setMuted("Cy", false);
    Voice::forgetAll();

    std::cout << (failures ? "FAILED: " : "All passed: ") << failures << " failure(s)\n";
    return failures ? 1 : 0;
}
