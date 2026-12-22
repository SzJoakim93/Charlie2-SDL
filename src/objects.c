#include "objects.h"

#include <string.h>

#define ENEMY_COMBO_MAX 9

static uint32_t read_u32(const uint8_t *bytes)
{
	return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
		((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

void object_template_parse(const uint8_t bytes[OBJECT_TEMPLATE_SIZE],
	uint32_t va, ObjectTemplate *tmpl)
{
	memset(tmpl, 0, sizeof(*tmpl));
	tmpl->va = va;
	tmpl->box_width = bytes[1];
	tmpl->box_height = bytes[2];
	tmpl->accel_x = bytes[3];
	tmpl->accel_y = bytes[4];
	tmpl->accel_period = bytes[5];
	tmpl->start_vx = (int8_t)bytes[6];
	tmpl->start_vy = (int8_t)bytes[7];
	tmpl->side_msg = bytes[0x23];
	tmpl->side_arg = (int8_t)bytes[0x24];
	tmpl->side_next = read_u32(bytes + 0x25);
	tmpl->top_msg = bytes[0x29];
	tmpl->top_arg = (int8_t)bytes[0x2a];
	tmpl->top_next = read_u32(bytes + 0x2b);
	tmpl->kind = bytes[0x3d];
}

const ObjectTemplate *object_templates_find(const ObjectTemplateSet *set,
	uint32_t va)
{
	int index;

	for (index = 0; index < set->count; index++) {
		if (set->items[index].va == va) {
			return &set->items[index];
		}
	}
	return NULL;
}

const ObjectTemplate *object_templates_load(ObjectTemplateSet *set,
	uint32_t va, PlayerReadFn read, void *context)
{
	const ObjectTemplate *found = object_templates_find(set, va);
	uint8_t bytes[OBJECT_TEMPLATE_SIZE];
	ObjectTemplate *tmpl;

	if (found != NULL) {
		return found;
	}
	if (set->count >= OBJECT_TEMPLATE_MAX ||
		!read(context, va, bytes, sizeof(bytes))) {
		return NULL;
	}
	tmpl = &set->items[set->count++];
	object_template_parse(bytes, va, tmpl);
	if (tmpl->side_next >= OBJECT_NEXT_SPAWN_LIMIT &&
		object_templates_load(set, tmpl->side_next, read, context) == NULL) {
		return NULL;
	}
	if (tmpl->top_next >= OBJECT_NEXT_SPAWN_LIMIT &&
		object_templates_load(set, tmpl->top_next, read, context) == NULL) {
		return NULL;
	}
	return tmpl;
}

/* Enemies and pickups: everything that scores when it changes. */
int object_template_is_interactive(const ObjectTemplate *tmpl)
{
	return tmpl != NULL && tmpl->kind != OBJECT_KIND_NONE;
}

/* The overlap test of FUN_004c8488. The duck's box is inclusive and the
   duck's velocity is added to it. A top contact needs the duck to fall
   faster than the object and its feet to stay above the object's middle,
   and only counts when the template has a top record. */
int object_contact(const ObjectTemplate *tmpl, int ox, int oy, int ovy,
	int left, int top, int right, int bottom, int vx, int vy)
{
	if (!(left + vx < ox + (tmpl->box_width - 1) * 4 &&
		ox < right + vx &&
		top + vy < oy + (tmpl->box_height - 1) * 4 &&
		oy <= bottom + vy)) {
		return OBJECT_CONTACT_NONE;
	}
	if (ovy < vy && bottom + vy < oy + tmpl->box_height * 4 / 2 &&
		(tmpl->top_next != 0 || tmpl->top_msg != OBJECT_MSG_NONE)) {
		return OBJECT_CONTACT_TOP;
	}
	return OBJECT_CONTACT_SIDE;
}

void objects_reset(LevelObjects *objects)
{
	memset(objects, 0, sizeof(*objects));
}

LevelObject *objects_add(LevelObjects *objects, const ObjectTemplate *tmpl,
	int cell_x, int cell_y, int x, int y)
{
	LevelObject *object;

	if (objects->count >= OBJECT_MAX) {
		return NULL;
	}
	object = &objects->items[objects->count++];
	memset(object, 0, sizeof(*object));
	object->tmpl = tmpl;
	object->cell_x = cell_x;
	object->cell_y = cell_y;
	object->x = x;
	object->y = y;
	object->accel_period = tmpl->accel_period;
	object->state = OBJECT_ACTIVE;
	return object;
}

/* Event 0x18 of FUN_004d8158 for the kinds placed in the levels. */
static void object_score(LevelObjects *objects, Player *player, uint8_t kind)
{
	if (kind == OBJECT_KIND_GEM) {
		objects->gems++;
		objects->score += 50;
	} else if (kind == OBJECT_KIND_BIG_GEM) {
		objects->gems++;
		objects->score += 100;
	} else if (kind == OBJECT_KIND_ENEMY) {
		objects->score += (objects->combo + 1) * 50 + 50;
		if (objects->combo < ENEMY_COMBO_MAX) {
			objects->combo++;
		} else if (player->health < player->max_health) {
			player->health++;
			objects->score += 500;
		} else {
			objects->score += 1000;
		}
	} else if (kind >= OBJECT_KIND_LETTER_FIRST &&
		kind <= OBJECT_KIND_LETTER_LAST) {
		objects->letters |= (uint8_t)(1U << (kind - OBJECT_KIND_LETTER_FIRST));
		objects->score += 100;
	}
}

/* FUN_004c8214: score the old template and switch to the next one. */
static void object_change(LevelObjects *objects,
	const ObjectTemplateSet *templates, LevelObject *object, uint32_t next,
	Player *player)
{
	const ObjectTemplate *tmpl;

	object_score(objects, player, object->tmpl->kind);
	tmpl = next >= OBJECT_NEXT_SPAWN_LIMIT ?
		object_templates_find(templates, next) : NULL;
	if (tmpl == NULL) {
		object->state = OBJECT_GONE;
		return;
	}
	object->tmpl = tmpl;
	if (tmpl->start_vx != OBJECT_KEEP_VELOCITY) object->vx = tmpl->start_vx;
	if (tmpl->start_vy != OBJECT_KEEP_VELOCITY) object->vy = tmpl->start_vy;
	object->state = OBJECT_EFFECT;
	object->age = 0;
}

static void deliver(Player *player, uint8_t msg, int8_t arg)
{
	if (msg == OBJECT_MSG_BOUNCE) {
		player_bounce(player, arg);
	} else if (msg == OBJECT_MSG_HURT || msg == OBJECT_MSG_HURT_PUSH) {
		player_hurt(player);
	}
}

void objects_interact(LevelObjects *objects,
	const ObjectTemplateSet *templates, Player *player,
	const PlayerAssets *assets)
{
	int left, top, right, bottom;
	int vx = player->vx;
	int vy = player->vy;
	int index;

	if (player->mode != PLAYER_MODE_NORMAL || player->died) {
		return;
	}
	if (player->state == PLAYER_STATE_STAND ||
		player->state == PLAYER_STATE_WALK ||
		player->state == PLAYER_STATE_WATER) {
		objects->combo = 0;
	}
	player_hit_box(player, assets, &left, &top, &right, &bottom);
	for (index = 0; index < objects->count; index++) {
		LevelObject *object = &objects->items[index];
		const ObjectTemplate *tmpl = object->tmpl;
		int contact;

		if (object->state != OBJECT_ACTIVE) {
			continue;
		}
		contact = object_contact(tmpl, object->x, object->y, object->vy,
			left, top, right, bottom, vx, vy);
		if (contact == OBJECT_CONTACT_TOP) {
			deliver(player, tmpl->top_msg, tmpl->top_arg);
			if (tmpl->top_next != 0) {
				object_change(objects, templates, object, tmpl->top_next,
					player);
			}
		} else if (contact == OBJECT_CONTACT_SIDE) {
			deliver(player, tmpl->side_msg, tmpl->side_arg);
			if (tmpl->side_next != 0) {
				object_change(objects, templates, object, tmpl->side_next,
					player);
			}
		}
	}
}

/* The movement part of FUN_004c9820 for the death and pickup effects. */
void objects_update(LevelObjects *objects, int level_height)
{
	int index;

	for (index = 0; index < objects->count; index++) {
		LevelObject *object = &objects->items[index];

		if (object->state != OBJECT_EFFECT) {
			continue;
		}
		object->age++;
		if (object->age % (object->accel_period + 1) == 0) {
			object->vy += object->tmpl->accel_y;
		}
		object->x += object->vx;
		object->y += object->vy;
		if ((object->tmpl->lifetime != 0 &&
				object->age >= object->tmpl->lifetime) ||
			(object->y >> 2) > level_height) {
			object->state = OBJECT_GONE;
		}
	}
}
