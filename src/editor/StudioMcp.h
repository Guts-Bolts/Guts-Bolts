#pragma once
#include <string>
#include <vector>
#include <nlohmann/json.hpp>
#include "../net/Socket.h"
#include "AiTools.h"

class Editor;

// Lets AI apps on this computer (Claude Desktop, Claude Code, Cursor, anything
// that speaks MCP, the Model Context Protocol) use Studio's tools: look at the
// game, build, write scripts, playtest, take screenshots. Off until you switch
// it on in the Assistant tab. Only programs on this computer can connect.
//
// Two ways in:
//  * HTTP: http://127.0.0.1:<port>/mcp (e.g. `claude mcp add --transport http guts-and-bolts http://127.0.0.1:44755/mcp`)
//  * stdio: the app runs `GutsAndBolts --mcp`, which passes messages on to the Studio that's open.
// It speaks MCP 2026-07-28 (no handshake; see McpServerProtocol.h) and the older versions.
class StudioMcp {
public:
    static constexpr int kDefaultPort = 44755;

    bool start(int port, std::string& error);
    void stop();
    bool running() const { return m_http.isOpen(); }
    int  port() const { return m_port; }
    void update(Editor& editor);                     // every frame: answer what's arrived
    int  callsServed() const { return m_calls; }
    const std::string& lastTool() const { return m_lastTool; }

    // `GutsAndBolts --mcp`: pass stdin <-> the running Studio until stdin closes.
    static int runStdioBridge(int port);

    // An app connected through gutsandbolts.net (StudioRelay): the same answers, but only the tools
    // it may use (the read ones, plus the changing ones if canChange), never publishing.
    std::string handleApp(Editor& editor, const std::string& body, bool& anyReply, const std::string& app, bool canChange) {
        return handle(editor, body, anyReply, app.empty() ? std::string("App") : app, canChange);
    }

private:
    // `modern`: the message follows MCP 2026-07-28 (checked already); `status` gets the HTTP status.
    std::string handle(Editor& editor, const std::string& body, bool& anyReply, const std::string& app = "", bool canChange = false,
                       bool modern = false, int* status = nullptr);
    Net::HttpServer m_http;
    // Tool calls still going (AiToolResult::wait): answered when they finish, a frame or a
    // few seconds later. Only plain HTTP calls of one message wait; the rest answer at once.
    struct Waiting {
        int            request = 0;   // the HTTP request to answer
        nlohmann::json id;
        std::string    name;
        AiToolResult   result;
        bool           modern = false;
        double         since = 0.0;
    };
    std::vector<Waiting> m_waiting;
    bool         m_mayWait = false;   // (set while handling one plain HTTP message)
    Waiting*     m_parked = nullptr;  // (the call handle() just parked)
    int          m_port = kDefaultPort;
    int         m_calls = 0;
    std::string m_lastTool;
};
