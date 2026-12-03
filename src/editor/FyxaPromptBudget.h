#pragma once

#include <cstddef>
#include <string>
#include <nlohmann/json.hpp>

// Keeps what Fyxa sends to a model small, so free AI goes further:
//  - the Guts&Bolts cloud (Cloudflare Workers AI) is paid for per word-piece ("token"), from a free
//    daily allowance shared by the whole site;
//  - Ollama on a player's own computer only reads a window of tokens (its "context") and quietly
//    forgets the start of anything longer, which is where Fyxa's rules are.
// Nothing here talks to a model: it only shortens JSON, so it can be tested on its own.
namespace FyxaPromptBudget {

// Rough tokens in some text (about 4 letters a token for English and JSON).
std::size_t estimateTokens(const std::string& text);
std::size_t estimateTokens(const nlohmann::json& value);

// A Studio tool description ("Makes up to 500 parts...\n\nWHEN TO USE: ...\n\nINPUTS: ...") cut down to
// what a model needs to pick and call it: what it does, when not to use it, its inputs and one example,
// each with its own size limit.
// Text without those section headings (outside MCP tools) is only cut to maxChars.
std::string compactDescription(const std::string& description, std::size_t maxChars = 2400);

// Ollama-style tools ([{type: "function", function: {name, description, parameters}}]) with compact descriptions.
nlohmann::json compactOllamaTools(const nlohmann::json& tools, std::size_t maxChars = 2400);

// The conversation with older tool results shortened: the newest keepFull tool results stay whole;
// older ones are cut to maxToolChars (with a note saying so), and only the newest picture is kept.
// The user's and Fyxa's own words are never changed.
nlohmann::json compactHistory(const nlohmann::json& messages, std::size_t keepFull = 3, std::size_t maxToolChars = 1500);

// How big Ollama's context window should be for a request of about promptTokens, with room for the
// answer: at least 8192, rounded up to a multiple of 4096, at most 32768.
int ollamaContextFor(std::size_t promptTokens);

}
