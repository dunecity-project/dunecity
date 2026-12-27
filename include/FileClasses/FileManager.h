/*
 *  This file is part of Dune Legacy.
 *
 *  Dune Legacy is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  Dune Legacy is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with Dune Legacy.  If not, see <http://www.gnu.org/licenses/>.
 */

#ifndef FILEMANAGER_H
#define FILEMANAGER_H

#include "Pakfile.h"
#include <misc/SDL2pp.h>

#include <string>
#include <vector>
#include <memory>

/// A class for loading all the PAK-Files.
/**
    This class manages all the PAK-Files and provides access to the contained files through SDL_RWops.
*/
class FileManager final {
public:
    /**
        Constructor.
    */
    explicit FileManager();

    FileManager(const FileManager& fileManager) = delete;
    FileManager(FileManager&& fileManager) = delete;

    ~FileManager();

    FileManager& operator=(const FileManager& fileManager) = delete;
    FileManager& operator=(FileManager&& fileManager) = delete;

    static std::vector<std::string> getSearchPath();
    static std::vector<std::string> getNeededFiles();
    static std::vector<std::string> getMissingFiles();

    /// The active mod's own data folder of this name on disk, or "" if it has none.
    static std::string getActiveModDataDirectory(const std::string& name);

    /// The mod whose data folder has what the active mod does not bring itself, or "": Razor for the other Mega Drive hacks.
    static std::string getSharedContentMod();

    /// The folder of any mod that came with the game, active or not.
    static std::string getModDataDirectory(const std::string& mod, const std::string& name);
    static std::string getModDataFile(const std::string& mod, const std::string& name);

    /**
        Opens the file specified via filename. This method first tries to open the file in one of the
        search paths (see getSearchPath()). If no file exists with the given name the content of all
        pak files is considered. In case the file cannot be found an io_error is thrown.
        \param  filename    the filename to look for
        \return a rwop to read the content of the specified file. Use SDL_RWclose() to close the file after usage.

    */
    sdl2::RWops_ptr openFile(const std::string& filename);
    sdl2::RWops_ptr openCampaignFile(const std::string& filename);
    sdl2::RWops_ptr openFileFromPak(const std::string& filename);
    sdl2::RWops_ptr openFileFromNamedPak(const std::string& filename, const std::string& pakName);

    bool exists(const std::string& filename) const;
    bool existsInPak(const std::string& filename) const;
private:
    std::string md5FromFilename(const std::string& filename) const;

    std::vector<std::unique_ptr<Pakfile>> pakFiles;
};

#endif // FILEMANAGER_H
