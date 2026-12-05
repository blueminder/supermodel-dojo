#include "CommandMenu.h"

#include <cstdio>
#include <iostream>

#include <imgui.h>
#include "SDLIncludes.h"

#include "Gui.h"
#include "Overlay.h"
#include "IconsFontAwesome6.h"
#include "kenney_icon_font.h"
#include "Dojo/Dojo.h"
#include "Main.h"
#include "Model3/IEmulator.h"
#include "OSD/Audio.h"

enum class CommandMenuResult
{
  None,
  Resume,
  Exit,
  LoadState,
  SaveState,
  ToggleClipRecord,
  Screenshot,
  TakeoverP1,
  TakeoverP2,
  LoadRecordSlots,
  SaveRecordSlots,
  ToggleLoop,
  SwitchPlayer
};

enum class CommandMenuSavestateMode { Enabled, LoadDisabled, Hidden };

static CommandMenuHost s_host;
static bool s_clipAllowed = true;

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
static CommandMenuSavestateMode s_savestateMode = CommandMenuSavestateMode::Enabled;
static unsigned s_slot = 0;
static bool s_slotChanged = false;
static bool s_clipRecording = false;
static bool s_takeover = false;
static bool s_training = false;
static bool s_loop = false;
static int s_controlPlayer = 0;
static unsigned s_recSlot = 0;
static bool s_recSlotChanged = false;

// popups flag a slot change; consume it once per frame
static bool ConsumeChanged(bool& changed)
{
  if (!changed)
    return false;
  changed = false;
  return true;
}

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

static void SlotSelectPopup(const char* popupId, unsigned& slot, bool& slotChanged)
{
  if (ImGui::BeginPopup(popupId))
  {
    for (int i = 0; i < 10; i++)
      if (ImGui::Selectable(std::to_string(i).c_str(), slot == (unsigned)i, 0,
                            ImVec2(ImGui::CalcTextSize(SLOT_POPUP_WIDTH_TEXT).x, 0)))
      {
        slot = (unsigned)i;
        slotChanged = true;
      }
    ImGui::EndPopup();
  }
}

static void PushToggleButtonColors(bool active)
{
  if (active)
  {
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.054f, 0.196f, 0.054f, 1.000f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.087f, 0.492f, 0.000f, 0.900f));
  }
  else
  {
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.492f, 0.101f, 0.000f, 1.000f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.706f, 0.145f, 0.000f, 1.000f));
  }
}

