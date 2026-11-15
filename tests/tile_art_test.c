#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../src/tile_art.h"

static void test_row_span_decode(void)
{
	uint8_t encoded[2 + 11 * TILE_ART_WIDTH];
	TileArt tile;

	memset(encoded, 0, sizeof(encoded));
	encoded[0] = 43;
	encoded[1] = 0x2b;
	encoded[2] = 0x21;
	encoded[2 + 11 * TILE_ART_WIDTH - 1] = 0x7e;

	assert(tile_art_decode(encoded, sizeof(encoded), &tile));
	assert(tile.y_offset == 43);
	assert(tile.row_count == 11);
	assert(tile.pixels[0] == 0x21);
	assert(tile.pixels[11 * TILE_ART_WIDTH - 1] == 0x7e);
	assert(tile.pixels[11 * TILE_ART_WIDTH] == 0);
}

static void test_invalid_records(void)
{
	const uint8_t truncated[] = {43, 0x2b, 0x44};
	const uint8_t missing_pixels[] = {14, 1};
	TileArt tile;

	assert(!tile_art_decode(NULL, 0, &tile));
	assert(!tile_art_decode(truncated, sizeof(truncated), &tile));
	assert(!tile_art_decode(missing_pixels, sizeof(missing_pixels), &tile));
	assert(!tile_art_decode(missing_pixels, 1, &tile));
}

int main(void)
{
	test_row_span_decode();
	test_invalid_records();
	puts("Tile-art structure tests passed.");
	return 0;
}
