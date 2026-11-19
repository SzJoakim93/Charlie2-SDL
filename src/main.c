#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <SDL/SDL.h>
#include "data_file.h"
#include "tile_art.h"
#include "anim.h"

#define PE_PALETTE_VA 0x004fd9b4U
#define TILE_POINTER_TABLE_VA 0x005188fcU
#define PROFILE_TABLE_VA 0x005022e8U
#define ARCHIVE_INDEX_VA 0x005175fcU
#define PROFILE_STRIDE 0x38U
#define PROFILE_COUNT 18
#define PROFILE_MAP_OFFSET 0x1d
#define MAX_SPRITES 255
#define FRAME_WIDTH 324
#define FRAME_HEIGHT 168
#define SCALE 2
#define BACKGROUND_INDEX 8
#define LEVEL_CELL_WIDTH TILE_ART_WIDTH
#define LEVEL_CELL_HEIGHT TILE_ART_HEIGHT

#ifdef _WIN32
#define DEFAULT_DATA_PATH "bin\\Data\\data.dat"
#else
#define DEFAULT_DATA_PATH "bin/Data/data.dat"
#endif

#define ANIM_TICK_MS 30          /* placeholder, tune against the real game */

typedef struct {
	Uint8 x;
	Uint8 y;
	Uint8 width;
	Uint8 height;
	uint32_t pixel_address;
} SpriteRecord;

typedef struct {
	FILE *file;
	long file_size;
	uint32_t image_base;
	uint16_t section_count;
	long section_table;
} PeImage;

static int lock_surface(SDL_Surface *surface);
static void unlock_surface(SDL_Surface *surface);
static int render_scaled(SDL_Surface *canvas, SDL_Surface *screen);
static int verify_scaled_frame(SDL_Surface *canvas, SDL_Surface *screen);
static void set_executable_palette(const uint8_t palette_bytes[256 * 3],
	SDL_Color colors[256]);
static int load_level_tile_art(PeImage *image, TileArt tiles[TILE_ART_MAX_ID + 1],
	SDL_Color colors[256]);

static AnimTable g_anim;

static uint16_t read_u16(const uint8_t *bytes)
{
	return (uint16_t)(bytes[0] | ((uint16_t)bytes[1] << 8));
}

static uint32_t read_u32(const uint8_t *bytes)
{
	return (uint32_t)bytes[0] |
		((uint32_t)bytes[1] << 8) |
		((uint32_t)bytes[2] << 16) |
		((uint32_t)bytes[3] << 24);
}

static int read_at(FILE *file, long file_size, uint64_t offset,
	void *buffer, size_t size)
{
	if (offset > (uint64_t)file_size ||
		size > (uint64_t)file_size - offset ||
		offset > 0x7fffffffU ||
		fseek(file, (long)offset, SEEK_SET) != 0) {
		return 0;
	}
	return fread(buffer, 1, size, file) == size;
}

static int open_pe_image(PeImage *image, const char *path)
{
	uint8_t dos_header[64];
	uint8_t pe_header[24];
	uint8_t optional_header[64];
	uint32_t pe_offset;
	uint16_t optional_size;

	memset(image, 0, sizeof(*image));
	image->file = fopen(path, "rb");
	if (image->file == NULL) {
		fprintf(stderr, "Cannot open executable: %s\n", path);
		return 0;
	}
	if (fseek(image->file, 0, SEEK_END) != 0 ||
		(image->file_size = ftell(image->file)) < 0 ||
		!read_at(image->file, image->file_size, 0, dos_header,
			sizeof(dos_header)) ||
		dos_header[0] != 'M' || dos_header[1] != 'Z') {
		fprintf(stderr, "Not a valid PE executable: %s\n", path);
		return 0;
	}

	pe_offset = read_u32(dos_header + 0x3c);
	if (!read_at(image->file, image->file_size, pe_offset, pe_header,
			sizeof(pe_header)) ||
		memcmp(pe_header, "PE\0\0", 4) != 0) {
		fprintf(stderr, "Invalid PE header in: %s\n", path);
		return 0;
	}

	image->section_count = read_u16(pe_header + 6);
	optional_size = read_u16(pe_header + 20);
	if (optional_size < 32 ||
		!read_at(image->file, image->file_size, (uint64_t)pe_offset + 24,
			optional_header, sizeof(optional_header)) ||
		read_u16(optional_header) != 0x10b) {
		fprintf(stderr, "Expected a 32-bit PE executable: %s\n", path);
		return 0;
	}

	image->image_base = read_u32(optional_header + 28);
	image->section_table = (long)((uint64_t)pe_offset + 24 + optional_size);
	if (image->section_table < 0 ||
		(uint64_t)image->section_table +
			(uint64_t)image->section_count * 40 > (uint64_t)image->file_size) {
		fprintf(stderr, "Invalid PE section table in: %s\n", path);
		return 0;
	}
	return 1;
}

static void close_pe_image(PeImage *image)
{
	if (image->file != NULL) {
		fclose(image->file);
		image->file = NULL;
	}
}

