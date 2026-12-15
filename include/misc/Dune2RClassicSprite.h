#ifndef DUNE2RCLASSICSPRITE_H
#define DUNE2RCLASSICSPRITE_H

#include <FileClasses/GFXManager.h>
#include <data.h>
#include <array>

struct Dune2RClassicSprite {
    int item;
    int base;
    int turret = -1;
    int columns = 8;
    int rows = 1;
};

inline constexpr std::array<Dune2RClassicSprite, 20> dune2RClassicSprites{{
    {Unit_Carryall, ObjPic_Carryall, -1, 8, 2},
    {Unit_Devastator, ObjPic_Devastator_Base, ObjPic_Devastator_Gun},
    {Unit_Deviator, ObjPic_Tank_Base, ObjPic_Launcher_Gun},
    {Unit_Frigate, ObjPic_Frigate},
    {Unit_Harvester, ObjPic_Harvester},
    {Unit_Soldier, ObjPic_Soldier, -1, 4, 3},
    {Unit_Launcher, ObjPic_Tank_Base, ObjPic_Launcher_Gun},
    {Unit_MCV, ObjPic_MCV},
    {Unit_Ornithopter, ObjPic_Ornithopter, -1, 8, 3},
    {Unit_Quad, ObjPic_Quad},
    {Unit_Saboteur, ObjPic_Saboteur, -1, 4, 3},
    {Unit_Sandworm, ObjPic_Sandworm, -1, 1, 9},
    {Unit_SiegeTank, ObjPic_Siegetank_Base, ObjPic_Siegetank_Gun},
    {Unit_SonicTank, ObjPic_Tank_Base, ObjPic_Sonictank_Gun},
    {Unit_Tank, ObjPic_Tank_Base, ObjPic_Tank_Gun},
    {Unit_Trike, ObjPic_Trike},
    {Unit_RaiderTrike, ObjPic_Trike},
    {Unit_Trooper, ObjPic_Trooper, -1, 4, 3},
    {Unit_Infantry, ObjPic_Infantry, -1, 4, 4},
    {Unit_Troopers, ObjPic_Troopers, -1, 4, 4}
}};

inline const Dune2RClassicSprite* dune2RClassicSprite(int item) {
    for(const auto& sprite : dune2RClassicSprites) {
        if(sprite.item == item) return &sprite;
    }
    return nullptr;
}

inline int dune2RClassicDirection(int columns, int direction) {
    if(columns == 1) return 0;
    if(columns == 8) return direction;
    // Same four-facing mapping as InfantryBase::blitToScreen().
    if(direction == 2) return 1;
    if(direction == 6) return 3;
    return direction >= 3 && direction <= 5 ? 2 : 0;
}

#endif
