// Included inside ZoneGarrisonProbe. Uses the real Capture widget, map selection,
// game damage and Evacuate widget; SDL's dummy/software renderer needs no window.
void checkGarrisonPanel() {
    Fixture f("garrison panel");
    require(DuneCity::ZoneGarrison::kMaxCapacity == 5, "panel: the five-slot physical/save storage changed");
    // Stefan: "change the garrison size max to be in line with density - 3 for density 3 and down to 0".
    // A full real garrison is three occupants of a density-3 lot.
    auto* zone = f.zone(f.own, Structure_ZoneResidential, 24, 24, 3);
    require(lotDensity(zone) == 3 && zone->getGarrisonCapacity() == 3,
            "panel: the density-3 lot does not hold three occupants");
    const auto house = static_cast<HOUSETYPE>(f.own->getHouseID());
    pGFXManager->setDuneCityHouseGraphicsSkin(house, true);
    require(pGFXManager->isDuneCityHouseUsingDune2(house), "panel: Dune2 house skin was not selected");
    // Stefan: "atreides and freeman should have freeman as their icon for troopers".
    // The build list, selection panel and garrison roster all resolve their art here.
    require(house == HOUSE_ATREIDES, "panel: the Fremen-trooper icon check expects the Atreides tester");
    for(const int item : {Unit_Trooper, Unit_Troopers, Unit_Troopers5}) {
        for(const auto pictureHouse : {HOUSE_ATREIDES, HOUSE_FREMEN}) {
            auto* icon = resolveItemPicture(item, pictureHouse);
            require(icon && icon == pGFXManager->getSmallDetailPic(Picture_Fremen, pictureHouse)
                        && icon != pGFXManager->getSmallDetailPic(Picture_Trooper, pictureHouse),
                    "panel: an Atreides/Fremen trooper icon is not the Fremen picture");
        }
        for(const auto pictureHouse : {HOUSE_HARKONNEN, HOUSE_ORDOS})
            require(resolveItemPicture(item, pictureHouse) == pGFXManager->getSmallDetailPic(Picture_Trooper, pictureHouse),
                    "panel: another house lost its own trooper icon");
        require(resolveItemPicture(item, HOUSE_SARDAUKAR) == pGFXManager->getSmallDetailPic(
                    item == Unit_Troopers5 ? Picture_Trooper : Picture_Sardaukar, HOUSE_SARDAUKAR),
                "panel: the Sardaukar trooper icon changed");
    }
    auto* panel = selectZone(f, zone);
    require(panel->garrisonRoster.count == 0 && !panel->garrisonRoster.isVisible(),
            "panel: an empty zone displays occupied slots");
    require(panel->update() && panel->objPicture.isVisible() && !panel->zonePreview.isVisible(),
            "panel: selected empty Dune2 zone does not show its house icon instead of the lot preview");
    require(panel->objPicture.pTexture.get() != nullptr
                && panel->objPicture.pTexture.get() == resolveItemPicture(zone->getItemID(), house),
            "panel: selected Dune2 zone does not use its actual house portrait");
    std::vector<UnitBase*> occupants;
    for(int i = 0; i < 3; ++i)
        occupants.push_back(f.unit(f.own, i % 2 ? Unit_Trooper : Unit_Soldier, 20, 22 + i));
    f.run(1);
    auto* selectedTrooper = dynamic_cast<DefaultObjectInterface*>(selectUnits(f, {occupants[1]}));
    require(occupants[1]->getItemID() == Unit_Trooper && selectedTrooper
                && selectedTrooper->objPicture.pTexture.get() == pGFXManager->getSmallDetailPic(Picture_Fremen, house),
            "panel: a selected Atreides Trooper does not show the Fremen picture");
    // Enter already wounded. Stefan: "infantry do not heal in buildings. remove that feature":
    // occupants keep exactly their entry HP, and building hits never reach them.
    for(auto* unit : occupants) {
        unit->handleDamage(std::max(1, unit->getMaxHealth() / 2), NONE_ID, f.enemy);
        require(unit->getHealth() > 0 && unit->getHealth() < unit->getMaxHealth(),
                "panel: the entrant was not wounded before Capture");
    }
    require(captureByPlayer(f, occupants, zone) == 3, "panel: Capture did not order all three men");
    require(f.runUntil(40, [&] { return zone->getGarrisonSize() == 3; }), "panel: three men did not enter");
    panel = selectZone(f, zone);
    require(panel->evacuateButton.getTooltipText().find("Damage alone never orders a retreat") != std::string::npos,
            "panel: the explicit Evacuate tooltip still implies an automatic low-health exit");

    auto checkModel = [&] {
        require(panel->update(), "panel: live update lost the selected zone");
        const auto& roster = panel->garrisonRoster;
        // Stefan: "change the garrison size max to be in line with density - 3 for density 3 and down to 0":
        // three slots and the 3/3 label are the density-3 lot's live capacity.
        require(roster.isVisible() && roster.count == 3, "panel: model does not list three occupants");
        require(panel->garrisonLabel.getText().find("3/3") != std::string::npos,
                "panel: the full garrison label does not say 3/3");
        require(!panel->zonePreview.isVisible() && !panel->objPicture.isVisible(),
                "panel: a building portrait obscures the occupant icons");
        for(size_t i = 0; i < roster.count; ++i) {
            auto* unit = dynamic_cast<UnitBase*>(f.game->getObjectManager().getObject(zone->getGarrison()[i]));
            const auto& entry = roster.entries[i];
            require(unit && hidden(unit) && entry.objectID == unit->getObjectID()
                        && entry.itemID == unit->getItemID() && entry.health == unit->getHealth()
                        && entry.maxHealth == unit->getMaxHealth() && entry.healthColor == unit->getHealthColor(),
                    "panel: occupant identity/health is stale or out of entry order");
            require(entry.icon == resolveItemPicture(unit->getItemID(),
                        static_cast<HOUSETYPE>(unit->getProductionHouseID())) && entry.icon,
                    "panel: occupant does not use its own unit portrait");
            if(entry.itemID == Unit_Trooper)
                require(entry.icon == pGFXManager->getSmallDetailPic(Picture_Fremen, house),
                        "panel: an Atreides Trooper occupant does not show the Fremen picture");
        }
    };
    checkModel();

    std::vector<FixPoint> before;
    for(const auto* unit : occupants) before.push_back(unit->getHealth());

    auto picture = [&](int width, int height, const std::string& state) {
        const int oldWidth = getRendererWidth(), oldHeight = getRendererHeight();
        SDL_Texture* oldTarget = SDL_GetRenderTarget(renderer);
        sdl2::texture_ptr target(SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA8888,
                                                   SDL_TEXTUREACCESS_TARGET, width, height));
        require(target != nullptr, "panel: offscreen target allocation failed");
        require(SDL_SetRenderTarget(renderer, target.get()) == 0, "panel: cannot bind offscreen target");
        SDL_RenderSetLogicalSize(renderer, width, height);
        std::unique_ptr<ZoneStructureInterface> sized(ZoneStructureInterface::create(zone->getObjectID()));
        require(sized->update(), "panel: cannot update size-specific interface");
        setRenderDrawColor(renderer, COLOR_BLUE);
        SDL_RenderClear(renderer);
        sized->garrisonRoster.draw(Point(4, 24));
        auto image = renderReadSurface(renderer);
        SDL_SetRenderTarget(renderer, oldTarget);
        SDL_RenderSetLogicalSize(renderer, oldWidth, oldHeight);
        require(image != nullptr, "panel: cannot read offscreen pixels");
        require(sized->textVBox.getMinimumSize().y <= height - 80 - 148
                    && sized->textVBox.getMinimumSize().x <= SIDEBARWIDTH - 25,
                "panel: properties overflow the supported logical sidebar size");
        require(SDL_LockSurface(image.get()) == 0, "panel: cannot lock screenshot");
        auto pixelIs = [&](int x, int y, Uint32 color) {
            Uint8 r, g, b, a;
            SDL_GetRGBA(getPixel(image.get(), x, y), image->format, &r, &g, &b, &a);
            return r == ((color & RMASK) >> RSHIFT) && g == ((color & GMASK) >> GSHIFT)
                && b == ((color & BMASK) >> BSHIFT);
        };
        bool bars = true, icons = true, bounds = true;
        for(size_t i = 0; i < sized->garrisonRoster.count; ++i) {
            const auto rect = sized->garrisonRoster.slotRect(i, Point(4, 24));
            bounds = bounds && rect.x >= 4 && rect.x + rect.w <= SIDEBARWIDTH - 29
                && rect.y >= 24 && rect.y + rect.h <= 78;
            const auto& entry = sized->garrisonRoster.entries[i];
            const int fill = (entry.health * (rect.w - 4) / entry.maxHealth).lround();
            bars = bars && pixelIs(rect.x + 1, rect.y + rect.h - 5, COLOR_BLACK);
            for(int x = 0; x < rect.w - 4; ++x)
                bars = bars && pixelIs(rect.x + 2 + x, rect.y + rect.h - 4,
                                      x < fill ? entry.healthColor : COLOR_BLACK);
            bool painted = false;
            for(int y = rect.y; y < rect.y + rect.h - 6; ++y)
                for(int x = rect.x + 1; x < rect.x + rect.w - 1; ++x)
                    painted = painted || !pixelIs(x, y, COLOR_BLUE);
            icons = icons && painted;
        }
        SDL_UnlockSurface(image.get());
        require(bars && icons && bounds, "panel: icons/individual health pixels missing or outside portrait area");
        require(SDL_SetRenderTarget(renderer, target.get()) == 0, "panel: cannot bind panel capture");
        SDL_RenderSetLogicalSize(renderer, width, height);
        setRenderDrawColor(renderer, COLOR_BLACK);
        SDL_RenderClear(renderer);
        sized->draw(Point(0, 0));
        image = renderReadSurface(renderer);
        SDL_SetRenderTarget(renderer, oldTarget);
        SDL_RenderSetLogicalSize(renderer, oldWidth, oldHeight);
        require(image != nullptr, "panel: cannot capture full panel");
        const std::string file = gOut + "/garrison-panel-" + state + "-"
            + std::to_string(width) + "x" + std::to_string(height) + ".png";
        require(SavePNG(image.get(), file.c_str()) == 0, "panel: cannot save full panel screenshot");
        return image;
    };
    auto beforeHit = picture(640, 480, "wounded-entrants");
    const FixPoint buildingHealth = zone->getHealth();
    zone->handleDamage(30, NONE_ID, f.enemy);
    require(zone->getHealth() < buildingHealth, "panel: the building hit never landed");
    checkModel();
    for(size_t i = 0; i < occupants.size(); ++i)
        require(occupants[i]->getHealth() == before[i], "panel: a building hit changed protected occupant HP");
    auto afterHit = picture(640, 480, "building-hit");
    SDL_LockSurface(beforeHit.get());
    SDL_LockSurface(afterHit.get());
    bool unchanged = true;
    for(size_t i = 0; i < panel->garrisonRoster.count; ++i) {
        const auto rect = panel->garrisonRoster.slotRect(i, Point(4, 24));
        for(int y = rect.y + rect.h - 5; y < rect.y + rect.h - 1; ++y)
            for(int x = rect.x + 1; x < rect.x + rect.w - 1; ++x)
                unchanged = unchanged && getPixel(beforeHit.get(), x, y) == getPixel(afterHit.get(), x, y);
    }
    SDL_UnlockSurface(afterHit.get());
    SDL_UnlockSurface(beforeHit.get());
    require(unchanged, "panel: a building hit changed protected occupant health-bar pixels");
    picture(1024, 768, "building-hit");
    f.run(12);
    checkModel();
    // Stefan: "infantry do not heal in buildings. remove that feature".
    for(size_t i = 0; i < occupants.size(); ++i)
        require(occupants[i]->getHealth() == before[i], "panel: a wounded occupant's HP changed while sheltered");
    picture(640, 480, "unhealed");

    // Enemy inspection keeps the existing generic/owner-name privacy gate. Hidden
    // occupants do not become selectable or disclose their health through this panel.
    auto* enemyZone = f.zone(f.enemy, Structure_ZoneResidential, 44, 44);
    auto* defender = f.unit(f.enemy, Unit_Trooper, 43, 43);
    auto* selectedDefender = dynamic_cast<DefaultObjectInterface*>(selectUnits(f, {defender}));
    require(selectedDefender && selectedDefender->objPicture.pTexture.get()
                == pGFXManager->getSmallDetailPic(Picture_Trooper, HOUSE_HARKONNEN),
            "panel: a selected Harkonnen Trooper lost its own icon");
    f.capture(defender, enemyZone);
    require(f.runUntil(20, [&] { return enemyZone->getGarrisonSize() == 1; }), "panel: no enemy garrison formed");
    clickMap(f, enemyZone->getLocation());
    f.game->pInterface->updateObjectInterface();
    require(dynamic_cast<ZoneStructureInterface*>(f.game->pInterface->pObjectContainer) == nullptr
                && dynamic_cast<DefaultObjectInterface*>(f.game->pInterface->pObjectContainer) != nullptr,
            "panel: enemy inspection newly exposes its hidden roster");

    panel = selectZone(f, zone);
    press(panel->evacuateButton);
    require(f.runUntil(5, [&] { return !zone->isGarrisoned(); }), "panel: Evacuate did not remove the roster");
    require(panel->update() && panel->garrisonRoster.count == 0 && !panel->garrisonRoster.isVisible(),
            "panel: stale slots remain after Evacuate");
    require(panel->objPicture.isVisible() && !panel->zonePreview.isVisible()
                && panel->objPicture.pTexture.get() == resolveItemPicture(zone->getItemID(), house),
            "panel: Evacuate did not restore the selected Dune2 zone's actual house icon");
    record("panel", "selected empty Dune2 zone shows actual house icon; three real Capture occupants of a density-3 "
           "lot replace it; live per-unit HP unchanged by a building hit and 12s inside (no healing); "
           "640x480/1024x768 offscreen icons and bars; enemy inspection private; Evacuate clears roster and "
           "restores house icon");
}
