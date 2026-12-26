// Built-in copy of config/Achievements.ini from Tornie upstream 1.0.546.
#pragma once
namespace achievements {
inline constexpr const char* defaultCatalog=
R"ACHIEVEMENTS(; Dune Legacy Tornie — UTF-8, local achievements. No gameplay effects.
; Rule + Statistic + Target define extensible rules. Secret=true hides locked names.
; Roadkill uses a 2000 ms simulation window; spice credits count refinery deposits.

[PACIFISM]
Name=Pacifism
Description=Win without destroying enemy units or structures. Captures are allowed.
Rule=Pacifism
Statistic=
Target=1
Secret=false

[TRUE_PACIFIST]
Name=True Pacifist
Description=Win without dealing damage to an opponent.
Rule=TruePacifist
Statistic=
Target=1
Secret=false

[PRISE_DE_CONTROLE]
Name=Taking Control
Description=Capture your first enemy structure with infantry.
Rule=Lifetime
Statistic=StructuresCaptured
Target=1
Secret=false

[INFILTRATION]
Name=Infiltration
Description=Capture 10 enemy structures in total.
Rule=Lifetime
Statistic=StructuresCaptured
Target=10
Secret=false

[SANS_TIRER]
Name=Without Firing a Shot
Description=Win after capturing an enemy structure, without any enemy destruction attributed to you.
Rule=CapturePacifism
Statistic=
Target=1
Secret=false

[NO_MERCY]
Name=No Mercy
Description=Win campaign mission 1 with no enemy units or structures remaining.
Rule=NoMercy
Statistic=
Target=1
Secret=false

[TOTAL_ANNIHILATION]
Name=Total Annihilation
Description=Win a skirmish or custom game with no opposing units or structures remaining.
Rule=Annihilation
Statistic=
Target=1
Secret=false

[ROADKILL]
Name=Roadkill
Description=Crush 5 enemy infantry with the same vehicle within 2 simulation seconds.
Rule=Roadkill
Statistic=
Target=5
Secret=false

[STEAMROLLER]
Name=Steamroller
Description=Crush 10 enemy infantry in one match.
Rule=Match
Statistic=InfantryCrushed
Target=10
Secret=false

[TRUE_COLORS]
Name=True Colors
Description=Win a custom or multiplayer game with a nonstandard house color.
Rule=TrueColors
Statistic=
Target=1
Secret=false

[THE_SPICE_MUST_FLOW]
Name=The Spice Must Flow
Description=Refine 10,000 spice credits in one match.
Rule=Match
Statistic=SpiceHarvested
Target=10000
Secret=false

[SPICE_EMPIRE]
Name=Spice Empire
Description=Refine 100,000 spice credits in total.
Rule=Lifetime
Statistic=SpiceHarvested
Target=100000
Secret=false

[FIRST_VICTORY]
Name=First Victory
Description=Win your first match.
Rule=Lifetime
Statistic=GamesWon
Target=1
Secret=false

[CONQUER_ARRAKIS]
Name=Conquer Arrakis
Description=Complete a campaign by winning its final mission.
Rule=CampaignCount
Statistic=Any
Target=1
Secret=false

[MASTER_OF_ARRAKIS]
Name=Master of Arrakis
Description=Complete campaigns for all eight H/A/O/F/S/M/N/R houses across the included mods.
Rule=CampaignCount
Statistic=
Target=8
Secret=false

[ATREIDES_COMMANDER]
Name=Atreides Commander
Description=Complete an Atreides campaign.
Rule=CampaignHouse
Statistic=Atreides
Target=1
Secret=false

[HARKONNEN_COMMANDER]
Name=Harkonnen Commander
Description=Complete a Harkonnen campaign.
Rule=CampaignHouse
Statistic=Harkonnen
Target=1
Secret=false

[ORDOS_COMMANDER]
Name=Ordos Commander
Description=Complete an Ordos campaign.
Rule=CampaignHouse
Statistic=Ordos
Target=1
Secret=false

[FREMEN_COMMANDER]
Name=Fremen Commander
Description=Complete a Fremen campaign.
Rule=CampaignHouse
Statistic=Fremen
Target=1
Secret=false

[SARDAUKAR_COMMANDER]
Name=Sardaukar Commander
Description=Complete a Sardaukar campaign.
Rule=CampaignHouse
Statistic=Sardaukar
Target=1
Secret=false

[MERCENARY_COMMANDER]
Name=Mercenary Commander
Description=Complete a Mercenary campaign.
Rule=CampaignHouse
Statistic=Mercenary
Target=1
Secret=false

[NEUTRAL_COMMANDER]
Name=Neutral Commander
Description=Complete a Neutral campaign.
Rule=CampaignHouse
Statistic=Neutral
Target=1
Secret=false

[REBEL_COMMANDER]
Name=Rebel Commander
Description=Complete a Rebel campaign.
Rule=CampaignHouse
Statistic=Rebels
Target=1
Secret=false

[NO_CASUALTIES]
Name=No Casualties
Description=Win a match without losing a unit.
Rule=NoCasualties
Statistic=
Target=1
Secret=false

[WORM_HUNTER]
Name=Worm Hunter
Description=Kill a sandworm.
Rule=Lifetime
Statistic=SandwormsKilled
Target=1
Secret=false

[SPICE_BLOOM]
Name=Spice Bloom
Description=Trigger your first spice bloom.
Rule=Lifetime
Statistic=SpiceBloomsTriggered
Target=1
Secret=false

[VETERAN_COMMANDER]
Name=Veteran Commander
Description=Win 25 matches.
Rule=Lifetime
Statistic=GamesWon
Target=25
Secret=false

[BUILDER]
Name=Builder
Description=Build 100 structures in total.
Rule=Lifetime
Statistic=StructuresBuilt
Target=100
Secret=false

[ARMY_OF_ARRAKIS]
Name=Army of Arrakis
Description=Produce 500 units in total.
Rule=Lifetime
Statistic=UnitsBuilt
Target=500
Secret=false

[PALACE_POWER]
Name=Palace Power
Description=Successfully activate a palace ability.
Rule=Lifetime
Statistic=PalaceAbilitiesUsed
Target=1
Secret=false

[FLAME_MASTER]
Name=Flame Master
Description=Destroy 50 enemies with Flame Tanks in total.
Rule=Lifetime
Statistic=FlameTankKills
Target=50
Secret=false

[TORNIE_ARSENAL]
Name=Custom Arsenal
Description=Produce three different custom unit types in one match in Tornie, Jericho or ArcaKev (including Lite).
)ACHIEVEMENTS"
R"ACHIEVEMENTS(DescriptionFr=Produire trois types d’unités personnalisées dans une partie de Tornie, Jericho ou ArcaKev (Lite compris).
Rule=Arsenal
Statistic=
Target=3
Secret=false

