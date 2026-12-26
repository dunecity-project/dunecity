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

#ifndef POFILE_H
#define POFILE_H

#include <misc/SDL2pp.h>

#include <map>
#include <string>

/// All translations of a .po file; the header is the translation of "".
std::map<std::string, std::string> loadPOFile(SDL_RWops* rwop, const std::string& filename = "");

/// The "Name: value" fields of a .po file's header.
std::map<std::string, std::string> parsePOHeader(const std::string& header);

/// Reads only the header of a .po file and returns its fields.
std::map<std::string, std::string> loadPOHeader(SDL_RWops* rwop, const std::string& filename = "");

#endif // POFILE_H
