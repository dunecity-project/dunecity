#ifndef DUNE2RLOCALPACK_H
#define DUNE2RLOCALPACK_H

#include <filesystem>
#include <string>
#include <vector>

// Imports exactly one tile.ini, unit.ini or building.ini and its referenced PNGs.
// No downloads, archives, scripts, links, junctions or paths outside the selected
// manifest directory. Unknown/duplicate sections and keys are errors. Every PNG
// is fully decoded before publication; failure leaves the active import intact.
// Limits: manifest 128 KiB, PNG 32 MiB/4096 per axis/16M pixels, package 512 MiB
// encoded/2 GiB decoded/512 unique images. Calls are synchronous; serialize UI calls.
// Returns false with a diagnostic; success clears error. Official packs untouched.
bool importDune2RLocalPack(const std::filesystem::path& selectedManifest, std::string& error, std::filesystem::path* installed = nullptr);

// Profile directory from fnkdat("dune2r-local-packs", ..., FNKDAT_USER).
// Runtime integration: enumerate root/active/*.pack; each is one ASCII relative
// path, terminated by '\n', to an immutable manifest under root/objects/<id>/.
// Resolve images relative to that manifest, NOT relative to active/ or mod roots.
// Pointer filenames identify overrides: tile-<TerrainType>.pack,
// unit-<ItemID>-<HouseID>.pack, building-<ItemID>-<HouseID>.pack (house -1 = shared).
// Local definitions take precedence over official definitions with the same
// identity; unit state/direction and building state sections replace only those
// provided slots. Missing slots retain official fallbacks. Reload on mission start
// or explicit mount refresh. Runtime must reject unsafe pointer paths/links too.
// Old immutable generations remain readable after replacement (safe for readers).
std::filesystem::path dune2RLocalPacksRoot();
std::vector<std::filesystem::directory_entry> dune2RLocalPackDirectories();

namespace Dune2RLocalPack {
// Explicit-root store for isolated tests and embedders; same transaction as the
// profile-scoped API. The caller owns this separate local storage directory.
class Store {
public:
    explicit Store(std::filesystem::path root);
    bool importPack(const std::filesystem::path& selectedManifest, std::string& error, std::filesystem::path* installed = nullptr) const;
private:
    std::filesystem::path root;
};
}

#endif
