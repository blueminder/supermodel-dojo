#include "SDLIncludes.h"
#include <GL/glew.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <map>
#include <string>
#include <vector>
#include <filesystem>
#include <memory>
#include <thread>
#include <set>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <ctime>
#include <system_error>
#include <sstream>
#include "GameLoader.h"
#include "../Pkgs/imgui/imgui.h"
#include "../Pkgs/imgui/imgui_impl_sdl2.h"
#include "../Pkgs/imgui/imgui_impl_opengl3.h"
#include "../Src/Util/NewConfig.h"
#include "Util/ConfigBuilders.h"
#include "../Src/OSD/SDL/SDLInputSystem.h"
#include "../Src/Inputs/Inputs.h"
#include "OSD/ConfigFile.h"
#include "OSD/FileSystemPath.h"
#include "Dojo/Replay.h"
#include "Main.h"
#include "Gui.h"
#include "roboto_medium.h"

#ifdef _WIN32
    #include "../Src/OSD/Windows/DirectInputSystem.h"
#endif // _WIN32

/*
Quick description on the GUI stuff
----------------------------------

- Using imgui because I didn't want to suck in 1000 other dependencies.
- GUI will only show up if supermodel is run without command line parameters, so existing loaders etc should be completely
  uneffected by this code.
- All controls are completely dynamic, they are created from the settings themselves. So if new settings are added/removed
  they will automatically show up in the GUI, no modifications are required to this code.
- To make this work I added some constraints to the options. For example now you can add a min/max for settings, or add a
  list of possible values. Previously without constraints the code might just silently fail or fall over if you passed
  invalid values.
- The constraints are variants. A c++ variant is exactly the same as a C union, just type safe. So for our options we can
  store bool, unsigned, int, float and std::string. More types could be added but this is enough for now.

  TODO
  ----

 - Some options are just enums which are raw numbers and not user friendly. Probably best replaced with strings.
 - Resolution stuff could be handled better, ie push a list of possible resolutions. Might need to combine into
   a single string or something.
 - Per game options. Need some code to get a diff of possible configs I think.
*/


// ---------------------------------------------------------------------------------------------------------------
// ROM folder scan: only games whose "<name>.zip" exists in the ROM folder are shown as owned
// ---------------------------------------------------------------------------------------------------------------

static const bool  s_hideUnownedGames = true;   // true: unowned games are removed from the list
                                                // false: unowned games are greyed out so the list layout is kept

static std::string ToLowerStr(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    return s;
}

// Returns the lower case file names (without extension) of all *.zip files in the given directory
static std::set<std::string> ScanRomZips(const std::string& dir)
{
    std::set<std::string> found;
    std::error_code ec;

    for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code ec2;
        if (!it->is_regular_file(ec2)) {
            continue;
        }
        if (ToLowerStr(it->path().extension().string()) != ".zip") {
            continue;
        }
        found.insert(ToLowerStr(it->path().stem().string()));
    }

    return found;
}

static std::set<std::string> ScanRomZipBaseNames(const std::string& dir)
{
    std::set<std::string> found;
    std::error_code ec;

    for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code ec2;
        if (!it->is_regular_file(ec2)) {
            continue;
        }
        if (ToLowerStr(it->path().extension().string()) != ".zip") {
            continue;
        }
        std::string stem = ToLowerStr(it->path().stem().string());
        const size_t dot = stem.find_last_of('.');
        if (dot != std::string::npos && dot > 0 &&
            stem.find_first_not_of("0123456789", dot + 1) == std::string::npos) {
            stem = stem.substr(0, dot);
        }
        found.insert(stem);
    }

    return found;
}

static void WriteGameNode(Util::Config::Node& baseNode, const Util::Config::Node& diffNode, Util::Config::Node& writeNode, const std::string& group)
{
    for (const auto& n : baseNode) {

        if (n.IsLeaf() && n.Exists()) {

            auto& key = n.Key();
            auto  val = n.GetValue();

            if (val) {

                auto vRange = val->GetValueRange();

                if (vRange->GetGroup() != group) {
                    continue;
                }

                auto s1 = baseNode[key].ValueAs<std::string>();
                auto s2 = diffNode[key].ValueAs<std::string>();

                if (s1 != s2) {
                    writeNode[key] = s2;
                }
            }
        }
    }
}

static std::string NodeToString(Util::Config::Node& config)
{
    std::string s;

    for (const auto& n : config) {

        if (n.IsLeaf() && n.Exists()) {

            auto& key = n.Key();

            auto val = config[key].ValueAs<std::string>();

            s += key;
            s += " ";
            s += val;
            s += "\n";
        }
    }

    return s;
}

static void UpdateTempValues(Util::Config::Node& config, const std::string& group, bool init)
{
    for (auto it = config.begin(); it != config.end(); ++it)
    {
        if (it->IsLeaf() && it->Exists()) {

            const auto& key = it->Key();
            auto val = it->GetValue();

            if (val) {

                auto vRange = val->GetValueRange();

                if (vRange) {

                    if (vRange->GetGroup() == group) {

                        auto index = vRange->GetIndex();

                        switch (index) {
                        case 0:             // bool
                        {
                            if (init) { vRange->tempValue = config[key].ValueAs<bool>(); }
                            else { config.Set(key, std::get<bool>(vRange->tempValue)); }
                            break;
                        }
                        case 1:             // unsigned
                        {
                            if (init) { vRange->tempValue = config[key].ValueAs<unsigned>(); }
                            else { config.Set(key, std::get<unsigned>(vRange->tempValue)); }
                            break;
                        }
                        case 2:             // int
                        {
                            if (init) { vRange->tempValue = config[key].ValueAs<int>(); }
                            else { config.Set(key, std::get<int>(vRange->tempValue)); }
                            break;
                        }
                        case 3:             // float
                        {
                            if (init) { vRange->tempValue = config[key].ValueAs<float>(); }
                            else { config.Set(key, std::get<float>(vRange->tempValue)); }
                            break;
                        }
                        case 4:             // std::string
                        {
                            if (init) { vRange->tempValue = config[key].ValueAs<std::string>(); }
                            else { config.Set(key, std::get<std::string>(vRange->tempValue)); }
                            break;
                        }
                        }

                        it->GetValue()->SetValueRange(vRange);      // setting a new key could erase value range so make sure to re-add it
                    }
                }
            }
        }
    }
}

// Display scale factor (1 = 96 DPI) for sizes given in pixels
static float s_uiScale = 1.0f;

static ImVec2 ScaledSize(float x, float y)
{
    return ImVec2(x * s_uiScale, y * s_uiScale);
}

template <typename T>
static std::string ValueToString(const T& value)
{
    std::ostringstream ss;
    ss << value;
    return ss.str();
}

template <typename T>
static bool ValuesMatch(const T& a, const T& b)
{
    return a == b;
}

// Floats are written to the INI file with 6 significant digits, so compare with a tolerance
static bool ValuesMatch(float a, float b)
{
    return std::fabs(a - b) <= 1e-5f * std::fabs(b);
}

// Combo box for a setting restricted to a list of values, showing the entries' labels if it has
// them. A current value that is not in the list (e.g. set by hand in the INI file or on the
// command line) is shown as an extra "Custom" entry and kept unless another entry is picked.
template <typename T>
static void ValueCombo(const std::string& key, Util::ValueRange& vRange, const T& current)
{
    auto& list = vRange.GetList();
    auto& labels = vRange.GetLabels();
    bool useLabels = labels.size() == list.size();

    std::vector<std::string> items;
    int selectedIndex = -1;

    for (size_t i = 0; i < list.size(); i++) {
        const auto& value = std::get<T>(list[i]);
        items.emplace_back(useLabels ? labels[i] : ValueToString(value));
        if (ValuesMatch(value, current)) {
            selectedIndex = (int)i;
        }
    }

    if (selectedIndex < 0) {
        items.emplace_back("Custom (" + ValueToString(current) + ')');
        selectedIndex = (int)list.size();
    }

    std::vector<const char*> itemPtrs;
    for (auto& s : items) {
        itemPtrs.emplace_back(s.c_str());
    }

    if (ImGui::Combo(key.c_str(), &selectedIndex, itemPtrs.data(), (int)itemPtrs.size()) && selectedIndex < (int)list.size()) {
        vRange.tempValue = list[selectedIndex];
    }
}

// Lets ImGui::InputText edit a std::string directly
static int InputTextResizeCallback(ImGuiInputTextCallbackData* data)
{
    if (data->EventFlag == ImGuiInputTextFlags_CallbackResize) {
        auto str = static_cast<std::string*>(data->UserData);
        str->resize(data->BufTextLen);
        data->Buf = str->data();
    }
    return 0;
}

static void ShowHelpMarker(const char *desc)
{
    ImGui::TextDisabled("(?)");
    if (ImGui::IsItemHovered())
    {
        ImGui::BeginTooltip();
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 25.0f);
        ImGui::TextUnformatted(desc);
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}

