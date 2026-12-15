#ifndef DUNE2RLOCALIMPORT_H
#define DUNE2RLOCALIMPORT_H

#include <filesystem>
#include <string>
#include <vector>

// Local still PNGs only: <=16 MiB encoded, <=2048 pixels per axis.
// Scale is a per-slot multiplier in [0.1, 8]; zero resets to the pack size.
// Imports take effect on the next unit-mount reload / mission start.
bool importDune2RLocalSprite(const std::filesystem::path& file, int itemId, int houseId,
                            const std::string& state, int direction, float scale, std::string& error);
bool setDune2RLocalScale(int itemId, int houseId, const std::string& state,
                        int direction, float scale, std::string& error);
float getDune2RLocalScale(int itemId, int houseId, const std::string& state, int direction);

namespace Dune2RLocalImport {
struct Slot {
    int itemId = -1;
    int houseId = -1;
    std::string state;
    int direction = 0;
    float scale = 0; // No override; getDune2RLocalScale returns 1 in this case.
    std::string image;
    unsigned width = 0;
    unsigned height = 0;
};

// Shared by the importer, runtime loader and isolated filesystem tests.
class Store {
public:
    explicit Store(std::filesystem::path root);
    void importSprite(const std::filesystem::path& file, Slot slot);
    void setScale(Slot slot);
    Slot get(Slot slot) const;
    std::vector<Slot> load() const;
    std::filesystem::path imagePath(const Slot& slot) const;
private:
    std::filesystem::path root;
    std::filesystem::path slotPath(const Slot& slot) const;
    void save(const Slot& slot);
};
std::filesystem::path userRoot();
std::filesystem::path newExportFolder(const std::filesystem::path& parent, int unit, int direction);
// Throws on unsafe paths, malformed or oversized media. Output is RGBA8.
void decodePNG(const std::filesystem::path& file, std::vector<unsigned char>& pixels,
               unsigned& width, unsigned& height);
}

#endif
