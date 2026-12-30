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

#ifndef DEFINITIONS_H
#define DEFINITIONS_H

#define SCREEN_BPP                  32
#define SCREEN_FORMAT               SDL_PIXELFORMAT_ABGR8888
#define SCREEN_MIN_WIDTH            640
#define SCREEN_MIN_HEIGHT           480
#define SCREEN_DEFAULT_DISPLAYINDEX 0

#define AUDIO_FREQUENCY     44100

#define DEFAULT_PORT        28747
#define DEFAULT_METASERVER  "https://dunelegacy.com/metaserver/metaserver.php"

/**
    Base URL of the room relay that carries crossplay games (see docs/room-relay-protocol.md).

    Empty by default on purpose: nothing in this repository deploys a relay, and the game must
    not invent an endpoint. An operator sets "Relay Endpoint" in the Network section of the
    configuration file, or passes --RelayEndpoint= on the command line.
*/
#define DEFAULT_RELAY_ENDPOINT  "https://dunelegacy.com/relay"

/// The loopback relay used for development and testing. Only ever plain http/ws, only loopback.
#define DEVELOPMENT_RELAY_ENDPOINT "http://127.0.0.1:8787"

/**
    Base URL of the direct-play signaling service (see docs/direct-play.md).

    This service introduces players to each other and does nothing else: it never carries a
    gameplay byte, and a match keeps running if it goes away. It is deliberately a different path
    from the relay endpoint above, so that an admission answer cannot move a direct match back
    onto somebody's server - the client refuses a "/relay" address on this setting outright.
*/
#define DEFAULT_DIRECT_ENDPOINT "https://dunelegacy.com/p2p"

/// The loopback signaling service used for development. Plain http, loopback only, opt-in only.
#define DEVELOPMENT_DIRECT_ENDPOINT "http://127.0.0.1:8788"

