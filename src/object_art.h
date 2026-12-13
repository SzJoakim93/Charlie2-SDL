#ifndef OBJECT_ART_H
#define OBJECT_ART_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define OBJECT_ART_VARIANT_ANY 0xffU
#define OBJECT_ART_VARIANT_NONZERO 0xfeU

static unsigned long object_art_type_occurrences[256];

static int object_art_type_is_histogrammed(unsigned int type)
{
	return type == 0x40 || type == 0x42 || type == 0x44 || type == 0x4e ||
		(type >= 0x80 && type <= 0x8c) || type == 0x8f ||
		(type >= 0xb0 && type <= 0xcf) || type == 0xfb;
}

static inline void object_art_print_type_histogram(void)
{
	unsigned int type;

	puts("Object type histogram:");
	for (type = 0; type <= 0xff; type++) {
		if (object_art_type_is_histogrammed(type)) {
			printf("0x%02X: %lu\n", type,
				object_art_type_occurrences[type]);
		}
	}
}

typedef struct {
	uint8_t type_first;
	uint8_t type_last;
	uint8_t variant;
	uint32_t template_va;
} ObjectArtTemplate;

static const ObjectArtTemplate OBJECT_ART_TEMPLATES[] = {
	{0x10, 0x10, OBJECT_ART_VARIANT_ANY, 0x004d0bfc},
	{0x11, 0x11, OBJECT_ART_VARIANT_ANY, 0x004d0b3c},
	{0x12, 0x12, OBJECT_ART_VARIANT_ANY, 0x004d08bc},
	{0x13, 0x13, OBJECT_ART_VARIANT_ANY, 0x004d097c},
	{0x19, 0x19, OBJECT_ART_VARIANT_ANY, 0x004d41a8},
	{0x1a, 0x1a, OBJECT_ART_VARIANT_ANY, 0x004d41e8},
	{0x1b, 0x1b, OBJECT_ART_VARIANT_ANY, 0x004d4228},
	{0x1c, 0x1c, OBJECT_ART_VARIANT_ANY, 0x004d4268},
	{0x1d, 0x1d, OBJECT_ART_VARIANT_ANY, 0x004d42a8},
	{0x1e, 0x1e, OBJECT_ART_VARIANT_ANY, 0x004d42e8},
	{0x1f, 0x1f, OBJECT_ART_VARIANT_ANY, 0x004d4328},
	{0x40, 0x40, 0, 0x004d1724},
	{0x40, 0x40, 1, 0x004d1824},
	{0x40, 0x40, 2, 0x004d1764},
	{0x40, 0x40, 3, 0x004d1724},
	{0x40, 0x40, 4, 0x004d1764},
	{0x40, 0x40, 6, 0x004d17a4},
	{0x40, 0x40, 7, 0x004d17a4},
	{0x40, 0x40, 8, 0x004d18a4},
	{0x40, 0x40, 9, 0x004d18e4},
	{0x40, 0x40, 12, 0x004d17e4},
	{0x40, 0x40, 13, 0x004d1724},
	{0x40, 0x40, 14, 0x004d1824},
	{0x40, 0x40, 15, 0x004d1724},
	{0x42, 0x42, 0, 0x004d19f4},
	{0x42, 0x42, 1, 0x004d1a34},
	{0x44, 0x44, 0, 0x004d2544},
	{0x4e, 0x4e, OBJECT_ART_VARIANT_ANY, 0x004d1e10},
	{0x80, 0x80, OBJECT_ART_VARIANT_ANY, 0x004d1ab4},
	{0x81, 0x81, 0, 0x004d2010},
	{0x81, 0x81, 1, 0x004d2090},
	{0x81, 0x81, 2, 0x004d1f90},
	{0x82, 0x82, OBJECT_ART_VARIANT_ANY, 0x004d2110},
	{0x83, 0x83, OBJECT_ART_VARIANT_ANY, 0x004d378c},
	{0x84, 0x84, 0, 0x004d1e90},
	{0x84, 0x84, OBJECT_ART_VARIANT_NONZERO, 0x004d1f10},
	{0x85, 0x85, OBJECT_ART_VARIANT_ANY, 0x004d2190},
	{0x86, 0x86, 0, 0x004d1b34},
	{0x86, 0x86, 1, 0x004d1bb4},
	{0x87, 0x87, OBJECT_ART_VARIANT_ANY, 0x004d380c},
	{0x88, 0x88, OBJECT_ART_VARIANT_ANY, 0x004d232c},
	{0x89, 0x89, OBJECT_ART_VARIANT_ANY, 0x004d46f0},
	{0x8a, 0x8a, 0, 0x004d5154},
	{0x8a, 0x8a, 1, 0x004d5154},
	{0x8b, 0x8b, OBJECT_ART_VARIANT_ANY, 0x004d47ec},
	{0x8c, 0x8c, OBJECT_ART_VARIANT_ANY, 0x004d388c},
	{0x8f, 0x8f, 0, 0x004d1c74},
	/* Box; the hidden box template has no sprite, so it draws nothing. */
	{0xb0, 0xbf, OBJECT_ART_VARIANT_ANY, 0x004d236c},
	{0xc0, 0xcf, OBJECT_ART_VARIANT_ANY, 0x004d23ac},
	{0xfb, 0xfb, 1, 0x004d4f54},
	{0xfb, 0xfb, 2, 0x004d4f94},
	{0xfb, 0xfb, 3, 0x004d4fd4},
	{0xfb, 0xfb, 4, 0x004d5014},
	{0xfb, 0xfb, 5, 0x004d5054},
	{0xfb, 0xfb, 6, 0x004d5094},
	{0xfb, 0xfb, 7, 0x004d50d4},
};

#define OBJECT_ART_TEMPLATE_COUNT \
	(sizeof(OBJECT_ART_TEMPLATES) / sizeof(OBJECT_ART_TEMPLATES[0]))

static const ObjectArtTemplate *object_art_find(unsigned int type,
	unsigned int variant)
{
	size_t index;

	if (object_art_type_is_histogrammed(type)) {
		object_art_type_occurrences[type]++;
	}

	for (index = 0; index < OBJECT_ART_TEMPLATE_COUNT; index++) {
		const ObjectArtTemplate *mapping = &OBJECT_ART_TEMPLATES[index];
		if (type >= mapping->type_first && type <= mapping->type_last &&
			(mapping->variant == OBJECT_ART_VARIANT_ANY ||
			 (mapping->variant == OBJECT_ART_VARIANT_NONZERO &&
			  variant != 0) ||
			 mapping->variant == variant)) {
			return mapping;
		}
	}
	return NULL;
}

#endif
