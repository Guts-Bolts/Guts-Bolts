// Sign up / Log in (on a Guts&Bolts server).
//
// Your account is the key on this device. Signing up gives it a username and
// a user number, and puts a copy of the key on the server, locked with your
// password, so you can log in on another device. The password never leaves
// the device: only a login token made from it does (see Account::passwordKeys).
#include "PlayerApp.h"
#include "SiteUi.h"
#include "../core/Account.h"
#include "../core/FileDialog.h"
#include "../core/RecoveryKey.h"
#include "../game/Profile.h"
#include "../online/OnlineClient.h"
#include "../online/Protocol.h"
#include "../renderer/SceneRenderer.h"
#include "../scene/Scene.h"
#include "LaunchLink.h"
#include "../core/Paths.h"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>
#include <algorithm>
#include <cstdio>
#include <cctype>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>

using namespace Site;
using json = nlohmann::json;

bool PlayerApp::needsLogin() const {
    if (m_page == Page::Game) return false;
    if (m_page == Page::Login) return true;
    return Online::online() && Online::me().value("userId", 0LL) == 0 && !Online::isGuest();
}

void PlayerApp::signUp(const std::string& username, const std::string& password) {
    if (std::string problem = Online::usernameProblem(username, Account::iAmStaff()); !problem.empty()) { m_loginMsg = problem; return; }
    if (password.size() < Online::kMinPassword) { m_loginMsg = "Your password needs at least 8 characters."; return; }
    // Lock a copy of this device's key with the password (the server can't open it).
    std::string salt = Account::randomHex(16), lock, auth;
    if (!Account::passwordKeys(password, salt, lock, auth)) { m_loginMsg = "Something went wrong. Try again."; return; }
    std::string blob = Account::backupKey(lock);
    json args = {{"username", username}, {"salt", salt}, {"auth", auth}, {"key", blob}};
    // The recovery key (saved and checked in drawRecoveryKeyWindow) proves itself with a signature bound
    // to this device and this username. Only its public half goes to the server.
    if (!Account::iAmStaff() && m_rkChecked && !m_rkText.empty()) {
        RecoveryKey::Pair p;
        if (RecoveryKey::read(m_rkText, p)) {
            const std::string pub = RecoveryKey::hexOf(p.pub, 32);
            args["recoveryKey"] = pub;
            args["recoveryProof"] = RecoveryKey::sign(p, RecoveryKey::proofMessage("signup", Account::id(), Account::id(), username, pub, "", 0));
            crypto_wipe(p.secret, sizeof p.secret);
        }
    }
    m_busy = true;
    m_loginMsg = "Signing up...";
    Online::request("account.signup", args, [this, username](const json& r) {
        m_busy = false;
        if (!r.value("ok", false)) {
            m_loginMsg = r.value("error", std::string("Couldn't sign up."));
            std::printf("SIGNUP failed: %s\n", m_loginMsg.c_str());
            std::fflush(stdout);
            return;
        }
        m_loginMsg.clear();
        m_loginPass.clear();
        m_loginPass2.clear();
        forgetRecoveryKey();
        long long id = r.contains("me") ? r["me"].value("userId", 0LL) : 0;
        std::printf("SIGNUP ok %s #%lld\n", username.c_str(), id);
        std::fflush(stdout);
        m_notice = "Welcome to Guts&Bolts, " + username + "! You're user #" + std::to_string(id) + ".";
        m_page = Page::Home;
    });
}

void PlayerApp::logIn(const std::string& username, const std::string& password) {
    if (username.empty() || password.empty()) { m_loginMsg = "Type your username and password."; return; }
    m_busy = true;
    m_loginMsg = "Logging in...";
    Online::request("account.salt", {{"username", username}}, [this, username, password](const json& r) {
        if (!r.value("ok", false)) {
            m_busy = false;
            m_loginMsg = r.value("error", std::string("Couldn't log in."));
            std::printf("LOGIN failed: %s\n", m_loginMsg.c_str());
            std::fflush(stdout);
            return;
        }
        std::string lock, auth;
        if (!Account::passwordKeys(password, r.value("salt", std::string()), lock, auth)) {
            m_busy = false;
            m_loginMsg = "Something went wrong. Try again.";
            return;
        }
        json args = {{"username", username}, {"auth", auth}};
        if (m_loginNeedCode && !m_loginCode.empty()) args["code"] = m_loginCode;
        Online::request("account.login", args, [this, lock](const json& r) {
            m_busy = false;
            if (!r.value("ok", false)) {
                if (r.value("needCode", false)) {   // two-step verification: a code was emailed, or is in the authenticator app
                    m_loginNeedCode = true;
                    m_loginAppCode = r.value("app", false);
                }
                m_loginMsg = r.value("error", std::string("Couldn't log in."));
                std::printf("LOGIN failed: %s\n", m_loginMsg.c_str());
                std::fflush(stdout);
                return;
            }
            // Unlock the key copy: from now on this device IS that account.
            // (After a password reset on the website, the account's key is a newer one: keyAccount.)
            const std::string keyAccount = r.value("keyAccount", r.value("account", std::string()));
            if (!Account::restoreKey(lock, r.value("key", std::string())) || Account::id() != keyAccount) {
                m_loginMsg = "Couldn't unlock your account on this device.";
                return;
            }
            Profile& p = Profile::get();
            p.name = r.value("username", std::string("Player"));
            p.grants.clear();   // badges belong to the account: the server sends them back
            p.save();
            m_loginMsg.clear();
            m_loginPass.clear();
            m_loginCode.clear();
            m_loginNeedCode = false;
            std::printf("LOGIN ok %s account %s\n", r.value("username", std::string()).c_str(), Account::shortId().c_str());
            std::fflush(stdout);
            m_friends = json::object();
            m_loaded.clear();
            Online::setServerAddress(Online::serverAddress());   // say hello again as the real account
            m_page = Page::Home;
        });
    });
}

