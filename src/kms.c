/* SPDX-License-Identifier: 0BSD */
/* See kms.h. The kernel's side of this is only numbers and layouts, which are
 * written down here again, as far as they're used. */
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>

#ifdef __linux__
#include <linux/netlink.h>
#endif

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
#include "screens.h"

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
#define IS_PLUG 0xc0c0c0c0u

/* ---- */

enum { MOST = 32, CARDS = 8, LOST = 1000 };

/* Both pictures have all screens next to each other, and each has a scanner that
 * reads its own part. */

static struct buffer {
	uint32_t id;			/* the kernel's name for the picture */
	uint32_t handle;		/* and for memory of our own */
	uint32_t *px;
	size_t size, stride;
	struct gpu_out *out;		/* instead of px */
	struct region old;		/* what it lacks */
} buffers[2];
static int card = -1;
static struct head {
	uint32_t scanner, plug;
	struct kms_mode mode;
	struct rect at;
	bool flipping;
} heads[MONITORS];
static int nheads;
/* What's plugged in. A screen's "which" is its number here. */
static struct plugged {
	uint32_t id, scanners[MOST];		/* that can show something there */
	int nscanners;
	struct kms_mode modes[SCREEN_MODES];
} plugged[MONITORS];
static uint64_t status;			/* which plugs have a screen */
static uint32_t all_scanners[MOST];
static int nscanners, width, height, most_w, most_h;
static struct old {
	struct kms_scanner was;		/* what it showed when we came */
	uint32_t plug;
} before[MONITORS];
static int nbefore;
static int news = -1;
static int news_open(void);
static struct kind *kinds;
static int nkinds, shown = -1;		/* the buffer that's on the screen */
static bool away, set, refused, orders;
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

/* What the screen likes best, which is nearly always how many pixels it has, or
 * else the largest */
static bool
mode_better(const struct kms_mode *m, const struct kms_mode *best)
{
	if (((m->type ^ best->type) & PREFERRED) != 0)
		return (m->type & PREFERRED) != 0;
	if (((m->flags ^ best->flags) & INTERLACED) != 0)
		return (m->flags & INTERLACED) == 0;
	return m->w * m->h > best->w * best->h || (m->w * m->h == best->w *
	    best->h && m->refresh > best->refresh);
}

static bool
card_has_screen(int fd)
{
	uint32_t plugs[MOST], coders[MOST], i;
	struct kms_all all = { .plugs = at(plugs), .nplugs = MOST };
	struct kms_cap cap = { .what = CAP_MEMORY };
	struct kms_mode *modes;
	struct kms_plug p;

	if (call(fd, KMS_GET_CAP, &cap) < 0 || cap.value == 0 ||
	    call(fd, KMS_ALL, &all) < 0 || all.nscanners == 0 ||
	    all.nplugs > MOST)
		return false;
	for (i = 0; i < all.nplugs; i++)
		if (plug_get(fd, plugs[i], &p, &modes, coders, MOST)) {
			free(modes);
			return true;
		}
	return false;
}

static bool prop_get(uint32_t id, uint32_t type, const char *name,
    uint64_t *value);

/* What the screen says that it's called */
static void
name_read(uint32_t id, char *name, size_t size)
{
	struct kms_blob blob = { 0 };
	uint8_t data[1024];
	uint64_t value;
	int i, k;

	name[0] = '\0';
	if (!prop_get(id, IS_PLUG, "EDID", &value) || value == 0)
		return;
	blob.id = (uint32_t)value;
	if (call(card, KMS_BLOB, &blob) < 0 || blob.size < 128 || blob.size >
	    sizeof(data))
		return;
	blob.data = at(data);
	if (call(card, KMS_BLOB, &blob) < 0)
		return;
	/* One of four descriptions of 18 bytes can be its name. */
	for (i = 54; i < 126; i += 18)
		if (data[i] == 0 && data[i + 1] == 0 && data[i + 3] == 0xfc)
			for (k = 0; k < 13 && (size_t)k + 1 < size; k++) {
				uint8_t c = data[i + 5 + k];

				if (c == '\n')
					break;
				name[k] = c < ' ' || c > '~' || c == '|' || c ==
				    ';' ? '_' : (char)c;
				name[k + 1] = '\0';
			}
}

