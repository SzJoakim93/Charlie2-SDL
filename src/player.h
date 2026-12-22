#ifndef PLAYER_H
#define PLAYER_H

#include <stddef.h>
#include <stdint.h>

#include "anim.h"
#include "data_file.h"

/* The duck's profile (physics constants and 11 animation pointers). */
#define PLAYER_PROFILE_VA 0x004e85fcU
#define PLAYER_PROFILE_SIZE 0x58
#define PLAYER_PROFILE_ANIM_OFFSET 0x2c

#define PLAYER_ANIM_COUNT 11
#define PLAYER_ANIM_NONE 11          /* "no override" animation index */
#define PLAYER_MAX_FRAMES 32
#define PLAYER_FRAME_RECORD_SIZE 12
#define PLAYER_IMAGE_MAX_WIDTH 28
#define PLAYER_IMAGE_MAX_HEIGHT 29
#define PLAYER_IMAGE_MAX_PIXELS \
	(PLAYER_IMAGE_MAX_WIDTH * PLAYER_IMAGE_MAX_HEIGHT)
#define PLAYER_MAX_IMAGES 40

/* The original main loop runs one game tick every 14 ms (~70 Hz). */
#define PLAYER_TICK_MS 14

#define PLAYER_VIEW_WIDTH 320
#define PLAYER_VIEW_HEIGHT 168
#define PLAYER_CELL_WIDTH 20
#define PLAYER_CELL_HEIGHT 14

/* FUN_004be210: a new game starts with two extra hits. */
#define PLAYER_START_HEALTH 2

/* Movement states (the original byte at 0x622d34). */
enum {
	PLAYER_STATE_STAND = 0,
	PLAYER_STATE_WALK = 1,
	PLAYER_STATE_JUMP = 3,
	PLAYER_STATE_FALL = 5,
	PLAYER_STATE_WATER = 6
};

/* Animation indexes in the profile. */
enum {
	PLAYER_ANIM_STAND = 0,
	PLAYER_ANIM_WALK = 1,
	PLAYER_ANIM_RUN = 2,
	PLAYER_ANIM_JUMP = 3,
	PLAYER_ANIM_JUMP_TO_FALL = 4,
	PLAYER_ANIM_FALL = 5,
	PLAYER_ANIM_SWIM = 6,
	PLAYER_ANIM_FLOAT = 7,
	PLAYER_ANIM_TURN = 8
};

/* Sequence modes (the original byte at 0x622f0c). */
enum {
	PLAYER_MODE_NORMAL = 0,
	PLAYER_MODE_DIVE = 1,
	PLAYER_MODE_EMERGE = 2
};

/* Descriptor byte 7 values that the player reacts to. */
enum {
	PLAYER_CELL_BOUNCE = 0xec,
	PLAYER_CELL_DEATH = 0xf0,
	PLAYER_CELL_DIVE_EXIT = 0xf2,
	PLAYER_CELL_DIVE_A = 0xf4,
	PLAYER_CELL_WATER_SURFACE = 0xf5,
	PLAYER_CELL_DIVE_B = 0xf6,
	PLAYER_CELL_WATER = 0xf7,
	PLAYER_CELL_UNDERWATER = 0xfa,
	PLAYER_CELL_START = 0xff
};

/* Images drawn by the dive and emerge sequences. */
enum {
	PLAYER_DIVE_DUCK,
	PLAYER_DIVE_1,
	PLAYER_DIVE_2,
	PLAYER_DIVE_3,
	PLAYER_DIVE_TOP,
	PLAYER_DIVE_MIDDLE,
	PLAYER_DIVE_BOTTOM,
	PLAYER_DIVE_BUBBLES_A,
	PLAYER_DIVE_BUBBLES_B,
	PLAYER_DIVE_IMAGE_COUNT
};

/* Profile fields, in the order of the 16-bit values at the profile start. */
typedef struct {
	int16_t cam_margin_x;
	int16_t cam_margin_top;
	int16_t cam_margin_bottom;
	int16_t look_ahead;
	int16_t cam_vertical;
	int16_t input_period;
	int16_t ground_accel;
	int16_t ground_friction;
	int16_t air_accel;
	int16_t air_friction;
	int16_t slope_push;
	int16_t gravity;
	int16_t jump_speed;
	int16_t jump_run_bonus;
	int16_t max_speed;
	int16_t max_fall;
	int16_t sprint_bonus;
	int16_t run_threshold;
	int16_t edge_tolerance;
	int16_t spring;
	int16_t invulnerable_ticks;
	int16_t reserved;
} PlayerProfile;

typedef struct {
	uint32_t va;
	uint8_t width;
	uint8_t height;
	uint8_t pixels[PLAYER_IMAGE_MAX_PIXELS];
} PlayerImage;

