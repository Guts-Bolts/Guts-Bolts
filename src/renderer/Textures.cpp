#include "EditableImages.h"
#include "Textures.h"
#include "GL.h"
#include "Mesh.h"   // (Mesh::headless: no graphics card, so no pictures)
#include "../core/Log.h"
#include "../core/Paths.h"
#include "../core/Settings.h"
#include "ShirtTemplate.h"   // generated: assets/templates/shirt_template.png
#include "PantsTemplate.h"   // generated: assets/templates/pants_template.png
#include "LogoPng.h"         // generated: assets/logo/logo.png
#include "LogoHalloweenPng.h"   // generated: assets/logo/logo-halloween.png (and the two below)
#include "LogoAutumnPng.h"
#include "LogoChristmasPng.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>   // (Studio saves game pictures as PNG with it)
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_PSD
#define STBI_NO_HDR
#define STBI_NO_PIC
#define STBI_NO_PNM
#include <stb_image.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <map>
#include <cstring>
#include <vector>
#include "OrmPack.h"
#include "GpuCaps.h"
#include "../core/TexturePack.h"
#include <atomic>
#include <cstdlib>
#include <fstream>
#include <iterator>
#if !defined(__EMSCRIPTEN__)
#include <thread>
#endif

namespace Textures {

namespace {
// Settings > Graphics > Textures (Scalability::Texture): how sharp pictures stay when
// seen at an angle (anisotropic filtering), and on Low a little blurrier far away
// (less for the graphics card to read). For pictures loaded from now on.
void textureQuality() {
    const int q = std::clamp(GraphicsSettings::get().textureQuality, 0, 3);   // (Cinematic: like Epic)
#if !defined(GB_GLES) && !defined(__EMSCRIPTEN__)
    glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_LOD_BIAS, q == 0 ? 0.75f : 0.0f);
#endif
    static const bool hasAniso = [] {
        GLint n = 0;
        glGetIntegerv(GL_NUM_EXTENSIONS, &n);
        for (GLint i = 0; i < n; ++i) {
            const char* e = (const char*)glGetStringi(GL_EXTENSIONS, (GLuint)i);
            if (e && (std::strcmp(e, "GL_EXT_texture_filter_anisotropic") == 0 || std::strcmp(e, "GL_ARB_texture_filter_anisotropic") == 0))
                return true;
        }
        return false;
    }();
    if (!hasAniso) return;
    constexpr GLenum kMaxAniso = 0x84FE, kMaxAnisoLimit = 0x84FF;   // GL_TEXTURE_MAX_ANISOTROPY(_EXT), and its limit
    GLfloat most = 1.0f;
    glGetFloatv(kMaxAnisoLimit, &most);
    static const float kAniso[4] = {1.0f, 2.0f, 8.0f, 16.0f};
    glTexParameterf(GL_TEXTURE_2D, kMaxAniso, std::min(kAniso[q], std::max(1.0f, most)));
}
} // namespace

