Dune City for Linux riscv64 (experimental)
==========================================

Built for RV64GC boards such as the StarFive VisionFive 2. It needs glibc 2.35
or newer and the system's own SDL2 (libSDL2-2.0.so.0, version 2.0.18 or newer).
Everything else, including the game data, is in this package.

Batocera
  1. Copy the archive to the board and extract it into the ports folder:
       tar -xzf DuneCity-*-Linux-riscv64.tar.gz -C /userdata/roms/ports
  2. Refresh the game list (Start > Game Settings > Update Gamelists).
  3. Start "DuneCity" from Ports. The game needs a mouse and a keyboard.

Debian, Ubuntu and other distributions
  sudo apt install libsdl2-2.0-0
  tar -xzf DuneCity-*-Linux-riscv64.tar.gz
  ./DuneCity.sh

If it does not start, run these from a terminal (SSH on Batocera) and send us
what they print:
  ./DuneCity.sh --showlog
  ./dunecity/bin/dunecity --check-video-runtime
  ./dunecity/bin/dunecity --check-audio-runtime

This build does not update itself. Online play with other platforms has not
been tested from a riscv64 machine.
