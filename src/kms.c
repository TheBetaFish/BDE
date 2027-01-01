/* SPDX-License-Identifier: 0BSD */
/* See kms.h. The kernel's side of this is only numbers and layouts, which are
 * written down here again, as far as they're used. */
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "desk.h"
#include "gpu.h"
#include "kms.h"

/* ---- What the kernel understands ---- */

struct kms_cap {
	uint64_t what, value;
};
struct kms_mode {
	uint32_t clock;
	uint16_t w, w_sync, w_sync_end, w_total, w_skew;
	uint16_t h, h_sync, h_sync_end, h_total, h_scan;
	uint32_t refresh, flags, type;
	char name[32];
};
struct kms_all {
	uint64_t pictures, scanners, plugs, coders;
	uint32_t npictures, nscanners, nplugs, ncoders;
	uint32_t min_w, max_w, min_h, max_h;
};
struct kms_scanner {			/* it reads a picture for a screen */
	uint64_t plugs;
	uint32_t nplugs, id, picture, x, y, gamma, has_mode;
	struct kms_mode mode;
};
struct kms_coder {
	uint32_t id, type, scanner, scanners, clones;
};
struct kms_plug {			/* where a screen is plugged in */
	uint64_t coders, modes, props, values;
	uint32_t nmodes, nprops, ncoders;
	uint32_t coder, id, type, number, connected, mm_w, mm_h, order, pad;
};
struct kms_picture {
	uint32_t id, w, h, format, flags;
	uint32_t handle[4], stride[4], offset[4];
	uint64_t order[4];
};
struct kms_flip {
	uint32_t scanner, picture, flags, zero;
	uint64_t mine;
};
struct kms_memory {
	uint32_t h, w, bits, flags, handle, stride;
	uint64_t size;
};
struct kms_map {
	uint32_t handle, pad;
	uint64_t offset;
};
struct kms_changed {
	uint32_t picture, flags, color, n;
	uint64_t parts;
};
struct kms_import {
	uint32_t handle, flags;
	int32_t fd;
};
struct kms_close {
	uint32_t handle, pad;
};
struct kms_planes {
	uint64_t ids;
	uint32_t n;
};
struct kms_plane {
	uint32_t id, scanner, picture, scanners, gamma, nformats;
	uint64_t formats;
};
struct kms_props {
	uint64_t ids, values;
	uint32_t n, id, type;
};
struct kms_prop {
	uint64_t values, enums;
	uint32_t id, flags;
	char name[32];
	uint32_t nvalues, nenums;
};
struct kms_blob {
	uint32_t id, size;
	uint64_t data;
};
struct kms_formats {			/* the start of such a blob */
	uint32_t version, flags, nformats, formats_at, norders, orders_at;
};
struct kms_order {
	uint64_t formats;
	uint32_t from, pad;
	uint64_t order;
};
struct kms_event {
	uint32_t type, size;
};

#define KMS_CLOSE	_IOW('d', 0x09, struct kms_close)
#define KMS_GET_CAP	_IOWR('d', 0x0c, struct kms_cap)
#define KMS_SET_CAP	_IOW('d', 0x0d, struct kms_cap)
#define KMS_TAKE	_IO('d', 0x1e)
#define KMS_DROP	_IO('d', 0x1f)
#define KMS_IMPORT	_IOWR('d', 0x2e, struct kms_import)
#define KMS_ALL		_IOWR('d', 0xa0, struct kms_all)
#define KMS_GET_SCANNER	_IOWR('d', 0xa1, struct kms_scanner)
#define KMS_SET_SCANNER	_IOWR('d', 0xa2, struct kms_scanner)
#define KMS_CODER	_IOWR('d', 0xa6, struct kms_coder)
#define KMS_PLUG	_IOWR('d', 0xa7, struct kms_plug)
#define KMS_PROP	_IOWR('d', 0xaa, struct kms_prop)
#define KMS_BLOB	_IOWR('d', 0xac, struct kms_blob)
#define KMS_REMOVE	_IOWR('d', 0xaf, unsigned int)
#define KMS_FLIP	_IOWR('d', 0xb0, struct kms_flip)
#define KMS_CHANGED	_IOWR('d', 0xb1, struct kms_changed)
#define KMS_MEMORY	_IOWR('d', 0xb2, struct kms_memory)
#define KMS_MAP		_IOWR('d', 0xb3, struct kms_map)
#define KMS_FREE	_IOWR('d', 0xb4, uint32_t)
#define KMS_PLANES	_IOWR('d', 0xb5, struct kms_planes)
#define KMS_PLANE	_IOWR('d', 0xb6, struct kms_plane)
#define KMS_ADD		_IOWR('d', 0xb8, struct kms_picture)
#define KMS_PROPS	_IOWR('d', 0xb9, struct kms_props)