static int read_pe_va(PeImage *image, uint32_t address,
	void *buffer, size_t size)
{
	uint8_t section[40];
	uint32_t rva;
	uint16_t index;

	if (address < image->image_base) {
		return 0;
	}
	rva = address - image->image_base;
	for (index = 0; index < image->section_count; index++) {
		uint64_t section_offset = (uint64_t)image->section_table +
			(uint64_t)index * sizeof(section);
		uint32_t virtual_address;
		uint32_t raw_size;
		uint32_t raw_offset;
		uint32_t delta;

		if (!read_at(image->file, image->file_size, section_offset,
				section, sizeof(section))) {
			return 0;
		}
		virtual_address = read_u32(section + 12);
		raw_size = read_u32(section + 16);
		raw_offset = read_u32(section + 20);
		if (rva < virtual_address) {
			continue;
		}
		delta = rva - virtual_address;
		if (delta <= raw_size && size <= (size_t)(raw_size - delta)) {
			return read_at(image->file, image->file_size,
				(uint64_t)raw_offset + delta, buffer, size);
		}
	}
	return 0;
}

static int load_profile_sprites(PeImage *image, int profile,
	SpriteRecord *sprites, size_t *sprite_count)
{
	uint8_t profile_data[PROFILE_MAP_OFFSET + 4];
	uint8_t count;
	uint8_t *layout;
	uint32_t profile_address = PROFILE_TABLE_VA +
		(uint32_t)profile * PROFILE_STRIDE;
	uint32_t layout_address;
	size_t layout_size;
	size_t index;
	int success = 0;

	if (!read_pe_va(image, profile_address, profile_data,
			sizeof(profile_data))) {
		fprintf(stderr, "Could not read profile %d from the executable.\n",
			profile);
		return 0;
	}
	layout_address = read_u32(profile_data + PROFILE_MAP_OFFSET);
	if (layout_address == 0) {
		*sprite_count = 0;
		return 1;
	}
	if (!read_pe_va(image, layout_address, &count, sizeof(count))) {
		fprintf(stderr, "Could not read profile %d sprite count.\n", profile);
		return 0;
	}
	layout_size = 1 + (size_t)count * 8;
	layout = (uint8_t *)malloc(layout_size);
	if (layout == NULL) {
		fprintf(stderr, "Could not allocate the profile sprite list.\n");
		return 0;
	}
	if (!read_pe_va(image, layout_address, layout, layout_size)) {
		fprintf(stderr, "Could not read profile %d sprite records.\n", profile);
		goto cleanup;
	}
	for (index = 0; index < count; index++) {
		const uint8_t *entry = layout + 1 + index * 8;
		SpriteRecord *sprite = &sprites[index];

		sprite->x = entry[0];
		sprite->y = entry[1];
		sprite->width = entry[2];
		sprite->height = entry[3];
		sprite->pixel_address = read_u32(entry + 4);
		if (sprite->width == 0 || sprite->height == 0 ||
			(uint32_t)sprite->x + sprite->width > FRAME_WIDTH ||
			(uint32_t)sprite->y + sprite->height > FRAME_HEIGHT) {
			fprintf(stderr, "Invalid sprite dimensions in profile %d.\n",
				profile);
			goto cleanup;
		}
	}
	*sprite_count = count;
	success = 1;

cleanup:
	free(layout);
	return success;
}

static int load_archive_index(PeImage *image,
	DataRecordIndexEntry entries[DATA_RECORD_COUNT])
{
	uint8_t bytes[DATA_RECORD_COUNT * DATA_INDEX_ENTRY_SIZE];
	size_t index;

	if (!read_pe_va(image, ARCHIVE_INDEX_VA, bytes, sizeof(bytes))) {
		fprintf(stderr, "Could not read the data.dat index from the executable.\n");
		return 0;
	}
	for (index = 0; index < DATA_RECORD_COUNT; index++) {
		if (!data_record_index_entry_parse(bytes +
				index * DATA_INDEX_ENTRY_SIZE, DATA_INDEX_ENTRY_SIZE,
				&entries[index])) {
			fprintf(stderr, "Invalid data.dat index entry %u.\n",
				(unsigned int)index);
			return 0;
		}
	}
	return 1;
}

static void set_executable_palette(const uint8_t palette_bytes[256 * 3],
	SDL_Color colors[256])
{
	unsigned int index;

	for (index = 0; index < 256; index++) {
		colors[index].r = (Uint8)(palette_bytes[index * 3] << 2);
		colors[index].g = (Uint8)(palette_bytes[index * 3 + 1] << 2);
		colors[index].b = (Uint8)(palette_bytes[index * 3 + 2] << 2);
		colors[index].unused = 255;
	}
}

static int load_level_tile_art(PeImage *image,
	TileArt tiles[TILE_ART_MAX_ID + 1], SDL_Color colors[256])
{
	uint8_t palette_bytes[256 * 3];
	uint8_t pointer_bytes[4];
	uint8_t encoded[2 + TILE_ART_MAX_ROWS * TILE_ART_WIDTH];
	unsigned int tile_id;

	if (!read_pe_va(image, PE_PALETTE_VA, palette_bytes,
			sizeof(palette_bytes))) {
		fprintf(stderr, "Could not read the palette from the executable.\n");
		return 0;
	}
	set_executable_palette(palette_bytes, colors);
	memset(tiles, 0, sizeof(TileArt) * (TILE_ART_MAX_ID + 1));

	for (tile_id = 1; tile_id <= TILE_ART_MAX_ID; tile_id++) {
		uint32_t tile_address;
		size_t encoded_size;

		if (!read_pe_va(image, TILE_POINTER_TABLE_VA + (tile_id - 1) * 4,
				pointer_bytes, sizeof(pointer_bytes))) {
			fprintf(stderr, "Could not read the tile pointer table.\n");
			return 0;
		}
		tile_address = read_u32(pointer_bytes);
		if (tile_address == 0 ||
			!read_pe_va(image, tile_address, encoded, 2)) {
			fprintf(stderr, "Could not read tile %u from the executable.\n",
				tile_id);
			return 0;
		}
		encoded_size = 2 + (size_t)(encoded[1] & 0x1fU) *
			TILE_ART_WIDTH;
		if (encoded_size > sizeof(encoded) ||
			!read_pe_va(image, tile_address, encoded, encoded_size) ||
			!tile_art_decode(encoded, encoded_size, &tiles[tile_id])) {
			fprintf(stderr, "Invalid tile-art record for tile %u.\n",
				tile_id);
			return 0;
		}

		tiles[tile_id].has_raw = (uint8_t)read_pe_va(image, tile_address,
			tiles[tile_id].raw, TILE_ART_RAW_SIZE);
	}
	return 1;
}

