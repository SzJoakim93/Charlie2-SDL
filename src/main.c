#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL/SDL.h>

#define PE_PALETTE_VA 0x004fd9b4U
#define SPRITE_PIXELS_VA 0x004feadcU
#define SPRITE_WIDTH 28
#define SPRITE_HEIGHT 22
#define FRAME_WIDTH 324
#define FRAME_HEIGHT 168
#define SPRITE_X 246
#define SPRITE_Y 32
#define SCALE 2
#define BACKGROUND_INDEX 8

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

static int verify_blit(SDL_Surface *canvas, const uint8_t *pixels)
{
	int x;
	int y;
	int found_pixel = 0;
	Uint8 *canvas_pixels = (Uint8 *)canvas->pixels;

	if (pixels[0] != 0 ||
		canvas_pixels[SPRITE_Y * canvas->pitch + SPRITE_X] !=
			BACKGROUND_INDEX) {
		fprintf(stderr, "Transparent sprite pixels were not preserved.\n");
		return 0;
	}
	for (y = 0; y < SPRITE_HEIGHT && !found_pixel; y++) {
		for (x = 0; x < SPRITE_WIDTH; x++) {
			if (pixels[y * SPRITE_WIDTH + x] != 0) {
				if (canvas_pixels[(SPRITE_Y + y) * canvas->pitch +
						SPRITE_X + x] != pixels[y * SPRITE_WIDTH + x]) {
					fprintf(stderr, "SDL sprite blit verification failed.\n");
					return 0;
				}
				found_pixel = 1;
				break;
			}
		}
	}
	if (!found_pixel) {
		fprintf(stderr, "Sprite pixel data is unexpectedly transparent.\n");
		return 0;
	}
	return 1;
}

static int verify_scaled_pixel(SDL_Surface *canvas, SDL_Surface *screen,
	const uint8_t *pixels)
{
	int x;
	int y;
	SDL_Color color;
	Uint32 expected;
	Uint32 actual;
	Uint8 *screen_pixels;
	int found_pixel = 0;

	for (y = 0; y < SPRITE_HEIGHT && !found_pixel; y++) {
		for (x = 0; x < SPRITE_WIDTH; x++) {
			if (pixels[y * SPRITE_WIDTH + x] != 0) {
				found_pixel = 1;
				break;
			}
		}
	}
	if (!found_pixel || !lock_surface(screen)) {
		fprintf(stderr, "Could not verify the scaled display pixel.\n");
		return 0;
	}
	color = canvas->format->palette->colors[pixels[y * SPRITE_WIDTH + x]];
	expected = SDL_MapRGB(screen->format, color.r, color.g, color.b);
	screen_pixels = (Uint8 *)screen->pixels;
	actual = *(Uint32 *)(screen_pixels +
		(SPRITE_Y + y) * SCALE * screen->pitch +
		(SPRITE_X + x) * SCALE * sizeof(Uint32));
	unlock_surface(screen);
	if (actual != expected) {
		fprintf(stderr, "Scaled sprite pixel verification failed.\n");
		return 0;
	}
	return 1;
}