#define SAVEMAGIC           8675309
// 9822: Worfinery persists its progressive harvester extraction state.
// 9820: CitySimulation persists every house's R/C/I and budget state.
// 9817 added House::cityCredits; 9818 introduced the all-house city layout.
// 9824: House auto-repair setting and PoliceStation reinforcement cooldown.
// 9825: City district unrest progress.
// 9826: House combat reward and learning loss/damage counters.
// 9827: QuantBot harvesting anchor selection cycle.
// 9828: QuantBot crime-service construction allocation progress.
// 9829: QuantBot deterministic power-demand forecast samples.
// 9830: QuantBot coordinated waves, player orders, escorts and placement loss memory.
// 9833: City district gang buildup persists dangerous-building exposure.
// 9834: Former crime exposure slot stores mature-outbreak gathering time.
// 9835: Residential zones persist individual houses and apartment population.
// 9836: Airports persist reinforcement cooldown and partially deployed pairs.
// 9837: Network campaign/mission game types and shared-house co-op saves.
// 9838: QuantBot campaign assault membership, opening and recovery timers.
// 9839: Preserve scripted campaign attackers separately from automatic waves.
// 9840: Exact Workshop map and mod revisions.
// 9841: Cumulative gross city tax receipts per house (debriefing statistic).
// 9842: QuantBot original campaign economy, building permissions and depletion state.
// 9843: MOD5 setup extension stores the construction-yard limit.
// 9844: Ground route cadence and interpolated tile-step continuation.
// 9845: Dynasty projectile clock, steering and arming state.
// 9846: Refundable production payments preserve starting-credit provenance.
// 9847: Structures persist power-damage and foundation-decay state separately
//       (Dynasty-aligned degradation); older saves restore without foundation
//       decay because their single timer cannot identify the foundation.
// 9848: QuantBot opening dispersal sites and the cycle at which ordinary
//       regrouping resumes. They decide whether a starting unit is left alone
//       or marched back onto the home rock, so a save or network checkpoint
//       taken during the opening has to carry them.
// 9849: Measured Deviator contribution. Units carry their deviation control interval,
//       projectiles and Devastator fuses carry the beneficiary decided when they were
//       fired or armed, houses carry the measured outgoing/absorbed/terminal counters,
//       and the game carries the episode-id counter. Saves written before this version
//       have the old flat conversion estimate cleared on load
//       (DeviationReward::migrateLegacyLedger) so the two accountings cannot mix.
// 9850: MOD6 game rules persist the original unit damage checkbox.
// 9851: per-house spice income multiplier. Three places carry it, because no single one of
//       them can: MOD7 in GameInitSettings carries the *chosen* lobby rows (which may still
//       say Random), the SMUL block after the setup colours carries the *resolved* rows of a
//       saved match, and House carries the live factor the simulation actually pays out with.
// 9852: QuantBot army posture. A Custom Hard/Brutal house carries its posture
//       (offensive, withdrawing, recovering) and the cycle it entered it, the
//       cumulative mobile-combat attrition ledger with its baseline ring, the
//       tracked Custom wave and its shared objective, the protected assembly
//       point and the fair recall cursor. None of it can be recomputed after a
//       load: the ledger is cumulative, and the posture decides whether a unit
//       is marching home or marching out, so a save or network checkpoint taken
//       mid-withdrawal has to carry it.
// 9853: Micropolis city aircraft. The city helicopter and airplane replaced
//       their placeholder orbit/flyover state with the original sprite state:
//       the helicopter carries its home pad, patrol count, report cooldown,
//       scan cooldown, report tally and return-home flag; the airplane carries
//       its take-off frame and remaining flight budget. None of it can be
//       recomputed after a load — a report cooldown and a patrol count decide
//       whether the next congested tile produces a message or silence, and a
//       take-off frame decides which artwork is on screen. A 9852 save still
//       loads: the old fields are read and the aircraft resumes with a fresh
//       patrol instead of an orbit it no longer flies.
// 9854: UnitBase hunt-toward goal and retry count. A unit sent to an attacked
//       building with doHuntToward() walks there in Hunt and attacks only enemies
//       it meets on the way; a save taken mid-walk has to keep that rule. A 9853
//       save loads with no unit hunting toward anything.
// 9855: Modern RTS controls (docs/rts-controls.md). Units carry their player order queue
//       (Shift-queued orders, attack-move and patrol: up to 16 orders, whether the front
//       one was started, the walk retry count and the attack-move break-off point), and
//       builders carry the items set to repeat production. A 9854 save loads with empty
//       queues and no repeating items. Attack mode HOLD (10) is new in the same version.
// 9856: Construction Yard pre-placement queue. Every production queue entry
//       carries its reservation (id, plot, fallback flag) and every builder its
//       next reservation id and the cycles the front reservation has waited for
//       units to clear the plot. The plot decides where a finished building
//       appears, so it cannot be recomputed after a load. A 9854 save loads with
//       no reservations: every queued order keeps today's place-it-yourself flow.
// 9857: UnitBase formation membership: group id, formation slot and the group's speed
//       cap (docs/formations.md). A save taken mid-march keeps the group together at
//       its pace. A 9854 save loads with no unit in a formation.
// 9858: GameInitSettings MOD8: the plan-building-sites match rule, appended after the
//       MOD7 spice income block (docs/preplace-queue.md). A 9857 build does not know
//       MOD8 and would load such a save as vanilla, so it must refuse it. A 9857 save
//       loads with the rule on, the only behaviour 9857 had by default.
// 9859: Formation shapes and hunting in formation (docs/formations.md): UnitBase records
//       whether its formation is a hunting one, which the first contact of any member
//       breaks into a fight, and the formation's facing, along which the march keeps sonic
//       lanes clear. A 9858 or older save loads every formation as a plain march without a facing.
// 9860: One-speed formation march (docs/formations.md): UnitBase records its form-up tile
//       (where the member gathers before its group marches; invalid once marching), how its
//       order towards the slot is given again when the group has formed up, and the pace
//       unit's type (the slowest member, whose step time every capped member keeps). A 9859
//       or older save loads every formation as already marching at its speed cap.
// 9861: Form up where they stand (docs/formations.md): a save or replay may carry
//       CMD_UNIT_FORMATION_MOVE commands of order kind FormUp, which a 9860 build refuses,
//       so it must not load them. The layout is unchanged: a 9860 save loads as it is.
// 9862: QuantBot hunt parties (Blob waves, docs/formations.md): each party's phase, objective,
//       rally/fall-back point, contact and gather clocks, fall-back count, members and the
//       members waiting for the rear, appended to the QuantBot block. A 9861 save loads with no
//       party: its waves carry on as plain engine hunters.
// 9863: QuantBot force concentration (docs/formations.md, "Round 4"): the reserve bundle point,
//       the army-centre gathering point, the bundle's 30 s re-choice clock and the launch
//       gate's first-hold cycle, appended to the QuantBot block. A 9862 save loads with no
//       bundle: it is chosen afresh at the first unit pass.
// 9864: QuantBot defence while outnumbered (docs/formations.md, "Round 5"): the remembered
//       enemy army (each sighted fighter's id, value and last-seen cycle) and the defence
//       musters (building, point, clock, members), appended to the QuantBot block after the
//       bundle. A 9863 save (1.0.844) loads with no memory and no muster.
// 9865: QuantBot strategies (docs/ai-play-styles.md, "Strategies"): whether the strategy was
//       picked, its unit-mix strategy and its tempo, appended to the QuantBot block after the
//       musters. A 9864 save loads unpicked; the first update picks by the same pure function
//       of the game seed, the house and the config.
// 9866: QuantBot starting-mix bounds and tuned/bounded mixes (docs/ai-play-styles.md, section 8):
//       the starting ratios a Tuned or Bounded strategy resolved to (eight 16-bit basis points,
//       all zero for every other mix), appended to the QuantBot block after the strategy. A 9865
//       save loads as it is: none of its mixes needs them.
// 9868: QuantBot mix slots per special (docs/ai-play-styles.md, section 8): the resolved
//       Tuned/Bounded starting ratios hold ten slots (tank, siege tank, launcher, Devastator,
//       Sonic Tank, Deviator, ornithopter, trike, raider trike, quad) instead of the eight with one
//       special group. A 9866/9867 save loads its eight; the special share is split between the
//       specials the house can build. (The learning window keeps its eight-slot serialized form:
//       every production pass replaces it with the house's match totals before it is read.)
// 9871: The Natives house (HOUSE_NATIVES = 12, NUM_HOUSES 13): the object data, the house table
//       and every tile's explored/last-seen state carry a thirteenth house. 9869/9870 are left to
//       parallel branches. A 9868 or older save loads its twelve, gets no Natives house until one
//       is needed, and its sandworms are re-tagged to Natives on load (Game::loadSaveGame);
//       troopers an older save's crime raised cannot be told from a house's own and keep their
//       owner (see 9873).
// 9873: Natives follow-up (fix/natives-followup): the Natives house plays on its own team
//       (NATIVES_TEAM, the eleventh visibility slot, saved as the third bit of the byte that
//       holds teams 8 and 9, so object records keep their size), and a sandworm remembers the
//       house whose reinforcement brought it
//       (Sandworm::summonerHouseID; that house's team is spared). A 9871 or older save loads
//       with the Natives house moved off team 0, the new visibility slot copied from team 0's
//       (the team Natives saw with) and no summoner. Crime troopers of a pre-9871 save still
//       keep their owner: nothing that save stores tells them from the house's own (HANDOVER,
//       2026-10-24 Natives follow-up).
// 9874: Adds the continuous-ground-steps match rule to the Natives follow-up format.
//       GameInitSettings writes marker MOD9 with its byte after MOD8's. MOD8 and older
//       settings load with the rule off, preserving the movement they were played with.
// 9875: QuantBot saves its AI role (docs/ai-roles.md) as a byte where it stored the support
//       flag: 0 Both, 1 Builder (the former support mode), 2 Fighter. An older save's flag
//       loads as Builder or Both.
// 9876: GameInitSettings MOD10 adds the hashed planned-construction rules (placement retry,
//       shared yard queue); production queue entries add their shared-queue plan order.
// 9877: GameInitSettings MOD11 adds the hashed slow-city-year rule (a 120 s city year).
// 9878: Tornie 1.0.546 integration: production technology, slow effects, Doublefinery bays,
//       family gameplay rules, research, campaign options and expanded cooperative state.
// 9879: GameInitSettings MOD13 appends the hashed shared-factory-queue rule.
// 9880 (unreleased batch): QuantBot's role byte may be 3 (Off): a human switched the house's AI
//       partner off in game (CMD_AI_SUPPORT_ROLE, docs/ai-roles.md). Every city house slot saves
//       its own tax rate; the old shared rate is a retired slot (older saves apply it to every
//       house). GameInitSettings MOD14 appends the Micropolis land value rule.
// 9881: Per-house Research Lab state and generated Civ Wars worm origins.
// 9882: GameInitSettings MOD17 appends research pace, frozen map area and damage land value.
// 9883: MOD18 drops obsolete research map area and adds mountain scenery; MOD17/9882 stays frozen.
// 9884: MOD19 adds technology installments; houses capture study terms and exact payments.
// 9885: QuantBot persists sustained, serviceable repair-capacity pressure.
// 9887: Game saves the authored mission objectives ([OBJECTIVES]) after the win/lose flags, and
//       triggers may be the new BreachTrigger (type 3, [EVENTS] BreachN).
// 9888: The Park structure (Structure_Park, item 89): the ObjectData table and every per-item
//       house table hold 90 items, and a Park object may follow. No field changes: an older save
//       stores 89 rows and its Park row takes the active ObjectData.ini (Game::loadSaveGame).
// 9889: GameInitSettings MOD20 appends the Custom Game starting tech level (0 = the map's level).
//       No other field changes; the bump keeps older builds from misreading the longer block.
// 9890: The city airplane (AmbientAirplane) saves its bomb load, rearm timer and bomb sight tile
//       after its flight budget; a plane from an older save gets a full load. A Bullet may be the new Bullet_Bomb
//       (16). The Airport still saves its Ornithopter patrol timer and pair counter, which stand
//       still unless the match rule Airport Ornithopter Patrol is on. The three city plane rules
//       are bits 2-4 of the MOD15 Trooper byte, set only in their non-default state.
// 9891: The city airplane also saves its stick tail counter and stick clock (AmbientAirplane::
//       stickGap, stickPhase) after the bomb sight tile, and an Airport saves its plane
//       purchase cooldown after the patrol counters. An Explosion may be the new Explosion_Bomb
//       (14). Three more city plane rules are bits 5-7 of the MOD15 Trooper byte.
// 9892: The city airplane also saves whether it was bought (AmbientAirplane::bought) after the
//       stick clock: the Airport's free plane is counted apart from bought planes.
// 9893: A House saves whether its Repair Yards have repaired units flown back to where they
//       were picked up (House::repairReturnEnabled, CMD_HOUSE_REPAIR_RETURN) after its
//       auto-repair flag. A house from an older save has it on, which is what yards did before.
// 9894: QuantBot saves its Carryall manoeuvres after the repair-capacity wait: the units under
//       a lift order, the planned rear or flank drop and the retreat state (QuantBot::
//       saveAirlift). An older save has none; a bot plans its next manoeuvre afresh.
// 9895: The Airport is 4x4 tiles and saves whether it is compact (Airport::compact, 3x3) after
//       its purchase cooldown. An Airport from an older save is compact: its tiles in that save
//       hold a 3x3 claim.
// 9896: QuantBot's Carryall manoeuvre state (9894) grows: every lift job saves its objective,
//       and the planned harvester or perimeter raid, its retry clock and the raid counts follow
//       the retreat state (QuantBot::saveAirlift). A 9894 or 9895 save has none of these.
// 9897: An Airport saves the clock of its free plane (Airport::freePlaneTimer) after the compact
//       flag: the free plane now takes as long as a Palace takes to make a Saboteur. An older
//       save's Airports start with a full clock.
// 9898: A House saves its record of city airplane bombs on its buildings after the research
//       payment state (House::saveAirRaid): the cycle of the last bomb, up to eight recent hit
//       tiles with their cycles, and the count and clock of the Rocket Turrets its QuantBot
//       ordered against the raid (AirRaidTurrets). A house from an older save has no record:
//       it has not been bombed.
// 9899: City Plane Build Time: an Airport's saved purchase clock is the build of a bought plane.
//       An older save's clock followed a plane already launched and is cleared on load.
// 9900: Zone Garrisons: a Residential, Commercial or Industrial zone saves the soldiers inside it
//       (object ids in the order they entered), its garrison's target and its search clock after
//       its residential population. An older save's zones are empty.
// 9901: Fremen Palace Worm: a sandworm saves whether it is a Palace worm, its life left and its
//       Spice Bloom target after its Civ Wars origin. An older save's worms are wild.
// 9902: Hospitals heal infantry: the CitySimulation block ends with the hospital state
//       (DuneCity::HospitalCareState): the census's civic overlays (zone id, Hospital or Church)
//       and every soldier's Hospital trip (soldier, Hospital, tile, stage, carried, start cycle).
//       An older save has none; its first census designates the overlays again.
// 9904: Civic overlay pacing: after the hospital state, the city day each Hospital and Church
//       overlay was put on its zone and each house's last Hospital and Church change
//       (HospitalCareState::savePacing). An older save's overlays count from the day it loads.
// 9905: Garrison health: ObjectData adds GarrisonHealTime; each zone saves the
//       damage and regeneration remainders of its occupants, in entry order.
// 9906: QuantBot persists its EconomyFirst opening spend, zone/turret orders and policy latches.
// 9907: Garrison shelter saves collapse tuning, healing-only remainders, relocation crossings and transit intent.
// 9909: ObjectData persists each house's default-off infantry balance selector.
// 9910: QuantBot persists GarrisonGrowRelease quiet clocks and resting lots after EconomyFirst.
// 9911: Garrison capacity equals density; occupants no longer heal. ObjectData and zones
//       omit the retired healing rate/remainders; older records are consumed without applying them.
// 9912: Garrison occupants no longer retreat at low building HP. The obsolete zone
//       crossing latch is omitted; 9907..9911 records are consumed without restoring it.
// 9913: City Plane Build Time retired: an Airport's purchase clock follows a plane already launched,
//       and bit 2 of the city rules byte is clear. A 9899-9912 save with the rule on launches the
//       planes its Airports were building when it loads (Game::loadSaveGame). Layout unchanged.
// 9914: Each Hospital's count of infantry healed to full (HospitalCareState::saveHealed, after the
//       civic pacing record in the CitySimulation stream). An older save's Hospitals start at 0.
// 9918: QuantBot's PlaneSpam window (CityAircraft::PlaneSpamWindow: start cycle, income then, last
//       window's income, plane spend; QuantBot tail after GarrisonGrowRelease). An older save starts
//       the window at cycle 0 with nothing counted.
// 9920: QuantBot's required Silo recovery latch (earned storage reached 80%, held until below 60%),
//       a bool tail after the PlaneSpam window. An older save starts unlatched. 9915-9917 and 9919
//       were reserved for unreleased changes and are never written.
// 9921: QuantBot persists StrikeStaging's adaptive strike size, its success streak and the strike that
//       is out (QuantBot::saveStrikeState, the QuantBot tail after the Silo recovery latch). An older
//       save starts at size 0 (the wave readiness), no streak and no strike out.
// 9922: Each builder's stuck-placement wait (BuilderBase::stuckPlacementWaitCycles, the tail after
//       upgradeProgressFromStartingCredits): how long a human-only house's finished building has waited
//       in a Construction Yard to be placed. An older save starts every wait at 0. (Placeholder; the
//       final number is set at landing.)
// 9923: Each structure's last-hit cycle (StructureBase::lastDamageCycle_, the tail of the StructureBase record),
//       which holds an AI structure's repair for 5 s after each hit. An older save's structures start unhit.
// 9924: The last-hit cycle is gone again with the AI repair hold it served (protocol 250). A 9923 save's
//       field is read and discarded.
// 9925: Game-owned QuantBot team knowledge, between triggers and command history. Older saves
//       start with an empty honest ledger; legacy sightings are not legitimate observation evidence.
// 9926: Concrete first: each house's switch (House::concreteFirstEnabled, after repairReturnEnabled)
//       and each queued order's foundationFor (ProductionQueueItem, after planOrder), the building a
//       planned slab was planned for. An older save loads the switch on and no links.
// 9927: Auto upgrade: each house's switch (House::autoUpgradeEnabled, after concreteFirstEnabled).
//       An older save loads it off.
// 9928: Razor mod only: a Devastator writes its turret, as every TankBase does (after TrackedUnit's fields),
//       and the unit speeds are the hack's. An older Razor save takes both from the mod as it is now.
// 9929: Mega Drive hacks only: see each reader of SAVEGAMEVERSION_RAZOR_TIMERS. Older saves start those fields unset.
#define SAVEGAMEVERSION     9929
/// First save with the Mega Drive hacks' timers and flags of 9929.
#define SAVEGAMEVERSION_RAZOR_TIMERS 9929
/// First save with the Razor mod's turreted Devastator and the hack's ground speeds.
#define SAVEGAMEVERSION_RAZOR_MOVEMENT 9928
/// First save with the Auto upgrade switch.
#define SAVEGAMEVERSION_AUTO_UPGRADE 9927
/// First save with the Concrete first switch and each planned slab's building.
#define SAVEGAMEVERSION_CONCRETE_FIRST 9926
/// The only save with each structure's last-hit cycle (retired in SAVEGAMEVERSION_STRUCTURE_NO_LAST_HIT).
#define SAVEGAMEVERSION_STRUCTURE_LAST_HIT 9923
/// First save without each structure's last-hit cycle.
#define SAVEGAMEVERSION_STRUCTURE_NO_LAST_HIT 9924
/// First save with the versioned QuantBot knowledge project block.
#define SAVEGAMEVERSION_QUANTBOT_KNOWLEDGE 9925
/// First save with each builder's stuck-placement wait.
#define SAVEGAMEVERSION_HUMAN_STUCK_BUILD 9922
/// First save with StrikeStaging's strike size, streak and strike record (QuantBot tail).
#define SAVEGAMEVERSION_STRIKE_STAGING 9921
/// First save with QuantBot's Silo recovery latch.
#define SAVEGAMEVERSION_STORAGE_OVERFLOW_RECOVERY 9920
/// First save with QuantBot's PlaneSpam window.
#define SAVEGAMEVERSION_PLANE_SPAM_WINDOW 9918
/// First save with each Hospital's healed-infantry count.
#define SAVEGAMEVERSION_HOSPITAL_HEALED_COUNT 9914
/// First save in which no Airport is building a bought plane (City Plane Build Time retired).
#define SAVEGAMEVERSION_CITY_PLANE_NO_BUILD_TIME 9913
/// First save without the automatic low-health garrison retreat latch.
#define SAVEGAMEVERSION_ZONE_GARRISON_NO_AUTO_RETREAT 9912
/// First save without garrison healing rate or occupant division remainders.
#define SAVEGAMEVERSION_ZONE_GARRISON_NO_HEAL 9911
/// First save with GarrisonGrowRelease quiet clocks and resting lots (QuantBot tail).
#define SAVEGAMEVERSION_GARRISON_GROW_RELEASE 9910
/// First save with the per-house infantry balance selector after the complete garrison tail.
#define SAVEGAMEVERSION_INFANTRY_BALANCE 9909
/// First save with EconomyFirst opening resource reservations and accepted material markers.
#define SAVEGAMEVERSION_ECONOMY_FIRST_STATE 9906
/// First save with immune occupants, normal collapse damage and deterministic emergency relocation.
#define SAVEGAMEVERSION_ZONE_GARRISON_SHELTER 9907
/// First save with exact garrison damage/healing remainders and the healing rate.
#define SAVEGAMEVERSION_ZONE_GARRISON_HEALTH 9905
/// First save with the civic overlay pacing record (Hospitals and Churches stay on their zones).
#define SAVEGAMEVERSION_CIVIC_PACING 9904
/// First save with a captured zone's original owner (Zone Garrisons: an emptied captured zone returns).
#define SAVEGAMEVERSION_ZONE_GARRISON_RETURN 9903
/// First save with the Hospital trips and civic overlays (Hospital Care).
#define SAVEGAMEVERSION_HOSPITAL_CARE 9902
/// First save with a sandworm's Palace worm state (Fremen Palace Worm).
#define SAVEGAMEVERSION_PALACE_WORM 9901
/// First save with a zone's garrison (Zone Garrisons).
#define SAVEGAMEVERSION_ZONE_GARRISON 9900
/// First save whose Airport purchase clock is a plane's build (City Plane Build Time).
#define SAVEGAMEVERSION_CITY_PLANE_BUILD_TIME 9899
/// First save with a House's record of bomb hits and its air raid turret orders.
#define SAVEGAMEVERSION_AIR_RAID_RECORD 9898
/// First save with an Airport's free plane clock.
#define SAVEGAMEVERSION_AIRPORT_FREE_PLANE_CLOCK 9897
/// First save with the raid part of QuantBot's Carryall manoeuvre state.
#define SAVEGAMEVERSION_AIRLIFT_RAIDS 9896
/// First save whose Airports say whether they are compact (3x3) or the full 4x4.
#define SAVEGAMEVERSION_AIRPORT_4X4 9895
/// First save with QuantBot's Carryall manoeuvre state.
#define SAVEGAMEVERSION_AIRLIFT 9894
/// First save whose houses carry the Repair Yard "Return units" switch.
#define SAVEGAMEVERSION_REPAIR_RETURN 9893
/// First save whose city airplanes say whether they were bought.
#define SAVEGAMEVERSION_CITY_PLANE_FREE 9892
/// First save with the stick gap counter of a city airplane and an Airport's purchase cooldown.
#define SAVEGAMEVERSION_CITY_PLANE_PURCHASE 9891
/// First save whose city airplanes carry a bomb load and that may hold a Bullet_Bomb.
#define SAVEGAMEVERSION_CITY_PLANE_BOMBS 9890
/// First save whose GameInitSettings carries the Custom Game starting tech level (MOD20).
#define SAVEGAMEVERSION_START_TECH_LEVEL 9889
/// First save that may hold Park objects (item 89; Num_ItemID 90).
#define SAVEGAMEVERSION_PARK 9888
/// First save with MissionObjectives and BreachTrigger.
#define SAVEGAMEVERSION_MISSION_OBJECTIVES 9887
/// First save with the integrated Tornie 1.0.546 state (independent of upstream save versions).
#define SAVEGAMEVERSION_TORNIE546 9878
/// First save with the Natives house slot (NUM_HOUSES 13); older ones stored NUM_PLAYER_HOUSES.
#define SAVEGAMEVERSION_NATIVES 9871
/// First save with NATIVES_TEAM's visibility slot and the sandworm's summoner.
#define SAVEGAMEVERSION_NATIVES_TEAM 9873
/// First save with QuantBot's AI role byte instead of the support flag.
#define SAVEGAMEVERSION_AI_ROLE 9875
/// First save whose QuantBot role byte may be AIRole::Off.
#define SAVEGAMEVERSION_AI_ROLE_OFF 9880
/// First save with a tax rate per city house instead of one shared rate.
#define SAVEGAMEVERSION_HOUSE_TAX_RATE 9880
/// First save with per-house research state and Research Lab / Trooper Anti-Air rules.
#define SAVEGAMEVERSION_RESEARCH_LAB 9881
/// First save with map-scaled Research Pace and damage-sensitive city land value rules.
#define SAVEGAMEVERSION_RESEARCH_PACE 9882
/// First save with fixed-size research and the Mountain Scenery rule (MOD18).
#define SAVEGAMEVERSION_MOUNTAIN_SCENERY 9883
/// First save with captured research payment mode, cost, duration and paid-so-far (MOD19).
#define SAVEGAMEVERSION_RESEARCH_INSTALLMENTS 9884
/// First save with the repair-capacity pressure anchor and simulation clock.
#define SAVEGAMEVERSION_REPAIR_CAPACITY 9885
/// Original Campaign AI mode, authored team membership and schedule.
#define SAVEGAMEVERSION_ORIGINAL_CAMPAIGN_AI 9886

