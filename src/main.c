#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <SDL/SDL.h>

#define PE_PALETTE_VA 0x004fd9b4U
#define PROFILE_TABLE_VA 0x005022e8U
#define PROFILE_STRIDE 0x38U
#define PROFILE_COUNT 18
#define PROFILE_MAP_OFFSET 0x1d
#define MAX_SPRITES 255
#define FRAME_WIDTH 324
#define FRAME_HEIGHT 168
#define SCALE 2
#define BACKGROUND_INDEX 8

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
	SpriteRecord sprites[MAX_SPRITES];
	SDL_Color colors[256];
	PeImage image;
	SDL_Surface *screen = NULL;
	SDL_Surface *canvas = NULL;
	const char *exe_path = NULL;
	int profile = 5;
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
			if (index + 1 >= argc) {
				fprintf(stderr, "--profile requires a number.\n");
				return 1;
			}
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
		} else if (exe_path == NULL) {
			exe_path = argv[index];
		} else {
			fprintf(stderr, "Usage: %s [--profile N] [--self-test] "
				"<charlie2-unpacked.exe>\n", argv[0]);
			return 1;
		}
	}
	if (exe_path == NULL) {
		fprintf(stderr, "Usage: %s [--profile N] [--self-test] "
			"<charlie2-unpacked.exe>\n", argv[0]);
		return 1;
	}

	if (!open_pe_image(&image, exe_path)) {
		close_pe_image(&image);
		return 1;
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

	for (index = 0; index < 256; index++) {
		colors[index].r = (Uint8)(palette_bytes[index * 3] << 2);
		colors[index].g = (Uint8)(palette_bytes[index * 3 + 1] << 2);
		colors[index].b = (Uint8)(palette_bytes[index * 3 + 2] << 2);
		colors[index].unused = 255;
	}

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
