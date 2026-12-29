/* SPDX-License-Identifier: 0BSD */
/* Reads and writes PNG pictures, from the PNG specification and RFC 1950 and 1951.
 * Interlaced ones and 16 bits per channel aren't supported yet. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gfx.h"

struct bits {
	const uint8_t *in, *end;
	uint32_t hold;
	int count;
	bool bad;
};

struct huffman {
	uint16_t count[16];	/* codes of each length */
	uint16_t symbol[288];	/* in the order of their codes */
};

static unsigned
bits_get(struct bits *b, int n)
{
	unsigned v;

	while (b->count < n) {
		if (b->in == b->end) {
			b->bad = true;
			return 0;
		}
		b->hold |= (uint32_t)*b->in++ << b->count;
		b->count += 8;
	}
	v = b->hold & ((1u << n) - 1);
	b->hold >>= n;
	b->count -= n;
	return v;
}

static bool
huffman_make(struct huffman *h, const uint8_t *length, int n)
{
	uint16_t offset[16];
	int i, left = 1;

	memset(h, 0, sizeof(*h));
	for (i = 0; i < n; i++)
		h->count[length[i]]++;
	h->count[0] = 0;
	for (i = 1; i < 16; i++) {
		left = left * 2 - h->count[i];
		if (left < 0)
			return false;	/* more codes than fit */
	}
	offset[1] = 0;
	for (i = 1; i < 15; i++)
		offset[i + 1] = offset[i] + h->count[i];
	for (i = 0; i < n; i++)
		if (length[i] != 0)
			h->symbol[offset[length[i]]++] = i;
	return true;
}

static int
huffman_get(struct huffman *h, struct bits *b)
{
	int code = 0, first = 0, index = 0, length;

	for (length = 1; length < 16; length++) {
		code |= bits_get(b, 1);
		if (b->bad)
			return -1;
		if (code - first < h->count[length])
			return h->symbol[index + code - first];
		index += h->count[length];
		first = (first + h->count[length]) << 1;
		code <<= 1;
	}
	b->bad = true;
	return -1;
}

static bool
inflate(const uint8_t *in, size_t size, uint8_t *out, size_t room)
{
	static const uint16_t len_base[] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15,
	    17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195,
	    227, 258 };
	static const uint8_t len_extra[] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1,
	    2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
	static const uint16_t dist_base[] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25,
	    33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049,
	    3073, 4097, 6145, 8193, 12289, 16385, 24577 };
	static const uint8_t order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11,
	    4, 12, 3, 13, 2, 14, 1, 15 };
	struct bits b = { .in = in + 2, .end = in + size };
	struct huffman lit, dist;
	uint8_t length[320];
	size_t at = 0;
	int last, i, n;

	if (size < 2 || (in[0] & 15) != 8 || (in[1] & 32) != 0)
		return false;
	do {
		last = bits_get(&b, 1);
		switch (bits_get(&b, 2)) {
		case 0:
			b.hold = 0;
			b.count = 0;
			if (b.end - b.in < 4)
				return false;
			n = b.in[0] | b.in[1] << 8;
			b.in += 4;
			if (b.end - b.in < n || room - at < (size_t)n)
				return false;
			memcpy(out + at, b.in, n);
			b.in += n;
			at += n;
			continue;
		case 1:
			for (i = 0; i < 288; i++)
				length[i] = i < 144 ? 8 : i < 256 ? 9 :
				    i < 280 ? 7 : 8;
			huffman_make(&lit, length, 288);
			memset(length, 5, 30);
			huffman_make(&dist, length, 30);
			break;
		case 2: {
			int nlit = bits_get(&b, 5) + 257;
			int ndist = bits_get(&b, 5) + 1;
			int ncode = bits_get(&b, 4) + 4;

			if (nlit > 286 || ndist > 30)
				return false;
			memset(length, 0, sizeof(length));
			for (i = 0; i < ncode; i++)
				length[order[i]] = bits_get(&b, 3);
			if (!huffman_make(&lit, length, 19))
				return false;
			for (i = 0; i < nlit + ndist;) {
				int sym = huffman_get(&lit, &b), value = 0;

				if (sym < 0)
					return false;
				if (sym < 16) {
					length[i++] = sym;
					continue;
				}
				if (sym == 16) {
					if (i == 0)
						return false;
					value = length[i - 1];
					n = 3 + bits_get(&b, 2);
				} else if (sym == 17)
					n = 3 + bits_get(&b, 3);
				else
					n = 11 + bits_get(&b, 7);
				if (i + n > nlit + ndist)
					return false;
				while (n-- > 0)
					length[i++] = value;
			}
			if (!huffman_make(&dist, length + nlit, ndist) ||
			    !huffman_make(&lit, length, nlit))
				return false;
			break;
		}
		default:
			return false;
		}
		for (;;) {
			int sym = huffman_get(&lit, &b);
			size_t back;

			if (sym < 0)
				return false;
			if (sym == 256)
				break;
			if (sym < 256) {
				if (at == room)
					return false;
				out[at++] = sym;
				continue;
			}
			sym -= 257;
			if (sym > 28)
				return false;
			n = len_base[sym] + bits_get(&b, len_extra[sym]);
			sym = huffman_get(&dist, &b);
			if (sym < 0 || sym > 29)
				return false;
			back = dist_base[sym] +
			    bits_get(&b, sym < 2 ? 0 : sym / 2 - 1);
			if (b.bad || back > at || room - at < (size_t)n)
				return false;
			for (; n > 0; n--, at++)
				out[at] = out[at - back];
		}
	} while (!last && !b.bad);
	return !b.bad && at == room;
}

