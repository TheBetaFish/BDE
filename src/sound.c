/* SPDX-License-Identifier: 0BSD */
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "desk.h"
#include "sound.h"

struct sound sound;
static const char *pretend;
static int64_t look_at;

static int
within(int v)
{
	return v < 0 ? 0 : v > 100 ? 100 : v;
}

/* What a test sees instead of a sound card: a file with a line of numbers */
static void
pretend_look(struct sound *s)
{
	FILE *f = fopen(pretend, "r");
	int i;

	if (f == NULL)
		return;
	s->here = s->records = fscanf(f, "%d %d %d %d", &s->volume, &s->muted,
	    &s->microphone, &s->unit) == 4;
	fclose(f);
	s->ncards = 2;
	for (i = 0; i < 2; i++) {
		s->cards[i].unit = i;
		snprintf(s->cards[i].name, sizeof(s->cards[i].name), "%s",
		    i == 0 ? "Speakers" : "Headphones");
	}
}

static void
pretend_save(void)
{
	FILE *f = fopen(pretend, "w");

	if (f == NULL)
		return;
	fprintf(f, "%d %d %d %d\n", sound.volume, sound.muted,
	    sound.microphone, sound.unit);
	fclose(f);
}

void
sound_pretend(const char *path)
{
	pretend = path;
}

#ifdef __FreeBSD__

#include <sys/ioctl.h>
#include <sys/soundcard.h>
#include <sys/sysctl.h>

static int mixer = -1, mixer_unit = -1;
static int master = SOUND_MIXER_VOLUME, input = SOUND_MIXER_MIC;

/* A card can go at any time, for example one with a USB plug. */
static bool
mixer_open(int unit)
{
	char path[32];
	int has = 0, in = 0;

	if (mixer >= 0 && mixer_unit == unit)
		return true;
	if (mixer >= 0)
		close(mixer);
	snprintf(path, sizeof(path), "/dev/mixer%d", unit);
	mixer = open(path, O_RDWR | O_CLOEXEC);
	mixer_unit = unit;
	if (mixer < 0)
		return false;
	ioctl(mixer, SOUND_MIXER_READ_DEVMASK, &has);
	ioctl(mixer, SOUND_MIXER_READ_RECMASK, &in);
	/* Not all have one that's for everything. */
	master = has & SOUND_MASK_VOLUME ? SOUND_MIXER_VOLUME :
	    SOUND_MIXER_PCM;
	input = has & SOUND_MASK_RECLEV ? SOUND_MIXER_RECLEV : has & in &
	    SOUND_MASK_MIC ? SOUND_MIXER_MIC : -1;
	return true;
}

static void
real_look(struct sound *s)
{
	size_t size = sizeof(s->unit);
	int unit, mode, level = 0, muted = 0;

	if (sysctlbyname("hw.snd.default_unit", &s->unit, &size, NULL, 0) < 0 ||
	    s->unit < 0)
		return;
	for (unit = 0; unit < 32 && s->ncards < SOUND_CARDS; unit++) {
		struct sound_card *c = &s->cards[s->ncards];
		char name[48], *odd, *end;

		snprintf(name, sizeof(name), "dev.pcm.%d.mode", unit);
		size = sizeof(mode);
		if (sysctlbyname(name, &mode, &size, NULL, 0) < 0 ||
		    !(mode & 2))
			continue;
		snprintf(name, sizeof(name), "dev.pcm.%d.%%desc", unit);
		size = sizeof(c->name) - 1;
		if (sysctlbyname(name, c->name, &size, NULL, 0) < 0 &&
		    errno != ENOMEM)
			continue;
		/* A number after a name, such as " (0x1af40022)" */
		odd = strstr(c->name, " (0x");
		end = odd != NULL ? strchr(odd, ')') : NULL;
		if (end != NULL)
			memmove(odd, end + 1, strlen(end + 1) + 1);
		c->unit = unit;
		s->ncards++;
	}
	if (s->ncards == 0 || !mixer_open(s->unit))
		return;
	if (ioctl(mixer, MIXER_READ(master), &level) < 0) {
		close(mixer);
		mixer = -1;
		return;
	}
	s->here = true;
	/* The two bytes are left and right. */
	s->volume = within((level & 0xff) > (level >> 8 & 0xff) ? level & 0xff :
	    level >> 8 & 0xff);
	if (ioctl(mixer, SOUND_MIXER_READ_MUTE, &muted) == 0)
		s->muted = (muted & 1 << master) != 0;
	if (input >= 0 && ioctl(mixer, MIXER_READ(input), &level) == 0) {
		s->records = true;
		s->microphone = within(level & 0xff);
	}
}

