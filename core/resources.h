// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

/* Takes the resources apart that V.Flash discs keep inside their files, for
 * Tools > Disc file system > "Extract resources":
 *   .vff        the loader header's sections, plus everything embedded in them
 *               (JPEG frames, WAV sounds, MIAV movies)
 *   .mjp / .mjv MIAV movies (frames as .jpg, other streams as raw dumps) and
 *               plain concatenated JPEGs
 *   .ptx        textures, as .png
 *   .snd        the PCM WAV, as .wav
 * Everything is written into `outDir` (created). Formats are recognised by
 * their contents; what is not understood is left alone. Returns how many
 * files were written. */
int Resources_Export(const char* name, const uint8_t* data, size_t size, const char* outDir);

/* True when Resources_Export would look into a file called `name`. */
int Resources_Handles(const char* name);

/* What a file holds, decoded for showing before it is extracted. */
typedef enum
{
	RES_PREVIEW_NONE,
	RES_PREVIEW_IMAGE,		/* rgba, width x height */
	RES_PREVIEW_IMAGE_JPEG, /* jpeg bytes */
	RES_PREVIEW_MOVIE,		/* jpeg: the first frame; frames: how many */
	RES_PREVIEW_SOUND,		/* wav bytes, ready to play */
	RES_PREVIEW_TEXT
} ResPreviewKind;

typedef struct
{
	ResPreviewKind kind;
	uint8_t* rgba;
	uint8_t* jpeg;
	size_t jpegSize;
	uint8_t* wav;
	size_t wavSize;
	uint32_t width, height;
	int frames;
	char text[2048];
} ResPreview;

/* True when something could be decoded; release with Resources_PreviewFree. */
int Resources_Preview(const char* name, const uint8_t* data, size_t size, ResPreview* out);
void Resources_PreviewFree(ResPreview* preview);

/* Files that have a form modern devices open: .ptx -> .png, .snd -> .wav,
 * .mjp / .mjv -> a Motion-JPEG .avi (fps is the movie's frame rate, whose
 * value the disc format does not tell: 15 is typical). */
int Resources_Convertible(const char* name);
/* Writes the converted file into outDir; `written` receives its path. */
int Resources_Convert(const char* name, const uint8_t* data, size_t size, const char* outDir, int fps, char* written,
					  size_t writtenSize);

/* PNG writer used by the exporters: 8-bit RGBA, rows of w * 4 bytes. */
int Resources_WritePng(const char* path, const uint8_t* rgba, uint32_t w, uint32_t h);

#ifdef __cplusplus
}
#endif
