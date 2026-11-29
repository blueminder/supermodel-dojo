#include "CommandMenu.h"

#include <cstdio>

#include <imgui.h>
#include "SDLIncludes.h"

#include "Gui.h"
#include "IconsFontAwesome6.h"
#include "Main.h"
#include "Model3/IEmulator.h"
#include "OSD/Audio.h"

enum class CommandMenuResult
{
  None,
  Resume,
  Exit
};

static CommandMenuHost s_host;

// menu geometry, multiplied by the DPI scale at draw time
static constexpr float MENU_WIDTH = 430.0f;
static constexpr float ROW_BUTTON_WIDTH = 160.0f;  // load/save row buttons
static constexpr float SLOT_BUTTON_WIDTH = 80.0f;  // slot picker button
static constexpr float BUTTON_WIDTH = 200.0f;      // main grid buttons
static constexpr float BUTTON_HEIGHT = 40.0f;
static constexpr float EXIT_FULL_WIDTH = 400.0f;    // exit button spanning both columns
static constexpr const char* SLOT_POPUP_WIDTH_TEXT = "Slot 8"; // width reference for the widest label

static bool s_open = false;
static CommandMenuResult s_result = CommandMenuResult::None;

static void UpdateMouse()
{
  int mx = 0, my = 0;
  const Uint32 buttons = SDL_GetMouseState(&mx, &my);
  ImGuiIO& io = ImGui::GetIO();
  io.AddMousePosEvent((float)mx, (float)my);
  io.AddMouseButtonEvent(0, (buttons & SDL_BUTTON_LMASK) != 0);
}

static void UpdateNav()
{
  ImGuiIO& io = ImGui::GetIO();

  const Uint8* keys = SDL_GetKeyboardState(nullptr);
  struct KeyMap { SDL_Scancode scancode; ImGuiKey key; };
  static constexpr KeyMap keyMaps[] = {
    { SDL_SCANCODE_LEFT,  ImGuiKey_LeftArrow },
    { SDL_SCANCODE_RIGHT, ImGuiKey_RightArrow },
    { SDL_SCANCODE_UP,    ImGuiKey_UpArrow },
    { SDL_SCANCODE_DOWN,  ImGuiKey_DownArrow },
    { SDL_SCANCODE_RETURN, ImGuiKey_Enter },
    { SDL_SCANCODE_KP_ENTER, ImGuiKey_KeypadEnter },
    { SDL_SCANCODE_SPACE, ImGuiKey_Space },
  };
  for (const KeyMap& k : keyMaps)
    io.AddKeyEvent(k.key, keys[k.scancode] != 0);

  // read the first connected game controller only
  int padIndex = -1;
  for (int i = 0; i < SDL_NumJoysticks() && padIndex < 0; i++)
    if (SDL_IsGameController(i))
      padIndex = i;

  if (padIndex >= 0)
  {
    if (SDL_GameController* pad = SDL_GameControllerOpen(padIndex))
    {
      struct PadMap { SDL_GameControllerButton button; ImGuiKey key; };
      static constexpr PadMap padMaps[] = {
        { SDL_CONTROLLER_BUTTON_DPAD_LEFT,  ImGuiKey_GamepadDpadLeft },
        { SDL_CONTROLLER_BUTTON_DPAD_RIGHT, ImGuiKey_GamepadDpadRight },
        { SDL_CONTROLLER_BUTTON_DPAD_UP,    ImGuiKey_GamepadDpadUp },
        { SDL_CONTROLLER_BUTTON_DPAD_DOWN,  ImGuiKey_GamepadDpadDown },
        { SDL_CONTROLLER_BUTTON_A,          ImGuiKey_GamepadFaceDown }, // activate
        { SDL_CONTROLLER_BUTTON_B,          ImGuiKey_GamepadFaceRight }, // cancel
      };
      for (const PadMap& b : padMaps)
        io.AddKeyEvent(b.key, SDL_GameControllerGetButton(pad, b.button) != 0);
    }
  }
}

void DrawCommandMenu()
{
  UpdateMouse();
  UpdateNav();

  const float scale = GetDPIScale();
  const ImVec2 display = ImGui::GetIO().DisplaySize;

  ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
  ImGui::SetNextWindowSize(display);
  constexpr ImGuiWindowFlags bgFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoMove |
                                       ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings |
                                       ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav |
                                       ImGuiWindowFlags_NoBackground;
  ImGui::SetNextWindowBgAlpha(0.5f);
  ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.0f, 0.0f, 0.0f, 1.0f));
  ImGui::Begin("##CommandMenuDim", nullptr, bgFlags);
  ImGui::End();
  ImGui::PopStyleColor();

  ImGui::SetNextWindowPos(ImVec2(display.x * 0.5f, display.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(ImVec2(MENU_WIDTH * scale, 0.0f));
  constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove |
                                     ImGuiWindowFlags_AlwaysAutoResize;
  ImGui::Begin("##CommandMenu", nullptr, flags);

  const ImVec2 btnSize(BUTTON_WIDTH * scale, BUTTON_HEIGHT * scale);
  int buttonCount = 0;
  ImGui::Columns(2, "CommandMenuButtons", false);

  if (ImGui::Button(ICON_FA_PLAY "  Resume", btnSize))
    s_result = CommandMenuResult::Resume;
  ImGui::NextColumn();
  buttonCount++;

  ImVec2 exitSize;
  if (buttonCount % 2 == 0)
  {
    ImGui::Columns(1, nullptr, false);
    const ImGuiStyle& style = ImGui::GetStyle();
    exitSize = ImVec2(EXIT_FULL_WIDTH * scale + style.ColumnsMinSpacing + style.FramePadding.x * 2 - 1, BUTTON_HEIGHT * scale);
  }
  else
  {
    exitSize = btnSize;
  }

  if (ImGui::Button(ICON_FA_DOOR_OPEN "  Exit", exitSize))
    s_result = CommandMenuResult::Exit;

  ImGui::Columns(1, nullptr, false);
  ImGui::End();
}

bool IsCommandMenuOpen()
{
  return s_open;
}

void SetCommandMenuOpen(bool open)
{
  s_open = open;
  if (open)
    s_result = CommandMenuResult::None;
}

void SetCommandMenuHost(const CommandMenuHost& host)
{
  s_host = host;
}

void RunCommandMenuFrame()
{
  if (s_host.emu == nullptr)
    return;

  const CommandMenuResult result = s_result;
  s_result = CommandMenuResult::None;
  switch (result)
  {
  case CommandMenuResult::None:
    break;
  case CommandMenuResult::Resume:
    s_host.setMenuOpen(false);
    break;
  case CommandMenuResult::Exit:
    *s_host.quit = true;
    break;
  }
}
