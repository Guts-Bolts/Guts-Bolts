#include "Captions.h"
#include "Log.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace Captions {

namespace {
std::mutex              g_mutex;          // guards everything below
std::condition_variable g_wake;
Recognizer              g_recognizer;
std::vector<float>      g_phrase;         // what's being said now (16 kHz)
std::deque<std::vector<float>> g_waiting; // phrases to write out
std::deque<std::string> g_done;           // captions ready to send
std::thread             g_worker;
bool                    g_stop = false;
std::atomic<bool>       g_slow{false};    // this device couldn't keep up: no more captions this time
int                     g_slowCount = 0;
unsigned                g_generation = 0; // bumped by cancel(): a phrase in progress is thrown away
std::vector<float>      g_carry;          // 48 kHz samples left over from the last feed() (fewer than 3)

constexpr size_t kMaxWaiting = 3;         // (behind: drop the oldest, keep up with what's said now)

void work() {
    std::unique_lock<std::mutex> lock(g_mutex);
    while (true) {
        g_wake.wait(lock, [] { return g_stop || !g_waiting.empty(); });
        if (g_stop) return;
        std::vector<float> pcm = std::move(g_waiting.front());
        g_waiting.pop_front();
        Recognizer r = g_recognizer;
        const unsigned gen = g_generation;
        lock.unlock();
        std::string text;
        const auto t0 = std::chrono::steady_clock::now();
        if (r) {
            try { text = clean(r(pcm)); }
            catch (...) { text.clear(); }   // (a recognizer that throws loses this phrase, not the game)
        }
        const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        const double heard = (double)pcm.size() / kOutRate;
        lock.lock();
        if (tooSlow(took, heard)) {
            if (++g_slowCount >= 2 && !g_slow) {
                g_slow = true;
                Log::system("Voice captions: this device is too slow to write out speech, so captions are off until the game restarts.");
            }
        } else {
            g_slowCount = 0;
        }
        if (!text.empty() && gen == g_generation) {
            g_done.push_back(text);
            if (g_done.size() > 8) g_done.pop_front();
        }
    }
}

// (with g_mutex held)
void submitLocked() {
    if (g_stop) { g_phrase.clear(); return; }   // (shutting down: don't start a new worker)
    if (g_phrase.size() >= (size_t)(kMinPhrase * kOutRate) && g_recognizer && !g_slow) {
        g_waiting.push_back(std::move(g_phrase));
        while (g_waiting.size() > kMaxWaiting) g_waiting.pop_front();
        if (!g_worker.joinable()) g_worker = std::thread(work);
        g_wake.notify_one();
    }
    g_phrase.clear();
}

// Stops the worker when the program ends, even if nobody called shutdown().
struct Stopper { ~Stopper() { shutdown(); } } g_stopper;
} // namespace

void setRecognizer(Recognizer r) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_recognizer = std::move(r);
}

bool available() {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_recognizer && !g_slow;
}

void feed(const float* pcm48k, int frames) {
    if (!pcm48k || frames <= 0) return;
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_recognizer || g_slow || g_stop) return;
    // Join on to what was left over last time, so no samples fall between two calls.
    std::vector<float> in(g_carry);
    in.insert(in.end(), pcm48k, pcm48k + frames);
    const size_t whole = in.size() - in.size() % 3;
    g_carry.assign(in.begin() + whole, in.end());
    std::vector<float> part = downsample(in.data(), (int)whole);
    g_phrase.insert(g_phrase.end(), part.begin(), part.end());
    if (g_phrase.size() >= (size_t)(kMaxPhrase * kOutRate)) submitLocked();
}

void endPhrase() {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_carry.clear();
    submitLocked();
}

void cancel() {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_phrase.clear();
    g_carry.clear();
    g_waiting.clear();
    g_done.clear();
    ++g_generation;
}

bool takeText(std::string& text) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_done.empty()) return false;
    text = std::move(g_done.front());
    g_done.pop_front();
    return true;
}

void shutdown() {
    std::thread worker;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_stop = true;
        g_waiting.clear();
        g_phrase.clear();
        g_carry.clear();
        worker = std::move(g_worker);
    }
    g_wake.notify_all();
    if (worker.joinable()) worker.join();
    std::lock_guard<std::mutex> lock(g_mutex);
    g_stop = false;
}

std::vector<float> downsample(const float* pcm48k, int frames) {
    std::vector<float> out;
    if (!pcm48k || frames <= 0) return out;
    out.reserve((size_t)frames / 3 + 1);
    for (int i = 0; i + 2 < frames; i += 3) out.push_back((pcm48k[i] + pcm48k[i + 1] + pcm48k[i + 2]) / 3.0f);
    return out;
}

std::string clean(const std::string& text) {
    // Drop anything in brackets: the model's sound labels ("[BLANK_AUDIO]", "(music)", "*coughs*").
    std::string kept;
    int depth = 0;
    for (char c : text) {
        if (c == '[' || c == '(' || c == '{') { ++depth; continue; }
        if (c == ']' || c == ')' || c == '}') { if (depth > 0) --depth; continue; }
        if (depth == 0) kept.push_back(c);
    }
    for (size_t a = kept.find('*'); a != std::string::npos; a = kept.find('*')) {   // *laughs*
        const size_t b = kept.find('*', a + 1);
        kept.erase(a, b == std::string::npos ? 1 : b - a + 1);
    }
    // Squeeze spaces (and turn new lines into spaces), trim.
    std::string out;
    for (char c : kept) {
        const bool space = c == ' ' || c == '\n' || c == '\r' || c == '\t';
        if (space) { if (!out.empty() && out.back() != ' ') out.push_back(' '); }
        else if ((unsigned char)c >= 0x20) out.push_back(c);
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    // Nothing real: only dots, dashes, punctuation...
    bool letters = false;
    for (char c : out) if (std::isalnum((unsigned char)c) || (unsigned char)c >= 0x80) { letters = true; break; }
    if (!letters) return {};
    if (out.size() > 200) {
        out.resize(200);
        while (!out.empty() && ((unsigned char)out.back() & 0xC0) == 0x80) out.pop_back();   // (don't cut a letter in half)
        if (!out.empty() && (unsigned char)out.back() >= 0xC0) out.pop_back();
    }
    return out;
}

bool tooSlow(double took, double heard) {
    return took > std::max(heard, 1.0) * 1.5;
}

} // namespace Captions