void PlayerApp::logOut() {
    // Only offered once the account has a password, so it can always come back.
    Account::newKey();
    Profile& p = Profile::get();
    p.name = "Player";
    p.grants.clear();
    p.save();
    m_friends = json::object();
    m_loaded.clear();
    m_loginTab = 1;
    Online::setServerAddress(Online::serverAddress());
    m_page = Page::Home;
}

// The Terms of Service, in short (the whole thing is on the website's Terms page).
static void drawTermsWindow(bool& open) {
    if (!open) return;
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(std::min(560.0f, vp->WorkSize.x - 20), std::min(520.0f, vp->WorkSize.y - 20)), ImGuiCond_Appearing);
    Classic::pushLight();
    if (ImGui::Begin("Guts&Bolts Terms of Service", &open, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::PushTextWrapPos(0);
        auto head = [](const char* t) { ImGui::Spacing(); ImGui::TextColored(Classic::kTitle, "%s", t); };
        head("What Guts&Bolts is");
        ImGui::TextUnformatted("A free, independent game engine and platform made for fun. Nobody profits from it: there are no "
                               "paid subscriptions, and Bolts can't be bought with or turned into real money. It is NOT "
                               "affiliated with, endorsed by, or connected to Roblox Corporation, and doesn't support or speak "
                               "for them. It exists because its creator got fed up with Roblox's updates and built their own.");
        head("Adults only (18+)");
        ImGui::TextUnformatted("This is the R-rated, non-kid version of the genre: strong language, crude humour, cartoon "
                               "violence and gore, mature themes, and swearing that isn't filtered. You must be 18 or older, "
                               "and accounts found to belong to anyone younger are closed.");
        head("Your account");
        ImGui::TextUnformatted("Keep your password and authenticator to yourself; you're responsible for your account. "
                               "Don't make new accounts to dodge a ban, and don't sell or share accounts.");
        head("Bolts and items");
        ImGui::TextUnformatted("Bolts have no real-money value: they can't be bought with, sold for or cashed out as real money. "
                               "Bolts and items are a permission to use them inside Guts&Bolts, not your property, and "
                               "everything you spend them on is final and non-refundable. Accepted trades are final too. "
                               "Buying or selling Bolts, items or accounts for real money isn't allowed.");
        head("Rules");
        ImGui::TextUnformatted("Mature content is allowed; being a menace isn't. No sexual content involving minors or anything "
                               "illegal, no threats, stalking, doxxing or serious harassment, no cheating or attacking the "
                               "servers, no scams, no uploading things you don't have the right to share, and no pretending "
                               "to be staff or someone else. Staff can warn, ban and remove content; a banned account can appeal "
                               "once per ban.");
        head("What you make");
        ImGui::TextUnformatted("Stays yours. Uploading lets Guts&Bolts store and show it (and others use it, if you make it public).");
        ImGui::TextUnformatted("Unless you turn it off in Settings on the website, limited Fyxa quality metadata is collected: "
                               "the provider and model, a broad topic, and which Studio tools succeeded or failed. You can rate "
                               "responses too. Prompts, answers, tool arguments and results, screenshots and project files are not "
                               "sent through this feature. This does not train model weights. Eligible public uploads may be "
                               "considered for future training after rights review. Private things, messages and chat are excluded.");
        head("Chat, safety and moderation");
        ImGui::TextUnformatted("Automated safety screening may review public creator submissions, profile text, game updates, "
                               "comments, forums, group posts, translated in-game chat, party chat, private messages and supported "
                               "image or audio uploads. Limited excerpts and review records may be shown to authorized moderators. "
                               "Text and supported images are processed by Cloudflare Workers AI; supported audio is transcribed by Deepgram Nova-3 "
                               "through Workers AI. AI flags are signals, not verdicts; staff make moderation decisions. See the "
                               "full website Terms for details.");
        head("No guarantees");
        ImGui::TextUnformatted("Provided \"as is\", with no warranty. Things may break, change, lose data or shut down; as far "
                               "as the law allows, the makers aren't liable for any loss.");
        head("Privacy, in short");
        ImGui::TextUnformatted("We keep what's needed to run your account and never sell anything to anyone. Moderation screening "
                               "may process submitted text and supported media as explained above.");
        ImGui::Spacing();
        ImGui::TextDisabled("The full version is on the website (Terms, at the bottom of every page).");
        ImGui::PopTextWrapPos();
        ImGui::Spacing();
        if (Classic::button("Close", Classic::kBlue, ImVec2(120, 30))) open = false;
    }
    ImGui::End();
    Classic::popLight();
}