static unsigned cell_object_type(const DataLevelData *level,
	const DataLevelMapView *map, int x, int y)
{
	uint16_t cell = 0;
	size_t off;
	const uint8_t *d;

	if (x < 0 || y < 0 || x >= map->axis0_count || y >= map->axis1_count ||
		!data_level_map_get_cell(map, (uint16_t)x, (uint16_t)y, &cell) ||
		(cell & 0x8000U)) {
		return 0;
	}
	off = (size_t)cell * 8;
	if (off + 8 > level->auxiliary_size) return 0;
	d = level->auxiliary_bytes + off;
	return d[6] == 0xff ? 0 : d[7];
}

static void anim_reset_for_level(const DataLevelData *level)
{
	DataLevelMapView m;
	if (data_level_map_view(&level->header, level->map_bytes,
			level->map_size, &m)) {
		build_anim_table(level, &m, &g_anim);
	}
}

static void draw_tile_layer(Uint8 *pixels, int pitch, int w, int h,
	const TileArt tiles[TILE_ART_MAX_ID + 1], unsigned int word,
	uint8_t color_offset, int px, int py)
{
	unsigned int id = word & 0x0fffU;
	int flip_h = (word & 0x8000U) != 0;
	int flip_v = (word & 0x4000U) != 0;
	int opaque = (word & 0x1000U) != 0;
	const TileArt *t;
	const uint8_t *src;
	int rows, top, row, col;

	if (id == 0 || id > TILE_ART_MAX_ID) {
		return;
	}
	t = &tiles[id];
	if (opaque) {
		if (!t->has_raw) return;
		src = t->raw; rows = TILE_ART_HEIGHT; top = 0;
	} else {
		src = t->pixels; rows = t->row_count;
		top = flip_v ? (int)TILE_ART_HEIGHT - t->y_offset - rows
			: t->y_offset;
	}
	for (row = 0; row < rows; row++) {
		int sr = flip_v ? rows - 1 - row : row;
		int dy = py + top + row;
		if (dy < 0 || dy >= h) continue;
		for (col = 0; col < (int)TILE_ART_WIDTH; col++) {
			uint8_t c = src[sr * TILE_ART_WIDTH +
				(flip_h ? (int)TILE_ART_WIDTH - 1 - col : col)];
			int dx = px + col;
			if (dx < 0 || dx >= w || (c == 0 && !opaque)) continue;
			pixels[dy * pitch + dx] = (uint8_t)(c + color_offset);
		}
	}
}

static int clamp_level_camera(const DataLevelHeader *header,
	int *camera_x, int *camera_y)
{
	int world_width;
	int world_height;
	int maximum_x;
	int maximum_y;

	if (header == NULL || camera_x == NULL || camera_y == NULL ||
		header->axis0_count == 0 || header->axis1_count == 0) {
		return 0;
	}
	world_width = (int)header->axis0_count * LEVEL_CELL_WIDTH;
	world_height = (int)header->axis1_count * LEVEL_CELL_HEIGHT;
	maximum_x = world_width - FRAME_WIDTH;
	maximum_y = world_height - FRAME_HEIGHT;
	if (maximum_x < 0) {
		maximum_x = 0;
	}
	if (maximum_y < 0) {
		maximum_y = 0;
	}
	if (*camera_x < 0) {
		*camera_x = 0;
	} else if (*camera_x > maximum_x) {
		*camera_x = maximum_x;
	}
	if (*camera_y < 0) {
		*camera_y = 0;
	} else if (*camera_y > maximum_y) {
		*camera_y = maximum_y;
	}
	return 1;
}

