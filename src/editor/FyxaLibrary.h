#pragma once

#include <string>
#include <nlohmann/json.hpp>

// Fyxa and the Library: Fyxa can search the Library and add models, decals and sounds to
// the game you're making. Free things (and things you already own or made) go straight in.
// Anything that costs Bolts always waits for the person to press Buy, even in bypass
// permissions mode: bypass only skips questions about your own game, never your money,
// your account or other people (see alwaysAsks). This file is only the deciding part, so
// it can be tested without a server or a window; AssistantPanel does the asking and
// Editor::insertLibraryAsset puts things in the game.
namespace FyxaLibrary {

// The "list" arguments for fyxa_library_search ({} and an error when the arguments are bad).
nlohmann::json listArgs(const nlohmann::json& toolArgs, std::string& error);

// A short list for Fyxa: id, name, kind, creator, price (0 = free), whether you have it.
nlohmann::json summarize(const nlohmann::json& assets, const std::string& myId, std::size_t limit = 12);

enum class Next { Insert, AskToBuy, Refuse };
// What fyxa_library_insert does with an asset (from asset.info, never from an older search).
// There is no "bypass" input on purpose: buying always asks.
Next decide(const nlohmann::json& asset, bool owned, const std::string& myId, std::string& why);

// The question on the Buy card.
std::string buyQuestion(const nlohmann::json& asset);

// Things Fyxa never does without the person saying yes right then, bypass mode or not:
// spending Bolts or money, publishing, trades, messages, friend and group changes, and
// deleting anything from the account. Kept as one hard-coded list so it's easy to check.
bool alwaysAsks(const std::string& action);

} // namespace FyxaLibrary