// v1.0.0–v1.0.7 shipped SAVEGAMEVERSION 9810 with Num_ItemID=48.
// v1.0.8–v1.0.10 also used 9810 but with Num_ItemID=52 (4 items added
// without bumping the version — the bug this fixes).
#define LEGACY_NUM_ITEM_ID_DUNELEGACY  41   // Original Dune Legacy 0.99.x: Structure_LastID=19, Unit_Troopers=40
#define LEGACY_NUM_ITEM_ID_9810  48

#define MAX_PLAYERNAMELENGHT    24

#define DIAGONALSPEEDCONST (FixPt_SQRT2 >> 1)           // = sqrt(2)/2 = 0.707106781


#define GAMESPEED_MAX 32
// Fastest: 2ms per cycle (500 cycles/s), twice the previous 4ms setting.
// Default tick-based gameplay conversions remain at 16ms.
#define GAMESPEED_MIN 2
#define GAMESPEED_DEFAULT 16  // 16ms per cycle = default game speed (matches 0.97.5)
#define MILLI2CYCLES(MILLISECONDS) ((MILLISECONDS)/GAMESPEED_DEFAULT)   // this is calculated in game milliseconds (dune 2 has about the same in game speed "fastest")
#define VOLUME_MAX 100
#define VOLUME_MIN 0