static int draw_level_map(const DataLevelData *level, int camera_x,
	int camera_y, const TileArt tiles[TILE_ART_MAX_ID + 1],
	SDL_Surface *canvas)
{
	DataLevelMapView map;

	int first_x, first_y, last_x, last_y, x, y;
	Uint8 *pixels;

	if (!data_level_map_view(&level->header, level->map_bytes,
			level->map_size, &map)) {
		fprintf(stderr, "Level map buffer does not match its header.\n");
		return 0;
	}

	if (SDL_FillRect(canvas, NULL, 0) < 0) {
		fprintf(stderr, "SDL_FillRect failed: %s\n", SDL_GetError());
		return 0;
	}
	if (!lock_surface(canvas)) {
		return 0;
	}
	pixels = (Uint8 *)canvas->pixels;
	first_x = camera_x / LEVEL_CELL_WIDTH;
	first_y = camera_y / LEVEL_CELL_HEIGHT;
	last_x = (camera_x + canvas->w + LEVEL_CELL_WIDTH - 1) / LEVEL_CELL_WIDTH;
	last_y = (camera_y + canvas->h + LEVEL_CELL_HEIGHT - 1) / LEVEL_CELL_HEIGHT;
	if (last_x > map.axis0_count) last_x = map.axis0_count;
	if (last_y > map.axis1_count) last_y = map.axis1_count;
	for (y = first_y; y < last_y; y++) {
		for (x = first_x; x < last_x; x++) {
			uint8_t d[8];                      /* private copy, not a pointer into aux */
			unsigned a, b;
			int px = x * LEVEL_CELL_WIDTH - camera_x;
			int py = y * LEVEL_CELL_HEIGHT - camera_y;

			if (x < g_anim.columns) continue;    /* animation storage columns */
			fetch_descriptor(level, &map, &g_anim, x, y, d);
			a = d[0] | (d[1] << 8);
			b = d[2] | (d[3] << 8);
			if (!(a & 0x2000) && !(b & 0x1000))
				draw_tile_layer(pixels, canvas->pitch, canvas->w, canvas->h,
					tiles, a, d[4], px, py);
			if (!((a & 0x2000) && (a & 0x1000)))
				draw_tile_layer(pixels, canvas->pitch, canvas->w, canvas->h,
					tiles, b, d[5], px, py);
			if (a & 0x2000)
				draw_tile_layer(pixels, canvas->pitch, canvas->w, canvas->h,
					tiles, a, d[4], px, py);
			unsigned type = cell_object_type(level, &map, x, y);
			unsigned above = cell_object_type(level, &map, x, y - 1);
			unsigned variant = above <= 0x0f ? above : 0;
			if (type >= 0x10 && type != 0xfd && type != 0xfe && type != 0xff) {
				/* draw a marker box at (px, py) coloured by type, log (x, y, type, variant) */				
			}
		}
	}
	unlock_surface(canvas);
	return 1;
}

static int verify_level_draw(const DataLevelData *level,
	const TileArt tiles[TILE_ART_MAX_ID + 1], SDL_Surface *canvas)
{
	DataLevelMapView map;
	uint16_t x;
	uint16_t y;
	int camera_x;
	int camera_y;

	if (!data_level_map_view(&level->header, level->map_bytes,
			level->map_size, &map) ||
		map.axis0_count == 0 || map.axis1_count == 0) {
		return 0;
	}
	for (y = 0; y < map.axis1_count; y++) {
		for (x = 0; x < map.axis0_count; x++) {
			uint16_t cell;
			unsigned int tile_id;
			const TileArt *tile;
			uint8_t flags;
			int output_row;
			int destination_top;

			if (!data_level_map_get_cell(&map, x, y, &cell)) {
				return 0;
			}
			tile_id = cell & 0x0fffU;
			if (tile_id == 0 || tile_id > TILE_ART_MAX_ID) {
				continue;
			}
			tile = &tiles[tile_id];
			if (tile->row_count == 0) {
				continue;
			}
			flags = (uint8_t)(cell >> 12);
			camera_x = (int)x * LEVEL_CELL_WIDTH;
			camera_y = (int)y * LEVEL_CELL_HEIGHT;
			if (!clamp_level_camera(&level->header, &camera_x,
					&camera_y) ||
				!draw_level_map(level, camera_x, camera_y, tiles,
					canvas) ||
				!lock_surface(canvas)) {
				return 0;
			}
			destination_top = (flags & 0x4) != 0 ?
				LEVEL_CELL_HEIGHT - tile->y_offset - tile->row_count :
				tile->y_offset;
			for (output_row = 0; output_row < tile->row_count;
					output_row++) {
				int source_x;
				int output_y = (int)y * LEVEL_CELL_HEIGHT +
					destination_top + output_row - camera_y;
				int tile_y = (flags & 0x4) != 0 ?
					tile->row_count - 1 - output_row : output_row;

				if (output_y < 0 || output_y >= canvas->h) {
					continue;
				}
				for (source_x = 0; source_x < LEVEL_CELL_WIDTH;
						source_x++) {
					int output_x = (int)x * LEVEL_CELL_WIDTH +
						source_x - camera_x;
					int tile_x = (flags & 0x8) != 0 ?
						LEVEL_CELL_WIDTH - 1 - source_x : source_x;
					Uint8 expected = tile->pixels[
						tile_y * LEVEL_CELL_WIDTH + tile_x];
					Uint8 actual;

					if (output_x < 0 || output_x >= canvas->w ||
						(expected == 0 && (flags & 0x1) == 0)) {
						continue;
					}
					actual = *((Uint8 *)canvas->pixels +
						output_y * canvas->pitch + output_x);
					unlock_surface(canvas);
					return actual == expected;
				}
			}
			unlock_surface(canvas);
		}
	}
	return 0;
}

static void set_level_caption(int level_index, const DataLevelData *level,
	int camera_x, int camera_y)
{
	char title[160];

	sprintf(title,
		"Charlie II level %d/%u (%ux%u) camera %d,%d | Arrows/WASD pan, "
		"PgUp/PgDn level, Home reset, Esc quit",
		level_index + 1, (unsigned int)DATA_LEVEL_BUNDLE_COUNT,
		(unsigned int)level->header.axis0_count,
		(unsigned int)level->header.axis1_count, camera_x, camera_y);
	SDL_WM_SetCaption(title, NULL);
}