enum {
	CAP_MEMORY = 1, CAP_ORDERS = 0x10,	/* to ask for */
	CAP_ALL_PLANES = 2,			/* to ask to be given */
	CONNECTED = 1, PREFERRED = 1 << 3, INTERLACED = 1 << 4,
	WITH_ORDER = 1 << 1, SAY_WHEN = 1, FLIPPED = 2,
	FIRST_PLANE = 1
};
#define IS_PLANE 0xeeeeeeeeu

/* ---- */

enum { MOST = 32, CARDS = 8, LOST = 1000 };

static struct buffer {
	uint32_t id;			/* the kernel's name for the picture */
	uint32_t handle;		/* and for memory of our own */
	uint32_t *px;
	size_t size, stride;
	struct gpu_out *out;		/* instead of px */
	struct region old;		/* what it lacks */
} buffers[2];
static int card = -1;
static uint32_t scanner, plug;
static struct kms_mode mode;
static struct kms_scanner before;	/* what it showed when we came */
static struct kind *kinds;
static int nkinds, shown = -1;		/* the buffer that's on the screen */
static bool away, set, flipping, refused, orders;
static int64_t flipping_since;
static int lost;			/* flips in a row that never said so */

static int
call(int fd, unsigned long what, void *with)
{
	int r;

	do
		r = ioctl(fd, what, with);
	while (r < 0 && (errno == EINTR || errno == EAGAIN));
	return r;
}

static uint64_t
at(const void *p)
{
	return (uint64_t)(uintptr_t)p;
}

/* The screen's plug, with its modes. They're the caller's to free. */
static bool
plug_get(int fd, uint32_t id, struct kms_plug *p, struct kms_mode **modes,
    uint32_t *coders, uint32_t room)
{
	uint32_t want, tries;

	*modes = NULL;
	*p = (struct kms_plug){ .id = id };
	if (call(fd, KMS_PLUG, p) < 0 || p->connected != CONNECTED)
		return false;
	/* Another screen may be plugged in between asking twice. */
	for (tries = 0; tries < 4; tries++) {
		want = p->nmodes;
		if (want == 0 || want > 4096)
			return false;
		free(*modes);
		*modes = calloc(want, sizeof(**modes));
		if (*modes == NULL)
			return false;
		*p = (struct kms_plug){ .id = id, .modes = at(*modes),
		    .nmodes = want, .coders = at(coders), .ncoders = room };
		if (call(fd, KMS_PLUG, p) < 0)
			break;
		if (p->nmodes <= want && p->ncoders <= room)
			return p->connected == CONNECTED && p->nmodes > 0;
	}
	free(*modes);
	*modes = NULL;
	return false;
}

static const struct kms_mode *
mode_best(const struct kms_mode *m, uint32_t n)
{
	const struct kms_mode *best = NULL;
	uint32_t i;

	/* What the screen likes best, which is nearly always how many pixels it
	 * has, or else the largest */
	for (i = 0; i < n; i++) {
		if ((m[i].type & PREFERRED) != 0)
			return &m[i];
		if ((m[i].flags & INTERLACED) != 0 && best != NULL)
			continue;
		if (best == NULL || m[i].w * m[i].h > best->w * best->h ||
		    (m[i].w * m[i].h == best->w * best->h && m[i].refresh >
		    best->refresh))
			best = &m[i];
	}
	return best;
}

