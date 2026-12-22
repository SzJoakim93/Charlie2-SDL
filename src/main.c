#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <SDL/SDL.h>
#include "data_file.h"
#include "tile_art.h"
#include "anim.h"
#include "object_art.h"
#include "sprite_registry.h"
#include "player.h"
#include "objects.h"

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
#define OBJECT_SPRITE_MAX_WIDTH 40
#define OBJECT_SPRITE_MAX_HEIGHT 28
#define OBJECT_SPRITE_MAX_FRAMES 32
#define OBJECT_SPRITE_MAX_PIXELS \
	(OBJECT_SPRITE_MAX_WIDTH * OBJECT_SPRITE_MAX_HEIGHT)

/* Tiles whose first layer has 0x2000 set are redrawn over the player. */
#define DRAW_BACKGROUND 0
#define DRAW_FOREGROUND 1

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

typedef struct {
	uint32_t template_va;
	uint8_t width;
	uint8_t height;
	uint8_t frame_count;
	uint8_t current_frame;
	uint8_t frame_timer;
	uint8_t is_one_shot;
	uint8_t segment_count;     /* class 1 (bridge): box width / sprite width */
	int8_t draw_dx;            /* template bytes 0x15 and 0x16 */
	int8_t draw_dy;
	uint8_t flip_h;            /* template byte 9, bits 7 and 6 */
	uint8_t flip_v;
	uint8_t box_width;         /* template bytes 1 and 2 */
	uint8_t box_height;
	uint8_t accel_x;           /* template bytes 3 and 4 */
	uint8_t accel_y;
	int8_t start_vx;           /* template bytes 6 and 7 */
	int8_t start_vy;
	uint8_t collides;          /* template byte 0x10: tile collision */
	uint8_t spawn_flags;       /* template byte 0x36 */
	uint8_t durations[OBJECT_SPRITE_MAX_FRAMES];
	uint8_t frames[OBJECT_SPRITE_MAX_FRAMES][OBJECT_SPRITE_MAX_PIXELS];
} ObjectSprite;

static int lock_surface(SDL_Surface *surface);
static void unlock_surface(SDL_Surface *surface);
static int render_scaled(SDL_Surface *canvas, SDL_Surface *screen);
static int verify_scaled_frame(SDL_Surface *canvas, SDL_Surface *screen);
static void set_executable_palette(const uint8_t palette_bytes[256 * 3],
	SDL_Color colors[256]);
static int read_pe_va(PeImage *image, uint32_t address,
	void *buffer, size_t size);
static int load_level_tile_art(PeImage *image, TileArt tiles[TILE_ART_MAX_ID + 1],
	SDL_Color colors[256]);

static AnimTable g_anim;
static ObjectSprite g_object_sprites[OBJECT_TEMPLATE_MAX];
static size_t g_object_sprite_count;
static ObjectTemplateSet g_object_templates;
static LevelObjects g_objects;
static PlayerAssets g_player_assets;
static Player g_player;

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

