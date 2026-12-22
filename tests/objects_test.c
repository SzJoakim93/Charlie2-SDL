#include <assert.h>
#include <string.h>

#include "objects.h"

#define DEATH_VA 0x1000U
#define SPARKLE_VA 0x2000U
#define ENEMY_VA 0x3000U
#define SPIKY_VA 0x4000U
#define GEM_VA 0x5000U

/* The first 0x2c bytes of the duck's profile at 0x4e85fc. */
static const uint8_t PROFILE[PLAYER_PROFILE_ANIM_OFFSET] = {
	0xa0, 0, 0x2d, 0, 0x2d, 0, 0x1e, 0, 4, 0, 3, 0, 3, 0, 2, 0, 3, 0, 2, 0,
	0, 0, 1, 0, 0x17, 0, 0x0c, 0, 8, 0, 0x18, 0, 4, 0, 0x0e, 0, 3, 0, 0x10,
	0, 0x69, 0, 0, 0,
};

static PlayerAssets assets;
static ObjectTemplateSet templates;
static LevelObjects objects;

/* Byte layouts of the enemy at 0x4d1ab4, its death template at 0x4d1a74,
   and the gem at 0x4d0bfc, with the next-template pointers replaced. */
static void put_u32(uint8_t *bytes, uint32_t value)
{
	bytes[0] = (uint8_t)value;
	bytes[1] = (uint8_t)(value >> 8);
	bytes[2] = (uint8_t)(value >> 16);
	bytes[3] = (uint8_t)(value >> 24);
}

static int read_template(void *context, uint32_t va, void *buffer,
	size_t size)
{
	uint8_t *bytes = buffer;

	(void)context;
	assert(size == OBJECT_TEMPLATE_SIZE);
	memset(bytes, 0, size);
	bytes[1] = 20;
	bytes[2] = 14;
	if (va == DEATH_VA) {
		bytes[4] = 1;
		bytes[5] = 2;
		bytes[6] = 0x80;
		bytes[7] = 0xf6;
	} else if (va == SPARKLE_VA) {
		bytes[1] = 14;
		bytes[2] = 14;
	} else if (va == ENEMY_VA || va == SPIKY_VA) {
		bytes[5] = 1;
		bytes[0x23] = OBJECT_MSG_HURT;
		if (va == ENEMY_VA) {
			bytes[0x29] = OBJECT_MSG_BOUNCE;
			put_u32(bytes + 0x2b, DEATH_VA);
		} else {
			bytes[0x29] = OBJECT_MSG_HURT;
		}
		bytes[0x3d] = OBJECT_KIND_ENEMY;
	} else if (va == GEM_VA) {
		bytes[1] = 14;
		bytes[2] = 14;
		put_u32(bytes + 0x25, SPARKLE_VA);
		bytes[0x3d] = OBJECT_KIND_GEM;
	} else {
		return 0;
	}
	return 1;
}

static void setup(Player *player)
{
	int anim;

	memset(&assets, 0, sizeof(assets));
	player_profile_parse(PROFILE, &assets.profile);
	for (anim = 0; anim < PLAYER_ANIM_COUNT; anim++) {
		assets.anims[anim].frames[0].hit_width = 18;
		assets.anims[anim].frames[0].hit_height = 26;
		assets.anims[anim].count = 1;
	}
	memset(&templates, 0, sizeof(templates));
	assert(object_templates_load(&templates, ENEMY_VA, read_template,
		NULL) != NULL);
	assert(object_templates_load(&templates, SPIKY_VA, read_template,
		NULL) != NULL);
	assert(object_templates_load(&templates, GEM_VA, read_template,
		NULL) != NULL);
	assert(object_templates_find(&templates, DEATH_VA) != NULL);
	((ObjectTemplate *)object_templates_find(&templates,
		SPARKLE_VA))->lifetime = 5;
	objects_reset(&objects);
	player_init(player, &assets);
}

static LevelObject *add(uint32_t va)
{
	LevelObject *object = objects_add(&objects,
		object_templates_find(&templates, va), 5, 10, 400, 800);

	assert(object != NULL);
	return object;
}

/* Feet just above the object's box, falling. */
static void drop_on(Player *player, const LevelObject *object)
{
	player->x = object->x + object->tmpl->box_width * 2;
	player->y = object->y;
	player->vy = 8;
	player->state = PLAYER_STATE_FALL;
}