// Descriptions mirror the command line help text in Main.cpp (Help())
static const std::map<std::string, std::string> s_settingsDesc = {
    // Core
    { "PowerPCFrequency", "PowerPC frequency in MHz (default varies by stepping)." },
    { "MultiThreaded", "Run multi-threaded. Disable to turn off multi-threading entirely." },
    { "GPUMultiThreaded", "Run graphics rendering in separate thread. Disable to run graphics rendering in main thread." },
    { "RecordSession", "Record all offline sessions as replays. Found in Replays folder." },
    { "RecordNetSession", "Record netplay matches as replays. Found in Replays folder." },
    // Video
    { "New3DEngine", "New 3D engine by Ian Curtis. Disable for legacy 3D engine (faster but less accurate)." },
    { "QuadRendering", "Enable proper quad rendering. Disable to render quads as triangles." },
    { "XResolution", "Horizontal resolution [Default: 992]." },
    { "YResolution", "Vertical resolution [Default: 768]." },
    { "FullScreen", "Full screen mode. Disable for windowed mode." },
    { "BorderlessWindow", "Windowed mode with no border." },
    { "Supersampling", "Supersampling (range 1-8)." },
    { "CRTcolors", "CRT color emulation (range 0-5)." },
    { "UpscaleMode", "2D layer upscaling filter mode (range 0-3)." },
    { "WideScreen", "Expand 3D field of view to screen width." },
    { "Stretch", "Fit viewport to resolution, ignoring aspect ratio." },
    { "WideBackground", "When wide-screen mode is enabled, also expand the 2D background layer to screen width." },
    { "VSync", "Lock to vertical refresh rate." },
    { "Throttle", "Frame rate lock. Disable to run unthrottled." },
    { "RefreshRate", "Use true Model 3 refresh rate of 57.524 Hz, or 60 Hz." },
    { "ShowFrameRate", "Display frame rate in window title bar." },
    { "Crosshairs", "Crosshairs configuration for gun games: 0=none, 1=P1 only, 2=P2 only, 3=P1 & P2." },
    { "CrosshairStyle", "Crosshair style: vector or bmp." },
    { "NoWhiteFlash", "Disables white flash when games disable 3D rendering." },
    // Sound
    { "EmulateSound", "Sound board emulation (sound effects). Disable to turn off." },
    { "Balance", "Relative front/rear balance in %." },
    { "NbSoundChannels", "Number of sound channels to use on host." },
    { "EmulateDSB", "Digital Sound Board (MPEG music) emulation. Disable to turn off." },
    { "SoundVolume", "Volume of SCSP-generated sound in %, applies only when Digital Sound Board is present." },
    { "MusicVolume", "Digital Sound Board volume in %." },
    { "LegacySoundDSP", "Legacy SCSP engine by ElSemi. Disable for new SCSP engine based on MAME." },
    { "FlipStereo", "Swap left and right audio channels." },
    // Network
    { "Network", "Enable net board. Disable to turn off." },
    { "SimulateNet", "Simulate the net board. Disable to emulate the net board (requires multi-threading off)." },
    // Misc
    { "Outputs", "Outputs: none, win (Windows messages), or net (network TCP/UDP)." },
    { "DumpMemory", "Write memory regions to files on exit." },
    { "DumpTextures", "Write textures to bitmap image files on exit." },
    // ForceFeedback
    { "ForceFeedback", "Enable force feedback (DirectInput, XInput)." },
};

static void CreateControls(Util::Config::Node& config, const std::string& group)
{
    for (auto it = config.begin(); it != config.end(); ++it)
    {
        if (it->IsLeaf() && it->Exists()) {

            const auto& key = it->Key();
            auto val = it->GetValue();

            if (val) {

                auto vRange = val->GetValueRange();

                if (vRange) {

                    if (vRange->GetGroup() == group) {

                        auto index = vRange->GetIndex();
                        auto& list = vRange->GetList();

                        auto ProcessScalar = [&](auto valuePtr, ImGuiDataType type)
                        {
                            using T = std::decay_t<decltype(*valuePtr)>;
                            auto min_ = std::get<T>(vRange->GetMin());
                            auto max_ = std::get<T>(vRange->GetMax());

                            // optional display text: a unit, or a name for the minimum value
                            const char* format = nullptr;
                            if (!vRange->GetSliderMinLabel().empty() && *valuePtr == min_) {
                                format = vRange->GetSliderMinLabel().c_str();
                            }
                            else if (!vRange->GetSliderFormat().empty()) {
                                format = vRange->GetSliderFormat().c_str();
                            }

                            ImGui::SliderScalar(key.c_str(), type, valuePtr, &min_, &max_, format);
                        };

                        auto ShowSettingHelp = [&](const std::string& key)
                        {
                            auto it = s_settingsDesc.find(key);
                            if (it != s_settingsDesc.end()) {
                                ImGui::SameLine();
                                ShowHelpMarker(it->second.c_str());
                            }
                        };

                        auto ProcessControls = [&](auto valuePtr, ImGuiDataType type)
                        {
                            if (vRange->HasMinMax()) {
                                ProcessScalar(valuePtr, type);
                            }
                            else if (list.size()) {
                                ValueCombo(key, *vRange, *valuePtr);
                            }
                            else {
                                ImGui::InputScalar(key.c_str(), type, valuePtr);
                            }
                        };


                        switch (index) {
                        case 0:             // bool
                        {
                            auto p = std::get_if<bool>(&vRange->tempValue);
                            ImGui::Checkbox(key.c_str(), p);
                            ShowSettingHelp(key);
                            break;
                        }
                        case 1:             // unsigned
                        {
                            auto p = std::get_if<unsigned>(&vRange->tempValue);
                            ProcessControls(p, ImGuiDataType_U32);
                            ShowSettingHelp(key);
                            break;
                        }
                        case 2:             // int
                        {
                            auto p = std::get_if<int>(&vRange->tempValue);
                            ProcessControls(p, ImGuiDataType_S32);
                            ShowSettingHelp(key);
                            break;
                        }
                        case 3:             // float
                        {
                            auto p = std::get_if<float>(&vRange->tempValue);
                            ProcessControls(p, ImGuiDataType_Float);
                            ShowSettingHelp(key);
                            break;
                        }
                        case 4:             // std::string
                        {
                            auto& option = std::get<std::string>(vRange->tempValue);

                            if (list.size()) {
                                ValueCombo(key, *vRange, option);
                            }
                            else {
                                // edit the string directly, it grows as needed
                                ImGui::InputText(key.c_str(), option.data(), option.capacity() + 1, ImGuiInputTextFlags_CallbackResize, InputTextResizeCallback, &option);
                            }

                            ShowSettingHelp(key);
                            break;
                        }
                        }
                    }
                }
            }
        }
    }
}

static void SetDefaultKeyVal(std::shared_ptr<CInput> input)
{
    std::string key = std::string("Input") + input->id;

    auto defaultConfig = DefaultConfig();

    // Game inputs have a default in DefaultConfig. UI inputs (the Dojo hotkeys) do not, so fall
    // back to the mapping hardcoded on the CInput itself.
    auto* node = defaultConfig.TryGet(key);
    if (node && !node->Empty())
        input->SetMapping(node->ValueAs<std::string>().c_str());
    else
        input->ResetToDefaultMapping();
}

static std::vector<std::string> SplitByComma(const std::string& input)
{
    std::vector<std::string> result;
    size_t start = 0;
    size_t end;

    while ((end = input.find(',', start)) != std::string::npos) {
        result.emplace_back(input.substr(start, end - start));
        start = end + 1;
    }

    // Add the last segment (or the whole string if no commas)
    result.emplace_back(input.substr(start));
    return result;
}

static std::string JoinByComma(const std::vector<std::string>& list)
{
    std::string result;
    for (size_t i = 0; i < list.size(); i++) {
        result += (i ? "," : "") + list[i];
    }
    return result;
}

struct KeyBindState
{
    std::shared_ptr<CInput> input;
    bool waitingForInput = false;
    int processKeyCount = 0;            // we need to let the gui draw a frame or two before blocking for key input

    void Reset()
    {
        input = nullptr;
        waitingForInput = false;
        processKeyCount = 0;
    }
};

