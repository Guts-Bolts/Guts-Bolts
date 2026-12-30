// Pictures in Roblox imports: Decals, Textures, GUI images and Sky faces with rbxassetid://
// links are downloaded into the games folder ("roblox/<id>.png") so they show here, instead of
// keeping links nothing can load. A decal asset (an XML description that points at its image)
// is followed to the image. Saving back to a Roblox file writes the rbxassetid:// links again.
// The "downloads" are put in the cache first, so this needs no network.
//
//   RobloxPictureImportTests
#include "core/Paths.h"
#include "renderer/Mesh.h"
#include "scene/RobloxFile.h"
#include "scene/RobloxMesh.h"
#include "scene/Scene.h"
#include "scene/SceneNode.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    std::cout << (ok ? "ok    " : "FAIL  ") << what << "\n";
    if (!ok) ++failures;
}
std::string content(const char* name, const std::string& url) {
    return std::string("<Content name=\"") + name + "\"><url>" + url + "</url></Content>";
}
std::string item(const std::string& cls, const std::string& name, const std::string& props, const std::string& inside = "") {
    return "<Item class=\"" + cls + "\"><Properties><string name=\"Name\">" + name + "</string>" + props + "</Properties>" + inside + "</Item>";
}
SceneNode* find(Scene& scene, const std::string& name) {
    SceneNode* found = nullptr;
    scene.forEach([&](SceneNode* n) { if (!found && n->name == name) found = n; });
    return found;
}
} // namespace

int main() {
    Mesh::headless = true;   // (no graphics card needed)
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path cache = Paths::gamesFolder() / "roblox";
    fs::create_directories(cache, ec);
    // An image, and a decal asset whose description points at another image.
    const std::string png = std::string("\x89PNG\r\n\x1a\n", 8) + std::string(32, '\0');
    auto put = [&](const std::string& id, const std::string& bytes) {
        std::ofstream f(cache / (id + ".png"), std::ios::binary | std::ios::trunc);
        f << bytes;
    };
    put("98760001", png);
    put("98760002", png);
    put("98760003", "<roblox><Item class=\"Decal\"><Properties><Content name=\"Texture\"><url>http://www.roblox.com/asset/?id=98760002</url>"
                    "</Content></Properties></Item></roblox>");
    put("98760004", "<html>not a picture</html>");

    // The helpers.
    check(RobloxMesh::fetchPicture("98760001") == "roblox/98760001.png", "a cached picture is used as it is");
    check(RobloxMesh::fetchPicture("98760003") == "roblox/98760002.png", "a decal asset leads to its image");
    check(RobloxMesh::fetchPicture("98760004").empty(), "something that isn't a picture isn't used");
    check(RobloxMesh::pictureLink("roblox/98760001.png") == "rbxassetid://98760001", "saving back writes the Roblox link");
    check(RobloxMesh::pictureLink("images/door.png") == "images/door.png" && RobloxMesh::pictureLink("roblox/x.png") == "roblox/x.png",
          "our own pictures are saved as they are");

    const fs::path dir = fs::temp_directory_path() / "gb-roblox-pictures";
    fs::create_directories(dir, ec);
    const std::string xml = "<roblox version=\"4\">" +
        item("Model", "Shop", "",
             item("Part", "Wall", "",
                  item("Decal", "Sign", content("Texture", "rbxassetid://98760001")) +
                  item("Texture", "Bricks", content("Texture", "http://www.roblox.com/asset/?id=98760003"))) +
             item("ScreenGui", "Menu", "",
                  item("ImageLabel", "Logo", content("Image", "rbxassetid://98760001")) +
                  item("ImageButton", "Buy", content("Image", "rbxassetid://98760002") + content("HoverImage", "rbxassetid://98760001"))) +
             item("Sky", "Night", content("SkyboxBk", "rbxassetid://98760001") + content("SkyboxUp", "rbxasset://textures/sky/sky512_up.tex"))) +
        "</roblox>";
    const fs::path file = dir / "shop.rbxmx";
    { std::ofstream f(file); f << xml; }

    Scene scene;
    RobloxFile::Report report;
    std::string err;
    auto top = RobloxFile::importModel(scene, nullptr, file.string(), report, err);
    check(err.empty() && top.size() == 1, "the model imports: " + err);
    SceneNode* sign = find(scene, "Sign");
    SceneNode* bricks = find(scene, "Bricks");
    SceneNode* logo = find(scene, "Logo");
    SceneNode* buy = find(scene, "Buy");
    SceneNode* sky = find(scene, "Night");
    check(sign && sign->texture == "roblox/98760001.png", "a Decal's picture is downloaded and used");
    check(bricks && bricks->texture == "roblox/98760002.png", "a Texture pointing at a decal asset gets the decal's image");
    check(logo && logo->gui.image == "roblox/98760001.png", "an ImageLabel's picture comes across");
    check(buy && buy->gui.image == "roblox/98760002.png" && buy->gui.hoverImage == "roblox/98760001.png",
          "so do an ImageButton's normal and hover pictures");
    check(sky && sky->sky.bk == "roblox/98760001.png", "a Sky face comes across");
    check(sky && sky->sky.up.empty(), "a Roblox built-in sky picture still means our own sky");
    bool noteAboutPictures = false;
    for (const std::string& n : report.notes) if (n.find("picture") != std::string::npos) noteAboutPictures = true;
    check(!noteAboutPictures, "no \"couldn't download\" notes when every picture came across");

    // Saving back to a Roblox file writes the links again (not our games-folder paths).
    const fs::path out = dir / "shop-out.rbxmx";
    check(RobloxFile::exportModel(scene, top, out.string(), err), "it saves back to a Roblox file: " + err);
    std::ifstream in(out);
    const std::string saved((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    check(saved.find("rbxassetid://98760001") != std::string::npos && saved.find("rbxassetid://98760002") != std::string::npos,
          "the saved file has the rbxassetid:// links");
    check(saved.find("roblox/987600") == std::string::npos, "and none of our cache paths");

    for (const char* id : {"98760001", "98760002", "98760003", "98760004"}) fs::remove(cache / (std::string(id) + ".png"), ec);
    fs::remove_all(dir, ec);
    std::cout << (failures ? "FAILED: " + std::to_string(failures) : std::string("all passed")) << "\n";
    return failures ? 1 : 0;
}
