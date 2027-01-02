/*
 *  This file is part of Dune Legacy.
 *
 *  Dune Legacy is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  Dune Legacy is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with Dune Legacy.  If not, see <http://www.gnu.org/licenses/>.
 */

#ifndef NETWORKPACKETTYPES_H
#define NETWORKPACKETTYPES_H

/**
    Wire constants of the ENet protocol. Kept separate from NetworkManager.h so the packet
    admission policy can be included by code (and tests) that must not pull in the manager.
    These values are part of the legacy wire format - do not renumber them.
*/

#define NETWORKDISCONNECT_QUIT              1
#define NETWORKDISCONNECT_TIMEOUT           2
#define NETWORKDISCONNECT_PLAYER_EXISTS     3
#define NETWORKDISCONNECT_GAME_FULL         4
#define NETWORKDISCONNECT_PROTOCOL_MISMATCH 5

#define NETWORKPACKET_UNKNOWN               0
#define NETWORKPACKET_CONNECT               1
#define NETWORKPACKET_DISCONNECT            2
#define NETWORKPACKET_PEER_CONNECTED        3
#define NETWORKPACKET_SENDGAMEINFO          4
#define NETWORKPACKET_SENDNAME              5
#define NETWORKPACKET_CHATMESSAGE           6
#define NETWORKPACKET_CHANGEEVENTLIST       7
#define NETWORKPACKET_STARTGAME             8
#define NETWORKPACKET_COMMANDLIST           9
#define NETWORKPACKET_SELECTIONLIST         10
#define NETWORKPACKET_CONFIG_HASH           11
#define NETWORKPACKET_SETPATHBUDGET         12  // Phase 1.4: Budget negotiation
#define NETWORKPACKET_CLIENTSTATS           13  // Multiplayer: Client performance stats
#define NETWORKPACKET_MOD_INFO              14  // Host -> Client: mod name + checksums
#define NETWORKPACKET_MOD_REQUEST           15  // Client -> Host: request mod files
#define NETWORKPACKET_MOD_CHUNK             16  // Host -> Client: mod file chunk
#define NETWORKPACKET_MOD_COMPLETE          17  // Host -> Client: transfer complete
#define NETWORKPACKET_MOD_ACK               18  // Client -> Host: acknowledge mod sync complete
#define NETWORKPACKET_KEEPALIVE             19  // Periodic ping to keep NAT mappings alive

#define NETWORKPACKET_COOP_MISSION          20
#define NETWORKPACKET_JOIN_SYNC             21
#define NETWORKPACKET_JOIN_ACK              22

#define NETWORKPACKET_MATCH_CONTROL         23  // Host -> Clients: authoritative speed/pause state
#define NETWORKPACKET_MATCH_RESUME_REQUEST  24  // Client -> Host: ask to leave a pause
#define NETWORKPACKET_COOP_CAMPAIGN_CONTROL 25  // Direct peers only: mission readiness/advance
#define NETWORKPACKET_COOP_SETUP_TRANSFER   26  // Direct lobby only: chunked co-op checkpoint setup

