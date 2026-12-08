#pragma once
// "Check my game" (EditorGameCheck.cpp): one button that looks over the whole place and
// lists what would go wrong when people play it, each with what to do about it. The
// same findings come back from the validate_scene AI tool, so Fyxa and connected apps
// see what the person sees.
//
// A finding is {object_id (or null for the whole game), name, severity: error|warning|info,
// code, message, fix, auto_fix?}. auto_fix is a safe one-click fix: a few AI tool calls
// ({tool, args}) run in order, where "$1" in an argument is the object_id the first
// call made (an insert_object). Only fixes that can't surprise anyone get one; the rest
// say what to do in `fix`.
#include <string>
#include <nlohmann/json.hpp>

namespace GameCheck {

// The one-click fix for a finding's code, or null when there isn't a safe one.
nlohmann::json autoFix(const std::string& code, const std::string& objectId, const nlohmann::json& extra = nullptr);

// Which heading a finding goes under in the window: "Spawning", "Scripts", "Physics",
// "Settings" or "Objects".
const char* groupOf(const std::string& code);

// "$1" in a step's arguments becomes `made` (the object the first step made).
nlohmann::json fillIn(const nlohmann::json& args, const std::string& made);

} // namespace GameCheck
