#pragma once
#include <future>
#include <atomic>
#include <memory>
#include <utility>
#include <deque>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>
#include "../FyxaEyes.h"
#include "../FyxaGameMaker.h"
#include "../FyxaPlan.h"
#include "../FyxaProviderCapabilities.h"
#include "../StudioMcp.h"
#include "../StudioRelay.h"

class Editor;

// Fyxa is the Guts & Bolts platform-wide AI agent. This panel is its Studio surface;
// platform capabilities are added through permission-checked providers. It can use
// a cloud provider or local Ollama while Studio edits continue through native AI tools.
class AssistantPanel {
public:
    explicit AssistantPanel(Editor& editor);
    ~AssistantPanel();
    void update();
    void render(bool* open);

private:
    struct Line { enum Kind { You, Assistant, Tool, Note, Error, Card } kind; std::string text; };
    void load();
    void save() const;
    void send(const std::string& text);
    void requestNext();
    void handleReply(int status, const std::string& body, const std::string& error);
    void handleClaudeReply(int status, const std::string& body, const std::string& error);
    void handleOllamaReply(int status, const std::string& body, const std::string& error);
    bool retryPseudoToolOutput(const std::string& response);
    bool askToLookFirst();   // FyxaEyes: "look at your build before you finish"
    bool askGameMakerNext(); // FyxaGameMaker: "play it / read errors / check it before you finish"
    void finishRequest();    // the request ended: game-maker summary, learning signal
    int maxRounds() const;   // steps per request (more in game-maker mode)
    std::string systemGuide() const;
    // FyxaPlan: the plan card. runPlanTool handles fyxa_plan_show / fyxa_plan_done (false for other
    // tools); pause = the batch must wait for the person's Go. planRefusal is "" if a tool may run.
    bool runPlanTool(const std::string& name, const nlohmann::json& args, std::string& text, bool& error, bool& pause);
    std::string planRefusal(const std::string& name, bool external, bool planInBatch);
    enum class PlanAnswer { Go, Cancel, Change, Stopped };
    void answerPlan(PlanAnswer answer, const std::string& notes = std::string());
    void offerGuide(const std::string& request);   // hand over the how-to guide that fits
    void refreshMcpServers();
    void authorizeMcpServer(const std::string& name);
    nlohmann::json externalMcpTools() const;
    std::string externalMcpFingerprint(const std::string& qualifiedName) const;
    nlohmann::json discoverFyxaTools(const std::string& query);
    void probeOllamaCapabilities();
    struct ExternalCall { bool claude = false; std::string name, id, definitionFingerprint, idempotencyKey; nlohmann::json args; };
    struct ExternalCompletion { ExternalCall call; std::string text, error, refreshedServerName, refreshedAccessToken, refreshedRefreshToken; };
    void startNextExternalCall();
    void finishExternalCalls();
    // Library tools (FyxaLibrary.h): they wait on the server, so like MCP calls their results
    // are held until they answer. Anything that costs Bolts waits for Buy, even in bypass mode.
    struct LibraryCall { bool claude = false; std::string name, id; nlohmann::json args; };
    struct BuyAsk { bool active = false; LibraryCall call; nlohmann::json asset; std::string question; };
    std::deque<LibraryCall> m_libraryQueue;
    bool        m_libraryBusy = false;
    BuyAsk      m_buyAsk;
    void startNextLibraryCall();
    void finishLibraryCall(const LibraryCall& call, bool error, const std::string& text);
    void insertFromLibrary(const LibraryCall& call, const nlohmann::json& asset);
    void answerBuy(bool yes);
    bool waitingOnTools() const;   // MCP or Library calls still out
    // A Library tool in this batch: queued (true), or answered at once in `text` (false).
    bool queueLibraryCall(bool claude, const std::string& name, const std::string& id, const nlohmann::json& args,
                          bool planInBatch, std::string& text);
    std::string recordToolEvidence();
    void recordLearningSignal();
    void submitLearningFeedback(int rating, const std::string& reason);

    Editor&     m_editor;
    StudioMcp   m_mcp;
    bool        m_mcpWanted = false;
    int         m_mcpPort = StudioMcp::kDefaultPort;
    std::string m_mcpError;
    StudioRelay m_relay;
    bool        m_appsWanted = false;

