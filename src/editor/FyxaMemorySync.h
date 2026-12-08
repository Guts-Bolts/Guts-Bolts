#pragma once

#include <string>
#include <nlohmann/json.hpp>

// Fyxa's project memory follows your Guts&Bolts account (the server's ai.memory.* ops),
// so notes saved on one computer show up on your others. The local file
// (FyxaMemoryStore) stays the copy Fyxa reads, so Fyxa works offline too; this works out
// what to send and what to take back. No AI and nothing secret: only notes the user
// asked Fyxa to remember.
//
// A local note that came from (or went to) the account keeps "remote_id" and "owner"
// (the account's user id), so notes are never mixed up between two accounts on one computer.
namespace FyxaMemorySync {

inline constexpr const char* kTag = "fyxa-studio";   // marks Studio's notes among the account's memories

// The ai.memory.create arguments for one local note.
nlohmann::json toRemote(const nlohmann::json& local);
// The local note for one of the account's memories ({} when it isn't a Fyxa Studio note).
nlohmann::json fromRemote(const nlohmann::json& remote, long long owner);

// What to do, given every local note and EVERY Fyxa memory in the account (all pages):
//  upload: local notes not in the account yet (and not someone else's),
//  add:    account notes this computer doesn't have (as local notes),
//  drop:   local note ids whose account copy was deleted somewhere else,
//  remove: account memory ids deleted here while offline (from pendingDeletes).
struct Plan { nlohmann::json upload, add, drop, remove; };
Plan plan(const nlohmann::json& localEntries, const nlohmann::json& remoteMemories,
          const nlohmann::json& pendingDeletes, long long owner);

// After ai.memory.create answers for one uploaded note: link the local note to the
// account copy. If the note was deleted here while it was uploading, the account copy is
// queued for deletion instead, so it doesn't come back on the next sync.
void linkUploaded(nlohmann::json& entries, nlohmann::json& pendingDeletes, const std::string& localId,
                  const std::string& remoteId, long long owner);

} // namespace FyxaMemorySync
