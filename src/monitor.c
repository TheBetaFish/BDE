/* SPDX-License-Identifier: 0BSD */
/* The system monitor: how busy the computer is, and with what. */
#ifdef __FreeBSD__
#include <sys/param.h>
#include <sys/sysctl.h>
#include <sys/user.h>
#else
#include <dirent.h>
#endif

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include "look.h"

enum { GRAPHS = 132, NAMES = 24, ROW = 24, SAMPLES = 90, EVERY = 1500 };

struct process {
	int pid;
	char name[40];
	uint64_t used;		/* processor time so far, in microseconds */
	float cpu;		/* percent of one processor, lately */
	uint64_t memory;	/* bytes */
};

struct monitor {
	struct process *list;
	int n;
	float cpu[SAMPLES], memory[SAMPLES];	/* 0 to 1, the newest last */
	uint64_t busy, all;
	uint64_t mem_used, mem_all;
	int64_t last;
	int sort;		/* 0 name, 1 processor, 2 memory */
	int chosen, hover;	/* the pid; and the row */
	struct scroll scroll;
	struct ui ui;
};

/* ---- Asking the system ---- */

#ifdef __FreeBSD__

static uint64_t
number(const char *name)
{
	uint64_t v = 0;
	size_t n = sizeof(v);

	/* Some of them have four bytes, and some eight. */
	if (sysctlbyname(name, &v, &n, NULL, 0) < 0)
		return 0;
	return n == 4 ? (uint32_t)v : v;
}

static void
totals(uint64_t *busy, uint64_t *all, uint64_t *used, uint64_t *memory)
{
	long t[CPUSTATES] = { 0 };
	size_t n = sizeof(t);
	uint64_t page = sysconf(_SC_PAGESIZE);
	int i;

	*all = 0;
	if (sysctlbyname("kern.cp_time", t, &n, NULL, 0) < 0)
		return;
	for (i = 0; i < CPUSTATES; i++)
		*all += t[i];
	*busy = *all - t[CPUSTATES - 1];
	*memory = number("vm.stats.vm.v_page_count") * page;
	/* What only holds copies of files can be had back at any time. */
	*used = *memory - (number("vm.stats.vm.v_free_count") +
	    number("vm.stats.vm.v_inactive_count") +
	    number("vm.stats.vm.v_laundry_count")) * page;
}

static struct process *
processes(int *count)
{
	int mib[3] = { CTL_KERN, KERN_PROC, KERN_PROC_PROC }, i, n;
	struct kinfo_proc *k = NULL;
	struct process *list;
	size_t size = 0;

	*count = 0;
	if (sysctl(mib, 3, NULL, &size, NULL, 0) < 0)
		return NULL;
	size += size / 4;
	k = malloc(size);
	if (k == NULL || sysctl(mib, 3, k, &size, NULL, 0) < 0) {
		free(k);
		return NULL;
	}
	n = (int)(size / sizeof(*k));
	list = calloc(n + 1, sizeof(*list));
	for (i = 0; i < n && list != NULL; i++) {
		struct process *p = &list[*count];

		if (k[i].ki_pid == 0 || (k[i].ki_flag & P_KPROC))
			continue;	/* parts of the kernel */
		p->pid = k[i].ki_pid;
		snprintf(p->name, sizeof(p->name), "%s", k[i].ki_comm);
		p->used = k[i].ki_runtime;
		p->memory = (uint64_t)k[i].ki_rssize *
		    sysconf(_SC_PAGESIZE);
		++*count;
	}
	free(k);
	return list;
}

#else