#define NUM_ZOOMLEVEL   3

#define WINLOSEFLAGS_AI_NO_BUILDINGS        0x01
#define WINLOSEFLAGS_HUMAN_HAS_BUILDINGS    0x02
#define WINLOSEFLAGS_QUOTA                  0x04
#define WINLOSEFLAGS_TIMEOUT                0x08
// Bit 0x10 (set in some original Dune II scenarios, WinFlags=19/23) has no meaning and is ignored,
// as in Dune II and upstream Dune Legacy. DuneCity has no population/economic victory.

#define MAX_XSIZE 512
#define MAX_YSIZE 512

#define BUILDRANGE 2
#define MIN_CARRYALL_LIFT_DISTANCE 6
#define STRUCTURE_ANIMATIONTIMER 31

#define RANDOMSPICEMIN (111 - 37)        //how much spice on each spice tile
#define RANDOMSPICEMAX (111 + 37)
#define RANDOMTHICKSPICEMIN (222 - 74)
#define RANDOMTHICKSPICEMAX (222 + 74)

#define TILESIZE    64              // size of tile pieces 16x16 in zoom level 0

#define D2_TILESIZE 16              // the size of a tile in D2

#define SIDEBARWIDTH 144
#define SIDEBAR_COLUMN_WIDTH 12