static bool
card_look(int fd, bool choose)
{
	uint32_t scanners[MOST], plugs[MOST], coders[MOST], i, k, c, j;
	struct kms_all all = { .scanners = at(scanners), .plugs = at(plugs),
	    .nscanners = MOST, .nplugs = MOST };
	struct kms_cap cap = { .what = CAP_MEMORY };
	bool found = false;

	if (call(fd, KMS_GET_CAP, &cap) < 0 || cap.value == 0 ||
	    call(fd, KMS_ALL, &all) < 0 || all.nscanners == 0 ||
	    all.nscanners > MOST || all.nplugs > MOST)
		return false;
	for (i = 0; i < all.nplugs && !found; i++) {
		const struct kms_mode *best;
		struct kms_mode *modes;
		uint32_t use = 0;
		struct kms_plug p;

		if (!plug_get(fd, plugs[i], &p, &modes, coders, MOST))
			continue;
		best = mode_best(modes, p.nmodes);
		/* The one that it has already, or else any that it can have */
		for (k = 0; k < p.ncoders && use == 0; k++) {
			struct kms_coder coder = { .id = coders[k] };

			if (coders[k] == p.coder && call(fd, KMS_CODER,
			    &coder) == 0)
				use = coder.scanner;
		}
		for (k = 0; k < p.ncoders && use == 0; k++) {
			struct kms_coder coder = { .id = coders[k] };

			if (call(fd, KMS_CODER, &coder) < 0)
				continue;
			for (c = 0; c < all.nscanners && use == 0; c++)
				if ((coder.scanners >> c & 1) != 0)
					use = scanners[c];
		}
		if (use != 0 && best != NULL) {
			found = true;
			if (choose) {
				scanner = use;
				plug = plugs[i];
				mode = *best;
			}
		}
		free(modes);
	}
	if (!found || !choose)
		return found;
	before = (struct kms_scanner){ .id = scanner };
	(void)call(fd, KMS_GET_SCANNER, &before);
	/* The other screens would go on showing the console. */
	for (j = 0; j < all.nscanners; j++)
		if (scanners[j] != scanner) {
			struct kms_scanner off = { .id = scanners[j] };

			(void)call(fd, KMS_SET_SCANNER, &off);
		}
	return true;
}

int
kms_find(void)
{
	char path[32];
	int i, fd;

	for (i = 0; i < CARDS; i++) {
		snprintf(path, sizeof(path), "/dev/dri/card%d", i);
		fd = open(path, O_RDWR | O_CLOEXEC | O_NONBLOCK);
		if (fd < 0)
			continue;
		if (card_look(fd, false))
			return fd;
		close(fd);
	}
	return -1;
}

void
kms_take(int fd)
{
	(void)ioctl(fd, KMS_DROP, 0);
}

void
kms_give(int fd)
{
	(void)ioctl(fd, KMS_TAKE, 0);
}

/* ---- What the screen can show ---- */

static void
kind_add(uint64_t order)
{
	struct kind *more = realloc(kinds, (size_t)(nkinds + 1) *
	    sizeof(*kinds));

	if (more == NULL)
		return;
	kinds = more;
	kinds[nkinds++] = (struct kind){ KIND_XRGB, 0, order };
}

