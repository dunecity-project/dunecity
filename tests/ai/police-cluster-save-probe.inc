// Exact-save diagnostics only; never linked into the shipped executable.
// Stefan's save police-20261129 (2026-11-29): "it seems to plan but not think about what is already being
// planned to be built so it builds 5 police in same spot". Continue it and report, per QuantBot house, its
// police stations standing, ordered (queued as an ordinary order; with the order's site when it has one) and
// planned (AiPlanBuilding), and every station site that appears during the run beside another of the
// house's stations: the same or a neighbouring 6-tile police block, where one station already removes
// nearly all crime. tests/ai/police-cluster-save.py asserts the arms.

namespace PoliceClusterSave {

constexpr int kBlock = DuneCity::kPoliceMapBlockSize;

struct Site { Coord at; char state; };  // 's' standing, 'o' ordered (its site), 'p' planned

const QuantBot* bot(const House* house) {
    for (const auto& player : house->getPlayerList())
        if (const auto* candidate = dynamic_cast<const QuantBot*>(player.get())) return candidate;
    return nullptr;
}

struct Census {
    int standing = 0, queued = 0, planned = 0, sited = 0;
    std::vector<Site> sites;
};

Census census(const House* house, const QuantBot* quantBot) {
    Census result;
    for (const auto* structure : structureList) {
        if (structure->getOwner() != house) continue;
        if (structure->getItemID() == Structure_PoliceStation && structure->getHealth() > 0) {
            ++result.standing;
            result.sites.push_back({structure->getLocation(), 's'});
        }
        if (!structure->isABuilder()) continue;
        for (const auto& entry : static_cast<const BuilderBase*>(structure)->getProductionQueue()) {
            if (entry.itemID != Structure_PoliceStation) continue;
            if (entry.reservationID != 0 && !entry.reservationFailed) {
                ++result.planned;
                result.sites.push_back({Coord(entry.plotX, entry.plotY), 'p'});
            } else {
                ++result.queued;
            }
        }
    }
    for (const auto& [yard, site] : quantBot->reservedStructures)
        if (site.item == Structure_PoliceStation && site.location.isValid()) {
            ++result.sited;
            result.sites.push_back({site.location, 'o'});
        }
    return result;
}

bool beside(Coord a, Coord b) {
    return std::abs(a.x / kBlock - b.x / kBlock) + std::abs(a.y / kBlock - b.y / kBlock) <= 1;
}

/// Pairs of distinct station sites beside one another, and the largest group around one site.
std::pair<int, int> clusters(const std::vector<Site>& sites) {
    std::vector<Coord> distinct;
    for (const auto& site : sites)
        if (std::find(distinct.begin(), distinct.end(), site.at) == distinct.end()) distinct.push_back(site.at);
    int pairs = 0, largest = distinct.empty() ? 0 : 1;
    for (size_t i = 0; i < distinct.size(); ++i) {
        int group = 1;
        for (size_t j = 0; j < distinct.size(); ++j) {
            if (i == j || !beside(distinct[i], distinct[j])) continue;
            ++group;
            if (j > i) ++pairs;
        }
        largest = std::max(largest, group);
    }
    return {pairs, largest};
}

struct Track {
    std::vector<Coord> known;  // every site seen so far, whatever its state
    int added = 0, newClusters = 0;
};

void sample(Game& game, const char* phase, Uint32 first, const std::array<Track, NUM_HOUSES>& tracks) {
    for (int h = 0; h < NUM_HOUSES; ++h) {
        const House* house = game.getHouse(h);
        const QuantBot* quantBot = house ? bot(house) : nullptr;
        if (!quantBot || !house->isAlive()) continue;
        const Census now = census(house, quantBot);
        const auto [pairs, largest] = clusters(now.sites);
        SDL_Log("POLICE_CLUSTER_SAVE: %s", AITelemetry::Record().set("phase", phase).set("house", h)
            .set("cycle", game.getGameCycleCount()).set("elapsed", game.getGameCycleCount() - first)
            .set("plan_active", int(quantBot->planBuildingActive()))
            .set("standing", now.standing).set("queued", now.queued).set("planned", now.planned)
            .set("sited", now.sited).set("pairs", pairs).set("largest", largest)
            .set("added", tracks[h].added).set("new_clusters", tracks[h].newClusters).json().c_str());
    }
}

void check(Game& game, std::array<Track, NUM_HOUSES>& tracks) {
    for (int h = 0; h < NUM_HOUSES; ++h) {
        const House* house = game.getHouse(h);
        const QuantBot* quantBot = house ? bot(house) : nullptr;
        if (!quantBot) continue;
        const Census now = census(house, quantBot);
        auto& track = tracks[h];
        for (const auto& site : now.sites) {
            if (std::find(track.known.begin(), track.known.end(), site.at) != track.known.end()) continue;
            track.known.push_back(site.at);
            ++track.added;
            const Site* neighbour = nullptr;
            for (const auto& other : now.sites)
                if (other.at != site.at && beside(other.at, site.at)) { neighbour = &other; break; }
            SDL_Log("POLICE_CLUSTER_SAVE_SITE: house=%d x=%d y=%d state=%c cluster=%d near_x=%d near_y=%d near_state=%c "
                "cycle=%u", h, site.at.x, site.at.y, site.state, int(neighbour != nullptr),
                neighbour ? neighbour->at.x : -1, neighbour ? neighbour->at.y : -1, neighbour ? neighbour->state : '-',
                game.getGameCycleCount());
            if (neighbour) ++track.newClusters;
        }
    }
}

} // namespace PoliceClusterSave

void runPoliceClusterSave(Game& game, int minutes) {
    using namespace PoliceClusterSave;
    const Uint32 first = game.getGameCycleCount();
    std::array<Track, NUM_HOUSES> tracks{};
    for (int h = 0; h < NUM_HOUSES; ++h) if (const House* house = game.getHouse(h))
        if (const QuantBot* quantBot = bot(house))
            for (const auto& site : census(house, quantBot).sites)
                if (std::find(tracks[h].known.begin(), tracks[h].known.end(), site.at) == tracks[h].known.end())
                    tracks[h].known.push_back(site.at);
    sample(game, "loaded", first, tracks);
    const Uint32 end = first + MILLI2CYCLES(minutes * 60000);
    Uint32 next = first + MILLI2CYCLES(60000);
    while (!game.finished && game.getGameCycleCount() < end) {
        game.updateGameState();
        // A site appears when a yard orders or plans its station, or one is placed, and lasts until the
        // station stands, far longer than the eight cycles between checks.
        if (game.getGameCycleCount() % 8 == 0) check(game, tracks);
        if (game.getGameCycleCount() >= next) {
            sample(game, "sample", first, tracks);
            next += MILLI2CYCLES(60000);
        }
    }
    check(game, tracks);
    sample(game, "finished", first, tracks);
    SDL_Log("CAMPAIGN_BALANCE_RESULT: level=1 seed=%u attack_percent=100 partner=hard enemy=hard cycle=%u outcome=police_cluster_save",
        game.getGameInitSettings().getRandomSeed(), game.getGameCycleCount());
}