typedef struct {
	uint8_t duration;
	uint8_t width;
	uint8_t height;
	int8_t y_offset;
	uint8_t hit_width;
	uint8_t hit_height;
	uint8_t flip;                /* xor-ed with the facing to select mirroring */
	int image;                   /* index into PlayerAssets.images */
} PlayerFrame;

typedef struct {
	PlayerFrame frames[PLAYER_MAX_FRAMES];
	int count;
} PlayerAnimation;

typedef struct {
	PlayerProfile profile;
	PlayerAnimation anims[PLAYER_ANIM_COUNT];
	PlayerImage images[PLAYER_MAX_IMAGES];
	int image_count;
	int dive_images[PLAYER_DIVE_IMAGE_COUNT];
} PlayerAssets;

typedef int (*PlayerReadFn)(void *context, uint32_t va, void *buffer,
	size_t size);

typedef struct {
	const DataLevelData *level;
	DataLevelMapView map;
	const AnimTable *anim;
	int width;                   /* map size in cells */
	int height;
} PlayerWorld;

typedef struct {
	uint8_t left;
	uint8_t right;
	uint8_t up;
	uint8_t down;
	uint8_t jump;
	uint8_t acc;                 /* already includes the ReverseAcc option */
} PlayerInput;

typedef struct {
	PlayerProfile profile;       /* working copy; placement edits it */

	/* Positions and velocities are in quarter pixels; (x, y) is the
	 * bottom-centre of the duck. */
	int x;
	int y;
	int vx;
	int vy;
	int vy_carry;
	uint8_t state;
	uint8_t prev_state;
	uint8_t facing;              /* 0 = left, 1 = right */
	uint8_t prev_facing;
	uint16_t tick;

	PlayerInput in;
	uint8_t jump_latched;
	uint8_t fast_jump;
	uint8_t cap_neg;
	uint8_t cap_pos;
	uint8_t slippery_level;
	uint8_t slippery;

	uint8_t anim_override;
	uint8_t frame[PLAYER_ANIM_COUNT];
	uint8_t timer[PLAYER_ANIM_COUNT];
	uint8_t draw_anim;
	uint8_t visible;

	uint8_t on_slope;
	int slope_dir;
	int slope_cols;
	int slope_rows;
	int slope_x0;
	int slope_y0;
	int slope_left;
	int slope_left_y;
	int slope_right;
	int slope_right_y;
	uint8_t slope_left_flags[3];
	uint8_t slope_right_flags[3];

	uint8_t underwater;
	int water_level;

	uint8_t mode;
	uint8_t hidden;
	uint8_t reveal;
	uint16_t mode_arg;
	uint16_t mode_timer;
	uint8_t died;
	uint8_t restarted;           /* set when a death restarted the level */
	uint32_t frame_counter;

	int8_t health;               /* hits left; below 0 the duck dies */
	int8_t max_health;
	uint16_t invulnerable;       /* blink timer after a hit (0x622f04) */

	int start_x;                 /* level start cell */
	int start_y;

	int cam_x;                   /* camera, in pixels */
	int cam_y;
	int look_ahead;
	int cam_dy;
} Player;

void player_profile_parse(const uint8_t bytes[PLAYER_PROFILE_ANIM_OFFSET],
	PlayerProfile *profile);
int player_assets_load(PlayerAssets *assets, PlayerReadFn read,
	void *context);

int player_world_init(PlayerWorld *world, const DataLevelData *level,
	const AnimTable *anim);
uint8_t player_cell_flags(const PlayerWorld *world, int x, int y);
uint8_t player_cell_type(const PlayerWorld *world, int x, int y);
int player_find_start(const PlayerWorld *world, int *cell_x, int *cell_y);

void player_init(Player *player, const PlayerAssets *assets);
void player_place(Player *player, int cell_x, int cell_y, int half_offset);
int player_spawn(Player *player, const PlayerAssets *assets,
	const PlayerWorld *world);
void player_update(Player *player, const PlayerAssets *assets,
	const PlayerWorld *world, const PlayerInput *input);
void player_hit_box(const Player *player, const PlayerAssets *assets,
	int *left, int *top, int *right, int *bottom);
void player_bounce(Player *player, int extra);
int player_hurt(Player *player);
void player_camera(Player *player, const PlayerAssets *assets,
	const PlayerWorld *world, int reset);
void player_animate(Player *player, const PlayerAssets *assets);
void player_draw(const Player *player, const PlayerAssets *assets,
	uint8_t *pixels, int pitch, int width, int height, int cam_x, int cam_y);

#endif /* PLAYER_H */
