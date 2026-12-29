#pragma once
#include <functional>
#include <string>
#include <vector>

// Voice captions: what someone says on voice chat, written out in the chat and marked
// as a voice message. For people who can't hear voice chat well, or have it off.
//
// The talker's own device turns their speech into words, on the device itself: a small
// speech model (Whisper tiny, English) built into the Player. No sound ever goes to an
// outside service and there are no keys or accounts. The words then go through the
// game's host like chat (and through the chat filter), to the people near enough to hear.
//
// This part is only the plumbing: it collects what the microphone sent, a phrase at a
// time, and runs the recognizer on its own thread so the game never waits for it. The
// recognizer itself is plugged in by the Player (player/SpeechToText.cpp), so Studio, the
// game server and the tests don't carry the model.
namespace Captions {

// Turns 16 kHz mono sound into words ("" if nothing was said). Runs on the worker thread.
using Recognizer = std::function<std::string(const std::vector<float>& pcm16k)>;
void setRecognizer(Recognizer r);
bool available();   // a recognizer is plugged in and this device is quick enough

// Sound going out on voice chat, as it's sent (48 kHz mono). A pause, or 10 seconds,
// ends a phrase and it's written out.
void feed(const float* pcm48k, int frames);
void endPhrase();
void cancel();      // left the game: forget what's waiting

// Finished captions, oldest first (on the game's thread). False if none.
bool takeText(std::string& text);

void shutdown();    // stop the worker (the app is closing)

// --- the small sums, for tests ------------------------------------------------------------
constexpr int    kInRate = 48000, kOutRate = 16000;
constexpr double kMaxPhrase = 10.0;   // seconds: longer talking is written out in pieces
constexpr double kMinPhrase = 0.5;    // shorter than this is a cough, not words
// 48 kHz to 16 kHz: each three samples averaged into one.
std::vector<float> downsample(const float* pcm48k, int frames);
// Tidies what the recognizer wrote: drops sound labels like "[BLANK_AUDIO]" or
// "(laughs)", squeezes spaces, trims, and keeps it to one chat line (200 letters).
// "" when nothing real is left.
std::string clean(const std::string& text);
// Is this device too slow to keep up? (it took `took` seconds to write out `heard` seconds)
bool tooSlow(double took, double heard);

} // namespace Captions