static void
level_set(int which, int volume)
{
	int level = within(volume);

	level |= level << 8;
	if (mixer >= 0 && which >= 0)
		ioctl(mixer, MIXER_WRITE(which), &level);
}

static void
mute_set(bool on)
{
	int muted = 0;

	if (mixer < 0 || ioctl(mixer, SOUND_MIXER_READ_MUTE, &muted) < 0)
		return;
	muted = on ? muted | 1 << master : muted & ~(1 << master);
	ioctl(mixer, SOUND_MIXER_WRITE_MUTE, &muted);
}

static void
unit_set(int unit)
{
	if (sysctlbyname("hw.snd.default_unit", NULL, NULL, &unit,
	    sizeof(unit)) < 0)
		toast("That can't be used: %s", strerror(errno));
}

/* Two notes that fade away. Another process plays them, as it takes a while. */
void
sound_try(void)
{
	enum { RATE = 48000, LENGTH = RATE * 3 / 4 };
	static int16_t wave[LENGTH][2];
	int i, fd, rate = RATE, channels = 2, format = AFMT_S16_LE;
	char path[32];

	if (pretend != NULL)
		return;
	for (i = 0; i < LENGTH; i++) {
		double t = (double)i / RATE, v = 0;

		v += sin(t * 2 * M_PI * 587.33) * exp(-t * 7);
		if (t > 0.16)
			v += sin((t - 0.16) * 2 * M_PI * 880) * exp((0.16 - t) *
			    7);
		/* It begins and ends without a click. */
		v *= t < 0.004 ? t / 0.004 : t > 0.70 ? (0.75 - t) / 0.05 : 1;
		wave[i][0] = wave[i][1] = (int16_t)(v * 9000);
	}
	snprintf(path, sizeof(path), "/dev/dsp%d", sound.unit);
	if (fork() != 0)
		return;
	fd = open(path, O_WRONLY | O_CLOEXEC);
	if (fd >= 0 && ioctl(fd, SNDCTL_DSP_SETFMT, &format) == 0 &&
	    ioctl(fd, SNDCTL_DSP_CHANNELS, &channels) == 0 &&
	    ioctl(fd, SNDCTL_DSP_SPEED, &rate) == 0) {
		const char *p = (const char *)wave;
		size_t left = sizeof(wave);
		ssize_t n;

		while (left > 0 && (n = write(fd, p, left)) > 0) {
			p += n;
			left -= (size_t)n;
		}
		ioctl(fd, SNDCTL_DSP_SYNC, NULL);
	}
	_exit(0);
}

#else

/* On Linux, BDE is a window on a desktop that has its own for this. */
enum { master, input };
static void real_look(struct sound *s) { (void)s; }
static void level_set(int which, int volume) { (void)which; (void)volume; }
static void mute_set(bool on) { (void)on; }
static void unit_set(int unit) { (void)unit; }
void sound_try(void) { }

#endif

static bool
look(void)
{
	struct sound now;
	bool changed;

	memset(&now, 0, sizeof(now));
	if (pretend != NULL)
		pretend_look(&now);
	else
		real_look(&now);
	changed = memcmp(&now, &sound, sizeof(now)) != 0;
	sound = now;
	return changed;
}

bool
sound_step(int64_t now)
{
	if (now < look_at)
		return false;
	look_at = now + 1500;
	return look();
}

void
sound_mute(bool on)
{
	sound.muted = on;
	if (pretend != NULL)
		pretend_save();
	else
		mute_set(on);
}

void
sound_volume(int volume)
{
	sound.volume = within(volume);
	if (sound.muted)
		sound_mute(false);
	if (pretend != NULL)
		pretend_save();
	else
		level_set(master, sound.volume);
}

void
sound_microphone(int volume)
{
	sound.microphone = within(volume);
	if (pretend != NULL)
		pretend_save();
	else
		level_set(input, sound.microphone);
}

void
sound_pick(int unit)
{
	sound.unit = unit;
	if (pretend != NULL)
		pretend_save();
	else
		unit_set(unit);
	look();
}