static void
totals(uint64_t *busy, uint64_t *all, uint64_t *used, uint64_t *memory)
{
	unsigned long long t[8] = { 0 }, total = 0, free_now = 0;
	FILE *f = fopen("/proc/stat", "r");
	char row[256];
	int i;

	*all = 0;
	if (f != NULL) {
		if (fscanf(f, "cpu %llu %llu %llu %llu %llu %llu %llu %llu",
		    &t[0], &t[1], &t[2], &t[3], &t[4], &t[5], &t[6], &t[7]) >=
		    4)
			for (i = 0; i < 8; i++)
				*all += t[i];
		fclose(f);
	}
	*busy = *all - t[3] - t[4];
	f = fopen("/proc/meminfo", "r");
	while (f != NULL && fgets(row, sizeof(row), f) != NULL) {
		sscanf(row, "MemTotal: %llu", &total);
		sscanf(row, "MemAvailable: %llu", &free_now);
	}
	if (f != NULL)
		fclose(f);
	*memory = total * 1024;
	*used = (total - free_now) * 1024;
}

static struct process *
processes(int *count)
{
	struct process *list = NULL;
	DIR *dir = opendir("/proc");
	int room = 0;
	struct dirent *d;

	*count = 0;
	while (dir != NULL && (d = readdir(dir)) != NULL) {
		unsigned long long user, sys;
		long long pages;
		char path[64], row[1024], *open, *close;
		struct process *p;
		size_t n;
		FILE *f;

		if (d->d_name[0] < '1' || d->d_name[0] > '9')
			continue;
		snprintf(path, sizeof(path), "/proc/%.20s/stat", d->d_name);
		f = fopen(path, "r");
		if (f == NULL)
			continue;
		n = fread(row, 1, sizeof(row) - 1, f);
		fclose(f);
		row[n] = '\0';
		/* The name is in brackets, and may have some itself. */
		open = strchr(row, '(');
		close = strrchr(row, ')');
		if (open == NULL || close == NULL || close < open ||
		    sscanf(close + 1, " %*c %*d %*d %*d %*d %*d %*u %*u %*u "
		    "%*u %*u %llu %llu %*d %*d %*d %*d %*d %*d %*u %*u %lld",
		    &user, &sys, &pages) != 3 || pages == 0)
			continue;
		if (*count == room) {
			room = room > 0 ? room * 2 : 128;
			p = realloc(list, room * sizeof(*list));
			if (p == NULL)
				break;
			list = p;
		}
		p = &list[(*count)++];
		memset(p, 0, sizeof(*p));
		p->pid = atoi(d->d_name);
		*close = '\0';
		snprintf(p->name, sizeof(p->name), "%s", open + 1);
		p->used = (user + sys) * 1000000 / sysconf(_SC_CLK_TCK);
		p->memory = (uint64_t)pages * sysconf(_SC_PAGESIZE);
	}
	if (dir != NULL)
		closedir(dir);
	return list;
}

#endif

static int sort_by;

static int
by_what(const void *a, const void *b)
{
	const struct process *x = a, *y = b;

	if (sort_by == 1 && x->cpu != y->cpu)
		return x->cpu < y->cpu ? 1 : -1;
	if (sort_by == 2 && x->memory != y->memory)
		return x->memory < y->memory ? 1 : -1;
	if (sort_by == 0 && strcasecmp(x->name, y->name) != 0)
		return strcasecmp(x->name, y->name);
	return x->pid - y->pid;
}

static void
look(struct window *w)
{
	struct monitor *m = w->data;
	uint64_t busy = 0, all = 0;
	int64_t now = now_ms();
	struct process *new;
	int n, i, k;

	totals(&busy, &all, &m->mem_used, &m->mem_all);
	new = processes(&n);
	for (i = 0; i < n && m->last != 0; i++)
		for (k = 0; k < m->n; k++)
			if (m->list[k].pid == new[i].pid && new[i].used >=
			    m->list[k].used && now > m->last) {
				new[i].cpu = (new[i].used - m->list[k].used) /
				    10.0f / (now - m->last);
				break;
			}
	memmove(m->cpu, m->cpu + 1, sizeof(m->cpu) - sizeof(*m->cpu));
	memmove(m->memory, m->memory + 1, sizeof(m->memory) -
	    sizeof(*m->memory));
	m->cpu[SAMPLES - 1] = m->all != 0 && all > m->all ? (float)(busy -
	    m->busy) / (all - m->all) : 0;
	m->memory[SAMPLES - 1] = m->mem_all > 0 ? (float)m->mem_used /
	    m->mem_all : 0;
	m->busy = busy;
	m->all = all;
	free(m->list);
	m->list = new;
	m->n = n;
	m->last = now;
	sort_by = m->sort;
	if (n > 0)
		qsort(m->list, n, sizeof(*m->list), by_what);
	window_dirty(w);
}