/* Standing next to the object, overlapping its left edge. */
static void walk_into(Player *player, const LevelObject *object)
{
	player->x = object->x - 20;
	player->y = object->y + object->tmpl->box_height * 4;
	player->vy = 0;
	player->state = PLAYER_STATE_STAND;
}

static void test_stomp_kills_enemy(void)
{
	Player player;
	LevelObject *enemy;
	int ticks = 0;

	setup(&player);
	enemy = add(ENEMY_VA);
	drop_on(&player, enemy);
	objects_interact(&objects, &templates, &player, &assets);
	assert(player.vy == -(8 / 2 + assets.profile.spring));
	assert(player.state == PLAYER_STATE_JUMP);
	assert(player.health == PLAYER_START_HEALTH);
	assert(enemy->state == OBJECT_EFFECT);
	assert(enemy->vy == -10);
	assert(objects.score == 100 && objects.combo == 1);

	/* The next enemy in the same jump scores more. */
	enemy = add(ENEMY_VA);
	drop_on(&player, enemy);
	objects_interact(&objects, &templates, &player, &assets);
	assert(objects.score == 100 + 150 && objects.combo == 2);

	/* The dead enemy flies up, falls, and is dropped below the level. */
	enemy = &objects.items[0];
	while (enemy->state == OBJECT_EFFECT && ticks < 1000) {
		objects_update(&objects, 250);
		ticks++;
	}
	assert(enemy->state == OBJECT_GONE);
	assert(ticks > 20 && (enemy->y >> 2) > 250);
}

static void test_side_contact_hurts(void)
{
	Player player;
	LevelObject *enemy;

	setup(&player);
	enemy = add(ENEMY_VA);
	walk_into(&player, enemy);
	objects_interact(&objects, &templates, &player, &assets);
	assert(player.health == PLAYER_START_HEALTH - 1);
	assert(player.invulnerable == (assets.profile.invulnerable_ticks & ~1));
	assert(enemy->state == OBJECT_ACTIVE);
	assert(objects.score == 0);

	/* Blinking protects against the next contact. */
	objects_interact(&objects, &templates, &player, &assets);
	assert(player.health == PLAYER_START_HEALTH - 1);

	player.invulnerable = 0;
	objects_interact(&objects, &templates, &player, &assets);
	player.invulnerable = 0;
	objects_interact(&objects, &templates, &player, &assets);
	assert(player.health < 0 && player.died);
}

static void test_spiky_enemy_hurts_from_above(void)
{
	Player player;
	LevelObject *enemy;

	setup(&player);
	enemy = add(SPIKY_VA);
	drop_on(&player, enemy);
	objects_interact(&objects, &templates, &player, &assets);
	assert(player.health == PLAYER_START_HEALTH - 1);
	assert(enemy->state == OBJECT_ACTIVE);
}

static void test_pickup_on_any_contact(void)
{
	Player player;
	LevelObject *gem;
	LevelObject *dropped;
	int ticks;

	setup(&player);
	gem = add(GEM_VA);
	walk_into(&player, gem);
	objects_interact(&objects, &templates, &player, &assets);
	assert(gem->state == OBJECT_EFFECT);
	assert(gem->tmpl->va == SPARKLE_VA);
	assert(objects.gems == 1 && objects.score == 50);
	assert(player.health == PLAYER_START_HEALTH && player.vy == 0);

	/* The sparkle does not score again and ends with its animation. */
	objects_interact(&objects, &templates, &player, &assets);
	assert(objects.gems == 1);
	for (ticks = 0; ticks < 5; ticks++) {
		assert(gem->state == OBJECT_EFFECT);
		objects_update(&objects, 1000);
	}
	assert(gem->state == OBJECT_GONE);

	dropped = add(GEM_VA);
	drop_on(&player, dropped);
	objects_interact(&objects, &templates, &player, &assets);
	assert(dropped->state == OBJECT_EFFECT && objects.gems == 2);
	assert(player.vy == 8);
}

int main(void)
{
	test_stomp_kills_enemy();
	test_side_contact_hurts();
	test_spiky_enemy_hurts_from_above();
	test_pickup_on_any_contact();
	return 0;
}