namespace {

struct Entry {
    unsigned tex = 0;
    int      w = 0, h = 0;
    bool     broken = false;      // tried and it isn't a picture
    double   retryAt = 0.0;       // not downloaded yet: look again later
};

std::map<std::string, Entry>& cache() {
    static std::map<std::string, Entry> c;
    return c;
}

// Packed occlusion / roughness / metalness pictures (orm()), by "occlusion|roughness|metalness".
struct Packed {
    unsigned    tex = 0;
    bool        has[3] = {false, false, false};
    bool        broken = false;
    double      retryAt = 0.0;
    std::string from[3];
};
std::map<std::string, Packed>& packed() {
    static std::map<std::string, Packed> c;
    return c;
}

double now() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

std::filesystem::path locate(const std::string& id) {
    if (id.rfind("gb:", 0) == 0) return Paths::downloaded(id.substr(3));
    std::error_code ec;
    std::filesystem::path p = Paths::gamesFolder() / id;
    if (std::filesystem::exists(p, ec)) return p;
    p = id;
    if (std::filesystem::exists(p, ec)) return p;
    return {};
}

// The classic smiley, as a flat picture (a 2D drawing, made here): two oval eyes
// and a U-shaped smile, see-through around them. Laid out like every face picture:
// the whole front of the head, bottom row first. Same shapes and places as the old
// 3D face (head-local units: x, y from -0.5 to 0.5).
void makeClassicFace(Entry& e) {
    const int n = 512;
    std::vector<unsigned char> px((size_t)n * n * 4, 0);
    auto smileY = [](float x) { float t = std::abs(x) / 0.2f; return -0.27f + 0.22f * std::pow(t, 1.7f); };
    const float aa = 1.2f / n;   // smooth edges (about a pixel)
    for (int r = 0; r < n; ++r)
        for (int c = 0; c < n; ++c) {
            const float x = (c + 0.5f) / n - 0.5f, y = (r + 0.5f) / n - 0.5f;
            float ink = 0.0f;
            // Eyes: ovals 0.065 wide and 0.13 tall, at (+-0.1, 0.16).
            for (float ex : {-0.1f, 0.1f}) {
                const float dx = (x - ex) / 0.0325f, dy = (y - 0.16f) / 0.065f;
                const float d = (std::sqrt(dx * dx + dy * dy) - 1.0f) * 0.0325f;   // ~distance to the edge
                ink = std::max(ink, std::clamp(0.5f - d / aa, 0.0f, 1.0f));
            }
            // Smile: a 0.055-thick line along the curve, with round ends.
            float best = 1e9f;
            for (int k = 0; k <= 80; ++k) {
                const float sx = -0.2f + 0.4f * k / 80.0f;
                best = std::min(best, std::hypot(x - sx, y - smileY(sx)));
            }
            ink = std::max(ink, std::clamp(0.5f - (best - 0.0275f) / aa, 0.0f, 1.0f));
            unsigned char* o = &px[((size_t)r * n + c) * 4];
            o[0] = o[1] = o[2] = 0;
            o[3] = (unsigned char)std::lround(ink * 255.0f);
        }
    glGenTextures(1, &e.tex);
    glBindTexture(GL_TEXTURE_2D, e.tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, n, n, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    glGenerateMipmap(GL_TEXTURE_2D);
    textureQuality();
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);
    e.w = e.h = n;
}

// A packed copy of a picture (TexturePack.h): "door.png.gbtex" next to "door.png".
std::filesystem::path packedFile(const std::filesystem::path& picture) {
    std::filesystem::path p = picture;
    p += ".gbtex";
    return p;
}

// Loads the packed copy, if there is an up-to-date one this graphics chip can read: no
// unpacking a PNG and no making smaller copies, just copying it over.
bool loadPacked(const std::filesystem::path& picture, Entry& e) {
    static const bool off = std::getenv("GB_NO_PACKED") != nullptr;   // (to compare)
    if (off) return false;
    const GpuCaps& caps = GpuCapsQuery::get();
    if (caps.safeMode || caps.version == 0) return false;
    const std::filesystem::path file = packedFile(picture);
    std::error_code ec;
    if (!std::filesystem::exists(file, ec)) return false;
    if (std::filesystem::last_write_time(file, ec) < std::filesystem::last_write_time(picture, ec)) return false;   // (the picture changed since)
    std::ifstream in(file, std::ios::binary);
    const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    TexturePack::View v;
    bool found = false;
    for (bool normal : {false, true}) {
        const TexturePack::Format f = TexturePack::pick(normal, caps.bc7, caps.bc5, caps.etc2);
        if (f != TexturePack::None && TexturePack::read(bytes, f, v)) { found = true; break; }
    }
    if (!found) return false;
    while (glGetError() != GL_NO_ERROR) {}
    glGenTextures(1, &e.tex);
    glBindTexture(GL_TEXTURE_2D, e.tex);
    for (size_t l = 0; l < v.levels.size(); ++l)
        glCompressedTexImage2D(GL_TEXTURE_2D, (GLint)l, TexturePack::glFormat(v.format), v.levels[l].width, v.levels[l].height, 0,
                               (GLsizei)v.levels[l].size, v.levels[l].data);
    if (glGetError() != GL_NO_ERROR) {   // (the driver said it could and then couldn't: the PNG it is)
        glBindTexture(GL_TEXTURE_2D, 0);
        glDeleteTextures(1, &e.tex);
        e.tex = 0;
        return false;
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, (GLint)v.levels.size() - 1);
    textureQuality();
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);
    e.w = v.width;
    e.h = v.height;
    return true;
}

