// Fyxa's eyes (src/editor/FyxaEyes.h): the "did Fyxa look at its build?" check and small JPEGs for the cloud.
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image.h>
#include <stb_image_write.h>

#include "editor/FyxaEyes.h"

#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <vector>

#define CHECK(x) do { if (!(x)) { std::printf("FAILED at line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

using namespace FyxaEyes;

int main() {
    // Building something and finishing without looking asks for one look.
    LookCheck look;
    CHECK(!look.needsLook(true));
    look.sawTool("get_game_tree", true, false);
    CHECK(!look.needsLook(true));              // only reading: nothing to check
    look.sawTool("build", true, false);
    CHECK(look.needsLook(true));
    CHECK(!look.needsLook(false));             // a model that can't see isn't asked
    look.sawTool("screenshot", true, true);
    CHECK(!look.needsLook(true));              // it looked
    look.sawTool("set_property", true, false);
    CHECK(look.needsLook(true));               // changed again after looking
    look.reminders = 1;
    CHECK(!look.needsLook(true));              // only one reminder a request
    look.reset();
    look.sawTool("build", false, false);
    CHECK(!look.needsLook(true));              // a build that failed changed nothing
    CHECK(changesLook("terrain") && changesLook("insert_object") && !changesLook("screenshot") && !changesLook("read_script"));
    CHECK(lookReminder().find("screenshot") != std::string::npos);

    // A big PNG becomes a much smaller JPEG with the same shape.
    const int w = 1600, h = 900;
    std::vector<unsigned char> rgba((size_t)w * h * 4);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            unsigned char* p = &rgba[((size_t)y * w + x) * 4];
            p[0] = (unsigned char)(x * 255 / w); p[1] = (unsigned char)(y * 255 / h); p[2] = (unsigned char)((x * 7919u + y * 104729u) * 2654435761u >> 24);   // grainy, like a real render p[3] = 255;
        }
    std::string png;
    stbi_write_png_to_func([](void* ctx, void* data, int size) { static_cast<std::string*>(ctx)->append((const char*)data, (size_t)size); },
                           &png, w, h, 4, rgba.data(), w * 4);
    const std::string jpeg = smallJpeg(png);
    CHECK(jpeg.size() > 4 && (unsigned char)jpeg[0] == 0xFF && (unsigned char)jpeg[1] == 0xD8);   // a JPEG
    int jw = 0, jh = 0, jc = 0;
    unsigned char* back = stbi_load_from_memory((const unsigned char*)jpeg.data(), (int)jpeg.size(), &jw, &jh, &jc, 3);
    CHECK(back && jw == 768 && jh == 432);
    stbi_image_free(back);
    std::cout << "Screenshot: PNG " << png.size() / 1024 << " KB -> JPEG " << jpeg.size() / 1024 << " KB\n";
    CHECK(jpeg.size() < png.size());
    CHECK(jpeg.size() < 150 * 1024);        // fits the cloud's picture limit after base64
    CHECK(smallJpeg("not a picture").empty());

    std::cout << "FyxaEyes tests passed\n";
    return 0;
}
