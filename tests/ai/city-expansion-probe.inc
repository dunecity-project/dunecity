// AiParallelYards and AiRockExpansion (docs/handover/2026-11-29-ai-city-expansion.md) on real engine frames.
// QuantBot::build orders, the Heavy Factory produces, QuantBot::manageMcv drives and MCV::doDeploy founds every
// yard; the fixture only sets the conditions (tax income, zone demand, pollution, the passing of time) and reads
// what the AI did. Its field is isolated as in the MCV deployment fixture (section 7): the unit and structure
// lists hold only fixture objects, every other rock on the map is retired to sand, and the field holds the AI's
// home rock and one free formation across open sand.
#include <dunecity/CityConstants.h>
#include <dunecity/CityEffects.h>
#include <dunecity/CitySimulation.h>
#include <players/CityExpansionPolicy.h>
#include <players/QuantBotBuildPass.h>
#include <players/QuantBotColonisationPolicy.h>
#include <players/QuantBotBuildPolicy.h>
#include <structures/BuilderBase.h>
#include <units/MCV.h>

#include <set>

namespace {

class CityExpansionField {
public:
    // The home rock and the free formation, [x0,x1) x [y0,y1) inside the field. Twenty-two tiles of sand
    // between them are far beyond the two-tile build range: the second formation is reached only by an MCV.
    static constexpr int fieldX=52, fieldY=18, homeX0=1, homeX1=15, farX0=37, farX1=51, rockY0=2, rockY1=16;

    Game& game;
    const char* tag;
    House* house=nullptr;
    QuantBot* bot=nullptr;
    BuilderBase* factory=nullptr;
    DuneCity::CitySimulation* sim=nullptr;
    DuneCity::HouseCityState* city=nullptr;
    std::shared_ptr<QuantBotConfig> config;
    Coord ground=Coord::Invalid();

    CityExpansionField(Game& game,const char* tag) : game(game),tag(tag) {}
    CityExpansionField(const CityExpansionField&)=delete;
    CityExpansionField& operator=(const CityExpansionField&)=delete;
    ~CityExpansionField() {
        if(!isolated) return;
        unitList=savedUnits;structureList=savedStructures;
        house->numItem[Structure_HighTechFactory]=savedHighTech;
        house->numItem[Structure_RepairYard]=savedRepair;
        house->numItem[Structure_ConstructionYard]=savedYards;
        bot->configOverride=savedConfig;
    }