int main(int argc, char *argv[])
{
	static const uint32_t palette_address = PE_PALETTE_VA;
	static const uint32_t sprite_address = SPRITE_PIXELS_VA;
	uint8_t palette_bytes[256 * 3];
	uint8_t sprite_pixels[SPRITE_WIDTH * SPRITE_HEIGHT];
	SDL_Color colors[256];
	PeImage image;
	SDL_Surface *screen = NULL;
	SDL_Surface *sprite = NULL;
	SDL_Surface *canvas = NULL;
	SDL_Rect destination;
	const char *exe_path = NULL;
	int self_test = 0;
	int result = 1;
	int index;
	int running;
	SDL_Event event;

	for (index = 1; index < argc; index++) {
		if (strcmp(argv[index], "--self-test") == 0) {
			self_test = 1;
		} else if (exe_path == NULL) {
			exe_path = argv[index];
		} else {
			fprintf(stderr, "Usage: %s [--self-test] <charlie2-unpacked.exe>\n",
				argv[0]);
			return 1;
		}
	}
	if (exe_path == NULL) {
		fprintf(stderr, "Usage: %s [--self-test] <charlie2-unpacked.exe>\n",
			argv[0]);
		return 1;
	}

	if (!open_pe_image(&image, exe_path)) {
		close_pe_image(&image);
		return 1;
	}
	if (!read_pe_va(&image, palette_address, palette_bytes,
			sizeof(palette_bytes)) ||
		!read_pe_va(&image, sprite_address, sprite_pixels,
			sizeof(sprite_pixels))) {
		fprintf(stderr,
			"Could not read the recovered palette or sprite from %s.\n"
			"Use the unpacked executable analyzed in Ghidra.\n", exe_path);
		close_pe_image(&image);
		return 1;
	}
	close_pe_image(&image);

	for (index = 0; index < 256; index++) {
		colors[index].r = (Uint8)(palette_bytes[index * 3] << 2);
		colors[index].g = (Uint8)(palette_bytes[index * 3 + 1] << 2);
		colors[index].b = (Uint8)(palette_bytes[index * 3 + 2] << 2);
		colors[index].unused = 255;
	}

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
	SDL_WM_SetCaption("Charlie II - recovered sprite test", NULL);

	sprite = SDL_CreateRGBSurface(SDL_SWSURFACE, SPRITE_WIDTH, SPRITE_HEIGHT,
		8, 0, 0, 0, 0);
	canvas = SDL_CreateRGBSurface(SDL_SWSURFACE, FRAME_WIDTH, FRAME_HEIGHT,
		8, 0, 0, 0, 0);
	if (sprite == NULL || canvas == NULL) {
		fprintf(stderr, "SDL_CreateRGBSurface failed: %s\n", SDL_GetError());
		goto cleanup;
	}
	if (!SDL_SetColors(sprite, colors, 0, 256) ||
		!SDL_SetColors(canvas, colors, 0, 256)) {
		fprintf(stderr, "SDL_SetColors failed: %s\n", SDL_GetError());
		goto cleanup;
	}
	if (SDL_SetColorKey(sprite, SDL_SRCCOLORKEY, 0) < 0) {
		fprintf(stderr, "SDL_SetColorKey failed: %s\n", SDL_GetError());
		goto cleanup;
	}

	if (!lock_surface(sprite)) {
		goto cleanup;
	}
	for (index = 0; index < SPRITE_HEIGHT; index++) {
		memcpy((Uint8 *)sprite->pixels + index * sprite->pitch,
			sprite_pixels + index * SPRITE_WIDTH, SPRITE_WIDTH);
	}
	unlock_surface(sprite);

	if (SDL_FillRect(canvas, NULL, BACKGROUND_INDEX) < 0) {
		fprintf(stderr, "SDL_FillRect failed: %s\n", SDL_GetError());
		goto cleanup;
	}
	destination.x = SPRITE_X;
	destination.y = SPRITE_Y;
	destination.w = SPRITE_WIDTH;
	destination.h = SPRITE_HEIGHT;
	if (SDL_BlitSurface(sprite, NULL, canvas, &destination) < 0) {
		fprintf(stderr, "SDL_BlitSurface failed: %s\n", SDL_GetError());
		goto cleanup;
	}
	if (!verify_blit(canvas, sprite_pixels) ||
		!render_scaled(canvas, screen) ||
		!verify_scaled_pixel(canvas, screen, sprite_pixels)) {
		goto cleanup;
	}

	if (self_test) {
		printf("SDL sprite test passed: %dx%d indexed surface, transparent blit, "
			"2x display scaling.\n", SPRITE_WIDTH, SPRITE_HEIGHT);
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
	if (sprite != NULL) {
		SDL_FreeSurface(sprite);
	}
	SDL_Quit();
	return result;
}