// A downloaded picture is packed in the background the first time it's loaded, so
// every later load is fast. One at a time; the game never waits for it.
void packLater(const std::filesystem::path& picture, const unsigned char* px, int w, int h) {
#if defined(__EMSCRIPTEN__)
    (void)picture; (void)px; (void)w; (void)h;   // (the web Player doesn't keep files)
#else
    static std::atomic<int> busy{0};
    const GpuCaps& caps = GpuCapsQuery::get();
    if (!TexturePack::packable(w, h) || caps.safeMode || (!caps.bc7 && !caps.etc2) || busy.load() > 0) return;
    ++busy;
    std::vector<uint8_t> copy(px, px + (size_t)w * h * 4);
    std::thread([picture, copy = std::move(copy), w, h]() {
        const std::vector<uint8_t> bytes = TexturePack::pack(copy.data(), w, h, TexturePack::looksLikeNormalMap(picture.string()));
        const std::filesystem::path file = packedFile(picture);
        std::filesystem::path tmp = file;
        tmp += ".part";
        {
            std::ofstream out(tmp, std::ios::binary);
            out.write((const char*)bytes.data(), (std::streamsize)bytes.size());
        }
        std::error_code ec;
        if (!bytes.empty()) std::filesystem::rename(tmp, file, ec);   // (all at once: never half a file)
        else std::filesystem::remove(tmp, ec);
        --busy;
    }).detach();
#endif
}

void load(const std::string& id, Entry& e) {
    if (id == kClassicFace) { makeClassicFace(e); return; }
    stbi_set_flip_vertically_on_load(1);                   // GL wants the bottom row first
    int w = 0, h = 0, n = 0;
    unsigned char* px = nullptr;
    if (id == kShirtTemplatePicture || id == kPantsTemplatePicture) {   // baked into the program
        const bool shirt = id == kShirtTemplatePicture;
        px = stbi_load_from_memory(shirt ? kShirtTemplate : kPantsTemplate,
                                   (int)(shirt ? kShirtTemplateSize : kPantsTemplateSize), &w, &h, &n, 4);
    } else if (id == kLogoPicture) {                     // baked into the program too
        px = stbi_load_from_memory(kLogoPng, (int)kLogoPngSize, &w, &h, &n, 4);
    } else if (id == kLogoHalloweenPicture) {
        px = stbi_load_from_memory(kLogoHalloweenPng, (int)kLogoHalloweenPngSize, &w, &h, &n, 4);
    } else if (id == kLogoAutumnPicture) {
        px = stbi_load_from_memory(kLogoAutumnPng, (int)kLogoAutumnPngSize, &w, &h, &n, 4);
    } else if (id == kLogoChristmasPicture) {
        px = stbi_load_from_memory(kLogoChristmasPng, (int)kLogoChristmasPngSize, &w, &h, &n, 4);
    } else {
        std::filesystem::path p = locate(id);
        if (p.empty()) { e.retryAt = now() + 1.0; return; }   // maybe it's still downloading
        if (loadPacked(p, e)) return;
        px = stbi_load(p.string().c_str(), &w, &h, &n, 4);
        if (px && id.rfind("gb:", 0) == 0) packLater(p, px, w, h);
    }
    if (!px) {
        e.broken = true;
        Log::warn("\"" + id + "\" isn't a picture Guts and Bolts can read (use PNG or JPG).");
        return;
    }
    glGenTextures(1, &e.tex);
    glBindTexture(GL_TEXTURE_2D, e.tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    glGenerateMipmap(GL_TEXTURE_2D);
    textureQuality();
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);
    stbi_image_free(px);
    e.w = w;
    e.h = h;
}

} // namespace