    void require(bool ok,const char* why) const {
        if(!ok) { SDL_Log("%s_FAIL: %s",tag,why); throw std::runtime_error(why); }
    }
    Coord at(int x,int y) const { return Coord(ground.x+x,ground.y+y); }
    bool onHome(Coord c) const {
        return c.x>=ground.x+homeX0 && c.x<ground.x+homeX1 && c.y>=ground.y+rockY0 && c.y<ground.y+rockY1;
    }
    bool onFar(Coord c) const {
        return c.x>=ground.x+farX0 && c.x<ground.x+farX1 && c.y>=ground.y+rockY0 && c.y<ground.y+rockY1;
    }
    /// East of the middle of the sand gap: the free formation's side (a zone may spill onto the sand beside it).
    bool farSide(Coord c) const { return c.x>=ground.x+(homeX1+farX0)/2; }
    void tick(int cycles) { for(int i=0;i<cycles;++i){game.processObjects();++game.gameCycleCount;} }
    bool alive(Uint32 id) const { return game.getObjectManager().getObject(id)!=nullptr; }
    StructureBase* place(Uint32 item,int x,int y) {
        auto* structure=house->placeStructure(NONE_ID,item,at(x,y).x,at(x,y).y,true,true);
        require(structure!=nullptr,"a fixture structure could not be placed");
        return structure;
    }
    /// The free tile nearest (x,y) of the same ground (rock or sand) inside the field: units the game has
    /// produced meanwhile may stand anywhere.
    Coord freeTile(int x,int y) const {
        const bool rock=currentGameMap->getTile(at(x,y).x,at(x,y).y)->isRock();
        for(int r=0;r<=6;++r)
            for(int dy=-r;dy<=r;++dy) for(int dx=-r;dx<=r;++dx) {
                if(std::max(std::abs(dx),std::abs(dy))!=r || x+dx<0 || x+dx>=fieldX || y+dy<0 || y+dy>=fieldY) continue;
                const auto* tile=currentGameMap->getTile(at(x+dx,y+dy).x,at(x+dx,y+dy).y);
                if(tile->isRock()==rock && !tile->hasAGroundObject()) return Coord(x+dx,y+dy);
            }
        require(false,"no free tile near a fixture spot");
        return Coord::Invalid();
    }
    /// A free 2x2 of home rock: no unit, structure or zone on any of its tiles.
    Coord freeHomeFootprint() const {
        for(int y=rockY0;y+1<rockY1;++y) for(int x=homeX0;x+1<homeX1;++x) {
            bool free=true;
            for(int dy=0;dy<2;++dy) for(int dx=0;dx<2;++dx)
                free=free && !currentGameMap->getTile(at(x+dx,y+dy).x,at(x+dx,y+dy).y)->hasAGroundObject();
            if(free) return Coord(x,y);
        }
        require(false,"no free footprint on the home rock");
        return Coord::Invalid();
    }
    UnitBase* spawn(Uint32 item,int x,int y) {
        const Coord spot=freeTile(x,y);
        auto* unit=house->createUnit(item,true);
        require(unit!=nullptr,"a fixture unit could not be created");
        unit->deploy(at(spot.x,spot.y));
        require(unit->getLocation()==at(spot.x,spot.y),"a fixture unit could not be placed");
        return unit;
    }
    /// Takes a unit out through the engine, so the house's counts stay right.
    void retire(UnitBase* unit) {
        const Uint32 id=unit->getObjectID();
        unit->setVisible(VIS_ALL,false);unit->destroy();
        game.processObjects();
        bot->mcvExpansionSites.erase(id);bot->mcvSurveyCycles.erase(id);bot->lastMcvTrace.erase(id);
    }
    void fund(int credits) { house->storedCredits=0;house->cityCredits=0;house->startingCredits=credits; }
    std::vector<StructureBase*> yards() const {
        std::vector<StructureBase*> found;
        for(auto* structure:structureList)
            if(structure->getOwner()==house && structure->getItemID()==Structure_ConstructionYard) found.push_back(structure);
        return found;
    }
    std::vector<MCV*> mcvs() const {
        std::vector<MCV*> found;
        for(auto* unit:unitList)
            if(unit->getOwner()==house && unit->getItemID()==Unit_MCV) found.push_back(static_cast<MCV*>(unit));
        return found;
    }
    int queuedMcvs() const {
        int queued=0;
        for(const auto& order:factory->getProductionQueue()) if(order.itemID==Unit_MCV) ++queued;
        return queued;
    }
    static void cancelAll(BuilderBase* builder) {
        builder->doSetOnHold(false);
        while(builder->getProductionQueueSize()) builder->doCancelItem(builder->getCurrentProducedItem());
    }
    void clearQueues() {
        for(auto* structure:structureList)
            if(structure->getOwner()==house && structure->isABuilder()) cancelAll(static_cast<BuilderBase*>(structure));
    }
    /// One planning pass from a fresh survey, with empty queues and the given cash.
    void survey(int credits) {
        clearQueues();
        fund(credits);
        bot->builderPlaceLocations.clear();bot->reservedStructures.clear();bot->clearPlacementCache();
        bot->rockSurveyCycle=std::numeric_limits<Uint32>::max();
        bot->build(0);
    }
    void useSwitches(bool parallelYards,bool rockExpansion) {
        config->force.aiParallelYards=parallelYards;
        config->force.aiRockExpansion=rockExpansion;
    }
    /// Tax income net of upkeep per minute, as the build pass forecasts it (QuantBot::planCapitalForecast).
    int netIncome() const {
        const int tax=DuneCity::annualPerMinute(DuneCity::computeAnnualTaxRevenue(city->taxBaseEighths,
            sim->getCityTax(house->getHouseID()),city->avgLandValue));
        return tax-house->getPowerRequirement()/8-DuneCity::annualPerMinute(city->lastPoliceExpense);
    }
    /// The smallest tax base whose net income reaches perMinute (none at all for perMinute <= 0).
    int setIncome(int perMinute) {
        city->taxBaseEighths=0;
        if(perMinute<=0) return netIncome();
        int low=0,high=8;
        city->taxBaseEighths=high;
        while(netIncome()<perMinute) { low=high;high*=2;city->taxBaseEighths=high; }
        while(high-low>1) {
            const int middle=low+(high-low)/2;
            city->taxBaseEighths=middle;
            (netIncome()<perMinute ? low : high)=middle;
        }
        city->taxBaseEighths=high;
        return netIncome();
    }

