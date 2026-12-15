#include <assert.h>
#include <stddef.h>

#include "object_art.h"

static void check_template(unsigned int type, unsigned int variant,
	uint32_t expected_va)
{
	const ObjectArtTemplate *mapping = object_art_find(type, variant);

	assert(mapping != NULL);
	assert(mapping->template_va == expected_va);
}

int main(void)
{
	check_template(0x10, 0, 0x004d0bfc);
	check_template(0x20, 0, 0x004d0f20);
	check_template(0x20, 2, 0x004d1124);
	check_template(0x20, 7, 0x004d0f60);
	assert(object_art_find(0x20, 1)->placed);
	assert(object_art_find(0x42, 0)->spawn_dx == -0xa0);
	assert(!object_art_find(0x8f, 0)->placed);
	check_template(0x19, 0, 0x004d41a8);
	check_template(0x40, 0, 0x004d1724);
	check_template(0x40, 2, 0x004d1764);
	check_template(0x40, 15, 0x004d1724);
	check_template(0x42, 1, 0x004d1a34);
	check_template(0x84, 0, 0x004d1e90);
	check_template(0x84, 9, 0x004d1f10);
	check_template(0x86, 1, 0x004d1bb4);
	check_template(0x8a, 1, 0x004d5154);
	check_template(0x8c, 0, 0x004d388c);
	check_template(0x8f, 0, 0x004d1c74);
	check_template(0xb7, 0, 0x004d236c);
	check_template(0xc8, 0, 0x004d23ac);
	check_template(0xfb, 1, 0x004d4f54);
	check_template(0xfb, 7, 0x004d50d4);
	assert(object_art_find(0x20, 4) == NULL);
	assert(object_art_find(0x40, 5) == NULL);
	assert(object_art_find(0x42, 2) == NULL);
	assert(object_art_find(0x8a, 2) == NULL);
	assert(object_art_find(0x8f, 1) == NULL);
	assert(object_art_find(0xfb, 0) == NULL);
	assert(object_art_type_occurrences[0x40] == 4);
	assert(object_art_type_occurrences[0x42] == 3);
	assert(object_art_type_occurrences[0x84] == 2);
	assert(object_art_type_occurrences[0xb7] == 1);
	assert(object_art_type_occurrences[0xc8] == 1);
	assert(object_art_type_occurrences[0xfb] == 3);
	(void)object_art_find(0x44, 0);
	(void)object_art_find(0x4e, 0);
	(void)object_art_find(0x80, 0);
	(void)object_art_find(0xb0, 0);
	(void)object_art_find(0xcf, 0);
	(void)object_art_find(0x8d, 0);
	(void)object_art_find(0x100, 0);
	assert(object_art_type_occurrences[0x44] == 1);
	assert(object_art_type_occurrences[0x4e] == 1);
	assert(object_art_type_occurrences[0x80] == 1);
	assert(object_art_type_occurrences[0xb0] == 1);
	assert(object_art_type_occurrences[0x8c] == 1);
	assert(object_art_type_occurrences[0xcf] == 1);
	assert(object_art_type_occurrences[0x8d] == 0);
	return 0;
}
