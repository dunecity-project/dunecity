// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef STARTLINK_H
#define STARTLINK_H

#include <string>

/// Links that open the game on one of its screens: /play/?open=fullversion&lang=ru in the browser, --Open=fullversion
/// and --Language=ru on the desktop. The names in `open` are those of kDestinations in StartLink.cpp.
namespace StartLink {

/// Takes a command line parameter; false for one that is not a link's or names no screen.
bool readParameter(const std::string& parameter);

/// Reads the page's address, in the browser. Anything it does not know is ignored.
void readPageAddress();

/// The language of a visitor who has not chosen one yet: the link's if the game speaks it, else nothing.
std::string firstLanguage();

/// Shows the linked screen, once. Returns when the player leaves it, to the main menu.
/// Starts the --QuitAfter clock.
void open();

/// Started with --QuitAfter=SECONDS: the program asks itself to quit after that time, as closing the desktop
/// window does, first out of a running match and then out of the menu. scripts/test-ios-phone.py uses it to go
/// through the real shutdown on a phone, where iOS builds have no Quit button.
bool quitsItself();

} // namespace StartLink

#endif // STARTLINK_H