#define NONE_ID (static_cast<Uint32>(-1))          // unsigned -1
#define INVALID_POS (-1)
#define INVALID (-1)
#define INVALID_GAMECYCLE (static_cast<Uint32>(-1))

#define NUM_TEAMS 9
/// The Natives house's team: no lobby row can choose it (lobby teams are 1-9, team 0 is the
/// anonymous houses a custom map creates), so worms and crime troopers are hostile to every
/// other house, anonymous ones included. It is no participant in any win/lose check.
#define NATIVES_TEAM (NUM_TEAMS + 1)
#define NUM_TEAM_SLOTS (NUM_TEAMS + 2)

#define DEVIATIONTIME MILLI2CYCLES(120*1000)
#define TRACKSTIME MILLI2CYCLES((1 << 16))
#define HARVESTERMAXSPICE 700
#define HARVESTSPEED (0.1344_fix)
#define BADLYDAMAGEDRATIO (0.5_fix)                //if health/getMaxHealth() < this, damage will become bad - smoke and shit
#define HEAVILYDAMAGEDRATIO (025_fix)             //if health/getMaxHealth() < this, damage will become heavy damage - red color
#define HEAVILYDAMAGEDSPEEDMULTIPLIER (0.75_fix)
#define ROADSPEEDMULTIPLIER          (4)          //how much faster ground units move on road tiles
#define NUMSELECTEDLISTS 9
#define NUM_INFANTRY_PER_TILE 5                 //how many infantry can fit on a tile

#define UNIT_REPAIRCOST (0.1_fix)
#define DEFAULT_GUARDRANGE 10                   //0 - 10, how far unit will search for enemy when guarding
#define DEFAULT_STARTINGCREDITS 3000

#define HUMANPLAYERCLASS        "HumanPlayer"
#define DEFAULTAIPLAYERCLASS    "qBotEasy"


#ifndef RESTRICT
#if defined(_MSC_VER)
#define RESTRICT __restrict
#elif defined(__GNUC__) || defined(__clang__)
#define RESTRICT __restrict__
#else
#define RESTRICT
#endif
#endif // RESTRICT

#endif //DEFINITIONS_H