void PlayerApp::forgetRecoveryKey() {
    if (!m_rkText.empty()) crypto_wipe(m_rkText.data(), m_rkText.size());
    m_rkText.clear();
    m_rkFor.clear();
    for (std::string& t : m_rkTyped) t.clear();
    m_rkStep = 0;
    m_rkChecked = m_rkAgree = false;
}

// Sign up, step 2: the recovery key (website/app/app.js saveRecoveryKeyFlow does the same).
// First it's shown once (save it as a file, copy it, or write it down); then it's hidden and three of
// its groups must be typed back (or the saved file opened), so "I saved it" is checked, not just ticked.
void PlayerApp::drawRecoveryKeyWindow() {
    if (m_rkStep == 0) return;
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(std::min(560.0f, vp->WorkSize.x - 20), 0), ImGuiCond_Appearing);
    Classic::pushLight();
    bool open = true;
    const char* title = m_rkStep == 1 ? "Save your recovery key###rk" : "Check you saved it###rk";
    if (ImGui::Begin(title, &open, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::PushTextWrapPos(std::min(540.0f, vp->WorkSize.x - 40));
        if (m_rkStep == 1) {
            ImGui::TextWrapped("If you ever lose your password, this key gets you back into %s, even with no email.", m_rkFor.c_str());
            ImGui::Spacing();
            ImGui::SetWindowFontScale(1.5f);
            ImGui::TextUnformatted(m_rkText.c_str());
            ImGui::SetWindowFontScale(1.0f);
            ImGui::Spacing();
            if (FileDialog::available() && Classic::button("Save as a file...", Classic::kBlue, ImVec2(170, 30))) {
                std::string name = m_rkFor;
                for (char& c : name) if (!std::isalnum((unsigned char)c) && c != '_' && c != '-') c = '_';
                const char* home = std::getenv("USERPROFILE") ? std::getenv("USERPROFILE") : std::getenv("HOME");
                const std::string path = FileDialog::saveAny("Save your recovery key",
                    (std::filesystem::path(home ? home : ".") / ("GutsAndBolts-recovery-key-" + name + ".txt")).string(), "Text file", "*.txt");
                if (!path.empty()) {
                    char date[16];
                    std::time_t t = std::time(nullptr);
                    std::strftime(date, sizeof date, "%Y-%m-%d", std::gmtime(&t));
                    std::ofstream f(path, std::ios::binary);
                    f << RecoveryKey::fileText(m_rkFor, m_rkText, date);
                    m_rkMsg = f ? "Saved. Keep that file somewhere safe (not next to your password)." : "Couldn't save the file there.";
                }
            }
            if (FileDialog::available()) ImGui::SameLine();
            if (ImGui::Button("Copy", ImVec2(90, 30))) {
                ImGui::SetClipboardText(m_rkText.c_str());
                m_rkMsg = "Copied. Paste it somewhere safe, then copy something else so it's not left on the clipboard.";
            }
            ImGui::Spacing();
            ImGui::BulletText("Write it on paper, or keep the file somewhere safe.");
            ImGui::BulletText("Anyone who has it can take over your account. Never share it, not even with staff.");
            ImGui::BulletText("Staff can't see it and can't get it back for you.");
            ImGui::Spacing();
            ImGui::Checkbox("I understand: if I lose this key and my password, nobody can get my account back.", &m_rkAgree);
            ImGui::BeginDisabled(!m_rkAgree);
            if (Classic::button("I saved it", Classic::kPlay, ImVec2(160, 34))) {
                // Ask for three different groups (never the last one: that's just a typo check).
                std::string r = Account::randomHex(16);
                int n = 0;
                for (size_t i = 0; i + 1 < r.size() && n < 3; i += 2) {
                    int g = 1 + std::stoi(r.substr(i, 2), nullptr, 16) % (RecoveryKey::kGroups - 1);
                    if (std::find(m_rkAsk, m_rkAsk + n, g) == m_rkAsk + n) m_rkAsk[n++] = g;
                }
                for (int g = 1; n < 3; ++g) if (std::find(m_rkAsk, m_rkAsk + n, g) == m_rkAsk + n) m_rkAsk[n++] = g;
                std::sort(m_rkAsk, m_rkAsk + 3);
                for (std::string& t : m_rkTyped) t.clear();
                m_rkMsg.clear();
                m_rkStep = 2;
            }
            ImGui::EndDisabled();
        } else {
            ImGui::TextWrapped("Type groups %d, %d and %d of your recovery key (each group is the 4 letters and numbers between the dashes).",
                               m_rkAsk[0], m_rkAsk[1], m_rkAsk[2]);
            ImGui::Spacing();
            for (int i = 0; i < 3; ++i) {
                if (i) ImGui::SameLine();
                ImGui::BeginGroup();
                ImGui::Text("Group %d", m_rkAsk[i]);
                ImGui::SetNextItemWidth(90);
                ImGui::InputText(("##rkg" + std::to_string(i)).c_str(), &m_rkTyped[i], ImGuiInputTextFlags_CharsUppercase | ImGuiInputTextFlags_CharsNoBlank);
                ImGui::EndGroup();
            }
            ImGui::Spacing();
            const std::string clean = RecoveryKey::clean(m_rkText);
            auto passed = [&]() {
                m_rkChecked = true;
                m_rkStep = 0;
                m_rkMsg.clear();
                signUp(m_loginUser, m_loginPass);
            };
            if (Classic::button("Check", Classic::kPlay, ImVec2(110, 32))) {
                bool ok = clean.size() == size_t(RecoveryKey::kGroups * 4);
                for (int i = 0; i < 3 && ok; ++i) {
                    ok = RecoveryKey::cleanGroup(m_rkTyped[i]) == clean.substr(size_t(m_rkAsk[i] - 1) * 4, 4);
                }
                if (ok) passed();
                else m_rkMsg = "That doesn't match. Check your saved key, or press \"Show the key again\".";
            }
            ImGui::SameLine();
            if (ImGui::Button("Show the key again", ImVec2(170, 32))) { m_rkStep = 1; m_rkMsg.clear(); }
            if (FileDialog::available()) {
                ImGui::SameLine();
                if (ImGui::Button("Open the saved file...", ImVec2(180, 32))) {
                    const std::string path = FileDialog::openAny("Open your recovery key file", "Text file", "*.txt");
                    if (!path.empty()) {
                        std::ifstream f(path, std::ios::binary);
                        std::stringstream ss;
                        ss << f.rdbuf();
                        const std::string text = ss.str();
                        const size_t at = text.find("Recovery key:");
                        const std::string line = at == std::string::npos ? std::string() : text.substr(at + 13, text.find('\n', at) - at - 13);
                        if (RecoveryKey::clean(line) == clean && !clean.empty()) passed();
                        else m_rkMsg = line.empty() ? "That file doesn't have a recovery key in it." : "That file has a different recovery key in it.";
                    }
                }
            }
        }
        if (!m_rkMsg.empty()) { ImGui::Spacing(); ImGui::TextColored(ImVec4(0.75f, 0.2f, 0.1f, 1), "%s", m_rkMsg.c_str()); }
        ImGui::PopTextWrapPos();
    }
    ImGui::End();
    Classic::popLight();
    if (!open) { m_rkStep = 0; m_loginMsg = "You're not signed up yet: saving your recovery key is the last step. Press Sign Up to try again."; }
}

