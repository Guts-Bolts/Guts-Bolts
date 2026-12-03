#include "FyxaEyes.h"

#include <algorithm>
#include <vector>
#include <stb_image.h>         // (their code is in renderer/Textures.cpp)
#include <stb_image_write.h>

namespace FyxaEyes {

bool changesLook(const std::string& tool) {
    static const char* const kTools[] = {
        "build", "insert_object", "delete_object", "set_property", "find_and_change", "generate_level",
        "edit_mesh", "texture_mesh", "make_accessory", "terrain", "create_ui", "set_atmosphere",
        "create_physical_object", "style",
    };
    return std::any_of(std::begin(kTools), std::end(kTools), [&](const char* t) { return tool == t; });
}

void LookCheck::sawTool(const std::string& tool, bool ok, bool picture) {
    if (!ok) return;
    if (changesLook(tool)) { changed = true; looked = false; }
    if (picture) looked = true;   // (a tool can change things and show them in one go)
}

std::string lookReminder() {
    return "Before you finish: you changed the scene but haven't looked at it since. Take a screenshot "
           "(screenshot tool) and check the build really looks right: nothing floating, missing, sunk into "
           "the ground, overlapping or the wrong size or color. Fix anything wrong (then look again), and "
           "only then tell the user what you made. If it all looks right, say so in one line.";
}

std::string smallJpeg(const std::string& png, int maxSide, int quality) {
    int w = 0, h = 0, channels = 0;
    unsigned char* px = stbi_load_from_memory(reinterpret_cast<const unsigned char*>(png.data()), (int)png.size(),
                                              &w, &h, &channels, 3);
    if (!px || w <= 0 || h <= 0) { if (px) stbi_image_free(px); return {}; }
    // Shrink by averaging boxes of pixels (good enough for a picture an AI looks at).
    const int side = std::max(w, h);
    const int ow = side > maxSide ? std::max(1, w * maxSide / side) : w;
    const int oh = side > maxSide ? std::max(1, h * maxSide / side) : h;
    std::vector<unsigned char> out((size_t)ow * oh * 3);
    for (int y = 0; y < oh; ++y) {
        const int y0 = y * h / oh, y1 = std::max(y0 + 1, (y + 1) * h / oh);
        for (int x = 0; x < ow; ++x) {
            const int x0 = x * w / ow, x1 = std::max(x0 + 1, (x + 1) * w / ow);
            unsigned sum[3] = {0, 0, 0}, n = 0;
            for (int yy = y0; yy < y1; ++yy)
                for (int xx = x0; xx < x1; ++xx, ++n)
                    for (int c = 0; c < 3; ++c) sum[c] += px[((size_t)yy * w + xx) * 3 + c];
            for (int c = 0; c < 3; ++c) out[((size_t)y * ow + x) * 3 + c] = (unsigned char)(sum[c] / n);
        }
    }
    stbi_image_free(px);
    std::string jpeg;
    stbi_write_jpg_to_func([](void* ctx, void* data, int size) {
        static_cast<std::string*>(ctx)->append(static_cast<const char*>(data), (size_t)size);
    }, &jpeg, ow, oh, 3, out.data(), std::clamp(quality, 1, 100));
    return jpeg;
}

}
