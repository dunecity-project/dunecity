#include <BulldozeTool.h>
#include <Choam.h>
#include <ScreenBorder.h>
#include <Menu/CampaignStatsMenu.h>
#include <structures/HeavyFactory.h>
#include <structures/LightFactory.h>

namespace RazorRound3UIProbe {
using RazorCombatProbe::require;

inline void check() {
    auto game = RazorCombatProbe::field();
    auto* house = game->getHouse(HOUSE_ATREIDES);
    house->addUnstoredCredits(100000);
    const auto build = [&](int item, int x, int y) {
        auto* structure = house->placeStructure(NONE_ID, item, x, y, true, true);
        require(structure != nullptr, "UI probe could not place " + resolveItemName(item));
        return structure;
    };
    auto* yard = dynamic_cast<BuilderBase*>(build(Structure_ConstructionYard, 8, 8));
    int x = 4;
    for(const int item : {Structure_Refinery, Structure_Silo, Structure_WindTrap, Structure_Barracks,
                         Structure_WOR, Structure_Radar, Structure_HighTechFactory, Structure_IX,
                         Structure_StarPort, Structure_Palace, Structure_RepairYard}) {
        build(item, x, 16 + (x / 48) * 6);
        x += 4;
    }
    auto* light = dynamic_cast<BuilderBase*>(build(Structure_LightFactory, 8, 28));
    auto* heavy = dynamic_cast<BuilderBase*>(build(Structure_HeavyFactory, 16, 28));
    auto* second = dynamic_cast<BuilderBase*>(build(Structure_HeavyFactory, 24, 28));
    require(yard && light && heavy && second, "UI probe builders missing");
    for(auto* builder : {yard, light, heavy, second}) builder->updateBuildList();

    // The actual lists consumed by the two-column HUD and the agent seat.
    const auto ordered = [&](BuilderBase* builder, std::initializer_list<int> expected) {
        int previous = -1;
        for(const auto& item : builder->getBuildList()) {
            const auto found = std::find(expected.begin(), expected.end(), item.itemID);
            require(found != expected.end(), "Unexpected build menu item " + resolveItemName(item.itemID));
            const int rank = static_cast<int>(found - expected.begin());
            require(rank > previous, "Build menu is not row-major: " + resolveItemName(item.itemID));
            previous = rank;
        }
        require(previous >= 0, "Build menu is empty");
    };
    ordered(yard, {Structure_Slab4, Structure_Wall, Structure_Refinery, Structure_Silo,
        Structure_WindTrap, Structure_Barracks, Structure_WOR, Structure_LightFactory, Structure_HeavyFactory,
        Structure_Radar, Structure_HighTechFactory, Structure_IX, Structure_StarPort, Structure_Palace,
        Structure_GunTurret, Structure_RocketTurret, Structure_RepairYard});
    require(light->isAvailableToBuild(Unit_MCV) && light->isAvailableToBuild(Unit_Harvester)
            && heavy->isAvailableToBuild(Unit_MCV) && heavy->isAvailableToBuild(Unit_Tank),
            "Late-tech vehicle factories lost their first row");
    ordered(light, {Unit_MCV, Unit_Harvester, Unit_Trike, Unit_Quad, Unit_RocketTrike});
    ordered(heavy, {Unit_MCV, Unit_Tank, Unit_FlameTank, Unit_SiegeTank, Unit_Launcher, Unit_SonicTank,
        Unit_Devastator, Unit_Deviator, Unit_SonicTrike, Unit_EliteSiegeTank});

    auto* sold = build(Structure_WindTrap, 36, 28);
    sold->setHealth(sold->getMaxHealth());
    const int price = game->objectData.data[Structure_WindTrap][sold->getProductionHouseID()].price;
    require(sold->canSell() && sold->getSaleRefund() == price / 2, "Full-health sale is not half price");
    sold->setHealth(FixPoint(sold->getMaxHealth()) / 2);
    require(sold->getSaleRefund() == price / 4, "Half-health sale is not quarter price");
    const auto before = house->getCredits();
    sold->doSell();
    require(house->getCredits() == before + price / 4, "Sell did not return the health-scaled price");
    auto* captured = game->getHouse(HOUSE_HARKONNEN)->placeStructure(NONE_ID, Structure_WindTrap, 40, 28, true, true);
    require(captured != nullptr, "Cannot create captured sale target");
    captured->setOwner(house);
    require(captured->isCaptured() && captured->mayBeRemovedBy(house) && captured->canSell()
            && !captured->mayBeRemovedBy(game->getHouse(HOUSE_HARKONNEN)),
            "Captured sale does not belong exclusively to its current house");
    BulldozeTool::Plan sweep;
    BulldozeTool::plan(*house, 40, 28, 41, 29, sweep);
    require(sweep.targets.size() == 1 && sweep.targets.front().kind == BulldozeTool::Target::Kind::Sell,
            "Sell sweep refuses a captured building");
    const auto capturedID = captured->getObjectID();
    Command(pLocalPlayer->getPlayerID(), CMD_STRUCTURE_SELL, capturedID).executeCommand();
    require(game->getObjectManager().getObject(capturedID) == nullptr, "Authorized captured sale was refused");

    // The idle factory must not steal waiting orders, even with shared queues enabled.
    game->gameInitSettings.gameOptions.sharedFactoryQueue = true;
    heavy->doProduceItem(Unit_Tank, true);
    const int queued = heavy->getProductionQueueSize();
    require(queued > 1, "Could not queue several Predators");
    for(int tick = 0; tick < 80; ++tick) game->updateGameState();
    require(heavy->getProductionQueueSize() == queued && second->getProductionQueueSize() == 0,
            "Orders moved to another War Factory");

    auto& choam = house->getChoam();
    if(choam.getNumAvailable(Unit_MCV) == INVALID) choam.addItem(Unit_MCV, 10);
    else choam.setNumAvailable(Unit_MCV, 10);
    auto* port = dynamic_cast<StarPort*>(build(Structure_StarPort, 40, 36));
    require(port != nullptr, "No market port");
    game->gameCycleCount = 0;
    choam.update();
    port->updateBuildList();
    const int initial = choam.getPrice(Unit_MCV, false);
    port->doProduceItem(Unit_MCV);
    require(!port->getProductionQueue().empty(), "Could not order an MCV");
    const auto locked = port->getProductionQueue().front().price;
    game->gameCycleCount = MILLI2CYCLES(60 * 1000);
    choam.update();
    require(choam.getPrice(Unit_MCV, false) == initial, "Market repriced before five game minutes");
    bool changed = false, fourDigits = false;
    const int base = game->objectData.data[Unit_MCV][HOUSE_ATREIDES].price;
    for(int period = 1; period <= 12; ++period) {
        game->gameCycleCount = period * MILLI2CYCLES(5 * 60 * 1000);
        choam.update();
        port->updateBuildList();
        const int now = choam.getPrice(Unit_MCV, false);
        require(now >= base * 20 / 100 && now <= base * 2, "Market price outside 20%-200%");
        changed |= now != initial;
        fourDigits |= now > 999;
        require(port->getProductionQueue().front().price == locked, "Market changed a paid order's price");
    }
    require(changed && fourDigits, "Market prices never changed or were capped at three digits");
    const int oldStyle = settings.video.graphicsStyle;
    for(const int style : {GRAPHICS_STYLE_MEGADRIVE, GRAPHICS_STYLE_SEGA_HIGHRES}) {
        settings.video.graphicsStyle = style;
        CampaignStatsMenu results(1);
        RazorStatsProbe::capture(results, style == GRAPHICS_STYLE_MEGADRIVE
            ? "razor-round3-results" : "razor-round3-results-highres");
    }
    settings.video.graphicsStyle = oldStyle;

    // While a delivery and a harvester are inbound, both pads step through the ROM's lamps: all, centre, sides, dark.
    auto* pad = dynamic_cast<Refinery*>(build(Structure_Refinery, 36, 36));
    require(pad != nullptr, "Missing landing pad");
    pad->book();
    port->doPlaceOrder();
    settings.video.graphicsStyle = GRAPHICS_STYLE_MEGADRIVE;
    screenborder->setNewScreenCenter(Coord(39, 37) * TILESIZE);
    std::vector<sdl2::surface_ptr> lights;
    for(int phase = 0; phase < 4; ++phase) {
        for(int i = 0; i < 42; ++i) game->updateGameState();       // 40 of the ROM's 60 frames a second
        game->drawScreen();
        lights.push_back(renderReadSurface(renderer));
        const auto file = std::string(std::getenv("SCENARIO_OUT")) + "/razor-pads-" + std::to_string(phase) + ".png";
        require(lights.back() && SavePNG(lights.back().get(), file.c_str()) == 0, "Landing pad capture failed");
    }
    // Pixels of a part of a building's picture (32 to the tile) that are not as on the dark pad.
    const int zoomedTile = world2zoomedWorld(TILESIZE);
    const auto lit = [&](const StructureBase* building, int phase, const SDL_Rect& part) {
        const int left = screenborder->world2screenX(building->getLocation().x * TILESIZE);
        const int top = screenborder->world2screenY(building->getLocation().y * TILESIZE);
        int count = 0;
        for(int y = part.y * zoomedTile / 32; y < (part.y + part.h) * zoomedTile / 32; ++y) {
            for(int x = part.x * zoomedTile / 32; x < (part.x + part.w) * zoomedTile / 32; ++x) {
                count += getPixel(lights[phase].get(), left + x, top + y) != getPixel(lights[3].get(), left + x, top + y);
            }
        }
        return count;
    };
    const SDL_Rect refineryPad{64, 24, 32, 40}, refineryCorner{64, 24, 8, 8}, portPad{56, 56, 40, 40}, portCorner{56, 56, 8, 8};
    SDL_Log("RAZOR_PADS: refinery %d %d %d starport %d %d %d", lit(pad, 0, refineryPad), lit(pad, 1, refineryPad),
            lit(pad, 2, refineryPad), lit(port, 0, portPad), lit(port, 1, portPad), lit(port, 2, portPad));
    require(lit(pad, 0, refineryCorner) > 0 && lit(pad, 1, refineryCorner) == 0 && lit(pad, 2, refineryCorner) > 0
            && lit(pad, 1, refineryPad) > 0
            && lit(pad, 0, refineryPad) == lit(pad, 1, refineryPad) + lit(pad, 2, refineryPad),
            "The Refinery's landing lights are not the ROM's");
    require(lit(port, 0, portCorner) > 0 && lit(port, 1, portCorner) == 0 && lit(port, 2, portCorner) == 0
            && lit(port, 1, portPad) > lit(port, 2, portPad) && lit(port, 2, portPad) > 0,
            "The Starport's landing lights are not the ROM's");
    settings.video.graphicsStyle = oldStyle;

    // Witness the player's MCV placement on the mixer, not just the config entry.
    auto* mcv = dynamic_cast<MCV*>(RazorCombatProbe::place(*game, HOUSE_ATREIDES, Unit_MCV, Coord(30, 30)));
    require(mcv && mcv->canDeploy(), "Cannot deploy test MCV");
    const auto yards = house->getNumItems(Structure_ConstructionYard);
    const bool oldSound = soundPlayer->soundOn;
    soundPlayer->setSound(true);
    Mix_HaltChannel(2);
    Mix_HaltChannel(3);
    require(mcv->doDeploy(), "MCV deployment failed");
    for(int t = 0; t < 400 && house->getNumItems(Structure_ConstructionYard) == yards; ++t) game->updateGameState();
    auto* placeSound = pSFXManager->getSound(Sound_PlaceStructure);
    require(house->getNumItems(Structure_ConstructionYard) == yards + 1 && placeSound
            && (Mix_GetChunk(2) == placeSound || Mix_GetChunk(3) == placeSound), "MCV did not play placement sound");
    soundPlayer->setSound(oldSound);
    SDL_Log("RAZOR_MCV: deployment completed with placement sound");

    for(int mission = 1; mission <= 9; ++mission) {
        game->techLevel = mission;
        light->updateBuildList();
        heavy->updateBuildList();
        require(light->isAvailableToBuild(Unit_RocketTrike) == (mission >= 3)
                && heavy->isAvailableToBuild(Unit_Tank) == (mission >= 3)
                && heavy->isAvailableToBuild(Unit_Launcher) == (mission >= 4)
                && heavy->isAvailableToBuild(Unit_SiegeTank) == (mission >= 5)
                && heavy->isAvailableToBuild(Unit_SonicTrike) == (mission >= 6)
                && heavy->isAvailableToBuild(Unit_EliteSiegeTank) == (mission >= 7),
                "Wrong factory list at level " + std::to_string(mission));
    }
    SDL_Log("RAZOR_FACTORY: levels 1 to 9 passed");

    // Real playback, including combat interruptions: a whole ambient bag before any repeat.
    const auto oldSoundtrack = settings.audio.soundtrack;
    const bool oldMusic = settings.audio.playMusic;
    settings.audio.soundtrack = "sega";
    settings.audio.playMusic = true;
    updateMusicPlayerForActiveMod();
    auto* player = dynamic_cast<AlternativeMusicPlayer*>(musicPlayer.get());
    require(player != nullptr, "No pack music player");
    player->ambientTracks = TrackShuffleBag{};
    const auto count = player->pack.trackCount(MUSIC_PEACE);
    require(count > 1, "No ambient playlist");
    std::set<int> played;
    int last = -1;
    for(std::size_t i = 0; i < count * 2; ++i) {
        player->stop();
        // The hack has no combat music: an attack goes on with the ambient tracks.
        player->changeMusic(i % 2 == 0 ? MUSIC_ATTACK : MUSIC_PEACE);
        require(player->isMusicPlaying() && player->thisMusicID != last, "Ambient repeated after combat");
        if(i % count == 0) played.clear();
        require(played.insert(player->thisMusicID).second, "Ambient repeated before its bag was exhausted");
        last = player->thisMusicID;
    }
    settings.audio.soundtrack = oldSoundtrack;
    settings.audio.playMusic = oldMusic;
    updateMusicPlayerForActiveMod();
    musicPlayer->setMusic(oldMusic, MUSIC_MENU);
    SDL_Log("RAZOR_ROUND3_UI: passed");
    game.reset();
    currentGame = nullptr;
    pLocalHouse = nullptr;
    pLocalPlayer = nullptr;
    resetHouseVisualHouseMapping();
}
} // namespace RazorRound3UIProbe
