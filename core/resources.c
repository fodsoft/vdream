// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "resources.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#	include <direct.h>
#	define MKDIR(p) _mkdir(p)
#	define strcasecmp _stricmp
#else
#	include <strings.h>
#	define MKDIR(p) mkdir(p, 0755)
#endif

static void MakeDirs(const char* path)
{
	char   tmp[1100];
	size_t n = strlen(path);

	if (n >= sizeof tmp)
		return;
	memcpy(tmp, path, n + 1);
	for (size_t i = 1; i < n; i++)
		if (tmp[i] == '/' || tmp[i] == '\\')
		{
			char c = tmp[i];
			tmp[i] = 0;
			MKDIR(tmp);
			tmp[i] = c;
		}
	MKDIR(tmp);
}

static int WriteFile(const char* path, const void* data, size_t n)
{
	FILE* f = fopen(path, "wb");
	int	  ok;

	if (!f)
		return 0;
	ok = fwrite(data, 1, n, f) == n;
	return fclose(f) == 0 && ok;
}

/* ---------------------------------------------------------------- PNG */

static uint32_t s_crcTable[256];

static uint32_t Crc(uint32_t crc, const uint8_t* p, size_t n)
{
	if (!s_crcTable[1])
		for (uint32_t i = 0; i < 256; i++)
		{
			uint32_t c = i;

			for (int k = 0; k < 8; k++)
				c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
			s_crcTable[i] = c;
		}
	crc = ~crc;
	while (n--)
		crc = s_crcTable[(crc ^ *p++) & 255] ^ (crc >> 8);
	return ~crc;
}

static void Be32(uint8_t* p, uint32_t v)
{
	p[0] = (uint8_t)(v >> 24);
	p[1] = (uint8_t)(v >> 16);
	p[2] = (uint8_t)(v >> 8);
	p[3] = (uint8_t)v;
}

static void Chunk(FILE* f, const char* type, const uint8_t* data, uint32_t n)
{
	uint8_t head[8], tail[4];
	uint32_t crc;

	Be32(head, n);
	memcpy(head + 4, type, 4);
	fwrite(head, 1, 8, f);
	if (n)
		fwrite(data, 1, n, f);
	crc = Crc(0, head + 4, 4);
	crc = Crc(crc, data, n);
	Be32(tail, crc);
	fwrite(tail, 1, 4, f);
}

/* No zlib: the image goes out in "stored" deflate blocks (a valid, larger PNG). */
int Resources_WritePng(const char* path, const uint8_t* rgba, uint32_t w, uint32_t h)
{
	static const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
	size_t				 rowBytes = (size_t)w * 4 + 1, raw = rowBytes * h, blocks = (raw + 65534) / 65535;
	size_t				 zlen = 2 + raw + blocks * 5 + 4, pos = 0, o = 0;
	uint8_t *			 z, *scan;
	uint8_t				 ihdr[13];
	uint32_t			 a = 1, b = 0;
	FILE*				 f;

	if (!w || !h || w > 16384 || h > 16384)
		return 0;
	scan = (uint8_t*)malloc(raw);
	z	 = (uint8_t*)malloc(zlen);
	if (!scan || !z)
	{
		free(scan);
		free(z);
		return 0;
	}
	for (uint32_t y = 0; y < h; y++)
	{
		scan[y * rowBytes] = 0;
		memcpy(scan + y * rowBytes + 1, rgba + (size_t)y * w * 4, (size_t)w * 4);
	}
	z[o++] = 0x78;
	z[o++] = 0x01;
	while (pos < raw)
	{
		size_t n = raw - pos > 65535 ? 65535 : raw - pos;

		z[o++] = pos + n == raw;
		z[o++] = (uint8_t)n;
		z[o++] = (uint8_t)(n >> 8);
		z[o++] = (uint8_t)~n;
		z[o++] = (uint8_t)(~n >> 8);
		memcpy(z + o, scan + pos, n);
		o += n;
		pos += n;
	}
	for (size_t i = 0; i < raw; i++)
	{
		a = (a + scan[i]) % 65521;
		b = (b + a) % 65521;
	}
	Be32(z + o, b << 16 | a);
	o += 4;
	Be32(ihdr, w);
	Be32(ihdr + 4, h);
	ihdr[8]	 = 8;
	ihdr[9]	 = 6; /* RGBA */
	ihdr[10] = ihdr[11] = ihdr[12] = 0;
	f						   = fopen(path, "wb");
	if (f)
	{
		fwrite(sig, 1, 8, f);
		Chunk(f, "IHDR", ihdr, 13);
		Chunk(f, "IDAT", z, (uint32_t)o);
		Chunk(f, "IEND", NULL, 0);
	}
	free(scan);
	free(z);
	return f && fclose(f) == 0;
}

