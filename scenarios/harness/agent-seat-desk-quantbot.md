The enemy houses are run by QuantBot, the same AI as your partner, with both of its roles: each enemy house builds its own base and economy and fights with its own army. The Initial conditions page gives each house's difficulty. At every difficulty QuantBot thinks every 50 cycles and gets no build-speed, harvest or credit bonus.

**How they attack.** Each enemy house runs its own attack check, like the one in section 2, at its own difficulty. There is no opening truce: a house attacks as soon as its army passes its gates.
- Each difficulty plans an army up to its military budget, which grows with the map. On a 64x64 map: Easy 8,000, Medium 12,000 (up to 18,000 while it holds more than 10,000 credits), Hard 20,000, Brutal 40,000. On a 128x128 map: 15,000, 25,000, 50,000 and 80,000.
- Easy sends detachments: the units it has out on the attack are kept to at most a quarter of its ground army's value, and each dispatch tops that share up.
- Medium, Hard and Brutal send their whole free ground army as one wave. Medium needs at least six free ground units worth 3,000 together, and may hold a ready wave up to 60 s to gather more.
- The Repair Yard gate holds them too: above tech level 4, a house that owns no Repair Yard sends no ground wave. Medium is held only if it started with a Repair Yard; the generated medium starting base has one.
- They never pull a losing wave home: posture withdrawals are switched off for every QuantBot. Launchers and light vehicles still dodge threats one by one, and Medium sends damaged vehicles below 60% health to its Repair Yard.
- Easy and Medium never attack with Ornithopters.

**How they defend.** A hit on one of their buildings starts its repair and draws fighters onto the attacker: Easy answers with a response sized to the threat, Medium with its whole army. Their harvesters leave unsafe fields and routes for safe ones and call for help.

**What they build.** Their own build code, at their difficulty and within their military budget; the last list of section 4 ("How native QuantBot builds") describes it. They lay slabs where concrete is required, build Rocket Turrets for base coverage (about one per core area at Easy, two at Medium and Hard, three at Brutal), repair damaged buildings when they can afford it and rebuild lost starting buildings.