    void setUp(int homeYards) {
        house=pLocalHouse;
        require(house!=nullptr,"the fixture needs a local house");
        for(const auto& player:house->getPlayerList())
            if(auto* candidate=dynamic_cast<QuantBot*>(player.get())) bot=candidate;
        require(bot!=nullptr,"the fixture needs a QuantBot on the local house");
        // City rules in a custom game, as in Stefan's match, for a Brutal house.
        game.citySimEnabled_=true;
        if(!game.citySimulation_) {
            game.citySimulation_=std::make_unique<DuneCity::CitySimulation>();
            game.citySimulation_->init(currentGameMap->getSizeX(),currentGameMap->getSizeY());
        }
        game.gameType=GameType::CustomGame;
        bot->gameMode=QuantBot::GameMode::Custom;
        bot->role=AIRole::Both;
        bot->difficulty=QuantBot::Difficulty::Brutal;
        sim=game.getCitySimulation();
        city=&sim->houseState_[house->getHouseID()];

        for(int y=1;y+fieldY+1<currentGameMap->getSizeY() && ground.isInvalid();++y)
            for(int x=1;x+fieldX+1<currentGameMap->getSizeX() && ground.isInvalid();++x) {
                bool clear=true;
                for(int dy=-1;dy<=fieldY && clear;++dy)
                    for(int dx=-1;dx<=fieldX && clear;++dx)
                        if(currentGameMap->getTile(x+dx,y+dy)->hasAGroundObject()) clear=false;
                if(clear) ground=Coord(x,y);
            }
        require(ground.isValid(),"the fixture needs a clear field");

        // Isolation: only fixture objects exist for the AI and the game loop. Build range uses tile
        // ownership, so every other anchor and every other rock on the map is retired as well.
        savedUnits=unitList;savedStructures=structureList;
        savedHighTech=house->numItem[Structure_HighTechFactory];
        savedRepair=house->numItem[Structure_RepairYard];
        // The house's own map yards are retired with the rest; the yard count the AI reads is the fixture's.
        savedYards=house->numItem[Structure_ConstructionYard];
        house->numItem[Structure_ConstructionYard]=0;
        savedConfig=bot->configOverride;
        isolated=true;
        unitList.clear();structureList.clear();
        for(int y=0;y<currentGameMap->getSizeY();++y)
            for(int x=0;x<currentGameMap->getSizeX();++x) {
                auto* tile=currentGameMap->getTile(x,y);
                tile->setOwner(INVALID);
                if(!tile->hasAStructure()) {tile->setType(Terrain_Sand);tile->setRoad(false);}
            }
        for(int y=rockY0;y<rockY1;++y) {
            for(int x=homeX0;x<homeX1;++x) currentGameMap->getTile(at(x,y).x,at(x,y).y)->setType(Terrain_Rock);
            for(int x=farX0;x<farX1;++x) currentGameMap->getTile(at(x,y).x,at(x,y).y)->setType(Terrain_Rock);
        }
        bot->reservedStructures.clear();bot->recentStructureLosses.clear();
        bot->mcvExpansionSites.clear();bot->mcvSurveyCycles.clear();bot->lastMcvTrace.clear();
        bot->clearPlacementCache();
        bot->planningBuilder=NONE_ID;
        bot->availableBaseRock=0;bot->availableBaseFootprints=0;bot->baseProductionRoomBlocked=false;
        bot->rockSurveyCycle=std::numeric_limits<Uint32>::max();
        bot->lastCalculatedSpice=0;
        bot->cityExpansion={};
        bot->cityLessons.economyFirstActiveNow=false;

        // The base: its yards, a real Heavy Factory (MCVs are ordered from one) and Rocket Turrets that put the
        // whole home rock in build range (the MCV fixture's roomy base). The rest of the advanced core the
        // colonisation gate asks for is counted, as the MCV fixture counts it.
        for(int i=0;i<homeYards;++i) place(Structure_ConstructionYard,2+3*i,3);
        factory=static_cast<BuilderBase*>(place(Structure_HeavyFactory,2+3*homeYards,3));
        factory->curUpgradeLev=factory->getMaxUpgradeLevel();factory->updateBuildList();
        require(factory->getBuildItem(Unit_MCV)!=nullptr,"the Heavy Factory does not offer MCVs");
        for(Coord post:{Coord(13,3),Coord(13,9),Coord(13,14),Coord(7,9),Coord(7,14),Coord(2,14),Coord(2,9)})
            place(Structure_RocketTurret,post.x,post.y);
        house->numItem[Structure_HighTechFactory]=1;
        house->numItem[Structure_RepairYard]=1;
        house->producedPower=10000;
        // An established city's worker fleet (the colonisation gate), on the sand between the formations.
        for(int worker=0;house->getNumItems(Unit_Harvester)<4;++worker) spawn(Unit_Harvester,20,3+worker);
        bot->dangerUpdated=std::numeric_limits<Uint32>::max();
        bot->refreshTacticalDanger();
        config=std::make_shared<QuantBotConfig>(bot->botConfig());
        config->force.aiParallelYardsCap=CityExpansionPolicy::kDefaultYardCap;
        config->force.economyFirst=false;   // the plain base rules are the floor these cases measure against
        bot->configOverride=config;
        useSwitches(false,false);
        // A Brutal house past its opening: the opening combat budget no longer postpones capacity MCVs.
        bot->initialItemCount[Structure_HeavyFactory]=1;
        require(!bot->openingCombatBudgetActive(),"the opening combat budget still postpones capacity MCVs");
        require(bot->expansionDefenceReady(),"the fixture needs the expansion gate open");
        // No zone demand and no tax until a case sets them; land value at the forecast default.
        city->resValve=0;city->comValve=0;city->indValve=0;
        city->avgLandValue=128;city->taxBaseEighths=0;
    }

private:
    bool isolated=false;
    RobustList<UnitBase*> savedUnits;
    RobustList<StructureBase*> savedStructures;
    int savedHighTech=0, savedRepair=0, savedYards=0;
    std::shared_ptr<const QuantBotConfig> savedConfig;
};

} // namespace

