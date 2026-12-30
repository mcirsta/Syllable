/* Manual profile comparison. Times are milliseconds per batch. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <zlib.h>
#include <png.h>
#include <ft2build.h>
#include FT_FREETYPE_H

enum { W = 128, H = 96, N = W * H * 4 };
static _Alignas(64) unsigned char src[N + 1], dst[N + 1], file[2 * N];
static int scale = 1;

static double now(void)
{
	struct timespec t;
	assert(clock_gettime(CLOCK_MONOTONIC, &t) == 0);
	return t.tv_sec * 1000.0 + t.tv_nsec / 1000000.0;
}

static void arithmetic(int round)
{
	double start = now();
	for (int j = 0; j < scale; ++j) {
		uint32_t x = 1;
		__asm__ volatile ("" : "+r"(x));
		for (int i = 0; i < 1000000; ++i)
			x = x * 1664525u + 1013904223u;
		assert(x == 366300225u);
	}
	double split = now();
	for (int j = 0; j < scale; ++j) {
		/* Exactly representable with both x87 and SSE2. */
		double x = 0;
		__asm__ volatile ("" : "+m"(x));
		for (int i = 0; i < 1000000; ++i)
			x += i * 0.125;
		assert(x == 62499937500.0);
	}
	printf("math %d %.3f %.3f\n", round, split - start, now() - split);
}

static void memory(int round, int offset)
{
	unsigned char *out = dst + offset;
	/* Make each write observable without timing a checksum. */
	double start = now();
	for (int i = 0; i < 512 * scale; ++i) {
		memcpy(out, src + offset, N);
		__asm__ volatile ("" ::: "memory");
	}
	double copy = now() - start;
	assert(!memcmp(out, src + offset, N));
	start = now();
	for (int i = 0; i < 512 * scale; ++i) {
		memset(out, i, N);
		__asm__ volatile ("" ::: "memory");
	}
	double fill = now() - start;
	for (int i = 0; i < N; ++i)
		assert(out[i] == 255);
	printf("mem%d %d %.3f %.3f\n", offset, round, copy, fill);
}

static void allocate(int round)
{
	unsigned char *blocks[64];
	double start = now();
	for (int j = 0; j < 32 * scale; ++j) {
		for (int i = 0; i < 64; ++i) {
			blocks[i] = malloc(16 + i * 16);
			assert(blocks[i]);
			blocks[i][i] = i;
		}
		for (int i = 63; i >= 0; --i) {
			assert(blocks[i][i] == i);
			free(blocks[i]);
		}
	}
	printf("alloc %d %.3f\n", round, now() - start);
}

static void libraries(int round, FT_Face face)
{
	uLongf packed = 0;
	double start = now();
	for (int i = 0; i < 8 * scale; ++i) {
		packed = sizeof(file);
		assert(compress(file, &packed, src, N) == Z_OK);
	}
	double zip = now();
	for (int i = 0; i < 8 * scale; ++i) {
		uLongf size = N;
		assert(uncompress(dst, &size, file, packed) == Z_OK && size == N);
	}
	double unzip = now();
	assert(!memcmp(src, dst, N));
	memset(dst, 0, N);
	png_alloc_size_t size = 0;
	double begin = now();
	for (int i = 0; i < 4 * scale; ++i) {
		png_image image = { .version = PNG_IMAGE_VERSION, .width = W, .height = H, .format = PNG_FORMAT_RGBA };
		size = sizeof(file);
		assert(png_image_write_to_memory(&image, file, &size, 0, src, 0, NULL));
	}
	double write = now();
	for (int i = 0; i < 4 * scale; ++i) {
		png_image image = { .version = PNG_IMAGE_VERSION };
		assert(png_image_begin_read_from_memory(&image, file, size));
		assert(image.width == W && image.height == H);
		image.format = PNG_FORMAT_RGBA;
		assert(png_image_finish_read(&image, NULL, dst, 0, NULL));
	}
	double read = now();
	assert(!memcmp(src, dst, N));
	double font = now();
	for (int i = 0; i < 4 * scale; ++i)
		for (int c = 33; c <= 126; ++c) {
			assert(!FT_Load_Char(face, c, FT_LOAD_RENDER));
			assert(face->glyph->bitmap.buffer && face->glyph->bitmap.rows);
		}
	printf("libs %d %.3f %.3f %.3f %.3f %.3f\n", round, zip-start, unzip-zip,
	       write-begin, read-write, now()-font);
}

int main(int argc, char **argv)
{
	if (argc == 2 && !strcmp(argv[1], "long"))
		scale = 20;
	FT_Library library;
	FT_Face face;
	assert(!FT_Init_FreeType(&library));
	assert(!FT_New_Face(library, "/usr/share/fonts/NimbusSanL-Regu.ttf", 0, &face));
	assert(!FT_Set_Pixel_Sizes(face, 0, 16));
	for (int i = 0; i <= N; ++i)
		src[i] = i * 7 + (i / (4 * W)) * 13;
	for (int i = 0; i < 8; ++i) {
		arithmetic(i);
		memory(i, 0);
		memory(i, 1);
		allocate(i);
		libraries(i, face);
	}
	FT_Done_Face(face);
	FT_Done_FreeType(library);
	return 0;
}
