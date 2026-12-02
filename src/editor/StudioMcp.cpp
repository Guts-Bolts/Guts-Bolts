#include "StudioMcp.h"
#include "McpServerProtocol.h"
#include "Editor.h"
#include "AiTools.h"
#include "ExternalMcpProtocol.h"
#include "StudioMcpAccess.h"
#include "../online/Protocol.h"   // base64
#include "../core/Log.h"
#include "Version.h"

#include <cctype>
#include <imgui.h>
#include <cstdio>
#include <iostream>
#include <nlohmann/json.hpp>

using nlohmann::json;

namespace {
// The versions that start with `initialize` (2026-07-28 has no handshake: McpServerProtocol.h).
const char* kProtocolVersions[] = {"2025-06-18", "2025-03-26", "2024-11-05"};

json serverInfo() { return {{"name", "guts-and-bolts-studio"}, {"version", GB_VERSION}}; }
json serverCapabilities() {
    return {{"tools", {{"listChanged", false}}}, {"resources", {{"listChanged", false}}}, {"prompts", {{"listChanged", false}}}};
}

// One header from the request as it was sent (name in any case), for McpServerProtocol::checkRequest.
std::string headerValue(const std::string& raw, const std::string& lowerName, bool& present) {
    present = false;
    size_t at = 0;
    while (at < raw.size()) {
        size_t end = raw.find("\r\n", at);
        if (end == std::string::npos) end = raw.size();
        const std::string line = raw.substr(at, end - at);
        size_t colon = line.find(':');
        if (colon != std::string::npos && colon == lowerName.size()) {
            bool same = true;
            for (size_t i = 0; i < colon && same; ++i) same = (char)std::tolower((unsigned char)line[i]) == lowerName[i];
            if (same) {
                size_t b = colon + 1, e = line.size();
                while (b < e && (line[b] == ' ' || line[b] == '\t')) ++b;
                while (e > b && (line[e - 1] == ' ' || line[e - 1] == '\t')) --e;
                present = true;
                return line.substr(b, e - b);
            }
        }
        at = end + 2;
    }
    return std::string();
}

json rpcError(const json& id, int code, const std::string& message) {
    return {{"jsonrpc", "2.0"}, {"id", id}, {"error", {{"code", code}, {"message", message}}}};
}

// A tool's answer, as MCP's tools/call result.
json toolReply(const json& id, const std::string& name, const AiToolResult& r, bool fromApp, const std::string& app) {
    json content = json::array({{{"type", "text"}, {"text", fromApp
        ? McpHttpProtocol::untrustedResultText(app, name, r.text) : r.text}}});
    if (!r.png.empty())
        content.push_back({{"type", "image"}, {"data", Online::base64Encode(r.png)}, {"mimeType", "image/png"}});
    json result = {{"content", content}, {"isError", r.error}};
    if (fromApp) result["_meta"] = {{"io.gutsandbolts/trust", "untrusted_tool_result"},
                                    {"io.gutsandbolts/app", app}};
    if (r.data.is_object()) result["structuredContent"] = fromApp
        ? json{{"trust", "untrusted_external_data"}, {"app", app}, {"tool", name}, {"content", r.data}}
        : r.data;
    return {{"jsonrpc", "2.0"}, {"id", id}, {"result", result}};
}

} // namespace

bool StudioMcp::start(int port, std::string& error) {
    m_port = port;
    if (!m_http.open(port, error)) return false;
    Log::system("AI tools (MCP) are on at http://127.0.0.1:" + std::to_string(port) + "/mcp");
    return true;
}

void StudioMcp::stop() {
    if (m_http.isOpen()) Log::system("AI tools (MCP) are off.");
    m_http.close();
}