static uint32_t
be32(const uint8_t *p)
{
	return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3];
}

static int
paeth(int a, int b, int c)
{
	int p = a + b - c, pa = abs(p - a), pb = abs(p - b), pc = abs(p - c);

	return pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
}

struct surface *
png_decode(const uint8_t *data, unsigned long size)
{
	static const uint8_t magic[8] = { 137, 'P', 'N', 'G', 13, 10, 26, 10 };
	static const int per_pixel[] = { 1, 0, 3, 1, 2, 0, 4 };
	uint32_t palette[256] = { 0 };
	uint8_t *packed = NULL, *raw = NULL;
	struct surface *s = NULL;
	size_t npacked = 0, at, row = 0;
	uint32_t w = 0, h = 0, x, y;
	int type = 0, n = 0, i;

	if (size < 8 || memcmp(data, magic, 8) != 0)
		return NULL;
	packed = malloc(size);
	if (packed == NULL)
		return NULL;
	for (at = 8; size - at >= 12;) {
		uint32_t len = be32(data + at);
		const uint8_t *id = data + at + 4, *p = data + at + 8;

		if (len > size - at - 12)
			goto out;
		if (memcmp(id, "IHDR", 4) == 0 && len == 13) {
			w = be32(p);
			h = be32(p + 4);
			type = p[9];
			if (p[8] != 8 || type > 6 || per_pixel[type] == 0 ||
			    p[12] != 0 || w == 0 || h == 0 || w > 16384 ||
			    h > 16384)
				goto out;
			n = per_pixel[type];
		} else if (memcmp(id, "PLTE", 4) == 0) {
			for (i = 0; i < 256 && (uint32_t)i * 3 + 2 < len; i++)
				palette[i] = 0xff000000 | p[i * 3] << 16 |
				    p[i * 3 + 1] << 8 | p[i * 3 + 2];
		} else if (memcmp(id, "tRNS", 4) == 0 && type == 3) {
			for (i = 0; i < 256 && (uint32_t)i < len; i++)
				palette[i] = (palette[i] & 0xffffff) |
				    (uint32_t)p[i] << 24;
		} else if (memcmp(id, "IDAT", 4) == 0) {
			memcpy(packed + npacked, p, len);
			npacked += len;
		} else if (memcmp(id, "IEND", 4) == 0)
			break;
		at += 12 + (size_t)len;
	}
	if (n == 0)
		goto out;
	row = (size_t)w * n + 1;
	raw = malloc(row * h);
	if (raw == NULL || !inflate(packed, npacked, raw, row * h))
		goto out;
	s = surface_new(w, h);
	if (s == NULL)
		goto out;
	for (y = 0; y < h; y++) {
		uint8_t *cur = raw + y * row + 1, *up = cur - row;
		int filter = cur[-1];

		for (x = 0; x < row - 1; x++) {
			int a = x >= (uint32_t)n ? cur[x - n] : 0;
			int b = y > 0 ? up[x] : 0;
			int c = y > 0 && x >= (uint32_t)n ? up[x - n] : 0;

			cur[x] += filter == 1 ? a : filter == 2 ? b :
			    filter == 3 ? (a + b) / 2 :
			    filter == 4 ? paeth(a, b, c) : 0;
		}
		for (x = 0; x < w; x++) {
			uint8_t *p = cur + x * n;
			uint32_t c;

			if (type == 3)
				c = palette[p[0]];
			else if (type == 0 || type == 4)
				c = (uint32_t)(type == 4 ? p[1] : 255) << 24 |
				    p[0] * 0x010101u;
			else
				c = (uint32_t)(type == 6 ? p[3] : 255) << 24 |
				    p[0] << 16 | p[1] << 8 | p[2];
			s->px[(size_t)y * s->stride + x] = premultiply(c);
		}
	}
out:
	free(raw);
	free(packed);
	return s;
}

