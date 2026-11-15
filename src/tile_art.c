#include <string.h>

#include "tile_art.h"

int tile_art_decode(const uint8_t *encoded, size_t encoded_size,
	TileArt *tile)
{
	size_t row_count;
	size_t first_row;
	size_t pixel_bytes;

	if (encoded == NULL || tile == NULL || encoded_size < 2) {
		return 0;
	}
	first_row = encoded[0];
	row_count = encoded[1] & 0x1fU;
	if (row_count > (SIZE_MAX - 2) / TILE_ART_WIDTH) {
		return 0;
	}
	pixel_bytes = row_count * TILE_ART_WIDTH;
	if (pixel_bytes > encoded_size - 2) {
		return 0;
	}
	memset(tile, 0, sizeof(*tile));
	tile->y_offset = (uint8_t)first_row;
	tile->row_count = (uint8_t)row_count;
	memcpy(tile->pixels, encoded + 2, pixel_bytes);
	return 1;
}
