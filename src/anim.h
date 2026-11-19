#ifndef ANIM_H
#define ANIM_H

#include <stdint.h>
#include "data_file.h"

#define LEVEL_MAX_COLUMNS 160
#define LEVEL_MAX_ROWS 112

typedef struct {
	uint8_t slot_x[256], slot_y[256], slot_frames[256];
	uint8_t slot_offset[256], slot_timer[256];   /* animation state */
	int slot_count;
	int columns;            /* leading animation columns */
} AnimTable;

void fetch_descriptor(const DataLevelData *level,
	const DataLevelMapView *map, const AnimTable *anim,
	int x, int y, uint8_t d[8]);

void build_anim_table(const DataLevelData *level,
	const DataLevelMapView *map, AnimTable *anim);

void anim_tick(const DataLevelData *level, AnimTable *anim);

#endif // ANIM_H