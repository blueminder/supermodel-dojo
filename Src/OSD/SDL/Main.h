/**
 ** Supermodel
 ** A Sega Model Series Arcade Emulator.
 **
 ** This file is part of Supermodel.
 **
 ** Supermodel is free software: you can redistribute it and/or modify it under
 ** the terms of the GNU General Public License as published by the Free
 ** Software Foundation, either version 3 of the License, or (at your option)
 ** any later version.
 **
 ** Supermodel is distributed in the hope that it will be useful, but WITHOUT
 ** ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 ** FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License for
 ** more details.
 **
 ** You should have received a copy of the GNU General Public License along
 ** with Supermodel.  If not, see <http://www.gnu.org/licenses/>.
 **/

#ifndef _MAIN_H_
#define _MAIN_H_

#include <string>
#include "Util/NewConfig.h"

class IEmulator;

Util::Config::Node DefaultConfig();

// emulator actions shared with the command menu
bool EmulatorPaused();
void SaveState(IEmulator *emu, bool clip_save = false);
void LoadState(IEmulator *emu, std::string file_path = std::string());
std::string ReplayGameName(const std::string &identifiedName);
void RequestScreenshot();
#ifdef SUPERMODEL_DEBUGGER
void ResetDebugger();
#endif

#endif // _MAIN_H_
