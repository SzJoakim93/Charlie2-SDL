#ifndef OBJECTS_H
#define OBJECTS_H

#include <stddef.h>
#include <stdint.h>

#include "player.h"

/* Object templates in the executable are 0x3e bytes long. */
#define OBJECT_TEMPLATE_SIZE 0x3e
#define OBJECT_TEMPLATE_MAX 128
#define OBJECT_MAX 1024
/* A template start velocity of -128 keeps the current velocity. */
#define OBJECT_KEEP_VELOCITY (-128)
/* Next-template values below this are spawn codes, not template pointers. */
#define OBJECT_NEXT_SPAWN_LIMIT 0x100U

/* Contact messages sent to the duck (template bytes 0x23 and 0x29). */
enum {
	OBJECT_MSG_NONE = 0,
	OBJECT_MSG_BOUNCE = 5,
	OBJECT_MSG_HURT = 6,
	OBJECT_MSG_HURT_PUSH = 8
};

/* Score kinds (template byte 0x3d), handled by event 0x18 of FUN_004d8158. */
enum {
	OBJECT_KIND_NONE = 0,
	OBJECT_KIND_GEM = 1,
	OBJECT_KIND_BIG_GEM = 2,
	OBJECT_KIND_ENEMY = 8,
	OBJECT_KIND_LETTER_FIRST = 0x11,
	OBJECT_KIND_LETTER_LAST = 0x17
};

enum {
	OBJECT_CONTACT_NONE = 0,
	OBJECT_CONTACT_SIDE = 1,
	OBJECT_CONTACT_TOP = 2
};

enum {
	OBJECT_GONE = 0,
	OBJECT_ACTIVE = 1,
	OBJECT_EFFECT = 2              /* death fall or pickup sparkle */
};

typedef struct {
	uint32_t va;
	uint8_t box_width;             /* bytes 1 and 2, in pixels */
	uint8_t box_height;
	uint8_t accel_x;               /* bytes 3 and 4 */
	uint8_t accel_y;
	uint8_t accel_period;          /* byte 5: acceleration every n + 1 ticks */
	int8_t start_vx;               /* bytes 6 and 7 */
	int8_t start_vy;
	uint8_t side_msg;              /* bytes 0x23, 0x24 and 0x25 */
	int8_t side_arg;
	uint32_t side_next;
	uint8_t top_msg;               /* bytes 0x29, 0x2a and 0x2b */
	int8_t top_arg;
	uint32_t top_next;
	uint8_t kind;                  /* byte 0x3d */
	/* Ticks a one-shot animation plays before the object is removed;
	   0 keeps it until it leaves the level. Filled in by the loader. */
	uint16_t lifetime;
} ObjectTemplate;

typedef struct {
	ObjectTemplate items[OBJECT_TEMPLATE_MAX];
	int count;
} ObjectTemplateSet;

typedef struct {
	const ObjectTemplate *tmpl;
	int cell_x;
	int cell_y;
	int x;                         /* box top-left, in quarter pixels */
	int y;
	int vx;
	int vy;
	uint8_t accel_period;          /* kept from the spawn template */
	uint8_t state;
	uint16_t age;
} LevelObject;

typedef struct {
	LevelObject items[OBJECT_MAX];
	int count;
	uint32_t score;
	uint8_t combo;                 /* stomps since the duck last landed */
	uint16_t gems;
	uint8_t letters;               /* bit n: letter n of CHARLIE */
} LevelObjects;

void object_template_parse(const uint8_t bytes[OBJECT_TEMPLATE_SIZE],
	uint32_t va, ObjectTemplate *tmpl);
const ObjectTemplate *object_templates_find(const ObjectTemplateSet *set,
	uint32_t va);
/* Loads a template and every template it can turn into. */
const ObjectTemplate *object_templates_load(ObjectTemplateSet *set,
	uint32_t va, PlayerReadFn read, void *context);
int object_template_is_interactive(const ObjectTemplate *tmpl);

int object_contact(const ObjectTemplate *tmpl, int ox, int oy, int ovy,
	int left, int top, int right, int bottom, int vx, int vy);

void objects_reset(LevelObjects *objects);
LevelObject *objects_add(LevelObjects *objects, const ObjectTemplate *tmpl,
	int cell_x, int cell_y, int x, int y);
void objects_interact(LevelObjects *objects,
	const ObjectTemplateSet *templates, Player *player,
	const PlayerAssets *assets);
void objects_update(LevelObjects *objects, int level_height);

#endif /* OBJECTS_H */