/* What a plane says about the ways that pixels can be ordered for it */
static void
blob_read(uint32_t id)
{
	struct kms_blob blob = { .id = id };
	struct kms_formats f;
	uint32_t i, k, format;
	uint8_t *data;

	if (call(card, KMS_BLOB, &blob) < 0 || blob.size < sizeof(f) ||
	    blob.size > 1 << 20 || (data = malloc(blob.size)) == NULL)
		return;
	blob.data = at(data);
	k = blob.size;
	if (call(card, KMS_BLOB, &blob) < 0 || blob.size != k)
		goto out;
	memcpy(&f, data, sizeof(f));
	if (f.formats_at > k || f.nformats > (k - f.formats_at) / 4 ||
	    f.orders_at > k || f.norders > (k - f.orders_at) /
	    sizeof(struct kms_order))
		goto out;
	for (i = 0; i < f.nformats; i++) {
		memcpy(&format, data + f.formats_at + i * 4, 4);
		if (format == KIND_XRGB)
			break;
	}
	for (k = 0; i < f.nformats && k < f.norders; k++) {
		struct kms_order o;

		memcpy(&o, data + f.orders_at + k * sizeof(o), sizeof(o));
		if (i >= o.from && i - o.from < 64 && (o.formats >> (i -
		    o.from) & 1) != 0)
			kind_add(o.order);
	}
out:
	free(data);
}

/* The property of a plane by this name */
static bool
prop_get(uint32_t plane, const char *name, uint64_t *value)
{
	uint32_t ids[64], i;
	uint64_t values[64];
	struct kms_props all = { .ids = at(ids), .values = at(values),
	    .n = 64, .id = plane, .type = IS_PLANE };

	if (call(card, KMS_PROPS, &all) < 0 || all.n > 64)
		return false;
	for (i = 0; i < all.n; i++) {
		struct kms_prop p = { .id = ids[i] };

		if (call(card, KMS_PROP, &p) == 0 && strncmp(p.name, name,
		    sizeof(p.name)) == 0) {
			*value = values[i];
			return true;
		}
	}
	return false;
}

static void
kinds_find(void)
{
	struct kms_cap cap = { .what = CAP_ORDERS },
	    planes_too = { .what = CAP_ALL_PLANES, .value = 1 };
	uint32_t scanners[MOST], ids[64], i, which = 0;
	struct kms_all all = { .scanners = at(scanners), .nscanners = MOST };
	struct kms_planes planes = { .ids = at(ids), .n = 64 };
	uint64_t value;

	nkinds = 0;
	orders = call(card, KMS_GET_CAP, &cap) == 0 && cap.value != 0;
	if (orders && call(card, KMS_SET_CAP, &planes_too) == 0 &&
	    call(card, KMS_ALL, &all) == 0 && all.nscanners <= MOST &&
	    call(card, KMS_PLANES, &planes) == 0 && planes.n <= 64) {
		while (which < all.nscanners && scanners[which] != scanner)
			which++;
		for (i = 0; i < planes.n && nkinds == 0; i++) {
			struct kms_plane p = { .id = ids[i] };

			if (call(card, KMS_PLANE, &p) == 0 &&
			    (p.scanners >> which & 1) != 0 &&
			    prop_get(ids[i], "type", &value) &&
			    value == FIRST_PLANE &&
			    prop_get(ids[i], "IN_FORMATS", &value))
				blob_read((uint32_t)value);
		}
	}
	/* Rows one after the other always work, or nearly. */
	if (nkinds == 0)
		kind_add(0);
}

/* ---- Buffers ---- */

static void
buffer_end(struct buffer *b)
{
	struct kms_close close_it = { .handle = b->handle };

	if (b->id != 0)
		(void)call(card, KMS_REMOVE, &b->id);
	if (b->px != NULL)
		munmap(b->px, b->size);
	if (b->out == NULL && b->handle != 0)
		(void)call(card, KMS_FREE, &close_it.handle);
	gpu_out_free(b->out);
	*b = (struct buffer){ .id = 0 };
}

static void
all_old(struct buffer *b)
{
	b->old = (struct region){ .r = { { 0, 0, mode.w, mode.h } }, .n = 1 };
}