static void BindKeys(Util::Config::Node& config, KeyBindState& kb, bool openPopup)
{
    bool appendPressed = false;

    if (openPopup) {
        ImGui::OpenPopup("Key Binding");
    }

    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(400, 300), ImGuiCond_Always);
    bool bpm = ImGui::BeginPopupModal("Key Binding", NULL);
    if (bpm) {
        ImGui::SetWindowFocus("Key Binding");

        if (ImGui::BeginTable("ShortcutTable", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) {

            ImGui::TableSetupColumn("Action");
            ImGui::TableSetupColumn("Keys");
            ImGui::TableSetupColumn("Invert", ImGuiTableColumnFlags_WidthFixed);
            ImGui::TableHeadersRow();

            auto keyList = SplitByComma(kb.input->GetMapping());
            bool analog = (kb.input->flags & (INPUT_FLAGS_ANALOG | INPUT_FLAGS_AXIS)) != 0;

            for (size_t i = 0; i < keyList.size(); i++) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::Text("%s", kb.input->label);
                ImGui::TableNextColumn();
                ImGui::Text("%s", keyList[i].c_str());
                ImGui::TableNextColumn();

                // Invert: only for a whole mouse or joystick axis on an analog control (eg JOY1_XAXIS <-> JOY1_XAXIS_INV)
                bool inverted = false;
                std::string toggled;
                bool invertible = analog && CInputSystem::ToggleAxisInversion(keyList[i], inverted, toggled);
                ImGui::PushID((int)i);
                ImGui::BeginDisabled(!invertible || kb.waitingForInput);
                if (ImGui::Checkbox("##Invert", &inverted)) {
                    keyList[i] = toggled;
                    kb.input->SetMapping(JoinByComma(keyList).c_str());
                    kb.input->StoreToConfig(&config);
                }
                ImGui::EndDisabled();
                ImGui::PopID();
            }

            ImGui::EndTable();
        }

        ImGui::Spacing(); // Adds default vertical spacing

        if (kb.waitingForInput) {

            ImVec4 color = ImVec4(1.0f, 1.0f, 0.0f, 1.0f); // bright yellow
            color.w = 0.7f + 0.3f * 0.1f; // modulate alpha

            ImGui::PushStyleColor(ImGuiCol_Text, color);
            ImGui::Text("Waiting for key input. Press esc to cancel.");
            ImGui::PopStyleColor();

            kb.processKeyCount++;
        }
        else {
            ImGui::NewLine();
        }
        ImGui::Spacing(); // Adds default vertical spacing


        if (kb.waitingForInput) {
            ImGui::BeginDisabled();
        }

        if (ImGui::Button("Set", ScaledSize(120, 0))) {
            kb.input->ClearMapping();
            appendPressed = true;
        }

        if (ImGui::Button("Append", ScaledSize(120, 0))) {
            appendPressed = true;
        }

        if (ImGui::Button("Clear", ScaledSize(120, 0))) {
            kb.input->ClearMapping();
            kb.input->StoreToConfig(&config);
        }

        if (ImGui::Button("Default", ScaledSize(120, 0))) {
            SetDefaultKeyVal(kb.input);
            kb.input->StoreToConfig(&config);
        }

        if (ImGui::Button("Finish", ScaledSize(120, 0))) {
            ImGui::CloseCurrentPopup();
            kb.Reset();
        }

        if (kb.waitingForInput) {
            ImGui::EndDisabled();
        }

        if (kb.processKeyCount > 2) {           // draw a frame before blocking on key input

            auto system = kb.input->GetInputSystem();

            system->UngrabMouse();
            bool configured = kb.input->Configure(true, "KEY_ESCAPE", 30000);  // 30s timeout
            system->GrabMouse();

            if (configured) {
                kb.input->StoreToConfig(&config);
                ImGui::CloseCurrentPopup();
                kb.Reset();
            } else {
                kb.processKeyCount = 0;
                kb.waitingForInput = false;
            }
        }

        if (appendPressed) {
            kb.waitingForInput = true;
        }

        ImGui::EndPopup();
    }
}

static void AddKeys(Util::Config::Node& config, KeyBindState& kb, const std::vector<std::shared_ptr<CInput>>& keyInputs)
{
    bool openPopup = false;

    for (auto& k : keyInputs) {
        auto mapping    = k->GetMapping();
        auto group      = k->GetInputGroup();
        auto label      = k->label;

        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::Text("%s", group);
        ImGui::TableSetColumnIndex(1);
        if (ImGui::Selectable(label, false, ImGuiSelectableFlags_AllowDoubleClick | ImGuiSelectableFlags_SpanAllColumns)) {
            if (ImGui::IsMouseDoubleClicked(0)) {
                kb.input = k;
                openPopup = true;
            }
        }
        ImGui::TableSetColumnIndex(2);
        ImGui::Text("%s", mapping);
    }

    BindKeys(config, kb, openPopup);
}

