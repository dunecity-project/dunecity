The enemy houses run the classic Dune Legacy AI (AIPlayer) at Hard, not QuantBot. You are their only enemy, so everything they do is aimed at you. They think every 50 cycles.

**Attack timing.**

| House | First attack | Later attacks, about every |
|---|---|---|
| Harkonnen | 540 s | 240 s |
| Ordos | 600 s | 272 s |
| Fremen | 630 s | 288 s |
| Sardaukar | 660 s | 304 s |

The later interval is 15000 cycles plus 1000 per house id. Because the four intervals differ, the schedules drift apart and later waves overlap irregularly.

**How they attack.** Every unit of the house in guard, area-guard or ambush mode joins, except harvesters, MCVs, carryalls and saboteurs. Each unit moves on its own to the building of yours nearest the first of them, then switches to hunt and keeps attacking the nearest targets. They never retreat. Units already hunting are not re-sent.

**How they defend.** When one of their buildings or harvesters is hit, every idle combat unit of that house (not hunting, no target) goes for the attacker. A guard or ambush unit that is hit switches to hunt. One raid on a base or harvester therefore pulls that house's whole idle army onto the raiders.

**Maintenance.** They repair every damaged building. They upgrade a producer when they hold more than 2000 credits and it is at full health. Their Construction Yard already upgrades above 900 credits, past the first level only once they own a Radar.

**Yard build order**, in priority order:
1. A Windtrap if they have none.
2. Refineries up to three.
3. Radar, Starport, one Rocket Turret, Light Factory, Heavy Factory.
4. Below 1000 credits they stop here. Otherwise: Rocket Turrets up to three, House IX, Repair Yard, Palace, a fourth turret, WOR, High Tech Factory, a fifth turret, a second Heavy Factory.
5. With more than 2000 credits: two Silos and a second Repair Yard.
6. Refineries up to five, then a third Heavy Factory.
7. Rocket Turrets up to ten above 2000 credits, and up to twenty above 3000.

When concrete is required, they queue slabs under each new building's footprint before the building itself. Their bases harden with turrets as they get richer, and your site check refuses sites inside enemy Rocket Turret coverage.

**Units.**
- Heavy Factory: harvesters up to two per refinery. Then, above 1500 credits, the best tank the house has: Sonic Tank if available, else a Devastator, Deviator, Siege Tank or Launcher mix, else Tank.
- Light Factory, Barracks and WOR produce only when the house has no Heavy Factory.
- High Tech Factory: carryalls up to one per two harvesters, then Ornithopters above 2500 credits.
- Starport: harvesters and carryalls first, then up to six cheaply priced tanks or light vehicles above 2000 credits.
- They deploy their MCVs.

**Palaces.** Harkonnen and Sardaukar fire the Death Hand at you. It aims at the building of yours closest to the average position of all your buildings. The Ordos palace sends a Saboteur that hunts the nearest building or vehicle. The Fremen palace calls Fremen troopers who hunt you.
