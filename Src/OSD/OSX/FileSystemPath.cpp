/**
 ** Supermodel
 ** A Sega Model 3 Arcade Emulator.
 ** Copyright 2003-2022 The Supermodel Team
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

#include "FileSystemPath.h"
#include "Util/Format.h"
#include <string>

namespace FileSystemPath
{
    std::string GetGameXmlPath()
    {
        std::string defaultPath = Util::Format() << GetPath(FileSystemPath::Config) << "Games.xml";
        return defaultPath;
    }

    // Generates a path to be used by Supermodel files, creating it if needed
    std::string GetPath(PathType pathType)
    {
        const char *path;
        switch (pathType)
        {
        case Analysis:
            path = "Analysis/";
            break;
        case Config:
            path = "Config/";
            break;
        case Log:
            return "";
        case NVRAM:
            path = "NVRAM/";
            break;
        case Saves:
            path = "Saves/";
            break;
        case Screenshots:
            path = "Screenshots/";
            break;
        case ROMs:
            path = "ROMs/";
            break;
        case Replays:
            path = "Replays/";
            break;
        case Assets:
            path = "Assets/";
            break;
        case InputRecordings:
            path = "InputRecordings/";
            break;
        default:
            return "";
        }

        std::error_code ec;
        std::filesystem::create_directories(path, ec);
        return path;
    }
}