struct surface *
png_load(const char *path)
{
	struct surface *s = NULL;
	uint8_t *data = NULL;
	long size;
	FILE *f;

	f = fopen(path, "rb");
	if (f == NULL)
		return NULL;
	if (fseek(f, 0, SEEK_END) == 0 && (size = ftell(f)) > 0 &&
	    size < 64l << 20 && fseek(f, 0, SEEK_SET) == 0 &&
	    (data = malloc(size)) != NULL &&
	    fread(data, 1, size, f) == (size_t)size)
		s = png_decode(data, size);
	free(data);
	fclose(f);
	return s;
}

/* ---- Writing ---- */

struct out {
	uint8_t *data;
	size_t n, room;
	uint32_t hold;
	int count;
	bool bad;
};

static void
out_byte(struct out *o, uint8_t b)
{
	if (o->n == o->room) {
		size_t room = o->room > 0 ? o->room * 2 : 65536;
		uint8_t *more = realloc(o->data, room);

		if (more == NULL) {
			o->bad = true;
			return;
		}
		o->data = more;
		o->room = room;
	}
	o->data[o->n++] = b;
}

static void
out_bits(struct out *o, uint32_t v, int n)
{
	o->hold |= v << o->count;
	o->count += n;
	while (o->count >= 8) {
		out_byte(o, o->hold & 255);
		o->hold >>= 8;
		o->count -= 8;
	}
}

/* One of deflate's fixed codes, whose first bit is the highest one. */
static void
out_symbol(struct out *o, int sym)
{
	int code, n, i, back = 0;

	if (sym < 144)
		code = 0x30 + sym, n = 8;
	else if (sym < 256)
		code = 0x190 + sym - 144, n = 9;
	else if (sym < 280)
		code = sym - 256, n = 7;
	else
		code = 0xc0 + sym - 280, n = 8;
	for (i = 0; i < n; i++)
		back |= (code >> i & 1) << (n - 1 - i);
	out_bits(o, back, n);
}

