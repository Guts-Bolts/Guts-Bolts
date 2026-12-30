#include <cstdio>
#include <algorithm>
#include "SettingsWindow.h"
#include "../core/Settings.h"
#include "../renderer/GpuCaps.h"
#include "../core/KeyBinds.h"
#include "../core/UpdateChecker.h"
#include "../core/I18n.h"

#include <imgui.h>
#include <cstring>

namespace SettingsWindow {

namespace {
void help(const char* text) {
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", text);
}
} // namespace

void languagePicker(float width) {
    const auto& langs = I18n::languages();
    const std::string saved = GraphicsSettings::get().language;
    auto nameOf = [&](const std::string& code) {
        for (const auto& l : langs) if (l.code == code) return l.name;
        return code;
    };
    // "Same as this computer" is translated; the languages show their own names.
    std::string preview = saved.empty() ? std::string(I18n::tr("Same as this computer")) + " (" + nameOf(I18n::current()) + ")"
                                        : nameOf(saved);
    if (width > 0) ImGui::SetNextItemWidth(width);
    I18n::Pause keep;
    if (ImGui::BeginCombo("##language", preview.c_str())) {
        std::string pick = "-";
        if (ImGui::Selectable(I18n::tr("Same as this computer"), saved.empty())) pick = "";
        for (const auto& l : langs)
            if (ImGui::Selectable(l.name.c_str(), saved == l.code)) pick = l.code;
        ImGui::EndCombo();
        if (pick != "-") I18n::setLanguage(pick);
    }
}

void draw(bool* open) {
    if (!*open) return;
    ImGui::SetNextWindowSize(ImVec2(std::min(420.0f, ImGui::GetIO().DisplaySize.x - 24.0f), 0), ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    // Never taller than the screen (phones on their side): it scrolls instead.
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowSizeConstraints(ImVec2(0, 0), ImVec2(screen.x - 16.0f, screen.y - 16.0f));
    if (!ImGui::Begin("Settings", open, ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse)) {
        ImGui::End();
        return;
    }

    GraphicsSettings& s = GraphicsSettings::get();
    GraphicsSettings before = s;

    ImGui::SeparatorText("Language");
    languagePicker(-1.0f);
    help("The language for the menus and buttons in the Player and Studio. The words inside games are up to each game.");

    ImGui::SeparatorText("Frame rate");
    ImGui::Checkbox("VSync", &s.vsync);
    help("Locks the frame rate to your monitor (smooth, no tearing).\nTurn off to unlock the FPS.");
    ImGui::BeginDisabled(s.vsync);
    const char* caps[] = {"Unlimited", "30", "60", "120", "144", "165", "240"};
    const int   capValues[] = {0, 30, 60, 120, 144, 165, 240};
    int capIdx = 0;
    for (int i = 0; i < IM_ARRAYSIZE(capValues); ++i) if (capValues[i] == s.fpsCap) capIdx = i;
    if (ImGui::Combo("FPS Limit", &capIdx, caps, IM_ARRAYSIZE(caps))) s.fpsCap = capValues[capIdx];
    ImGui::EndDisabled();
    {
        int bs = s.batterySaver;
        if (ImGui::Combo("Battery saver", &bs, GraphicsSettings::batterySaverNames(), GraphicsSettings::kSaverChoices))
            s.setBatterySaver(bs);
        help(GraphicsSettings::batterySaverHelp());
        if (s.saverActive()) ImGui::TextDisabled("Battery saver is on right now: at most 30 FPS.");
    }
    ImGui::Checkbox("Show FPS", &s.showFps);
    ImGui::TextDisabled("Current: %.0f FPS", ImGui::GetIO().Framerate);

    ImGui::SeparatorText("Content");
    ImGui::Checkbox("Show blood & gore", &s.allowGore);
    help("Turn off to hide blood, oil and gibs in every game.");
    ImGui::Checkbox("Seasonal looks (Halloween, autumn, Christmas)", &s.seasonTheme);
    help("In October the app dresses up for Halloween: orange and purple, a pumpkin and bats. Turn off for the usual blue.");
    {
        int bi = GraphicsSettings::breakChoiceOf(s.breakMinutes);
        if (ImGui::Combo("Break reminder", &bi, GraphicsSettings::breakChoiceNames(), GraphicsSettings::kBreakChoices))
            s.breakMinutes = GraphicsSettings::breakChoiceMinutes(bi);
        help("In the Player, a friendly nudge to rest your eyes and stretch after playing this long.");
    }

    ImGui::SeparatorText("Accessibility");
    ImGui::Combo("Colorblind mode", &s.colorBlind, GraphicsSettings::colorBlindNames(), 4);
    help("Shifts the game's colours so reds, greens or blues are easier to tell apart.");
    ImGui::SliderFloat("Text size", &s.textSize, 1.0f, 2.0f, "%.1fx");
    help("Makes all the writing on the screen bigger.");
    ImGui::Checkbox("Sound captions", &s.captions);
    help("Shows the sounds you hear as words while playing, with an arrow when they come from the side.");

    ImGui::SeparatorText("Clips");
    ImGui::Checkbox("Clip recorder", &s.clipRecorder);
    help("Keeps the last 30 seconds of the game you're playing, so F3 (or Save Clip in the menu) can save them as a GIF.");

    ImGui::SeparatorText("Controls");
    const char* touch[] = {"Auto (phones and tablets)", "Always on", "Off"};
    ImGui::Combo("Touch controls", &s.touchControls, touch, 3);
    help("An on-screen joystick, jump button and chat / menu buttons. Drag anywhere else to look "
         "around, pinch to zoom and tap things to click them. Turn it on to try it with a mouse.");
    ImGui::BeginDisabled(!s.touchEnabled());
    ImGui::SliderFloat("Button size", &s.touchSize, 0.7f, 1.6f, "%.1fx");
    ImGui::EndDisabled();
    if (ImGui::TreeNode("Change keys")) {   // (core/KeyBinds.h: walking, jumping... on other keys)
        KeyBinds::drawEditor(170.0f);
        ImGui::TreePop();
    }

    ImGui::SeparatorText("Graphics");
    // The simple way: Automatic, or a level from 1 (lightest) to 10 (Epic). Every level draws
    // every pixel; lower ones turn effects down (GraphicsSettings::applyGraphicsLevel).
    bool autoOn = s.quality == GraphicsSettings::Auto;
    if (ImGui::Checkbox("Automatic graphics", &autoOn)) {
        if (autoOn) s.applyPreset(GraphicsSettings::Auto);
        else s.applyGraphicsLevel(s.shownLevel());
    }
    help("Watches your frame rate while you play: it goes down a level when the game gets laggy and back up when it can.");
    ImGui::BeginDisabled(autoOn);
    int level = s.shownLevel();
    if (ImGui::SliderInt("Graphics level", &level, 1, GraphicsSettings::kGraphicsLevels)) s.applyGraphicsLevel(level);
    ImGui::EndDisabled();
    help("1 is the lightest and 10 is Epic. Lower levels turn the costliest effects down (shadows, bounced light, "
         "water, lights, how far you can see); the picture stays just as sharp.");
    ImGui::PushTextWrapPos(0);
    if (autoOn && s.autoFps() > 0.0f)
        ImGui::TextDisabled("Auto is on level %s right now (%.0f FPS).", GraphicsSettings::autoLevelName(s.autoLevel()), s.autoFps());
    else
        ImGui::TextDisabled("Level %d: %s", s.shownLevel(), GraphicsSettings::graphicsLevelHelp(s.shownLevel()));
    ImGui::PopTextWrapPos();
    // Presets (and Cinematic, for screenshots), for people who know the names.
    int qi = GraphicsSettings::menuIndexOf(s.quality);
    const char* preview = s.quality == GraphicsSettings::Level ? "Graphics level" : GraphicsSettings::qualityNames()[qi];
    if (ImGui::BeginCombo("Preset", preview)) {
        for (int i = 0; i < GraphicsSettings::kQualityChoices; ++i) {
            const int q = GraphicsSettings::qualityAt(i);
            if (ImGui::Selectable(GraphicsSettings::qualityNames()[i], q == s.quality)) {
                if (q != GraphicsSettings::Custom) s.applyPreset(q); else s.quality = q;
            }
        }
        ImGui::EndCombo();
    }
    help("The same graphics by name: Very Low and Low are for slow computers; High and Epic look best. "
         "Cinematic is for screenshots and trailers, not for playing.");
    ImGui::PushTextWrapPos(0);
    if (s.quality != GraphicsSettings::Level) ImGui::TextDisabled("%s", GraphicsSettings::qualityHelp(s.quality));
    ImGui::PopTextWrapPos();

    // The quality groups (Scalability.h): each its own level, like Unreal's scalability
    // settings. Changing one makes the quality Custom.
    if (ImGui::TreeNodeEx("Quality groups", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::PushTextWrapPos(0);
        ImGui::TextDisabled("Device: %s", s.device().name.c_str());
        ImGui::PopTextWrapPos();
        for (int g = 0; g < Scalability::kGroups; ++g) {
            ImGui::PushID(g);
            int lv = s.groupLevel(g);
            const int cap = s.groupCap(g);
            const char* names[Scalability::kLevels];
            for (int l = 0; l < Scalability::kLevels; ++l) names[l] = Scalability::levelName(l);
            if (ImGui::Combo(Scalability::groupName(g), &lv, names, cap + 1)) s.setGroup(g, lv);
            help(Scalability::groupHelp(g));
            ImGui::PushTextWrapPos(0);
            ImGui::TextDisabled("  %s%s", Scalability::levelHelp(g, lv), cap < Scalability::kLevels - 1 ? " (the highest this device allows)" : "");
            ImGui::PopTextWrapPos();
            ImGui::PopID();
        }
        if (s.benchMs > 0.0f) ImGui::TextDisabled("Benchmark: %.1f ms a frame at High on this graphics chip.", s.benchMs);
        ImGui::TreePop();
    }

    bool custom = false;
    if (ImGui::TreeNode("Fine tuning")) {
    custom |= ImGui::Checkbox("Shadows", &s.shadows);
    help("Turning shadows off is the biggest single speed-up on slow computers.");
    ImGui::BeginDisabled(!s.shadows);
    const char* resNames[] = {"1024 (fast)", "2048", "4096 (sharpest)"};
    const int   resValues[] = {1024, 2048, 4096};
    int resIdx = s.shadowRes >= 4096 ? 2 : s.shadowRes >= 2048 ? 1 : 0;
    if (ImGui::Combo("Shadow Detail", &resIdx, resNames, 3)) { s.shadowRes = resValues[resIdx]; custom = true; }
    const char* sq[] = {"Hard", "Soft", "Realistic (contact-hardening)"};
    custom |= ImGui::Combo("Shadow Style", &s.shadowQuality, sq, 3);
    ImGui::EndDisabled();
    {
        const char* gi[] = {"Off", "Ambient occlusion only", "Bounce light (Medium)", "Bounce light (High)", "Bounce light (Epic)", "Bounce light (Cinematic)"};
        int v = s.giQuality + 1;
        if (ImGui::Combo("Lighting", &v, gi, 6)) { s.giQuality = v - 1; custom = true; }
        help("Darkens corners and contact points; the bounce light also lights things with the colour of what's next to them.");
        const char* aa[] = {"Off", "FXAA", "Temporal (TAA)", "Temporal upscaling (TSR)", "TSR (Epic)", "TSR (Cinematic)"};
        v = s.aaQuality + 1;
        if (ImGui::Combo("Anti-aliasing", &v, aa, 6)) { s.aaQuality = v - 1; custom = true; }
        help("Smooths jagged edges. TAA and TSR use several frames together; TSR also makes a lower Render Scale look sharp.");
    }
    custom |= ImGui::Checkbox("Bloom", &s.bloom);
    help("Glow around bright lights and Neon");
    custom |= ImGui::Checkbox("Tone mapping & colour grading", &s.postFx);
    custom |= ImGui::SliderFloat("Render Scale", &s.renderScale, 0.5f, 2.0f, "%.2fx");
    help("Below 1 = faster but blurrier (the graphics levels and presets never lower it). Above 1 = super-sampling (very sharp, slow).");
    custom |= ImGui::SliderInt("Max Lights", &s.maxLights, 0, 32);
    {
        char label[48];
        if (s.renderDistance >= GraphicsSettings::kMaxRenderDistance) std::snprintf(label, sizeof label, "%%d (max)");
        else std::snprintf(label, sizeof label, "%%d (%d studs)", (int)s.renderDistanceStuds());
        custom |= ImGui::SliderInt("Render Distance", &s.renderDistance, 1, GraphicsSettings::kMaxRenderDistance, label);
        help("How far away things are drawn. Further things fade into the sky; water, liquid, lights and effects "
             "out there rest until you come closer. Lower = faster. 10 (Ultra) = everything.");
    }
    const char* wq[] = {"Low", "Medium", "High", "Ultra"};
    custom |= ImGui::Combo("Water Quality", &s.waterQuality, wq, 4);
    help("Real liquid (FluidSource / FluidEmitter). Low: half resolution, 1 smoothing pass, 5,000 drops. Medium: 3/4 resolution, 2 passes, 20,000 drops. High: full resolution, 3 passes, 60,000 drops. Ultra: full resolution, 4 passes, 150,000 drops. Lower water quality reduces simulation and rendering work.");
    ImGui::TreePop();
    }
    if (custom) s.quality = GraphicsSettings::Custom;

    ImGui::SeparatorText("Graphics API");
    static const int startedWith = s.graphicsApi;
    ImGui::Combo("Graphics API", &s.graphicsApi, GraphicsSettings::apiNames(), 4);
    help("Auto picks the newest version your graphics card has. Safe mode is for old or buggy drivers: "
         "everything still works, but the liquid runs on the processor (fewer drops).");
    if (!GraphicsSettings::activeApi().empty()) ImGui::TextDisabled("Using %s", GraphicsSettings::activeApi().c_str());
    if (s.graphicsApi != startedWith)
        ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.3f, 1.0f), "Close and reopen the app to switch.");
    {   // What this device can't do (DeviceFeatures.h): Macs, iPhones and the web Player
        // have no compute shaders, so a few features use a simpler version there.
        DeviceFeatures::Feature miss[DeviceFeatures::kFeatures];
        const GpuCaps& caps = GpuCapsQuery::get();
        if (const int n = DeviceFeatures::missing(caps, miss)) {
            ImGui::PushTextWrapPos(0);
            ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.3f, 1.0f), "%s", DeviceFeatures::kNotice);
            for (int i = 0; i < n; ++i) {
                ImGui::BulletText("%s", DeviceFeatures::info(miss[i]).name);
                ImGui::SameLine();
                ImGui::TextDisabled("%s", DeviceFeatures::info(miss[i]).instead);
            }
            ImGui::TextDisabled("%s", DeviceFeatures::reason(caps));
            ImGui::PopTextWrapPos();
        }
    }

    ImGui::Spacing();
    if (ImGui::Button("Reset to High")) s.applyPreset(GraphicsSettings::High);

    ImGui::SeparatorText("Updates");
    ImGui::TextDisabled("Guts&Bolts checks when it starts and updates itself if a new version is out.");
    ImGui::TextDisabled("Version %s", UpdateChecker::currentVersion());
    ImGui::SameLine();
    if (ImGui::SmallButton("Check now")) UpdateChecker::start();
    if (*UpdateChecker::buildDate()) ImGui::TextDisabled("Built from code of %s%s", UpdateChecker::buildDate(),
                                                        UpdateChecker::runningNightly() ? " (test build)" : "");