/* ---- The window ---- */

static struct rect
rows_rect(struct window *w)
{
	return (struct rect){ 0, GRAPHS + NAMES, w->w, w->h - GRAPHS -
	    NAMES };
}

static struct rect
end_rect(struct window *w)
{
	return (struct rect){ w->w - 118, GRAPHS - 34, 108, 28 };
}

static struct rect
monitor_track(struct window *w)
{
	struct rect r = rows_rect(w);

	return (struct rect){ w->w - 12, r.y, 10, r.h };
}

static void
bytes(char *buf, size_t room, uint64_t v)
{
	if (v >= 1000000000)
		snprintf(buf, room, "%.1f GB", v / 1e9);
	else
		snprintf(buf, room, "%.1f MB", v / 1e6);
}

static void
graph(struct surface *s, struct rect r, const char *name, const char *value,
    const float *v, uint32_t color)
{
	struct rect in = { r.x, r.y + 24, r.w, r.h - 24 };
	struct rect clip;
	int i;

	text(s, r.x, r.y + 15, name, 13, TEXT_BOLD, theme.ink);
	text(s, r.x + r.w - text_width(value, 13, 0), r.y + 15, value, 13, 0,
	    theme.soft);
	fill(s, in, theme.field);
	for (i = 1; i < 4; i++)
		fill(s, (struct rect){ in.x, in.y + in.h * i / 4, in.w, 1 },
		    mix(theme.field, theme.line, 45, 100));
	clip = surface_clip(s, in);
	for (i = 0; i < in.w; i++) {
		/* Between two samples it goes in a straight line. */
		float at = (float)i * (SAMPLES - 1) / (in.w - 1);
		int a = (int)at;
		float y = a + 1 < SAMPLES ? v[a] + (v[a + 1] - v[a]) * (at -
		    a) : v[SAMPLES - 1];
		int top = in.y + in.h - 1 - (int)(y * (in.h - 4));

		fill(s, (struct rect){ in.x + i, top, 1, in.y + in.h - top },
		    0x38000000 | (color & 0xffffff));
	}
	for (i = 0; i + 1 < SAMPLES; i++)
		line(s, in.x + (float)i * in.w / (SAMPLES - 1), in.y + in.h -
		    1.5f - v[i] * (in.h - 4), in.x + (float)(i + 1) * in.w /
		    (SAMPLES - 1), in.y + in.h - 1.5f - v[i + 1] * (in.h - 4),
		    1.8f, color);
	s->clip = clip;
	round_line(s, in, 0, 0, 1, theme.line);
}

