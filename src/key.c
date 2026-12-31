/* SPDX-License-Identifier: 0BSD */
/* From a Wi-Fi password to a key: PBKDF2 with SHA-1 (RFC 8018, FIPS 180-4) */
#include <string.h>

#include "accounts.h"
#include "net.h"

void
forget(void *p, size_t n)
{
	volatile char *c = p;

	while (n-- > 0)
		*c++ = 0;
}

struct sha1 {
	uint32_t h[5];
	uint8_t block[64];
	size_t n;
	uint64_t all;
};

static uint32_t
turn(uint32_t x, int by)
{
	return x << by | x >> (32 - by);
}

static void
sha1_block(uint32_t h[5], const uint8_t *p)
{
	uint32_t w[80], a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
	int i;

	for (i = 0; i < 16; i++)
		w[i] = (uint32_t)p[i * 4] << 24 | (uint32_t)p[i * 4 + 1] << 16 |
		    (uint32_t)p[i * 4 + 2] << 8 | p[i * 4 + 3];
	for (; i < 80; i++)
		w[i] = turn(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
	for (i = 0; i < 80; i++) {
		uint32_t f = i < 20 ? ((b & c) | (~b & d)) + 0x5a827999 :
		    i < 40 ? (b ^ c ^ d) + 0x6ed9eba1 :
		    i < 60 ? ((b & c) | (b & d) | (c & d)) + 0x8f1bbcdc :
		    (b ^ c ^ d) + 0xca62c1d6;

		f += turn(a, 5) + e + w[i];
		e = d;
		d = c;
		c = turn(b, 30);
		b = a;
		a = f;
	}
	h[0] += a;
	h[1] += b;
	h[2] += c;
	h[3] += d;
	h[4] += e;
}

static void
sha1_start(struct sha1 *s)
{
	*s = (struct sha1){ .h = { 0x67452301, 0xefcdab89, 0x98badcfe,
	    0x10325476, 0xc3d2e1f0 } };
}

static void
sha1_add(struct sha1 *s, const void *data, size_t n)
{
	const uint8_t *p = data;

	s->all += n;
	while (n-- > 0) {
		s->block[s->n++] = *p++;
		if (s->n == 64) {
			sha1_block(s->h, s->block);
			s->n = 0;
		}
	}
}

static void
sha1_end(struct sha1 *s, uint8_t out[20])
{
	uint64_t bits = s->all * 8;
	uint8_t size[8];
	int i;

	for (i = 0; i < 8; i++)
		size[i] = (uint8_t)(bits >> (56 - i * 8));
	sha1_add(s, "\x80", 1);
	while (s->n != 56)
		sha1_add(s, "", 1);
	sha1_add(s, size, 8);
	for (i = 0; i < 20; i++)
		out[i] = (uint8_t)(s->h[i / 4] >> (24 - i % 4 * 8));
}

/* HMAC's two halves only depend on the password, so they are made once. */
static void
hmac(const struct sha1 *inner, const struct sha1 *outer, const void *data,
    size_t n, uint8_t out[20])
{
	struct sha1 s = *inner;

	sha1_add(&s, data, n);
	sha1_end(&s, out);
	s = *outer;
	sha1_add(&s, out, 20);
	sha1_end(&s, out);
}

void
net_key(const char *password, const char *name, size_t length, uint8_t key[32])
{
	uint8_t pad[64] = { 0 }, salt[SPOT_NAME + 4], round[20], sum[20];
	struct sha1 inner, outer;
	size_t n = strlen(password);
	int i, j, part;

	memcpy(pad, password, n > 63 ? 63 : n);
	for (i = 0; i < 64; i++)
		pad[i] ^= 0x36;
	sha1_start(&inner);
	sha1_add(&inner, pad, 64);
	for (i = 0; i < 64; i++)
		pad[i] ^= 0x36 ^ 0x5c;
	sha1_start(&outer);
	sha1_add(&outer, pad, 64);
	length = length > 32 ? 32 : length;
	memcpy(salt, name, length);
	for (part = 1; part <= 2; part++) {
		memcpy(salt + length, (uint8_t[4]){ 0, 0, 0, part }, 4);
		hmac(&inner, &outer, salt, length + 4, round);
		memcpy(sum, round, 20);
		for (i = 1; i < 4096; i++) {
			hmac(&inner, &outer, round, 20, round);
			for (j = 0; j < 20; j++)
				sum[j] ^= round[j];
		}
		memcpy(key + (part - 1) * 20, sum, part == 1 ? 20 : 12);
	}
	forget(pad, sizeof(pad));
	forget(&inner, sizeof(inner));
	forget(&outer, sizeof(outer));
}
