#include "Overlay.h"
#include "CommandMenu.h"
#include "Gui.h"

#include "Dojo/Dojo.h"
#include "Main.h"

#include <cstdio>
#include <chrono>
#include <mutex>
#include <imgui.h>
#include <imgui_impl_sdl2.h>
#include <imgui_impl_opengl3.h>
#include "SDLIncludes.h"
#include "roboto_medium.h"
#include "kenney_icon_font.h"
#include "IconsFontAwesome6.h"
#include "font_awesome_6_compressed.h"

static std::string s_notice;
static std::chrono::steady_clock::time_point s_noticeTime;
static constexpr float s_noticeSeconds = 3.0f;

static SDL_Window* s_window = nullptr;

void ShowNotice(const std::string& notice)
{
  s_notice = notice;
  s_noticeTime = std::chrono::steady_clock::now();
}

void InitOverlay(SDL_Window* window)
{
  s_window = window;

  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  static constexpr ImWchar ranges[] = { 0x0020, 0xFFFF, 0 };
  io.Fonts->AddFontFromMemoryCompressedTTF(roboto_medium_compressed_data, roboto_medium_compressed_size, 20.0f, nullptr, ranges);
  static const ImWchar kiRanges[] = { ICON_MIN_KI, ICON_MAX_KI, 0 };
  ImFontConfig kiConfig;
  kiConfig.MergeMode = true;
  io.Fonts->AddFontFromMemoryCompressedTTF(kenney_icon_font_extended_compressed_data, kenney_icon_font_extended_compressed_size, 20.0f, &kiConfig, kiRanges);
  static const ImWchar faRanges[] = { ICON_MIN_FA, ICON_MAX_FA, 0 };
  ImFontConfig faConfig;
  faConfig.MergeMode = true;
  io.Fonts->AddFontFromMemoryCompressedTTF(font_awesome_6_compressed_data, font_awesome_6_compressed_size, 20.0f, &faConfig, faRanges);
  io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
  io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
  ImGui_ImplSDL2_InitForOpenGL(window, SDL_GL_GetCurrentContext());
  ImGui_ImplOpenGL3_Init(nullptr);
}

void ShutdownOverlay()
{
  ImGui_ImplOpenGL3_Shutdown();
  ImGui_ImplSDL2_Shutdown();
  ImGui::DestroyContext();
}

static void DrawFramePosition()
{
  char text[48];
  if (Dojo::playback && !Dojo::receiving && !Dojo::training)
    snprintf(text, sizeof(text), "%u / %u", Dojo::index, Dojo::Replay::final_frame + 1);
  else if (Dojo::receiving)
  {
    std::lock_guard<std::mutex> lock(Dojo::inputs_mtx);
    snprintf(text, sizeof(text), "%u / %u", Dojo::index, (uint32_t)Dojo::net_inputs[0].size());
  }
  else
    snprintf(text, sizeof(text), "%u", Dojo::index);

  const ImVec2 textSize = ImGui::CalcTextSize(text);
  const ImVec2 displaySize = ImGui::GetIO().DisplaySize;
  ImGui::SetNextWindowPos(ImVec2(displaySize.x - textSize.x - 10.0f, displaySize.y - textSize.y - 10.0f));
  ImGui::SetNextWindowBgAlpha(0.5f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);

  constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoMove |
                                     ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_AlwaysAutoResize |
                                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                                     ImGuiWindowFlags_NoNav;
  ImGui::Begin("##FramePosition", nullptr, flags);
  ImGui::TextUnformatted(text);
  ImGui::End();
  ImGui::PopStyleVar();
}

void DrawOverlay()
{
  if (!s_notice.empty() &&
      std::chrono::duration<float>(std::chrono::steady_clock::now() - s_noticeTime).count() >= s_noticeSeconds)
    s_notice.clear();

  const bool hasNotice = !s_notice.empty();
  const bool showFramePosition = Dojo::playback || (Dojo::training && EmulatorPaused());

  if (!hasNotice && !IsCommandMenuOpen() && !showFramePosition)
    return;

  ImGui_ImplOpenGL3_NewFrame();
  ImGui_ImplSDL2_NewFrame();
  ImGui::NewFrame();

  if (showFramePosition)
    DrawFramePosition();

  if (hasNotice)
  {
    const ImVec2 textSize = ImGui::CalcTextSize(s_notice.c_str());
    const ImGuiStyle& style = ImGui::GetStyle();
    const ImVec2 windowSize(textSize.x + style.WindowPadding.x * 2.0f, textSize.y + style.WindowPadding.y * 2.0f);
    const ImVec2 displaySize = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2((displaySize.x - windowSize.x) * 0.5f, displaySize.y - windowSize.y - 30.0f));
    ImGui::SetNextWindowBgAlpha(0.65f);

    constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoMove |
                                       ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_AlwaysAutoResize |
                                       ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                                       ImGuiWindowFlags_NoNav;
    ImGui::Begin("##Notice", nullptr, flags);
    ImGui::TextUnformatted(s_notice.c_str());
    ImGui::End();
  }

  if (IsCommandMenuOpen())
    DrawCommandMenu();

  ImGui::Render();
  ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}
