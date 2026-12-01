/* Original Dynasty Launcher rockets against static targets, for tests/units/launcher-accuracy-probe.inc.
 * Production Dynasty Unit_CreateBullet (notAccurate scatter), GameLoop_Unit flight, actual UNIT.EMC and
 * Map_MakeExplosion. unit.c is compiled with Map_MakeExplosion renamed to probe_Map_MakeExplosion, so
 * every explosion a missile causes is recorded here and then made by the real function.
 * Geometry matches the probe: the target at tile (32,32), the firing tile `range` tiles beyond the
 * target's edge in eight directions; a building is aimed at by Tools_Index_GetTile (its centre) and is
 * hit when the explosion's tile lies in its footprint, which is Map_MakeExplosion's own test
 * (Structure_Get_ByPackedTile); the Tank's loss is measured.
 * Output: target,range,direction,rocket,flight_ticks,aim_x,aim_y,impact_x,impact_y,damage (1/256 tiles). */
#define main original_route_main
#include "dynasty-route-harness.c"
#undef main
#include <math.h>

static int s_explosions;
static tile32 s_impact;

void probe_Map_MakeExplosion(uint16 type, tile32 position, uint16 hitpoints, uint16 unitOriginEncoded);
void probe_Map_MakeExplosion(uint16 type, tile32 position, uint16 hitpoints, uint16 unitOriginEncoded)
{
	s_explosions++;
	s_impact = position;
	Map_MakeExplosion(type, position, hitpoints, unitOriginEncoded);
}

static int axis(int dir, int extent, int step) {
	return dir > 0 ? 32 + extent - 1 + step : dir < 0 ? 32 - step : 32 + (extent - 1) / 2;
}

int main(int argc, char **argv)
{
	assert(argc == 3);
	load_emc(argv[1]);
	const int shots = atoi(argv[2]);
	memcpy(g_table_unitInfo, g_table_unitInfo_original, sizeof(g_table_unitInfo));
	memcpy(g_table_structureInfo, g_table_structureInfo_original, sizeof(g_table_structureInfo));
	enhancement_true_game_speed_adjustment = true;
	enhancement_true_unit_movement_speed = false;
	static const int dirs[8][2] = {{1,0},{1,1},{0,1},{-1,1},{-1,0},{-1,-1},{0,-1},{1,-1}};
	static const int kinds[4] = {-1, STRUCTURE_ROCKET_TURRET, STRUCTURE_WINDTRAP, STRUCTURE_HEAVY_VEHICLE};
	static const char *names[4] = {"tank", "rocket_turret_1x1", "windtrap_2x2", "heavy_factory_3x2"};
	static const int ranges[3] = {3, 6, 9};
	puts("target,range,direction,rocket,flight_ticks,aim_x,aim_y,impact_x,impact_y,damage");
	for (int k = 0; k < 4; k++) for (int r = 0; r < 3; r++) for (int d = 0; d < 8; d++) {
		reset();
		Tools_Random_Seed(0x9E3779B9u ^ (uint32)(k * 977 + r * 131 + d * 17 + 1));
		House *h = House_Allocate(HOUSE_HARKONNEN);
		h->unitCountMax = 100;
		int w = 1, hgt = 1;
		uint16 encoded;
		Unit *tank = NULL;
		Structure *s = NULL;
		if (kinds[k] < 0) {
			tank = Unit_Create(UNIT_INDEX_INVALID, UNIT_TANK, HOUSE_HARKONNEN, Tile_UnpackTile(32 + 32 * 64), 0);
			assert(tank);
			Unit_SetSpeed(tank, 0);
			tank->o.script.script = NULL;
			encoded = Tools_Index_Encode(tank->o.index, IT_UNIT);
		} else {
			s = Structure_Allocate(STRUCTURE_INDEX_INVALID, kinds[k]);
			assert(s);
			s->o.houseID = HOUSE_HARKONNEN;
			s->o.position.x = 32 << 8;
			s->o.position.y = 32 << 8;
			const XYSize size = g_table_structure_layoutSize[g_table_structureInfo[kinds[k]].layout];
			w = size.width;
			hgt = size.height;
			encoded = Tools_Index_Encode(s->o.index, IT_STRUCTURE);
		}
		const int step = (dirs[d][0] != 0 && dirs[d][1] != 0) ? (int)lround(ranges[r] / sqrt(2.0)) : ranges[r];
		const int sx = axis(dirs[d][0], w, step), sy = axis(dirs[d][1], hgt, step);
		const tile32 start = Tile_UnpackTile(sx + sy * 64);
		const tile32 aim = Tools_Index_GetTile(encoded);
		for (int shot = 0; shot < shots; shot++) {
			if (tank) tank->o.hitpoints = g_table_unitInfo[UNIT_TANK].o.hitpoints;
			const uint16 before = tank ? tank->o.hitpoints : 0;
			s_explosions = 0;
			Unit *b = Unit_CreateBullet(start, UNIT_MISSILE_ROCKET, HOUSE_ATREIDES, g_table_unitInfo[UNIT_LAUNCHER].damage, encoded);
			assert(b);
			int ticks = 0;
			for (; b->o.flags.s.used && ticks < 4000; ticks++) {
				GameLoop_Unit();
				g_timerGame++;
			}
			assert(ticks < 4000 && s_explosions == 1);
			int damage;
			if (tank) {
				damage = before - tank->o.hitpoints;
			} else {
				const int tx = s_impact.x >> 8, ty = s_impact.y >> 8;
				damage = (tx >= 32 && tx < 32 + w && ty >= 32 && ty < 32 + hgt) ? g_table_unitInfo[UNIT_LAUNCHER].damage : 0;
			}
			printf("%s,%d,%d,%d,%d,%u,%u,%u,%u,%d\n", names[k], ranges[r], d, shot, ticks, aim.x, aim.y,
			       s_impact.x, s_impact.y, damage);
			Explosion_Init();
			Animation_Init();
		}
	}
	return 0;
}
