#ifndef INCLUDED_COMMAND_MENU_H
#define INCLUDED_COMMAND_MENU_H

#include <functional>
#include <string>

class IEmulator;

bool IsCommandMenuOpen();
void SetCommandMenuOpen(bool open);

bool IsCommandMenuClipAllowed();

struct CommandMenuHost
{
  std::function<void(bool open)> setMenuOpen;
  IEmulator* emu = nullptr;
  bool* paused = nullptr;
  bool* quit = nullptr;
  unsigned* saveSlot = nullptr;
};
void SetCommandMenuHost(const CommandMenuHost& host);

void ToggleClipRecord();

void RunCommandMenuFrame();

void DrawCommandMenu();

#endif