static void
screen_add(const struct kms_plug *p, const struct kms_mode *modes,
    const uint32_t *coders)
{
	static const char *const kinds_of[] = { "Screen", "VGA", "DVI", "DVI",
	    "DVI", "Composite", "S-Video", "Built-in", "Component", "DIN",
	    "DisplayPort", "HDMI", "HDMI", "TV", "Built-in", "Screen",
	    "Built-in" };
	const char *kind = kinds_of[p->type < 17 ? p->type : 0];
	struct screen_info *s = &screens[nscreens];
	struct plugged *t = &plugged[nscreens];
	uint32_t i, k;
	char name[16];

	*s = (struct screen_info){ .which = nscreens };
	*t = (struct plugged){ .id = p->id };
	for (i = 0; i < p->nmodes && s->nmodes < SCREEN_MODES; i++) {
		const struct kms_mode *m = &modes[i];

		/* Some say the same twice, and half the lines at a time look
		 * bad. */
		for (k = 0; k < (uint32_t)s->nmodes; k++)
			if (s->modes[k].w == m->w && s->modes[k].h == m->h &&
			    s->modes[k].hz == (int)m->refresh)
				break;
		if (k < (uint32_t)s->nmodes || ((m->flags & INTERLACED) != 0 &&
		    i > 0))
			continue;
		if (s->nmodes == 0 || mode_better(m, &t->modes[s->usual]))
			s->usual = s->nmodes;
		t->modes[s->nmodes] = *m;
		s->modes[s->nmodes++] = (struct screen_mode){ m->w, m->h,
		    (int)m->refresh };
	}
	/* The scanner that it has already is the first choice. */
	for (i = 0; i < 2 * p->ncoders; i++) {
		struct kms_coder coder = { .id = coders[i % p->ncoders] };

		if (call(card, KMS_CODER, &coder) < 0 || (i < p->ncoders &&
		    (coder.id != p->coder || coder.scanner == 0)))
			continue;
		for (k = 0; k < (uint32_t)nscanners && t->nscanners < MOST; k++)
			if (i < p->ncoders ? all_scanners[k] == coder.scanner :
			    (coder.scanners >> k & 1) != 0)
				t->scanners[t->nscanners++] = all_scanners[k];
	}
	name_read(p->id, name, sizeof(name));
	snprintf(s->key, sizeof(s->key), "%s %u%s%s", kind, (unsigned)p->number,
	    name[0] != '\0' ? ", " : "", name);
	snprintf(s->name, sizeof(s->name), "%s", name[0] != '\0' ? name : kind);
	nscreens++;
}

/* Which plugs have a screen now. This only asks what the kernel knows, as
 * looking again could make the picture stop for a moment. */
static uint64_t
status_now(void)
{
	uint32_t plugs[MOST], i;
	struct kms_all all = { .plugs = at(plugs), .nplugs = MOST };
	uint64_t now = 0;

	if (call(card, KMS_ALL, &all) < 0 || all.nplugs > MOST)
		return status;
	for (i = 0; i < all.nplugs; i++) {
		struct kms_mode none;
		struct kms_plug p = { .id = plugs[i], .nmodes = 1,
		    .modes = at(&none) };

		if (call(card, KMS_PLUG, &p) == 0 && p.connected == CONNECTED)
			now |= (uint64_t)1 << i;
	}
	return now;
}

static bool
card_look(void)
{
	uint32_t plugs[MOST], coders[MOST], i;
	struct kms_all all = { .scanners = at(all_scanners), .plugs = at(plugs),
	    .nscanners = MOST, .nplugs = MOST };
	struct kms_cap cap = { .what = CAP_MEMORY };
	struct kms_mode *modes;
	struct kms_plug p;

	if (call(card, KMS_GET_CAP, &cap) < 0 || cap.value == 0 ||
	    call(card, KMS_ALL, &all) < 0 || all.nscanners == 0 ||
	    all.nscanners > MOST || all.nplugs > MOST)
		return false;
	nscanners = (int)all.nscanners;
	most_w = (int)all.max_w;
	most_h = (int)all.max_h;
	nscreens = 0;
	status = 0;
	for (i = 0; i < all.nplugs; i++) {
		if (!plug_get(card, plugs[i], &p, &modes, coders, MOST))
			continue;
		status |= (uint64_t)1 << i;
		if (nscreens < MONITORS && p.ncoders > 0)
			screen_add(&p, modes, coders);
		free(modes);
	}
	return nscreens > 0;
}