/* ---------------------------------------------------------------- helpers */

typedef struct
{
	const char* dir;
	char		base[200]; /* name without directory and extension */
	int			count;
} Out;

static uint32_t Le32(const uint8_t* p)
{
	return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint16_t Le16(const uint8_t* p)
{
	return (uint16_t)(p[0] | p[1] << 8);
}

static void Emit(Out* o, const char* name, const void* data, size_t n)
{
	char path[1400];

	snprintf(path, sizeof path, "%s/%s", o->dir, name);
	if (WriteFile(path, data, n))
		o->count++;
}

static const char* Ext(const char* name)
{
	const char* d = strrchr(name, '.');

	return d ? d : "";
}

/* One JPEG starting at d[0] (FF D8 FF): returns its length, 0 when it does not end. */
static size_t JpegLength(const uint8_t* d, size_t n)
{
	size_t i = 2;

	while (i + 4 <= n)
	{
		uint8_t m;

		if (d[i] != 0xFF)
			return 0;
		m = d[i + 1];
		if (m == 0xFF)
		{
			i++;
			continue;
		}
		if (m == 0xD9)
			return i + 2;
		if (m == 0x01 || (m >= 0xD0 && m <= 0xD8))
		{
			i += 2;
			continue;
		}
		{
			size_t len = (size_t)(d[i + 2] << 8 | d[i + 3]);

			if (len < 2 || i + 2 + len > n)
				return 0;
			i += 2 + len;
			if (m == 0xDA)
			{
				/* entropy-coded data up to the next real marker */
				while (i + 1 < n && !(d[i] == 0xFF && d[i + 1] != 0 && !(d[i + 1] >= 0xD0 && d[i + 1] <= 0xD7)))
					i++;
			}
		}
	}
	return 0;
}

/* Frames from a movie are stored byte-swapped (16-bit words) and without the
 * 00 that follows an FF in the entropy data. Undo both. Returns a malloc'd
 * buffer (caller frees) or NULL. */
static uint8_t* FixFrame(const uint8_t* d, size_t n, size_t* outLen)
{
	uint8_t *t, *u;
	size_t	 i = 2, o = 0;

	if (n < 4)
		return NULL;
	t = (uint8_t*)malloc(n + 1);
	if (!t)
		return NULL;
	if (d[0] == 0xFF && d[1] == 0xD8)
		memcpy(t, d, n);
	else if (d[0] == 0xD8 && d[1] == 0xFF)
	{
		for (size_t k = 0; k + 1 < n; k += 2)
		{
			t[k]	 = d[k + 1];
			t[k + 1] = d[k];
		}
		if (n & 1)
			t[n - 1] = d[n - 1];
	}
	else
	{
		free(t);
		return NULL;
	}
	u = (uint8_t*)malloc(n * 2 + 16);
	if (!u)
	{
		free(t);
		return NULL;
	}
	/* headers up to and including the start-of-scan segment, verbatim */
	u[o++] = 0xFF;
	u[o++] = 0xD8;
	while (i + 4 <= n)
	{
		size_t len;

		if (t[i] != 0xFF)
			break;
		len = (size_t)(t[i + 2] << 8 | t[i + 3]);
		if (len < 2 || i + 2 + len > n)
			break;
		memcpy(u + o, t + i, 2 + len);
		o += 2 + len;
		i += 2 + len;
		if (t[i - 2 - len + 1] == 0xDA)
			goto entropy;
	}
	memcpy(u + o, t + i, n - i); /* no scan found: leave the rest */
	o += n - i;
	goto done;
entropy:
	for (; i < n; i++)
	{
		u[o++] = t[i];
		if (t[i] == 0xFF && i + 1 < n)
		{
			uint8_t m = t[i + 1];

			if (m != 0 && m != 0xFF && !(m >= 0xD0 && m <= 0xD7) && m != 0xD9)
				u[o++] = 0; /* a literal FF data byte lost its stuffing */
		}
	}
done:
	free(t);
	*outLen = o;
	return u;
}

/* ---------------------------------------------------------------- JPEG / WAV / MIAV */

static void ExportJpeg(Out* o, const char* stem, int index, const uint8_t* d, size_t n)
{
	char name[300];

	snprintf(name, sizeof name, "%s_%04d.jpg", stem, index);
	Emit(o, name, d, n);
}

/* Plain JPEGs found by scanning. */
static int ScanJpegs(Out* o, const char* stem, const uint8_t* d, size_t n)
{
	int found = 0;

	for (size_t i = 0; i + 4 < n;)
	{
		size_t len;

		if (d[i] == 0xFF && d[i + 1] == 0xD8 && d[i + 2] == 0xFF && (len = JpegLength(d + i, n - i)) > 0)
		{
			ExportJpeg(o, stem, found++, d + i, len);
			i += len;
		}
		else
			i++;
	}
	return found;
}

static int ScanWavs(Out* o, const char* stem, const uint8_t* d, size_t n)
{
	int found = 0;

	for (size_t i = 0; i + 44 <= n; i++)
	{
		if (d[i] == 'R' && !memcmp(d + i, "RIFF", 4) && !memcmp(d + i + 8, "WAVE", 4))
		{
			size_t len = (size_t)Le32(d + i + 4) + 8;
			char   name[300];

			if (len < 44 || i + len > n)
				len = n - i;
			snprintf(name, sizeof name, "%s_%04d.wav", stem, found++);
			Emit(o, name, d + i, len);
			i += len - 1;
		}
	}
	return found;
}

/* A "MIAV" movie: AVI-like chunks "00dc" (video) and "01wb" / "02wb" (audio). */
static int ExportMiav(Out* o, const char* stem, const uint8_t* d, size_t n)
{
	char	 dir[1300];
	Out		 sub;
	int		 frames = 0, wrote = 0;
	size_t	 i = 0;
	FILE*	 audio[100] = {0};
	uint32_t audioBytes[100] = {0};
	char	 name[300];

	/* the header's length is not known: go to the first chunk id */
	while (i + 8 <= n)
	{
		if (d[i] >= '0' && d[i] <= '9' && d[i + 1] >= '0' && d[i + 1] <= '9' &&
			((d[i + 2] == 'd' && d[i + 3] == 'c') || (d[i + 2] == 'w' && d[i + 3] == 'b')) && Le32(d + i + 4) <= n - i - 8)
			break;
		i++;
	}
	if (i + 8 > n)
		return 0;
	snprintf(dir, sizeof dir, "%s/%s_movie", o->dir, stem);
	MakeDirs(dir);
	sub.dir = dir;
	sub.count = 0;
	snprintf(sub.base, sizeof sub.base, "%s", stem);
	while (i + 8 <= n)
	{
		int		 stream = (d[i] - '0') * 10 + (d[i + 1] - '0');
		uint32_t len	= Le32(d + i + 4);

		if (!(d[i] >= '0' && d[i] <= '9' && d[i + 1] >= '0' && d[i + 1] <= '9') || len > n - i - 8)
			break;
		if (d[i + 2] == 'd' && d[i + 3] == 'c')
		{
			size_t	 fixedLen = 0;
			uint8_t* fixed	  = FixFrame(d + i + 8, len, &fixedLen);

			snprintf(name, sizeof name, "frame_%05d.jpg", frames++);
			if (fixed)
			{
				Emit(&sub, name, fixed, fixedLen);
				free(fixed);
			}
			else
				Emit(&sub, name, d + i + 8, len); /* not a JPEG we recognise: keep the bytes */
		}
		else if (d[i + 2] == 'w' && d[i + 3] == 'b' && stream < 100)
		{
			if (!audio[stream])
			{
				snprintf(name, sizeof name, "%s/stream%02d_audio.raw", dir, stream);
				audio[stream] = fopen(name, "wb");
			}
			if (audio[stream])
			{
				fwrite(d + i + 8, 1, len, audio[stream]);
				audioBytes[stream] += len;
			}
		}
		i += 8 + (size_t)len + (len & 1);
	}
	for (int s = 0; s < 100; s++)
		if (audio[s])
		{
			fclose(audio[s]);
			sub.count++;
		}
	wrote = sub.count;
	o->count += wrote;
	return wrote;
}

/* ---------------------------------------------------------------- PTX */

/* The header is 44 bytes; the width and height are looked for in it by the
 * size they imply: header + w * h * (1 or 2) bytes, plus a 256-entry BGR555
 * palette for 8 bpp. Pixels are BGR555 with bit 15 = transparent (as the
 * graphics engine reads them). */
/* Decodes a texture to RGBA (malloc'd); false when the header layout is not recognised. */
static int DecodePtx(const uint8_t* d, size_t n, uint8_t** rgbaOut, uint32_t* wOut, uint32_t* hOut)
{
	enum { HDR = 44 };

	if (n <= HDR)
		return 0;
	for (int step = 4; step >= 2; step -= 2)
		for (int off = 0; off + step * 2 <= HDR; off += step)
		{
			uint32_t w = step == 4 ? Le32(d + off) : Le16(d + off), h = step == 4 ? Le32(d + off + 4) : Le16(d + off + 2);

			if (w < 4 || h < 4 || w > 2048 || h > 2048)
				continue;
			for (int bpp = 8; bpp <= 16; bpp += 8)
			{
				size_t need = (size_t)HDR + (size_t)w * h * (bpp / 8) + (bpp == 8 ? 512 : 0);
				uint8_t* rgba;

				if (n < need || n > need + 2048)
					continue;
				rgba = (uint8_t*)malloc((size_t)w * h * 4);
				if (!rgba)
					return 0;
				for (size_t i = 0; i < (size_t)w * h; i++)
				{
					uint16_t c = bpp == 16 ? Le16(d + HDR + i * 2) : Le16(d + HDR + (size_t)d[HDR + 512 + i] * 2);

					rgba[i * 4]		= (uint8_t)((c & 31) << 3 | (c & 31) >> 2);
					rgba[i * 4 + 1] = (uint8_t)((c >> 5 & 31) << 3 | (c >> 5 & 31) >> 2);
					rgba[i * 4 + 2] = (uint8_t)((c >> 10 & 31) << 3 | (c >> 10 & 31) >> 2);
					rgba[i * 4 + 3] = c & 0x8000 ? 0 : 255;
				}
				*rgbaOut = rgba;
				*wOut	 = w;
				*hOut	 = h;
				return 1;
			}
		}
	return 0;
}

static int ExportPtx(Out* o, const char* stem, const uint8_t* d, size_t n)
{
	enum
	{
		HDR = 44
	};
	char name[300];
	uint8_t* rgba;
	uint32_t w, h;

	if (n <= HDR)
		return 0;
	if (DecodePtx(d, n, &rgba, &w, &h))
	{
		snprintf(name, sizeof name, "%s/%s.png", o->dir, stem);
		if (Resources_WritePng(name, rgba, w, h))
			o->count++;
		free(rgba);
		return 1;
	}
	/* header layout not recognised: keep the pixels' bytes as they are */
	snprintf(name, sizeof name, "%s.raw", stem);
	Emit(o, name, d + HDR, n - HDR);
	return 0;
}

/* ---------------------------------------------------------------- VFF */

static int ExportVff(Out* o, const char* stem, const uint8_t* d, size_t n)
{
	uint32_t nsec;
	size_t	 off = 0x400;
	char	 name[300];

	if (n >= 0x400 && d[0] == 'v' && d[1] == 'f')
	{
		nsec = Le32(d + 0x2C);
		for (uint32_t s = 0; s < nsec && s < 8; s++)
		{
			uint32_t size = Le32(d + 0x34 + s * 0x10);

			if (!size || off + size > n)
				break;
			snprintf(name, sizeof name, "%s_section%u.bin", stem, s);
			Emit(o, name, d + off, size);
			off += size;
		}
	}
	/* whatever else the file holds: scan the whole thing for known formats */
	{
		char sub[300];
		int	 w, j;

		snprintf(sub, sizeof sub, "%s_wav", stem);
		w = ScanWavs(o, sub, d, n);
		snprintf(sub, sizeof sub, "%s_img", stem);
		j = ScanJpegs(o, sub, d, n);
		for (size_t i = 0; i + 8 < n; i++)
			if (d[i] == 'M' && !memcmp(d + i, "MIAV", 4))
			{
				snprintf(sub, sizeof sub, "%s_%zx", stem, i);
				ExportMiav(o, sub, d + i, n - i);
				break;
			}
		(void)w;
		(void)j;
	}
	return o->count;
}

/* ---------------------------------------------------------------- entry points */

int Resources_Handles(const char* name)
{
	const char* e = Ext(name);

	return !strcasecmp(e, ".vff") || !strcasecmp(e, ".mjp") || !strcasecmp(e, ".mjv") || !strcasecmp(e, ".ptx") ||
		   !strcasecmp(e, ".snd");
}

int Resources_Export(const char* name, const uint8_t* data, size_t size, const char* outDir)
{
	Out		 o;
	const char* slash = strrchr(name, '/');
	const char* e	  = Ext(name);
	char*	 dot;

	if (!data || !size || !Resources_Handles(name))
		return 0;
	MakeDirs(outDir);
	o.dir	= outDir;
	o.count = 0;
	snprintf(o.base, sizeof o.base, "%s", slash ? slash + 1 : name);
	if ((dot = strrchr(o.base, '.')) != NULL)
		*dot = 0;
	if (!strcasecmp(e, ".snd"))
		Emit(&o, size > 4 && !memcmp(data, "RIFF", 4) ? "sound.wav" : "sound.raw", data, size);
	else if (!strcasecmp(e, ".ptx"))
		ExportPtx(&o, o.base, data, size);
	else if (!strcasecmp(e, ".vff"))
		ExportVff(&o, o.base, data, size);
	else /* .mjp / .mjv */
	{
		size_t i = 0;

		while (i + 4 < size && memcmp(data + i, "MIAV", 4) && i < 256)
			i++;
		if (i + 4 < size && !memcmp(data + i, "MIAV", 4))
			ExportMiav(&o, o.base, data + i, size - i);
		else
			ScanJpegs(&o, o.base, data, size);
	}
	return o.count;
}

/* ---------------------------------------------------------------- preview and conversion */

typedef struct
{
	uint8_t** frame; /* malloc'd JPEG per video frame */
	size_t* length;
	int count, capacity;
	uint32_t width, height;
	size_t audioBytes;
} Movie;

static void MovieFree(Movie* m)
{
	for (int i = 0; i < m->count; i++)
		free(m->frame[i]);
	free(m->frame);
	free(m->length);
	memset(m, 0, sizeof(*m));
}

static int MovieAdd(Movie* m, uint8_t* jpeg, size_t n)
{
	if (m->count == m->capacity)
	{
		int cap		= m->capacity ? m->capacity * 2 : 64;
		uint8_t** f = (uint8_t**)realloc(m->frame, (size_t)cap * sizeof(*f));
		size_t* l	= (size_t*)realloc(m->length, (size_t)cap * sizeof(*l));

		if (f)
			m->frame = f;
		if (l)
			m->length = l;
		if (!f || !l)
			return 0;
		m->capacity = cap;
	}
	m->frame[m->count]	= jpeg;
	m->length[m->count] = n;
	m->count++;
	return 1;
}

/* The picture size from the first start-of-frame marker. */
static int JpegSize(const uint8_t* d, size_t n, uint32_t* w, uint32_t* h)
{
	size_t i = 2;

	while (i + 9 < n)
	{
		if (d[i] != 0xFF)
			return 0;
		if (d[i + 1] >= 0xC0 && d[i + 1] <= 0xC3)
		{
			*h = (uint32_t)(d[i + 5] << 8 | d[i + 6]);
			*w = (uint32_t)(d[i + 7] << 8 | d[i + 8]);
			return *w && *h;
		}
		i += 2 + (size_t)(d[i + 2] << 8 | d[i + 3]);
	}
	return 0;
}

/* The video frames of a MIAV movie, each as a complete JPEG (see FixFrame). */
static int ReadMovie(const uint8_t* data, size_t size, Movie* m, int maxFrames)
{
	size_t i = 0;

	memset(m, 0, sizeof(*m));
	while (i + 4 < size && memcmp(data + i, "MIAV", 4) && i < 256)
		i++;
	if (i + 4 >= size || memcmp(data + i, "MIAV", 4))
		return 0;
	data += i;
	size -= i;
	for (i = 0; i + 8 <= size;)
	{
		if (!(data[i] >= '0' && data[i] <= '9' && data[i + 1] >= '0' && data[i + 1] <= '9') ||
			!((data[i + 2] == 'd' && data[i + 3] == 'c') || (data[i + 2] == 'w' && data[i + 3] == 'b')) ||
			Le32(data + i + 4) > size - i - 8)
		{
			if (m->count)
				break;
			i++;
			continue;
		}
		uint32_t len = Le32(data + i + 4);

		if (data[i + 2] == 'd')
		{
			size_t fixedLen = 0;
			uint8_t* fixed	= FixFrame(data + i + 8, len, &fixedLen);

			if (!fixed)
			{
				fixed = (uint8_t*)malloc(len);
				if (fixed)
					memcpy(fixed, data + i + 8, len);
				fixedLen = len;
			}
			if (!fixed || !MovieAdd(m, fixed, fixedLen))
			{
				free(fixed);
				break;
			}
			if (!m->width)
				JpegSize(fixed, fixedLen, &m->width, &m->height);
			if (maxFrames && m->count >= maxFrames)
				break;
		}
		else
			m->audioBytes += len;
		i += 8 + (size_t)len + (len & 1);
	}
	return m->count;
}

typedef struct
{
	uint8_t* p;
	size_t n, cap;
} Buf;

static void BufPut(Buf* b, const void* d, size_t n)
{
	if (b->n + n > b->cap)
	{
		size_t cap = b->cap ? b->cap : 1 << 16;

		while (cap < b->n + n)
			cap *= 2;
		b->p   = (uint8_t*)realloc(b->p, cap);
		b->cap = cap;
	}
	if (b->p)
		memcpy(b->p + b->n, d, n);
	b->n += n;
}

static void BufLe32(Buf* b, uint32_t v)
{
	uint8_t t[4] = {(uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)};

	BufPut(b, t, 4);
}

static void BufLe16(Buf* b, uint16_t v)
{
	uint8_t t[2] = {(uint8_t)v, (uint8_t)(v >> 8)};

	BufPut(b, t, 2);
}

/* Motion-JPEG in an AVI: plays in VLC, Windows, Android and most editors. */
static int WriteMjpegAvi(const char* path, const Movie* m, int fps)
{
	Buf b = {0};
	size_t riffSizeAt, moviSizeAt, moviStart, moviEnd, maxFrame = 0;
	uint32_t* offsets = (uint32_t*)malloc((size_t)m->count * sizeof(uint32_t));
	int ok;

	if (!offsets)
		return 0;
	for (int i = 0; i < m->count; i++)
		maxFrame = m->length[i] > maxFrame ? m->length[i] : maxFrame;
	BufPut(&b, "RIFF", 4);
	riffSizeAt = b.n;
	BufLe32(&b, 0);
	BufPut(&b, "AVI LIST", 8);
	BufLe32(&b, 4 + 8 + 56 + 12 + 8 + 56 + 8 + 40);
	BufPut(&b, "hdrlavih", 8);
	BufLe32(&b, 56);
	BufLe32(&b, (uint32_t)(1000000 / fps));
	BufLe32(&b, (uint32_t)(maxFrame * (size_t)fps));
	BufLe32(&b, 0);
	BufLe32(&b, 0x10);
	BufLe32(&b, (uint32_t)m->count);
	BufLe32(&b, 0);
	BufLe32(&b, 1);
	BufLe32(&b, (uint32_t)maxFrame);
	BufLe32(&b, m->width);
	BufLe32(&b, m->height);
	for (int i = 0; i < 4; i++)
		BufLe32(&b, 0);
	BufPut(&b, "LIST", 4);
	BufLe32(&b, 4 + 8 + 56 + 8 + 40);
	BufPut(&b, "strlstrh", 8);
	BufLe32(&b, 56);
	BufPut(&b, "vidsMJPG", 8);
	BufLe32(&b, 0);
	BufLe32(&b, 0);
	BufLe32(&b, 0);
	BufLe32(&b, 1);
	BufLe32(&b, (uint32_t)fps);
	BufLe32(&b, 0);
	BufLe32(&b, (uint32_t)m->count);
	BufLe32(&b, (uint32_t)maxFrame);
	BufLe32(&b, 0xFFFFFFFFu);
	BufLe32(&b, 0);
	BufLe16(&b, 0);
	BufLe16(&b, 0);
	BufLe16(&b, (uint16_t)m->width);
	BufLe16(&b, (uint16_t)m->height);
	BufPut(&b, "strf", 4);
	BufLe32(&b, 40);
	BufLe32(&b, 40);
	BufLe32(&b, m->width);
	BufLe32(&b, m->height);
	BufLe16(&b, 1);
	BufLe16(&b, 24);
	BufPut(&b, "MJPG", 4);
	BufLe32(&b, m->width * m->height * 3);
	for (int i = 0; i < 4; i++)
		BufLe32(&b, 0);
	BufPut(&b, "LIST", 4);
	moviSizeAt = b.n;
	BufLe32(&b, 0);
	BufPut(&b, "movi", 4);
	moviStart = b.n - 4;
	for (int i = 0; i < m->count; i++)
	{
		offsets[i] = (uint32_t)(b.n - moviStart);
		BufPut(&b, "00dc", 4);
		BufLe32(&b, (uint32_t)m->length[i]);
		BufPut(&b, m->frame[i], m->length[i]);
		if (m->length[i] & 1)
			BufPut(&b, "", 1);
	}
	moviEnd = b.n;
	BufPut(&b, "idx1", 4);
	BufLe32(&b, (uint32_t)m->count * 16);
	for (int i = 0; i < m->count; i++)
	{
		BufPut(&b, "00dc", 4);
		BufLe32(&b, 0x10);
		BufLe32(&b, offsets[i]);
		BufLe32(&b, (uint32_t)m->length[i]);
	}
	if (b.p)
	{
		uint32_t riff	 = (uint32_t)(b.n - 8);
		uint32_t moviLen = (uint32_t)(moviEnd - moviSizeAt - 4);

		for (int i = 0; i < 4; i++)
		{
			b.p[riffSizeAt + (size_t)i] = (uint8_t)(riff >> (8 * i));
			b.p[moviSizeAt + (size_t)i] = (uint8_t)(moviLen >> (8 * i));
		}
	}
	ok = b.p && WriteFile(path, b.p, b.n);
	free(b.p);
	free(offsets);
	return ok;
}

void Resources_PreviewFree(ResPreview* p)
{
	free(p->rgba);
	free(p->jpeg);
	free(p->wav);
	memset(p, 0, sizeof(*p));
}

static int Printable(const uint8_t* d, size_t n)
{
	for (size_t i = 0; i < n; i++)
		if (d[i] < 9 || (d[i] > 13 && d[i] < 32) || d[i] >= 127)
			return 0;
	return n > 0;
}

int Resources_Preview(const char* name, const uint8_t* data, size_t size, ResPreview* out)
{
	const char* e = Ext(name);
	size_t head	  = size < 4096 ? size : 4096;

	memset(out, 0, sizeof(*out));
	if (!data || !size)
		return 0;
	if (!strcasecmp(e, ".ptx") && DecodePtx(data, size, &out->rgba, &out->width, &out->height))
		out->kind = RES_PREVIEW_IMAGE;
	else if ((!strcasecmp(e, ".mjp") || !strcasecmp(e, ".mjv")))
	{
		Movie m;

		if (ReadMovie(data, size, &m, 0) > 0)
		{
			out->kind	  = RES_PREVIEW_MOVIE;
			out->frames	  = m.count;
			out->width	  = m.width;
			out->height	  = m.height;
			out->jpegSize = m.length[0];
			out->jpeg	  = m.frame[0];
			m.frame[0]	  = NULL;
		}
		MovieFree(&m);
	}
	else if (!strcasecmp(e, ".snd") && size > 44 && !memcmp(data, "RIFF", 4))
	{
		out->wav = (uint8_t*)malloc(size);
		if (out->wav)
		{
			memcpy(out->wav, data, size);
			out->wavSize = size;
			out->kind	 = RES_PREVIEW_SOUND;
		}
	}
	else if (size > 8 && !memcmp(data, "RIFF", 4) && !memcmp(data + 8, "WAVE", 4))
	{
		out->wav = (uint8_t*)malloc(size);
		if (out->wav)
		{
			memcpy(out->wav, data, size);
			out->wavSize = size;
			out->kind	 = RES_PREVIEW_SOUND;
		}
	}
	else if (size > 4 && data[0] == 0xFF && data[1] == 0xD8)
	{
		out->jpeg = (uint8_t*)malloc(size);
		if (out->jpeg)
		{
			memcpy(out->jpeg, data, size);
			out->jpegSize = size;
			JpegSize(data, size, &out->width, &out->height);
			out->kind = RES_PREVIEW_IMAGE_JPEG;
		}
	}
	if (out->kind == RES_PREVIEW_NONE && Printable(data, head))
	{
		snprintf(out->text, sizeof out->text, "%.*s", (int)(head < sizeof out->text - 1 ? head : sizeof out->text - 1),
				 (const char*)data);
		out->kind = RES_PREVIEW_TEXT;
	}
	return out->kind != RES_PREVIEW_NONE;
}

int Resources_Convert(const char* name, const uint8_t* data, size_t size, const char* outDir, int fps, char* written,
					  size_t writtenSize)
{
	const char* slash = strrchr(name, '/');
	const char* e	  = Ext(name);
	char stem[200], path[1400];
	char* dot;

	if (!data || !size)
		return 0;
	MakeDirs(outDir);
	snprintf(stem, sizeof stem, "%s", slash ? slash + 1 : name);
	if ((dot = strrchr(stem, '.')) != NULL)
		*dot = 0;
	if (!strcasecmp(e, ".ptx"))
	{
		uint8_t* rgba;
		uint32_t w, h;
		int ok = 0;

		if (DecodePtx(data, size, &rgba, &w, &h))
		{
			snprintf(path, sizeof path, "%s/%s.png", outDir, stem);
			ok = Resources_WritePng(path, rgba, w, h);
			free(rgba);
		}
		if (ok && written)
			snprintf(written, writtenSize, "%s", path);
		return ok;
	}
	if (!strcasecmp(e, ".snd") && size > 44 && !memcmp(data, "RIFF", 4))
	{
		snprintf(path, sizeof path, "%s/%s.wav", outDir, stem);
		if (written)
			snprintf(written, writtenSize, "%s", path);
		return WriteFile(path, data, size);
	}
	if (!strcasecmp(e, ".mjp") || !strcasecmp(e, ".mjv"))
	{
		Movie m;
		int ok = 0;

		if (ReadMovie(data, size, &m, 0) > 0 && m.width && m.height)
		{
			snprintf(path, sizeof path, "%s/%s.avi", outDir, stem);
			ok = WriteMjpegAvi(path, &m, fps < 1 ? 15 : fps > 60 ? 60 : fps);
			if (ok && written)
				snprintf(written, writtenSize, "%s", path);
		}
		MovieFree(&m);
		return ok;
	}
	return 0;
}

int Resources_Convertible(const char* name)
{
	const char* e = Ext(name);

	return !strcasecmp(e, ".ptx") || !strcasecmp(e, ".snd") || !strcasecmp(e, ".mjp") || !strcasecmp(e, ".mjv");
}