/* A picture that the graphics card draws into and shows without a copy */
static bool
buffer_share(struct buffer *b)
{
	struct kms_picture p = { .w = mode.w, .h = mode.h,
	    .flags = orders ? WITH_ORDER : 0 };
	struct kms_close handles[4] = { { 0, 0 } };
	struct share s;
	bool good = true;
	int i, k;

	b->out = gpu_out_share(mode.w, mode.h, kinds, nkinds, &s);
	if (b->out == NULL)
		return false;
	p.format = s.format;
	for (i = 0; i < s.n; i++) {
		struct kms_import in = { .fd = s.fd[i] };

		if (call(card, KMS_IMPORT, &in) < 0)
			good = false;
		p.handle[i] = handles[i].handle = in.handle;
		p.stride[i] = s.stride[i];
		p.offset[i] = s.offset[i];
		p.order[i] = orders ? s.order : 0;
	}
	for (i = 0; i < s.n; i++)
		close(s.fd[i]);
	if (good && call(card, KMS_ADD, &p) < 0)
		good = false;
	/* The picture keeps the memory, so the names for it can go. Several
	 * planes in the same memory have the same name. */
	for (i = 0; i < s.n; i++) {
		for (k = 0; k < i; k++)
			if (handles[k].handle == handles[i].handle)
				break;
		if (k == i && handles[i].handle != 0)
			(void)call(card, KMS_CLOSE, &handles[i]);
	}
	b->id = good ? p.id : 0;
	all_old(b);
	return good;
}

static bool
buffer_make(struct buffer *b)
{
	struct kms_memory m = { .w = mode.w, .h = mode.h, .bits = 32 };
	struct kms_picture p = { .w = mode.w, .h = mode.h,
	    .format = KIND_XRGB };
	struct kms_map map = { .offset = 0 };
	void *px;

	if (call(card, KMS_MEMORY, &m) < 0)
		return false;
	b->handle = map.handle = p.handle[0] = m.handle;
	b->stride = m.stride / 4;
	p.stride[0] = m.stride;
	if (m.stride < (uint32_t)mode.w * 4 || m.size < (uint64_t)m.stride *
	    mode.h || call(card, KMS_ADD, &p) < 0)
		return false;
	b->id = p.id;
	if (call(card, KMS_MAP, &map) < 0)
		return false;
	px = mmap(NULL, (size_t)m.size, PROT_READ | PROT_WRITE, MAP_SHARED,
	    card, (off_t)map.offset);
	if (px == MAP_FAILED)
		return false;
	b->px = px;
	b->size = (size_t)m.size;
	memset(px, 0, b->size);
	all_old(b);
	return true;
}

static bool
buffers_make(void)
{
	struct buffer gone[2];
	int i;

	/* What's shown now stays until there's something new, as the screen
	 * would go dark without it. */
	memcpy(gone, buffers, sizeof(gone));
	memset(buffers, 0, sizeof(buffers));
	output.far = false;
	if (gpu_on() && !refused) {
		output.far = buffer_share(&buffers[0]) &&
		    buffer_share(&buffers[1]);
		if (!output.far) {
			refused = true;
			fprintf(stderr, "bryair-desktop: the screen can't show "
			    "the graphics card's pictures, so they're copied\n");
		}
	}
	for (i = 0; i < 2 && !output.far; i++) {
		buffer_end(&buffers[i]);
		if (!buffer_make(&buffers[i]))
			return false;
	}
	if (shown >= 0 && gone[shown].id != 0) {
		struct kms_scanner s = { .id = scanner, .plugs = at(&plug),
		    .nplugs = 1, .picture = buffers[0].id, .has_mode = 1,
		    .mode = mode };

		if (!away)
			(void)call(card, KMS_SET_SCANNER, &s);
	}
	for (i = 0; i < 2; i++)
		buffer_end(&gone[i]);
	shown = -1;
	set = flipping = false;
	return true;
}

/* ---- */

