#ifndef PORTABLEMODE_H
#define PORTABLEMODE_H

#include <string>

/**
    The Portable mode switch of Options > General. The files change place only while the game starts
    (fnkdatPortableDir is fixed for a whole run), so the switch leaves a request in portable.txt:
      "import"  copy the player's files from the profile, then play from UserData,
      "export"  copy them back to the profile, then delete portable.txt.
    Any other content, an empty file included, is portable mode as a player switches it on by hand.
    A file is replaced only by a newer one, and the folder that is left keeps its files.
*/
namespace PortableMode {

/// False on phones, in the browser and with DUNECITY_USERDIR: there is no folder to choose.
bool available();

/// Whether the next start is portable.
bool requested();

/// The folder portable mode uses, for the player to read.
std::string folder();

/// Leaves the request for the next start. Returns an empty string, or why it cannot.
std::string request(bool on);

/// Carries out a request. Call once, before anything asks fnkdat for the user's folder. If files
/// cannot be copied the game stays in the folder it used, and the result says why.
std::string applyRequest();

}

#endif
