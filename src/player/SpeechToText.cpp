#include "SpeechToText.h"
#include "../core/Captions.h"
#include "../core/Log.h"

#ifdef GB_SPEECH
#include <whisper.h>

#include <algorithm>
#include <memory>
#include <string>
#include <thread>
#include <vector>

// The model file, built into the program (CMakeLists.txt downloads it and checks it
// hasn't changed). .incbin puts the file's bytes in the program as they are, which is
// far quicker to build than a 30 MB C array.
#if defined(__APPLE__)
#define GB_ASM_SYM(x) "_" #x
#define GB_ASM_SECTION ".const_data"
#elif defined(_WIN32)
#define GB_ASM_SYM(x) #x
#define GB_ASM_SECTION ".section .rdata,\"dr\""
#else
#define GB_ASM_SYM(x) #x
#define GB_ASM_SECTION ".section .rodata"
#endif
__asm__(GB_ASM_SECTION "\n"
        ".global " GB_ASM_SYM(gbWhisperModel) "\n"
        ".balign 64\n"
        GB_ASM_SYM(gbWhisperModel) ":\n"
        ".incbin \"" GB_WHISPER_MODEL_FILE "\"\n"
        ".global " GB_ASM_SYM(gbWhisperModelEnd) "\n"
        GB_ASM_SYM(gbWhisperModelEnd) ":\n"
        ".byte 0\n"
        ".text\n");
extern "C" const unsigned char gbWhisperModel[];
extern "C" const unsigned char gbWhisperModelEnd[];

namespace SpeechToText {
namespace {

// Can this processor run the model's maths? (The x86 build uses AVX2, like any PC from
// about 2013 on; an older one just gets no captions instead of crashing.)
bool cpuOk() {
#if (defined(__x86_64__) || defined(__i386__)) && (defined(__GNUC__) || defined(__clang__))
    __builtin_cpu_init();
    return __builtin_cpu_supports("avx2") && __builtin_cpu_supports("fma");   // (every AVX2 processor has F16C too)
#else
    return true;   // (ARM: phones, Apple silicon)
#endif
}

void quiet(ggml_log_level, const char*, void*) {}   // (whisper.cpp's own logging: off)

struct Model {   // (kept until the app closes; never freed, so closing can't pull it from under the worker)
    whisper_context* ctx = nullptr;
    bool failed = false;
};

// Runs on Captions' worker thread only (one at a time).
std::string recognize(const std::vector<float>& pcm16k) {
    static Model& model = *new Model;
    if (model.failed) return {};
    if (!model.ctx) {
        whisper_log_set(quiet, nullptr);
        whisper_context_params cp = whisper_context_default_params();
        cp.use_gpu = false;
        const size_t size = (size_t)(gbWhisperModelEnd - gbWhisperModel);
        model.ctx = whisper_init_from_buffer_with_params(const_cast<unsigned char*>(gbWhisperModel), size, cp);
        if (!model.ctx) {
            model.failed = true;
            Log::system("Voice captions: the speech model couldn't be loaded, so captions are off.");
            return {};
        }
    }
    // Whisper wants at least a second: pad a short phrase with quiet.
    std::vector<float> pcm = pcm16k;
    if (pcm.size() < (size_t)(1.1 * WHISPER_SAMPLE_RATE)) pcm.resize((size_t)(1.1 * WHISPER_SAMPLE_RATE), 0.0f);

    whisper_full_params p = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
    const unsigned cores = std::max(1u, std::thread::hardware_concurrency());
    p.n_threads = (int)std::clamp(cores / 2, 1u, 4u);   // (leave the rest for the game)
    p.language = "en";
    p.translate = false;
    p.no_context = true;
    p.single_segment = true;
    p.no_timestamps = true;
    p.print_progress = false;
    p.print_realtime = false;
    p.print_special = false;
    p.print_timestamps = false;
    p.suppress_blank = true;
    p.suppress_nst = true;
    if (whisper_full(model.ctx, p, pcm.data(), (int)pcm.size()) != 0) return {};
    std::string text;
    const int n = whisper_full_n_segments(model.ctx);
    for (int i = 0; i < n; ++i) {
        if (whisper_full_get_segment_no_speech_prob(model.ctx, i) > 0.6f) continue;   // (just noise)
        if (const char* t = whisper_full_get_segment_text(model.ctx, i)) text += t;
    }
    return text;
}

} // namespace

void install() {
    if (!cpuOk()) {
        Log::system("Voice captions: this processor can't run the speech model, so you won't make captions (you still see others').");
        return;
    }
    Captions::setRecognizer(recognize);
}

} // namespace SpeechToText

#else   // (no speech model in this Player: the web one)

namespace SpeechToText {
void install() {}
}

#endif