static void
monitor_paint(struct window *w, struct surface *s)
{
	struct monitor *m = w->data;
	struct rect all = { 0, 0, s->w, s->h }, v = rows_rect(w);
	int half = (s->w - 30) / 2, i, off, right = s->w - 20;
	bool there = false;
	char buf[64], more[32];

	fill(s, all, theme.paper);
	gradient(s, (struct rect){ 0, 0, s->w, GRAPHS }, theme.panel_top,
	    theme.panel_bottom);
	snprintf(buf, sizeof(buf), "%.0f%%", m->cpu[SAMPLES - 1] * 100);
	graph(s, (struct rect){ 10, 6, half, GRAPHS - 48 }, "Processor", buf,
	    m->cpu, theme.accent);
	bytes(buf, sizeof(buf), m->mem_used);
	bytes(more, sizeof(more), m->mem_all);
	snprintf(buf + strlen(buf), sizeof(buf) - strlen(buf), " of %s", more);
	graph(s, (struct rect){ 20 + half, 6, half, GRAPHS - 48 }, "Memory",
	    buf, m->memory, theme.dark ? 0xff4fb56a : 0xff2f8a45);

	scroll_size(&m->scroll, m->n * ROW + 4, v.h);
	off = (int)m->scroll.at;
	all = surface_clip(s, v);
	for (i = off / ROW; i < m->n; i++) {
		struct process *p = &m->list[i];
		struct rect r = { 4, v.y + 2 + i * ROW - off, s->w - 18, ROW };
		bool on = p->pid == m->chosen;
		uint32_t ink = on ? 0xffffffff : theme.ink;

		if (r.y >= s->h)
			break;
		if (on)
			accent_fill(s, r, false);
		else if (i == m->hover || i % 2 == 1) {
			uint32_t c = i == m->hover ? theme.hover :
			    theme.paper_other;

			round_fill(s, r, bend(5), bend(5), c, c);
		}
		text_fit(s, 14, r.y + 17, right - 260, p->name, 14, 0, ink);
		snprintf(buf, sizeof(buf), "%d", p->pid);
		text(s, right - 180 - text_width(buf, 13, 0), r.y + 17, buf,
		    13, 0, on ? 0xd0ffffff : theme.soft);
		snprintf(buf, sizeof(buf), "%.1f%%", p->cpu);
		text(s, right - 96 - text_width(buf, 13, 0), r.y + 17, buf, 13,
		    0, ink);
		bytes(buf, sizeof(buf), p->memory);
		text(s, right - 6 - text_width(buf, 13, 0), r.y + 17, buf, 13,
		    0, ink);
	}
	s->clip = all;
	scroll_draw(s, &m->scroll, monitor_track(w));
	gradient(s, (struct rect){ 0, GRAPHS, s->w, NAMES }, theme.panel_top,
	    theme.panel_bottom);
	fill(s, (struct rect){ 0, GRAPHS, s->w, 1 }, theme.line);
	fill(s, (struct rect){ 0, v.y - 1, s->w, 1 }, theme.line);
	text(s, 14, GRAPHS + 17, "Name", 12, TEXT_BOLD, m->sort == 0 ?
	    theme.ink : theme.soft);
	text(s, right - 180 - text_width("Number", 12, TEXT_BOLD), GRAPHS + 17,
	    "Number", 12, TEXT_BOLD, theme.soft);
	text(s, right - 96 - text_width("Processor", 12, TEXT_BOLD), GRAPHS +
	    17, "Processor", 12, TEXT_BOLD, m->sort == 1 ? theme.ink :
	    theme.soft);
	text(s, right - 6 - text_width("Memory", 12, TEXT_BOLD), GRAPHS + 17,
	    "Memory", 12, TEXT_BOLD, m->sort == 2 ? theme.ink : theme.soft);
	for (i = 0; i < m->n; i++)
		there |= m->list[i].pid == m->chosen;
	if (there)
		button_draw(s, end_rect(w), "End Program", m->hover == -2,
		    false);
	snprintf(buf, sizeof(buf), "%d programs are running", m->n);
	text(s, 12, GRAPHS - 15, buf, 13, 0, theme.soft);
}

enum { M_END, M_KILL };

static void
end_now(unsigned pid, const char *how)
{
	/* The number may belong to another one by now. */
	if (pid < 2 || kill((pid_t)pid, how[0] == 'k' ? SIGKILL : SIGTERM) < 0)
		toast("It can't be ended: %s", strerror(errno));
}

static void
monitor_do(unsigned id, int cmd)
{
	struct window *w = window_find(id);
	struct monitor *m;
	char question[128];
	int i;

	if (w == NULL)
		return;
	m = w->data;
	for (i = 0; i < m->n; i++) {
		if (m->list[i].pid != m->chosen)
			continue;
		if (m->chosen == getpid()) {
			desk_quit();
			return;
		}
		snprintf(question, sizeof(question), cmd == M_KILL ?
		    "Stop %s at once? What isn't saved is lost." :
		    "End %s? What isn't saved may be lost.", m->list[i].name);
		ask_for(question, cmd == M_KILL ? "Stop It" : "End It",
		    end_now, m->chosen, cmd == M_KILL ? "kill" : "end");
		return;
	}
}