static void SlotRowButtons(float scale, const char* loadLabel, CommandMenuResult loadResult,
                           const char* slotIcon, const char* slotPopupId, unsigned& slot, bool& slotChanged,
                           const char* saveLabel, CommandMenuResult saveResult, bool loadDisabled = false)
{
  if (loadDisabled)
  {
    ImGui::BeginDisabled();
    ImGui::Button(loadLabel, ImVec2(ROW_BUTTON_WIDTH * scale, BUTTON_HEIGHT * scale));
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
      ImGui::SetTooltip("%s is disabled during session recording", loadLabel);
  }
  else if (ImGui::Button(loadLabel, ImVec2(ROW_BUTTON_WIDTH * scale, BUTTON_HEIGHT * scale)))
    s_result = loadResult;
  ImGui::SameLine();

  char slotLabel[48];
  snprintf(slotLabel, sizeof(slotLabel), "%s  %u##%s", slotIcon, slot, slotPopupId);
  if (ImGui::Button(slotLabel, ImVec2(SLOT_BUTTON_WIDTH * scale - ImGui::GetStyle().FramePadding.x, BUTTON_HEIGHT * scale)))
    ImGui::OpenPopup(slotPopupId);
  SlotSelectPopup(slotPopupId, slot, slotChanged);
  ImGui::SameLine();

  if (ImGui::Button(saveLabel, ImVec2(ROW_BUTTON_WIDTH * scale, BUTTON_HEIGHT * scale)))
    s_result = saveResult;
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

  if (s_savestateMode != CommandMenuSavestateMode::Hidden)
  {
    SlotRowButtons(scale, "Load State", CommandMenuResult::LoadState,
                   ICON_KI_SAVE, "slot_select_popup", s_slot, s_slotChanged,
                   "Save State", CommandMenuResult::SaveState,
                   s_savestateMode == CommandMenuSavestateMode::LoadDisabled);

    ImGui::Spacing();
  }

  if (s_training)
  {
    SlotRowButtons(scale, "Load Record Slots", CommandMenuResult::LoadRecordSlots,
                   ICON_KI_MOVIE, "rec_slot_select_popup", s_recSlot, s_recSlotChanged,
                   "Save Record Slots", CommandMenuResult::SaveRecordSlots);

    ImGui::Spacing();
  }

  const ImVec2 btnSize(BUTTON_WIDTH * scale, BUTTON_HEIGHT * scale);
  int buttonCount = 0;
  ImGui::Columns(2, "CommandMenuButtons", false);

  if (s_training)
  {
    PushToggleButtonColors(s_loop);
    char loopLabel[40];
    snprintf(loopLabel, sizeof(loopLabel), "%s  Playback Loop %s", s_loop ? ICON_KI_RELOAD : ICON_KI_ARROW_RIGHT, s_loop ? "On" : "Off");
    if (ImGui::Button(loopLabel, btnSize))
      s_result = CommandMenuResult::ToggleLoop;
    ImGui::PopStyleColor(2);
    ImGui::NextColumn();

    PushToggleButtonColors(true);
    char playerLabel[40];
    snprintf(playerLabel, sizeof(playerLabel), "%s  Control Player %d", s_controlPlayer == 0 ? ICON_KI_USER : ICON_KI_USERS, s_controlPlayer + 1);
    if (ImGui::Button(playerLabel, btnSize))
      s_result = CommandMenuResult::SwitchPlayer;
    ImGui::PopStyleColor(2);
    ImGui::NextColumn();
    buttonCount += 2;
  }

  if (s_takeover)
  {
    if (ImGui::Button(ICON_KI_USER "  Take Over P1", btnSize))
      s_result = CommandMenuResult::TakeoverP1;
    ImGui::NextColumn();

    if (ImGui::Button(ICON_KI_USERS "  Take Over P2", btnSize))
      s_result = CommandMenuResult::TakeoverP2;
    ImGui::NextColumn();
    buttonCount += 2;
  }

  if (s_clipAllowed)
  {
    PushToggleButtonColors(s_clipRecording);
    if (ImGui::Button(s_clipRecording ? ICON_KI_STOP "  Stop Recording" : ICON_KI_REC "  Start Recording", btnSize))
      s_result = CommandMenuResult::ToggleClipRecord;
    ImGui::PopStyleColor(2);
    ImGui::NextColumn();
    buttonCount++;
  }

  if (ImGui::Button(ICON_FA_CAMERA "  Screenshot", btnSize))
    s_result = CommandMenuResult::Screenshot;
  ImGui::NextColumn();
  buttonCount++;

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

bool IsCommandMenuClipAllowed()
{
  return s_clipAllowed;
}

void SetCommandMenuHost(const CommandMenuHost& host)
{
  s_host = host;
}

void ToggleClipRecord()
{
  std::string notice;
  if (!Dojo::record)
  {
    if (!*s_host.paused)
    {
      s_host.emu->PauseThreads();
      SetAudioEnabled(false);
    }

    // clip recording needs the same deterministic frame loop as playback
    s_host.emu->SetSingleThreadedMode();

    // Save game state
    SaveState(s_host.emu, true);

    Dojo::Init(
      ReplayGameName(s_host.emu->GetGame().name),
      true,
      Dojo::training,
      false,
      false,
      false,
      Dojo::transmitting,
      Dojo::Replay::clip_state);

    if (!*s_host.paused)
    {
      s_host.emu->ResumeThreads();
      SetAudioEnabled(true);
    }

    notice = "Clip Recording Started";
  }
  else
  {
    Dojo::record = false;
    Dojo::Replay::FinalizeRecording();
    notice = "Clip Recording Stopped";
  }
  std::cout << notice << std::endl;
}

static void ShowNoticeAndLog(const std::string& notice)
{
  std::cout << notice << std::endl;
  ShowNotice(notice);
}

void RunCommandMenuFrame()
{
  if (s_host.emu == nullptr)
    return;

  // savestates stay hidden during playback until a takeover overrides inputs
  const bool playbackUntouched = Dojo::playback && !Dojo::Replay::p1_override && !Dojo::Replay::p2_override;
  CommandMenuSavestateMode savestateMode = CommandMenuSavestateMode::Enabled;
  // during recording: saving stays available, loading would desync the replay
  if (playbackUntouched)
    savestateMode = CommandMenuSavestateMode::Hidden;
  else if (Dojo::record)
    savestateMode = CommandMenuSavestateMode::LoadDisabled;
  s_savestateMode = savestateMode;

  s_clipAllowed = !Dojo::netplay && !playbackUntouched;
  s_clipRecording = Dojo::record;

  if (s_host.saveSlot != nullptr)
  {
    if (ConsumeChanged(s_slotChanged))
      *s_host.saveSlot = s_slot;
    s_slot = *s_host.saveSlot;
  }

  s_takeover = Dojo::playback && !Dojo::training;
  s_training = Dojo::training;
  s_controlPlayer = Dojo::Training::record_player;
  s_loop = Dojo::Training::playback_loop;

  if (ConsumeChanged(s_recSlotChanged))
    Dojo::Training::record_file = s_recSlot;
  s_recSlot = Dojo::Training::record_file;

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
  case CommandMenuResult::LoadState:
    LoadState(s_host.emu);
#ifdef SUPERMODEL_DEBUGGER
    ResetDebugger();
#endif
    break;
  case CommandMenuResult::SaveState:
    SaveState(s_host.emu);
    break;
  case CommandMenuResult::ToggleClipRecord:
    ToggleClipRecord();
    break;
  case CommandMenuResult::Screenshot:
    RequestScreenshot();
    break;
  case CommandMenuResult::TakeoverP1:
    ShowNoticeAndLog(Dojo::Replay::Takeover(0));
    s_host.setMenuOpen(false);
    break;
  case CommandMenuResult::TakeoverP2:
    ShowNoticeAndLog(Dojo::Replay::Takeover(1));
    s_host.setMenuOpen(false);
    break;
  case CommandMenuResult::LoadRecordSlots:
    ShowNoticeAndLog(Dojo::Training::LoadRecordSlotsFile());
    break;
  case CommandMenuResult::SaveRecordSlots:
    ShowNoticeAndLog(Dojo::Training::SaveRecordSlotsFile());
    break;
  case CommandMenuResult::ToggleLoop:
    ShowNoticeAndLog(Dojo::Training::ToggleLoop());
    break;
  case CommandMenuResult::SwitchPlayer:
    ShowNoticeAndLog(Dojo::Training::TogglePlayerSwap());
    break;
  }
}
