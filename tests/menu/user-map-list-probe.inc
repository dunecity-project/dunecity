// Real editor and Custom Game lists, with unchanged files in the isolated profile.
#include <MapEditor/LoadMapWindow.h>
#include <GUI/dune/LoadSaveWindow.h>
#include <INIMap/MapCatalogue.h>
#include <INIMap/MapMetadata.h>
#include <INIMap/CampaignMapLibrary.h>

void verifyEditorInstalledMaps() {
    namespace fs = std::filesystem;
    const auto dirs = MapCatalogue::directories();
    const auto previousMod = ModManager::instance().getActiveModName();
    std::vector<std::pair<std::string, std::string>> pakHashes;
    for(const auto& pak : pFileManager->pakFiles)
        pakHashes.emplace_back(pak->getPakFilename(), Dune2RAssetManager::sha256File(pak->getPakFilename()));
    const std::array<std::string, 5> sources = {dirs[0], dirs[2], CampaignMapLibrary::exportMaps(), dirs[1], dirs[3]};
    std::ofstream audit(std::string(std::getenv("MENU_PROBE_OUT")) + "/editor-map-audit.tsv");
    std::ofstream details(std::string(std::getenv("MENU_PROBE_OUT")) + "/editor-map-normalization-details.txt");
    audit << "map\tmod\tbucket\tlimitations\n";
    int loaded = 0, refused = 0, locked = 0;
    std::string editableSource;
    bool editedUnits = false, editedStructures = false, editedTeams = false, editedRepeat = false;
    MapEditor editor;
    for(const auto& directory : sources) {
        menuRequire(!directory.empty(), "Installed map source is missing");
        for(const auto& file : getFileNamesList(directory, "ini", true, FileListOrder_Name_CaseInsensitive_Asc)) {
            if(!MapCatalogue::isMapFile(file)) continue;
            if((directory == dirs[1] || directory == dirs[3]) && !MapCatalogue::isCommunityMap(directory + file)) continue;
            const auto path = directory + file;
            const auto original = readCompleteFile(path);
            const INIFile source(path);
            const auto metadata = MapMetadata::read(source, getBasename(path, true));
            const std::string requiredMod = metadata.mod == "tornie" ? "Tornie" : metadata.mod;
            menuRequire(ModManager::instance().getActiveModName() == requiredMod
                        || ModManager::instance().setActiveMod(requiredMod),
                        "Shipped map's gameplay mod is missing");
            try {
                editor.loadMap(path);
            } catch(const std::runtime_error& error) {
                const std::string reason = error.what();
                menuRequire(reason.find("Cannot edit this map without data loss:") != std::string::npos
                            || reason.find("Unsupported feature") != std::string::npos
                            || reason.find("before editing") != std::string::npos
                            || reason.find("player slots") != std::string::npos
                            || reason.find("Procedural spice") != std::string::npos,
                            "Shipped map failed without a documented data-loss refusal");
                SDL_Log("EDITOR_MAP_REFUSED: %s: %s", file.c_str(), error.what());
                audit << file << '\t' << metadata.mod << "\tC\t" << reason << std::endl;
                ++refused;
                menuRequire(readCompleteFile(path) == original, "Failed editor load changed its source");
                bool refusedSave = false;
                const auto unsafeCopy = dirs[1] + "unsafe-editor-copy.ini";
                try { editor.saveMap(unsafeCopy); } catch(const std::runtime_error&) { refusedSave = true; }
                menuRequire(refusedSave && !existsFile(unsafeCopy), "An incompletely loaded map can still be saved");
                continue;
            }
            audit << file << '\t' << metadata.mod << '\t' << (editor.nonRoundTripSections.empty() ? "A" : "B") << '\t';
            if(!editor.nonRoundTripSections.empty()) ++locked;
            for(const auto& section : editor.nonRoundTripSections) {
                audit << '[' << section << "] ";
                details << file << " [" << section << "]\nSOURCE:\n";
                if(source.hasSection(section)) for(const auto& key : source.getSection(section))
                    details << key.getKeyName() << '=' << key.getStringValue() << '\n';
                details << "EDITOR MODEL:\n";
                const auto modeled = editor.loadedProjection.find(section);
                if(modeled != editor.loadedProjection.end()) for(const auto& key : modeled->second)
                    details << key.first << '=' << key.second << '\n';
                details << std::endl;
            }
            audit << std::endl;
            const auto projection = editor.loadedProjection;
            const auto copy = editor.getLastSaveName();
            menuRequire(copy != path && !existsFile(copy), "Installed map did not get an unused user-copy name");
            bool refusedOverwrite = false;
            try { editor.saveMap(path); } catch(const std::runtime_error&) { refusedOverwrite = true; }
            menuRequire(refusedOverwrite, "Editor can overwrite its shipped source");
            editor.saveMap(copy);
            const INIFile saved(copy);
            for(const auto& section : source) {
                const auto name = section.getSectionName();
                if(strToLower(name) == "workshop") continue;
                for(const auto& key : section) {
                    const auto field = strToLower(key.getKeyName());
                    if(strToLower(name) == "basic" && (field == "name" || field == "mod" || field == "mapversion")) continue;
                    menuRequire(saved.hasKey(name, key.getKeyName())
                                && saved.getStringValue(name, key.getKeyName()) == key.getStringValue(),
                                "Unedited user copy lost authored map data");
                }
            }
            editor.loadMap(copy);
            menuRequire(editor.loadedProjection == projection, "Editor load/save/reload changed the represented map");
            menuRequire(readCompleteFile(path) == original, "Editor save changed shipped map bytes");
            for(const auto& section : editor.nonRoundTripSections)
                SDL_Log("EDITOR_MAP_SECTION_READ_ONLY: %s: [%s]", file.c_str(), section.c_str());
            bool changedCollection = false;
            if(editor.nonRoundTripSections.empty()) {
                if(!editedUnits && !editor.getUnitList().empty()) {
                    auto& health = editor.getUnitList().front().health;
                    health = health == 128 ? 129 : 128;
                    editedUnits = changedCollection = true;
                }
                const bool stackedTerrain = file == "2P - 256x256 - Twin Cities.ini"
                    || file == "3P - 192x192 - 3waysplit.ini" || file == "Alkozeltser 4 Cities.ini"
                    || file == "4P - 192x192 - Metropolis.ini";
                if((!editedStructures || stackedTerrain) && !editor.getStructureList().empty()) {
                    auto& health = editor.getStructureList().front().health;
                    health = health == 128 ? 129 : 128;
                    editedStructures = changedCollection = true;
                }
                if(!editedTeams && !editor.getAITeams().empty()) {
                    ++editor.getAITeams().front().minUnits;
                    ++editor.getAITeams().front().maxUnits;
                    editedTeams = changedCollection = true;
                }
                if(!editedRepeat) {
                    const auto repeat = std::find_if(editor.getReinforcements().begin(), editor.getReinforcements().end(),
                        [](const auto& delivery) { return delivery.bRepeat; });
                    if(repeat != editor.getReinforcements().end()) {
                        ++repeat->droptime;
                        editedRepeat = changedCollection = true;
                    }
                }
            }
            if(changedCollection) {
                const auto expected = editor.projectMapData();
                editor.saveMap(copy);
                editor.loadMap(copy);
                menuRequire(editor.loadedProjection == expected, "Editing an aliased map collection changed unrelated data or its order");
                menuRequire(readCompleteFile(path) == original, "Collection editing changed the shipped original");
                if(file == "3P - 192x192 - 3waysplit.ini") {
                    int originalAtreides = 0, savedAtreides = 0;
                    for(const auto& key : source.getSection("STRUCTURES"))
                        if(key.getStringValue().rfind("Atreides,", 0) == 0) ++originalAtreides;
                    const INIFile changedMap(copy);
                    for(const auto& key : changedMap.getSection("STRUCTURES"))
                        if(key.getStringValue().rfind("Atreides,", 0) == 0) ++savedAtreides;
                    menuRequire(originalAtreides > 0 && savedAtreides == originalAtreides,
                                "Saving reassigned an inactive named house's placements to an undefined generic player");
                }
            }
            fs::remove(copy);
            fs::remove(copy + ".workshop.ini");
            ++loaded;
            if(editableSource.empty() && source.hasSection("Player1")
               && source.getIntValue("BASIC", "Version", 1) == 2) editableSource = path;
        }
    }
    menuRequire(editedUnits && editedStructures && editedTeams && editedRepeat,
                "Shipped-map checks did not exercise editable units, structures, teams and repeating reinforcements");
    // Exercise a real installed/community source, a collision, an actual terrain
    // edit, and the same Custom Game picker that will offer the resulting copy.
    menuRequire(!editableSource.empty(), "No shipped map is available for the editing check");
    const INIFile editableINI(editableSource);
    const auto editableMod = MapMetadata::read(editableINI, getBasename(editableSource, true)).mod;
    menuRequire(ModManager::instance().setActiveMod(editableMod == "tornie" ? "Tornie" : editableMod),
                "Editable shipped fixture's gameplay mod is unavailable");
    const std::string community = dirs[1] + "editor-library-community.ini";
    writeCompleteFile(community, readCompleteFile(editableSource));
    {
        INIFile authored(community);
        authored.setStringValue("BASIC", "Author", "Original map author");
        authored.setStringValue("BASIC", "License", "CC-BY-SA-4.0");
        authored.setStringValue("Player1", "EditorPreserveUnknown", "authored team data");
        authored.setStringValue("CityScenario", "EditorPreserveUnknown", "authored city data");
        // A diagonal infantry facing is normalized by the editor model. It must
        // remain unchanged when the unit's health, but not its facing, is edited.
        authored.setStringValue("UNITS", "ID999999", "Player1,Soldier,256,0,32,Guard", false);
        authored.saveChangesTo(community);
        INIFile sidecar(false, "");
        sidecar.setBoolValue("Workshop", "Immutable", true);
        sidecar.saveChangesTo(community + ".workshop.ini");
    }
    const auto protectedBytes = readCompleteFile(community);
    editor.loadMap(community);
    const auto metadataBytes = readCompleteFile(community + ".workshop.ini");
    bool refusedMetadata = false;
    try { editor.saveMap(community + ".workshop.ini"); }
    catch(const std::runtime_error&) { refusedMetadata = true; }
    menuRequire(refusedMetadata && readCompleteFile(community + ".workshop.ini") == metadataBytes,
                "Saving a map can overwrite the revision metadata that protects its community original");
    // The shared dialog's opt-in map filter must not change saved-game lists
    // or other INI consumers such as co-op progress. These files exercise listing,
    // not saved-game parsing.
    const auto listing = fs::path(std::getenv("DUNECITY_USERDIR")) / "dialog-filter-regression";
    fs::create_directories(listing);
    for(const auto* name : {"slot.dls", "slot.ini.workshop.dls", "progress.ini", "progress.ini.workshop.ini"})
        writeCompleteFile((listing / name).string(), "; isolated file-list fixture\n");
    const std::vector<std::string> listingDirs = {listing.string() + "/"}, listingTitles = {""};
    for(bool saving : {false, true}) {
        LoadSaveWindow games(saving, "Saved games", listingDirs, listingTitles, "dls");
        std::set<std::string> gameNames;
        for(int i = 0; i < games.fileList.getNumEntries(); ++i) gameNames.insert(games.fileList.getEntry(i));
        menuRequire(gameNames == std::set<std::string>{"slot", "slot.ini.workshop"},
                    "The map-only filter changed a saved-game load/save dialog's file list");
        LoadSaveWindow progress(saving, "Co-op progress", listingDirs, listingTitles, "ini");
        std::set<std::string> progressNames;
        for(int i = 0; i < progress.fileList.getNumEntries(); ++i) progressNames.insert(progress.fileList.getEntry(i));
        menuRequire(progressNames == std::set<std::string>{"progress", "progress.ini.workshop"},
                    "The map-only filter changed a non-map INI dialog's file list");
    }
    fs::remove_all(listing);
    const auto collision = editor.getLastSaveName();
    writeCompleteFile(collision, "reserved user map");
    editor.loadMap(community);
    const auto copy = editor.getLastSaveName();
    menuRequire(copy != collision && readCompleteFile(collision) == "reserved user map",
                "Copy default collides with an existing user map");
    {
        LoadMapWindow dialog;
        for(int category : {3, 4, 5}) {
            dialog.onMapTypeChange(category);
            menuRequire(dialog.mapList.getNumEntries() > 0, "Editor omitted an installed/community map group");
            if(category == 5) {
                bool found = false;
                for(size_t i = 0; i < dialog.entries.size(); ++i) if(dialog.entries[i].path == community) {
                    found = true;
                    dialog.mapList.setSelectedItem(static_cast<int>(i));
                    SDL_KeyboardEvent key{}; key.keysym.sym = SDLK_DELETE;
                    dialog.handleKeyPress(key);
                    menuRequire(!dialog.hasChildWindow() && existsFile(community), "Delete can remove a community original");
                }
                menuRequire(found, "Community group lost the installed workshop map");
            }
            menuCapture(dialog, "editor-library-group-" + std::to_string(category));
        }
    }
    const auto terrain = editor.getMap()(0, 0) == Terrain_Rock ? Terrain_Sand : Terrain_Rock;
    editor.performTerrainChange(0, 0, terrain);
    menuRequire(editor.getMap()(0, 0) == terrain, "Editor terrain edit was not applied");
    editor.saveMap(copy);
    editor.loadMap(copy);
    menuRequire(editor.getMap()(0, 0) == terrain, "Edited terrain did not survive saving the user copy");
    const INIFile edited(copy);
    menuRequire(edited.getStringValue("BASIC", "Author") == "Original map author"
                && edited.getStringValue("BASIC", "License") == "CC-BY-SA-4.0"
                && edited.getStringValue("Player1", "EditorPreserveUnknown") == "authored team data"
                && edited.getStringValue("CityScenario", "EditorPreserveUnknown") == "authored city data",
                "Edited copy stripped attribution, team data or city data");
    menuRequire(readCompleteFile(community) == protectedBytes, "Editing changed the community original");
    auto unit = std::find_if(editor.getUnitList().begin(), editor.getUnitList().end(),
        [](const auto& entry) { return entry.id == 999999; });
    menuRequire(unit != editor.getUnitList().end(), "Unsupported-facing test unit did not load");
    unit->health = 128;
    editor.saveMap(copy);
    const INIFile changedObjects(copy);
    const auto savedUnit = splitStringToStringVector(changedObjects.getStringValue("UNITS", "ID999999"));
    menuRequire(savedUnit.size() == 6 && savedUnit[2] == "128" && savedUnit[4] == "32",
                "Editing a unit lost its original facing or failed to save its health");
    {
        CustomPlaySetup setup; setup.mods = ModManager::instance().listModChoices(); setup.rules = effectiveGameOptions;
        CustomGameMenu chooser(false, false, &setup);
        chooser.onMapTypeChange(1);
        bool found = false;
        for(const auto visible : chooser.visibleMaps) if(chooser.mapEntries[visible].path == copy) found = true;
        menuRequire(found, "Skirmish chooser did not offer the edited user copy");
        menuCapture(chooser, "editor-library-user-copy");
    }
    for(const auto& path : {community, copy, collision}) {
        fs::remove(path); fs::remove(path + ".workshop.ini");
    }
    for(const auto& pak : pakHashes)
        menuRequire(Dune2RAssetManager::sha256File(pak.first) == pak.second, "Editor round trips changed a shipped PAK");
    menuRequire(loaded > 0, "No shipped maps round-tripped through the real editor loader");
    menuRequire(ModManager::instance().setActiveMod(previousMod), "Editor fixture did not restore the gameplay mod");
    SDL_Log("EDITOR_MAP_ROUND_TRIP: %d fully editable, %d with protected normalized collections, %d explicitly refused; %d loaded/saved/reloaded, source INI bytes and PAK hashes unchanged",
            loaded - locked, locked, refused, loaded);
}
void verifySavedUserMapLists() {
    namespace fs=std::filesystem;
    menuRequire(std::getenv("DUNECITY_USERDIR")!=nullptr,"Map list check needs an isolated profile");
    const auto directory=fs::path(std::getenv("DUNECITY_USERDIR"))/"maps/singleplayer";
    fs::create_directories(directory);
    const std::array<std::string,2> names={"map-list-regression-New-Beginning","map-list-regression-BigCityLife"};
    const std::array<std::string,2> labels={"4P - 192x192 - New Beginning","4P - 192x192 - BigCityLife"};
    std::array<std::string,2> contents;
    for(int i=0;i<2;++i) {
        std::string bytes="[BASIC]\nVersion=2\nMod=vanilla\nName="+labels[i]+"\n[MAP]\nSizeX=192\nSizeY=192\n";
        for(int y=0;y<192;++y) {
            std::string row(192,'%');
            if(i==1 && y==0)row[0]='-'; // distinct playable content, not a duplicate copy
            const auto number=std::to_string(1000+y).substr(1);
            bytes+=number+"="+row+"\n";
        }
        for(int h=1;h<=4;++h)bytes+="[Player"+std::to_string(h)+"]\nCredits=2000\n";
        contents[i]=bytes;
        {std::ofstream map(directory/(names[i]+".ini"));map<<bytes;}
        {std::ofstream metadata(directory/(names[i]+".ini.workshop.ini"));
         metadata<<"[Workshop]\nName="<<labels[i]<<"\nMod=dunecity\nVersion=2\nImmutable=false\n";}
    }
    {
        LoadMapWindow editor;
        editor.onMapTypeChange(0);
        for(const auto& name:names) {
            bool present=false;
            for(int i=0;i<editor.mapList.getNumEntries();++i)
                if(editor.mapList.getEntry(i)==name)present=true;
            menuRequire(present,"Editor lost a saved map");
        }
        for(int i=0;i<editor.mapList.getNumEntries();++i)
            menuRequire(editor.mapList.getEntry(i).find(".ini.workshop")==std::string::npos,
                "Editor listed revision metadata as a map");
        menuCapture(editor,"saved-user-maps-editor");
    }
    {
        CustomPlaySetup setup;setup.mods=ModManager::instance().listModChoices();setup.rules=effectiveGameOptions;
        CustomGameMenu browser(false,false,&setup);
        browser.onMapTypeChange(1);
        browser.mapModFilter.setSelectedItem(3); // DuneCity
        browser.mapSizeFilter.setSelectedItem(3); // 192
        browser.mapPlayersFilter.setSelectedItem(4);
        browser.rebuildMapList();
        for(int n=0;n<2;++n) {
            bool present=false;
            for(const auto visible:browser.visibleMaps) {
                const auto& entry=browser.mapEntries[visible];
                if(fs::path(entry.path).filename()==names[n]+".ini") {
                    present=true;
                    menuRequire(entry.metadata.dependency=="dunecity","Authored dependency changed");
                    if(n==0)menuRequire(entry.metadata.mod=="vanilla","Filtering rewrote map category");
                }
            }
            menuRequire(present,"DuneCity filter lost an authored saved map");
        }
        menuCapture(browser,"saved-user-maps-custom-game");
    }
    for(int i=0;i<2;++i) {
        const auto path=directory/(names[i]+".ini");
        menuRequire(readCompleteFile(path.string())==contents[i],"Browsing modified a saved map");
        fs::remove(path);fs::remove(path.string()+".workshop.ini");
    }

    // Global copies must remain usable on a fresh profile without the author's
    // private Workshop cache. Catalogue hints are not a pinned revision.
    {
        CustomPlaySetup setup;setup.mods=ModManager::instance().listModChoices();setup.rules=effectiveGameOptions;
        CustomGameMenu browser(false,false,&setup);
        browser.onMapTypeChange(0); // installed single-player maps
        browser.mapModFilter.setSelectedItem(3); // DuneCity, all sizes and slot counts
        browser.rebuildMapList();
        const std::array<const char*,11> bundled={
            "2P - 128x128 Four Quadrants.ini", "4P - 128x128 - 4 corners.ini",
            "4P - 192x192 - BigCityLife.ini", "4P - 192x192 - DuneCity.ini",
            "4P - 192x192 - New Beginning.ini", "4P - 384x384 - new beginning.ini",
            "5P - 256x256 - test.ini", "8P - 128x128 - city seige.ini",
            "8P - 256x256 - Colonists.ini", "8P - 384x384 - Colonist.ini",
            "3P - 192x192 - 3waysplit.ini"};
        for(const auto* name:bundled) {
            bool present=false;
            for(const auto visible:browser.visibleMaps) {
                const auto& entry=browser.mapEntries[visible];
                if(fs::path(entry.path).filename()!=name)continue;
                present=true;
                menuRequire(entry.metadata.dependency=="dunecity","Bundled scenario lost its authored mod");
                const auto before=readCompleteFile(entry.path);
                GameInitSettings init(name,before,false,setup.rules);
                menuRequire(!WorkshopGameContent::applyMapRevisionForSelectedMod(entry.path,init),
                    "Catalogue-only metadata became a pinned revision");
                menuRequire(init.getMapRevisionHash().empty(),"Fresh scenario unexpectedly needs an old revision");
                menuRequire(readCompleteFile(entry.path)==before,"Selecting a bundled map changed its contents");
            }
            if(!present) throw std::runtime_error(std::string("Global DuneCity list lost ")+name);
        }
        menuCapture(browser,"bundled-user-scenarios");
    }

    // A missing nonempty revision must still fail instead of silently starting
    // the unpinned map. Only catalogue metadata with no hash uses the fallback.
    const auto bad=directory/"map-list-bad-revision.ini";
    {std::ofstream map(bad);map<<contents[0];}
    {std::ofstream metadata(bad.string()+".workshop.ini");
     metadata<<"[Workshop]\nMod=dunecity\nHash="<<std::string(64,'f')<<"\n";}
    bool rejected=false;
    try {
        GameInitSettings init(bad.filename().string(),contents[0],false,effectiveGameOptions);
        WorkshopGameContent::applyMapRevisionForSelectedMod(bad.string(),init);
    } catch(const std::exception&) {rejected=true;}
    menuRequire(rejected,"Invalid pinned revision was silently accepted");
    fs::remove(bad);fs::remove(bad.string()+".workshop.ini");
    verifyEditorInstalledMaps();
}
