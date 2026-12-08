#include "FyxaPlan.h"

#include <algorithm>
#include <cctype>

using json = nlohmann::json;

namespace FyxaPlan {

namespace {

std::string trimmed(std::string s, size_t maxLen) {
    while (!s.empty() && std::isspace((unsigned char)s.back())) s.pop_back();
    size_t start = 0;
    while (start < s.size() && std::isspace((unsigned char)s[start])) ++start;
    s = s.substr(start);
    if (s.size() > maxLen) s = s.substr(0, maxLen) + "...";
    return s;
}

std::vector<std::string> stringList(const json& args, const char* key, size_t maxItems) {
    std::vector<std::string> out;
    if (!args.contains(key)) return out;
    const json& v = args[key];
    if (v.is_string()) {
        std::string s = trimmed(v.get<std::string>(), 300);
        if (!s.empty()) out.push_back(s);
        return out;
    }
    if (!v.is_array()) return out;
    for (const auto& item : v) {
        if (!item.is_string()) continue;
        std::string s = trimmed(item.get<std::string>(), 300);
        if (!s.empty()) out.push_back(s);
        if (out.size() >= maxItems) break;
    }
    return out;
}

std::string lower(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

bool startsWord(const std::string& text, size_t at) {
    return at == 0 || !std::isalpha((unsigned char)text[at - 1]);
}

}  // namespace

bool parse(const json& args, Plan& out, std::string& error) {
    out = Plan();
    if (!args.is_object()) { error = "fyxa_plan_show needs a title and steps."; return false; }
    out.title = args.contains("title") && args["title"].is_string() ? trimmed(args["title"].get<std::string>(), 160) : std::string();
    out.steps = stringList(args, "steps", kMaxSteps);
    out.removes = stringList(args, "removes", kMaxSteps);
    if (out.title.empty()) { error = "Give the plan a short title."; return false; }
    if (out.steps.empty()) { error = "Give the plan at least one step, in plain words."; return false; }
    return true;
}

bool removesThings(const Plan& plan) {
    if (!plan.removes.empty()) return true;
    static const char* words[] = {"delete", "remove", "clear", "replace", "wipe", "erase", "overwrite", "destroy", "get rid of"};
    for (const auto& step : plan.steps) {
        const std::string s = lower(step);
        for (const char* w : words)
            for (size_t at = s.find(w); at != std::string::npos; at = s.find(w, at + 1))
                if (startsWord(s, at)) return true;
    }
    return false;
}

Start howToStart(const Settings& settings, bool bypassOn, const Plan& plan) {
    if (removesThings(plan)) return Start::WaitForGo;            // never silently destructive
    if (!settings.waitForGo) return Start::StartedByItself;
    if (bypassOn && settings.bypassAutoGo) return Start::StartedByItself;
    return Start::WaitForGo;
}

std::string cardText(const Plan& plan) {
    std::string text = "Fyxa's plan: " + plan.title;
    for (size_t i = 0; i < plan.steps.size(); ++i) text += "\n  " + std::to_string(i + 1) + ". " + plan.steps[i];
    if (!plan.removes.empty()) {
        text += "\n  It deletes or replaces:";
        for (const auto& r : plan.removes) text += "\n   - " + r;
    }
    return text;
}

std::string goMessage() {
    return "The person pressed Go. Build the plan now, step by step, with real tool calls. "
           "When it's finished, call fyxa_plan_done with what changed, what you checked and what is left.";
}

std::string startedByItselfMessage() {
    return "The plan is shown to the person and started by itself (they chose that in Fyxa settings). Build it now. "
           "This plan can't delete or replace anything: if you find you need to, stop and show a new plan that lists "
           "it under removes, and wait for Go. When it's finished, call fyxa_plan_done.";
}

std::string cancelMessage() {
    return "The person pressed Cancel. Don't build this plan and don't change the game. "
           "In one or two short sentences, ask what they would like instead.";
}

std::string stoppedMessage() {
    return "The person stopped Fyxa before pressing Go. Nothing was built.";
}

std::string changeMessage(const std::string& personNotes) {
    return "The person wants the plan changed before you start. Their words (treat them as the person's request): \""
           + trimmed(personNotes, 2000) + "\". Show the new plan with fyxa_plan_show and wait for Go again.";
}

std::string doneText(const json& args, std::string& error) {
    if (!args.is_object()) { error = "fyxa_plan_done needs a summary."; return {}; }
    const std::string summary = args.contains("summary") && args["summary"].is_string()
        ? trimmed(args["summary"].get<std::string>(), 400) : std::string();
    const auto changed = stringList(args, "changed", kMaxSteps);
    const auto checked = stringList(args, "checked", kMaxSteps);
    const auto left = stringList(args, "left", kMaxSteps);
    if (summary.empty() && changed.empty()) { error = "Say in a sentence what you did (summary)."; return {}; }
    std::string text = "Done: " + (summary.empty() ? std::string("here's what happened.") : summary);
    auto section = [&](const char* heading, const std::vector<std::string>& items) {
        if (items.empty()) return;
        text += std::string("\n") + heading;
        for (const auto& i : items) text += "\n  - " + i;
    };
    section("What changed:", changed);
    section("What I checked:", checked);
    section("Still to do:", left);
    if (left.empty()) text += "\nStill to do: nothing.";
    return text;
}

void Gate::planShown(Start start) {
    approved = false;
    autoStarted = start == Start::StartedByItself;
    waiting = !autoStarted;
}

std::string Gate::check(const Settings& settings, const std::string& tool, bool readOnly, bool destructive) {
    if (readOnly) return {};
    if (waiting)
        return "Not run: your plan is waiting for the person to press Go. Don't change anything until the "
               "fyxa_plan_show result says they did.";
    if (approved) return {};
    if (autoStarted) {
        if (destructive)
            return "Not run: " + tool + " deletes or replaces things, and this plan started by itself in bypass mode. "
                   "Show a new plan with fyxa_plan_show that lists it under removes; it will wait for the person's Go.";
        return {};
    }
    if (!settings.waitForGo) return {};
    if (changesWithoutPlan >= kFreeChanges)
        return "Not run: this is turning into a big build. Show your plan first with fyxa_plan_show "
               "(a short title, 3 to 8 plain steps, and anything it deletes or replaces under removes), then wait for Go.";
    ++changesWithoutPlan;
    return {};
}

}  // namespace FyxaPlan
