#include <assert.h>
#include <stdlib.h>
#include <string.h>

#include "player.h"

#define COLUMNS 160
#define ROWS 112

enum {
	AIR,
	SOLID,
	START,
	WATER_SURFACE,
	DIVE_ENTRY,
	CHANNEL,
	DIVE_EXIT,
	DESCRIPTOR_COUNT
};

static const uint8_t DESCRIPTORS[DESCRIPTOR_COUNT][8] = {
	[AIR] = {0},
	[SOLID] = {0, 0, 0, 0, 0, 0, 0x0f, 0},
	[START] = {0, 0, 0, 0, 0, 0, 0, PLAYER_CELL_START},
	[WATER_SURFACE] = {0, 0, 0, 0, 0, 0, 1, PLAYER_CELL_WATER_SURFACE},
	[DIVE_ENTRY] = {0, 0, 0, 0, 0, 0, 0, PLAYER_CELL_DIVE_A},
	[CHANNEL] = {0, 0, 0, 0, 0, 0, 0, 5},
	[DIVE_EXIT] = {0, 0, 0, 0, 0, 0, 0, PLAYER_CELL_DIVE_B},
};

/* The first 0x2c bytes of the duck's profile at 0x4e85fc. */
static const uint8_t PROFILE[PLAYER_PROFILE_ANIM_OFFSET] = {
	0xa0, 0, 0x2d, 0, 0x2d, 0, 0x1e, 0, 4, 0, 3, 0, 3, 0, 2, 0, 3, 0, 2, 0,
	0, 0, 1, 0, 0x17, 0, 0x0c, 0, 8, 0, 0x18, 0, 4, 0, 0x0e, 0, 3, 0, 0x10,
	0, 0x69, 0, 0, 0,
};

typedef struct {
	DataLevelData level;
	AnimTable anim;
	PlayerWorld world;
} TestLevel;

static PlayerAssets assets;

static void init_assets(void)
{
	int anim;

	memset(&assets, 0, sizeof(assets));
	player_profile_parse(PROFILE, &assets.profile);
	assets.images[0].width = 20;
	assets.images[0].height = 28;
	assets.image_count = 1;
	for (anim = 0; anim < PLAYER_ANIM_COUNT; anim++) {
		PlayerFrame *frame = &assets.anims[anim].frames[0];

		frame->duration = 7;
		frame->width = 20;
		frame->height = 28;
		frame->hit_width = 18;
		frame->hit_height = 26;
		frame->flip = 1;
		assets.anims[anim].count = 1;
	}
}

static void set_cell(TestLevel *test, int x, int y, uint16_t descriptor)
{
	size_t offset = ((size_t)y * COLUMNS + (size_t)x) * 2;

	test->level.map_bytes[offset] = (uint8_t)descriptor;
	test->level.map_bytes[offset + 1] = (uint8_t)(descriptor >> 8);
}

static void init_level(TestLevel *test)
{
	int x;

	memset(test, 0, sizeof(*test));
	test->level.header.axis0_count = COLUMNS;
	test->level.header.axis1_count = ROWS;
	test->level.map_size = (size_t)COLUMNS * ROWS * 2;
	test->level.map_bytes = calloc(1, test->level.map_size);
	test->level.auxiliary_bytes = (uint8_t *)DESCRIPTORS;
	test->level.auxiliary_size = sizeof(DESCRIPTORS);
	test->level.header.auxiliary_decoded_size = sizeof(DESCRIPTORS);
	assert(test->level.map_bytes != NULL);
	for (x = 0; x < COLUMNS; x++) {
		set_cell(test, x, 100, SOLID);
	}
}

static void finish_level(TestLevel *test, Player *player)
{
	DataLevelMapView map;

	assert(data_level_map_view(&test->level.header, test->level.map_bytes,
		test->level.map_size, &map));
	build_anim_table(&test->level, &map, &test->anim);
	assert(player_world_init(&test->world, &test->level, &test->anim));
	player_init(player, &assets);
	assert(player_spawn(player, &assets, &test->world));
}

static void run(Player *player, TestLevel *test, const PlayerInput *input,
	int ticks)
{
	PlayerInput idle;

	memset(&idle, 0, sizeof(idle));
	while (ticks-- > 0) {
		player_update(player, &assets, &test->world,
			input != NULL ? input : &idle);
		player_camera(player, &assets, &test->world, 0);
		player_animate(player, &assets);
	}
}

static void test_start_and_landing(void)
{
	TestLevel test;
	Player player;

	init_level(&test);
	set_cell(&test, 5, 90, START);
	finish_level(&test, &player);
	assert(player.start_x == 5 && player.start_y == 90);
	assert(player.x == (5 * 20 + 10) * 4);
	assert(player.y == (90 * 14 + 14) * 4);

	run(&player, &test, NULL, 200);
	assert(player.y >> 2 == 100 * 14);
	assert(player.state == PLAYER_STATE_STAND);
	free(test.level.map_bytes);
}

static void test_wall_blocks_walking(void)
{
	TestLevel test;
	Player player;
	PlayerInput right;
	int y;

	init_level(&test);
	set_cell(&test, 5, 98, START);
	for (y = 95; y < 100; y++) {
		set_cell(&test, 12, y, SOLID);
	}
	finish_level(&test, &player);
	memset(&right, 0, sizeof(right));
	right.right = 1;
	right.acc = 1;
	run(&player, &test, &right, 300);
	assert(player.x >> 2 == 12 * 20 - 9);
	assert(player.vx == 0);
	assert(player.facing == 1);
	free(test.level.map_bytes);
}

static void test_water_and_dive(void)
{
	TestLevel test;
	Player player;
	PlayerInput down;
	int x;

	init_level(&test);
	set_cell(&test, 25, 90, START);
	for (x = 20; x <= 30; x++) {
		set_cell(&test, x, 100, WATER_SURFACE);
	}
	set_cell(&test, 25, 98, DIVE_ENTRY);
	set_cell(&test, 25, 97, CHANNEL);
	set_cell(&test, 60, 50, DIVE_EXIT);
	set_cell(&test, 60, 49, CHANNEL);
	for (x = 55; x <= 65; x++) {
		set_cell(&test, x, 52, SOLID);
	}
	finish_level(&test, &player);
	run(&player, &test, NULL, 200);
	assert(player.state == PLAYER_STATE_WATER);

	memset(&down, 0, sizeof(down));
	down.down = 1;
	run(&player, &test, &down, 3);
	assert(player.mode == PLAYER_MODE_DIVE);
	assert(player.hidden);
	run(&player, &test, NULL, 400);
	assert(player.mode == PLAYER_MODE_NORMAL);
	assert(!player.hidden);
	assert(player.x >> 2 == 60 * 20 + 10);
	assert(player.y >> 2 == 52 * 14);
	free(test.level.map_bytes);
}

int main(void)
{
	init_assets();
	test_start_and_landing();
	test_wall_blocks_walking();
	test_water_and_dive();
	return 0;
}