static int run_level_viewer(DataArchive *archive, int initial_level,
	int self_test, const TileArt tiles[TILE_ART_MAX_ID + 1],
	SDL_Color colors[256])
{
	SDL_Surface *screen = NULL;
	SDL_Surface *canvas = NULL;
	DataLevelData level;
	int level_index = initial_level;
	int camera_x = 0;
	int camera_y = 0;
	int result = 1;
	int running = 1;
	SDL_Event event;
	Uint32 next_anim_tick = SDL_GetTicks();

	memset(&level, 0, sizeof(level));
	if (SDL_Init(SDL_INIT_VIDEO) < 0) {
		fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
		return 1;
	}
	screen = SDL_SetVideoMode(FRAME_WIDTH * SCALE, FRAME_HEIGHT * SCALE,
		32, SDL_SWSURFACE);
	if (screen == NULL) {
		fprintf(stderr, "SDL_SetVideoMode failed: %s\n", SDL_GetError());
		goto cleanup;
	}
	canvas = SDL_CreateRGBSurface(SDL_SWSURFACE, FRAME_WIDTH, FRAME_HEIGHT,
		8, 0, 0, 0, 0);
	if (canvas == NULL) {
		fprintf(stderr, "SDL_CreateRGBSurface failed: %s\n", SDL_GetError());
		goto cleanup;
	}
	if (!SDL_SetColors(canvas, colors, 0, 256)) {
		fprintf(stderr, "SDL_SetColors failed: %s\n", SDL_GetError());
		goto cleanup;
	}
	if (self_test) {
		unsigned int test_level;
		for (test_level = 0; test_level < DATA_LEVEL_BUNDLE_COUNT;
				test_level++) {
			DataLevelData test_data;
			int test_camera_x;
			int test_camera_y;

			memset(&test_data, 0, sizeof(test_data));
			if (!data_level_load(archive, test_level, &test_data)) {
				fprintf(stderr, "Could not decode level %u.\n",
					test_level + 1);
				goto cleanup;
			}
			anim_reset_for_level(&test_data);
			test_camera_x = 0x7fffffff;
			test_camera_y = 0x7fffffff;
			if (!clamp_level_camera(&test_data.header, &test_camera_x,
					&test_camera_y) ||
				!draw_level_map(&test_data, test_camera_x, test_camera_y,
					tiles, canvas) ||
				!render_scaled(canvas, screen) ||
				!verify_scaled_frame(canvas, screen) ||
				!verify_level_draw(&test_data, tiles, canvas)) {
				fprintf(stderr, "Level %u render verification failed.\n",
					test_level + 1);
				data_level_free(&test_data);
				goto cleanup;
			}
			data_level_free(&test_data);
		}
		printf("All %u levels loaded and rendered.\n",
			(unsigned int)DATA_LEVEL_BUNDLE_COUNT);
		result = 0;
		goto cleanup;
	}
	if (!data_level_load(archive, (unsigned int)level_index, &level)) {
		fprintf(stderr, "Could not load level %d from data.dat.\n",
			level_index + 1);
		goto cleanup;
	}
	anim_reset_for_level(&level);
	next_anim_tick = SDL_GetTicks();
	set_level_caption(level_index, &level, camera_x, camera_y);
	if (!draw_level_map(&level, camera_x, camera_y, tiles, canvas) ||
		!render_scaled(canvas, screen)) {
		goto cleanup;
	}
	result = 0;
	SDL_Flip(screen);
	SDL_EnableKeyRepeat(SDL_DEFAULT_REPEAT_DELAY, SDL_DEFAULT_REPEAT_INTERVAL);
	while (running) {
		int select_level = -1;
		int speed;
		const Uint8 *keys;

		while (SDL_PollEvent(&event)) {
			if (event.type == SDL_QUIT ||
				(event.type == SDL_KEYDOWN &&
					event.key.keysym.sym == SDLK_ESCAPE)) {
				running = 0;
			} else if (event.type == SDL_KEYDOWN &&
				event.key.keysym.sym == SDLK_HOME) {
				camera_x = 0;
				camera_y = 0;
			} else if (event.type == SDL_KEYDOWN &&
				event.key.keysym.sym == SDLK_PAGEUP) {
				select_level = (level_index + 1) %
					DATA_LEVEL_BUNDLE_COUNT;
			} else if (event.type == SDL_KEYDOWN &&
				event.key.keysym.sym == SDLK_PAGEDOWN) {
				select_level = (level_index +
					DATA_LEVEL_BUNDLE_COUNT - 1) %
					DATA_LEVEL_BUNDLE_COUNT;
			}
		}
		if (!running) {
			break;
		}
		if (select_level >= 0) {
			DataLevelData next_level;
			memset(&next_level, 0, sizeof(next_level));
			if (!data_level_load(archive, (unsigned int)select_level,
					&next_level)) {
				fprintf(stderr, "Could not load level %d from data.dat.\n",
					select_level + 1);
				result = 1;
				break;
			}
			data_level_free(&level);
			level = next_level;
			level_index = select_level;
			camera_x = 0;
			camera_y = 0;
			anim_reset_for_level(&level);
		}
		SDL_PumpEvents();
		keys = SDL_GetKeyState(NULL);
		speed = (keys[SDLK_LSHIFT] || keys[SDLK_RSHIFT]) ? 12 : 4;
		if (keys[SDLK_LEFT] || keys[SDLK_a]) {
			camera_x -= speed;
		}
		if (keys[SDLK_RIGHT] || keys[SDLK_d]) {
			camera_x += speed;
		}
		if (keys[SDLK_UP] || keys[SDLK_w]) {
			camera_y -= speed;
		}
		if (keys[SDLK_DOWN] || keys[SDLK_s]) {
			camera_y += speed;
		}

		{
			Uint32 now = SDL_GetTicks();
			if ((Sint32)(now - next_anim_tick) > 1000) {
				next_anim_tick = now;            /* don't catch up after a stall */
			}
			while ((Sint32)(now - next_anim_tick) >= 0) {
				anim_tick(&level, &g_anim);
				next_anim_tick += ANIM_TICK_MS;
			}
		}

		if (!clamp_level_camera(&level.header, &camera_x, &camera_y) ||
			!draw_level_map(&level, camera_x, camera_y, tiles, canvas) ||
			!render_scaled(canvas, screen)) {
			result = 1;
			break;
		}
		set_level_caption(level_index, &level, camera_x, camera_y);
		SDL_Flip(screen);
		SDL_Delay(16);
	}

cleanup:
	data_level_free(&level);
	if (canvas != NULL) {
		SDL_FreeSurface(canvas);
	}
	SDL_Quit();
	return result;
}

