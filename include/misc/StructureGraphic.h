#ifndef DUNECITY_STRUCTURE_GRAPHIC_H
#define DUNECITY_STRUCTURE_GRAPHIC_H
#include <FileClasses/GFXManager.h>
#include <data.h>

inline int structureGraphic(int itemID) {
    switch(itemID) {
        case Structure_Barracks: return ObjPic_Barracks;
        case Structure_ConstructionYard: return ObjPic_ConstructionYard;
        case Structure_GunTurret: return ObjPic_GunTurret;
        case Structure_HeavyFactory: return ObjPic_HeavyFactory;
        case Structure_HighTechFactory: return ObjPic_HighTechFactory;
        case Structure_IX: return ObjPic_IX;
        case Structure_LightFactory: return ObjPic_LightFactory;
        case Structure_Palace: return ObjPic_Palace;
        case Structure_Radar: return ObjPic_Radar;
        case Structure_Refinery: return ObjPic_Refinery;
        case Structure_RepairYard: return ObjPic_RepairYard;
        case Structure_RocketTurret: return ObjPic_RocketTurret;
        case Structure_Silo: return ObjPic_Silo;
        case Structure_StarPort: return ObjPic_Starport;
        case Structure_Wall: return ObjPic_Wall;
        case Structure_WindTrap: return ObjPic_Windtrap;
        case Structure_WOR: return ObjPic_WOR;
        case Structure_ZoneResidential: return ObjPic_ZoneResidential;
        case Structure_ZoneCommercial: return ObjPic_ZoneCommercial;
        case Structure_ZoneIndustrial: return ObjPic_ZoneIndustrial;
        case Structure_NuclearPlant: return ObjPic_NuclearPlant;
        case Structure_PoliceStation: return ObjPic_PoliceStation;
        case Structure_Stadium: return ObjPic_Stadium;
        case Structure_Airport: return ObjPic_Airport;
        case Structure_AdvancedWindTrap: return ObjPic_AdvancedWindTrap;
        case Structure_AdvancedWindTrapMK2: return ObjPic_AdvancedWindTrap2x3;
        case Structure_AdvancedWindTrapMK3: return ObjPic_AdvancedWindTrap3x2;
        case Structure_Worfinery: return ObjPic_Worfinery;
        case Structure_TechCenter: return ObjPic_TechCenter;
        case Structure_Scoutpost: return ObjPic_Scoutpost;
        case Structure_Flamepost: return ObjPic_Flamepost;
        case Structure_Chemipost: return ObjPic_Chemipost;
        case Structure_LoveFactory: return ObjPic_LoveFactory;
        case Structure_ChaosFactory: return ObjPic_ChaosFactory;
        default: return -1;
    }
}
#endif