[AGAINST_THE_ODDS]
Name=Against the Odds
Description=Win a custom game against at least one Hard or Brutal enemy AI.
Rule=HighDifficulty
Statistic=
Target=1
Secret=false

[HOUSE_COLLECTOR]
Name=House Collector
Description=Win with all twelve factions: Atreides, Harkonnen, Ordos, Fremen, Sardaukar, Mercenary, Neutral, Rebels, Wildspade, Kleshmersh, Tharpique and Corruptique.
Rule=VictoryHouses
Statistic=
Target=12
Secret=false

[RED_HARVEST]
Name=Red Harvest
Description=Collect red spice with a harvester.
Rule=SpiceTypes
Statistic=
Target=2
Secret=false

[GREEN_HARVEST]
Name=Green Harvest
Description=Collect green spice with a harvester.
Rule=SpiceTypes
Statistic=
Target=4
Secret=false

[SPICE_COLLECTOR]
Name=Spice Collector
Description=Collect at least two different spice types in one match.
Rule=SpiceCount
Statistic=
Target=2
Secret=false

[RULER_OF_ARRAKIS]
Name=Ruler of Arrakis
Description=Win a campaign mission with a displayed score of at least 1000.
Rule=Lifetime
Statistic=BestCampaignScore
Target=1000
Secret=false

[WILDSPADE_COMMANDER]
Name=Wildspade Commander
Description=Complete the Wildspade campaign.
Rule=CampaignHouse
Statistic=Wildspade
Target=1
Secret=false

[KLESHMERSH_COMMANDER]
Name=Kleshmersh Commander
Description=Complete the Kleshmersh campaign.
Rule=CampaignHouse
Statistic=Kleshmersh
Target=1
Secret=false

[THARPIQUE_COMMANDER]
Name=Tharpique Commander
Description=Complete the Tharpique campaign.
Rule=CampaignHouse
Statistic=Tharpique
Target=1
Secret=false

[CORRUPTIQUE_COMMANDER]
Name=Corruptique Commander
Description=Complete the Corruptique campaign.
Rule=CampaignHouse
Statistic=Corruptique
Target=1
Secret=false

[JERICHO_MASTER]
Name=Master of Jericho
Description=Complete all twelve campaigns in Jericho.
Rule=ModCampaignCount
Statistic=Jericho
Target=12
Secret=false

[MISSILE_BARRAGE]
Name=Missile Barrage
Description=Launch at least three palace missiles in a single match.
Rule=Match
Statistic=PalaceMissilesLaunched
Target=3
Secret=false

[BLUE_HARVEST]
Name=Blue Harvest
Description=Collect blue spice with a harvester.
Rule=SpiceTypes
Statistic=
Target=16
Secret=false

[PURPLE_HARVEST]
Name=Purple Harvest
Description=Collect purple spice with a harvester.
Rule=SpiceTypes
Statistic=
Target=8
Secret=false

[CHAOS_CONQUEROR]
Name=Chaos Conqueror
Description=Complete a campaign started with Chaos Mode enabled.
Rule=ChaosCampaign
Statistic=
Target=1
Secret=false

[COOP_CONQUEROR]
Name=Together on Arrakis
Description=Complete a cooperative campaign with a human or AI ally. Easy Mode is allowed.
Rule=Lifetime
Statistic=CoopCampaignsCompleted
Target=1