static int lock_surface(SDL_Surface *surface)
{
	if (SDL_MUSTLOCK(surface) && SDL_LockSurface(surface) < 0) {
		fprintf(stderr, "SDL_LockSurface failed: %s\n", SDL_GetError());
		return 0;
	}
	return 1;
}

static void unlock_surface(SDL_Surface *surface)
{
	if (SDL_MUSTLOCK(surface)) {
		SDL_UnlockSurface(surface);
	}
}

static int render_scaled(SDL_Surface *canvas, SDL_Surface *screen)
{
	Uint32 mapped_colors[256];
	int x;
	int y;
	int row;
	int column;
	int index;
	Uint8 *canvas_pixels;
	Uint8 *screen_pixels;

	if (screen->format->BytesPerPixel != 4 ||
		screen->w < canvas->w * SCALE ||
		screen->h < canvas->h * SCALE) {
		fprintf(stderr, "Display surface cannot fit the scaled test frame.\n");
		return 0;
	}
	if (!lock_surface(canvas)) {
		return 0;
	}
	if (!lock_surface(screen)) {
		unlock_surface(canvas);
		return 0;
	}

	for (index = 0; index < 256; index++) {
		SDL_Color color = canvas->format->palette->colors[index];
		mapped_colors[index] = SDL_MapRGB(screen->format,
			color.r, color.g, color.b);
	}
	canvas_pixels = (Uint8 *)canvas->pixels;
	screen_pixels = (Uint8 *)screen->pixels;
	for (y = 0; y < canvas->h; y++) {
		Uint8 *canvas_row = canvas_pixels + y * canvas->pitch;
		for (x = 0; x < canvas->w; x++) {
			Uint32 pixel = mapped_colors[canvas_row[x]];
			for (row = 0; row < SCALE; row++) {
				Uint32 *screen_row = (Uint32 *)(screen_pixels +
					(y * SCALE + row) * screen->pitch);
				for (column = 0; column < SCALE; column++) {
					screen_row[x * SCALE + column] = pixel;
				}
			}
		}
	}

	unlock_surface(screen);
	unlock_surface(canvas);
	return 1;
}

