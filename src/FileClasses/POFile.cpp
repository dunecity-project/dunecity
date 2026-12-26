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

#include <FileClasses/POFile.h>

#include <misc/string_util.h>

#include <sstream>
#include <string_view>

namespace {

/// Append the quoted part of line to target, with its escape sequences resolved.
void appendQuoted(std::string& target, std::string_view line, const std::string& filename, int lineNum) {
    const size_t firstQuote = line.find_first_of('"');
    const size_t lastQuote = line.find_last_of('"');

    if(firstQuote == std::string_view::npos || lastQuote == firstQuote) {
        SDL_Log("%s:%d: Missing opening or closing quotes!", filename.c_str(), lineNum);
        return;
    }

    for(size_t i = firstQuote + 1; i < lastQuote; ++i) {
        if(line[i] != '\\' || i + 1 >= lastQuote) {
            target += line[i];
            continue;
        }
        switch(line[++i]) {
            case 'n':   target += '\n';     break;
            case 'r':   target += '\r';     break;
            case 't':   target += '\t';     break;
            case 'a':   target += '\a';     break;
            case 'b':   target += '\b';     break;
            case '0':                       break;
            default:    target += line[i];  break;
        }
    }
}

std::map<std::string, std::string> parsePOFile(SDL_RWops* rwop, const std::string& filename, bool headerOnly) {
    std::map<std::string, std::string> mapping;

    if(rwop == nullptr) {
        SDL_Log("%s: Cannot find this file!", filename.c_str());
        return mapping;
    }

    std::string content;
    char buffer[16384];
    while(const size_t readbytes = SDL_RWread(rwop, buffer, 1, sizeof(buffer))) {
        content.append(buffer, readbytes);
        if(headerOnly && content.find("\n\n", content.find("msgid")) != std::string::npos) break;
    }

    enum class Mode { None, Id, Str } mode = Mode::None;
    std::string msgid;
    std::string msgstr;
    const auto finishEntry = [&]() {
        if(mode == Mode::Str) mapping[msgid] = msgstr;
        msgid.clear();
        msgstr.clear();
    };

    std::string_view rest = content;
    for(int lineNum = 1; !rest.empty(); ++lineNum) {
        const size_t lineEnd = rest.find('\n');
        std::string_view line = rest.substr(0, lineEnd);
        rest = (lineEnd == std::string_view::npos) ? std::string_view() : rest.substr(lineEnd + 1);

        const size_t lineStart = line.find_first_not_of(" \t\r");
        if(lineStart == std::string_view::npos || line[lineStart] == '#') {
            // blank line or comment line
            continue;
        }
        line.remove_prefix(lineStart);

        if(line.substr(0, 5) == "msgid") {
            if(mode == Mode::Id) {
                SDL_Log("%s:%d: Opening a new msgid without finishing the previous one!", filename.c_str(), lineNum);
            }
            finishEntry();
            if(headerOnly && !mapping.empty()) return mapping;
            mode = Mode::Id;
            appendQuoted(msgid, line, filename, lineNum);
        } else if(line.substr(0, 6) == "msgstr") {
            mode = Mode::Str;
            appendQuoted(msgstr, line, filename, lineNum);
        } else if(mode != Mode::None) {
            appendQuoted(mode == Mode::Id ? msgid : msgstr, line, filename, lineNum);
        }
    }
    finishEntry();

    return mapping;
}

} // namespace

std::map<std::string, std::string> loadPOFile(SDL_RWops* rwop, const std::string& filename) {
    return parsePOFile(rwop, filename, false);
}

std::map<std::string, std::string> parsePOHeader(const std::string& header) {
    std::map<std::string, std::string> fields;
    std::istringstream lines(header);
    for(std::string line; std::getline(lines, line);) {
        const size_t colon = line.find(':');
        if(colon != std::string::npos) fields[trim(line.substr(0, colon))] = trim(line.substr(colon + 1));
    }
    return fields;
}

std::map<std::string, std::string> loadPOHeader(SDL_RWops* rwop, const std::string& filename) {
    const auto mapping = parsePOFile(rwop, filename, true);
    const auto header = mapping.find("");
    return header != mapping.end() ? parsePOHeader(header->second) : std::map<std::string, std::string>();
}