#if !defined(GB_MOBILE) && !defined(__EMSCRIPTEN__)
    {   // Nightly test builds: the newest code from main, only when asked (UpdateChannel.h).
        static int nightly = -1;   // read the file once, not every frame
        if (nightly < 0) nightly = UpdateChecker::nightlyEnabled() ? 1 : 0;
        bool on = nightly == 1;
        if (ImGui::Checkbox("Nightly test builds", &on)) { nightly = on ? 1 : 0; UpdateChecker::setNightly(on); }
        help("Get the newest test build every time new code is added, instead of waiting for the next release. "
             "You're always asked before one is installed.");
        ImGui::PushTextWrapPos(0);
        if (on)
            ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.3f, 1.0f),
                               "Test builds may be unstable: things can break, and games saved in them might not open in older versions.");
        else if (UpdateChecker::runningNightly())
            ImGui::TextDisabled("You're on a test build. You'll be asked if you want to go back to the stable version.");
        ImGui::PopTextWrapPos();
    }
#endif
    switch (UpdateChecker::info().state) {
        case UpdateChecker::State::Checking:  ImGui::TextDisabled("Checking..."); break;
        case UpdateChecker::State::UpToDate:  ImGui::TextColored(ImVec4(0.4f, 0.85f, 0.45f, 1), "You're up to date!"); break;
        case UpdateChecker::State::Available: ImGui::TextColored(ImVec4(1, 0.6f, 0.25f, 1), "An update is available."); break;
        case UpdateChecker::State::Failed:    ImGui::TextDisabled("Couldn't check (offline, or a private repository)."); break;
        default: break;
    }

    if (std::memcmp(&before, &s, sizeof(GraphicsSettings)) != 0) s.save();
    ImGui::End();
}

} // namespace SettingsWindow