static int blit_profile_sprites(PeImage *image, const SpriteRecord *sprites,
	size_t sprite_count, SDL_Color *colors, SDL_Surface *canvas,
	int verify)
{
	size_t index;

	for (index = 0; index < sprite_count; index++) {
		const SpriteRecord *record = &sprites[index];
		size_t pixel_count = (size_t)record->width * record->height;
		uint8_t *pixels = (uint8_t *)malloc(pixel_count);
		SDL_Surface *sprite;
		SDL_Rect destination;
		int x;
		int y;
		int opaque_index = -1;
		int transparent_index = -1;
		Uint8 *canvas_pixels;
		Uint8 transparent_before = 0;

		if (pixels == NULL) {
			fprintf(stderr, "Could not allocate sprite pixel data.\n");
			return 0;
		}
		if (!read_pe_va(image, record->pixel_address, pixels, pixel_count)) {
			fprintf(stderr, "Could not read sprite pixels at %08x.\n",
				(unsigned int)record->pixel_address);
			free(pixels);
			return 0;
		}
		sprite = SDL_CreateRGBSurface(SDL_SWSURFACE, record->width,
			record->height, 8, 0, 0, 0, 0);
		if (sprite == NULL) {
			fprintf(stderr, "SDL_CreateRGBSurface failed: %s\n",
				SDL_GetError());
			free(pixels);
			return 0;
		}
		if (!SDL_SetColors(sprite, colors, 0, 256) ||
			SDL_SetColorKey(sprite, SDL_SRCCOLORKEY, 0) < 0) {
			fprintf(stderr, "Could not set sprite palette/key: %s\n",
				SDL_GetError());
			SDL_FreeSurface(sprite);
			free(pixels);
			return 0;
		}
		if (!lock_surface(sprite)) {
			SDL_FreeSurface(sprite);
			free(pixels);
			return 0;
		}
		for (y = 0; y < record->height; y++) {
			memcpy((Uint8 *)sprite->pixels + y * sprite->pitch,
				pixels + y * record->width, record->width);
		}
		unlock_surface(sprite);

		if (verify) {
			for (y = 0; y < record->height; y++) {
				for (x = 0; x < record->width; x++) {
					int pixel_index = y * record->width + x;
					if (pixels[pixel_index] != 0 && opaque_index < 0) {
						opaque_index = pixel_index;
					}
					if (pixels[pixel_index] == 0 && transparent_index < 0) {
						transparent_index = pixel_index;
					}
				}
			}
			if (opaque_index < 0) {
				fprintf(stderr, "Sprite at %08x is fully transparent.\n",
					(unsigned int)record->pixel_address);
				SDL_FreeSurface(sprite);
				free(pixels);
				return 0;
			}
			canvas_pixels = (Uint8 *)canvas->pixels;
			if (transparent_index >= 0) {
				x = transparent_index % record->width;
				y = transparent_index / record->width;
				transparent_before = canvas_pixels[
					(record->y + y) * canvas->pitch + record->x + x];
			}
		}
		destination.x = record->x;
		destination.y = record->y;
		destination.w = record->width;
		destination.h = record->height;
		if (SDL_BlitSurface(sprite, NULL, canvas, &destination) < 0) {
			fprintf(stderr, "SDL_BlitSurface failed: %s\n", SDL_GetError());
			SDL_FreeSurface(sprite);
			free(pixels);
			return 0;
		}
		if (verify) {
			int opaque_x = opaque_index % record->width;
			int opaque_y = opaque_index / record->width;
			Uint8 *canvas_pixels_after = (Uint8 *)canvas->pixels;
			if (canvas_pixels_after[(record->y + opaque_y) * canvas->pitch +
					record->x + opaque_x] != pixels[opaque_index]) {
				fprintf(stderr, "SDL sprite blit verification failed.\n");
				SDL_FreeSurface(sprite);
				free(pixels);
				return 0;
			}
			if (transparent_index >= 0) {
				x = transparent_index % record->width;
				y = transparent_index / record->width;
				if (canvas_pixels_after[(record->y + y) * canvas->pitch +
						record->x + x] != transparent_before) {
					fprintf(stderr,
						"Transparent sprite pixels were not preserved.\n");
					SDL_FreeSurface(sprite);
					free(pixels);
					return 0;
				}
			}
		}
		SDL_FreeSurface(sprite);
		free(pixels);
	}
	return 1;
}

static int verify_scaled_frame(SDL_Surface *canvas, SDL_Surface *screen)
{
	int x;
	int y;
	Uint8 *screen_pixels;
	int index;
	int success = 0;
	Uint32 mapped_colors[256];

	if (!lock_surface(canvas)) {
		return 0;
	}
	if (!lock_surface(screen)) {
		unlock_surface(canvas);
		return 0;
	}
	for (index = 0; index < 256; index++) {
		SDL_Color color = canvas->format->palette->colors[index];
		mapped_colors[index] = SDL_MapRGB(screen->format,
			color.r, color.g, color.b);
	}
	screen_pixels = (Uint8 *)screen->pixels;
	for (y = 0; y < canvas->h && !success; y++) {
		Uint8 *canvas_row = (Uint8 *)canvas->pixels + y * canvas->pitch;
		for (x = 0; x < canvas->w; x++) {
			Uint32 actual = *(Uint32 *)(screen_pixels +
				(y * SCALE) * screen->pitch + x * SCALE * sizeof(Uint32));
			if (actual != mapped_colors[canvas_row[x]]) {
				fprintf(stderr, "Scaled output does not match the SDL canvas.\n");
				unlock_surface(screen);
				unlock_surface(canvas);
				return 0;
			}
		}
	}
	success = 1;
	unlock_surface(screen);
	unlock_surface(canvas);
	return success;
}