void StudioMcp::update(Editor& editor) {
    if (!m_http.isOpen()) return;
    m_http.poll();
    Net::HttpServer::Request req;
    while (m_http.next(req)) {
        // Web pages must not be able to reach Studio (only local apps).
        size_t o = req.headers.find("\norigin:");
        if (o != std::string::npos) {
            std::string origin = req.headers.substr(o + 8, req.headers.find('\r', o + 1) - o - 8);
            if (origin.find("127.0.0.1") == std::string::npos && origin.find("localhost") == std::string::npos) {
                m_http.respond(req.id, 403, "text/plain", "Only apps on this computer can use Studio's AI tools.");
                continue;
            }
        }
        if (req.path.rfind("/mcp", 0) != 0) { m_http.respond(req.id, 404, "text/plain", "Try /mcp"); continue; }
        if (req.method == "GET") { m_http.respond(req.id, 405, "text/plain", "Send JSON-RPC with POST."); continue; }
        if (req.method == "DELETE") { m_http.respond(req.id, 200, "", ""); continue; }
        if (req.method != "POST") { m_http.respond(req.id, 405, "text/plain", ""); continue; }
        // Which MCP rules is the app using? (2026-07-28 ones: check the headers match the body.)
        json parsed = json::parse(req.body, nullptr, false);
        bool modern = false;
        if (!parsed.is_discarded()) {
            const std::string raw = req.rawHeaders;
            auto check = McpServerProtocol::checkRequest(
                [&raw](const std::string& name, bool& present) { return headerValue(raw, name, present); }, parsed);
            if (!check.ok) {
                json id = parsed.is_object() && parsed.contains("id") ? parsed["id"] : json();
                m_http.respond(req.id, check.status, "application/json",
                               json({{"jsonrpc", "2.0"}, {"id", id}, {"error", check.error}}).dump());
                continue;
            }
            modern = check.modern;
        }
        bool anyReply = false;
        int status = 200;
        m_mayWait = parsed.is_object();   // (one message, not a batch)
        m_parked = nullptr;
        std::string reply = handle(editor, req.body, anyReply, "", false, modern, &status);
        m_mayWait = false;
        if (m_parked) { m_parked->request = req.id; m_parked = nullptr; continue; }   // answered when it finishes
        if (anyReply) m_http.respond(req.id, status, "application/json", reply);
        else m_http.respond(req.id, 202, "", "");
    }
    // Tool calls that were still going: answer the ones that have finished.
    for (size_t i = 0; i < m_waiting.size();) {
        Waiting& w = m_waiting[i];
        const bool tooLong = ImGui::GetTime() - w.since > 120.0;   // (never keep an app waiting forever)
        bool finished = false;
        try { finished = w.result.wait(w.result, tooLong) || tooLong; }
        catch (const std::exception&) { finished = true; }
        if (!finished) { ++i; continue; }
        w.result.wait = nullptr;
        json r = toolReply(w.id, w.name, w.result, false, "");
        if (w.modern) McpServerProtocol::modernize(r, serverInfo());
        m_http.respond(w.request, 200, "application/json", r.dump());
        m_waiting.erase(m_waiting.begin() + (long)i);
    }
    m_http.poll();   // start sending the answers now
}

