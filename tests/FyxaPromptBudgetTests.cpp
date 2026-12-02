// FyxaPromptBudget: Fyxa's requests to free AI (the G&B cloud, Ollama) stay small.
#include "../src/editor/FyxaPromptBudget.h"
#include "../src/editor/AiTools.h"

#include <cstdlib>
#include <iostream>
#include <string>

using nlohmann::json;

#define CHECK(condition) do { if (!(condition)) { \
    std::cerr << "FAILED at line " << __LINE__ << ": " #condition << "\n"; \
    return EXIT_FAILURE; \
} } while (false)

int main() {
    using namespace FyxaPromptBudget;

    // A Studio-style description keeps what it does, when not to use it, its inputs and one example.
    const std::string description =
        "Builds many parts at once.\n\nWHEN TO USE: Building a castle.\n\nDO NOT USE: For one part use insert_object.\n\n"
        "INPUTS: parts (required).\n\nOUTPUT: {object_id}.\n\nPRECONDITIONS: Not during a playtest.\n\n"
        "POSTCONDITIONS: One Model.\n\nCOMMON WORKFLOW: get_game_tree -> build.\n\n"
        "EXAMPLES: \"Build a house\" -> build {model: \"House\"}. \"Stairs\" -> build {repeat}.\n\nDOMAIN: GAME.";
    const std::string small = compactDescription(description);
    CHECK(small.find("Builds many parts at once.") == 0);
    CHECK(small.find("DO NOT USE: For one part") != std::string::npos);
    CHECK(small.find("INPUTS: parts (required).") != std::string::npos);
    CHECK(small.find("\"Build a house\" -> build") != std::string::npos);
    CHECK(small.find("Stairs") == std::string::npos);
    CHECK(small.find("WHEN TO USE") == std::string::npos && small.find("OUTPUT") == std::string::npos);
    CHECK(small.find("COMMON WORKFLOW") == std::string::npos && small.find("DOMAIN") == std::string::npos);
    // Plain text (outside MCP tools) is only cut to length, never split inside a letter.
    CHECK(compactDescription("Search the web.") == "Search the web.");
    const std::string longText = std::string(1500, 'a') + "\xC3\xA9" + std::string(100, 'b');
    const std::string longCut = compactDescription(longText, 1502);
    CHECK(longCut.size() <= 1502 && longCut.substr(longCut.size() - 3) == "...");
    CHECK(compactDescription(std::string(1499, 'x') + "\xC3\xA9", 1502).size() <= 1502);

    // Every real Studio tool gets much shorter but keeps its name, inputs and parameters.
    json tools = json::array();
    for (const auto& t : AiTools::mcpTools())
        tools.push_back({{"type", "function"}, {"function", {{"name", t["name"]}, {"description", t["description"]}, {"parameters", t["inputSchema"]}}}});
    const json compact = compactOllamaTools(tools);
    CHECK(compact.size() == tools.size());
    for (std::size_t i = 0; i < tools.size(); ++i) {
        CHECK(compact[i]["function"]["name"] == tools[i]["function"]["name"]);
        CHECK(compact[i]["function"]["parameters"] == tools[i]["function"]["parameters"]);
        CHECK(compact[i]["function"]["description"].get<std::string>().size() <= 2400);
        const std::string d = tools[i]["function"]["description"].get<std::string>();
        if (d.find("INPUTS: ") != std::string::npos)
            CHECK(compact[i]["function"]["description"].get<std::string>().find("INPUTS: ") != std::string::npos);
    }
    const std::size_t before = estimateTokens(tools), after = estimateTokens(compact);
    std::cout << "All Studio tools: about " << before << " tokens before, " << after << " after\n";
    CHECK(after * 10 <= before * 7);   // at least 30% fewer (the parameters themselves stay whole)

    // Older tool results are cut, the newest stay whole, and only the newest picture is kept.
    const std::string big(5000, 'x');
    json history = json::array({
        {{"role", "user"}, {"content", "build an obby"}},
        {{"role", "tool"}, {"name", "get_game_tree"}, {"content", big}},
        {{"role", "tool"}, {"name", "screenshot"}, {"content", "old picture"}, {"images", json::array({"AAA"})}},
        {{"role", "assistant"}, {"content", big}},
        {{"role", "tool"}, {"name", "build"}, {"content", big}},
        {{"role", "tool"}, {"name", "build"}, {"content", big}},
        {{"role", "tool"}, {"name", "screenshot"}, {"content", "new picture"}, {"images", json::array({"BBB"})}},
        {{"role", "tool"}, {"name", "get_errors"}, {"content", big}},
    });
    const json cut = compactHistory(history, 3, 1500);
    CHECK(cut.size() == history.size());
    CHECK(cut[0] == history[0] && cut[3] == history[3]);                 // people's and Fyxa's words never change
    CHECK(cut[7]["content"] == big && cut[5]["content"] == big);          // the newest 3 tool results stay whole
    CHECK(cut[6].contains("images") && !cut[2].contains("images"));       // only the newest picture
    CHECK(cut[4]["content"].get<std::string>().size() < 1700);
    CHECK(cut[1]["content"].get<std::string>().find("Older result shortened") != std::string::npos);
    CHECK(cut[2]["content"] == "old picture");
    CHECK(estimateTokens(cut) < estimateTokens(history));
    CHECK(compactHistory(json::object()).empty());

    // Ollama's window fits the request, with room for the answer.
    CHECK(ollamaContextFor(0) == 8192);
    CHECK(ollamaContextFor(5000) == 12288);
    CHECK(ollamaContextFor(12000) == 16384);
    CHECK(ollamaContextFor(1000000) == 32768);

    std::cout << "FyxaPromptBudget tests passed\n";
    return EXIT_SUCCESS;
}