[FUEL_WASTE]
Name=Fuel Waste
Description=Resolve a palace missile without damaging any unit or building, including allies.
Rule=Lifetime
Statistic=EmptyMissiles
Target=1

[DEMOLITION_STRIKE]
Name=Demolition Strike
Description=Destroy at least three enemy buildings with one palace missile.
Rule=Lifetime
Statistic=BestMissileStructures
Target=3

[ELITE_SCORE]
Name=Elite Commander
Description=Score at least 1,500 on the results screen of a won campaign mission.
Rule=Lifetime
Statistic=BestCampaignScore
Target=1500

[LEGENDARY_SCORE]
Name=Legendary Commander
Description=Score at least 2,000 in a won campaign mission.
Rule=Lifetime
Statistic=BestCampaignScore
Target=2000

[SCORE_COLLECTOR]
Name=Score Collector
Description=Accumulate 10,000 points from won solo campaign missions.
Rule=Lifetime
Statistic=CampaignScoreTotal
Target=10000

[HUNDRED_VICTORIES]
Name=A Hundred Victories
Description=Win 100 games in total.
Rule=Lifetime
Statistic=GamesWon
Target=100

[HARD_LESSONS]
Name=Hard Lessons
Description=Finish 10 games with a defeat. Quitting does not count.
Rule=Lifetime
Statistic=GamesLost
Target=10

[WAR_OF_ATTRITION]
Name=War of Attrition
Description=Lose 250 units in total.
Rule=Lifetime
Statistic=UnitsLost
Target=250

[ENEMY_ARMY]
Name=Army Breaker
Description=Destroy 1,000 enemy units in total.
Rule=Lifetime
Statistic=EnemyUnitsDestroyed
Target=1000

[BASE_BREAKER]
Name=Base Breaker
Description=Destroy 250 enemy buildings in total.
Rule=Lifetime
Statistic=EnemyStructuresDestroyed
Target=250

[MASTER_BUILDER]
Name=Master Builder
Description=Construct 500 buildings in total.
Rule=Lifetime
Statistic=StructuresBuilt
Target=500

[MASS_PRODUCTION]
Name=Mass Production
Description=Produce 2,000 units in total.
Rule=Lifetime
Statistic=UnitsBuilt
Target=2000

[INFILTRATION_EXPERT]
Name=Infiltration Expert
Description=Capture 50 enemy buildings in total.
Rule=Lifetime
Statistic=StructuresCaptured
Target=50

[DESERT_EXTERMINATOR]
Name=Desert Exterminator
Description=Defeat 10 sandworms in total, including their half-health retreat.
Rule=Lifetime
Statistic=SandwormsKilled
Target=10

[CRUSHING_ADVANCE]
Name=Crushing Advance
)ACHIEVEMENTS"
R"ACHIEVEMENTS(Description=Crush 100 enemy infantry in total.
Rule=Lifetime
Statistic=InfantryCrushed
Target=100

[SPICE_TYCOON]
Name=Spice Tycoon
Description=Deposit 1,000,000 spice credits in refineries in total.
Rule=Lifetime
Statistic=SpiceHarvested
Target=1000000

[BLOOM_EXPLORER]
Name=Bloom Explorer
Description=Trigger 25 spice blooms in total.
Rule=Lifetime
Statistic=SpiceBloomsTriggered
Target=25

[PALACE_VETERAN]
Name=Palace Veteran
Description=Use 50 palace abilities in total.
Rule=Lifetime
Statistic=PalaceAbilitiesUsed
Target=50

[MISSILE_COMMAND]
Name=Missile Command
Description=Launch 25 palace missiles in total.
Rule=Lifetime
Statistic=PalaceMissilesLaunched
Target=25

[SELL_FIRST_BUILDING]
Name=Liquid assets
Description=Sell your first building.
Rule=Lifetime
Statistic=StructuresSold
Target=1

[ARCAKEV_MASTER]
Name=Master of ArcaKev
Description=Complete all twelve campaigns in ArcaKev.
Rule=ModCampaignCount
Statistic=ArcaKev
Target=12
Secret=false

[ARCAKEV_LITE_MASTER]
Name=Master of ArcaKev Lite
Description=Complete all six campaigns in ArcaKev Lite.
Rule=ModCampaignCount
Statistic=ArcaKevLite
Target=6
Secret=false

[COOP_RESCUED]
Name=Victory Beyond Defeat
Description=Be eliminated in co-op and have a surviving ally win the mission for your team.
Rule=Lifetime
Statistic=CoopVictoriesRescued
Target=1

[COOP_RESCUER]
Name=No Ally Left Behind
Description=Survive and win a co-op mission after at least one ally has been eliminated.
Rule=Lifetime
Statistic=CoopVictoriesRescuing
Target=1

[PALACE_SABOTEUR]
Name=Palace Infiltrator
Description=Destroy an enemy Palace with a Saboteur.
Rule=Lifetime
Statistic=PalacesSabotaged
Target=1
)ACHIEVEMENTS";
}