/* returns the frame count; durations[] receives each frame's duration */
static int load_sprite_frames(PeImage *image, uint32_t record_va,
	int width, int height, uint8_t *frames, size_t frame_stride,
	uint8_t *durations, int max_frames)
{
	uint8_t entry[5];
	int n;
	for (n = 0; n < max_frames; n++) {
		if (!read_pe_va(image, record_va + (uint32_t)n * 5, entry, 5)) return 0;
		if (entry[0] == 0) break;
		if (!read_pe_va(image, read_u32(entry + 1),
				frames + (size_t)n * frame_stride, (size_t)width * height)) return 0;
		durations[n] = entry[0];
	}
	return n;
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

static int read_pe_va_callback(void *context, uint32_t address,
	void *buffer, size_t size)
{
	return read_pe_va((PeImage *)context, address, buffer, size);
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

static int find_sprite_record(const SpriteRegistryEntry *entries,
	size_t count, uint8_t id, uint32_t *record_va)
{
	size_t index;

	for (index = 0; index < count; index++) {
		if (entries[index].id == id) {
			*record_va = entries[index].record;
			return 1;
		}
	}
	return 0;
}

/* Reads one object template's sprite into g_object_sprites. Templates
   without a sprite are skipped. */
static int load_object_sprite(PeImage *image, uint32_t template_va)
{
	uint8_t template_data[0x37];
	ObjectSprite *sprite = NULL;
	uint32_t image_va;
	uint32_t record_va;
	uint16_t sprite_id;
	uint8_t first_entry[5];
	size_t index;

	for (index = 0; index < g_object_sprite_count; index++) {
		if (g_object_sprites[index].template_va == template_va) {
			break;
		}
	}
	if (index < g_object_sprite_count) {
		return 1;
	}
	if (g_object_sprite_count >= OBJECT_TEMPLATE_MAX) {
		fprintf(stderr, "Too many object sprite templates.\n");
		return 0;
	}
	sprite = &g_object_sprites[g_object_sprite_count];
	memset(sprite, 0, sizeof(*sprite));
	if (!read_pe_va(image, template_va, template_data,
			sizeof(template_data))) {
		fprintf(stderr, "Could not read object template %08x.\n",
			(unsigned int)template_va);
		return 0;
	}
	sprite_id = (uint16_t)(read_u16(template_data + 8) & 0x0fffU);
	image_va = read_u32(template_data + 10);
	sprite->width = template_data[0x17];
	sprite->height = template_data[0x18];
	sprite->template_va = template_va;
	sprite->draw_dx = (int8_t)template_data[0x15];
	sprite->draw_dy = (int8_t)template_data[0x16];
	sprite->flip_h = (uint8_t)((template_data[9] & 0x80U) != 0);
	sprite->flip_v = (uint8_t)((template_data[9] & 0x40U) != 0);
	sprite->box_width = template_data[1];
	sprite->box_height = template_data[2];
	sprite->accel_x = template_data[3];
	sprite->accel_y = template_data[4];
	sprite->start_vx = (int8_t)template_data[6];
	sprite->start_vy = (int8_t)template_data[7];
	sprite->collides = template_data[0x10];
	sprite->spawn_flags = template_data[0x36];
	sprite->segment_count = 1;
	if (template_data[0] == 1 && sprite->width != 0) {
		sprite->segment_count = (uint8_t)(template_data[1] /
			sprite->width);
	}
	if (sprite->width == 0 || sprite->height == 0 ||
		sprite->width > OBJECT_SPRITE_MAX_WIDTH ||
		sprite->height > OBJECT_SPRITE_MAX_HEIGHT) {
		fprintf(stderr, "Invalid dimensions in object template %08x.\n",
			(unsigned int)template_va);
		return 0;
	}
	if (sprite_id == 0) {
		if (image_va == 0) {
			return 1;
		}
		if (!read_pe_va(image, image_va, sprite->frames[0],
				(size_t)sprite->width * sprite->height)) {
			fprintf(stderr,
				"Could not read embedded object pixels at %08x.\n",
				(unsigned int)image_va);
			return 0;
		}
		sprite->frame_count = 1;
	} else {
		int frame_count;
		size_t registry_count;

		sprite->is_one_shot = (uint8_t)(sprite_id >= 0x100);
		if (sprite->is_one_shot) {
			registry_count = sizeof(ANIMATIONS) /
				sizeof(ANIMATIONS[0]);
			if (!find_sprite_record(ANIMATIONS, registry_count,
					(uint8_t)(sprite_id & 0xffU), &record_va)) {
				fprintf(stderr, "No animation record for sprite %03x.\n",
					(unsigned int)sprite_id);
				return 0;
			}
		} else {
			registry_count = sizeof(STATIC_SPRITES) /
				sizeof(STATIC_SPRITES[0]);
			if (!find_sprite_record(STATIC_SPRITES, registry_count,
					(uint8_t)sprite_id, &record_va)) {
				fprintf(stderr, "No static sprite record for sprite %03x.\n",
					(unsigned int)sprite_id);
				return 0;
			}
		}
		if (!read_pe_va(image, record_va, first_entry,
				sizeof(first_entry)) || first_entry[0] == 0) {
			fprintf(stderr, "Invalid frame record for sprite %03x.\n",
				(unsigned int)sprite_id);
			return 0;
		}
		frame_count = load_sprite_frames(image, record_va,
			sprite->width, sprite->height, &sprite->frames[0][0],
			OBJECT_SPRITE_MAX_PIXELS, sprite->durations,
			OBJECT_SPRITE_MAX_FRAMES);
		if (frame_count <= 0) {
			fprintf(stderr, "Could not load frames for sprite %03x.\n",
				(unsigned int)sprite_id);
			return 0;
		}
		if (frame_count == OBJECT_SPRITE_MAX_FRAMES) {
			uint8_t next_duration;
			if (!read_pe_va(image, record_va +
					OBJECT_SPRITE_MAX_FRAMES * 5U,
					&next_duration, 1) || next_duration != 0) {
				fprintf(stderr,
					"Too many frames for sprite %03x.\n",
					(unsigned int)sprite_id);
				return 0;
			}
		}
		sprite->frame_count = (uint8_t)frame_count;
	}
	g_object_sprite_count++;
	return 1;
}

static ObjectSprite *find_object_sprite(uint32_t template_va)
{
	size_t index;

	for (index = 0; index < g_object_sprite_count; index++) {
		if (g_object_sprites[index].template_va == template_va) {
			return &g_object_sprites[index];
		}
	}
	return NULL;
}

/* The placed object types, the templates enemies and pickups turn into
   (death falls and sparkles), and the length of one-shot animations. */
static int load_object_sprites(PeImage *image)
{
	size_t index;
	int template_index;

	memset(g_object_sprites, 0, sizeof(g_object_sprites));
	g_object_sprite_count = 0;
	memset(&g_object_templates, 0, sizeof(g_object_templates));
	for (index = 0; index < OBJECT_ART_TEMPLATE_COUNT; index++) {
		uint32_t template_va = OBJECT_ART_TEMPLATES[index].template_va;

		if (!load_object_sprite(image, template_va)) {
			return 0;
		}
		if (object_templates_load(&g_object_templates, template_va,
				read_pe_va_callback, image) == NULL) {
			fprintf(stderr, "Could not read object template %08x.\n",
				(unsigned int)template_va);
			return 0;
		}
	}
	for (template_index = 0; template_index < g_object_templates.count;
			template_index++) {
		ObjectTemplate *tmpl = &g_object_templates.items[template_index];
		const ObjectSprite *sprite;
		int frame;

		if (!load_object_sprite(image, tmpl->va)) {
			return 0;
		}
		sprite = find_object_sprite(tmpl->va);
		if (sprite != NULL && sprite->is_one_shot) {
			tmpl->lifetime = 0;
			for (frame = 0; frame < sprite->frame_count; frame++) {
				tmpl->lifetime = (uint16_t)(tmpl->lifetime +
					sprite->durations[frame]);
			}
		}
	}
	return 1;
}

static void object_sprites_tick(void)
{
	size_t index;

	for (index = 0; index < g_object_sprite_count; index++) {
		ObjectSprite *sprite = &g_object_sprites[index];
		if (sprite->is_one_shot || sprite->frame_count < 2) {
			continue;
		}
		sprite->frame_timer++;
		if (sprite->frame_timer >=
				sprite->durations[sprite->current_frame]) {
			sprite->frame_timer = 0;
			sprite->current_frame++;
			if (sprite->current_frame >= sprite->frame_count) {
				sprite->current_frame = 0;
			}
		}
	}
}

static void blit_object_frame(Uint8 *pixels, int pitch, int width, int height,
	const ObjectSprite *sprite, int frame, int left, int top, int flip_h,
	int flip_v)
{
	int row;
	int column;

	for (row = 0; row < sprite->height; row++) {
		int output_y = top + row;
		int source_row = flip_v ? sprite->height - 1 - row : row;
		const uint8_t *source = sprite->frames[frame] +
			(size_t)source_row * sprite->width;
		if (output_y < 0 || output_y >= height) {
			continue;
		}
		for (column = 0; column < sprite->width; column++) {
			int output_x = left + column;
			uint8_t color = source[flip_h ?
				sprite->width - 1 - column : column];
			if (output_x < 0 || output_x >= width || color == 0) {
				continue;
			}
			pixels[output_y * pitch + output_x] = color;
		}
	}
}

#define OBJECT_MAX_SEGMENTS 24
#define OBJECT_SETTLE_TICKS 64

static int quarter_to_pixel(int quarter)
{
	return (quarter + 2) / 4;          /* truncates like the original */
}

/* Unplaced objects are centred on their cell and stand on its bottom. */
static void cell_sprite_origin(const ObjectSprite *sprite, int cell_x,
	int cell_y, int *left, int *top)
{
	*left = cell_x * LEVEL_CELL_WIDTH +
		(LEVEL_CELL_WIDTH - sprite->width) / 2;
	*top = cell_y * LEVEL_CELL_HEIGHT + LEVEL_CELL_HEIGHT - sprite->height;
}

static uint8_t level_cell_flags(const DataLevelData *level,
	const DataLevelMapView *map, int x, int y)
{
	uint8_t d[8];

	fetch_descriptor(level, map, &g_anim, x, y, d);
	return d[6];
}

/* The acceleration and tile collision of FUN_004c9820, run until a placed
   object comes to rest: wall springs pop out and are pulled back against
   their wall, floor and ceiling springs drop onto their surface. Template
   byte 0x36 bit 4 drops the start velocity of objects spawned off screen,
   which is where the spawner normally creates them. Template bytes 0x13
   and 0x14 are 0 for every placed entry, so a hit stops the object. */
static void settle_object(const DataLevelData *level,
	const DataLevelMapView *map, const ObjectSprite *sprite,
	const ObjectArtTemplate *mapping, int *x, int *y)
{
	int vx = sprite->start_vx;
	int vy = sprite->start_vy;
	int ax = sprite->accel_x * mapping->dir_x;
	int ay = sprite->accel_y * mapping->dir_y;
	int tick;

	if (sprite->spawn_flags & 0x01) {
		if (mapping->dir_x != 0) vx *= mapping->dir_x;
		if (mapping->dir_y != 0) vy *= mapping->dir_y;
	}
	if (sprite->spawn_flags & 0x10) {
		vx = 0;
		vy = 0;
	}
	if (!sprite->collides) {
		return;
	}
	for (tick = 0; tick < OBJECT_SETTLE_TICKS; tick++) {
		int px, py, nx, ny;
		int l0, r0, t0, b0, l1, r1, t1, b1;
		int col, row;
		int hit_x = 0;
		int hit_y = 0;

		vx += ax;
		vy += ay;
		if (vx == 0 && vy == 0) {
			continue;
		}
		px = quarter_to_pixel(*x);
		py = quarter_to_pixel(*y);
		nx = quarter_to_pixel(*x + vx);
		ny = quarter_to_pixel(*y + vy);
		l0 = px / LEVEL_CELL_WIDTH;
		r0 = (px + sprite->box_width - 1) / LEVEL_CELL_WIDTH;
		t0 = py / LEVEL_CELL_HEIGHT;
		b0 = (py + sprite->box_height - 1) / LEVEL_CELL_HEIGHT;
		l1 = nx / LEVEL_CELL_WIDTH;
		r1 = (nx + sprite->box_width - 1) / LEVEL_CELL_WIDTH;
		t1 = ny / LEVEL_CELL_HEIGHT;
		b1 = (ny + sprite->box_height - 1) / LEVEL_CELL_HEIGHT;
		if (l1 != l0 || r1 != r0) {
			int mask = vx < 0 ? 8 : 2;
			col = vx < 0 ? l1 : r1;
			for (row = t0; row <= b0; row++) {
				uint8_t flags = level_cell_flags(level, map, col, row);
				if (flags < 0x10 && (flags & mask) == mask) hit_x = 1;
			}
		}
		if (b0 < b1) {
			for (col = l0; col <= r0; col++) {
				uint8_t flags = level_cell_flags(level, map, col, b1);
				if (flags < 0x10 && (flags & 1)) hit_y = 1;
			}
		}
		if (t1 < t0) {
			for (col = l0; col <= r0; col++) {
				uint8_t flags = level_cell_flags(level, map, col, t1);
				if (flags < 0x10 && (flags & 4)) hit_y = 1;
			}
		}
		if (hit_x) vx = 0;
		if (hit_y) vy = 0;
		*x += vx;
		*y += vy;
	}
}

/* FUN_004cb738: class 1 objects (bridges) repeat their sprite across the
   object box and sag towards the middle. The extra dip under a standing
   duck (DAT_0061ee68) is not simulated. */
static void draw_object_sprite(Uint8 *pixels, int pitch, int width, int height,
	const ObjectArtTemplate *mapping, const DataLevelData *level,
	const DataLevelMapView *map, int cell_x, int cell_y,
	int camera_x, int camera_y)
{
	ObjectSprite *sprite = find_object_sprite(mapping->template_va);
	int sag[OBJECT_MAX_SEGMENTS];
	int count;
	int half;
	int index;
	int left;
	int top;
	int x;
	int y;

	if (sprite == NULL || sprite->frame_count == 0) {
		return;
	}
	if (!mapping->placed) {
		cell_sprite_origin(sprite, cell_x, cell_y, &left, &top);
		blit_object_frame(pixels, pitch, width, height, sprite,
			sprite->current_frame, left - camera_x, top - camera_y, 0, 0);
		return;
	}

	x = cell_x * LEVEL_CELL_WIDTH * 4 + mapping->spawn_dx;
	y = cell_y * LEVEL_CELL_HEIGHT * 4 + mapping->spawn_dy;
	settle_object(level, map, sprite, mapping, &x, &y);
	count = sprite->segment_count;
	if (count > OBJECT_MAX_SEGMENTS) {
		count = OBJECT_MAX_SEGMENTS;
	}
	memset(sag, 0, sizeof(sag));
	half = mapping->dir_y + 1 != 0 ? count / 2 : 0;
	for (index = 0; index < half; index++) {
		int depth = (half - 1) * (half - 1) / (mapping->dir_y + 1) -
			index * index / (mapping->dir_y + 1);
		sag[half + index] = depth;
		sag[half - 1 - index] = depth;
	}
	left = quarter_to_pixel(x) + sprite->draw_dx - camera_x;
	top = quarter_to_pixel(y) + sprite->draw_dy - camera_y;
	for (index = 0; index < count; index++) {
		blit_object_frame(pixels, pitch, width, height, sprite,
			sprite->current_frame, left + index * sprite->width,
			top + sag[index], sprite->flip_h, sprite->flip_v);
	}
}

/* Frame of a one-shot animation that started age ticks ago. */
static int one_shot_frame(const ObjectSprite *sprite, int age)
{
	int frame = 0;

	while (frame + 1 < sprite->frame_count && age >= sprite->durations[frame]) {
		age -= sprite->durations[frame];
		frame++;
	}
	return frame;
}

/* Enemies and pickups from g_objects. Live ones are drawn like the other
   unplaced objects; death falls and sparkles use their template's flips. */
static void draw_level_object_list(Uint8 *pixels, int pitch, int width,
	int height, int camera_x, int camera_y)
{
	int index;

	for (index = 0; index < g_objects.count; index++) {
		const LevelObject *object = &g_objects.items[index];
		const ObjectSprite *sprite;
		int effect = object->state == OBJECT_EFFECT;
		int frame;

		if (object->state == OBJECT_GONE) {
			continue;
		}
		sprite = find_object_sprite(object->tmpl->va);
		if (sprite == NULL || sprite->frame_count == 0) {
			continue;
		}
		frame = sprite->is_one_shot ?
			one_shot_frame(sprite, effect ? object->age : 0) :
			sprite->current_frame;
		blit_object_frame(pixels, pitch, width, height, sprite, frame,
			quarter_to_pixel(object->x) + sprite->draw_dx - camera_x,
			quarter_to_pixel(object->y) + sprite->draw_dy - camera_y,
			effect && sprite->flip_h, effect && sprite->flip_v);
	}
}

static void dump_object_catalog(PeImage *image)
{
	size_t i;
	for (i = 0; i < OBJECT_ART_TEMPLATE_COUNT; i++) {
		const ObjectArtTemplate *m = &OBJECT_ART_TEMPLATES[i];
		uint8_t t[64];
		uint16_t sid;

		if (!read_pe_va(image, m->template_va, t, sizeof(t))) continue;
		sid = read_u16(t + 8);
		printf("%02X-%02X var %3d: cls %u box %ux%u vel %d,%d "
			"spr %s%03X flags %X ptr %08X pal %u layer %u "
			"off %d,%d size %ux%u ch %08X/%08X/%08X kind %u\n",
			m->type_first, m->type_last,
			m->variant == OBJECT_ART_VARIANT_ANY ? -1 : (int)m->variant,
			t[0], t[1], t[2], (int8_t)t[6], (int8_t)t[7],
			(sid & 0xfffU) >= 0x100 ? "anim" : "static",
			(unsigned)(sid & 0xfffU), (unsigned)(sid >> 12),
			(unsigned)read_u32(t + 10), t[14], t[15],
			(int8_t)t[21], (int8_t)t[22], t[23], t[24],
			(unsigned)read_u32(t + 31), (unsigned)read_u32(t + 37),
			(unsigned)read_u32(t + 43), t[61]);
	}
	fflush(stdout);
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

/* The variant of an object comes from the type of the cell above it. */
static const ObjectArtTemplate *cell_object_mapping(
	const DataLevelData *level, const DataLevelMapView *map, int x, int y)
{
	unsigned type = cell_object_type(level, map, x, y);
	unsigned above;

	if (type == 0) {
		return NULL;
	}
	above = cell_object_type(level, map, x, y - 1);
	return object_art_find(type, above <= 0x0f ? above : 0);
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

/* Placed objects reach up to 60 px left and 80 px right of their cell and
   less than two rows above or below it, so cells just outside the view are
   scanned as well. */
#define OBJECT_MARGIN_LEFT 4
#define OBJECT_MARGIN_RIGHT 3
#define OBJECT_MARGIN_ROWS 2

/* Drawn after every background tile so neighbouring cells cannot cover
   objects that extend past their own cell. */
static void draw_level_objects(const DataLevelData *level,
	const DataLevelMapView *map, int camera_x, int camera_y,
	SDL_Surface *canvas, int first_x, int first_y, int last_x, int last_y)
{
	int x, y;

	first_x -= OBJECT_MARGIN_LEFT;
	first_y -= OBJECT_MARGIN_ROWS;
	last_x += OBJECT_MARGIN_RIGHT;
	last_y += OBJECT_MARGIN_ROWS;
	if (first_x < g_anim.columns) first_x = g_anim.columns;
	if (first_y < 0) first_y = 0;
	if (last_x > map->axis0_count) last_x = map->axis0_count;
	if (last_y > map->axis1_count) last_y = map->axis1_count;
	for (y = first_y; y < last_y; y++) {
		for (x = first_x; x < last_x; x++) {
			const ObjectArtTemplate *mapping =
				cell_object_mapping(level, map, x, y);

			if (mapping != NULL && !object_template_is_interactive(
					object_templates_find(&g_object_templates,
						mapping->template_va))) {
				draw_object_sprite((Uint8 *)canvas->pixels, canvas->pitch,
					canvas->w, canvas->h, mapping, level, map, x, y,
					camera_x, camera_y);
			}
		}
	}
	draw_level_object_list((Uint8 *)canvas->pixels, canvas->pitch,
		canvas->w, canvas->h, camera_x, camera_y);
}

/* Enemies and pickups become g_objects entries with the box of their
   template, placed where the cell draws their sprite. */
static void build_level_objects(const DataLevelData *level)
{
	DataLevelMapView map;
	int x, y;

	objects_reset(&g_objects);
	if (!data_level_map_view(&level->header, level->map_bytes,
			level->map_size, &map)) {
		return;
	}
	for (x = g_anim.columns; x < map.axis0_count; x++) {
		for (y = 0; y < map.axis1_count; y++) {
			const ObjectArtTemplate *mapping =
				cell_object_mapping(level, &map, x, y);
			const ObjectTemplate *tmpl;
			const ObjectSprite *sprite;
			int left, top;

			if (mapping == NULL || mapping->placed) continue;
			tmpl = object_templates_find(&g_object_templates,
				mapping->template_va);
			sprite = find_object_sprite(mapping->template_va);
			if (!object_template_is_interactive(tmpl) || sprite == NULL) {
				continue;
			}
			cell_sprite_origin(sprite, x, y, &left, &top);
			if (objects_add(&g_objects, tmpl, x, y,
					(left - sprite->draw_dx) * 4,
					(top - sprite->draw_dy) * 4) == NULL) {
				fprintf(stderr, "Too many objects in the level.\n");
				return;
			}
		}
	}
}

static int draw_level_map(const DataLevelData *level, int camera_x,
	int camera_y, const TileArt tiles[TILE_ART_MAX_ID + 1],
	SDL_Surface *canvas, int pass)
{
	DataLevelMapView map;

	int first_x, first_y, last_x, last_y, x, y;
	Uint8 *pixels;

	if (!data_level_map_view(&level->header, level->map_bytes,
			level->map_size, &map)) {
		fprintf(stderr, "Level map buffer does not match its header.\n");
		return 0;
	}

	if (pass == DRAW_BACKGROUND && SDL_FillRect(canvas, NULL, 0) < 0) {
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
			if (pass == DRAW_FOREGROUND) {
				if (a & 0x2000)
					draw_tile_layer(pixels, canvas->pitch, canvas->w,
						canvas->h, tiles, a, d[4], px, py);
				continue;
			}
			if (!(a & 0x2000) && !(b & 0x1000))
				draw_tile_layer(pixels, canvas->pitch, canvas->w, canvas->h,
					tiles, a, d[4], px, py);
			if (!((a & 0x2000) && (a & 0x1000)))
				draw_tile_layer(pixels, canvas->pitch, canvas->w, canvas->h,
					tiles, b, d[5], px, py);
		}
	}
	if (pass == DRAW_BACKGROUND) {
		draw_level_objects(level, &map, camera_x, camera_y, canvas,
			first_x, first_y, last_x, last_y);
	}
	unlock_surface(canvas);
	return 1;
}

/* Background, objects, the player (if any), then foreground tiles. */
static int draw_scene(const DataLevelData *level, int camera_x,
	int camera_y, const TileArt tiles[TILE_ART_MAX_ID + 1],
	SDL_Surface *canvas, const Player *player)
{
	if (!draw_level_map(level, camera_x, camera_y, tiles, canvas,
			DRAW_BACKGROUND)) {
		return 0;
	}
	if (player != NULL) {
		if (!lock_surface(canvas)) {
			return 0;
		}
		player_draw(player, &g_player_assets, (uint8_t *)canvas->pixels,
			canvas->pitch, canvas->w, canvas->h, camera_x, camera_y);
		unlock_surface(canvas);
	}
	return draw_level_map(level, camera_x, camera_y, tiles, canvas,
		DRAW_FOREGROUND);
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
				!draw_scene(level, camera_x, camera_y, tiles, canvas, NULL) ||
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

static const char *player_state_name(const Player *player)
{
	if (player->mode == PLAYER_MODE_DIVE) return "dive";
	if (player->mode == PLAYER_MODE_EMERGE) return "emerge";
	switch (player->state) {
	case PLAYER_STATE_STAND: return "stand";
	case PLAYER_STATE_WALK: return "walk";
	case PLAYER_STATE_JUMP: return "jump";
	case PLAYER_STATE_FALL: return "fall";
	case PLAYER_STATE_WATER: return "water";
	default: return "?";
	}
}

static void set_level_caption(int level_index, const DataLevelData *level,
	const Player *player, int free_camera)
{
	char title[256];

	sprintf(title,
		"Charlie II level %d/%u | duck %d,%d %s%s | hits %d score %lu "
		"gems %u | Arrows move, Space jump, Ctrl slow, Down dive, Tab "
		"free camera, PgUp/PgDn level, Home restart, Esc quit",
		level_index + 1, (unsigned int)DATA_LEVEL_BUNDLE_COUNT,
		player->x >> 2, player->y >> 2, player_state_name(player),
		free_camera ? " [free camera]" : "", player->health + 1,
		(unsigned long)g_objects.score, (unsigned int)g_objects.gems);
	(void)level;
	SDL_WM_SetCaption(title, NULL);
}

static int start_level_player(const DataLevelData *level, PlayerWorld *world)
{
	if (!player_world_init(world, level, &g_anim)) {
		fprintf(stderr, "Level map buffer does not match its header.\n");
		return 0;
	}
	player_init(&g_player, &g_player_assets);
	if (!player_spawn(&g_player, &g_player_assets, world)) {
		fprintf(stderr, "Level has no player start marker.\n");
	}
	player_animate(&g_player, &g_player_assets);
	build_level_objects(level);
	return 1;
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
	int free_camera = 0;
	SDL_Event event;
	PlayerWorld world;
	Uint32 next_anim_tick = SDL_GetTicks();
	Uint32 next_player_tick;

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
			build_level_objects(&test_data);
			test_camera_x = 0x7fffffff;
			test_camera_y = 0x7fffffff;
			if (!clamp_level_camera(&test_data.header, &test_camera_x,
					&test_camera_y) ||
				!draw_scene(&test_data, test_camera_x, test_camera_y,
					tiles, canvas, NULL) ||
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
	if (!start_level_player(&level, &world)) {
		goto cleanup;
	}
	camera_x = g_player.cam_x;
	camera_y = g_player.cam_y;
	next_anim_tick = SDL_GetTicks();
	next_player_tick = next_anim_tick;
	set_level_caption(level_index, &level, &g_player, free_camera);
	if (!draw_scene(&level, camera_x, camera_y, tiles, canvas, &g_player) ||
		!render_scaled(canvas, screen)) {
		goto cleanup;
	}
	result = 0;
	SDL_Flip(screen);
	while (running) {
		int select_level = -1;
		int speed;
		const Uint8 *keys;
		PlayerInput input;

		while (SDL_PollEvent(&event)) {
			if (event.type == SDL_QUIT ||
				(event.type == SDL_KEYDOWN &&
					event.key.keysym.sym == SDLK_ESCAPE)) {
				running = 0;
			} else if (event.type == SDL_KEYDOWN &&
				event.key.keysym.sym == SDLK_HOME) {
				player_init(&g_player, &g_player_assets);
				player_spawn(&g_player, &g_player_assets, &world);
				player_animate(&g_player, &g_player_assets);
				build_level_objects(&level);
			} else if (event.type == SDL_KEYDOWN &&
				event.key.keysym.sym == SDLK_TAB) {
				free_camera = !free_camera;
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
			anim_reset_for_level(&level);
			if (!start_level_player(&level, &world)) {
				result = 1;
				break;
			}
			camera_x = g_player.cam_x;
			camera_y = g_player.cam_y;
		}
		SDL_PumpEvents();
		keys = SDL_GetKeyState(NULL);
		memset(&input, 0, sizeof(input));
		if (free_camera) {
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
		} else {
			input.left = keys[SDLK_LEFT] != 0;
			input.right = keys[SDLK_RIGHT] != 0;
			input.up = keys[SDLK_UP] != 0;
			input.down = keys[SDLK_DOWN] != 0;
			input.jump = keys[SDLK_SPACE] != 0;
			/* ReverseAcc=TRUE: running is the default, Ctrl slows down. */
			input.acc = !(keys[SDLK_LCTRL] || keys[SDLK_RCTRL]);
		}

		{
			Uint32 now = SDL_GetTicks();
			if ((Sint32)(now - next_anim_tick) > 1000) {
				next_anim_tick = now;            /* don't catch up after a stall */
			}
			while ((Sint32)(now - next_anim_tick) >= 0) {
				anim_tick(&level, &g_anim);
				object_sprites_tick();
				next_anim_tick += ANIM_TICK_MS;
			}
			if ((Sint32)(now - next_player_tick) > 1000) {
				next_player_tick = now;
			}
			while ((Sint32)(now - next_player_tick) >= 0) {
				objects_interact(&g_objects, &g_object_templates, &g_player,
					&g_player_assets);
				player_update(&g_player, &g_player_assets, &world, &input);
				if (g_player.restarted) {
					/* Dying restarts the level, as Home does. */
					g_player.restarted = 0;
					build_level_objects(&level);
				}
				objects_update(&g_objects,
					world.height * PLAYER_CELL_HEIGHT);
				player_camera(&g_player, &g_player_assets, &world, 0);
				player_animate(&g_player, &g_player_assets);
				next_player_tick += PLAYER_TICK_MS;
			}
		}

		if (!free_camera) {
			camera_x = g_player.cam_x;
			camera_y = g_player.cam_y;
		} else if (!clamp_level_camera(&level.header, &camera_x,
				&camera_y)) {
			result = 1;
			break;
		}
		if (!draw_scene(&level, camera_x, camera_y, tiles, canvas,
				&g_player) ||
			!render_scaled(canvas, screen)) {
			result = 1;
			break;
		}
		set_level_caption(level_index, &level, &g_player, free_camera);
		SDL_Flip(screen);
		SDL_Delay(5);
	}

cleanup:
	data_level_free(&level);
	if (canvas != NULL) {
		SDL_FreeSurface(canvas);
	}
	object_art_print_type_histogram();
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
			!load_level_tile_art(&image, level_tiles, colors) ||
			!load_object_sprites(&image)) {
			close_pe_image(&image);
			return 1;
		}
		if (!player_assets_load(&g_player_assets, read_pe_va_callback,
				&image)) {
			fprintf(stderr, "Could not read the player sprites.\n");
			close_pe_image(&image);
			return 1;
		}
		dump_object_catalog(&image);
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