static void
monitor_mouse(struct window *w, const struct mouse *e)
{
	struct monitor *m = w->data;
	struct rect v = rows_rect(w);
	int hover = -1;

	if (e->what == MOUSE_WHEEL) {
		scroll_by(w, &m->scroll, -e->wheel * 3 * ROW);
		return;
	}
	if (scroll_mouse(w, &m->scroll, monitor_track(w), e))
		return;
	if (e->what != MOUSE_LEAVE && rect_has(v, e->x, e->y))
		hover = (e->y - v.y - 2 + (int)m->scroll.at) / ROW;
	else if (e->what != MOUSE_LEAVE && rect_has(end_rect(w), e->x, e->y))
		hover = -2;
	if (hover != m->hover) {
		m->hover = hover;
		window_dirty(w);
	}
	if (e->what != MOUSE_DOWN)
		return;
	if (hover == -2)
		monitor_do(w->id, M_END);
	else if (e->y >= GRAPHS && e->y < v.y) {
		m->sort = e->x > w->w - 110 ? 2 : e->x > w->w - 196 ? 1 : 0;
		sort_by = m->sort;
		if (m->n > 0)
			qsort(m->list, m->n, sizeof(*m->list), by_what);
		window_dirty(w);
	} else if (hover >= 0) {
		m->chosen = hover < m->n ? m->list[hover].pid : 0;
		window_dirty(w);
		if (e->button == 3 && m->chosen != 0) {
			struct item items[] = {
				{ .label = "End Program\xe2\x80\xa6",
				    .cmd = M_END },
				{ .label = "Stop at Once\xe2\x80\xa6",
				    .cmd = M_KILL },
			};

			popup_open(items, 2, monitor_do, w->id);
		}
	}
}

static void
monitor_key(struct window *w, const struct key *k)
{
	struct monitor *m = w->data;

	if (k->ch == 27)
		window_close(w);
	else if (k->ch == K_DELETE)
		monitor_do(w->id, M_END);
	else if (k->ch == K_PAGEDOWN || k->ch == K_DOWN)
		scroll_by(w, &m->scroll, k->ch == K_DOWN ? ROW : w->h / 2);
	else if (k->ch == K_PAGEUP || k->ch == K_UP)
		scroll_by(w, &m->scroll, k->ch == K_UP ? -ROW : -w->h / 2);
}

static void
monitor_tick(struct window *w)
{
	struct monitor *m = w->data;
	int64_t now = now_ms();

	scroll_step(w, &m->scroll);
	if (now >= m->last + EVERY)
		look(w);
	window_tick(w, (int)(m->last + EVERY - now));
}

static void
monitor_closed(struct window *w)
{
	struct monitor *m = w->data;

	free(m->list);
	free(m);
}

static const struct app monitor_app = {
	.icon = ICON_MONITOR, .paint = monitor_paint, .key = monitor_key,
	.mouse = monitor_mouse, .tick = monitor_tick, .closed = monitor_closed,
};

void
monitor_open(void)
{
	struct window *w = window_next(&monitor_app, NULL);
	struct monitor *m;

	if (w != NULL) {
		window_show(w);
		return;
	}
	m = calloc(1, sizeof(*m));
	if (m == NULL)
		return;
	m->sort = 1;
	w = window_new(&monitor_app, m, "System Monitor", 620, 520);
	if (w == NULL) {
		free(m);
		return;
	}
	w->min_w = 460;
	w->min_h = 300;
	m->hover = -1;
	look(w);
	/* Soon again: it takes two looks to know how busy things are. */
	m->last -= EVERY - 300;
	window_tick(w, 300);
}
