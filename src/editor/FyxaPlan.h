#pragma once

#include <string>
#include <vector>
#include <nlohmann/json.hpp>

// Fyxa shows its plan and waits for "Go" before a big build.
//
//  - Fyxa calls fyxa_plan_show with a title, a few plain steps and anything the plan deletes or
//    replaces. The Studio Assistant shows that as a plan card with Go / Cancel buttons (or the
//    person types what to change) and Fyxa waits for the answer.
//  - Gate is the part that makes the wait real: small jobs (a few changes) need no plan, but after
//    kFreeChanges changing tool calls without a plan, or while a plan is waiting, Studio refuses
//    the next changing call and tells Fyxa to show its plan first.
//  - At the end Fyxa calls fyxa_plan_done with what changed, what it checked and what is left,
//    which the Assistant shows as a short "done" card.
//
// Bypass permissions mode (Editor::fyxaBypass) only skips the Allow windows. It does NOT skip the
// plan card: the card still shows and still waits for Go, unless the person also turned on
// "Start plans by itself in bypass mode". Even then:
//  - the card is still shown in the chat (with a Stop button), never hidden;
//  - a plan that deletes or replaces things always waits for Go;
//  - a plan that started by itself can't delete anything (Gate refuses destructive calls).
// Nothing here talks to a model or draws anything, so it can be tested on its own.
namespace FyxaPlan {

// How many changing tool calls one request may make before it needs a plan.
constexpr int kFreeChanges = 3;
constexpr size_t kMaxSteps = 12;

struct Plan {
    std::string title;
    std::vector<std::string> steps;
    std::vector<std::string> removes;   // things the plan deletes or replaces
};

struct Settings {
    bool waitForGo = true;      // "Show my plan and wait for Go before big builds" (on by default)
    bool bypassAutoGo = false;  // "In bypass mode, start plans by itself" (off by default)
};

// fyxa_plan_show's arguments -> a Plan. False (with a plain-words reason) if they're unusable.
bool parse(const nlohmann::json& args, Plan& out, std::string& error);

// Does the plan delete or replace things? (Its removes list, or steps that say delete/remove/...)
bool removesThings(const Plan& plan);

enum class Start { WaitForGo, StartedByItself };
// Should this plan wait for the person's Go, or start by itself?
Start howToStart(const Settings& settings, bool bypassOn, const Plan& plan);

// The plan as text for the chat history ("Fyxa's plan: ...", numbered steps).
std::string cardText(const Plan& plan);

// What Fyxa is told after each answer.
std::string goMessage();
std::string startedByItselfMessage();
std::string cancelMessage();
std::string stoppedMessage();
std::string changeMessage(const std::string& personNotes);

// fyxa_plan_done's arguments -> the "done" card text ("" + error if unusable).
std::string doneText(const nlohmann::json& args, std::string& error);

// One request's plan state: decides whether a tool call may run.
struct Gate {
    bool waiting = false;       // a plan card is up and waiting for Go
    bool approved = false;      // the person pressed Go
    bool autoStarted = false;   // started by itself (bypass mode + "start by itself" setting)
    int changesWithoutPlan = 0;

    void reset() { *this = Gate(); }
    void planShown(Start start);
    void go() { waiting = false; approved = true; autoStarted = false; }
    void cancel() { waiting = false; approved = false; autoStarted = false; changesWithoutPlan = kFreeChanges; }

    // "" if the call may run, or the refusal Fyxa gets back. readOnly = the tool only looks;
    // destructive = it deletes or replaces things.
    std::string check(const Settings& settings, const std::string& tool, bool readOnly, bool destructive);
};

}