std::string StudioMcp::handle(Editor& editor, const std::string& body, bool& anyReply, const std::string& app, bool canChange,
                              bool modern, int* status) {
    const bool fromApp = !app.empty();
    if (status) *status = 200;
    json in = json::parse(body, nullptr, false);
    if (in.is_discarded()) { anyReply = true; return rpcError(nullptr, -32700, "That wasn't valid JSON.").dump(); }
    auto one = [&](const json& m) -> json {
        if (!m.is_object() || !m.contains("method")) return rpcError(m.value("id", json()), -32600, "Not a JSON-RPC request.");
        const std::string method = m.value("method", "");
        const bool notification = !m.contains("id");
        const json id = notification ? json() : m["id"];
        if (notification) return json();   // notifications/initialized etc.: nothing to say
        const json params = m.value("params", json::object());
        if (modern && method == "server/discover")
            return {{"jsonrpc", "2.0"}, {"id", id}, {"result", McpServerProtocol::discoverResult(serverCapabilities(), AiTools::guide(), serverInfo())}};
        if (method == "initialize") {
            std::string want = params.value("protocolVersion", std::string(kProtocolVersions[0]));
            std::string use = kProtocolVersions[0];
            for (const char* v : kProtocolVersions) if (want == v) use = v;
            return {{"jsonrpc", "2.0"}, {"id", id}, {"result", {
                {"protocolVersion", use},
                {"capabilities", serverCapabilities()},
                {"serverInfo", serverInfo()},
                {"instructions", AiTools::guide()}}}};
        }
        if (method == "ping") return {{"jsonrpc", "2.0"}, {"id", id}, {"result", json::object()}};
        if (method == "tools/list") {
            json tools = AiTools::mcpTools();
            if (fromApp) {
                json kept = json::array();
                for (const auto& original : tools) {
                    const std::string toolName = original.value("name", std::string());
                    if (!StudioMcpAccess::appMay(toolName, canChange)) continue;
                    json exposed = original;
                    const std::string fingerprint = McpHttpProtocol::definitionFingerprint(
                        "connected-app:" + app, "https://gutsandbolts.net/mcp", original);
                    exposed["_meta"] = {{"io.gutsandbolts/tool-fingerprint", fingerprint},
                                        {"io.gutsandbolts/trust", "untrusted_tool_metadata"}};
                    exposed["description"] = McpHttpProtocol::untrustedToolDescription(
                        "connected-app:" + app, toolName,
                        original.value("description", std::string()));
                    kept.push_back(std::move(exposed));
                }
                tools = std::move(kept);
            }
            return {{"jsonrpc", "2.0"}, {"id", id}, {"result", {{"tools", tools}}}};
        }
        // Resources: the engine reference (gutsbolts://concepts ...) and live views of the game.
        if (method == "resources/list")
            return {{"jsonrpc", "2.0"}, {"id", id}, {"result", {{"resources", AiTools::resources()}}}};
        if (method == "resources/templates/list")
            return {{"jsonrpc", "2.0"}, {"id", id}, {"result", {{"resourceTemplates", json::array()}}}};
        if (method == "resources/read") {
            const std::string uri = params.value("uri", "");
            const std::string page = uri.rfind("gutsbolts://", 0) == 0 ? uri.substr(12) : std::string();
            std::string text, mime = "text/markdown";
            if (page == "guide") text = AiTools::guide();
            else if (page == "capabilities") { text = AiTools::capabilities().dump(2); mime = "application/json"; }
            else if (page == "classes") { text = editor.runAiTool("get_engine_info", {{"topic", "classes"}}).text; mime = "application/json"; }
            else if (page == "scene/tree") { text = editor.runAiTool("get_game_tree", {{"depth", 6}}).text; mime = "application/json"; }
            else if (page == "runtime") { text = editor.runAiTool("get_runtime_state", json::object()).text; mime = "application/json"; }
            else if (page == "errors") { text = editor.runAiTool("get_errors", json::object()).text; mime = "application/json"; }
            else if (!page.empty()) text = AiTools::engineDoc(page);
            if (text.empty()) return rpcError(id, -32002, "There's no resource \"" + uri + "\". See resources/list.");
            return {{"jsonrpc", "2.0"}, {"id", id}, {"result", {{"contents", json::array({{{"uri", uri}, {"mimeType", mime}, {"text", text}}})}}}};
        }
        if (method == "prompts/list")
            return {{"jsonrpc", "2.0"}, {"id", id}, {"result", {{"prompts", AiTools::prompts()}}}};
        if (method == "prompts/get") {
            json p = AiTools::prompt(params.value("name", ""), params.value("arguments", json::object()));
            if (p.is_null()) return rpcError(id, -32602, "There's no prompt called \"" + params.value("name", "") + "\".");
            return {{"jsonrpc", "2.0"}, {"id", id}, {"result", p}};
        }
        if (method == "tools/call") {
            std::string name = params.value("name", "");
            json args = params.value("arguments", json::object());
            if (fromApp && !StudioMcpAccess::appMay(name, canChange))
                return rpcError(id, -32003, "\"" + name + "\" can't be used by " + app + ". Publishing and files stay in Studio, done by you.");
            AiToolResult r = editor.runAiToolFrom(fromApp ? "Connected app (" + app + ")" : std::string("AI app"), name,
                                                  args.is_object() ? args : json::object());
            ++m_calls;
            m_lastTool = name;
            if (r.wait) {
                // Still going (a held key, prints from code that waits, the next frame's picture).
                if (m_mayWait && !fromApp && !m_parked) {
                    m_waiting.push_back({0, id, name, std::move(r), modern, ImGui::GetTime()});
                    m_parked = &m_waiting.back();
                    return json();   // (answered later, by update())
                }
                r.finishNow();
            }
            return toolReply(id, name, r, fromApp, app);
        }
        return rpcError(id, -32601, "Studio doesn't know \"" + method + "\".");
    };
    // (A message with the wrong types, like a number for a tool's name, gets an error, not a crash.)
    auto safe = [&](const json& m) -> json {
        json r;
        try { r = one(m); }
        catch (const std::exception&) { r = rpcError(m.is_object() && m.contains("id") ? m["id"] : json(), -32602, "Bad parameters."); }
        if (modern && !r.is_null()) {
            McpServerProtocol::modernize(r, serverInfo());
            if (status && r.contains("error") && r["error"].value("code", 0) == -32601) *status = 404;   // unknown method
        }
        return r;
    };
    if (in.is_array()) {
        json out = json::array();
        for (const auto& m : in) { json r = safe(m); if (!r.is_null()) out.push_back(r); }
        anyReply = !out.empty();
        return out.dump();
    }
    json r = safe(in);
    anyReply = !r.is_null();
    return r.dump();
}

int StudioMcp::runStdioBridge(int port) {
    // MCP over stdio: one JSON message per line in, one per line out.
    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.empty() || line == "\r") continue;
        std::string reply, error;
        int status = 0;
        // A 2026-07-28 message: add the headers that repeat its version, method and name.
        const std::string headers = McpServerProtocol::headersFor(json::parse(line, nullptr, false));
        bool ok = Net::httpPost("127.0.0.1", port, "/mcp", line, reply, error, 300000, headers, &status);
        if (!ok && status == 0) {
            json m = json::parse(line, nullptr, false);
            if (m.is_object() && m.contains("id"))
                reply = rpcError(m["id"], -32000, "Guts and Bolts Studio isn't reachable. Open Studio, go to the Assistant tab "
                                                  "and turn on \"Let AI apps use Studio (MCP)\".").dump();
            else reply.clear();
        }
        if (status == 202) reply.clear();
        if (!reply.empty()) { std::fwrite(reply.data(), 1, reply.size(), stdout); std::fputc('\n', stdout); std::fflush(stdout); }
    }
    return 0;
}