int main(int argc, char *argv[])
{
	uint8_t palette_bytes[256 * 3];
	DataRecordIndexEntry archive_entries[DATA_RECORD_COUNT];
	DataArchive archive;
	SpriteRecord sprites[MAX_SPRITES];
	TileArt level_tiles[TILE_ART_MAX_ID + 1];
	SDL_Color colors[256];
	PeImage image;
	SDL_Surface *screen = NULL;
	SDL_Surface *canvas = NULL;
	const char *exe_path = NULL;
	const char *data_path = NULL;
	int profile = 5;
	int level = 0;
	int level_mode = 0;
	int selector_seen = 0;
	int self_test = 0;
	int result = 1;
	int index;
	int running;
	size_t sprite_count = 0;
	SDL_Event event;

	for (index = 1; index < argc; index++) {
		if (strcmp(argv[index], "--self-test") == 0) {
			self_test = 1;
		} else if (strcmp(argv[index], "--profile") == 0) {
			char *argument;
			char *end;
			long requested_profile;
			if (index + 1 >= argc || selector_seen) {
				fprintf(stderr, "--profile requires one mode selection.\n");
				return 1;
			}
			selector_seen = 1;
			argument = argv[++index];
			errno = 0;
			requested_profile = strtol(argument, &end, 10);
			if (end == argument || *end != '\0' || errno == ERANGE ||
				requested_profile < 0 ||
				requested_profile >= PROFILE_COUNT) {
				fprintf(stderr, "Profile must be between 0 and %d.\n",
					PROFILE_COUNT - 1);
				return 1;
			}
			profile = (int)requested_profile;
		} else if (strcmp(argv[index], "--level") == 0) {
			char *argument;
			char *end;
			long requested_level;
			if (index + 1 >= argc || selector_seen) {
				fprintf(stderr, "--level requires one mode selection.\n");
				return 1;
			}
			selector_seen = 1;
			level_mode = 1;
			argument = argv[++index];
			errno = 0;
			requested_level = strtol(argument, &end, 10);
			if (end == argument || *end != '\0' || errno == ERANGE ||
				requested_level < 0 ||
				requested_level >= (long)DATA_LEVEL_BUNDLE_COUNT) {
				fprintf(stderr, "Level must be between 0 and %u.\n",
					(unsigned int)DATA_LEVEL_BUNDLE_COUNT - 1);
				return 1;
			}
			level = (int)requested_level;
		} else if (strcmp(argv[index], "--data") == 0) {
			if (index + 1 >= argc || data_path != NULL) {
				fprintf(stderr, "--data requires one archive path.\n");
				return 1;
			}
			data_path = argv[++index];
		} else if (exe_path == NULL) {
			exe_path = argv[index];
		} else {
			fprintf(stderr, "Usage: %s [--profile N | --level N] "
				"[--data data.dat] [--self-test] <charlie2-unpacked.exe>\n",
				argv[0]);
			return 1;
		}
	}
	if (exe_path == NULL) {
		fprintf(stderr, "Usage: %s [--profile N | --level N] "
			"[--data data.dat] [--self-test] <charlie2-unpacked.exe>\n",
			argv[0]);
		return 1;
	}
	if (!level_mode && data_path != NULL) {
		fprintf(stderr, "--data is only valid with --level.\n");
		return 1;
	}

	if (!open_pe_image(&image, exe_path)) {
		close_pe_image(&image);
		return 1;
	}
	if (level_mode) {
		int level_result;
		if (!load_archive_index(&image, archive_entries) ||
			!load_level_tile_art(&image, level_tiles, colors)) {
			close_pe_image(&image);
			return 1;
		}
		close_pe_image(&image);
		if (data_path == NULL) {
			data_path = DEFAULT_DATA_PATH;
		}
		if (!data_archive_open(&archive, data_path, archive_entries,
				DATA_RECORD_COUNT)) {
			fprintf(stderr, "Could not open or validate data archive: %s\n",
				data_path);
			return 1;
		}
		level_result = run_level_viewer(&archive, level, self_test,
			level_tiles, colors);
		data_archive_close(&archive);
		return level_result;
	}
	if (!read_pe_va(&image, PE_PALETTE_VA, palette_bytes,
			sizeof(palette_bytes)) ||
		!load_profile_sprites(&image, profile, sprites, &sprite_count)) {
		fprintf(stderr,
			"Could not load preview data from %s. Use the unpacked "
			"executable analyzed in Ghidra.\n", exe_path);
		close_pe_image(&image);
		return 1;
	}

	set_executable_palette(palette_bytes, colors);

	if (SDL_Init(SDL_INIT_VIDEO) < 0) {
		fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
		close_pe_image(&image);
		return 1;
	}
	screen = SDL_SetVideoMode(FRAME_WIDTH * SCALE, FRAME_HEIGHT * SCALE,
		32, SDL_SWSURFACE);
	if (screen == NULL) {
		fprintf(stderr, "SDL_SetVideoMode failed: %s\n", SDL_GetError());
		goto cleanup;
	}
	{
		char title[80];
		sprintf(title, "Charlie II - sprite profile %d (%u sprites)",
			profile, (unsigned int)sprite_count);
		SDL_WM_SetCaption(title, NULL);
	}

	canvas = SDL_CreateRGBSurface(SDL_SWSURFACE, FRAME_WIDTH, FRAME_HEIGHT,
		8, 0, 0, 0, 0);
	if (canvas == NULL) {
		fprintf(stderr, "SDL_CreateRGBSurface failed: %s\n", SDL_GetError());
		goto cleanup;
	}
	if (!SDL_SetColors(canvas, colors, 0, 256)) {
		fprintf(stderr, "SDL_SetColors failed: %s\n", SDL_GetError());
		goto cleanup;
	}
	if (SDL_FillRect(canvas, NULL, BACKGROUND_INDEX) < 0) {
		fprintf(stderr, "SDL_FillRect failed: %s\n", SDL_GetError());
		goto cleanup;
	}
	if (!blit_profile_sprites(&image, sprites, sprite_count, colors, canvas,
			self_test) ||
		!render_scaled(canvas, screen) ||
		(self_test && !verify_scaled_frame(canvas, screen))) {
		goto cleanup;
	}
	close_pe_image(&image);

	if (self_test) {
		printf("SDL profile %d test passed: %u sprites blitted and scaled 2x.\n",
			profile, (unsigned int)sprite_count);
		result = 0;
		goto cleanup;
	}

	running = 1;
	while (running) {
		while (SDL_PollEvent(&event)) {
			if (event.type == SDL_QUIT ||
				(event.type == SDL_KEYDOWN &&
					event.key.keysym.sym == SDLK_ESCAPE)) {
				running = 0;
			}
		}
		SDL_Flip(screen);
		SDL_Delay(16);
	}
	result = 0;

cleanup:
	if (canvas != NULL) {
		SDL_FreeSurface(canvas);
	}
	close_pe_image(&image);
	SDL_Quit();
	return result;
}