// AiParallelYards: with the switch on, the yard target follows net income (one yard per 1,500 a minute) and a
// build backlog (every yard busy for more than 20 s: one yard more), and the MCVs are deployed at home. Off,
// the same city buys none. Two home yards are held on a queued order throughout the income cases: a held yard
// neither orders anything nor counts as busy, so only the income rule can act.
void runParallelYardsProbe(Game& game) {
    namespace P=CityExpansionPolicy;
    CityExpansionField f(game,"PARALLEL_YARDS");
    f.setUp(2);
    QuantBot* bot=f.bot;
    House* house=f.house;
    constexpr int credits=15000;   // below the 20,000 at which the base rules ask for five yards
    auto yardCount=[&]{ return int(f.yards().size()); };
    auto yardsAtHome=[&]{
        int home=0;
        for(const auto* yard:f.yards()) home+=f.onHome(yard->getLocation()) ? 1 : 0;
        return home;
    };
    // Held on the cheapest structure its real build list offers, so a build-list refresh keeps the order.
    auto hold=[&](StructureBase* structure){
        auto* yard=static_cast<BuilderBase*>(structure);
        CityExpansionField::cancelAll(yard);
        Uint32 item=NONE_ID;
        Uint32 price=std::numeric_limits<Uint32>::max();
        for(const auto& offer:yard->getBuildList())
            if(isStructure(offer.itemID) && offer.price>0 && offer.price<price) { item=offer.itemID;price=offer.price; }
        f.require(item!=Uint32(NONE_ID),"a yard offers no structure to hold");
        yard->doProduceItem(item,false);
        yard->doSetOnHold(true);
        f.require(yard->getProductionQueueSize()==1 && yard->isOnHold(),"a yard could not be held on its order");
    };
    f.survey(credits);
    for(auto* yard:f.yards()) hold(yard);
    f.require(bot->availableBaseRock>=48 && !bot->baseBuiltOut() && !bot->baseProductionRoomBlocked,
        "the home rock must be roomy, or the base rules would want a yard themselves");
    f.require(bot->rockExpansionSite.isValid() && bot->colonySiteOpen(),
        "the free formation must be open, or the yard-share case below tests nothing");
    f.require(QuantBotBuildPolicy::cityConstructionYardTarget(credits,0,0,0)==1,
        "the base rules must ask for one yard, below the two standing");

    // Runs the real loop for up to `seconds`: a build pass every 25 cycles at the given net income, manageMcv
    // for every MCV every 50. Stops once `want` yards stand with no MCV produced or queued.
    std::set<Uint32> produced;
    int income=0;
    auto run=[&](int perMinute,int want,int seconds){
        const Uint32 deadline=game.getGameCycleCount()+MILLI2CYCLES(seconds*1000);
        while(game.getGameCycleCount()<deadline) {
            if(game.getGameCycleCount()%25==0) {
                f.fund(credits);
                income=f.setIncome(perMinute);
                // Every yard, the new ones too, stays held: only the income rule may act.
                for(auto* yard:f.yards()) {
                    const auto* builder=static_cast<const BuilderBase*>(yard);
                    if(builder->getProductionQueueSize()!=1 || !builder->isOnHold()) hold(yard);
                }
                bot->build(0);
            }
            for(auto* mcv:f.mcvs()) {
                produced.insert(mcv->getObjectID());
                if(game.getGameCycleCount()%50==0) bot->manageMcv(mcv);
            }
            f.tick(1);
            if(want>0 && yardCount()>=want && f.mcvs().empty() && f.queuedMcvs()==0) return;
        }
    };

    // Off: income worth five yards, and nothing is bought.
    run(7000,0,40);
    f.require(income>=6000 && income<7500,"the fixture could not set an income worth five yards");
    f.require(yardCount()==2 && produced.empty() && f.queuedMcvs()==0,
        "Switch off: income alone bought an MCV");
    // A formation holding its share of yards sends a further MCV to new rock (the existing rule); with the switch
    // on, further yards are production capacity and stay home.
    {
        auto* mcv=static_cast<MCV*>(f.spawn(Unit_MCV,10,7));
        f.require(bot->yardsOnFormation(mcv->getLocation())==QuantBotColonisationPolicy::kYardsPerFormation,
            "the home formation must hold exactly its share of yards");
        f.require(bot->colonyMissionDue(mcv),"Switch off: a formation holding its share kept a further MCV at home");
        f.useSwitches(true,false);
        f.require(!bot->colonyMissionDue(mcv),"Switch on: a further production yard was sent away from home");
        f.useSwitches(false,false);
        f.retire(mcv);
    }

    // On: 4,000 a minute is three yards. One MCV is bought, deployed at home, and no more follow.
    f.useSwitches(true,false);
    CityExpansionField::cancelAll(f.factory);
    run(4000,3,300);
    f.require(income>=3001 && income<=4500,"the fixture could not set an income worth three yards");
    f.require(yardCount()==3 && yardsAtHome()==3 && produced.size()==1,
        "Switch on: 4,000 a minute did not become exactly one more yard at home");
    f.require(bot->cityExpansion.parallelBase==1,"the base rules' own target was not the floor");
    run(4000,0,20);
    f.require(yardCount()==3 && produced.size()==1 && f.queuedMcvs()==0,"Switch on: an MCV beyond the target");
    SDL_Log("PARALLEL_YARDS_CASE: case=income income=%d yards=%d mcvs=%d",income,yardCount(),int(produced.size()));

    // On: 7,000 a minute is five yards.
    run(7000,5,420);
    f.require(income>=6001 && income<=7500,"the fixture could not set an income worth five yards");
    f.require(yardCount()==5 && yardsAtHome()==5 && produced.size()==3,
        "Switch on: 7,000 a minute did not become exactly five yards at home");
    run(7000,0,20);
    f.require(yardCount()==5 && produced.size()==3 && f.queuedMcvs()==0,"Switch on: an MCV beyond the target");
    SDL_Log("PARALLEL_YARDS_CASE: case=income income=%d yards=%d mcvs=%d",income,yardCount(),int(produced.size()));

    // Backlog: no income at all, and every yard busy on a building that takes longer than the 20 s wait.
    const int houseID=house->getHouseID();
    auto buildCycles=[&](Uint32 item){
        return std::max(1,DuneCity::getCityBuildTime(int(item),game.objectData.data[item][houseID].buildtime))*15;
    };
    Uint32 longest=NONE_ID;
    for(Uint32 item:{Structure_Palace,Structure_Stadium,Structure_StarPort,Structure_HighTechFactory,Structure_IX})
        if(longest==Uint32(NONE_ID) || buildCycles(item)>buildCycles(longest)) longest=item;
    f.require(buildCycles(longest)>MILLI2CYCLES(P::kBacklogSeconds*1000),"no building takes longer than the wait");
    auto busy=[&](StructureBase* structure){
        auto* yard=static_cast<BuilderBase*>(structure);
        CityExpansionField::cancelAll(yard);
        yard->upgrading=false;   // an upgrade is paid off within 600 cycles: such a yard is never backlogged
        if(!yard->getBuildItem(longest)) yard->buildList.push_back(BuildItem(longest,3000));
        yard->doProduceItem(longest,false);
        f.require(yard->getCurrentProducedItem()==longest && !yard->isOnHold(),"a yard could not start its order");
    };
    for(auto* yard:f.yards()) busy(yard);
    f.fund(credits);
    income=f.setIncome(0);
    f.require(income<=0,"the backlog case must run without income");
    f.require(bot->yardBuildBacklog(),"five yards busy for longer than the wait are no backlog");
    CityExpansionField::cancelAll(f.factory);
    bot->build(0);
    f.require(f.queuedMcvs()==1,"Switch on: a backlog on every yard ordered no MCV");
    CityExpansionField::cancelAll(f.factory);
    f.useSwitches(false,false);
    f.fund(credits);
    bot->build(0);
    f.require(f.queuedMcvs()==0,"Switch off: a backlog ordered an MCV");
    // One idle yard: no backlog, no MCV.
    f.useSwitches(true,false);
    CityExpansionField::cancelAll(static_cast<BuilderBase*>(f.yards().front()));
    f.require(!bot->yardBuildBacklog(),"an idle yard counted as backlog");
    CityExpansionField::cancelAll(f.factory);
    f.fund(credits);
    bot->build(0);
    f.require(f.queuedMcvs()==0,"Switch on: an MCV with a yard idle and no income");
    SDL_Log("PARALLEL_YARDS_PASS: house=%d yards=%d mcvs=%d base=%d backlog_item=%u",houseID,yardCount(),
        int(produced.size()),bot->cityExpansion.parallelBase,longest);
    SDL_Log("CAMPAIGN_BALANCE_RESULT: probe=parallel_yards outcome=passed");
}