void PlayerApp::drawLogin() {
    drawTermsWindow(m_showTerms);
    drawRecoveryKeyWindow();
    const bool official = Account::iAmStaff();
    const float w = std::min(420.0f, ImGui::GetContentRegionAvail().x);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, (ImGui::GetContentRegionAvail().x - w) * 0.5f));
    ImGui::BeginGroup();
    ImGui::SetWindowFontScale(1.6f);
    ImGui::TextUnformatted(m_loginTab == 0 ? "Sign Up" : "Log In");
    ImGui::SetWindowFontScale(1.0f);
    ImGui::TextDisabled(m_loginTab == 0 ? "Make your Guts&Bolts account. It's free!" : "Welcome back!");
    ImGui::Spacing();

    const char* tabs[] = {"Sign Up", "Log In"};
    for (int i = 0; i < 2; ++i) {
        if (i) ImGui::SameLine();
        bool on = m_loginTab == i;
        if (on ? Classic::button(tabs[i], Classic::kBlue, ImVec2((w - 8) / 2, 30)) : ImGui::Button(tabs[i], ImVec2((w - 8) / 2, 30))) {
            m_loginTab = i;
            m_loginMsg.clear();
        }
    }
    ImGui::Spacing();

    if (!Online::online()) {
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
        ImGui::TextDisabled("%s", Online::configured() ? Online::statusText().c_str()
                                                       : "Connecting to the Guts&Bolts server...");
        ImGui::PopTextWrapPos();
        if (Classic::button("Try again", Classic::kBlue, ImVec2(w, 32))) Online::connect();
    } else {
        ImGui::TextUnformatted("Username");
        ImGui::SetNextItemWidth(w);
        bool changed = ImGui::InputTextWithHint("##user", "3-20 letters or numbers", &m_loginUser,
                                                ImGuiInputTextFlags_CharsNoBlank);
        if (m_loginTab == 0) {
            // Check the name as you type (after a short pause).
            if (changed) { m_nameCheck = json::object(); m_nameCheckAt = ImGui::GetTime() + 0.5; }
            if (!m_loginUser.empty() && m_nameCheckAt > 0 && ImGui::GetTime() > m_nameCheckAt) {
                m_nameCheckAt = 0;
                std::string asked = m_loginUser;
                Online::request("account.check", {{"username", asked}}, [this, asked](const json& r) {
                    if (asked == m_loginUser && r.value("ok", false)) { m_nameCheck = r; m_nameCheck["for"] = asked; }
                });
            }
            if (!m_loginUser.empty() && m_nameCheck.value("for", std::string()) == m_loginUser) {
                if (m_nameCheck.value("available", false))
                    ImGui::TextColored(ImVec4(0.1f, 0.55f, 0.2f, 1), "%s is available!", m_loginUser.c_str());
                else
                    ImGui::TextColored(ImVec4(0.8f, 0.2f, 0.1f, 1), "%s", m_nameCheck.value("problem", std::string()).c_str());
            }
        }
        ImGui::TextUnformatted("Password");
        ImGui::SetNextItemWidth(w);
        bool enter = ImGui::InputTextWithHint("##pass", m_loginTab == 0 ? "at least 8 characters" : "", &m_loginPass,
                                              ImGuiInputTextFlags_Password | ImGuiInputTextFlags_EnterReturnsTrue);
        if (m_loginTab == 1 && m_loginNeedCode) {
            ImGui::TextUnformatted(m_loginAppCode ? "Code from your authenticator app" : "Code from your email");
            ImGui::SetNextItemWidth(w);
            enter = ImGui::InputTextWithHint("##code", "6 digits", &m_loginCode,
                                             ImGuiInputTextFlags_CharsDecimal | ImGuiInputTextFlags_EnterReturnsTrue) || enter;
        }
        if (m_loginTab == 0) {
            ImGui::TextUnformatted("Password again");
            ImGui::SetNextItemWidth(w);
            enter = ImGui::InputTextWithHint("##pass2", "", &m_loginPass2,
                                             ImGuiInputTextFlags_Password | ImGuiInputTextFlags_EnterReturnsTrue) || enter;
        }
        if (m_loginTab == 0) {
            // The heads-up everyone sees before joining (same as the website's).
            ImGui::Spacing();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->ChannelsSplit(2);
            dl->ChannelsSetCurrent(1);   // the words on top...
            const ImVec2 p0 = ImGui::GetCursorScreenPos();
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w - 8);
            ImGui::Dummy(ImVec2(0, 2));
            ImGui::Indent(6);
            ImGui::TextColored(ImVec4(0.35f, 0.25f, 0.0f, 1), "Heads up: Guts&Bolts is for adults (18+).");
            ImGui::TextColored(ImVec4(0.3f, 0.23f, 0.02f, 1),
                               "It's the uncensored, R-rated cousin of the blocky-game genre: games can have strong "
                               "language, crude humour, cartoon gore and violence, and chat may be screened by automated safety systems. It's a free "
                               "hobby project, not Roblox and not connected to Roblox.");
            ImGui::Unindent(6);
            ImGui::Dummy(ImVec2(0, 2));
            ImGui::PopTextWrapPos();
            dl->ChannelsSetCurrent(0);   // ...the yellow box behind them
            const ImVec2 p1(p0.x + w, ImGui::GetCursorScreenPos().y);
            dl->AddRectFilled(p0, p1, IM_COL32(255, 243, 205, 255), 3.0f);
            dl->AddRect(p0, p1, IM_COL32(224, 184, 76, 255), 3.0f);
            dl->ChannelsMerge();
            ImGui::Checkbox("I'm 18 or older and agree to the", &m_signupAgree);
            ImGui::SameLine(0, 4);
            ImGui::PushStyleColor(ImGuiCol_Text, Classic::kLink);
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
            if (ImGui::SmallButton("Terms")) m_showTerms = true;
            ImGui::PopStyleColor(2);
        }
        ImGui::Spacing();
        ImGui::BeginDisabled(m_busy);
        if (Classic::button(m_busy ? "Working...##go" : m_loginTab == 0 ? "Sign Up##go" : "Log In##go", Classic::kPlay, ImVec2(w, 40)) || (enter && !m_busy)) {
            if (m_loginTab == 1) logIn(m_loginUser, m_loginPass);
            else if (m_loginPass != m_loginPass2) m_loginMsg = "The two passwords don't match.";
            else if (!m_signupAgree) m_loginMsg = "Tick the box to say you're 18+ and agree to the Terms.";
            else if (Account::iAmStaff()) signUp(m_loginUser, m_loginPass);   // (the Guts account doesn't use a recovery key)
            else if (std::string problem = Online::usernameProblem(m_loginUser, false); !problem.empty()) m_loginMsg = problem;
            else if (m_loginPass.size() < Online::kMinPassword) m_loginMsg = "Your password needs at least 8 characters.";
            else {
                // Step 2: the recovery key. Made once per username and kept (in memory only) for a retry
                // after an error, so nobody has to save two keys.
                auto lowered = [](std::string s) { for (char& c : s) c = (char)std::tolower((unsigned char)c); return s; };
                if (m_rkText.empty() || lowered(m_rkFor) != lowered(m_loginUser)) {
                    forgetRecoveryKey();
                    std::string hex = Account::randomHex(RecoveryKey::kEntropyBytes);
                    uint8_t entropy[RecoveryKey::kEntropyBytes];
                    for (int i = 0; i < RecoveryKey::kEntropyBytes; ++i) entropy[i] = (uint8_t)std::stoi(hex.substr(i * 2, 2), nullptr, 16);
                    RecoveryKey::Pair p = RecoveryKey::pairFromEntropy(entropy);
                    m_rkText = RecoveryKey::format(entropy, p.pub);
                    crypto_wipe(p.secret, sizeof p.secret);
                    crypto_wipe(entropy, sizeof entropy);
                    crypto_wipe(hex.data(), hex.size());
                    m_rkFor = m_loginUser;
                }
                if (m_rkChecked) signUp(m_loginUser, m_loginPass);
                else { m_rkStep = 1; m_rkAgree = false; m_rkMsg.clear(); }
            }
        }
        ImGui::EndDisabled();
        if (!m_loginMsg.empty()) {
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
            ImGui::TextColored(m_busy ? ImVec4(0.3f, 0.35f, 0.45f, 1) : ImVec4(0.8f, 0.2f, 0.1f, 1), "%s", m_loginMsg.c_str());
            ImGui::PopTextWrapPos();
        }
        ImGui::Spacing();
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
        if (m_loginTab == 0)
            ImGui::TextDisabled("Usernames are never reused. You can change yours later for 1,000 Bolts (on the website's Settings page). "
                                "Your password never leaves this device. Next you'll get a recovery key: it's how you get back in "
                                "if you ever lose your password (on the website: Recover my account).%s",
                                official ? "\n\nThis is the staff computer: sign up as Guts to add a password to user #1." : "");
        else
            ImGui::TextDisabled("Logging in makes this device your account. Whatever it was playing as before "
                                "(if it never signed up) is left behind.");
        ImGui::PopTextWrapPos();
    }
    ImGui::Spacing();
    // No account? Play as a guest (games only: no chat, friends or Bolts).
    if (Online::me().value("userId", 0LL) == 0) {
        if (Classic::button("Play as Guest", Classic::kBlue, ImVec2(ImGui::GetContentRegionAvail().x, 34)))
            m_charPickOpen = true;   // pick a boy or a girl first (drawCharacterPicker)
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x);
        ImGui::TextDisabled("Guests can play every game, alone or with others, without an account. "
                            "To chat, make friends and get Bolts, sign up (it's free).");
        ImGui::PopTextWrapPos();
        ImGui::Spacing();
    }
    if (m_page == Page::Login && Online::me().value("userId", 0LL) > 0) {
        if (ImGui::SmallButton("Back")) m_page = Page::Home;
    }
    ImGui::EndGroup();
}

