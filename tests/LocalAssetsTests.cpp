// Files a game uses that are only on its maker's computer (src/online/LocalAssets.h): finding
// them in a saved game (properties and scripts' strings, not comments), swapping in their
// uploaded "gb:<id>", the files that came with Guts&Bolts, and the server's refusal.
//
//   LocalAssetsTests <games folder>
#include "online/LocalAssets.h"
#include "editor/StudioMcpAccess.h"

#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

using nlohmann::json;

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    std::cout << (ok ? "ok    " : "FAIL  ") << what << "\n";
    if (!ok) ++failures;
}
bool has(const std::vector<LocalAssets::Ref>& refs, const std::string& value) {
    for (const auto& r : refs) if (r.value == value) return true;
    return false;
}
const LocalAssets::Ref* get(const std::vector<LocalAssets::Ref>& refs, const std::string& value) {
    for (const auto& r : refs) if (r.value == value) return &r;
    return nullptr;
}
} // namespace

int main(int argc, char** argv) {
    using namespace LocalAssets;

    // Full paths, and what's already fine.
    for (const char* p : {"C:/Users/sam/Downloads/jump.wav", "C:\\Users\\sam\\a.png", "D:/art/", "\\\\nas\\share\\a.png",
                          "file:///C:/a.png", "~/Music/a.mp3", "/Users/sam/a.png", "/home/sam/a.ogg", "/tmp/x.wav"})
        check(isAbsoluteLocal(p), std::string("a full path: ") + p);
    for (const char* p : {"gb:12", "Ball Bearing Bash/ramp.png", "coin", "https://x.com/a.png", "/thumb/12", "a:b", ""})
        check(!isAbsoluteLocal(p), std::string("not a full path: ") + p);
    check(isLocalRef("Ball Bearing Bash/ramp.png") && isLocalRef("C:/a/b") && !isLocalRef("gb:12") && !isLocalRef("coin") &&
          !isLocalRef("https://x.com/a.png") && !isLocalRef("builtin:click"), "which strings are file references");
    check(uploadKind("a/B.PNG") == "decal" && uploadKind("x.jpeg") == "decal" && uploadKind("x.wav") == "audio" &&
          uploadKind("x.tga").empty() && uploadKind("x.obj").empty(), "what can be uploaded as it is");
    check(fileName("C:\\a\\b\\jump.wav") == "jump.wav" && fileName("C:/a/MBUAudio/") == "MBUAudio", "file names");

    // Scripts: strings, not comments; long strings and escapes.
    const std::string src = "local a = \"C:/x/a.wav\" -- \"C:/not/this.wav\"\n--[[ \"C:/nor/this.wav\"\n]]\n"
                            "local b = [[\nD:/long/b.png]]\nlocal c = 'it\\'s'\nlocal d = \"C:\\\\win\\\\d.png\"";
    const auto strings = luaStrings(src);
    check(strings.size() == 4, "four strings in the script (" + std::to_string(strings.size()) + ")");
    if (strings.size() == 4) {
        check(strings[0].value == "C:/x/a.wav" && strings[0].line == 1, "a quoted string and its line");
        check(strings[1].value == "D:/long/b.png" && strings[1].quote == '[' && strings[1].line == 4, "a long string");
        check(strings[2].value == "it's", "an escaped quote");
        check(strings[3].value == "C:\\win\\d.png" && strings[3].escaped, "escaped backslashes");
    }

    // A saved game: properties, a script, names that are only names, uploaded and shipped files.
    json game = {{"format", "GutsAndBolts"}, {"nodes", json::array({
        {{"name", "Ding"}, {"kind", "Sound"}, {"soundId", "C:/Users/sam/Downloads/ding.wav"}},
        {{"name", "Floor"}, {"kind", "Part"}, {"texture", "Ball Bearing Bash/floor.png"},
         {"children", json::array({{{"name", "Logo"}, {"kind", "Decal"}, {"texture", "gb:44"}}})}},
        {{"name", "C:/Users/sam/just-a-name.png"}, {"kind", "Part"}},
        {{"name", "Main"}, {"kind", "Script"}, {"source",
            "local DIR = \"C:/Users/sam/Downloads/MBUAudio/\"\nSounds.Play(DIR .. \"go.wav\")\n"
            "Sounds.Play(\"C:/Users/sam/Downloads/win.wav\") -- \"C:/old/comment.wav\"\nlocal t = \"gb:7\""}}})}};
    const auto refs = find(game);
    check(has(refs, "C:/Users/sam/Downloads/ding.wav"), "a sound's full path is found");
    check(has(refs, "Ball Bearing Bash/floor.png"), "a relative picture is found (the caller checks if it shipped)");
    check(!has(refs, "C:/Users/sam/just-a-name.png"), "a name is only a name");
    check(!has(refs, "gb:44") && !has(refs, "gb:7"), "uploaded files aren't local");
    check(!has(refs, "C:/old/comment.wav"), "paths in comments don't count");
    const Ref* folder = get(refs, "C:/Users/sam/Downloads/MBUAudio/");
    check(folder && folder->folder && folder->inScript && folder->line == 1 && folder->where == "Main", "a folder in a script, where and on which line");
    const Ref* win = get(refs, "C:/Users/sam/Downloads/win.wav");
    check(win && !win->folder && win->inScript && win->line == 3, "a file in a script");
    const Ref* ding = get(refs, "C:/Users/sam/Downloads/ding.wav");
    check(ding && ding->where == "Ding" && !ding->inScript, "a property: where it is");

    // Swapping in uploads: property values and whole script strings only.
    json swapped = game;
    const int n = swap(swapped, {{"C:/Users/sam/Downloads/ding.wav", "gb:1"}, {"C:/Users/sam/Downloads/win.wav", "gb:2"}});
    check(n == 2, "two swaps (" + std::to_string(n) + ")");
    check(swapped["nodes"][0]["soundId"] == "gb:1", "the property has the upload's id");
    const std::string newSrc = swapped["nodes"][3]["source"];
    check(newSrc.find("Sounds.Play(\"gb:2\")") != std::string::npos, "the script string has the upload's id");
    check(newSrc.find("\"C:/old/comment.wav\"") != std::string::npos, "the comment is left alone");
    check(newSrc.find("MBUAudio/") != std::string::npos, "a folder can't be swapped one file at a time");
    int k = 0;
    check(swapInScript("x = 'C:\\\\a\\\\b.png'", {{"C:\\a\\b.png", "gb:9"}}, &k) == "x = 'gb:9'" && k == 1, "an escaped Windows path swaps");

    // The server's refusal names the file, never the folders.
    const std::string problem = publishProblem(game.dump());
    check(problem.find("\"ding.wav\"") != std::string::npos, "the server names the file");
    check(problem.find("sam") == std::string::npos && problem.find("Downloads") == std::string::npos, "and not the folders");
    check(publishProblem(json({{"nodes", json::array({{{"texture", "C:/Users/sam"}}})}}).dump()).find("\"a file\"") != std::string::npos,
          "a user folder says \"a file\"");
    json fine = {{"nodes", json::array({{{"name", "C:/x.png"}, {"texture", "gb:1"}},
                                        {{"source", "-- C:/Users/sam/a.wav\nprint('gb:3')"}}})}};
    check(publishProblem(fine.dump()).empty(), "uploaded files, names and comments are fine");
    check(publishProblem("not json").empty(), "not a game: left to the other checks");

    // The files that came with Guts&Bolts.
    const auto shipped = parseShipped("# comment\nBall Bearing Bash/floor.png\r\n  \nBall Bearing Bash\\ramp.png\n");
    check(isShipped(shipped, "Ball Bearing Bash/floor.png") && isShipped(shipped, "./Ball Bearing Bash/ramp.png") &&
          isShipped(shipped, "Ball Bearing Bash\\floor.png") && !isShipped(shipped, "Ball Bearing Bash/mine.png"), "the shipped list");
    if (argc > 1) {
        std::ifstream f(std::string(argv[1]) + "/shipped-files.txt", std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        const auto list = parseShipped(text);
        check(isShipped(list, "Ball Bearing Bash/marble_ruby.png") && isShipped(list, "Ball Bearing Bash/marble_shine.png"),
              "games/shipped-files.txt has Ball Bearing Bash's marbles");
        for (const char* g : {"Ball Bearing Bash.gbscene", "Obby of Doom.gbscene", "Demolition Yard.gbscene"}) {
            std::ifstream in(std::string(argv[1]) + "/" + g, std::ios::binary);
            const std::string data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            check(!data.empty() && publishProblem(data).empty(), std::string(g) + " uses no local files");
        }
    }

    // Connected apps (website apps over MCP) can't upload the person's files; their own agents can.
    check(!StudioMcpAccess::appMay("upload_asset", true), "connected apps can't use upload_asset");

    std::cout << (failures ? "FAILED: " + std::to_string(failures) : std::string("all passed")) << "\n";
    return failures ? 1 : 0;
}