// AiRockExpansion: a city that wants zones but has no legal zone site left at home, or whose zones have not
// grown for five minutes, buys an MCV and sends it (escorted) to free rock even though its home rock still has
// room for buildings; the colony then takes the city's zones. Off, or without zone demand, nothing moves.
// Zone sites at home are closed the way a real city closes them: pollution above the growth block over the home
// rock and the sand around it (residential and commercial zones refuse such ground, QuantBot::findPlaceLocation).
void runRockExpansionProbe(Game& game) {
    CityExpansionField f(game,"ROCK_EXPANSION");
    f.setUp(1);
    QuantBot* bot=f.bot;
    auto& state=bot->cityExpansion;
    constexpr int credits=30000;
    auto pollute=[&](int level){
        auto& layer=f.sim->pollutionDensityMap_;
        const int block=layer.getBlockSize();
        for(int y=std::max(0,f.ground.y-6);y<std::min(currentGameMap->getSizeY(),f.ground.y+CityExpansionField::fieldY+6);++y)
            for(int x=std::max(0,f.ground.x+CityExpansionField::homeX0-6);
                x<std::min(currentGameMap->getSizeX(),f.ground.x+CityExpansionField::homeX1+6);++x)
                layer.set(x/block,y/block,static_cast<uint8_t>(level));
    };
    auto settle=[&]{ f.survey(credits);f.clearQueues(); };

    // A. Switch on, no zone site at home, but no zone demand: nothing fires, and the stall clock does not run.
    f.useSwitches(false,true);
    pollute(255);
    settle();
    settle();
    f.require(!bot->findPlaceLocation(Structure_ZoneResidential).isValid(),
        "pollution must leave no residential zone site in the home build range");
    f.require(bot->availableBaseRock>=48 && bot->availableBaseFootprints>=QuantBotColonisationPolicy::kCrampedFootprints
        && !bot->baseProductionRoomBlocked && !bot->baseBuiltOut(),
        "the home rock must still have building room, or the old rules would colonise anyway");
    f.require(bot->rockExpansionSite.isValid() && f.onFar(bot->rockExpansionSite) && bot->colonySiteOpen(),
        "the free formation must be open");
    f.require(!state.zoneRoomExhausted && !state.noZoneSite,"No demand: the zone-room trigger fired");
    f.require(state.zoneGrowthCycle==game.getGameCycleCount(),"No demand: the stall clock kept running");
    f.require(!bot->colonisationMcvDue(0,0) && !bot->colonyMissionDue(nullptr),"No demand: a colonist was due");

    // B. Switch off, demand, no zone site at home: an MCV still grows the base where it stands, as before.
    f.useSwitches(false,false);
    f.city->resValve=1000;
    settle();
    settle();
    f.require(!state.zoneRoomExhausted && !state.noZoneSite,"Switch off: the zone-room trigger was kept");
    f.require(!bot->colonisationMcvDue(0,0),"Switch off: a colonist was due");
    {
        auto* mcv=static_cast<MCV*>(f.spawn(Unit_MCV,10,7));
        f.require(!bot->colonyMissionDue(mcv),"Switch off: an MCV was sent away from a roomy base");
        const Coord site=bot->findLocalDeploySite(mcv);
        f.require(site.isValid() && f.onHome(site),"Switch off: the MCV was offered no site at home");
        f.retire(mcv);
    }

    // C. Switch on, demand and zone sites at home, but no new zone for five minutes.
    pollute(0);
    f.useSwitches(false,true);
    settle();
    f.require(!state.noZoneSite && !state.zoneRoomExhausted,"Zone sites at home: the trigger fired");
    f.require(state.zoneGrowthCycle==game.getGameCycleCount(),"The stall clock did not start");
    f.tick(MILLI2CYCLES(CityExpansionPolicy::kZoneStallMinutes*60000)-1);
    settle();
    f.require(!state.zoneRoomExhausted,"Zones that last grew a cycle under five minutes ago counted as stalled");
    f.tick(1);
    settle();
    f.require(state.zoneRoomExhausted && !state.noZoneSite,"Five minutes without a new zone did not fire the trigger");
    f.require(bot->colonisationMcvDue(0,0),"A stalled city was due no colonist");
    {
        auto* mcv=static_cast<MCV*>(f.spawn(Unit_MCV,10,7));
        bool byZoneRoom=false;
        f.require(bot->colonyMissionDue(mcv,&byZoneRoom) && byZoneRoom,"A stalled city kept its MCV at home");
        f.retire(mcv);
    }
    // A new zone restarts the clock: the trigger is off again at the next pass.
    {
        const Coord lot=f.freeHomeFootprint();
        f.place(Structure_ZoneResidential,lot.x,lot.y);
    }
    settle();
    f.require(!state.zoneRoomExhausted && state.zoneGrowthCycle==game.getGameCycleCount(),
        "A new zone did not end the stall");
    SDL_Log("ROCK_EXPANSION_CASE: case=stall zones=%d",state.zoneCount);

    // E. One formation (Alkozeltser 4 Cities' shared rock): a rock bridge joins home and the free formation, so its
    //    far end is our own formation. No zone site at home. Off, that is home ground and no site is offered. On,
    //    the far end at least kOwnFormationGap from the build range is offered, an MCV there is sent by
    //    AiRockExpansion alone, and the yard it founds is a colony of its own.
    {
        using F=CityExpansionField;
        // One row: it joins the formations but holds no 2x2 site of its own.
        auto bridge=[&](int type){
            for(int x=F::homeX1;x<F::farX0;++x) currentGameMap->getTile(f.at(x,F::rockY0).x,f.at(x,F::rockY0).y)->setType(type);
        };
        pollute(255);
        bridge(Terrain_Rock);
        f.require(bot->onOwnRockFormation(f.at(F::farX0+2,F::rockY0+4)),"The bridge did not join the formations");
        f.useSwitches(false,false);
        settle();
        settle();
        f.require(!bot->rockExpansionSite.isValid(),"Switch off: ground on our own formation was offered as new rock");
        f.useSwitches(false,true);
        settle();
        settle();
        f.require(state.noZoneSite && state.zoneRoomExhausted,"One formation: the trigger did not fire");
        const Coord site=bot->rockExpansionSite;
        f.require(site.isValid() && f.onFar(site) && bot->onOwnRockFormation(site) && bot->farFromBuildRange(site)
            && bot->colonySiteOpen(),"Switch on: the far end of our own formation was not offered");
        f.require(bot->colonisationMcvDue(0,0),"One formation: no colonist was due");
        auto* mcv=static_cast<MCV*>(f.spawn(Unit_MCV,site.x-f.ground.x,site.y-f.ground.y));
        f.require(mcv->getLocation()==site,"The MCV could not stand on the offered site");
        const Uint32 id=mcv->getObjectID();
        const Uint32 deadline=game.getGameCycleCount()+MILLI2CYCLES(10000);
        while(f.alive(id) && game.getGameCycleCount()<deadline) {
            if(game.getGameCycleCount()%50==0) bot->manageMcv(mcv);
            f.tick(1);
        }
        f.require(!f.alive(id),"The MCV on the far end did not deploy");
        f.require(currentGameMap->getTile(site)->hasAStructure() && state.colonies.size()==1
            && state.colonies.front().yard==site && state.colonies.front().own,
            "The yard on the far end of our own formation was not a colony of AiRockExpansion's own");
        SDL_Log("ROCK_EXPANSION_CASE: case=own_formation site=%d,%d",site.x,site.y);
        // Back to two formations and no colony for case D.
        currentGameMap->getTile(site)->getNonInfantryGroundObject()->destroy();
        game.processObjects();
        f.require(!currentGameMap->getTile(site)->hasAStructure(),"The far-end yard could not be removed");
        // A destroyed structure leaves its tiles owned (build range reads tile ownership): the far side is unowned
        // again, as the fixture set it up.
        for(int y=0;y<F::fieldY;++y) for(int x=F::farX0;x<F::fieldX;++x)
            currentGameMap->getTile(f.at(x,y).x,f.at(x,y).y)->setOwner(INVALID);
        f.require(!currentGameMap->isWithinBuildRange(site.x,site.y,f.house),"The far end stayed in build range");
        state.colonies.clear();
        bot->recentStructureLosses.clear();
        bridge(Terrain_Sand);
    }

    // D. Switch on, demand, and no zone site anywhere in the home build range: the city buys a colonist, sends it
    //    with its escort to the free formation, and the colony takes the city's zones.
    pollute(255);
    settle();
    f.require(state.noZoneSite && state.zoneRoomExhausted,"No zone site at home: the trigger did not fire");
    f.survey(credits);
    f.require(bot->colonisationMcvDue(0,0) && f.queuedMcvs()>=1,"No zone site at home: no colonist was bought");
    f.clearQueues();
    {
        // A spectator checkpoint carries the trigger exactly.
        const auto saved=state;
        const std::string checkpoint=game.saveObserverRuntime();
        state.zoneRoomExhausted=!saved.zoneRoomExhausted;state.noZoneSite=!saved.noZoneSite;
        state.zoneCount=saved.zoneCount+7;state.zoneGrowthCycle=saved.zoneGrowthCycle+11;
        state.zoneSurveyCycle=saved.zoneSurveyCycle+13;
        game.loadObserverRuntime(checkpoint);
        f.require(state.zoneRoomExhausted==saved.zoneRoomExhausted && state.noZoneSite==saved.noZoneSite
            && state.zoneCount==saved.zoneCount && state.zoneGrowthCycle==saved.zoneGrowthCycle
            && state.zoneSurveyCycle==saved.zoneSurveyCycle,"The observer checkpoint lost the zone-room trigger");
    }
    auto* colonist=static_cast<MCV*>(f.spawn(Unit_MCV,10,7));
    const Uint32 colonistID=colonist->getObjectID();
    bot->manageMcv(colonist);
    const auto assigned=bot->mcvExpansionSites.find(colonistID);
    f.require(assigned!=bot->mcvExpansionSites.end() && f.onFar(assigned->second),
        "No zone site at home: the MCV was not sent to the free formation");
    const Coord target=assigned->second;
    const auto sent=state.colonists.find(colonistID);
    f.require(sent!=state.colonists.end() && sent->second,
        "The colonist was not recorded as sent by AiRockExpansion alone");
    std::vector<UnitBase*> escorts{f.spawn(Unit_Tank,12,12),f.spawn(Unit_Tank,12,6)};
    ++game.gameCycleCount;   // The escort set is derived once per cycle.
    f.require(bot->colonistEscortCount(colonist)==2,"The two tanks were not assigned to escort the colonist");
    const Uint32 deadline=game.getGameCycleCount()+MILLI2CYCLES(300000);
    while(f.alive(colonistID) && game.getGameCycleCount()<deadline) {
        // QuantBot::update() order: the per-cycle escort upkeep, then the objects move.
        bot->keepColonistEscortsInPlace();
        game.processObjects();++game.gameCycleCount;
        if(!f.alive(colonistID)) break;
        if(game.getGameCycleCount()%50<1) {
            bot->manageMcv(colonist);
            for(auto* tank:escorts) bot->escortColonist(tank);
        }
    }
    f.require(!f.alive(colonistID),"The colonist never founded its yard");
    f.require(currentGameMap->getTile(target)->hasAStructure() && state.colonies.size()==1
        && state.colonies.front().yard==target && state.colonies.front().own,
        "No colony of AiRockExpansion's own stands on the free formation");
    for(auto* tank:escorts) f.retire(tank);
    auto colonyZones=[&]{
        int zones=0;
        for(const auto* structure:structureList)
            if(structure->getOwner()==f.house && DuneCity::isCityZoneStructure(structure->getItemID())
                && f.farSide(structure->getLocation())) ++zones;
        return zones;
    };
    const Uint32 zoneDeadline=game.getGameCycleCount()+MILLI2CYCLES(300000);
    while(colonyZones()==0 && game.getGameCycleCount()<zoneDeadline) {
        if(game.getGameCycleCount()%25==0) { f.fund(credits);bot->build(0); }
        f.tick(1);
    }
    f.require(colonyZones()>0,"The colony took none of the city's zones");
    settle();
    f.require(!state.noZoneSite && !state.zoneRoomExhausted,"The colony's room did not end the trigger");
    SDL_Log("ROCK_EXPANSION_PASS: house=%d colony=%d,%d colony_zones=%d zones=%d",f.house->getHouseID(),
        target.x,target.y,colonyZones(),state.zoneCount);
    SDL_Log("CAMPAIGN_BALANCE_RESULT: probe=rock_expansion outcome=passed");
}
