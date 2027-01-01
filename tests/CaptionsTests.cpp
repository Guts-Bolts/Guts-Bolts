// Voice captions (core/Captions.h): what someone says on voice chat is written out on
// their own device a phrase at a time, tidied, and shown in the chat as a voice message,
// but not from people you muted, and not when Voice Captions is off in Settings.
// (The real recognizer is the Player's Whisper model; here a stand-in writes fixed words.)
#include "core/Captions.h"
#include "core/Settings.h"
#include "core/Voice.h"
#include "net/NetGame.h"

#include <chrono>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    std::cout << (ok ? "ok    " : "FAIL  ") << what << "\n";
    if (!ok) ++failures;
}
// Waits (a little) for the worker to write something out.
bool waitText(std::string& out, double seconds = 3.0) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
    while (std::chrono::steady_clock::now() < until) {
        if (Captions::takeText(out)) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return false;
}
void talk(double seconds) {   // 48 kHz, sent in 20 ms frames like voice chat
    std::vector<float> frame(960);
    for (int i = 0; i < 960; ++i) frame[i] = 0.2f * std::sin(i * 0.05f);
    for (int n = 0; n < (int)std::lround(seconds * 50.0); ++n) Captions::feed(frame.data(), 960);
}
} // namespace

int main() {
    // The small sums.
    {
        std::vector<float> in = {0.3f, 0.6f, 0.9f, -1.0f, -1.0f, -1.0f, 5.0f};
        std::vector<float> out = Captions::downsample(in.data(), (int)in.size());
        check(out.size() == 2 && std::abs(out[0] - 0.6f) < 1e-5f && out[1] == -1.0f, "48 kHz becomes 16 kHz: three samples averaged into one");
        check(Captions::downsample(nullptr, 10).empty(), "no sound, nothing out");
    }
    check(Captions::clean(" Hello [BLANK_AUDIO]  there!\n") == "Hello there!", "sound labels and extra spaces go");
    check(Captions::clean("(laughs) okay *coughs* go") == "okay go", "(laughs) and *coughs* go too");
    check(Captions::clean("[BLANK_AUDIO]").empty() && Captions::clean(" ... ").empty(), "nothing real said: no caption");
    check(Captions::clean(std::string(300, 'a')).size() == 200, "a caption is one chat line at most");
    check(Captions::clean("Caf\xc3\xa9 time") == "Caf\xc3\xa9 time", "letters like e-acute are kept");
    check(Captions::tooSlow(4.0, 2.0) && !Captions::tooSlow(0.5, 2.0), "a device taking twice as long as the talking can't keep up");
    check(!Captions::tooSlow(1.2, 0.6), "short phrases get at least a second");

    // Without a recognizer (Studio, the web Player): nothing is written out.
    talk(1.0);
    Captions::endPhrase();
    std::string text;
    check(!Captions::available() && !waitText(text, 0.3), "no speech model here: no captions");

    // With one.
    std::vector<size_t> heard;
    Captions::setRecognizer([&](const std::vector<float>& pcm) {
        heard.push_back(pcm.size());
        return std::string(" Hello [BLANK_AUDIO] everyone ");
    });
    check(Captions::available(), "a speech model is plugged in");
    talk(1.0);
    Captions::endPhrase();
    check(waitText(text) && text == "Hello everyone", "a phrase is written out, tidied");
    check(!heard.empty() && heard.back() == 16000, "the recognizer got one second at 16 kHz");
    talk(0.2);
    Captions::endPhrase();
    check(!waitText(text, 0.4), "a cough-length sound isn't sent to the recognizer");
    heard.clear();
    talk(12.0);   // talking on and on: written out in pieces
    check(waitText(text) && !heard.empty() && heard[0] == 160000, "ten seconds of talking is written out without waiting for a pause");
    Captions::cancel();
    talk(1.0);
    Captions::cancel();
    Captions::endPhrase();
    check(!waitText(text, 0.4), "leaving the game throws away what wasn't written out yet");

    // Sound that doesn't come in threes isn't lost between two calls.
    heard.clear();
    {
        std::vector<float> a(24002, 0.1f), b(23998, 0.1f);
        Captions::feed(a.data(), (int)a.size());
        Captions::feed(b.data(), (int)b.size());
        Captions::endPhrase();
    }
    check(waitText(text) && !heard.empty() && heard.back() == 16000, "left-over samples are joined on to the next part");

    // A recognizer that fails loses that phrase, and captions keep working.
    Captions::setRecognizer([](const std::vector<float>&) -> std::string { throw std::runtime_error("broken model"); });
    talk(1.0);
    Captions::endPhrase();
    check(!waitText(text, 0.4), "a failing speech model gives no caption");
    Captions::setRecognizer([](const std::vector<float>&) { return std::string("still here"); });
    talk(1.0);
    Captions::endPhrase();
    check(waitText(text) && text == "still here", "and the game carries on writing out the next phrase");
    Captions::setRecognizer({});
    Captions::shutdown();

    // In the chat: a voice message, no speech bubble; not from muted people; off in Settings.
    GraphicsSettings& gs = GraphicsSettings::get();
    gs.voiceCaptions = true;
    ChatLog log;
    log.translate = false;
    log.addVoice("Ada", "hi there");
    check(log.lines.size() == 1 && log.lines[0].voice && log.lines[0].text == "hi there" && log.lines[0].from == "Ada",
          "a caption is a chat line marked as a voice message");
    check(log.bubbles.empty(), "with no speech bubble");
    Voice::setMuted("Bob", true);
    log.addVoice("Bob", "you can't hear me");
    check(log.lines.size() == 1 && !ChatLog::showVoice("Bob"), "nothing from someone you muted");
    Voice::setMuted("Bob", false);
    gs.voiceCaptions = false;
    log.addVoice("Ada", "and now?");
    check(log.lines.size() == 1 && !ChatLog::showVoice("Ada"), "nothing with Voice Captions off");
    gs.voiceCaptions = true;
    log.addVoice("", "who?");
    check(log.lines.size() == 1, "a caption needs a speaker");

    std::cout << (failures ? "FAILED: " : "All passed: ") << failures << " failure(s)\n";
    return failures ? 1 : 0;
}