// --- "Choose Your Character:" -------------------------------------------------
// Guests pick who to play as, like the old sites did: two characters in green
// frames, and a link for people who already have an account.
namespace {
// The two guest looks: white head, black clothes, and a black cap or a ponytail.
glm::vec3 guestHatColor(int which) { return which == 0 ? glm::vec3(0.1f, 0.1f, 0.11f) : glm::vec3(-1.0f); }
void dressGuest(Player& p, int which) {
    BodyColors bc = Player::colorPresets()[0].second;
    const glm::vec3 skin{0.94f, 0.94f, 0.92f}, black{0.1f, 0.1f, 0.12f};
    bc.head = skin;
    bc.torso = bc.leftArm = bc.rightArm = black;
    bc.leftLeg = bc.rightLeg = black;
    p.setBodyColors(bc);
    p.setHat(which == 0 ? HatStyle::Cap : HatStyle::Ponytail, guestHatColor(which));   // (same as applyGuestLook)
}
} // namespace

// Play as a guest character: this device's look while it's a guest.
void PlayerApp::applyGuestLook(int which) {
    Profile& me = Profile::get();
    BodyColors bc = Player::colorPresets()[0].second;
    const glm::vec3 skin{0.94f, 0.94f, 0.92f}, black{0.1f, 0.1f, 0.12f};
    bc.head = skin;
    bc.torso = bc.leftArm = bc.rightArm = black;
    bc.leftLeg = bc.rightLeg = black;
    me.colors = bc;
    me.hat = which == 0 ? HatStyle::Cap : HatStyle::Ponytail;
    me.hatColor = guestHatColor(which);
    me.wearing.clear();
    me.save();
    if (m_avatarScene) if (Player* p = m_avatarScene->player()) me.applyTo(*p);
}

