#include <string.h>

#include "player.h"

#define ABS(value) ((value) < 0 ? -(value) : (value))
#define SIGN(value) (((value) > 0) - ((value) < 0))

typedef struct {
	uint32_t va;
	uint8_t width;
	uint8_t height;
} PlayerDiveImage;

/* Sprites drawn by the dive/emerge sequences in the object callback. */
static const PlayerDiveImage DIVE_IMAGES[PLAYER_DIVE_IMAGE_COUNT] = {
	{0x00518314U, 20, 28}, {0x004d53c8U, 20, 28}, {0x004d55fcU, 20, 28},
	{0x004d5830U, 20, 28}, {0x004d5a64U, 20, 14}, {0x004d5b80U, 20, 14},
	{0x004d5c9cU, 20, 14}, {0x004d5db8U, 20, 28}, {0x004d5fecU, 20, 28},
};

static uint32_t read_u32le(const uint8_t *bytes)
{
	return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
		((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

void player_profile_parse(const uint8_t bytes[PLAYER_PROFILE_ANIM_OFFSET],
	PlayerProfile *profile)
{
	int16_t *fields = (int16_t *)profile;
	size_t index;

	for (index = 0; index < sizeof(*profile) / sizeof(int16_t); index++) {
		fields[index] = (int16_t)(bytes[index * 2] |
			(bytes[index * 2 + 1] << 8));
	}
}

static int load_image(PlayerAssets *assets, PlayerReadFn read, void *context,
	uint32_t va, uint8_t width, uint8_t height)
{
	int index;
	PlayerImage *image;

	for (index = 0; index < assets->image_count; index++) {
		if (assets->images[index].va == va &&
			assets->images[index].width == width &&
			assets->images[index].height == height) {
			return index;
		}
	}
	if (assets->image_count >= PLAYER_MAX_IMAGES || width == 0 ||
		height == 0 || width > PLAYER_IMAGE_MAX_WIDTH ||
		height > PLAYER_IMAGE_MAX_HEIGHT) {
		return -1;
	}
	image = &assets->images[assets->image_count];
	image->va = va;
	image->width = width;
	image->height = height;
	if (!read(context, va, image->pixels, (size_t)width * height)) {
		return -1;
	}
	return assets->image_count++;
}

int player_assets_load(PlayerAssets *assets, PlayerReadFn read,
	void *context)
{
	uint8_t profile[PLAYER_PROFILE_SIZE];
	int anim;
	int index;

	memset(assets, 0, sizeof(*assets));
	if (!read(context, PLAYER_PROFILE_VA, profile, sizeof(profile))) {
		return 0;
	}
	player_profile_parse(profile, &assets->profile);
	for (anim = 0; anim < PLAYER_ANIM_COUNT; anim++) {
		uint32_t record = read_u32le(profile + PLAYER_PROFILE_ANIM_OFFSET +
			anim * 4);
		PlayerAnimation *animation = &assets->anims[anim];

		for (;;) {
			uint8_t entry[PLAYER_FRAME_RECORD_SIZE];
			PlayerFrame *frame;

			if (!read(context, record, entry, sizeof(entry))) {
				return 0;
			}
			if (entry[0] == 0) {
				break;
			}
			if (animation->count >= PLAYER_MAX_FRAMES) {
				return 0;
			}
			frame = &animation->frames[animation->count];
			frame->duration = entry[0];
			frame->width = entry[1];
			frame->height = entry[2];
			frame->y_offset = (int8_t)entry[3];
			frame->hit_width = entry[4];
			frame->hit_height = entry[5];
			frame->flip = entry[6];
			frame->image = load_image(assets, read, context,
				read_u32le(entry + 8), entry[1], entry[2]);
			if (frame->image < 0) {
				return 0;
			}
			animation->count++;
			record += PLAYER_FRAME_RECORD_SIZE;
		}
		if (animation->count == 0) {
			return 0;
		}
	}
	for (index = 0; index < PLAYER_DIVE_IMAGE_COUNT; index++) {
		assets->dive_images[index] = load_image(assets, read, context,
			DIVE_IMAGES[index].va, DIVE_IMAGES[index].width,
			DIVE_IMAGES[index].height);
		if (assets->dive_images[index] < 0) {
			return 0;
		}
	}
	return 1;
}

int player_world_init(PlayerWorld *world, const DataLevelData *level,
	const AnimTable *anim)
{
	memset(world, 0, sizeof(*world));
	if (!data_level_map_view(&level->header, level->map_bytes,
			level->map_size, &world->map)) {
		return 0;
	}
	world->level = level;
	world->anim = anim;
	world->width = level->header.axis0_count;
	world->height = level->header.axis1_count;
	return 1;
}

/* FUN_004eca64: descriptor byte 6 (collision flags). */
uint8_t player_cell_flags(const PlayerWorld *world, int x, int y)
{
	uint8_t d[8];

	fetch_descriptor(world->level, &world->map, world->anim, x, y, d);
	return d[6];
}

/* FUN_004eca3c: descriptor byte 7 (special type). */
uint8_t player_cell_type(const PlayerWorld *world, int x, int y)
{
	uint8_t d[8];

	fetch_descriptor(world->level, &world->map, world->anim, x, y, d);
	return d[7];
}

/* FUN_004ecf10: column-major scan for the start marker. */
int player_find_start(const PlayerWorld *world, int *cell_x, int *cell_y)
{
	int x;
	int y;

	for (x = world->anim->columns; x < LEVEL_MAX_COLUMNS; x++) {
		for (y = 0; y < LEVEL_MAX_ROWS; y++) {
			if (player_cell_type(world, x, y) == PLAYER_CELL_START) {
				*cell_x = x;
				*cell_y = y;
				return 1;
			}
		}
	}
	*cell_x = 0;
	*cell_y = 0;
	return 0;
}

static const PlayerFrame *state_frame(const Player *player,
	const PlayerAssets *assets, int anim)
{
	return &assets->anims[anim].frames[player->frame[anim]];
}

/* FUN_004e88b4: load the profile and reset the animations. */
void player_init(Player *player, const PlayerAssets *assets)
{
	memset(player, 0, sizeof(*player));
	player->profile = assets->profile;
	player->prev_facing = 1;
	player->facing = 1;
	player->look_ahead = assets->profile.look_ahead;
	memset(player->timer, 1, sizeof(player->timer));
	player->anim_override = PLAYER_ANIM_NONE;
	player->health = PLAYER_START_HEALTH;
	player->max_health = PLAYER_START_HEALTH;
}

/* FUN_004e8ac0: put the duck on a cell; half_offset centres it on two. */
void player_place(Player *player, int cell_x, int cell_y, int half_offset)
{
	player->state = PLAYER_STATE_STAND;
	player->prev_state = PLAYER_STATE_STAND;
	player->prev_facing = 1;
	player->facing = 1;
	player->tick = 0;
	player->jump_latched = 0;
	player->on_slope = 0;
	player->fast_jump = 0;
	player->x = (cell_x * PLAYER_CELL_WIDTH + (half_offset + 1) * 10) * 4;
	player->y = (cell_y * PLAYER_CELL_HEIGHT + PLAYER_CELL_HEIGHT) * 4;
	player->vx = 0;
	player->vy = 0;
	player->vy_carry = 0;
	player->cap_neg = 0;
	player->cap_pos = 0;
	player->profile.look_ahead = 0;
	player->profile.cam_vertical = 0;
	player->underwater = 0;
	player->died = 0;
	player->invulnerable = 0;
}

int player_spawn(Player *player, const PlayerAssets *assets,
	const PlayerWorld *world)
{
	int found = player_find_start(world, &player->start_x,
		&player->start_y);

	player->mode = PLAYER_MODE_NORMAL;
	player->hidden = 0;
	player->reveal = 0;
	player_place(player, player->start_x, player->start_y, 0);
	player_camera(player, assets, world, 1);
	return found;
}

/* FUN_004e930c: launch the duck upwards. */
static void player_launch(Player *player, int speed, int push)
{
	player->vy = -speed;
	player->vx += push;
	player->on_slope = 0;
	player->anim_override = PLAYER_ANIM_NONE;
	player->state = PLAYER_STATE_JUMP;
	player->jump_latched = 1;
	player->fast_jump = 1;
	player->vy_carry = 0;
}

/* FUN_004c8434: the duck's collision box in quarter pixels, inclusive. */
void player_hit_box(const Player *player, const PlayerAssets *assets,
	int *left, int *top, int *right, int *bottom)
{
	const PlayerFrame *hit = state_frame(player, assets, player->state);

	*left = player->x - hit->hit_width * 2;
	*top = player->y - hit->hit_height * 4;
	*right = *left + (hit->hit_width - 1) * 4;
	*bottom = player->y - 4;
}

/* Message 5 of FUN_004e99d0: bounce off an enemy's head. */
void player_bounce(Player *player, int extra)
{
	player_launch(player, ABS(player->vy / 2) + player->profile.spring +
		extra, 0);
}

/* Message 6 of FUN_004e99d0 and event 4 of FUN_004d8158: lose a hit unless
   the duck is still blinking from the previous one. */
int player_hurt(Player *player)
{
	if (player->invulnerable != 0) {
		return 0;
	}
	player->health--;
	if (player->health < 0) {
		player->died = 1;
	}
	player->invulnerable = (uint16_t)((player->profile.invulnerable_ticks &
		~1) + (player->invulnerable & 1));
	return 1;
}

/* FUN_004e93fc: look for a slope cell under the movement and record its
 * geometry. The mixed pixel/quarter-pixel units match the original. */
static void slope_detect(Player *player, const PlayerWorld *world)
{
	int ax = player->x >> 2;
	int ay = ((player->y + 2) >> 2) - 1;
	int bx = (player->x + player->vx) >> 2;
	int by = ((player->y + player->vy + 2) >> 2) - 1;
	int col0 = ax / PLAYER_CELL_WIDTH;
	int col1 = bx / PLAYER_CELL_WIDTH;
	int row0 = ay / PLAYER_CELL_HEIGHT;
	int row1 = by / PLAYER_CELL_HEIGHT;
	int found = 0;
	int fx = 0;
	int fy = 0;
	int col;
	int row;
	int n;
	int up;
	int step_left = 0;
	int step_right = 0;
	int edge_left = 0;
	int edge_right = 0;
	int cols_a = 1;
	int cols_b = 1;
	int rows_a = 1;
	int rows_b = 1;
	int kind;
	int i;

	if (col1 < col0) {
		int swap = col0;
		col0 = col1;
		col1 = swap;
	}
	for (col = col0; col <= col1; col++) {
		for (row = row0; row <= row1; row++) {
			uint8_t flags = player_cell_flags(world, col, row);
			if (flags > 0x7f) {
				fx = col;
				fy = row;
				found = flags;
			}
		}
	}
	if (found == 0) {
		return;
	}
	player->slope_dir = (found & 1) ? 1 : -1;
	kind = (found >> 1) & 7;
	if (kind == 1) rows_a = 2;
	else if (kind == 2) rows_b = 2;
	else if (kind == 3) cols_b = 2;
	else if (kind == 4) cols_a = 2;
	player->slope_cols = cols_a * cols_b;
	player->slope_rows = rows_a * rows_b;
	player->slope_x0 = (rows_a == 2) * 20 * player->slope_dir +
		(fx * PLAYER_CELL_WIDTH + 10) * 4 -
		(rows_b == 2) * 20 * player->slope_dir + 2;
	player->slope_y0 = (cols_b == 2) * 14 +
		(fy * PLAYER_CELL_HEIGHT + 7) * 4 - (cols_a == 2) * 14 - 2;
	up = player->slope_dir == 1;

	n = 0;
	while (player_cell_flags(world, fx + player->slope_cols * n,
			fy + player->slope_dir * player->slope_rows * n) == found) {
		n--;
	}
	if (rows_a == 2) step_left = -(1 - up);
	if (rows_b == 2) step_left = up;
	player->slope_left_y = (fy + player->slope_dir * player->slope_rows * n +
		up) * 0x38 + step_left * 0x38;
	if (cols_b == 2) edge_left = 1 - up;
	if (cols_a == 2) edge_left = up;
	player->slope_left = (fx + player->slope_cols * n + 1) *
		PLAYER_CELL_WIDTH - 10 + edge_left * PLAYER_CELL_WIDTH;
	for (i = -1; i <= 1; i++) {
		player->slope_left_flags[i + 1] = player_cell_flags(world,
			player->slope_left / PLAYER_CELL_WIDTH,
			player->slope_left_y / 0x38 + i);
	}

	n = 0;
	while (player_cell_flags(world, fx + player->slope_cols * n,
			fy + player->slope_dir * player->slope_rows * n) == found) {
		n++;
	}
	if (rows_a == 2) step_right = -up;
	if (rows_b == 2) step_right = 1 - up;
	player->slope_right_y = (fy + (player->slope_rows * n - 1) *
		player->slope_dir + up) * 0x38 + step_right * 0x38;
	if (cols_b == 2) edge_right = up;
	if (cols_a == 2) edge_right = 1 - up;
	player->slope_right = (fx + player->slope_cols * n - 1) *
		PLAYER_CELL_WIDTH + 0x1d - edge_right * PLAYER_CELL_WIDTH;
	for (i = -1; i <= 1; i++) {
		player->slope_right_flags[i + 1] = player_cell_flags(world,
			player->slope_right / PLAYER_CELL_WIDTH,
			player->slope_right_y / 0x38 + i);
	}

	player->on_slope = 1;
	if (player->prev_state < 2) {
		player->anim_override = PLAYER_ANIM_NONE;
		player->state = PLAYER_STATE_WALK;
	}
}

static void ground_control(Player *player, const PlayerWorld *world)
{
	const PlayerProfile *profile = &player->profile;
	int px = (player->x + 2) >> 2;
	int maxv;
	int half;
	int friction;
	int k;

	player->anim_override = PLAYER_ANIM_NONE;
	player->fast_jump = (uint8_t)((ABS(player->vx) > 3) | player->in.acc);
	maxv = profile->sprint_bonus * player->in.acc + profile->max_speed;
	if (player->state == PLAYER_STATE_WATER) {
		maxv = (maxv + 1 - player->in.acc) / 3;
	}
	if (player->underwater) {
		maxv /= 3;
	}
	if (maxv < 1) {
		maxv = 1;
	}
	half = maxv >> 1;
	friction = (!player->slippery || player->state > 1) ?
		profile->ground_friction : profile->ground_friction / 2;
	if (player->vx > 0) {
		if (player->vx < maxv * 3) {
			if (player->vx < half) player->cap_pos = 0;
		} else {
			player->cap_pos = 1;
		}
		player->vx -= friction;
		if (player->vx < 0) player->vx = 0;
		if (player->vx == 0 && player->state == PLAYER_STATE_WALK) {
			player->state = PLAYER_STATE_STAND;
		}
		if (!player->in.right && player->slippery) player->anim_override = 0;
	}
	if (player->vx < 0) {
		if (-player->vx < maxv * 3) {
			if (-player->vx < half) player->cap_neg = 0;
		} else {
			player->cap_neg = 1;
		}
		player->vx += friction;
		if (player->vx > 0) player->vx = 0;
		if (player->vx == 0 && player->state == PLAYER_STATE_WALK) {
			player->state = PLAYER_STATE_STAND;
		}
		if (!player->in.left && player->slippery) player->anim_override = 0;
	}
	if (player->in.left && !player->in.right) {
		player->facing = 0;
		if (!player->cap_neg) {
			k = player->on_slope && player->slope_dir == 1 &&
				player->slope_rows == 2 && px > player->slope_left + 10 &&
				px < player->slope_right - 10;
			player->vx -= profile->ground_accel - k * 3 * player->slope_dir;
			if (player->vx < -maxv) player->vx = -maxv;
		}
		if (player->state == PLAYER_STATE_STAND) {
			player->state = PLAYER_STATE_WALK;
			player->anim_override = PLAYER_ANIM_NONE;
		}
	}
	if (player->in.right && !player->in.left) {
		player->facing = 1;
		if (!player->cap_pos) {
			k = player->on_slope && player->slope_dir == -1 &&
				player->slope_rows == 2 && px > player->slope_left + 10 &&
				px < player->slope_right - 10;
			player->vx += profile->ground_accel - k * 3;
			if (player->vx > maxv) player->vx = maxv;
		}
		if (player->state == PLAYER_STATE_STAND) {
			player->state = PLAYER_STATE_WALK;
			player->anim_override = PLAYER_ANIM_NONE;
		}
	}
	if (player->in.down) {
		int cx = (player->x + 2) / 0x50;
		int cy = player->y / 0x38;
		uint8_t marker = player_cell_type(world, cx, cy - 2);

		if (marker == PLAYER_CELL_DIVE_A || marker == PLAYER_CELL_DIVE_B) {
			player->mode = PLAYER_MODE_DIVE;
			player->hidden = 1;
			player->mode_arg = (uint16_t)(player_cell_type(world, cx, cy - 3) +
				(player_cell_type(world, cx, cy - 4) << 4) + (marker << 8));
			player->mode_timer = 0;
			player->vy = 0;
			player->in.jump = 0;
		}
	}
}

static void air_control(Player *player)
{
	const PlayerProfile *profile = &player->profile;
	int maxv = profile->sprint_bonus * player->in.acc + profile->max_speed;
	int half;

	if (player->underwater) {
		maxv /= 3;
	}
	if (maxv < 1) {
		maxv = 1;
	}
	half = maxv >> 1;
	if (player->vx > 0) {
		if (player->vx < maxv * 8) {
			if (player->vx < half) player->cap_pos = 0;
		} else {
			player->cap_pos = 1;
		}
		player->vx -= profile->air_friction;
		if (player->vx < 0) player->vx = 0;
	}
	if (player->vx < 0) {
		if (-player->vx < maxv * 8) {
			if (-player->vx < half) player->cap_neg = 0;
		} else {
			player->cap_neg = 1;
		}
		player->vx += profile->air_friction;
		if (player->vx > 0) player->vx = 0;
	}
	if (player->in.left && !player->in.right) {
		player->facing = 0;
		if (!player->cap_neg) {
			player->vx -= profile->air_accel;
			if (player->vx < -maxv) player->vx = -maxv;
		}
	}
	if (player->in.right && !player->in.left) {
		player->facing = 1;
		if (!player->cap_pos) {
			player->vx += profile->air_accel;
			if (player->vx > maxv) player->vx = maxv;
		}
	}
}

static void read_input(Player *player, const PlayerAssets *assets,
	const PlayerWorld *world, const PlayerInput *input)
{
	const PlayerProfile *profile = &player->profile;
	int grounded;

	player->in = *input;
	if (player->mode != PLAYER_MODE_NORMAL) {
		memset(&player->in, 0, sizeof(player->in));
	}
	player->prev_facing = player->facing;
	grounded = player->state < 2 || player->state == PLAYER_STATE_WATER ||
		player->state == PLAYER_STATE_WATER + 1;
	if (grounded) {
		ground_control(player, world);
	} else {
		air_control(player);
	}
	if (player->facing != player->prev_facing &&
		player->state != PLAYER_STATE_WATER) {
		player->anim_override = PLAYER_ANIM_TURN;
		player->timer[PLAYER_ANIM_TURN] =
			assets->anims[PLAYER_ANIM_TURN].frames[0].duration;
	}
	if (!player->in.jump) {
		player->jump_latched = 0;
	} else if ((player->state < 2 || player->state == PLAYER_STATE_WATER ||
			player->underwater) && !player->jump_latched) {
		player->anim_override = PLAYER_ANIM_NONE;
		player->vy = -(ABS(profile->jump_run_bonus * player->vx) / 256 +
			profile->jump_speed);
		if (player->on_slope && player->vx != 0) {
			int along = player->vx * player->slope_dir;

			player->vy += along / 7;
			if (player->vx > 0) {
				player->vx += along / 8;
			} else {
				player->vx -= along / 8;
			}
		}
		if (player->underwater) {
			player->vy = player->vy * 4 / 5;
			player->fast_jump = 0;
		}
		player->on_slope = 0;
		player->state = PLAYER_STATE_JUMP;
		player->jump_latched = 1;
	}
}

static void handle_cell_type(Player *player, const PlayerWorld *world,
	int col, int row)
{
	uint8_t type = player_cell_type(world, col, row);

	if (type == PLAYER_CELL_BOUNCE) {
		if (player->vy > 0) player->vy = -4;
	} else if (type == PLAYER_CELL_DEATH) {
		player->died = 1;
	} else if (type == PLAYER_CELL_UNDERWATER) {
		if (player_cell_type(world, col, row - 1) == 1) {
			player->underwater = 0;
		} else {
			player->underwater = 1;
			player->water_level = row * 0x38 - 0x1c;
		}
	}
}

/* Follow the slope surface, or leave the slope at either end. */
static void slope_follow(Player *player, const PlayerWorld *world,
	int *floor_hit, int *wall_hit)
{
	int surface = player->slope_dir * player->slope_rows * PLAYER_CELL_HEIGHT *
		(player->x - player->slope_x0) /
		(player->slope_cols * PLAYER_CELL_WIDTH) + player->slope_y0;
	int airborne = player->state == PLAYER_STATE_JUMP ||
		player->state == PLAYER_STATE_FALL;
	int push = 0;
	int px = (player->x + 2) >> 2;

	if (surface <= player->y + player->vy || !airborne) {
		player->vy = 0;
		player->vy_carry = 0;
		push = ((player->slippery && !player->in.left && !player->in.right) +
			player->profile.slope_push) * player->slope_dir;
		player->state = PLAYER_STATE_WALK;
		player->y = surface;
	}
	airborne = player->state == PLAYER_STATE_JUMP ||
		player->state == PLAYER_STATE_FALL;
	if (px < player->slope_left + 10 &&
		(player->slope_left_y <= player->y + player->vy || !airborne)) {
		if (!(player->slope_left_flags[1] & 0x80) &&
			!(player->slope_left_flags[2] & 0x80)) {
			if (player->slope_left_flags[1] == 0 &&
				player->slope_left_flags[2] == 0) {
				player->on_slope = 0;
				player->state = PLAYER_STATE_FALL;
				player->y = surface;
			} else {
				player->y = player->slope_left_y;
				player->state = player->vx == 0 ?
					PLAYER_STATE_STAND : PLAYER_STATE_WALK;
			}
			player->vy = 0;
			player->vy_carry = 0;
			push = 0;
		} else {
			player->on_slope = 0;
			slope_detect(player, world);
		}
	}
	airborne = player->state == PLAYER_STATE_JUMP ||
		player->state == PLAYER_STATE_FALL;
	if (player->slope_right - 10 < px &&
		(player->slope_right_y <= player->y + player->vy || !airborne)) {
		if (!(player->slope_right_flags[1] & 0x80) &&
			!(player->slope_right_flags[2] & 0x80)) {
			if (player->slope_right_flags[1] == 0 &&
				player->slope_right_flags[2] == 0) {
				player->on_slope = 0;
				player->state = PLAYER_STATE_FALL;
				player->y = surface;
			} else {
				player->y = player->slope_right_y;
				player->state = player->vx == 0 ?
					PLAYER_STATE_STAND : PLAYER_STATE_WALK;
			}
			player->vy = 0;
			player->vy_carry = 0;
			push = 0;
		} else {
			player->on_slope = 0;
			slope_detect(player, world);
		}
	}
	player->vx += push;
	player->x -= push;
	px = (player->x + 2) >> 2;
	if (px < player->slope_left || player->slope_right < px) {
		player->on_slope = 0;
	}
	if (player->on_slope) {
		*floor_hit = 0;
		*wall_hit = 0;
	}
}

/* FUN_004d03cc: find the other end of a dive and restart there. */
static void dive_warp(Player *player, const PlayerAssets *assets,
	const PlayerWorld *world)
{
	uint8_t channel = (uint8_t)(player->mode_arg & 0x0f);
	uint8_t target = (uint8_t)((player->mode_arg >> 8) ^ 2);
	int x;
	int y;

	for (x = world->anim->columns; x < LEVEL_MAX_COLUMNS; x++) {
		for (y = 3; y < LEVEL_MAX_ROWS; y++) {
			uint8_t type = player_cell_type(world, x, y);

			if ((type == target || type == PLAYER_CELL_DIVE_EXIT) &&
				player_cell_type(world, x, y - 1) == channel) {
				int half = player_cell_type(world, x + 1, y) == type;

				player->mode = PLAYER_MODE_EMERGE;
				player->mode_arg = 0;
				player->mode_timer = 0;
				player_place(player, x, y + 1, half);
				player_camera(player, assets, world, 1);
				return;
			}
		}
	}
	player->mode = PLAYER_MODE_NORMAL;
	player->hidden = 0;
}

/* The dive/emerge part of the object callback (FUN_004d8158, -1). */
static void sequence_step(Player *player, const PlayerAssets *assets,
	const PlayerWorld *world)
{
	int base_y = (player->y >> 2) - 27;

	if (player->mode == PLAYER_MODE_DIVE) {
		int depth = player->mode_timer >= 24 ? player->mode_timer - 14 : 0;

		if (player->cam_y + 0xc0 < base_y + depth) {
			dive_warp(player, assets, world);
		} else {
			player->mode_timer++;
		}
	} else if (player->mode == PLAYER_MODE_EMERGE) {
		int rise = (player->cam_y + PLAYER_VIEW_HEIGHT - base_y) -
			player->mode_timer * 4;

		if (rise < 7) {
			player_launch(player, 25, 0);
			player->mode = PLAYER_MODE_NORMAL;
			player->hidden = 0;
			player->mode_arg = 0;
			player->mode_timer = 0;
		} else {
			player->mode_timer++;
		}
	}
}

/* FUN_004e99d0. Enemies and pickups are handled by objects_interact before
   this runs; platforms and springs are not simulated yet. */
void player_update(Player *player, const PlayerAssets *assets,
	const PlayerWorld *world, const PlayerInput *input)
{
	const PlayerProfile *profile = &player->profile;
	const PlayerFrame *hit;
	int vy_raw;
	int max_fall;
	int hw;
	int hh;
	int cx, cy, nx, ny;
	int l0, r0, t0, b0, l1, r1, t1, b1;
	int moved_h = 0;
	int moved_down = 0;
	int wall_hit = 0;
	int floor_hit = 0;
	int floor_left = 0;
	int floor_right = 0;
	int ceiling_hit = 0;
	int mask = 0;
	int nudge = 0;
	int col;
	int row;

	player->tick++;
	player->frame_counter++;
	player->slippery = (uint8_t)(player->slippery_level ||
		(player->on_slope && player->slope_rows == 2));
	if (player->vx >= 0) player->cap_neg = 0;
	if (player->vx < 1) player->cap_pos = 0;
	if (profile->input_period > 0 &&
		player->tick % profile->input_period == 0) {
		read_input(player, assets, world, input);
	}

	player->vy += player->vy_carry;
	vy_raw = player->vy;
	player->prev_state = player->state;
	max_fall = profile->max_fall;
	if (player->underwater) {
		max_fall /= 3;
		if (player->vy > 0) {
			max_fall >>= 3;
			player->vy--;
		}
	}
	if (player->vy > max_fall) {
		player->vy = max_fall;
	} else if (player->vy < -max_fall) {
		player->vy = -max_fall;
	}
	player->vy_carry = vy_raw - player->vy;
	hit = state_frame(player, assets, player->state);
	hw = hit->hit_width;
	hh = hit->hit_height;
	if (player->underwater && player->y + player->vy < player->water_level) {
		player->underwater = 0;
	}
	if (player->vy > 0) {
		if (profile->gravity < player->vy) {
			player->anim_override = PLAYER_ANIM_NONE;
		}
		if (player->state == PLAYER_STATE_JUMP) {
			player->anim_override = PLAYER_ANIM_JUMP_TO_FALL;
			player->timer[PLAYER_ANIM_JUMP_TO_FALL] =
				assets->anims[PLAYER_ANIM_JUMP_TO_FALL].frames[0].duration;
		}
		player->state = PLAYER_STATE_FALL;
	}
	player->vy += profile->gravity + (!player->in.jump &&
		!player->fast_jump && player->state == PLAYER_STATE_JUMP);

	cx = (player->x + 2) >> 2;
	cy = (player->y + 2) >> 2;
	nx = (player->x + player->vx + 2) >> 2;
	ny = (player->y + player->vy + 2) >> 2;
	l0 = (cx - (hw >> 1)) / PLAYER_CELL_WIDTH;
	r0 = ((hw >> 1) + cx - 1) / PLAYER_CELL_WIDTH;
	t0 = (cy - hh) / PLAYER_CELL_HEIGHT;
	b0 = (cy - 1) / PLAYER_CELL_HEIGHT;
	l1 = (nx - (hw >> 1)) / PLAYER_CELL_WIDTH;
	r1 = ((hw >> 1) + nx - 1) / PLAYER_CELL_WIDTH;
	t1 = (ny - hh) / PLAYER_CELL_HEIGHT;
	b1 = (ny - 1) / PLAYER_CELL_HEIGHT;

	/* Walls */
	if (l1 != l0 || r1 != r0) {
		int wall_col;

		moved_h = 1;
		if (player->vx < 0) {
			mask = 8;
			wall_col = l1;
		} else {
			mask = 2;
			wall_col = r1;
		}
		for (row = t0; row <= b0; row++) {
			uint8_t flags = player_cell_flags(world, wall_col, row);
			if (flags < 0x10 && (flags & mask) == mask) {
				wall_hit = 1;
			}
		}
		if (wall_hit) {
			if (l1 != l0 && player->vx < 0) {
				player->x = ((l1 + 1) * PLAYER_CELL_WIDTH + (hw >> 1)) * 4;
			}
			if (r1 != r0 && player->vx > 0) {
				player->x = (r1 * PLAYER_CELL_WIDTH - (hw >> 1)) * 4;
			}
			cx = (player->x + 2) >> 2;
			nx = (player->x + player->vx + 2) >> 2;
			l0 = (cx - (hw >> 1)) / PLAYER_CELL_WIDTH;
			r0 = ((hw >> 1) + cx - 1) / PLAYER_CELL_WIDTH;
			l1 = (nx - (hw >> 1)) / PLAYER_CELL_WIDTH;
			r1 = ((hw >> 1) + nx - 1) / PLAYER_CELL_WIDTH;
		}
	}

	/* Special cells around the duck */
	for (col = l0; col <= r0; col++) {
		if (player->vy < 0 &&
			player_cell_type(world, col, t0) == PLAYER_CELL_DEATH) {
			player->died = 1;
		}
		handle_cell_type(player, world, col, b0);
	}

	/* Floor and water */
	if (b0 < b1) {
		moved_down = 1;
		for (col = l0; col <= r0; col++) {
			uint8_t flags = player_cell_flags(world, col, b1);
			int solid;

			if (player_cell_type(world, col, b1) ==
					PLAYER_CELL_WATER_SURFACE ||
				player_cell_type(world, col, b1 + 1) == PLAYER_CELL_WATER) {
				player->anim_override = PLAYER_ANIM_NONE;
				player->state = PLAYER_STATE_WATER;
			}
			solid = flags < 0x10 && (flags & 1);
			floor_hit |= solid;
			if (col == l0) floor_left = solid;
			if (col == r0) floor_right = solid;
		}
		if (floor_hit) {
			player->y = b1 * 0x38;
			if (!wall_hit) {
				/* Slide off when only the very edge is supported. */
				if (floor_right && !floor_left &&
					((hw >> 1) + cx - 1) % PLAYER_CELL_WIDTH <=
						profile->edge_tolerance) {
					nudge = -2;
				}
				if (floor_left && !floor_right &&
					PLAYER_CELL_WIDTH - 1 - profile->edge_tolerance <=
						(cx - (hw >> 1)) % PLAYER_CELL_WIDTH) {
					nudge = 2;
				}
			}
		}
	}

	/* Diagonal corner */
	if (moved_h && !wall_hit && moved_down && !floor_hit) {
		int corner_row = player->vy < 0 ? t1 : b1;
		int corner_col = player->vx < 1 ? l1 : r1;
		uint8_t flags = player_cell_flags(world, corner_col, corner_row);

		if (flags < 0x10) {
			wall_hit = (flags & mask) == mask;
			floor_hit = (flags & 1) == 1;
		}
	}

	/* Ceiling */
	if (t1 < t0) {
		int first = wall_hit ? l0 : l1;
		int last = wall_hit ? r0 : r1;

		for (col = first; col <= last; col++) {
			uint8_t flags = player_cell_flags(world, col, t1);
			if (flags < 0x10 && (flags & 4) == 4) {
				ceiling_hit = 1;
			}
		}
		if (ceiling_hit) {
			player->y = (t1 * PLAYER_CELL_HEIGHT + PLAYER_CELL_HEIGHT + hh) * 4;
			player->vy = 0;
			player->vy_carry = 0;
		}
	}

	/* Slopes */
	if (!player->on_slope && (-profile->jump_speed) / 2 <= player->vy) {
		slope_detect(player, world);
	}
	if (player->on_slope) {
		slope_follow(player, world, &floor_hit, &wall_hit);
	}

	if (floor_hit) {
		player->vy = 0;
		player->vy_carry = 0;
		if (player->state != PLAYER_STATE_WATER) {
			player->state = player->vx == 0 ?
				PLAYER_STATE_STAND : PLAYER_STATE_WALK;
		}
	}
	if (ceiling_hit) {
		player->vy = 0;
		player->vy_carry = 0;
	}
	if (wall_hit) {
		player->vx = 0;
	}
	if ((player->x >> 2) < (hw >> 1)) {
		player->x = (hw >> 1) * 4;
		player->vx = 0;
	}
	if (world->width * PLAYER_CELL_WIDTH - 4 < (player->x >> 2)) {
		player->x = (world->width * PLAYER_CELL_WIDTH - 4) * 4;
		player->vx = 0;
	}
	if (player->mode == PLAYER_MODE_NORMAL) {
		player->x += player->vx;
		player->y += player->vy;
	}
	player->vx += nudge;
	hit = state_frame(player, assets, player->state);
	if ((player->x >> 2) < world->anim->columns * PLAYER_CELL_WIDTH +
			(hit->hit_width >> 1)) {
		player->x = (world->anim->columns * PLAYER_CELL_WIDTH +
			(hit->hit_width >> 1)) * 4;
		player->vx = 0;
	}
	if (player->y < hit->hit_height * 4) {
		player->y = hit->hit_height * 4;
		player->vy = 0;
		player->vy_carry = 0;
		player->anim_override = PLAYER_ANIM_NONE;
		player->state = PLAYER_STATE_FALL;
	}

	if (player->died) {
		/* The death sequence and lives are not implemented yet. */
		player->mode = PLAYER_MODE_NORMAL;
		player->hidden = 0;
		player->health = player->max_health;
		player->restarted = 1;
		player_place(player, player->start_x, player->start_y, 0);
		player_camera(player, assets, world, 1);
		return;
	}
	sequence_step(player, assets, world);
}

/* FUN_004e8c10: follow the duck with the camera. */
void player_camera(Player *player, const PlayerAssets *assets,
	const PlayerWorld *world, int reset)
{
	const PlayerProfile *profile = &player->profile;
	const PlayerFrame *frame = state_frame(player, assets, player->state);
	int px = (player->x + 2) >> 2;
	int py = ((player->y + 2) >> 2) - (frame->height >> 1) + frame->y_offset;
	int half = profile->cam_vertical / 2;
	int soft;
	int hard;
	int limit;

	if (reset) {
		player->cam_x = px - (world->anim->columns + 8) * PLAYER_CELL_WIDTH;
		player->cam_y = py - frame->height - 90;
	}
	if (px < player->cam_x + profile->cam_margin_x) {
		player->cam_x = px - profile->cam_margin_x;
	}
	if (player->cam_x + PLAYER_VIEW_WIDTH - profile->cam_margin_x < px) {
		player->cam_x = px - PLAYER_VIEW_WIDTH + profile->cam_margin_x;
	}
	if (py < player->cam_y + profile->cam_margin_top) {
		player->cam_y = py - profile->cam_margin_top;
	}
	if (player->cam_y + PLAYER_VIEW_HEIGHT - profile->cam_margin_bottom < py) {
		player->cam_y = py - PLAYER_VIEW_HEIGHT + profile->cam_margin_bottom;
	}
	soft = player->cam_y;
	if (py < profile->cam_margin_top + soft + half) {
		soft = py - profile->cam_margin_top - half;
	}
	if (soft + PLAYER_VIEW_HEIGHT - profile->cam_margin_bottom - half < py) {
		soft = py - PLAYER_VIEW_HEIGHT + profile->cam_margin_bottom + half;
	}
	hard = player->cam_y;
	if (py < profile->cam_margin_top + hard + profile->cam_vertical) {
		hard = py - profile->cam_margin_top - profile->cam_vertical;
	}
	if (hard + PLAYER_VIEW_HEIGHT - profile->cam_margin_bottom -
			profile->cam_vertical < py) {
		hard = py - PLAYER_VIEW_HEIGHT + profile->cam_margin_bottom +
			profile->cam_vertical;
	}
	player->cam_dy = SIGN(soft - player->cam_y) + SIGN(hard - player->cam_y);
	player->cam_x += player->look_ahead;
	player->cam_y += player->cam_dy;
	if (player->facing == player->prev_facing) {
		if (player->facing == 0) {
			if (-profile->look_ahead < player->look_ahead) player->look_ahead--;
		} else if (player->look_ahead < profile->look_ahead) {
			player->look_ahead++;
		}
	}
	limit = world->anim->columns * PLAYER_CELL_WIDTH;
	if (player->cam_x < limit) player->cam_x = limit;
	if (player->cam_y < 0) player->cam_y = 0;
	limit = (world->width - 1) * PLAYER_CELL_WIDTH - PLAYER_VIEW_WIDTH;
	if (player->cam_x > limit) player->cam_x = limit;
	limit = world->height * PLAYER_CELL_HEIGHT - PLAYER_VIEW_HEIGHT;
	if (player->cam_y > limit) player->cam_y = limit;
}

/* The animation half of FUN_004ec0b4. */
void player_animate(Player *player, const PlayerAssets *assets)
{
	int anim;
	int speed = ABS(player->vx);

	player->visible = 0;
	if (player->hidden && !player->reveal) {
		return;
	}
	/* FUN_004ec0b4 skips odd ticks of the blink timer entirely. */
	if (player->invulnerable > 0) {
		player->invulnerable--;
		if (player->invulnerable & 1) {
			return;
		}
	}
	player->reveal = 0;
	anim = player->state;
	if (anim == PLAYER_STATE_WALK) {
		if (speed < 2) {
			anim = PLAYER_ANIM_STAND;
		} else if (player->profile.run_threshold < speed) {
			anim = PLAYER_ANIM_RUN;
		}
	}
	if (anim == PLAYER_STATE_WATER) {
		if (player->anim_override == 0) {
			player->anim_override = PLAYER_ANIM_NONE;
		}
		if (speed < 2) {
			anim = PLAYER_ANIM_FLOAT;
		}
	}
	if (player->anim_override < PLAYER_ANIM_COUNT &&
		assets->anims[player->anim_override].count > 0) {
		anim = player->anim_override;
	}
	player->timer[anim]--;
	if (player->timer[anim] == 0) {
		player->frame[anim]++;
		if (player->frame[anim] >= assets->anims[anim].count) {
			player->frame[anim] = 0;
		}
		player->timer[anim] =
			assets->anims[anim].frames[player->frame[anim]].duration;
		player->anim_override = PLAYER_ANIM_NONE;
	}
	player->draw_anim = (uint8_t)anim;
	player->visible = 1;
}

static void blit_image(uint8_t *pixels, int pitch, int width, int height,
	const PlayerImage *image, int left, int top, int mirror)
{
	int row;
	int col;

	for (row = 0; row < image->height; row++) {
		int y = top + row;
		const uint8_t *source = image->pixels + row * image->width;

		if (y < 0 || y >= height) {
			continue;
		}
		for (col = 0; col < image->width; col++) {
			int x = left + col;
			uint8_t color = source[mirror ? image->width - 1 - col : col];

			if (x >= 0 && x < width && color != 0) {
				pixels[y * pitch + x] = color;
			}
		}
	}
}

static void draw_dive_image(const PlayerAssets *assets, int which,
	uint8_t *pixels, int pitch, int width, int height, int x, int y)
{
	blit_image(pixels, pitch, width, height,
		&assets->images[assets->dive_images[which]], x, y, 0);
}

void player_draw(const Player *player, const PlayerAssets *assets,
	uint8_t *pixels, int pitch, int width, int height, int cam_x, int cam_y)
{
	int base_x = (player->x >> 2) - 10 - cam_x;
	int base_y = (player->y >> 2) - 27 - cam_y;
	int bubbles = (player->frame_counter & 1) ?
		PLAYER_DIVE_BUBBLES_B : PLAYER_DIVE_BUBBLES_A;
	int t = player->mode_timer;

	if (player->visible) {
		const PlayerAnimation *animation = &assets->anims[player->draw_anim];
		const PlayerFrame *frame = &animation->frames[
			player->frame[player->draw_anim]];
		int left = ((player->x + 2) >> 2) - (frame->width >> 1);
		int top = ((player->y + 2) >> 2) - frame->height + frame->y_offset;

		/* The art faces left; FUN_004c2dec mirrors it. */
		blit_image(pixels, pitch, width, height,
			&assets->images[frame->image], left - cam_x, top - cam_y,
			(player->facing ^ frame->flip) == 0);
	}
	if (player->mode == PLAYER_MODE_DIVE) {
		if (t < 6) {
			draw_dive_image(assets, PLAYER_DIVE_DUCK, pixels, pitch, width,
				height, base_x, base_y + 3);
		} else if (t < 12) {
			draw_dive_image(assets, PLAYER_DIVE_1, pixels, pitch, width,
				height, base_x, base_y + 3);
		} else if (t < 18) {
			draw_dive_image(assets, PLAYER_DIVE_2, pixels, pitch, width,
				height, base_x, base_y + 3);
		} else if (t < 24) {
			draw_dive_image(assets, PLAYER_DIVE_3, pixels, pitch, width,
				height, base_x, base_y + 3);
		} else {
			int spread = t - 22 > 8 ? 8 : t - 22;
			int depth = t - 14;

			draw_dive_image(assets, PLAYER_DIVE_TOP, pixels, pitch, width,
				height, base_x, base_y + depth);
			draw_dive_image(assets, PLAYER_DIVE_MIDDLE, pixels, pitch, width,
				height, base_x, base_y + depth + spread);
			draw_dive_image(assets, PLAYER_DIVE_BOTTOM, pixels, pitch, width,
				height, base_x, base_y + depth + spread * 2);
			draw_dive_image(assets, bubbles, pixels, pitch, width, height,
				base_x, depth < 32 ? base_y + 0x21 : base_y + 2 + depth);
		}
	} else if (player->mode == PLAYER_MODE_EMERGE) {
		int rise = (cam_y + PLAYER_VIEW_HEIGHT - (base_y + cam_y)) - t * 4;

		draw_dive_image(assets, PLAYER_DIVE_DUCK, pixels, pitch, width,
			height, base_x, base_y + rise);
		draw_dive_image(assets, bubbles, pixels, pitch, width, height,
			base_x, rise < 32 ? base_y + 0x21 : base_y + 2 + rise);
	}
}