// Network protocol version - increment when packet formats change
// Version 2: Added simMsAvg to NETWORKPACKET_CLIENTSTATS (5 fields instead of 4)
// Version 3: Added mod transfer packets (MOD_INFO, MOD_REQUEST, MOD_CHUNK, MOD_COMPLETE)
// Version 4: Fixed nine-house deterministic state and versioned visibility storage
// Version 11: Added MATCH_CONTROL and MATCH_RESUME_REQUEST. A paused simulation sends no
//             command lists, so the resume request cannot travel in the command stream and
//             needs its own packet; the authoritative reply carries the shared match settings
//             (wall-clock tick pacing and the pause/resume revision) a peer on version 10
//             would silently ignore.
// Version 12: MOD5 game setup carries construction-yard limits. Older peers
//             cannot enforce the rule and must not join the same simulation.
// Version 13: QuantBot population admission and growth ceilings change lockstep decisions.
// Version 14: Carryall approach, docking and turning change lockstep movement.
// Version 17: Dynasty projectile motion, detonation and splash rules.
// Version 18: Combined shared-helper population admission and projectile build.
// Version 19: All-difficulty emergency Starport MCV recovery changes AI orders.
// Version 20: Proactive crime/rocket coverage, opening economy and air defence AI.
// Version 21: Keep opening city growth alongside routine defence and supplier investment.
// Version 22: Sustainable policing budgets and core-first spice expansion.
// Version 23: Earned credits share refinery/silo capacity and are capped immediately.
// Version 24: Three-turret expansion sequencing, funding smoothing and source-aware refunds.
// Version 25: Map deduplication and mature AI storage prioritization.
// Version 26: AI progression, aircraft rescue and terrain-reachable Hunt targets.
// Version 27: Combined AI changes and Dynasty turret/launcher cadence.
// Version 28: Starport prerequisites change AI tech progression decisions.
// Version 29: Dynasty-aligned foundation and power degradation change simulation health.
// Version 30: Health-scaled windtraps, city land condition and AI concrete policy.
// Version 32: QuantBot anticipates queued demand and maintains a Vanilla power buffer.
// Version 33: QuantBot local MCV deployment decisions change.
// Version 34: City growth and air interception decisions, stadium requirement.
// Version 35: Space-driven QuantBot colonisation decisions.
// Version 36: Cramped city placement and Starport colonisation decisions.
// Version 37: Opening space, prompt MCV colonies and launcher air defence change AI orders.
// Version 38: Gas deviation targets aircraft at one shared chance for every house
//             and mode, so target selection and synchronized deviation draws differ.
// Version 39: Deviated units cannot request or enter repairs, changing AI orders.
// Version 40: Measured Deviator contribution. Captured Devastators are armed at the first
//             eligible AI scan and the deviation ledger is deterministic simulation state,
//             so peers on version 39 would diverge in both orders and saved state.
// 41: Shared ordinary damage/splash policy and the MOD6 original-damage rule.
// Version 42: Original Dune II ordinary ground damage option is active.
// Version 43: Pathfinding is sliced against a strict per-cycle node budget. The
//             nodes a cycle spends, the order routes are delivered in and the
//             suspended-search scheduler are all simulation state, so a peer on
//             version 42 would hand paths back on different cycles and diverge.
//             The observer runtime stream is version 6 for the same reason.
// Version 44: Fractional repairs finish at maximum HP. Explicit unit overrides
//             also change Brutal military production and count admission. Older
//             peers would compute different repair releases and AI orders.
// Version 45: Police patrol admission uses the effective game unit-category limits
//             instead of a separate 250-unit ceiling. Older peers can spawn different
//             patrols from the same command or AI tick.
// Version 47: A ground unit that has been on the same tile for thirty seconds of simulation
//             time while still wanting to move asks for a carryall, retrying on a throttle
//             rather than once per completed path search, and Stop now releases an outstanding
//             pickup booking. Which units are lifted, and on which cycle, is simulation state:
//             a peer on version 46 would keep driving a unit this build flies, and would hold a
//             booking this build cancels. The observer runtime stream is version 7 for the same
//             reason.
// 48: per-house spice income multipliers. The lobby gained a change-event type and
//     GameInitSettings gained the MOD7 block, so a 47 peer cannot decode either; the factor
//     also feeds the state digest, so an older peer would compute a different house hash.
// 49: carryall pickup keeps the actual passenger and releases replacement bookings;
//     deterministic containment recovery restores orphaned passengers from older matches.
//     Older peers would hide different units and disagree about house survival.
// 50: QuantBot army posture. A Custom Hard/Brutal house withdraws, assembles at
//     a protected rally and gates its offensive dispatch on an outnumbered front
//     and a share of its configured military value. Which units move, when a
//     wave leaves and where emplacements are built are all simulation state, so
//     a peer on 49 would issue different AI orders from the same cycle and the
//     two would diverge. The save layout is 9852 for the same reason.
// 51: Custom Hard/Brutal city batteries may replace eligible enemy-facing R/I/C
//     lots. Peers on 50 would preserve those lots and issue different orders.
// 54: Hunt launchers retain close-range spacing; rebuilt armies leave recovery
//     by strength. Older peers would issue different movement and attack orders.
// 55: Custom Hard/Brutal base attacks mobilise the whole ground army on Hunt,
//     retaining live invasion orders across repeated contacts. Older peers
//     send different troops and use different movement and attack orders.
// 56: Allow 2/3ms shared game speeds in GameInitSettings and MATCH_CONTROL.
//     Older peers reject these values; save and observer layouts are unchanged.
// 57: Wrap ground combat rotation after movement; older peers can generate an invalid
//     track direction and diverge or corrupt tile memory. Save/runtime layouts are unchanged.
// 58: QuantBot establishes city tax income before optional spice technology on
//     depleted maps. Older peers issue different construction and import orders
//     from the same state. Save and runtime layouts remain unchanged.
// 59: Needed civic buildings and nuclear power enter gradual-payment production
//     before their full price is saved. Older peers choose different construction
//     and spending orders. Save and runtime layouts remain unchanged.
// 60: Required city civics and their missing prerequisites outrank optional
//     spending, including between positive demand-clipping phases. Older peers
//     choose different construction orders. Save and runtime layouts are unchanged.
// 61: Micropolis city aircraft. The Airport launches them with the original
//     doAirport() odds from the shared simulation RNG, and both aircraft steer,
//     report traffic and retire on the original sprite clock. A peer on 60 draws
//     a different number of RNG values on the same cycle, flies the placeholder
//     orbit/flyover instead, and keeps up to three aircraft per house where this
//     build keeps one of each — so the two diverge immediately. The save layout
//     is 9853 for the same reason.
// 62: City airplanes retain off-map waypoints and fly out when their cruise
//     budget expires, instead of disappearing over the city. Changed routes,
//     retirement times and subsequent Airport RNG draws require matching peers.
//     The aircraft save layout remains 9853.
// 66: Victim-type performance changes kill completion rewards and subsequent AI
//     allocations. Reactive city Trooper/WOR production and rocket infantry Hunt
//     targeting also change lockstep decisions. Save and runtime layouts remain unchanged.
// 68: QuantBot MCVs reach through diagonal gaps, settle new rock once a formation
//     holds two yards without waiting for rocket cover, travel with an escort,
//     and production MCVs stop at that share. MCV, escort and purchase orders
//     change lockstep decisions. Save and runtime layouts remain unchanged.
// 69: QuantBot answers an attack on its building with the nearest free troops
//     instead of forcing the whole army across the map, sends them with a
//     hunt-toward order (UnitBase::doHuntToward) that attacks enemies met on the
//     way, and never re-scrambles a scrambled unit. New engine targeting and
//     save 9854.
// 70: The special-unit and unit-mix score blend no longer overflows int64 with large
//     lifetime combat evidence (it scales both weights down instead of wrapping), so
//     QuantBot production choices differ from 69 once that evidence is large.
//     Save and runtime layouts remain unchanged.
// 71: Modern RTS controls (docs/rts-controls.md): new commands CMD_UNIT_ATTACKMOVE,
//     CMD_UNIT_PATROL, CMD_UNIT_QUEUEORDER and CMD_BUILDER_SETREPEAT, attack mode HOLD,
//     and classic unit orders now record the unit's order queue. Save 9855.
// 71: Construction Yard pre-placement queue. CMD_BUILDER_RESERVE_PLACEMENT and
//     CMD_BUILDER_CANCEL_RESERVATION are new commands, and a reserved order is placed by
//     the simulation when it finishes, so a 70 peer cannot execute or replay them.
//     Save 9856.
// 71: Formation movement. New CMD_UNIT_FORMATION_MOVE (unit, slot, group token); every
//     unit order ends formation membership; formation members move at the group's
//     speed cap; QuantBot, campaign AI and AIPlayer group moves use formations. Save 9857.
// 72: Plan building sites is a match rule (GameOptionsClass::planBuildingSites, settings
//     marker MOD8). It is in the game-options hash, and with it off the executor refuses
//     CMD_BUILDER_RESERVE_PLACEMENT, so a 71 peer would accept reservations this peer
//     drops. Save 9858.
// 73: Formation shapes and hunting in formation. New CMD_UNIT_FORMATION_HUNT (unit, slot,
//     facing, order kind and group token) gives a group attack-move or patrol formation pace
//     and breaks it into a fight on contact; CMD_UNIT_FORMATION_MOVE carries the facing in
//     its top bits; members wait rather than step into a sonic unit's lane; AI group moves
//     use the Combined-arms shape. Save 9859.
// 74: Formation roles and one-speed march. Harvesters never join a formation (the formation
//     executors give them the plain order), siege tanks stand in the front row, MCVs take
//     the centre slot, a group forms up before it marches, every member keeps the slowest
//     member's pace (infantry included), members ahead of one that fell behind wait for it,
//     and only a sonic unit of the same type may stand in a sonic unit's lane; QuantBot
//     colonists march in formation with their escort. Save 9860.
// 75: Form up where they stand. CMD_UNIT_FORMATION_MOVE accepts order kind FormUp (3): the
//     slot is also the member's form-up tile, so the group walks straight into its shape
//     without a march. A 74 peer refuses the kind and would leave the units where they are.
//     Save 9861.
// 76: QuantBot hunt parties (Blob waves). WaveFormation accepts Blob: a Custom Hard/Brutal
//     QuantBot wave gathers, marches as one blob, releases into Hunt on contact, reforms and
//     falls back a short way to reform; its party state is saved. A 75 peer would order the
//     same AI units differently and desynchronise. Save 9862.
// 77: QuantBot AI decisions change, no saved state or command change: the Custom Hard/Brutal
//     front battery stays in the 8-12 band, walls follow only the fixed-count defence
//     turrets, and a harvester override of 0 is "no ceiling" for every AI (QuantBot initial
//     limit, Mentat). A 76 peer would order different buildings and desync. Save 9862.
// 78: QuantBot force concentration defaults, no saved state or command change: Custom
//     Hard/Brutal hunters focus fire, wave members not yet fighting converge on a fight of
//     their army nearby, and waves launch at 60% of the former readiness ([Force
//     Concentration] in QuantBot Config, hashed). A 77 peer would order the same AI units
//     differently and desync. Save 9862.
// 79: QuantBot force concentration round 4: the Custom Hard/Brutal idle reserve bundles at a
//     forward rally and ready waves launch from the bundle ([Force Concentration] Bundle,
//     LaunchFromBundle, hashed; the bundle and the gate's wait are saved, 9863), and focus
//     fire and converging leave a hunting launcher's close-range escape alone. A 78 peer
//     would order the same AI units differently and desync. Save 9863.
// 80: QuantBot force concentration round 5, defence while outnumbered: a remembered enemy
//     army; while it outnumbers ours no Custom Hard/Brutal wave leaves, the reserve holds the
//     enemy-facing base perimeter and rocket turrets are added there; defences are sized at
//     1.5x the threat with the bundle first, distant defenders muster, and a worker raid the
//     troops in reach cannot match gets nobody ([Force Concentration] PerimeterHold,
//     PerimeterTurrets, SizedDefence, hashed; the remembered army and the musters are saved,
//     9864). Also the footprint rule: own units are traffic to the AI's site search, idle ones
//     are asked off planned sites, a finished building waits for them, and the hold applies in
//     the city simulation. A 79 peer would order the same AI units differently and desync.
//     Save 9864.
// 81: Formation march without jams, and QuantBot opening readiness; no saved state or command
//     change. A marching member that fell behind routes round a member keeping the pace rather
//     than queueing behind it, and a member waiting for a laggard gives way to a formation-mate
//     stepping onto its tile (it may be planned through). A Custom Hard/Brutal QuantBot whose
//     starting army cannot launch a wave (a Construction Yard start) holds its first ground
//     wave for full readiness ([Force Concentration] OpeningReadiness, hashed). An 80 peer
//     would move the same units differently and desync. Save 9864 unchanged.
// 82: QuantBot strategies (docs/ai-play-styles.md, "Strategies"): every Custom Hard/Brutal
//     QuantBot plays a unit-mix strategy and a tempo picked once from the game seed, its house and
//     [Strategy] Mode / MixWeights / TempoWeights (hashed); the mix is the prior its learned unit
//     mix starts from, the tempo its wave readiness. An 81 peer would build and attack
//     differently and desync. Save 9865 (the strategy).
// 83: QuantBot starting-mix bounds (docs/ai-play-styles.md, section 8): every starting unit mix
//     (the configured opening, the presets, Counter) gives each producible mix slot 2%-50% before
//     the learning, the presets are re-cut within those bounds, and the Tuned ([Unit Ratios Tuned],
//     hashed) and Bounded (random within the bounds from seed and house) mixes are new. An 82 peer
//     would build differently and desync. Save 9866 (the resolved Tuned/Bounded ratios). Unreleased,
//     so the same protocol also covers one mix slot per special (Devastator, Sonic Tank, Deviator;
//     the observer allocation snapshot has ten slots), the tuned ratios per tech band and save 9868.
//     (Branch feat/ai-ratio-tuning only; never released.)
// 84: QuantBot in a free-for-all: "outnumbered" (perimeter turrets and the test-only round 5
//     rules) measures the remembered army of the strongest single enemy team, not every enemy
//     summed, and the forward bundle and the perimeter point move out of the house's own
//     buildings and roads (a city base) towards the enemy. The perimeter hold (V, PerimeterHold)
//     is removed: an outnumbered house no longer holds its waves and reserve at home. No saved
//     state or command change; an 82 or 83 peer would order the same AI units differently and
//     desync. (Branches fix/ai-army-stuck-in-base, fix/ai-late-game-2 and fix/ai-difficulty-ladder
//     only; never released.)
// 85: No population/economic victory. WinFlags bit 0x10 (set by original Dune II scenarios such
//     as WinFlags=19/23) is ignored as upstream; a DuneCity campaign mission is no longer won when
//     total city population reaches 500. An 82 peer would end the game differently. No saved
//     state change (the retired threshold slot is still written as 0 and discarded on load).
//     (Branch fix/remove-economic-victory only; never released.)
// 86: 83 + 84 + 85 together on the 1.0.848 trial integration (integrate/848-trial only; never
//     released).
// 87: 1.0.848 = 83 + 84 + 85 + 86 and the difficulty ladder (fix/ai-difficulty-ladder): Custom
//     Medium QuantBots play the whole-army path (autonomousCustomArmy) and spend banked credits up
//     to +50% past their military cap (QuantBotBuildPolicy::surplusMilitaryBudget); a whole-army
//     house's held opening ends at its own threshold share of Medium's limit, and readiness that
//     credits plus map spice cannot reach attacks with what it has; "outnumbered", perimeter
//     turrets and the opening readiness judge the house's team against the strongest enemy team;
//     the campaign partner's harvester target counts competing houses, a Palace missile on a
//     harvester is not a contact, and after 15 minutes its readiness is measured against the
//     strongest enemy army; in DuneCity structures keep off reserved production plots, silos come
//     before heavy-factory tech and Medium's opening walks to the heavy factory; and a spice quota
//     (WinFlags 0x04) is met by the house's whole earned store, refined spice and city tax credits
//     alike, in every game mode; and a Medium/Hard/Brutal house whose team army leads the strongest
//     enemy team's sends its waves at the weakest known house (FinishWhenLeading, hashed). Any
//     82-86 peer would build, attack or end the game differently and
//     desync. Save 9868 (83's ten-slot mix state); 9867 and older saves load.
// 88: Difficulty separation (fix/difficulty-separation): only Custom Hard and Brutal QuantBots play
//     a production strategy (QuantBot::playsStrategy; 87 gave Custom Medium the default
//     Fixed:Tuned,Swarm mix and tempo too); a custom QuantBot's harvester fleet is capped by its
//     difficulty's configured HarvesterLimit*Map (QuantBot::configuredCustomHarvesterLimit; 87
//     overwrote it with the spice budget), and a custom Brutal house keeps its opening worker floor
//     and equal army capital per worker in vanilla games too (DuneCity only in 87). An 87 peer would
//     build and attack differently and desync. No saved state change; save 9868.
// 89: Spectated games end when decided (fix/spectator-game-end): runtime-only, nothing simulated
//     changes, so no bump was taken; the number stays unused.
// 90: City airplane (fix/city-airplane, unreleased on its own): the plane flies straight legs on a
//     continuous heading (CityAircraft::airplaneSteer replaces turnTo(getDir()), which zig-zagged)
//     and moves at the sixteen-heading speeds; a plane shot down crashes with a Death Hand impact
//     credited to its shooter (AmbientAirplane::crash -> Bullet::detonateDeathHand); RocketTurret,
//     Launcher, EliteLauncher, Trooper and Scoutpost hold fire while that blast would land on their
//     own team (AmbientAirplane::crashEndangers, removed 2026-11-25: anti-air always fires).
//     No saved state change.
// 93: The Natives house (feat/natives-house, unreleased on its own): a new house slot,
//     HOUSE_NATIVES = 12 (NUM_HOUSES 13, team 0, no players), owns every sandworm and every city
//     crime trooper; worms no longer count for or are controlled by the house a map names, crime
//     troopers no longer join an enemy player's army, and the AI ignores Natives as a house.
//     Save 9871; older saves load and their worms convert.
// 94: Release 1.0.851 combines 90 and 93 (and the render-only unit-jitter fix, which changes no
//     simulation): a crashing plane's Death Hand also hits Natives worms and troopers, and anti-air
//     never treats Natives as its own team. An 88, 90 or 93 peer would desync. Save 9871.
// 100: Online spectating to the end (fix/spectator-online): JOIN_SYNC 18 sends the remaining
//     cycles and operation 19 marks/acknowledges the host's final cycle. Save 9871 unchanged.
// 101: Natives follow-up: team NATIVES_TEAM (10) is hostile to anonymous team-0 houses,
//     and reinforcement worms spare their summoner's team. Save 9873.
// 102: Combined follow-up batch includes the observer end-stream protocol and Natives team /
//     reinforcement-worm rules. Older peers cannot interpret the same match state. Save 9873.
// 103: Adds the continuous-ground-steps match rule to the combined follow-up batch:
//     GameOptionsClass::continuousGroundSteps is hashed and streamed in MOD9 (save 9874).
//     On: chained Dynasty ground steps clear justStoppedMoving, and a unit that missed
//     route ticks while awaiting a carryall resumes at its cadence instead of in the past.
//     Off (default): retains the old movement and render-only UnitBase::DrawnStepScope.
//     A 102 peer cannot read the MOD9 settings stream.
// 104: AI roles (docs/ai-roles.md): five qBotFighter* player classes appended to the
//      PlayerFactory list the lobby indexes, and QuantBot's role byte (save 9875). A 103 peer
//      cannot create a Fighter and would play it as another AI.
// 105: MOD10 planned construction: retry obstructions, clear allies, cancel enemies, and the
//      shared yard queue. An older peer cannot read the two added settings bytes (save 9876).
//      The Mentat AI is retired: its playerDataList entries are gone, so later AI indices moved.
// 106: MOD11 slow city year: the city year (budget, zone growth) lasts 120 s. An older peer
//      cannot read the added settings byte (save 9877).
// 107: city matches give the Construction Yard 1000 credits of storage at match start;
//      a 106 peer would start the same mod with none and desync.
// 108: Tornie-family 1.0.546 objects, technology, rules, research and cooperative campaigns.
//      Older peers cannot interpret the new object IDs, commands or settings (save 9878).
// 109: MOD13 shared factory queue (save 9879); older peers cannot read the new byte and
//      would leave factories idle instead of pooling orders, desynchronising production.
//      Also road plots can be reserved: a 108 peer refuses the reservation command.
// 110: QuantBot HardCityMatch (hashed, on): Hard's custom city ceiling is 20k/40k/60k/90k and
//      rises to the largest other house's city, so a 109 peer grows a different city.
//      CMD_AI_SUPPORT_ROLE: a human switches the house's AI partner (None/Build/Fight/Both)
//      in game; a 109 peer cannot validate the new command id (save 9880).
//      CMD_CITY_SET_TAX_RATE sets only the issuer's house (a 109 peer sets every house), and
//      GameInitSettings MOD14 appends the Micropolis land value rule.
// 111: Research Lab command, per-house technology and MOD15 research/trooper-AA rules;
//      MOD16 Starport Population (a city house needs 5,000 people to start a Starport).
//      MOD17 hashes/saves Research Pace, initial map area and opt-in damage-sensitive land value.
//      QuantBot's hashed PoliceFundingRecovery restores small affordable police-budget increases.
//      Generated Civ Wars prioritizes required per-house research independently of the experimental strategy.
// 112: MOD18 replaces frozen MOD17's map-area field with Mountain Scenery (save 9883).
//      Research uses fixed prices/durations rather than map size.
// 113: MOD19 carries the hashed technology-installments rule (save 9884).
//      Research state captures payment mode, terms and exact cumulative payments.
// 114: Feature-only interim restores QuantBot's installed 3710464d decision policy;
//      installment research books its actual zero-upfront payment (save format unchanged).
// 115: Campaign AI-support QuantBot defaults ON: MilitaryOpening, AdaptiveReadiness,
//      ThreatProduction, FundedLightOpening, LightWorkingCash, LightIncomeSeed and
//      IdleCashFactory (2000 credits). Save format unchanged.
// 116: QuantBot CityResearchOrder defaults to 2: research-enabled Custom DuneCity matches on
//      spice maps defer new research until income covers it (Civilization Wars excluded),
//      so a 115 peer researches differently and would desync. Save format unchanged.
// 117: QuantBot DuelOpeningPlan and CampaignHomeFields default to 2: Custom DuneCity 1v1 spice
//      duels open with the light harvester raid and low-tech campaign AI support keeps its
//      workers four tiles inside its own frontier, so a 116 peer would desync. Save format unchanged.
// 118: QuantBot CityCapitalPacing defaults to 1 (research-enabled Custom DuneCity spice skirmish
//      paces optional producer technology by income), so a 117 peer would desync. Save format
//      unchanged.
// 119: QuantBot VanillaArmyCounters defaults on at 50% blend with VanillaArmyCounterMapScope=5
//      (native against at least 5 opposing sides or below 20% thick spice). A 118 peer would
//      desync; save format unchanged.
// 120: QuantBot CityCapitalPacing defaults to 2 (research-enabled Custom DuneCity spice skirmish
//      buys optional producer technology only once income per minute reaches twice its cost),
//      so a 119 peer would desync. Save format unchanged.
// 121: QuantBot SpiceBloomHarvest defaults to strict level 1: eligible Custom houses shoot
//      explored blooms only when no known spice lies nearby. Older peers issue different AI
//      attack orders and would desync. Save format unchanged.
// 122: QuantBot promotes the tested w151 tactical profile with ConvergeChokepointScope
//      and OpeningOpenMapScope together. Older peers choose different AI attacks and
//      would desync. Private development identity and save format remain unchanged.
// 123: QuantBot repair-capacity demand treatment and its saved/runtime pressure
//      clock; observer runtime 9 carries the same continuation state (save 9885).
// 124: Campaign QuantBots build Repair Yards for every helper and for Medium and
//      harder opponents (only Easy opponents are denied), and defer Construction Yard
//      upgrades until power, income and a cash reserve exist. Older peers queue
//      different AI construction and would desync. Save format unchanged.
// 125: Original Campaign AI production and authored TEAM.EMC execution, including
//      saved team state (9886), free upgrades and script-owned attack targets.
// 126: Original Campaign AI wakes only once the other side's sight uncovers one of its
//      ground units (Dune II isAIActive), not at the first update. Older peers start its
//      production and team scripts at once and would desync. In authored missions it
//      also keeps each computer house's own MaxUnit under the default unit override and
//      creates no mission teams (the original loader rejects every campaign team line).
//      Save format unchanged.
// 127: QuantBot defaults change decisions: a campaign support house attacks at its unit
//      cap and upgrades its Construction Yard after its first Light Factory; vanilla
//      custom/skirmish QuantBots buy concreted payback windtraps. Older peers would desync.
//      Save format unchanged.
// 128: A unit a map starts with on a spice bloom leaves the bloom intact instead of setting
//      it off (UnitBase::deployAtMapStart), so older peers would desync on such a map; the
//      reworked campaign's co-op games need the RWRK_ maps new in 1.0.873. Save format
//      unchanged.
// 129: A player's unit a carryall drops keeps its own attack mode (Guard after a lift) instead
//      of Area Guard (Carryall::deployUnit), so older peers would desync. Save format
//      unchanged.
// 130: The DuneCity campaign (docs/city-campaign.md): a map's [OBJECTIVES] city goals end the
//      game (population, treasury, crime, land value, pollution), [EVENTS] BreachN opens a
//      mountain wall at its minute (BreachTrigger), and QuantBot plans for the goals of the
//      house it serves. Older peers would end or simulate those maps differently. Save 9887.
// 131: The Park structure (item 89; Num_ItemID 90, so the ObjectData hash changes): a 1x1
//      city-mode park that adds park land-value terrain. Older peers cannot build, place or
//      load it. Save 9888.
// 132: QuantBot Easiest (player class qBotEasiest, appended to the lobby's class list): QuantBot
//      Easy with a lower army ceiling, half the harvesters and no attack before minute 10 in
//      custom games, and smaller, later waves as a campaign opponent (EasiestPolicy.h). Older
//      peers do not know the class. Save format unchanged. Also in 132, campaign opponents
//      (CampaignDifficultyPolicy.h): Easy rebuilds to 1.5 times its starting army (was twice),
//      Medium raids with ornithopters, Hard and Brutal add a Silo at 90% full storage; an
//      Easiest wave is half of Easy's with one unit fewer.
// 133: MOD20 carries the hashed Custom Game starting tech level (save 9889): the host's choice of
//      1-9 replaces the map's [BASIC] TechLevel, 0 keeps it. Older peers cannot read the block.
//      Also in 133, Saboteurs (match rule GameOptionsClass::saboteurHunt, default on, INI key
//      "Saboteur Hunt"): a Palace releases one in Hunt for a human house too, a hunting Saboteur
//      goes off as soon as it is in reach, picks again at once when its target vanishes or
//      something nearer turns up beside it, and refuses an AI player's army orders. An older
//      peer would desync. The rule's off state is hashed and is bit 7 of the MOD20 byte, so a
//      default setup's stream and hash are unchanged; no new marker, number or save format.
//      Also in 133, Trooper Anti-Air (DuneCity content): a rocket Trooper's own search takes an
//      Ornithopter anywhere in weapon range without sight of the ground below it
//      (Trooper::targetsWithoutGroundSight()). An older peer would desync. Save format unchanged.
//      It is the match rule GameOptionsClass::trooperOrnithopterReach (default on, INI key
//      "Trooper Ornithopter Reach"). Its off state is hashed and is bit 1 of the MOD15 Trooper
//      Anti-Air byte, so a default setup's stream and hash are unchanged; no new marker or number.
//      Under the same rule an idle Trooper takes an Ornithopter the cycle it comes into range
//      (Trooper::targeting()) and fires before its turn is finished (firesAtAircraftUnfaced()).
//      Also in 133, three city plane match rules (INI keys only, hashed and carried only in their
//      non-default state as bits 2-4 of the same MOD15 byte): City Plane Defence (default on:
//      Rocket Turrets see the city airplane at triple range, take it the cycle it comes into
//      reach, their rocket flies to the meeting point, and anti-air only holds the shot that
//      could bring it down onto its own side), City Plane Bombing (default on: the airplane
//      drops Bullet_Bomb on enemy buildings under its course; its bomb load is saved, save
//      format 9890) and Airport Ornithopter Patrol (default off: an Airport no longer sends out
//      Ornithopters). An older peer would desync on all three.
//      Also in 133, three more city plane rules as bits 5-7 of that byte (every bit of it is
//      now in use), each default on: City Plane Carpet Bombing (a stick of bombs every half
//      tile while enemy buildings are under the plane), City Plane Bombing Runs (each leg of a
//      flight crosses a random enemy building) and City Plane Purchase (an Airport launches a
//      plane for 1500 credits: CMD_AIRPORT_BUY_AIRPLANE, appended after
//      CMD_RESEARCH_TECH_LEVEL, and QuantBot's own purchases). Save format 9891.
//      Also in 133 (still unreleased): CMD_HOUSE_REPAIR_RETURN, appended after
//      CMD_AIRPORT_BUY_AIRPLANE, switches whether the issuer's Repair Yards have repaired units
//      flown back to where they were picked up (House::repairReturnEnabled, save format 9893).
// 134: A city airplane that is shot down crashes with one stick bomb's damage on its own tile
//      (AmbientAirplane::smallCrash) instead of a Death Hand impact, and anti-air always fires at
//      an enemy plane: the hold on a shot that could bring it down onto its own side is gone.
//      A 133 peer would desync. Save format unchanged.
// 135: A QuantBot yard holding a finished building with no safe site for a minute places it on
//      the least threatened legal site instead of holding it (and every later order) for good;
//      the wait is part of the observer checkpoint. A 134 peer would desync. Save format unchanged.
// 136: An Airport built during the game has its free plane ready at once, also in the first five
//      minutes (Airport::init). A 135 peer would desync. Save format unchanged.
// 137: Two city plane rules, default on, as bits 2-3 of the MOD18 city rules byte (set when off):
//      City Plane Build Time (a bought plane is paid at the order and launched when its Airport has
//      built it, one at a time, 57.6 s; Airport::planeBuildCycles) and City Plane Free Per Airport
//      (each Airport has its own free plane on its own five-minute clock). QuantBot's ExtraAirports
//      is on. A 136 peer refuses the byte. Save format 9899 (an Airport's purchase clock from an
//      older save is cleared, so it does not finish building a plane that was never ordered).
// 138: QuantBot's infantry share of the army's value is measured like a unit-mix slot
//      (UnitMixPolicy::measuredInfantryBps) instead of the fixed 18/15/12/10% difficulty quota, so
//      AI production differs. A 137 peer would desync. Save format unchanged.
// 139: Match rule City Plane Crash Bombs, default on, as bit 4 of the MOD18 city rules byte (set
//      when off): a shot-down plane explodes as three of its bombs, two tiles apart along its
//      heading (AmbientAirplane::crash). A 138 peer refuses the byte. Save format unchanged.
// 140: A Saboteur's charge is a hit through ObjectBase::handleDamage, so its kill and hit points
//      are credited to the Saboteur (Stats screen, kill counts, the AI's onHostile* callbacks), and
//      a Saboteur that blew up its target is no longer counted as lost (House::decrementUnits).
//      A 139 peer would desync. Save format unchanged.
// 141: QuantBot may build right up to enemy buildings (Stefan, 2026-11-27): an enemy building on a
//      site's border no longer lowers its score, and a site under light enemy fire (one weapon's
//      reach) is taken after every safe site instead of refused (TacticalSafetyPolicy::
//      enemyBorderTileScore, ordinarySiteUnderFireAllowed). AI placement differs, so a 140 peer
//      would desync. Save format unchanged.
// 142: QuantBot's NuclearConsolidation retires a Wind Trap only while its base is low on building
//      room (Stefan, 2026-11-27): built out, or fewer than kWindTrapRetireFreeRock free rock tiles
//      (ForceConcentrationPolicy::windTrapRetirementRoomLow). AI demolition differs, so a 141 peer
//      would desync. Save format unchanged.
// 143: match rule Parks Count As Roads (default on, bit 6 of the MOD18 city rules byte, set only
//      when off): a Park is a road connection for city traffic and zone access (Tile::
//      isRoadConnection). Zone growth differs, so a 142 peer would desync. Save format unchanged.
// 144: match rule Zone Garrisons (default on, bit 5 of the MOD18 city rules byte, set only when
//      off): Soldiers and Troopers sent with the capture order occupy Residential, Commercial and
//      Industrial zones, fire out, and take enemy zones nobody holds; CMD_ZONE_EVACUATE brings them
//      out. Save format 9900 (a zone's garrison).
// 145: match rule Fremen Palace Worm (default on, bit 7 of the MOD18 city rules byte, set only
//      when off): a Fremen Palace calls a sandworm its house controls instead of Fremen warriors;
//      CMD_SANDWORM_SPICEBLOOM bursts it into spice. A worm can belong to a player, so friendly fire
//      and the bite follow its owner's team (ObjectBase::isWildSandworm). Save format 9901.
// 146: match rule Hospital Care (default on, bit 6 of the MOD20 starting tech level byte, set only
//      when off): wounded infantry sent for repair heal beside an own Hospital, five at a time, and
//      a Hospital with a patient keeps its overlay; the civic overlays are now designated per house
//      (they used the local player's counts). QuantBot switch HospitalInfantry (default off). A 145
//      peer would desync. Save format 9902 (hospital trips and overlays).
// 147: match rule Turrets Can Fire On Buildings (default off, bit 5 of the MOD20 starting tech level
//      byte, set only when on): by default Rocket and Gun Turrets fire on units only, never on buildings or zones, as
//      in the original game. A 146 peer would desync. Save format unchanged (the bit is in the
//      settings stream; a save made before protocol 147 loads with turrets firing on units only).
// 148: Zone Garrisons follow-up: a garrison leaves a zone below 60% health on its own, a captured
//      zone returns to its original owner once its garrison is gone, and soldiers thrown out of a
//      destroyed zone lose half their hit points. A 147 peer would desync. Save format 9903 (a
//      captured zone's original owner). The Soldier's default price is 30 (ObjectData).
// 149: Hospitals and Churches stay on their zones: a house gains or loses at most one Hospital a
//      quarter year / a year (one Church a quarter / half year), only one older than four (two)
//      city years is removed; the census no longer re-picks them every city day. A wounded
//      soldier given a move order onto or beside an own Hospital, or right-clicking it, heals
//      there (walk-in). A 148 peer would desync. Save format 9904 (civic overlay pacing).
// 150: infantry squads (docs/infantry-squads.md): the default object table offers Infantry (three
//      Soldiers for 50) at the Barracks and Troopers (three Troopers for 200) at the WOR, which the AI
//      Player and campaign AI buy; in a city game a Barracks or WOR counts as a top-density
//      Residential zone (40 residents, taxed), stamps +13 land value over 6 tiles and polices at half a
//      Police Station's strength. QuantBot switches SquadOrders, InfantryLanes and InfantryInMix
//      (default off). A 149 peer would desync. Save format unchanged.
// 151: match rule Saboteurs Skip City Zones (default on, bit 4 of the MOD20 starting tech level byte,
//      set only when off; the level is the low four bits): a Saboteur choosing its own target passes
//      over Residential, Commercial and Industrial zones nobody garrisons and gives up one whose
//      garrison has gone; an order its owner gives is kept (Saboteur::passesOver). Targets differ, so a
//      149 peer would desync. Save format unchanged.
// 152: city match option AI Infantry Tactics (default on; bit 1 of the MOD19 installments byte
//      is set when off). QuantBot's nine infantry/garrison config switches are ORed with this
//      city-only rule; vanilla is unaffected. AI decisions differ, so 151 peers are refused.
//      Save layout unchanged; the default leaves the settings byte as before.
// 153: Five infantry fit in a zone. Occupied zones cannot redevelop or change civic type. Each takes
//      10% of actual building HP lost and regenerates while inside (ObjectData
//      GarrisonHealTime, default 60 seconds for a full heal). Old peers desync.
//      Save 9905 preserves fractional damage and regeneration remainders.
// 155: QuantBot checkpoint streams include EconomyFirst opening decision counters (save 9906).
// 157: One city permission, Garrisoning and Capturing, replaces the AI-only option. MOD18 bit5
//      still carries zone permission OFF for every human and AI; Capture input and legacy
//      damaged-zone capture obey it. SquadOrders, InfantryLanes and InfantryInMix are independent.
//      The shipped MOD19 bit1 is retired/ignored; installments continue to use bit0. Save layout
//      unchanged. Earlier peers cannot enforce the same permission and are refused.
// 159: Garrison weapons launch outside their building instead of striking their
//      own cover. Combat simulation differs; no save layout change.
// 160: Occupants are immune inside and heal over time; collapse injury uses normal on-map damage.
//      Below30% they attempt one reachable friendly relocation per crossing. Save9907 preserves intent.
// 163: Occupied-zone destruction ejects only its real occupants, without additional generic
//      Soldier survivors. Empty structures retain their survivor rolls. No save layout change.
// 164: Native infantry takes eligible empty zones without firing; occupied-zone Capture
//      obeys live all-crew ownership checks and never becomes Attack. No save layout change.
// 165: City All Units for All Houses shares ordinary producer/Starport permissions and
//      uses MOD19 bit2; retired bit1 stays ignored. Existing saves retain their arsenal.
// 166: Default-off per-house infantry balance selectors affect blueprints and their capability
//      hash; save9909 appends them after the complete ObjectData garrison tail.
// 167: AI Troopers cover every enemy-facing city street, buying and moving reserves
//      through the existing garrison permission. No save layout change.
// 168: AI funds a bounded field Trooper capture reserve before filling front garrisons,
//      preserving occupied crews and native relocation. No save layout change.
// 171: AI garrison occupants no longer count toward the AI's military value production limit
//      (reverted by 183). No save layout change.
// 172: AI GarrisonGrowRelease (default off) empties quiet own lots below density 3 so they can grow;
//      saves its quiet clocks and resting lots (SAVEGAMEVERSION 9910).
// 174: 171's garrison exclusion moves from the army value to the build budgets' headroom, so the
//      infantry share keeps measuring the whole army (exclusion reverted by 183). No save layout change.
// 175: Live density limits garrisons to 0/1/3/5. Excess newest arrivals leave unharmed;
//      an empty enemy house can be captured while its capturer stays outside. No save change.
// 176: AI Ornithopters defend only zones their house originally owns, never a garrison-captured
//      zone. No save layout change.
// 179: Ornithopter defence and GrowRelease also recognise permanent outside captures by the
//      building's original house. No save layout change.
// 181: GarrisonHold keeps only density-3 occupants; lower-density lots follow ordinary release,
//      replacement and relief rules. No save layout change.
// 183: Garrison occupants count toward the AI military value limit again; default-off InfantryCap
//      limits all fielded, garrisoned and queued infantry to 25% of the army's military value.
//      No save layout change.
// 184: Garrison capacity is the lot's density (0/1/2/3), and occupants do not heal inside.
//      Shelter immunity and safe newest-first overflow remain. Save9911 drops healing state.
// 185: QuantBot configuration follows the active INI and resolved game revision instead of
//      leaking a preceding save's settings into new games, multiplayer or replays. No save change.
// 187: IndustrySeparation (default off) checks a finished Industrial zone's site again when it is
//      placed: a home placed since the site was chosen re-sites the zone, or refunds it when no
//      clear site remains. No save layout change.
// 188: Density overflow releases at most one newest occupant per cycle, oldest safe lot first.
//      Blocked exits wait without starving other lots. No save layout change.
// 191: Stefan's default Soldier and Infantry squad weapon range is 3 tiles, not 2.
//      Prices remain 30/50; no switch or save layout change.
// 195: occupied-zone combat uses the reachable footprint and the hidden shooter's host;
//      garrison reload uses the ordinary unit clock. No new save state.
// 197: QuantBot EnemyProximitySoftPenalty (default off): enemy turrets that cannot fire on buildings leave
//      the building-site threat; a site near an enemy building pays a small penalty. No save layout change.
// 198: match rule Wounded Infantry Seek Hospital (Game Rules, city games, default on; bit 3 of the
//      MOD19 byte, set when on, so older streams play it off): every house's infantry below 40%
//      health, out of contact and under no explicit order, go to their own Hospital with a free
//      bed. No save layout change.
// 200: No automatic low-health garrison retreat; Hospitals have zero garrison places.
//      Safe capacity recovery empties legacy Hospital crews. Save9912 drops the old retreat latch.
// 201: Soldier and Infantry squad range 3 applies only to Dune City (city) matches; vanilla is back to 2
//      (Stefan: "the range change should only be for dunecity mod"). No save layout change.
// 202: City Plane Build Time retired (Stefan, 2026-11-29: "revert planes so that they take no build
//      time so you can spam them when you have excess money"): a bought plane launches in the cycle it
//      is paid for, as up to protocol 136; bit 2 of the MOD18 city rules byte is written clear and
//      ignored. Default-off QuantBot PlaneSpam. Save 9913.
// 203: The sidebar Bulldoze tool: CMD_CITY_TOOL with CityTool_Bulldoze removes the issuer's own
//      zone on that tile while nobody is inside, else the issuer's own road there; anything else
//      is left alone. No new command or save layout change.
// 205: Hospital healing is free (it charged 0.2 credits a hit point, and stalled at 0 credits), and
//      each Hospital counts the infantry it has healed to full (Stefan, 2026-11-29: "make hospitals
//      have stats on how many infantry they have healed. healing is free"). Save 9914.
// 206: New Dune City setups enable Turrets Can Fire On Buildings; the existing option also lets
//      city garrisons target buildings after eligible units. Existing wire/save bits unchanged.
// 209: Fremen Palace worm: one worm a Palace instead of one a house, surfacing on a free sand tile
//      drawn from the match's random generator over the whole map instead of the sand nearest the
//      Palace (Stefan, 2026-11-29: "they should spawn randomly on sand. if there is no sand on the
//      map they don't spawn"). Consumes one random draw a summon. No save layout change.
// 211: Civilization Wars is Dune City's submod (Stefan, 2026-11-29: "civ wars. we want to make this
//      a submod"): it plays Dune City's rules, files and AI scopes with its own research, so its
//      approved token and AI differ. No command or save layout change.
// 213: QuantBot AiCancelStuckBuild (default off; Stefan, 2026-11-29: "if a building is stuck on
//      waiting for too long, cancel it"): the AI's spectator checkpoint carries each yard's waiting
//      finished building and since when (QuantBot::stuckBuilds). No save layout change.
// 216: TurretDrill builds its mass into one enemy base, the one whose centre is nearest the house's own,
//      instead of toward whichever enemy building stands nearest on every front (public 215 on the
//      staging line). No save layout change.
// 218: PlaneSpam (QuantBot switch, default off) waits for the economy: ten minutes of game time, the
//      city built out (no admitted zone kind has a legal site), and a plane spend within 30% of the
//      house's income per ten-minute window (Main, 2026-11-29: "Starting cash isn't 'excess'").
//      Save 9918 carries the window.
// 224: The AI's heaps-of-money plane purchase (CityAircraft::richBuys, a game rule) waits like PlaneSpam
//      for ten minutes of game time and a city with no legal zone site left (Main, 2026-11-29: "so
//      starting cash never goes to planes"). No save layout change.
// 226: Required AI Silo recovery (Stefan, 2026-11-29: "the ai needs to build silos when it is at
//      capacity"): earned storage at 80% with income flowing latches a Silo order ahead of optional
//      AI pacing until the store is below 60%. The latch is saved (SAVEGAMEVERSION 9920) and hashed.
// 228: Harvesters (all mods) no longer treat a route not yet requested, still being searched or staged
//      as a blocked one (UnitBase::routeExhausted): a 584-spice harvester on Stefan's 3v3 Civ Wars seed
//      shuttled between spice tiles and never delivered. Simulation change only; no command or save
//      layout change. (Reserved as 220; renumbered above live 226 at landing.)
// 232: A tile lists each occupant once (Tile::appendOccupant); squash and rock/mountain destroy walk a
//      snapshot (study188 SIGSEGV fix, faf26dc2d). A same-tile step no longer duplicates an occupant,
//      which can change tile occupancy and so the simulation. No command or save layout change.
// 233: QuantBot AiParallelYards and AiRockExpansion (default off; Stefan's winning city, 2026-11-29:
//      18 yards by minute 20 and about 2,300 placements on other rock). New config keys enter the
//      QuantBot config hash only when on; the zone-room trigger (no zone site, zone growth clock)
//      is appended to the observer checkpoint. No save layout change. (Reserved as 219, then 229;
//      renumbered above live 232 at landing.)
// 234: QuantBot AiPlanBuilding (default off; Stefan, 2026-11-29: "the AI should use planning mode for
//      constructing buildings"): the AI's spectator checkpoint carries the house's own plans
//      (QuantBot::plans) and each yard's order time (QuantBot::orderedBuildings). No save layout
//      change. (Reserved as 223; renumbered above live 233 at landing.)
// 235: captured buildings (Stefan, 2026-11-29: "you can't bulldoze buildings not originally owned by
//      you"): CMD_STRUCTURE_DEMOLISH, CMD_STRUCTURE_SELL, CMD_ZONE_DEMOLISH and the Bulldoze city tool
//      refuse an issuer that does not both hold and have built the structure
//      (CommandAuthorization::mayRemoveStructure), so a captured structure is nobody's to remove; the
//      AI keeps the same rule. Derived from the saved original house; no save layout change.
//      (Reserved as 231; renumbered above live 234 at landing.)
// 236: Default-off QuantBot InfantryBeachhead (Stefan, 2026-11-29: "use infantry to capture enemy
//      buildings on different rock formations and use them as a beachhead to grow a base of rocket
//      turrets and other buildings"). New AI orders when on; no save layout change. (Reserved as 234;
//      renumbered above live 235 at landing.)
// 237: Spared capture targets (game rule, no switch): turrets and garrisons no longer auto-target an
//      enemy building their own house or an ally is capturing (House::captureClaims, kept by
//      UnitBase::syncCaptureClaim; rebuilt on load, not saved). Simulation change only; no command or save
//      layout change.
// 238: Infantry sub-positions stay on their tile (Tile::assignInfantry, InfantryBase subTileOffset): a sixth
//      man on a tile, e.g. a second three-man squad delivered to an occupied factory spot, got sub-position 5
//      and read past the five-entry offset table, taking a pointer's bytes as his realX/realY. That differed
//      per process (ASLR), so one seed and binary gave different digests per host (vanilla Atreides m5 at
//      473df00de). Simulation change only where a tile holds more than five men; no command or save layout
//      change.
// 239: City plane purchase for a house with money far above any spend need (five times its reserve,
//      CityAircraft::planeMoneyAbundant): from ten minutes in, neither the built-out city nor the 30%
//      PlaneSpam budget holds its planes back, for PlaneSpam and the heaps-of-money rule alike (Main,
//      2026-11-29, from Stefan's Metropolis save: "must not wait more than about 1 minute for
//      planes"). No save layout change. (Placeholder 238; renumbered above live 238 at landing.)
// 240: QuantBot StrikeStaging (default off, never in a campaign game): the free ground army pools at
//      home and leaves as one strike of an adaptive size that grows after each failed strike up to
//      StrikeStagingMaxPercent of the military value limit; the house remembers the size, its success
//      streak and the strike that is out. The hostile-structure hook names the attacker. Save 9921.
//      (Reserved as 221, then 229 and 234; renumbered above live 239 at landing.)
// 241: Wounded Infantry Seek Hospital sends infantry below half health (the yellow health bar), not below
//      40% (Stefan, 2026-11-29: "the infantry are not getting healed"). A collapsing garrison leaves a full
//      Trooper at 22 of 45 HP, which the 40% mark never sent. Every game with the rule on, saved ones too.
//      Simulation change only; no command or save layout change.
// 242: GarrisonHoldRadius (Stefan, 2026-11-29: "you will notice many r/i/c far behind enemy lines do not
//      get evacuated still"): with the default-off GarrisonHold, a zone the AI built with no enemy building
//      or visible hostile unit within 30 tiles is no front lot, and at density 3 releases its crew. New AI
//      orders when on; no save layout change. (Placeholder; the final number is set at landing.)
// 243: GarrisonHoldRadius hysteresis (Main, 2026-11-29: "the front fill / re-garrison of that lot only resumes
//      when an enemy is within 25 tiles"): with GarrisonHold on, an empty own zone nobody is walking into is
//      no front lot until a hostile is within the radius minus 5. New AI orders when on; no save layout
//      change. (Placeholder; the final number is set at landing.)
// 244: Stuck builds are cancelled for people too (Stefan, 2026-11-29, asked whether stuck-build cancel
//      should also apply to human build items: "after a while yes"; a game rule, no switch): a human-only
//      house's finished building that has waited three times the AI's AiCancelStuckBuild timeout
//      (StuckBuild::kHumanTimeoutSeconds, 180 s) in a Construction Yard to be placed is cancelled and
//      refunded. Save 9922 carries the wait. (Placeholder; the final number is set at landing.)
// 245: Every AI builds under enemy Gun/Rocket Turrets, whether or not they fire on buildings (Stefan, 2026-11-29:
//      "turn it on by default i dont need an option for it - i want it on for the ai"; no switch), and campaign
//      opponents get required Silo recovery (Stefan: "yes"). Changes AI orders in every game; no save change.
// 246: The 245 site-danger grid equals tacticalDanger except on tiles an observed enemy Gun/Rocket Turret
//      reaches (those keep the turret-free stamp, Stefan's rule unchanged); 245 had shifted every AI's
//      placements away from turrets too. Changes AI orders; no save change.
// 247: Parks and the pollution-relocation estimate count only land value the Micropolis formula moves
//      past its 1..250 clamp; the derived CitySimulation land-value base layer is appended to the
//      spectator observer runtime stream. No save change; default games' land value unchanged.
// 248: An AI structure hit within the last 5 s neither pays for nor gains repair; its repair stays on and
//      resumes after 5 s without a hit (Stefan, 2026-11-29: "i think the ais are spending all their money
//      building under turret fire and also repairing under fire"; an unconditional AI rule, Rocket Turrets
//      included). Human auto-repair is unchanged. Save 9923 carries each structure's last-hit cycle.
// 249: AiRockExpansion (default off) offers far ground on a formation the city already holds, at least six tiles
//      from its build range, while the city has nowhere left to zone; a yard deployed there is a colony.
//      Changes AI orders with the switch on; no save change.
// 250: The AI repair-under-fire hold (248) is removed (Stefan, 2026-11-29: "i dont think we need the repair rule
//      if we just dont build under fire"): an AI structure's repair pays and heals under fire again, and an AI
//      house saves for a replacement Palace again (its spare-cash-only follow-up is removed too), as before 248.
//      Save 9924 no longer carries each structure's last-hit cycle.
// 251: With AiPlanBuilding on, every QuantBot coverage and need check counts planned structures as standing
//      services, so it no longer plans several Police Stations on one spot. With the switch off, orders are
//      unchanged. No save change.
// 252: Every AI keeps its buildings out of enemy Rocket Turret range, apart from Rocket Turrets, which it places
//      only where at most one enemy Rocket Turret reaches (Stefan, 2026-11-29: "don't build buildings in range of
//      enemy rocket turrets. apart from rocket turrets" ... "place rocket turrets only where you can only be hit by
//      one enemy rocket turret, not more than one"); AiPlanBuilding plans included. No save change.
// 253: StrikeStaging (default off) releases wherever the pool stands, crowded pools leave/join, 3-min hold, gradual
//      growth; Stefan's carryall rule applies to every house (UnitBase, unconditional). No save change.
// 254: TurretDrill (default off): a finished drill turret whose site is refused takes the drill's waiting site or
//      waits for the next scan, never the city turret search. No save change.
// 255: Launcher and Deviator rockets fired at a building aim at its centre before the scatter, as Dune Dynasty and
//      OpenDUNE aim (UnitBase::attack, unconditional); every other weapon keeps the nearest tile. No save change.
// 256: With AiSteadyResearch on, a Custom AI under the Research Lab rule researches to tech 9 as required
//      technology: fighting at its base no longer vetoes its Lab or studies, CityResearchOrder and
//      CityCapitalPacing never hold them, cash covering Lab + study + reserve is a ready economy without
//      income, power counts only for the Lab's own need, and an installment study starts with no upfront
//      price (Stefan, 2026-11-30: "i started at level 6 and no house is researching"). Switch off: orders
//      unchanged. No save change.
// 257: InfantryBeachhead (default off) sends a capture crew only from soldiers at least 75% healthy and outside
//      every observed enemy attacker's reach, along a straight way that stays outside it until the zone's guard
//      radius (bh225 air-1v3: the whole crew died on its way in 110 of 167 missions). Switch off: orders
//      unchanged. No save change. (Placeholder; the final number is set at landing.)
// 258: With Micropolis Land Value on, a house's cities are its own developed blocks and the ownerless ones
//      touching them, centred on its own buildings, as Micropolis centres its one player's city on that city's
//      zones (CityEffects.h cityCentreDistances): a neighbour's road or city touching yours no longer joins
//      them or moves your centre; a block in two houses' cities takes the nearer centre. Rule off: unchanged.
//      No save change.
// 259: Every AI refinery touches a safe sand edge without a road ring on that frontage. Planned
//      inland refineries are replanned and road maintenance preserves the sand access. No save change.
// 260: Custom AI skips refinery projects without a legal site and moves free anti-air responders into
//      range of visible residual aircraft after observed ground targets are gone. No save change.
// 261: Required city tax-seed lots may use unfunded virtual production space after ordinary sites,
//      while preserving actual paid blueprints and every physical and safety guard. No save change.
// 262: A spice-dependent first MCV chooses a reachable legal safe yard/refinery pair;
//      tax-only and unavailable-refinery starts retain shore-free deployment. No save change.
// 263: DuneCity 1.0.882. AI opening changes since 262 (first-MCV yard sites and first-refinery
//      placement options) require matching peers. No save change.
// 264: Concrete first. CMD_HOUSE_CONCRETE_FIRST(ENABLED), appended after CMD_SANDWORM_SPICEBLOOM,
//      switches the issuer's house; with it on a planned building gets its concrete slabs planned
//      first. A building may be planned on planned concrete and waits for slabs queued ahead of it
//      in another yard; cancelling it cancels its slabs. Save change (SAVEGAMEVERSION 9926).
// 265: Auto upgrade. CMD_HOUSE_AUTO_UPGRADE(ENABLED), appended after CMD_HOUSE_CONCRETE_FIRST,
//      switches the issuer's house; with it on its builders start their next upgrade by
//      themselves (House::updateAutoUpgrades). Save change (SAVEGAMEVERSION 9927).
// 266: Razor AI (player classes razorEasy, razorNormal, razorHard, razorBrutal, appended to the
//      lobby's class list after qBotEasiest): port of the Mega Drive Razor Missions R82 V25 ROM
//      AI, offered alongside QuantBot exclusively when the Razor mod is selected. Save format unchanged.
// 267: DuneCity 1.0.899. QuantBot in the Razor campaign missions: World Trooper Facility before the
//      Heavy Factory, no Barracks, and no wave before it has an army of its own. The 153 missions of
//      R82 V25 and its object data replace the 45 of 266. No save change.
// 268: Razor mod: ground units take the hack's time per tile and turn, its shells fly over buildings (walls stop
//      them), the Devastator's turret turns, the Wolverine fires mini-rockets beyond 6 tiles and Troopers' rockets
//      do full damage. Other mods play as before. Save change (SAVEGAMEVERSION 9928).
// 269: Razor mod: every unit fights as in the hack. A squad is one unit on its own tile, reloads, second shots, blast,
//      rocket and shell speed, reach against aircraft, production and harvesting take the hack's measured numbers, only
//      an MCV leaves survivors and the Saboteur has a gun. Other mods play as before. No save change: a game saved
//      before carries the old numbers and keeps the old rules (Game::usesRazorUnitRules).
// 270: Razor mod: aircraft fire from the hack's distance, rockets leave and turn as in the hack, the second shot comes
//      after its varying pause, the Frigate flies at the hack's speed and an Atreides Palace's squads are the Fremen
//      ally's. Other mods play as before. No save change.
// 271: QuantBot uses one adaptive evidence-weighted unit mix across all mods (no vanilla-only branch in
//      UnitMixPolicy::allocate), scores Barracks (Soldier/Raider) and WOR (Trooper/Rocket Trooper) infantry
//      separately with the same evidence ramp-up, funds WOR ahead of Barracks at the same cash floor, and
//      carries both infantry lines in the observer snapshot. No save change.
// 272: Mega Drive hacks use ROM buildable landscape flags and impassable bloom throttles.
//      Sega campaign unit-limit overrides affect human houses only. Weapon checks use the ROM's distance, and
//      campaign maps grow random spice every 180 seconds. No save-format change.
// 273: Mega Drive hacks, Razor's third round of remarks: the campaign AI's build gates, sabotage and target choice,
//      Starport prices every 5 minutes, selling at half price, MCV unpacking time, deviation times, spice amounts,
//      shell damage to spice, shots at aircraft and carried cargo. Other mods play as before. Save version 9929.
// 274: DuneCity 1.0.909. Mega Drive hacks since 273: combat aircraft attack only buildings, the campaign AI's money
//      and production limits, what wakes a mission's houses, mission unlocks and the shake on rough ground.
//      Other mods play as before. No save change.
// 275: DuneCity 1.0.910. QuantBot in custom games without a city: from Medium up it rebuilds its harvesters first, and idle
//      money builds Heavy Factories before silos. No save change.
// 276: DuneCity 1.0.913. Mega Drive hacks: worm speed, craters from tank shells and none from a lost slab, capture and
//      sabotage without firing, units stop at full range, worms resist gas, and the campaign AI builds only on the
//      mission's own sites. Other mods play as before. No save change.
// 277: Mega Drive hacks: a Saboteur blows up however he dies, a shot that clears spice thins the thick spice beside it,
//      and the campaign AI builds over units and walls on its sites. Other mods play as before. No save change.
// 278: Mega Drive hacks: one crater per tile that grows, dark or light; a Saboteur's blast hurts what stands near him and a
//      player's waits at the Palace for orders; Razor's and Full Version's Death Hand lands where it is aimed, Razor's with
//      the ROM's damage; construction lasts as long as on the console. Every mod: a Refinery no longer counts a harvester
//      that has left as still inside, and a harvester override in Game Options replaces QuantBot's own limit for its
//      difficulty. No save change.
#define NETWORK_PROTOCOL_VERSION            278

// Mod transfer limits
#define MAX_MOD_TRANSFER_SIZE   (12 * 1024 * 1024)  // Complete 546 payload (~10.3 MiB) plus framing/margin
#define MOD_CHUNK_SIZE          (64 * 1024)          // 64KB per chunk

#endif // NETWORKPACKETTYPES_H