/* A scanner for each screen that's on. What doesn't fit stays dark. */
static bool
heads_choose(void)
{
	int i, k, j;

	screens_choose(&width, &height);
again:
	nheads = 0;
	for (i = 0; i < nscreens; i++) {
		struct screen_info *s = &screens[i];
		const struct plugged *t = &plugged[s->which];

		if (!s->on)
			continue;
		for (k = 0; k < t->nscanners; k++) {
			for (j = 0; j < nheads; j++)
				if (heads[j].scanner == t->scanners[k])
					break;
			if (j == nheads)
				break;
		}
		if (k == t->nscanners || s->at.x + s->at.w > most_w ||
		    s->at.h > most_h) {
			fprintf(stderr, "bryair-desktop: %s can't be used at "
			    "the same time as the others\n", s->name);
			s->on = false;
			screens_place(&width, &height);
			goto again;
		}
		heads[nheads++] = (struct head){ .scanner = t->scanners[k],
		    .plug = t->id, .mode = t->modes[s->mode], .at = s->at };
	}
	return nheads > 0;
}

/* Scanners that aren't used would go on showing something old. */
static void
others_off(void)
{
	int i, k;

	for (i = 0; i < nscanners; i++) {
		struct kms_scanner off = { .id = all_scanners[i] };

		for (k = 0; k < nheads; k++)
			if (heads[k].scanner == off.id)
				break;
		if (k == nheads)
			(void)call(card, KMS_SET_SCANNER, &off);
	}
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
		if (card_has_screen(fd))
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

/* The property of something by this name */
static bool
prop_get(uint32_t id, uint32_t type, const char *name, uint64_t *value)
{
	uint32_t ids[64], i;
	uint64_t values[64];
	struct kms_props all = { .ids = at(ids), .values = at(values),
	    .n = 64, .id = id, .type = type };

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
		while (which < all.nscanners && scanners[which] !=
		    heads[0].scanner)
			which++;
		for (i = 0; i < planes.n && nkinds == 0; i++) {
			struct kms_plane p = { .id = ids[i] };

			if (call(card, KMS_PLANE, &p) == 0 &&
			    (p.scanners >> which & 1) != 0 &&
			    prop_get(ids[i], IS_PLANE, "type", &value) &&
			    value == FIRST_PLANE &&
			    prop_get(ids[i], IS_PLANE, "IN_FORMATS",
			    &value))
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
	b->old = (struct region){ .r = { { 0, 0, width, height } }, .n = 1 };
}

/* A picture that the graphics card draws into and shows without a copy */
static bool
buffer_share(struct buffer *b)
{
	struct kms_picture p = { .w = (uint32_t)width, .h = (uint32_t)height,
	    .flags = orders ? WITH_ORDER : 0 };
	struct kms_close handles[4] = { { 0, 0 } };
	struct share s;
	bool good = true;
	int i, k;

	b->out = gpu_out_share(width, height, kinds, nkinds, &s);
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
	struct kms_memory m = { .w = (uint32_t)width, .h = (uint32_t)height,
	    .bits = 32 };
	struct kms_picture p = { .w = (uint32_t)width, .h = (uint32_t)height,
	    .format = KIND_XRGB };
	struct kms_map map = { .offset = 0 };
	void *px;

	if (call(card, KMS_MEMORY, &m) < 0)
		return false;
	b->handle = map.handle = p.handle[0] = m.handle;
	b->stride = m.stride / 4;
	p.stride[0] = m.stride;
	if (m.stride < (uint32_t)width * 4 || m.size < (uint64_t)m.stride *
	    (uint64_t)height || call(card, KMS_ADD, &p) < 0)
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

/* Has a screen show its part of this at once */
static bool
head_show(const struct head *h, uint32_t picture)
{
	struct kms_scanner s = { .id = h->scanner, .plugs = at(&h->plug),
	    .nplugs = 1, .picture = picture, .x = (uint32_t)h->at.x,
	    .y = (uint32_t)h->at.y, .has_mode = 1, .mode = h->mode };

	return call(card, KMS_SET_SCANNER, &s) == 0;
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
	for (i = 0; i < nheads; i++) {
		if (shown >= 0 && gone[shown].id != 0 && !away)
			(void)head_show(&heads[i], buffers[0].id);
		heads[i].flipping = false;
	}
	for (i = 0; i < 2; i++)
		buffer_end(&gone[i]);
	shown = -1;
	set = false;
	return true;
}

/* As many screens as there's memory for */
static bool
buffers_fit(void)
{
	while (!buffers_make()) {
		buffer_end(&buffers[0]);
		buffer_end(&buffers[1]);
		if (nheads < 2)
			return false;
		for (int i = nscreens - 1; i >= 0; i--)
			if (screens[i].on && !screens[i].main) {
				fprintf(stderr, "bryair-desktop: there's no "
				    "room for %s\n", screens[i].name);
				screens[i].on = false;
				break;
			}
		screens_place(&width, &height);
		for (int i = 0, k = 0; i < nscreens; i++)
			for (int j = k; j < nheads && screens[i].on; j++)
				if (heads[j].plug == plugged[screens[i].which].
				    id) {
					heads[k] = heads[j];
					heads[k++].at = screens[i].at;
					break;
				}
		nheads--;
	}
	return true;
}

/* ---- */

bool
kms_start(int fd, int *w, int *h)
{
	struct stat st;
	int i;

	card = fd;
	news = news_open();
	if (!card_look() || !heads_choose())
		goto failed;
	nbefore = nheads;
	for (i = 0; i < nheads; i++) {
		before[i].was = (struct kms_scanner){ .id = heads[i].scanner };
		before[i].plug = heads[i].plug;
		(void)call(fd, KMS_GET_SCANNER, &before[i].was);
	}
	others_off();
	kinds_find();
	if (!buffers_fit())
		goto failed;
	if (fstat(fd, &st) == 0)
		output.device = st.st_rdev;
	*w = width;
	*h = height;
	return true;
failed:
	buffer_end(&buffers[0]);
	buffer_end(&buffers[1]);
	close(fd);
	if (news >= 0)
		close(news);
	card = news = -1;
	nmonitors = nscreens = 0;
	return false;
}

/* Other screens, or other sizes for them */
static void
arrange(void)
{
	int i;

	if (away || !heads_choose())
		return;
	others_off();
	set = false;
	if (!buffers_fit())
		die("the graphics card has no memory left for the screens");
	for (i = 0; i < nheads; i++)
		heads[i].flipping = false;
	output_resized(width, height);
}

void
kms_arrange(void)
{
	arrange();
}

/* The kernel tells everyone who listens when something about the screens changes.
 * On bryairBSD, devd passes that on. */
static int
news_open(void)
{
#ifdef __linux__
	struct sockaddr_nl a = { .nl_family = AF_NETLINK, .nl_groups = 1 };
	int fd = socket(AF_NETLINK, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK,
	    NETLINK_KOBJECT_UEVENT);
	const struct sockaddr *to = (const struct sockaddr *)&a;
	int bad = fd < 0 ? -1 : bind(fd, to, sizeof(a));
#else
	struct sockaddr_un a = { .sun_family = AF_UNIX,
	    .sun_path = "/var/run/devd.seqpacket.pipe" };
	int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK,
	    0);
	const struct sockaddr *to = (const struct sockaddr *)&a;
	int bad = fd < 0 ? -1 : connect(fd, to, sizeof(a));
#endif

	if (bad < 0 && fd >= 0) {
		close(fd);
		fd = -1;
	}
	return fd;
}

static bool
news_heard(void)
{
	char text[4096];
	bool heard = false;
	ssize_t n, i;

	if (news < 0)
		return false;
	while ((n = recv(news, text, sizeof(text) - 1, 0)) > 0) {
		text[n] = '\0';
		for (i = 0; i < n; i++)		/* it can be several texts */
			if (text[i] == '\0')
				text[i] = ' ';
		heard |= strstr(text, "SUBSYSTEM=drm") != NULL ||
		    strstr(text, "system=DRM") != NULL;
	}
	if (n == 0 || (n < 0 && errno != EAGAIN && errno != EINTR && errno !=
	    ENOBUFS)) {
		close(news);
		news = -1;
	}
	return heard;
}

/* What makes a difference about the screens */
static uint64_t
screens_sum(void)
{
	uint64_t sum = status;
	int i, k;

	for (i = 0; i < nscreens; i++)
		for (k = 0; k < screens[i].nmodes; k++) {
			const struct screen_mode *m = &screens[i].modes[k];

			sum = (sum ^ ((uint64_t)m->w << 40 | (uint64_t)m->h <<
			    16 | (uint64_t)m->hz << 4 | (k ==
			    screens[i].usual))) * 0x100000001b3u;
		}
	return sum;
}

bool
kms_look(void)
{
	static struct screen_info had[MONITORS];
	static struct plugged had_plugged[MONITORS];
	static int64_t next;
	uint64_t was;
	int nhad = nscreens;

	if (away || card < 0 || now_ms() < next)
		return false;
	next = now_ms() + 1000;
	if (!news_heard() && status_now() == status)
		return false;
	was = screens_sum();
	memcpy(had, screens, sizeof(had));
	memcpy(had_plugged, plugged, sizeof(had_plugged));
	if (!card_look() || screens_sum() == was) {
		/* Without any screen, things stay as they are. */
		memcpy(screens, had, sizeof(had));
		memcpy(plugged, had_plugged, sizeof(had_plugged));
		nscreens = nhad;
		return false;
	}
	arrange();
	return true;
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
	int i;

	for (i = 0; i < nheads; i++)
		if (heads[i].flipping)
			return false;
	return !away;
}

/* Puts it on the screens at once. The first picture needs that. */
static bool
show(struct buffer *b)
{
	int i;

	set = true;
	for (i = 0; i < nheads; i++)
		if (!head_show(&heads[i], b->id)) {
			fprintf(stderr, "bryair-desktop: the screen: %s\n",
			    strerror(errno));
			set = false;
		}
	return set;
}

void
kms_present(struct surface *s, const struct rect *r, int n)
{
	struct buffer *b = &buffers[shown == 0 ? 1 : 0];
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
	flipping_since = now_ms();
	for (i = 0; i < nheads && set && lost < 3; i++) {
		struct kms_flip flip = { .scanner = heads[i].scanner,
		    .picture = b->id, .flags = SAY_WHEN, .mine = (uint64_t)i };

		heads[i].flipping = call(card, KMS_FLIP, &flip) == 0;
		if (!heads[i].flipping && !head_show(&heads[i], b->id))
			set = false;
	}
	if ((!set || lost >= 3) && !show(b))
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
	uint64_t mine;
	int k;

	for (i = 0; i + (ssize_t)sizeof(e) <= n; i += e.size) {
		memcpy(&e, data + i, sizeof(e));
		if (e.size < sizeof(e))
			break;
		if (e.type == FLIPPED && e.size >= sizeof(e) +
		    sizeof(mine)) {
			memcpy(&mine, data + i + sizeof(e), sizeof(mine));
			if (mine < (uint64_t)nheads)
				heads[mine].flipping = false;
			lost = 0;
		}
	}
	/* Some drivers lose one when the screen is unplugged or asleep. If it
	 * happens again and again, the pictures change without waiting. */
	if (!away && !kms_ready() && now_ms() - flipping_since > LOST) {
		for (k = 0; k < nheads; k++)
			heads[k].flipping = false;
		set = false;
		lost++;
	}
}

int
kms_timeout(void)
{
	int64_t left = flipping_since + LOST + 1 - now_ms();

	return away || kms_ready() ? -1 : left > 0 ? (int)left : 0;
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
	for (int i = 0; i < nheads; i++)
		heads[i].flipping = false;
	set = false;
	lost = 0;
}

void
kms_stop(bool goes_on)
{
	if (card < 0)
		return;
	/* What was there before, as the console may not do it by itself. If
	 * another picture of ours comes next, root's side keeps this one. */
	for (int i = 0; i < nbefore && !goes_on && !away; i++) {
		struct kms_scanner *s = &before[i].was;

		if (s->picture == 0 || s->has_mode == 0)
			continue;
		s->plugs = at(&before[i].plug);
		s->nplugs = 1;
		(void)call(card, KMS_SET_SCANNER, s);
	}
	if (!goes_on)
		kms_take(card);
	close(card);
	if (news >= 0)
		close(news);
	card = news = -1;
}
