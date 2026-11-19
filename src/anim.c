#include <string.h>

#include "anim.h"

void raw_descriptor(const DataLevelData *level,
	const DataLevelMapView *map, int x, int y, uint8_t d[8])
{
	uint16_t cell = 0;
	size_t offset;

	memset(d, 0, 8);
	if (x < 0 || x >= LEVEL_MAX_COLUMNS || y < 0 || y >= LEVEL_MAX_ROWS) {
		d[6] = 0x0f;                   /* out of range, as in the game */
		return;
	}
	if (x < map->axis0_count && y < map->axis1_count) {
		data_level_map_get_cell(map, (uint16_t)x, (uint16_t)y, &cell);
	}
	offset = (size_t)(cell & 0x7fffU) * 8;
	if (offset + 8 <= level->auxiliary_size) {
		memcpy(d, level->auxiliary_bytes + offset, 8);
	}
}

void fetch_descriptor(const DataLevelData *level,
	const DataLevelMapView *map, const AnimTable *anim,
	int x, int y, uint8_t d[8])
{
	raw_descriptor(level, map, x, y, d);
	if (d[6] == 0xff) {                /* animation reference */
		unsigned slot = d[7];
		raw_descriptor(level, map, anim->slot_x[slot],
	        anim->slot_y[slot] + anim->slot_offset[slot], d);
		d[7] = 0;
	}
}

void build_anim_table(const DataLevelData *level,
	const DataLevelMapView *map, AnimTable *anim)
{
	uint8_t d[8];
	int x, y, n = 0;

	memset(anim, 0, sizeof(*anim));
	fetch_descriptor(level, map, anim, 0, 0, d);
	while (d[7] == 0xff && anim->columns < LEVEL_MAX_COLUMNS) {
		anim->columns++;
		fetch_descriptor(level, map, anim, anim->columns, 0, d);
	}
	for (x = 0; x < anim->columns; x++) {
		y = 0;
		fetch_descriptor(level, map, anim, x, 0, d);
		while (d[7] == 0xff && n < 256) {
			y++;
			anim->slot_x[n] = (uint8_t)x;
			anim->slot_y[n] = (uint8_t)y;
			do {
				do {
					anim->slot_frames[n]++;
					y++;
					fetch_descriptor(level, map, anim, x, y, d);
				} while (d[0] | d[1]);
			} while (d[2] | d[3]);
			n++;
		}
	}

    anim->slot_count = n;
}

void anim_tick(const DataLevelData *level, AnimTable *anim)
{
	DataLevelMapView map;
	uint8_t d[8];
	int s;

	if (!data_level_map_view(&level->header, level->map_bytes,
			level->map_size, &map)) {
		return;
	}
	for (s = 0; s < anim->slot_count; s++) {
		if (anim->slot_timer[s] != 0) {
			anim->slot_timer[s]--;
			continue;
		}
		anim->slot_offset[s]++;
		if (anim->slot_offset[s] >= anim->slot_frames[s]) {
			anim->slot_offset[s] = 0;
		}
		raw_descriptor(level, &map, anim->slot_x[s],
			anim->slot_y[s] + anim->slot_offset[s], d);
		anim->slot_timer[s] = d[7];
		if (d[6] == 0xff) {              /* control cell: skip it */
			anim->slot_offset[s]++;
			raw_descriptor(level, &map, anim->slot_x[s],
				anim->slot_y[s] + anim->slot_offset[s], d);
			anim->slot_timer[s] = d[7];
		}
	}
}