// The website's Play button opened us with gutsandbolts://play/<game>[?guest=boy|girl].
void PlayerApp::takeLink(const std::string& url) {
    LaunchLink::Link link;
    if (!LaunchLink::parse(url, link)) return;
    m_linkGame = link.game;
    m_linkLesson = link.lesson;
    m_linkGuest = link.guest;
    m_linkServer = link.server;
    m_linkEdit = link.edit;
}

void PlayerApp::followLink() {
    if (!m_linkLesson.empty()) {
        const std::string lesson = std::move(m_linkLesson);
        m_linkLesson.clear();
#if defined(__EMSCRIPTEN__) || defined(__ANDROID__) || defined(GB_IOS)
        m_status = "Studio Learn runs in the desktop Studio app. Use the download link on the website.";
#else
        if (!Paths::launch(Paths::sibling("GutsAndBolts"), "--learn=" + lesson))
            m_status = "Couldn't open Studio. Install the desktop Guts&Bolts app and try the lesson again.";
#endif
        return;
    }
    if (m_linkGame.empty()) return;
    if (!Online::online()) {   // not connected yet: wait (a server that's switched off never answers)
        return;
    }
    if (m_busy) return;
    const std::string id = m_linkGame;
    m_linkGame.clear();
    if (m_linkEdit) {   // the website's "Edit in Studio": fetch the game file and open Studio on it
        m_linkEdit = false;
        m_page = Page::Create;
        m_createKind = 0;
        m_createMsg = "Downloading the game for Studio...";
        Online::download(id, [this](bool ok, const std::filesystem::path& file, const json& info) {
            if (ok) openInStudio(file);
            else m_createMsg = info.value("error", std::string("Couldn't download the game."));
        });
        return;
    }
    if (m_page == Page::Game) leaveGame();
    if (Online::me().value("userId", 0LL) == 0) {   // not signed up on this device: play as a guest
        if (!m_linkGuest.empty()) applyGuestLook(m_linkGuest == "girl" ? 1 : 0);
        Online::setGuest(true);
    }
    std::string title;
    for (const auto& g : m_onlineGames) if (g.value("id", std::string()) == id) title = g.value("name", std::string());
    m_page = Page::Home;
    const std::string server = m_linkServer;
    m_linkServer.clear();
    if (!server.empty()) { startLoadingScreen(id, title); joinRelay(server, "", title); }   // "Join" on one of its servers
    else playGame(id, title, onlineStarter(id));
}

