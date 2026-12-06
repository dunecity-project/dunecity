#!/bin/sh
# Starts Dune City from the folder this script sits in. On Batocera, extract
# the package into /userdata/roms/ports and the game appears under Ports.
cd "$(dirname "$0")/dunecity" || exit 1
exec ./bin/dunecity "$@"