// Dojo hotkeys shown in the "Dojo Key bindings" tab.
static void AddDojoKeys(Util::Config::Node& config, KeyBindState& kb, CInputs& inputs)
{
    struct Group { const char* name; std::vector<std::shared_ptr<CInput>> cmds; };
    const std::vector<Group> groups = {
        { "Emulator",      { inputs.uiCommandMenu, inputs.uiClipRecord, inputs.uiScreenshot, inputs.uiLoadState, inputs.uiChangeSlot, inputs.uiSaveState, inputs.uiFastForward } },
        { "Replays",        { inputs.uiPause, inputs.uiTakeoverReplay2, inputs.uiTakeoverReplay1 } },
        { "Training Mode",  { inputs.uiTogglePlayLoop, inputs.uiPlaySlot1, inputs.uiPlaySlot2, inputs.uiPlaySlot3,
                              inputs.uiRecordSlot1, inputs.uiRecordSlot2, inputs.uiRecordSlot3, inputs.uiSwitchPlayer } },
    };

    bool openPopup = false;
    int groupIdx = 0;
    for (const auto& g : groups) {
        ImGui::SeparatorText(g.name);
        if (ImGui::BeginTable((std::string("DojoKeys") + std::to_string(groupIdx++)).c_str(), 2, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) {
            ImGui::TableSetupColumn("Action");
            ImGui::TableSetupColumn("Keys");
            ImGui::TableHeadersRow();
            for (auto& k : g.cmds) {
                if (!k)
                    continue;
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                if (ImGui::Selectable(k->label, false, ImGuiSelectableFlags_AllowDoubleClick | ImGuiSelectableFlags_SpanAllColumns)) {
                    if (ImGui::IsMouseDoubleClicked(0)) {
                        kb.input = k;
                        openPopup = true;
                    }
                }
                ImGui::TableSetColumnIndex(1);
                ImGui::Text("%s", k->GetMapping());
            }
            ImGui::EndTable();
        }
    }

    BindKeys(config, kb, openPopup);
}

struct ReplaySelection
{
    std::string path;
    std::string gameName;
};

static void DrawButtonOptions(int& selectedGameIndex, bool& exit, bool& launchTraining, bool gamesTabActive, const ReplaySelection& selectedReplay, ReplaySelection& replayLaunch)
{
    const ImVec2 btnSize = ScaledSize(140.0f, 0.0f);

    if (gamesTabActive) {
        if (selectedGameIndex < 0) {
            ImGui::BeginDisabled();
        }
        if (ImGui::Button("Load Game", btnSize)) {
            exit = true;
        }
        ImGui::SameLine();
        if (ImGui::Button("Start Training", btnSize)) {
            launchTraining = true;
            exit = true;
        }
        if (selectedGameIndex < 0) {
            ImGui::EndDisabled();
        }
    }
    else {
        // only loadable rows can be selected, so any selection is loadable
        if (selectedReplay.path.empty()) {
            ImGui::BeginDisabled();
        }
        if (ImGui::Button("Load Replay", btnSize)) {
            replayLaunch = selectedReplay;
            launchTraining = false;
            exit = true;
        }
        if (selectedReplay.path.empty()) {
            ImGui::EndDisabled();
        }
    }
}

static std::shared_ptr<CInputs> GetInputSystem(Util::Config::Node& config, SDL_Window* window)
{
    std::string selectedInputSystem = config["InputSystem"].ValueAs<std::string>();

    std::shared_ptr<CInputSystem> inputSystem;

    if (selectedInputSystem == "sdl")               { inputSystem = std::shared_ptr<CInputSystem>(new CSDLInputSystem(config, false));}
    else if (selectedInputSystem == "sdlgamepad")   { inputSystem = std::shared_ptr<CInputSystem>(new CSDLInputSystem(config, true)); }

#ifdef SUPERMODEL_WIN32
    else if (selectedInputSystem == "dinput")       { inputSystem = std::shared_ptr<CInputSystem>(new CDirectInputSystem(config, window, false, false));}
    else if (selectedInputSystem == "xinput")       { inputSystem = std::shared_ptr<CInputSystem>(new CDirectInputSystem(config, window, false, true)); }
    else if (selectedInputSystem == "rawinput")     { inputSystem = std::shared_ptr<CInputSystem>(new CDirectInputSystem(config, window, true, false)); }
#endif // SUPERMODEL_WIN32

    if (inputSystem) {
        auto inputs = std::shared_ptr<CInputs>(new CInputs(inputSystem));
        inputs->Initialize();
        inputs->LoadFromConfig(config);

        int x, y, w, h;
        SDL_GetWindowPosition(window, &x, &y);
        SDL_GL_GetDrawableSize(window, &w, &h);

        inputSystem->SetDisplayGeom(x, y, w, h);
        return inputs;
    }

    return nullptr;
}

static void DrawInputSystemError(const Util::Config::Node& config)
{
    ImGui::TextWrapped("Input system \"%s\" is not available on this platform. Choose another one under Core > InputSystem.",
        config["InputSystem"].ValueAs<std::string>().c_str());
}

// State of the joystick calibration dialog, kept across frames
struct CalibrationState
{
    static constexpr Uint32 SampleTimeMs = 3000; // how long each step samples the axis (same as console calibration)

    std::shared_ptr<CInputs> inputs; // own input system, alive while the dialog is open
    int joyNum = 0;
    int axisNum = -1;
    int step = -1;                   // -1 = choosing joystick and axis, 0-2 = calibration steps, 3 = result
    bool sampling = false;
    Uint32 sampleStart = 0;
    int minVal = 0;                  // range seen while sampling the current step
    int maxVal = 0;
    int posVal = 0;
    int negVal = 0;
    int offVal = 0;
    unsigned deadZone = 0;
    bool valid = false;

    void Reset() { *this = CalibrationState(); }

    // back to choosing an axis, keeping the input system and joystick
    void Restart()
    {
        axisNum = -1;
        step = -1;
        sampling = false;
    }
};

static void AxisValueBar(int value)
{
    float fraction = (value - DEFAULT_JOY_AXISMINVAL) / float(DEFAULT_JOY_AXISMAXVAL - DEFAULT_JOY_AXISMINVAL);
    char text[16];
    std::snprintf(text, sizeof(text), "%d", value);
    ImGui::ProgressBar(fraction, ImVec2(-1.0f, 0.0f), text);
}

// Stores the input system settings to config. Storing replaces values of a different type (numbers read from the INI file are text),
// which drops the value ranges the controls are built from, so they are put back afterwards.
static void StoreInputsToConfig(CInputs& inputs, Util::Config::Node& config)
{
    std::map<std::string, std::shared_ptr<Util::ValueRange>> ranges;
    for (auto& n : config) {
        if (n.IsLeaf() && n.Exists() && n.GetValue()->GetValueRange()) {
            ranges[n.Key()] = n.GetValue()->GetValueRange();
        }
    }

    inputs.StoreToConfig(&config);

    for (auto& r : ranges) {
        auto val = config[r.first].GetValue();
        if (val && !val->GetValueRange()) {
            val->SetValueRange(r.second);
        }
    }
}

// Same procedure as the console calibration (CInputs::CalibrateJoysticks), but without blocking the GUI
static void DrawCalibrationDialog(Util::Config::Node& config, CalibrationState& cal, bool openPopup)
{
    if (openPopup) {
        ImGui::OpenPopup("Joystick Calibration");
    }

    if (!ImGui::BeginPopupModal("Joystick Calibration", NULL, ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }

    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 35.0f); // the dialog sizes to its content, so give wrapped text a width

    bool close = false;
    auto system = cal.inputs ? cal.inputs->GetInputSystem() : nullptr;
    int numJoys = 0;
    const JoyDetails* joyDetails = nullptr;

    if (system) {
        system->Poll();
        numJoys = system->GetNumJoysticks();
        if (numJoys == ANY_JOYSTICK) {
            numJoys = 0;    // can't tell joysticks apart, so can't calibrate them
        }
        if (cal.joyNum >= numJoys || !system->GetJoyDetails(cal.joyNum)) {
            cal.Restart();  // joystick went away
            cal.joyNum = 0;
        }
        joyDetails = numJoys > 0 ? system->GetJoyDetails(cal.joyNum) : nullptr;
    }

    if (!system) {
        DrawInputSystemError(config);
        close = ImGui::Button("Close", ScaledSize(120, 0));
    }
    else if (!joyDetails) {
        ImGui::Text("No joysticks attached to calibrate.");
        close = ImGui::Button("Close", ScaledSize(120, 0));
    }
    else if (cal.step < 0) {

        // choose joystick and axis
        std::vector<const char*> joyNames;
        for (int i = 0; i < numJoys; i++) {
            auto details = system->GetJoyDetails(i);
            joyNames.emplace_back(details ? details->name : "?");
        }
        if (ImGui::Combo("Joystick", &cal.joyNum, joyNames.data(), (int)joyNames.size())) {
            cal.axisNum = -1;
        }

        ImGui::Text("Choose the axis to calibrate. Move the control to see which axis it is.");

        if (ImGui::BeginTable("Axes", 2, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) {
            ImGui::TableSetupColumn("Axis", ImGuiTableColumnFlags_WidthFixed, 150.0f * s_uiScale);
            ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthFixed, 300.0f * s_uiScale);
            for (int axisNum = 0; axisNum < NUM_JOY_AXES; axisNum++) {
                if (!joyDetails->hasAxis[axisNum]) {
                    continue;
                }
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                if (ImGui::Selectable(joyDetails->axisName[axisNum], cal.axisNum == axisNum, ImGuiSelectableFlags_SpanAllColumns)) {
                    cal.axisNum = axisNum;
                }
                ImGui::TableSetColumnIndex(1);
                AxisValueBar(system->GetRawJoyAxisValue(cal.joyNum, axisNum));
            }
            ImGui::EndTable();
        }

        ImGui::BeginDisabled(cal.axisNum < 0);
        if (ImGui::Button("Calibrate", ScaledSize(120, 0))) {
            cal.step = 0;
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        close = ImGui::Button("Close", ScaledSize(120, 0));
    }
    else if (cal.step < 3) {

        int value = system->GetRawJoyAxisValue(cal.joyNum, cal.axisNum);

        ImGui::Text("Calibrating %s of joystick '%s'", joyDetails->axisName[cal.axisNum], joyDetails->name);
        ImGui::Separator();
        ImGui::Text("Step %d of 3:", cal.step + 1);
        ImGui::TextUnformatted(CInputSystem::GetJoystickAxisCalibrationInstructions(cal.axisNum, cal.step).c_str());
        AxisValueBar(value);

        if (cal.sampling) {
            cal.minVal = (std::min)(cal.minVal, value);
            cal.maxVal = (std::max)(cal.maxVal, value);

            Uint32 elapsed = SDL_GetTicks() - cal.sampleStart;
            ImGui::ProgressBar((std::min)(1.0f, elapsed / float(CalibrationState::SampleTimeMs)), ImVec2(-1.0f, 0.0f), "Calibrating, keep holding...");

            if (elapsed >= CalibrationState::SampleTimeMs) {
                cal.sampling = false;
                switch (cal.step) {
                case 0: cal.posVal = (std::abs(cal.maxVal) >= std::abs(cal.minVal) ? cal.maxVal : cal.minVal); break;
                case 1: cal.negVal = (std::abs(cal.minVal) >= std::abs(cal.maxVal) ? cal.minVal : cal.maxVal); break;
                case 2: cal.valid = CInputSystem::CalculateJoystickAxisCalibration(cal.posVal, cal.negVal, cal.minVal, cal.maxVal, cal.offVal, cal.deadZone); break;
                }
                cal.step++;
            }
        }
        else {
            ImGui::NewLine();
            if (ImGui::Button("Start", ScaledSize(120, 0))) {
                cal.sampling = true;
                cal.sampleStart = SDL_GetTicks();
                cal.minVal = value;
                cal.maxVal = value;
            }
            ImGui::SameLine();
        }

        if (ImGui::Button("Cancel", ScaledSize(120, 0))) {
            cal.Restart();
        }
    }
    else if (cal.valid) {

        ImGui::Text("Calibrated axis settings:");
        ImGui::Text(" Min value        = %d", cal.negVal);
        ImGui::Text(" Center/off value = %d", cal.offVal);
        ImGui::Text(" Max value        = %d", cal.posVal);
        ImGui::Text(" Dead zone        = %u %%", cal.deadZone);
        ImGui::Separator();

        if (ImGui::Button("Accept", ScaledSize(120, 0))) {
            system->SetJoystickAxisCalibration(cal.joyNum, cal.axisNum, cal.negVal, cal.offVal, cal.posVal, cal.deadZone);
            StoreInputsToConfig(*cal.inputs, config);
            cal.Restart();
        }
        ImGui::SameLine();
        if (ImGui::Button("Discard", ScaledSize(120, 0))) {
            cal.Restart();
        }
    }
    else {

        ImGui::TextWrapped("There was a problem calibrating the axis. This may be because the steps were not followed correctly or the joystick is sending invalid data.");
        if (ImGui::Button("Try again", ScaledSize(120, 0))) {
            cal.step = 0;
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ScaledSize(120, 0))) {
            cal.Restart();
        }
    }

    if (close) {
        ImGui::CloseCurrentPopup();
    }

    ImGui::PopTextWrapPos();
    ImGui::EndPopup();

    if (close) {
        cal.Reset();    // releases the input system
    }
}

static Game GetGame(const std::map<std::string, Game>& games, int selectedGameIndex)
{
    if (selectedGameIndex >= 0) {

        int index = 0;
        for (const auto& g : games) {
            if (index == selectedGameIndex) {
                return g.second;
            }
            index++;
        }
    }

    return {};
}

static int GetGameIndex(const std::map<std::string, Game>& games, const std::string& gameName)
{
    int index = 0;
    for (const auto& g : games) {
        if (g.second.name == gameName) {
            return index;
        }
        index++;
    }
    return -1;
}

// parse iso8601 utc timestamp from replay filename (colons replaced by underscores)
static std::time_t ParseReplayTimestamp(const std::string& ts)
{
    std::tm tm = {};
    if (sscanf(ts.c_str(), "%d-%d-%dT%d_%d_%d",
            &tm.tm_year, &tm.tm_mon, &tm.tm_mday,
            &tm.tm_hour, &tm.tm_min, &tm.tm_sec) != 6)
        return -1;
    tm.tm_year -= 1900;
    tm.tm_mon -= 1;
    tm.tm_isdst = 0;
#ifdef _WIN32
    return _mkgmtime(&tm);
#else
    return timegm(&tm);
#endif
}

static std::time_t ParseReplayFilenameTimestamp(const std::string& stem, size_t& gameNameLen)
{
    size_t pos = 0;
    while ((pos = stem.find('_', pos)) != std::string::npos) {
        const std::time_t t = ParseReplayTimestamp(stem.substr(pos + 1));
        if (t != -1) {
            // the game name ends before whole separator underscore run ("_" or "__")
            gameNameLen = pos;
            while (gameNameLen > 0 && stem[gameNameLen - 1] == '_') {
                gameNameLen--;
            }
            return t;
        }
        pos++;
    }
    return -1;
}

static std::time_t FileTimeToTimeT(const std::filesystem::file_time_type& ftime)
{
    return std::time_t(std::chrono::duration_cast<std::chrono::seconds>(ftime.time_since_epoch()).count());
}

// player names from lobby file names "<game>__<timestamp>__<p1>__<p2>__";
static bool ParseReplayFilenamePlayers(const std::string& stem, size_t gameNameLen, std::string& player1, std::string& player2)
{
    if (gameNameLen == std::string::npos) {
        return false;   // no timestamp found, not a lobby file name
    }

    // remainder after separator underscores "<timestamp>__<p1>__<p2>__"
    size_t sepEnd = gameNameLen;
    while (sepEnd < stem.size() && stem[sepEnd] == '_') {
        sepEnd++;
    }
    const std::string rest = stem.substr(sepEnd);
    std::vector<std::string> parts;
    size_t start = 0;
    for (;;) {
        const size_t end = rest.find("__", start);
        parts.push_back(rest.substr(start, end == std::string::npos ? std::string::npos : end - start));
        if (end == std::string::npos) {
            break;
        }
        start = end + 2;
    }

    // parts: [timestamp, player 1, player 2, (trailing empty)]
    if (parts.size() < 2 || ParseReplayTimestamp(parts[0]) == -1) {
        return false;
    }

    auto name = [](std::string s) {
        std::replace(s.begin(), s.end(), '_', ' ');
        return s;
    };
    const std::string p1 = name(parts[1]);
    const std::string p2 = parts.size() > 2 ? name(parts[2]) : "";

    if (p1.empty() && p2.empty()) {
        return false;
    }

    player1 = p1;
    player2 = p2;
    return true;
}

struct ReplayEntry
{
    std::string path;
    std::string gameName; // game name from replay header, else filename
    std::string player1;
    std::string player2;
    std::time_t timestamp = -1; // recording time from filename, else file modification time
    uint32_t frameCount = 0;
};

struct ReplayMetaCacheEntry
{
    Dojo::Replay::ReplayHeader header;
    uint32_t frameCount = 0;
    std::uintmax_t fileSize = 0;
    std::filesystem::file_time_type mtime{};
};
static std::map<std::string, ReplayMetaCacheEntry> s_replayMetaCache;

static ReplayEntry LoadReplayEntry(const std::string& path, const std::string& stem)
{
    ReplayEntry entry;
    entry.path = path;

    size_t gameNameLen = std::string::npos;
    entry.timestamp = ParseReplayFilenameTimestamp(stem, gameNameLen);
    if (gameNameLen != std::string::npos) {
        entry.gameName = stem.substr(0, gameNameLen);
    }

    std::error_code ecSize, ecMtime;
    const auto fileSize = std::filesystem::file_size(path, ecSize);
    const auto mtime = std::filesystem::last_write_time(path, ecMtime);
    if (entry.timestamp == -1 && !ecMtime) {
        entry.timestamp = FileTimeToTimeT(mtime);
    }

    // full frame count pass runs once per file, not once per GUI frame
    auto& meta = s_replayMetaCache[path];
    if (meta.fileSize != fileSize || meta.mtime != mtime) {
        meta.header = Dojo::Replay::ReadReplayHeader(path);
        meta.frameCount = Dojo::Replay::GetReplayFrameCount(path);
        meta.fileSize = fileSize;
        meta.mtime = mtime;
    }

    entry.frameCount = meta.frameCount;
    if (meta.header.valid) {
        entry.gameName = meta.header.game_name;
    }

    // lobby file names carry the players if any player present
    // when neither present, replay header used
    std::string fileNamePlayer1, fileNamePlayer2;
    if (ParseReplayFilenamePlayers(stem, gameNameLen, fileNamePlayer1, fileNamePlayer2)) {
        entry.player1 = fileNamePlayer1;
        entry.player2 = fileNamePlayer2;
    }
    else if (meta.header.valid) {
        entry.player1 = meta.header.player1;
        entry.player2 = meta.header.player2;
    }
    else {
        entry.player1 = "Player1";
        entry.player2 = "Player2";
    }

    if (entry.gameName.empty()) {
        entry.gameName = stem;   // unparsable file name: use all of it
    }

    return entry;
}

// scan the replays directory for *.supr files, newest first
// absent directory returns empty list
static std::vector<ReplayEntry> ScanReplays()
{
    std::vector<ReplayEntry> replays;
    const std::string dir = FileSystemPath::GetPath(FileSystemPath::Replays);

    std::error_code ec;
    for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code ec2;
        if (!it->is_regular_file(ec2) || ec2) {
            continue;
        }
        if (ToLowerStr(it->path().extension().string()) != ".supr") {
            continue;
        }
        replays.emplace_back(LoadReplayEntry(it->path().string(), it->path().stem().string()));
    }

    std::sort(replays.begin(), replays.end(),
        [](const ReplayEntry& a, const ReplayEntry& b) { return a.timestamp > b.timestamp; });

    return replays;
}