void PlayerApp::drawCharacterPicker() {
    if (!m_charPickOpen) return;
    if (!ImGui::IsPopupOpen("##charpick")) ImGui::OpenPopup("##charpick");

    // A little stage for each character (made once).
    for (int i = 0; i < 2; ++i) {
        if (m_charScene[i]) continue;
        m_charScene[i] = std::make_unique<Scene>();
        Scene& sc = *m_charScene[i];
        std::vector<SceneNode*> remove;
        for (auto& c : sc.root()->children)
            if (!sc.isProtected(c.get())) remove.push_back(c.get());   // no floor: just the character on white
        for (auto* r : remove) sc.removeNode(r);
        if (Player* p = sc.player()) { p->setSpawn({0, 0, 0}); p->build(); dressGuest(*p, i); }
        Environment& e = sc.environment();
        e.fogEnabled = false;
        e.sunAzimuth = 60.0f;
        e.sunElevation = 35.0f;
        e.skyZenith = e.skyHorizon = e.skyGround = glm::vec3(1.0f);   // plain white behind them
        e.clouds = false;
        e.stars = false;
    }

    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    const float w = std::min(560.0f, screen.x - 24.0f);
    ImGui::SetNextWindowSize(ImVec2(w, 0));
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImVec4(1, 1, 1, 1));
    ImGui::PushStyleColor(ImGuiCol_ModalWindowDimBg, ImVec4(0, 0, 0, 0.6f));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.08f, 0.08f, 0.1f, 1));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.5f, 0.5f, 0.5f, 1));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20, 18));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    if (ImGui::BeginPopupModal("##charpick", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                                                      ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImFont* font = ImGui::GetFont();
        const float base = ImGui::GetFontSize();
        const ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
        const float inner = ImGui::GetContentRegionAvail().x;
        int picked = -1;

        // The round close button in the top-right corner.
        const ImVec2 xc(wp.x + ws.x - 20, wp.y + 20);
        ImGui::SetCursorScreenPos(ImVec2(xc.x - 14, xc.y - 14));
        const bool closeHit = ImGui::InvisibleButton("##close", ImVec2(28, 28));
        const bool closeHover = ImGui::IsItemHovered();
        dl->AddCircleFilled(xc, 13, closeHover ? IM_COL32(90, 90, 96, 255) : IM_COL32(60, 60, 66, 255));
        dl->AddCircle(xc, 13, IM_COL32(255, 255, 255, 255), 0, 2.0f);
        dl->AddLine(ImVec2(xc.x - 5, xc.y - 5), ImVec2(xc.x + 5, xc.y + 5), IM_COL32(255, 255, 255, 255), 2.5f);
        dl->AddLine(ImVec2(xc.x + 5, xc.y - 5), ImVec2(xc.x - 5, xc.y + 5), IM_COL32(255, 255, 255, 255), 2.5f);
        ImGui::SetCursorScreenPos(ImVec2(wp.x + 20, wp.y + 18));

        // Title, big and bold (drawn twice, a pixel apart, for the bold look).
        const char* title = "Choose Your Character:";
        const float titleSize = base * (inner < 360 ? 1.45f : 1.8f);
        ImVec2 ts = font->CalcTextSizeA(titleSize, FLT_MAX, 0.0f, title);
        ImVec2 tp(wp.x + (ws.x - ts.x) * 0.5f, ImGui::GetCursorScreenPos().y + 10);
        dl->AddText(font, titleSize, tp, IM_COL32(15, 15, 18, 255), title);
        dl->AddText(font, titleSize, ImVec2(tp.x + 1, tp.y), IM_COL32(15, 15, 18, 255), title);
        ImGui::Dummy(ImVec2(inner, ts.y + 30));

        // The two characters.
        const float gap = std::min(80.0f, inner * 0.12f);
        const float box = std::min(200.0f, (inner - gap) * 0.5f);
        const float startX = wp.x + (ws.x - (box * 2 + gap)) * 0.5f;
        const float y0 = ImGui::GetCursorScreenPos().y;
        const float fb = ImGui::GetIO().DisplayFramebufferScale.x;
        const char* labels[2] = {"Play As Boy", "Play As Girl"};
        for (int i = 0; i < 2; ++i) {
            ImVec2 p0(startX + i * (box + gap), y0), p1(p0.x + box, p0.y + box);
            ImGui::SetCursorScreenPos(p0);
            ImGui::PushID(i);
            if (ImGui::InvisibleButton("##pick", ImVec2(box, box + base * 1.8f))) picked = i;
            const bool hover = ImGui::IsItemHovered();
            ImGui::PopID();
            int px = (int)((box - 8) * fb);
            m_charView[i].resize(px, px);
            m_charCam.resize(px, px);
            m_charCam.pivot = {0, 1.45f, 0};
            m_charCam.yaw = 58.0f + (hover ? std::sin((float)ImGui::GetTime() * 2.0f) * 25.0f : 0.0f);
            m_charCam.pitch = 6.0f;
            m_charCam.distance = 4.9f;
            m_charCam.fov = 42.0f;
            m_renderer->render(*m_charScene[i], m_charCam, m_charView[i], false);
            dl->AddRectFilled(p0, p1, IM_COL32(255, 255, 255, 255));
            dl->AddImage((ImTextureID)(intptr_t)m_charView[i].colorTexture(), ImVec2(p0.x + 4, p0.y + 4),
                         ImVec2(p1.x - 4, p1.y - 4), ImVec2(0, 1), ImVec2(1, 0));
            const ImU32 green = hover ? IM_COL32(40, 170, 40, 255) : IM_COL32(20, 130, 20, 255);
            dl->AddRect(p0, p1, green, 0.0f, 0, 4.0f);
            const float ls = base * 1.25f;
            ImVec2 lt = font->CalcTextSizeA(ls, FLT_MAX, 0.0f, labels[i]);
            ImVec2 lp(p0.x + (box - lt.x) * 0.5f, p1.y + 4);
            dl->AddText(font, ls, lp, IM_COL32(20, 20, 24, 255), labels[i]);
            dl->AddText(font, ls, ImVec2(lp.x + 1, lp.y), IM_COL32(20, 20, 24, 255), labels[i]);
        }
        ImGui::SetCursorScreenPos(ImVec2(wp.x + 20, y0 + box + base * 1.8f + 36));

        // "Have an Account?"
        const char* link = "Have an Account?";
        const float ls = base * 1.2f;
        ImVec2 lt = font->CalcTextSizeA(ls, FLT_MAX, 0.0f, link);
        ImVec2 lp(wp.x + (ws.x - lt.x) * 0.5f, ImGui::GetCursorScreenPos().y);
        ImGui::SetCursorScreenPos(lp);
        const bool haveAccount = ImGui::InvisibleButton("##have", lt);
        const bool linkHover = ImGui::IsItemHovered();
        dl->AddText(font, ls, lp, IM_COL32(20, 140, 40, 255), link);
        dl->AddText(font, ls, ImVec2(lp.x + 1, lp.y), IM_COL32(20, 140, 40, 255), link);
        if (linkHover) dl->AddLine(ImVec2(lp.x, lp.y + lt.y), ImVec2(lp.x + lt.x, lp.y + lt.y), IM_COL32(20, 140, 40, 255), 1.5f);
        ImGui::Dummy(ImVec2(inner, 14));

        const bool esc = ImGui::IsKeyPressed(ImGuiKey_Escape, false);
        if (picked >= 0) {
            applyGuestLook(picked);
            Online::setGuest(true);
            m_page = Page::Home;
        } else if (haveAccount) {
            m_page = Page::Login;
            m_loginTab = 1;
        }
        if (picked >= 0 || haveAccount || closeHit || esc) {
            m_charPickOpen = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(4);
}