unsigned get(const std::string& id) {
    // Headless (a game server, the tests): there's no graphics card to put a picture on, and
    // asking for one crashed. GameGui then just draws no picture, the same as one not loaded yet.
    if (id.empty() || Mesh::headless) return 0;
    if (id.rfind("editable://", 0) == 0) return EditableImages::texture(id);   // drawn by the game (EditableImages.h)
    Entry& e = cache()[id];
    if (!e.tex && !e.broken && now() >= e.retryAt) load(id, e);
    return e.tex;
}

bool size(const std::string& id, int& w, int& h) {
    if (!get(id)) return false;
    const Entry& e = cache()[id];
    w = e.w;
    h = e.h;
    return true;
}

void forget(const std::string& id) {
    // Packed pictures made from it are stale too (they're made again when next asked for).
    for (auto p = packed().begin(); p != packed().end();) {
        const Packed& k = p->second;
        if (k.from[0] == id || k.from[1] == id || k.from[2] == id) {
            if (k.tex) glDeleteTextures(1, &k.tex);
            p = packed().erase(p);
        } else ++p;
    }
    auto it = cache().find(id);
    if (it == cache().end()) return;
    if (it->second.tex) glDeleteTextures(1, &it->second.tex);
    cache().erase(it);
}

unsigned orm(const std::string& occlusion, const std::string& roughness, const std::string& metalness, bool has[3]) {
    has[0] = has[1] = has[2] = false;
    if (Mesh::headless || (occlusion.empty() && roughness.empty() && metalness.empty())) return 0;
    const std::string key = occlusion + "|" + roughness + "|" + metalness;
    Packed& e = packed()[key];
    if (!e.tex && !e.broken && now() >= e.retryAt) {
        e.from[0] = occlusion; e.from[1] = roughness; e.from[2] = metalness;
        // Read each one's pixels (bottom row first, like every picture here).
        stbi_set_flip_vertically_on_load(1);
        unsigned char* px[3] = {nullptr, nullptr, nullptr};
        OrmPack::Source src[3];
        bool waiting = false;
        for (int i = 0; i < 3; ++i) {
            if (e.from[i].empty()) continue;
            const std::filesystem::path p = locate(e.from[i]);
            if (p.empty()) { waiting = true; break; }   // maybe it's still downloading
            int n = 0;
            px[i] = stbi_load(p.string().c_str(), &src[i].w, &src[i].h, &n, 4);
            if (px[i]) { src[i].px = px[i]; e.has[i] = true; }
            else Log::warn("\"" + e.from[i] + "\" isn't a picture Guts and Bolts can read (use PNG or JPG).");
        }
        std::vector<unsigned char> out;
        int w = 0, h = 0;
        if (waiting) {
            e.retryAt = now() + 1.0;
            e.has[0] = e.has[1] = e.has[2] = false;
        } else if (!OrmPack::pack(src[0], src[1], src[2], out, w, h)) {
            e.broken = true;
        } else {
            glGenTextures(1, &e.tex);
            glBindTexture(GL_TEXTURE_2D, e.tex);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, out.data());
            glGenerateMipmap(GL_TEXTURE_2D);
            textureQuality();
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glBindTexture(GL_TEXTURE_2D, 0);
        }
        for (unsigned char* p : px) if (p) stbi_image_free(p);
    }
    for (int i = 0; i < 3; ++i) has[i] = e.tex && e.has[i];
    return e.tex;
}

unsigned put(const std::string& id, const unsigned char* rgba, int w, int h) {
    if (Mesh::headless) return 0;
    Entry& e = cache()[id];
    if (!e.tex) glGenTextures(1, &e.tex);
    // GL wants the bottom row first.
    std::vector<unsigned char> flipped((size_t)w * h * 4);
    for (int r = 0; r < h; ++r)
        std::memcpy(&flipped[(size_t)r * w * 4], rgba + (size_t)(h - 1 - r) * w * 4, (size_t)w * 4);
    glBindTexture(GL_TEXTURE_2D, e.tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, flipped.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);
    e.w = w;
    e.h = h;
    e.broken = false;
    return e.tex;
}

void clear() {
    for (auto& [id, e] : cache())
        if (e.tex) glDeleteTextures(1, &e.tex);
    for (auto& [id, e] : packed())
        if (e.tex) glDeleteTextures(1, &e.tex);
    packed().clear();
    cache().clear();
}

} // namespace Textures