    std::string m_provider = "ollama";
    nlohmann::json m_cloudUsage;   // "Guts&Bolts cloud": today's steps (refreshCloudUsage)
    void refreshCloudUsage();
    // Fyxa's memory follows your account (FyxaMemorySync): on, signed in -> synced now and then.
    bool        m_memorySync = true;
    bool        m_memorySyncBusy = false;
    bool        m_memorySyncAgain = false;
    double      m_memorySyncAt = -1;   // ImGui time of the last sync (-1: not yet)
    std::string m_memorySyncStatus;
    void syncMemory();
    nlohmann::json m_homeModels = nlohmann::json::array();
    std::string m_homeModelsStatus;
    void refreshHomeModels();
    std::string m_apiKey;
    std::string m_credentialStatus;
    std::string m_model = "claude-sonnet-5-5";
    std::string m_ollamaHost = "127.0.0.1";
    int         m_ollamaPort = 11434;
    std::string m_ollamaModel = "qwen3:8b";
    struct McpServer {
        std::string name, url, token, credentialKey, sessionId, protocolVersion = "2026-07-28";
        std::string oauthClientId, oauthRefreshToken, oauthTokenEndpoint, oauthRevocationEndpoint, oauthResource, oauthIssuer;
        bool enabled = false;
        nlohmann::json tools = nlohmann::json::array();
    };
    struct McpRefreshResult { std::vector<McpServer> servers; std::string status; };
    struct McpOAuthResult { std::string serverName, accessToken, refreshToken, issuer, tokenEndpoint, revocationEndpoint, resource, clientId, error; };
    std::future<McpOAuthResult> m_oauthPending;
    std::future<std::string> m_oauthRevocationPending;
    std::shared_ptr<std::atomic_bool> m_oauthCancel;
    std::string m_oauthServerName;
    std::vector<McpServer> m_externalMcp;
    std::future<McpRefreshResult> m_mcpRefreshPending;
    std::string m_newMcpName, m_newMcpUrl, m_newMcpToken, m_newMcpClientId;
    std::string m_mcpStatus;
    std::string m_input;
    std::string m_activeRequestText;
    size_t m_turnLineStartIndex = 0;
    std::string m_learningSignalId;
    unsigned long long m_learningGeneration = 0;
    bool m_learningFeedbackSubmitted = false;
    bool m_learningFeedbackPending = false;
    bool m_learningFeedbackFailed = false;
    std::vector<std::string> m_discoveredToolNames;
    nlohmann::json m_messages = nlohmann::json::array();
    std::vector<Line> m_lines;
    struct Reply { int status = 0; std::string body, error; };
    struct OllamaCapabilityCheck { std::string host, model, error; int port = 0; FyxaProviderCapabilities::OllamaModel capabilities; };
    std::future<OllamaCapabilityCheck> m_ollamaCapabilitiesPending;
    std::string m_ollamaCapabilityHost, m_ollamaCapabilityModel, m_ollamaCapabilityStatus;
    int m_ollamaCapabilityPort = 0;
    bool m_ollamaCapabilitiesKnown = false, m_ollamaSupportsCompletion = false;
    bool m_ollamaSupportsTools = false, m_ollamaSupportsVision = false;
    std::future<Reply> m_pending;
    std::shared_ptr<std::atomic_bool> m_agentCancel;
    std::future<ExternalCompletion> m_externalPending;
    std::deque<ExternalCall> m_externalQueue;
    nlohmann::json m_deferredClaudeResults = nlohmann::json::array();
    nlohmann::json m_deferredOllamaMessages = nlohmann::json::array();
    bool m_deferredExternalClaude = false;
    bool m_deferredExternalOllama = false;
    bool m_externalApprovalPending = false;
    bool m_externalApprovalGranted = false;
    int         m_pseudoToolRetries = 0;
    FyxaEyes::LookCheck m_look;   // did Fyxa look at what it built this request?
    bool m_gameMaker = false;     // game-maker mode (FyxaGameMaker.h), saved in assistant.json
    FyxaGameMaker::GameLoop m_gameLoop;   // did Fyxa play, read errors and check this request's game?
    FyxaPlan::Settings m_planSettings;   // saved in assistant.json
    FyxaPlan::Gate m_planGate;           // this request's plan state
    FyxaPlan::Plan m_shownPlan;          // the plan on the card
    bool m_planWaiting = false;          // the card is up, waiting for Go / Cancel / changes
    bool m_planShownByItself = false;    // the card's plan started by itself (bypass mode setting)
    bool m_planHeldClaude = false;       // the held results are Claude tool_results (else Ollama messages)
    nlohmann::json m_planHeld = nlohmann::json::array();   // the batch's tool results, held until the answer
    size_t m_planHeldIndex = 0;          // where fyxa_plan_show's own result is in m_planHeld
    std::string m_planNotes;             // "change the plan" box
    std::string m_lastGuide;      // the guide already handed over in this chat (offerGuide)
    int         m_rounds = 0;
    bool        m_stopAsked = false;
    bool        m_scrollDown = false;
    std::string m_activeTaskId;
};