bool
kms_start(int fd, int *w, int *h)
{
	struct stat st;

	card = fd;
	if (!card_look(fd, true))
		goto failed;
	kinds_find();
	if (!buffers_make())
		goto failed;
	if (fstat(fd, &st) == 0)
		output.device = st.st_rdev;
	*w = mode.w;
	*h = mode.h;
	return true;
failed:
	buffer_end(&buffers[0]);
	buffer_end(&buffers[1]);
	close(fd);
	card = -1;
	return false;
}

void
kms_buffers(void)
{
	/* A new card gets a new chance. */
	if (!gpu_on())
		refused = false;
	if (!buffers_make())
		die("the graphics card has no memory left for the screen");
}

bool
kms_ready(void)
{
	return !away && !flipping;
}

/* Puts it on the screen at once. The first picture needs that. */
static bool
show(struct buffer *b)
{
	struct kms_scanner s = { .id = scanner, .plugs = at(&plug),
	    .nplugs = 1, .picture = b->id, .has_mode = 1, .mode = mode };

	set = call(card, KMS_SET_SCANNER, &s) == 0;
	if (!set)
		fprintf(stderr, "bryair-desktop: the screen: %s\n",
		    strerror(errno));
	return set;
}

void
kms_present(struct surface *s, const struct rect *r, int n)
{
	struct buffer *b = &buffers[shown == 0 ? 1 : 0];
	struct kms_flip flip = { .scanner = scanner, .picture = b->id,
	    .flags = SAY_WHEN };
	struct kms_changed changed = { .picture = b->id };
	int i, y;

	for (i = 0; i < n; i++) {
		region_add(&buffers[0].old, r[i]);
		region_add(&buffers[1].old, r[i]);
	}
	if (b->out != NULL) {
		if (!gpu_finish(s, b->out, b->old.r, b->old.n))
			return;		/* it's drawn again without the card */
		b->old.n = 0;
	}
	for (r = b->old.r; b->old.n > 0; b->old.n--, r++)
		for (y = r->y; y < r->y + r->h; y++)
			memcpy(b->px + (size_t)y * b->stride + r->x, s->px +
			    (size_t)y * s->stride + r->x, (size_t)r->w * 4);
	if (b->px != NULL)
		(void)call(card, KMS_CHANGED, &changed);
	if (set && lost < 3 && call(card, KMS_FLIP, &flip) == 0) {
		flipping = true;
		flipping_since = now_ms();
	} else if (!show(b))
		return;
	shown = (int)(b - buffers);
}

int
kms_fd(void)
{
	return card;
}

void
kms_events(void)
{
	uint8_t data[4096];
	ssize_t n = read(card, data, sizeof(data)), i;
	struct kms_event e;

	for (i = 0; i + (ssize_t)sizeof(e) <= n; i += e.size) {
		memcpy(&e, data + i, sizeof(e));
		if (e.size < sizeof(e))
			break;
		if (e.type == FLIPPED) {
			flipping = false;
			lost = 0;
		}
	}
	/* Some drivers lose one when the screen is unplugged or asleep. If it
	 * happens again and again, the pictures change without waiting. */
	if (flipping && now_ms() - flipping_since > LOST) {
		flipping = set = false;
		lost++;
	}
}

int
kms_timeout(void)
{
	int64_t left = flipping_since + LOST + 1 - now_ms();

	return !flipping ? -1 : left > 0 ? (int)left : 0;
}

void
kms_away(void)
{
	away = true;
	kms_take(card);
}

void
kms_back(void)
{
	kms_give(card);
	away = false;
	set = flipping = false;
	lost = 0;
}

void
kms_stop(bool goes_on)
{
	if (card < 0)
		return;
	/* What was there before, as the console may not do it by itself. If
	 * another picture of ours comes next, root's side keeps this one. */
	if (!goes_on && !away && before.picture != 0 && before.has_mode != 0) {
		before.plugs = at(&plug);
		before.nplugs = 1;
		(void)call(card, KMS_SET_SCANNER, &before);
	}
	if (!goes_on)
		kms_take(card);
	close(card);
	card = -1;
}