static std::string FormatReplayDuration(uint32_t frameCount, float fps)
{
    const uint32_t secs = uint32_t(frameCount / fps);
    char buf[16];
    if (secs >= 3600) {
        std::snprintf(buf, sizeof(buf), "%u:%02u:%02u", secs / 3600, (secs / 60) % 60, secs % 60);
    }
    else {
        std::snprintf(buf, sizeof(buf), "%u:%02u", secs / 60, secs % 60);
    }
    return buf;
}

static void DrawReplaysTable(const ImGuiTextFilter& filter, const Util::Config::Node& config, const std::map<std::string, Game>& games, const std::set<std::string>& romZipBases, int& selectedGameIndex, ReplaySelection& selectedReplay, ReplaySelection& replayLaunch, bool& exit)
{
    const std::vector<ReplayEntry> replays = ScanReplays();

    // forget a selection whose file is no longer there
    if (!selectedReplay.path.empty()) {
        bool selectionStillThere = false;
        for (const auto& r : replays) {
            if (r.path == selectedReplay.path) {
                selectionStillThere = true;
                break;
            }
        }
        if (!selectionStillThere) {
            selectedReplay = {};
        }
    }

    static float s_replayTableColWidths[6];
    static std::vector<std::string> s_sizedReplayPaths;
    if (s_sizedReplayPaths.size() != replays.size() || !std::equal(s_sizedReplayPaths.begin(), s_sizedReplayPaths.end(), replays.begin(), replays.end(),
        [](const std::string& p, const ReplayEntry& r) { return p == r.path; }))
    {
        s_sizedReplayPaths.clear();
        for (const auto& r : replays) {
            s_sizedReplayPaths.push_back(r.path);
        }
        s_replayTableColWidths[0] = ImGui::CalcTextSize("Date").x;
        s_replayTableColWidths[1] = ImGui::CalcTextSize("Game Title").x;
        s_replayTableColWidths[2] = ImGui::CalcTextSize("Rom Name").x;
        s_replayTableColWidths[3] = ImGui::CalcTextSize("Player 1").x;
        s_replayTableColWidths[4] = ImGui::CalcTextSize("Player 2").x;
        s_replayTableColWidths[5] = std::max(ImGui::CalcTextSize("Duration").x, ImGui::CalcTextSize("0:00:00").x);
        for (const auto& r : replays) {
            const std::string title = games.count(r.gameName) ? games.at(r.gameName).title : r.gameName;
            const float cellWidths[5] = {
                ImGui::CalcTextSize("0000-00-00 00:00:00").x,
                ImGui::CalcTextSize(title.c_str()).x,
                ImGui::CalcTextSize(r.gameName.c_str()).x,
                ImGui::CalcTextSize(r.player1.c_str()).x,
                ImGui::CalcTextSize(r.player2.c_str()).x
            };
            for (int i = 0; i < 5; i++) {
                s_replayTableColWidths[i] = std::max(s_replayTableColWidths[i], cellWidths[i]);
            }
        }
    }

    if (ImGui::BeginTable("ReplaysList", 6, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit))
    {
        ImGui::TableSetupColumn("Date", ImGuiTableColumnFlags_WidthFixed, s_replayTableColWidths[0]);
        ImGui::TableSetupColumn("Game Title", ImGuiTableColumnFlags_WidthFixed, s_replayTableColWidths[1]);
        ImGui::TableSetupColumn("Rom Name", ImGuiTableColumnFlags_WidthFixed, s_replayTableColWidths[2]);
        ImGui::TableSetupColumn("Player 1", ImGuiTableColumnFlags_WidthStretch, s_replayTableColWidths[3]);
        ImGui::TableSetupColumn("Player 2", ImGuiTableColumnFlags_WidthStretch, s_replayTableColWidths[4]);
        ImGui::TableSetupColumn("Duration", ImGuiTableColumnFlags_WidthFixed, s_replayTableColWidths[5]);
        ImGui::TableHeadersRow();

        // durations follow current RefreshRate setting, falls back to original hardware rate
        float fps = std::fabs(config["RefreshRate"].ValueAs<float>());
        if (fps <= 0.0f) {
            fps = 57.524f;
        }

        for (const auto& r : replays) {
            const std::string title = games.count(r.gameName) ? games.at(r.gameName).title : r.gameName;
            std::string replaySearchStr = title + " " + r.gameName + " " + r.player1 + " " + r.player2;
            if (!filter.PassFilter(replaySearchStr.c_str())) {
                continue;
            }

            const bool loadable = games.count(r.gameName) > 0 && romZipBases.count(ToLowerStr(r.gameName)) > 0;

            ImGui::TableNextRow();

            ImGui::PushID(r.path.c_str());

            if (!loadable) {
                // grey out the row and make it non-interactive, the name stays readable
                ImGui::BeginDisabled();
            }

            ImGui::TableSetColumnIndex(0);
            const std::tm* ptm = std::localtime(&r.timestamp);
            if (ptm) {
                char dateBuf[32];
                std::strftime(dateBuf, sizeof(dateBuf), "%Y-%m-%d %H:%M:%S", ptm);
                ImGui::TextUnformatted(dateBuf);
            }
            else {
                ImGui::TextUnformatted("-");
            }

            ImGui::TableSetColumnIndex(1);
            ImGui::Text("%s", title.c_str());

            ImGui::TableSetColumnIndex(2);
            if (ImGui::Selectable(r.gameName.c_str(), selectedReplay.path == r.path, ImGuiSelectableFlags_SpanAllColumns)) {
                selectedReplay.path = r.path;
                selectedReplay.gameName = r.gameName;
                if (loadable) {
                    // the Key bindings tab shows the replay's game
                    selectedGameIndex = GetGameIndex(games, r.gameName);
                }
            }

            if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) {
                replayLaunch = selectedReplay;
                exit = true;
            }

            ImGui::TableSetColumnIndex(3);
            ImGui::Text("%s", r.player1.c_str());
            ImGui::TableSetColumnIndex(4);
            ImGui::Text("%s", r.player2.c_str());
            ImGui::TableSetColumnIndex(5);
            ImGui::Text("%s", FormatReplayDuration(r.frameCount, fps).c_str());

            ImGui::PopID();

            if (!loadable) {
                ImGui::EndDisabled();
            }
        }

        ImGui::EndTable();
    }
}

