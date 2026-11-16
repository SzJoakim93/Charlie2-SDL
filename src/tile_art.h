#ifndef CHARLIE2_TILE_ART_H
#define CHARLIE2_TILE_ART_H

#include <stddef.h>
#include <stdint.h>

#define TILE_ART_MAX_ID 217U
#define TILE_ART_WIDTH 20U
#define TILE_ART_HEIGHT 14U
#define TILE_ART_MAX_ROWS 31U
#define TILE_ART_PIXEL_COUNT (TILE_ART_WIDTH * TILE_ART_MAX_ROWS)
#define TILE_ART_RAW_SIZE (TILE_ART_WIDTH * TILE_ART_HEIGHT)

typedef struct {
	uint8_t y_offset;
	uint8_t row_count;
	uint8_t has_raw;
	uint8_t pixels[TILE_ART_PIXEL_COUNT];
	uint8_t raw[TILE_ART_RAW_SIZE];
} TileArt;

int tile_art_decode(const uint8_t *encoded, size_t encoded_size,
	TileArt *tile);

#endif
