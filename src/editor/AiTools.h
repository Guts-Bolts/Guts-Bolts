#pragma once
#include <functional>
#include <string>
#include <nlohmann/json.hpp>

// What AI helpers can do in Studio. The same tools serve Studio's Assistant tab
// and outside AI apps connected through MCP (the Model Context Protocol) such as
// Claude Desktop or Claude Code. Everything they change is undoable (Ctrl+Z).
//
// Every tool answers with structured JSON (`data`), so an AI can check what really
// happened instead of guessing:
//   {"success": true, "operation": "set_property", "object_id": "#42", "resulting_state": {...}, "warnings": [...]}
//   {"success": false, "operation": "...", "error": {"code": "OBJECT_NOT_FOUND", "message": "...",
//    "recoverable": true, "suggested_action": "..."}}
struct AiToolResult {
    std::string    text;          // what happened (the JSON below, written out)
    std::string    png;           // a picture, for the screenshot tool
    bool           error = false;
    nlohmann::json data;          // the same result as structured JSON
    // Not finished yet (a playtest key held for 2 seconds, prints from code that waits, a
    // screenshot of the next drawn frame): whoever can wait calls this once a frame, and it
    // fills in the result and returns true when it's done. `final` = true: give up waiting
    // now and answer with what there is. Empty = finished already.
    std::function<bool(AiToolResult& r, bool final)> wait;
    // Finish it right away (for callers that can't wait a few frames).
    void finishNow() { if (wait) { auto w = std::move(wait); wait = nullptr; w(*this, true); } }
};

namespace AiTools {
// Every tool: [{name, description, input_schema}] (the shape Claude's API uses).
const nlohmann::json& list();
// The same tools for MCP: {name, title, description, inputSchema, annotations, _meta}.
// annotations say which tools only look (readOnlyHint) and which delete things
// (destructiveHint); _meta has the engine area ("gutsbolts/domain") and a risk level.
const nlohmann::json& mcpTools();
// Instructions for an AI working in Studio (the Assistant's system prompt, MCP's server instructions).
const char* guide();
// The engine reference (get_engine_info, MCP resources): "overview", "concepts",
// "coordinates", "workflows" or "capabilities" (text); "" for anything else.
std::string engineDoc(const std::string& topic);
// What the tools can and can't do, as JSON (the capability manifest).
nlohmann::json capabilities();
// MCP resources/list: the gutsbolts:// pages.
const nlohmann::json& resources();
// MCP prompts/list and prompts/get: ready-made requests for common jobs, each with
// the tool workflow to follow (null if there's no such prompt).
const nlohmann::json& prompts();
nlohmann::json prompt(const std::string& name, const nlohmann::json& args);
}