static void GUI(const ImGuiIO& io, Util::Config::Node& config, const std::map<std::string, Game>& games, const std::set<std::string>& ownedZips, const std::set<std::string>& romZipBases, int& selectedGameIndex, bool& exit, bool& launchTraining, bool& saveSettings, ReplaySelection& selectedReplay, ReplaySelection& replayLaunch, SDL_Window* window, std::shared_ptr<CInputs>& inputs, KeyBindState& kb, CalibrationState& cal, bool closeRequested, bool& exitPromptOpen, bool& saveNow)
{
    ImVec4 clear_color = ImVec4(0.0f, 0.5f, 192/255.f, 1.00f);

    // Start the Dear ImGui frame
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplSDL2_NewFrame();
    ImGui::NewFrame();

    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);

    ImGui::Begin("Custom Window", nullptr, ImGuiWindowFlags_NoTitleBar); // Explicitly set a window name

    ImGui::PushItemWidth(ImGui::GetWindowSize().x - 20.0f);
    static ImGuiTextFilter filter;

    if (!ImGui::IsAnyItemActive() && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId))
        ImGui::SetKeyboardFocusHere();

    filter.Draw("   ");
    ImGui::PopItemWidth();

    // games and replays tabs; the filter box above applies to the active tab
    bool gamesTabActive = true;
    if (ImGui::BeginTabBar("GameReplayTabs", 0))
    {
        if (ImGui::BeginTabItem("Games"))
        {
            ImGui::BeginChild("GamesRegion", ScaledSize(0.0f, 200.0f), true, ImGuiWindowFlags_HorizontalScrollbar);

        // Column widths are static: measured once over all games (owned and unowned),
        // so hidden or filtered rows cannot shrink the table layout
        static float s_gameTableColWidths[5];
        static const std::map<std::string, Game>* s_sizedGames = nullptr;
        if (s_sizedGames != &games)
        {
            s_sizedGames = &games;
            s_gameTableColWidths[0] = ImGui::CalcTextSize("Title").x;
            s_gameTableColWidths[1] = ImGui::CalcTextSize("Rom Name").x;
            s_gameTableColWidths[2] = ImGui::CalcTextSize("Version").x;
            s_gameTableColWidths[3] = ImGui::CalcTextSize("Year").x;
            s_gameTableColWidths[4] = ImGui::CalcTextSize("Hardware").x;
            for (const auto& g : games)
            {
                const float cellWidths[5] = {
                    ImGui::CalcTextSize(g.second.title.c_str()).x,
                    ImGui::CalcTextSize(g.second.name.c_str()).x,
                    ImGui::CalcTextSize(g.second.version.c_str()).x,
                    ImGui::CalcTextSize(std::to_string(g.second.year).c_str()).x,
                    ImGui::CalcTextSize(Game::SteppingName(g.second.stepping)).x
                };
                for (int i = 0; i < 5; i++) {
                    s_gameTableColWidths[i] = std::max(s_gameTableColWidths[i], cellWidths[i]);
                }
            }
        }

        if (ImGui::BeginTable("GamesList", 5, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit))
        {
            // fixed widths: init width is honored because the table is not resizable
            ImGui::TableSetupColumn("Title", ImGuiTableColumnFlags_WidthFixed, s_gameTableColWidths[0]);
            ImGui::TableSetupColumn("Rom Name", ImGuiTableColumnFlags_WidthFixed, s_gameTableColWidths[1]);
            ImGui::TableSetupColumn("Version", ImGuiTableColumnFlags_WidthFixed, s_gameTableColWidths[2]);
            ImGui::TableSetupColumn("Year", ImGuiTableColumnFlags_WidthFixed, s_gameTableColWidths[3]);
            ImGui::TableSetupColumn("Hardware", ImGuiTableColumnFlags_WidthFixed, s_gameTableColWidths[4]);

            ImGui::TableHeadersRow();

            int row = 0;
            for (const auto& g : games) {

                std::string gameSearchStr = g.second.title + " " + g.second.name;
                if (!filter.PassFilter(gameSearchStr.c_str())) {
                    row++;
                    continue;
                }

                const bool owned = ownedZips.count(ToLowerStr(g.second.name)) > 0;

                // row must always advance, GetGame() / GetRomPath() index the full games map
                if (!owned && s_hideUnownedGames) {
                    row++;
                    continue;
                }

                ImGui::TableNextRow();

                if (!owned) {
                    // grey out the row and make it non-interactive, the name stays readable
                    ImGui::BeginDisabled();
                }

                ImGui::TableSetColumnIndex(0);
                ImGui::Text("%s", g.second.title.c_str());
                ImGui::TableSetColumnIndex(1);
                if (ImGui::Selectable(g.second.name.c_str(), selectedGameIndex == row, ImGuiSelectableFlags_SpanAllColumns)) {
                    selectedGameIndex = row;
                }

                if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) {
                    exit = true;
                }

                ImGui::TableSetColumnIndex(2);
                ImGui::Text("%s", g.second.version.c_str());
                ImGui::TableSetColumnIndex(3);
                ImGui::Text("%d", g.second.year);
                ImGui::TableSetColumnIndex(4);
                ImGui::Text("%s", Game::SteppingName(g.second.stepping));

                if (!owned) {
                    ImGui::EndDisabled();
                }

                row++;
            }

            ImGui::EndTable();
        }

            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Replays"))
        {
            gamesTabActive = false;
            ImGui::BeginChild("ReplaysRegion", ScaledSize(0.0f, 200.0f), true, ImGuiWindowFlags_HorizontalScrollbar);
            DrawReplaysTable(filter, config, games, romZipBases, selectedGameIndex, selectedReplay, replayLaunch, exit);
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }

    // draw button options
    DrawButtonOptions(selectedGameIndex, exit, launchTraining, gamesTabActive, selectedReplay, replayLaunch);

    // Load Defaults, Save Settings and Exit
    ImGui::SameLine();
    const ImVec2 saveBtnSize = ScaledSize(140.0f, 0.0f);
    const float itemSpacing = ImGui::GetStyle().ItemSpacing.x;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - saveBtnSize.x * 3.0f - itemSpacing * 2.0f);
    if (ImGui::Button("Load Defaults", saveBtnSize)) {
        ImGui::OpenPopup("Confirm Load");
    }
    ImGui::SameLine();
    if (ImGui::Button("Save Settings", saveBtnSize)) {
        saveNow = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("Exit", saveBtnSize) || closeRequested) {
        // ImGui::OpenPopup("Save On Exit");
        selectedGameIndex = -1;
        saveSettings = false;
        exit = true;
    }

    if (ImGui::BeginPopupModal("Confirm Load", NULL, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Are you sure you want to load defaults?");
        ImGui::Separator();
        if (ImGui::Button("Yes", ScaledSize(120, 0))) {
            // keep user set ROM directory; only fall back to default when empty
            std::string romDirectory = config["ROMDirectory"].ValueAs<std::string>();
            config = DefaultConfig();
            if (!romDirectory.empty()) {
                config.Set<std::string>("ROMDirectory", romDirectory, "Core", "", "");
            }
            inputs = nullptr; // rebuilt from the defaults when Key bindings is next shown
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ScaledSize(120, 0))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    exitPromptOpen = ImGui::BeginPopupModal("Save On Exit", NULL, ImGuiWindowFlags_AlwaysAutoResize);
    if (exitPromptOpen) {
        ImGui::Text("Save settings upon exit?");
        ImGui::Separator();
        if (ImGui::Button("Yes", ScaledSize(120, 0))) {
            selectedGameIndex = -1;
            saveSettings = true;
            exit = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("No", ScaledSize(120, 0))) {
            selectedGameIndex = -1;
            saveSettings = false;
            exit = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    // draw the tabbed options
    ImGui::PushItemWidth(ImGui::GetWindowSize().x * 0.5f);
    if (ImGui::BeginTabBar("MyTabBar", ImGuiTabBarFlags_FittingPolicyResizeDown)) {
        if (ImGui::BeginTabItem("Core")) {
            // internal scrolling region, same as the game list
            ImGui::BeginChild("CoreSettings", ImGui::GetContentRegionAvail(), true, ImGuiWindowFlags_HorizontalScrollbar);
            UpdateTempValues(config, "Core", true);
            CreateControls(config, "Core");
            UpdateTempValues(config, "Core", false);
            ImGui::EndChild();
            ImGui::EndTabItem();
            inputs = nullptr;
        }
        if (ImGui::BeginTabItem("Video")) {
            ImGui::BeginChild("VideoSettings", ImGui::GetContentRegionAvail(), true, ImGuiWindowFlags_HorizontalScrollbar);
            UpdateTempValues(config, "Video", true);
            CreateControls(config, "Video");
            UpdateTempValues(config, "Video", false);
            ImGui::EndChild();
            ImGui::EndTabItem();
            inputs = nullptr;
        }
        if (ImGui::BeginTabItem("Audio")) {
            ImGui::BeginChild("AudioSettings", ImGui::GetContentRegionAvail(), true, ImGuiWindowFlags_HorizontalScrollbar);
            UpdateTempValues(config, "Sound", true);
            CreateControls(config, "Sound");
            UpdateTempValues(config, "Sound", false);
            ImGui::EndChild();
            ImGui::EndTabItem();
            inputs = nullptr;
        }
        if (ImGui::BeginTabItem("Networking")) {
            ImGui::BeginChild("NetworkSettings", ImGui::GetContentRegionAvail(), true, ImGuiWindowFlags_HorizontalScrollbar);
            UpdateTempValues(config, "Network", true);
            CreateControls(config, "Network");
            UpdateTempValues(config, "Network", false);
            ImGui::EndChild();
            ImGui::EndTabItem();
            inputs = nullptr;
        }
        if (ImGui::BeginTabItem("Misc")) {
            ImGui::BeginChild("MiscSettings", ImGui::GetContentRegionAvail(), true, ImGuiWindowFlags_HorizontalScrollbar);
            UpdateTempValues(config, "Misc", true);
            CreateControls(config, "Misc");
            UpdateTempValues(config, "Misc", false);
            ImGui::EndChild();
            ImGui::EndTabItem();
            inputs = nullptr;
        }
        if (ImGui::BeginTabItem("ForceFeedback")) {
            ImGui::BeginChild("ForceFeedbackSettings", ImGui::GetContentRegionAvail(), true, ImGuiWindowFlags_HorizontalScrollbar);
            UpdateTempValues(config, "ForceFeedback", true);
            CreateControls(config, "ForceFeedback");
            UpdateTempValues(config, "ForceFeedback", false);
            ImGui::EndChild();
            ImGui::EndTabItem();
            inputs = nullptr;
        }
        if (ImGui::BeginTabItem("Sensitivity")) {
            ImGui::BeginChild("SensitivitySettings", ImGui::GetContentRegionAvail(), true, ImGuiWindowFlags_HorizontalScrollbar);
            UpdateTempValues(config, "Sensitivity", true);
            CreateControls(config, "Sensitivity");
            UpdateTempValues(config, "Sensitivity", false);
            bool openCalibration = false;
            if (ImGui::Button("Joystick calibration")) {
                cal.Reset();
                cal.inputs = GetInputSystem(config, window);
                if (cal.inputs) {
                    cal.inputs->GetInputSystem()->SetPollConsumesEvents(false); // the GUI's own event loop needs the events
                }
                openCalibration = true;
            }
            DrawCalibrationDialog(config, cal, openCalibration);
            ImGui::EndChild();
            ImGui::EndTabItem();
            inputs = nullptr;
        }
        if (ImGui::BeginTabItem("Key bindings")) {
            ImGui::BeginChild("KeyBindingsSettings", ImGui::GetContentRegionAvail(), true, ImGuiWindowFlags_HorizontalScrollbar);

            if (inputs == nullptr) {
                inputs = GetInputSystem(config, window);
            }

            if (inputs == nullptr) {
                DrawInputSystemError(config);
            }
            else if (ImGui::BeginTable("KeyTable", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) {

                auto inputList = inputs->GetGameInputs(GetGame(games,selectedGameIndex));

                ImGui::TableSetupColumn("Group");
                ImGui::TableSetupColumn("Action");
                ImGui::TableSetupColumn("Keys");
                ImGui::TableHeadersRow();

                AddKeys(config, kb, inputList);

                ImGui::EndTable();
            }

            ImGui::EndChild();

            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Dojo Key bindings")) {
            ImGui::BeginChild("DojoKeyBindingsSettings", ImGui::GetContentRegionAvail(), true, ImGuiWindowFlags_HorizontalScrollbar);

            if (inputs == nullptr) {
                inputs = GetInputSystem(config, window);
            }

            if (inputs == nullptr) {
                DrawInputSystemError(config);
            }
            else {
                AddDojoKeys(config, kb, *inputs);
            }

            ImGui::EndChild();
            ImGui::EndTabItem();
        }

        ImGui::EndTabBar();
    }
    ImGui::PopItemWidth();

    ImGui::End(); // Close the window


    // Rendering
    ImGui::Render();

    glViewport(0, 0, (int)io.DisplaySize.x, (int)io.DisplaySize.y);
    glClearColor(clear_color.x * clear_color.w, clear_color.y * clear_color.w, clear_color.z * clear_color.w, clear_color.w);
    glClear(GL_COLOR_BUFFER_BIT);
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}

static std::string GetRomPath(int selectedGame, const std::map<std::string, Game>& games, const std::string& romDirectory)
{
    if (selectedGame >= 0) {
        int index = 0;
        for (auto& g : games) {
            if (selectedGame == index) {
                return (std::filesystem::path(romDirectory) / (g.second.name + ".zip")).string();
            }
            index++;
        }
    }

    return {};  // no game
}

// Scale factor of the primary display, where the window opens (1 = 96 DPI). Windows only: a DPI aware build (per its manifest)
// works in physical pixels, an unaware one is told 96 DPI and gets scaled by Windows. Elsewhere SDL reports the
// monitor's physical DPI rather than the user's scaling preference.
float GetDPIScale()
{
#ifdef _WIN32
    float ddpi = 96.0f;
    if (SDL_GetDisplayDPI(0, &ddpi, nullptr, nullptr) != 0) {
        SDL_Log("Failed to get DPI: %s", SDL_GetError());
        return 1.0f;
    }
    return (std::max)(1.0f, ddpi / 96.0f);
#else
    return 1.0f;
#endif
}

void StyleColorsAM3Wave()
{
  ImVec4 *colors = ImGui::GetStyle().Colors;
  colors[ImGuiCol_Text] = ImVec4(0.00f, 0.00f, 0.00f, 1.00f);
  colors[ImGuiCol_TextDisabled] = ImVec4(0.60f, 0.60f, 0.60f, 1.00f);
  colors[ImGuiCol_WindowBg] = ImVec4(0.94f, 0.94f, 0.94f, 1.00f);
  colors[ImGuiCol_ChildBg] = ImVec4(0.00f, 0.00f, 0.00f, 0.00f);
  colors[ImGuiCol_PopupBg] = ImVec4(1.00f, 1.00f, 1.00f, 0.98f);
  colors[ImGuiCol_Border] = ImVec4(0.00f, 0.00f, 0.00f, 0.30f);
  colors[ImGuiCol_BorderShadow] = ImVec4(0.00f, 0.00f, 0.00f, 0.00f);
  colors[ImGuiCol_FrameBg] = ImVec4(1.00f, 1.00f, 1.00f, 1.00f);
  colors[ImGuiCol_FrameBgHovered] = ImVec4(0.26f, 0.59f, 0.98f, 0.40f);
  colors[ImGuiCol_FrameBgActive] = ImVec4(0.26f, 0.59f, 0.98f, 0.67f);
  colors[ImGuiCol_TitleBg] = ImVec4(0.96f, 0.96f, 0.96f, 1.00f);
  colors[ImGuiCol_TitleBgActive] = ImVec4(0.83f, 0.92f, 0.86f, 1.00f);
  colors[ImGuiCol_TitleBgCollapsed] = ImVec4(1.00f, 1.00f, 1.00f, 0.51f);
  colors[ImGuiCol_MenuBarBg] = ImVec4(0.86f, 0.86f, 0.86f, 1.00f);
  colors[ImGuiCol_ScrollbarBg] = ImVec4(0.98f, 0.98f, 0.98f, 0.53f);
  colors[ImGuiCol_ScrollbarGrab] = ImVec4(0.69f, 0.69f, 0.69f, 0.80f);
  colors[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.49f, 0.49f, 0.49f, 0.80f);
  colors[ImGuiCol_ScrollbarGrabActive] = ImVec4(0.49f, 0.49f, 0.49f, 1.00f);
  colors[ImGuiCol_CheckMark] = ImVec4(0.26f, 0.59f, 0.98f, 1.00f);
  colors[ImGuiCol_SliderGrab] = ImVec4(0.26f, 0.59f, 0.98f, 0.78f);
  colors[ImGuiCol_SliderGrabActive] = ImVec4(0.46f, 0.54f, 0.80f, 0.60f);
  colors[ImGuiCol_Button] = ImVec4(0.96f, 0.74f, 0.15f, 1.00f);
  colors[ImGuiCol_ButtonHovered] = ImVec4(0.95f, 0.20f, 0.20f, 1.00f);
  colors[ImGuiCol_ButtonActive] = ImVec4(0.10f, 0.49f, 0.22f, 1.00f);
  colors[ImGuiCol_Header] = ImVec4(0.26f, 0.59f, 0.98f, 0.31f);
  colors[ImGuiCol_HeaderHovered] = ImVec4(1.00f, 0.76f, 0.76f, 1.00f);
  colors[ImGuiCol_HeaderActive] = ImVec4(0.95f, 0.20f, 0.20f, 1.00f);
  colors[ImGuiCol_Separator] = ImVec4(0.39f, 0.39f, 0.39f, 0.62f);
  colors[ImGuiCol_SeparatorHovered] = ImVec4(0.14f, 0.44f, 0.80f, 0.78f);
  colors[ImGuiCol_SeparatorActive] = ImVec4(0.14f, 0.44f, 0.80f, 1.00f);
  colors[ImGuiCol_ResizeGrip] = ImVec4(0.35f, 0.35f, 0.35f, 0.17f);
  colors[ImGuiCol_ResizeGripHovered] = ImVec4(0.26f, 0.59f, 0.98f, 0.67f);
  colors[ImGuiCol_ResizeGripActive] = ImVec4(0.26f, 0.59f, 0.98f, 0.95f);
  colors[ImGuiCol_Tab] = ImVec4(0.84f, 0.87f, 0.92f, 1.00f);
  colors[ImGuiCol_TabHovered] = ImVec4(0.44f, 0.69f, 0.98f, 0.80f);
  colors[ImGuiCol_TabActive] = ImVec4(0.74f, 0.85f, 0.98f, 1.00f);
  colors[ImGuiCol_TabUnfocused] = ImVec4(0.92f, 0.93f, 0.94f, 0.99f);
  colors[ImGuiCol_TabUnfocusedActive] = ImVec4(0.74f, 0.82f, 0.91f, 1.00f);
  colors[ImGuiCol_PlotLines] = ImVec4(0.39f, 0.39f, 0.39f, 1.00f);
  colors[ImGuiCol_PlotLinesHovered] = ImVec4(1.00f, 0.43f, 0.35f, 1.00f);
  colors[ImGuiCol_PlotHistogram] = ImVec4(0.90f, 0.70f, 0.00f, 1.00f);
  colors[ImGuiCol_PlotHistogramHovered] = ImVec4(1.00f, 0.45f, 0.00f, 1.00f);
  colors[ImGuiCol_TableHeaderBg] = ImVec4(0.78f, 0.87f, 0.98f, 1.00f);
  colors[ImGuiCol_TableBorderStrong] = ImVec4(0.57f, 0.57f, 0.64f, 1.00f);
  colors[ImGuiCol_TableBorderLight] = ImVec4(0.68f, 0.68f, 0.74f, 1.00f);
  colors[ImGuiCol_TableRowBg] = ImVec4(0.00f, 0.00f, 0.00f, 0.00f);
  colors[ImGuiCol_TableRowBgAlt] = ImVec4(0.30f, 0.30f, 0.30f, 0.09f);
  colors[ImGuiCol_TextSelectedBg] = ImVec4(0.26f, 0.59f, 0.98f, 0.35f);
  colors[ImGuiCol_DragDropTarget] = ImVec4(0.26f, 0.59f, 0.98f, 0.95f);
  colors[ImGuiCol_NavHighlight] = ImVec4(0.26f, 0.59f, 0.98f, 0.80f);
  colors[ImGuiCol_NavWindowingHighlight] = ImVec4(0.70f, 0.70f, 0.70f, 0.70f);
  colors[ImGuiCol_NavWindowingDimBg] = ImVec4(0.20f, 0.20f, 0.20f, 0.20f);
  colors[ImGuiCol_ModalWindowDimBg] = ImVec4(0.20f, 0.20f, 0.20f, 0.35f);
}

std::vector<std::string> RunGUI(const std::string& configPath, const Util::Config::Node& fileConfig, bool& launchTraining, std::string& replayFile)
{
    launchTraining = false;
    replayFile.clear();

    // Our own copy of the complete config file. The GUI only ever edits the global
    // section but the game-specific sections are carried along so that they survive
    // being written back out.
    Util::Config::Node fullConfig = fileConfig;

    // The global section, merged over the defaults, is what the GUI operates on. The
    // merge is also what attaches the value ranges the controls are built from, so it
    // has to be done here: copying a node does not preserve them.
    Util::Config::Node config("Global");
    Util::Config::MergeINISections(&config, DefaultConfig(), fullConfig);

    // Initialize SDL
    if (SDL_Init(SDL_INIT_VIDEO) < 0) {
        std::cerr << "SDL could not initialize! Error: " << SDL_GetError() << std::endl;
        return {};
    }

    // Set OpenGL attributes
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);

    // Create window with graphics context
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
    SDL_WindowFlags window_flags = (SDL_WindowFlags)(SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI | SDL_WINDOW_INPUT_FOCUS);

    // Create SDL window
    s_uiScale = GetDPIScale();
    SDL_Window* window = SDL_CreateWindow("Supermodel Dojo", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, int(1024 * s_uiScale), int(600 * s_uiScale), window_flags);
    if (!window) {
        std::cerr << "Window could not be created! Error: " << SDL_GetError() << std::endl;
        SDL_Quit();
        return {};
    }

    // Create OpenGL context
    SDL_GLContext glContext = SDL_GL_CreateContext(window);
    if (!glContext) {
        std::cerr << "OpenGL context could not be created! Error: " << SDL_GetError() << std::endl;
        SDL_DestroyWindow(window);
        SDL_Quit();
        return {};
    }

    SDL_GL_MakeCurrent(window, glContext);
    SDL_GL_SetSwapInterval(1); // Enable vsync

    // Setup ImGui context
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;     // Enable Keyboard Controls
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;      // Enable Gamepad Controls

    static constexpr ImWchar ranges[] = {
      0x0020,
      0xFFFF, // All chars
      0,
    };
    io.Fonts->Clear();
    constexpr float fontSize = 17.f;
    io.Fonts->AddFontFromMemoryCompressedTTF(roboto_medium_compressed_data,
                                             roboto_medium_compressed_size,
                                             fontSize, nullptr, ranges);

    ImGui::GetIO().IniFilename = nullptr;                      // we don't need to save window positions between runs

    // Setup Dear ImGui style
    StyleColorsAM3Wave();
    //ImGui::StyleColorsLight();
    //ImGui::StyleColorsClassic();

    ImGuiStyle& style = ImGui::GetStyle();
    style.ScaleAllSizes(s_uiScale);
    style.FontScaleDpi = s_uiScale;

    // Setup Platform/Renderer backends
    ImGui_ImplSDL2_InitForOpenGL(window, glContext);
    ImGui_ImplOpenGL3_Init("#version 410");

    std::string xmlFile = config["GameXMLFile"].ValueAs<std::string>();
    GameLoader loader(xmlFile);
    auto& games = loader.GetGames();
    std::string scannedRomDirectory = config["ROMDirectory"].ValueAs<std::string>();
    std::set<std::string> ownedZips = ScanRomZips(scannedRomDirectory);
    std::set<std::string> romZipBases = ScanRomZipBaseNames(scannedRomDirectory);
    int selectedGame = -1;  // -1 means no selection
    ReplaySelection selectedReplay{};
    ReplaySelection replayLaunch{};
    std::vector<std::string> romFiles;
    std::string path;

    // Main loop
    std::shared_ptr<CInputs> inputs;
    bool saveSettings = true;
    bool running = true;
    bool saveNow = false;
    KeyBindState kb{};
    CalibrationState cal{};
    bool exitPromptOpen = false;
    bool exit = false;
    SDL_Event event{};

    auto saveSettingsToFile = [&]() {
        Util::Config::CopyINISection(&fullConfig, config);
        Util::Config::WriteINIFile(configPath, fullConfig, TimestampedConfigFileComment("Updated from GUI."));
    };

    while (running) {

        // Closing the window asks to save like Exit does; closing it again while asked exits without saving
        bool closeRequested = false;

        while (SDL_PollEvent(&event)) {

            ImGui_ImplSDL2_ProcessEvent(&event);

            if (event.type == SDL_QUIT) {
                if (exitPromptOpen) {
                    goto exitNoSave;
                }
                closeRequested = true;
            }
        }

        // Rescan only when the ROM directory setting changes.
        const std::string romDirectory = config["ROMDirectory"].ValueAs<std::string>();
        if (romDirectory != scannedRomDirectory) {
            scannedRomDirectory = romDirectory;
            ownedZips = ScanRomZips(scannedRomDirectory);
            romZipBases = ScanRomZipBaseNames(scannedRomDirectory);
            selectedGame = -1;
        }

        GUI(io, config, games, ownedZips, romZipBases, selectedGame, exit, launchTraining, saveSettings, selectedReplay, replayLaunch, window, inputs, kb, cal, closeRequested, exitPromptOpen, saveNow);

        if (saveNow) {
            saveNow = false;
            saveSettingsToFile();
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(5));

        SDL_GL_SwapWindow(window);

        if (exit) {
            break;
        }
    }

    if (!replayLaunch.path.empty()) {
        replayFile = replayLaunch.path;
        path = Dojo::Replay::ResolveReplayRom(replayLaunch.path, config["ROMDirectory"].ValueAs<std::string>());
        if (path.empty()) {
            path = (std::filesystem::path(config["ROMDirectory"].ValueAs<std::string>()) / (replayLaunch.gameName + ".zip")).string();
        }
        romFiles.emplace_back(path);
    }
    else {
        path = GetRomPath(selectedGame, games, config["ROMDirectory"].ValueAs<std::string>());
        if (!path.empty()) {
            romFiles.emplace_back(path);
        }
    }

    if (saveSettings) {
        saveSettingsToFile();
    }

exitNoSave:

    // Release the input systems while SDL is still up
    kb.Reset();
    cal.Reset();
    inputs = nullptr;

    // Cleanup resources
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext();

    SDL_GL_DeleteContext(glContext);
    SDL_DestroyWindow(window);
    SDL_Quit();

    return romFiles;
}