/* Compress by looking for what has been there before. */
static void
deflate(struct out *o, const uint8_t *in, size_t size)
{
	static const uint16_t len_base[] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15,
	    17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195,
	    227, 258 };
	static const uint16_t dist_base[] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25,
	    33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049,
	    3073, 4097, 6145, 8193, 12289, 16385, 24577 };
	size_t *seen = calloc(65536, sizeof(*seen));	/* place + 1 */
	uint32_t a = 1, b = 0;
	size_t at = 0, i;

	out_byte(o, 0x78);
	out_byte(o, 0x01);
	out_bits(o, 1, 1);
	out_bits(o, 1, 2);
	while (at < size) {
		size_t len = 0, from = 0;
		int s, d;

		if (seen != NULL && size - at >= 4) {
			uint32_t v = in[at] | in[at + 1] << 8 |
			    in[at + 2] << 16 | (uint32_t)in[at + 3] << 24;
			uint32_t h = v * 2654435761u >> 16;

			from = seen[h];
			seen[h] = at + 1;
			if (from != 0 && at - (from - 1) <= 32768)
				while (len < 258 && at + len < size &&
				    in[from - 1 + len] == in[at + len])
					len++;
		}
		if (len < 4) {
			out_symbol(o, in[at++]);
			continue;
		}
		for (s = 28; len_base[s] > len; s--)
			;
		out_symbol(o, 257 + s);
		out_bits(o, (uint32_t)(len - len_base[s]), s < 8 || s == 28 ?
		    0 : (s - 4) / 4);
		from = at - (from - 1);
		for (d = 29; dist_base[d] > from; d--)
			;
		for (s = 0, i = 0; i < 5; i++)
			s |= (d >> i & 1) << (4 - i);
		out_bits(o, s, 5);
		out_bits(o, (uint32_t)(from - dist_base[d]), d < 2 ? 0 :
		    d / 2 - 1);
		at += len;
	}
	out_symbol(o, 256);
	out_bits(o, 0, 7);		/* up to a whole byte */
	free(seen);
	for (i = 0; i < size; i++) {
		a = (a + in[i]) % 65521;
		b = (b + a) % 65521;
	}
	out_byte(o, b >> 8);
	out_byte(o, b);
	out_byte(o, a >> 8);
	out_byte(o, a);
}

static bool
chunk(FILE *f, const char *type, const uint8_t *data, uint32_t n)
{
	uint8_t head[8] = { n >> 24, n >> 16, n >> 8, n }, tail[4];
	uint32_t crc = 0xffffffff, i, k;

	memcpy(head + 4, type, 4);
	for (i = 0; i < n + 4; i++) {
		crc ^= i < 4 ? head[4 + i] : data[i - 4];
		for (k = 0; k < 8; k++)
			crc = crc >> 1 ^ (crc & 1 ? 0xedb88320 : 0);
	}
	crc = ~crc;
	for (i = 0; i < 4; i++)
		tail[i] = crc >> (24 - 8 * i);
	return fwrite(head, 1, 8, f) == 8 &&
	    (n == 0 || fwrite(data, 1, n, f) == n) &&
	    fwrite(tail, 1, 4, f) == 4;
}

bool
png_save(const char *path, const struct surface *s)
{
	uint8_t head[13] = { s->w >> 24, s->w >> 16, s->w >> 8, s->w,
	    s->h >> 24, s->h >> 16, s->h >> 8, s->h, 8, 2, 0, 0, 0 };
	size_t row = (size_t)s->w * 3 + 1;
	uint8_t *raw = malloc(row * s->h);
	struct out o = { 0 };
	bool ok = false;
	int x, y, c;
	FILE *f;

	if (raw == NULL)
		return false;
	/* Without the alpha: pictures of the screen and drawings have none.
	 * Each pixel is stored as what differs from the one before it. */
	for (y = 0; y < s->h; y++) {
		const uint32_t *px = s->px + (size_t)y * s->stride;
		uint8_t *to = raw + y * row;

		*to++ = 1;
		for (x = 0; x < s->w; x++)
			for (c = 16; c >= 0; c -= 8)
				*to++ = (px[x] >> c) - (x > 0 ?
				    px[x - 1] >> c : 0);
	}
	deflate(&o, raw, row * s->h);
	free(raw);
	f = o.bad ? NULL : fopen(path, "wb");
	if (f != NULL) {
		ok = fwrite("\211PNG\r\n\032\n", 1, 8, f) == 8 &&
		    chunk(f, "IHDR", head, 13) &&
		    chunk(f, "IDAT", o.data, (uint32_t)o.n) &&
		    chunk(f, "IEND", NULL, 0);
		ok = fclose(f) == 0 && ok;
	}
	free(o.data);
	return ok;
}

struct surface *
picture_load(const char *path)
{
	struct surface *s = png_load(path);

	return s != NULL ? s : jpeg_load(path);
}
