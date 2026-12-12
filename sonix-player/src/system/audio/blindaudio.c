#include "blindaudio.h"

#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "src/system/audio/audio.h"
#include "src/system/audio/blindvoice.h"
#include "src/system/decode/decode.h"
#include "src/system/decode/sndfile.h"

#define RATE 44100
#define CHUNK 256	   // frames a write: under six milliseconds, so a press is heard as it is made
#define BUFFER_MS 40   // as short as the output allows without stuttering
#define TAIL_MS 150	   // silence after the last cue, to push it out before the close drops the buffer

// The boot chime's voice (bootchime.c): a square wave at a 12.5% duty cycle,
// its volume in sixteen steps. A little louder than the chime, for a pocket.
#define LEVEL 0.07
#define DUTY 0.125
#define ENVELOPE_STEPS 16

#define SIDETONE_HZ 880.0
#define SIDETONE_RAMP 128 // frames to come up or go down in, against the click

// The preview: from a third of the way in, where a song is usually under way,
// for a few seconds, a little under the cues.
#define PREVIEW_MS 7000
#define PREVIEW_FADE_IN_MS 120
#define PREVIEW_FADE_OUT_MS 700
#define PREVIEW_GAIN 0.55
#define RING_FRAMES (RATE / 2)

// The voice saying the letters, a touch over the cues.
#define VOICE_GAIN 0.32
#define VOICE_STRETCH (RATE / BLINDVOICE_RATE) // output frames a voice sample

typedef struct {
	double hz; // 0 for a rest
	int ms;
	int decay_ms; // from the start of the note to silence
	double duty;
} note_t;

#define C3 130.8
#define C4 261.6
#define A4 440.0
#define G5 784.0
#define C6 1046.5
#define E6 1318.5
#define G6 1568.0
#define C7 2093.0

#define N(hz, ms) {hz, ms, (ms) * 2, DUTY}
#define RING(hz, ms) {hz, ms, ms, DUTY}
#define REST(ms) {0, ms, ms, DUTY}

static const note_t CUE_ENTER[] = {N(G5, 60), RING(C6, 140)};
static const note_t CUE_LEAVE[] = {N(C6, 60), RING(G5, 160)};
static const note_t CUE_UNIQUE[] = {N(E6, 50), RING(C7, 180)};
static const note_t CUE_NONE[] = {{C3, 240, 300, 0.5}};
static const note_t CUE_DELETE[] = {RING(A4, 60)};
static const note_t CUE_SONG[] = {RING(G6, 40)};
static const note_t CUE_LIST[] = {RING(G6, 40), REST(40), RING(G6, 40)};
static const note_t CUE_EDGE[] = {RING(C4, 90)};
static const note_t CUE_QUEUED[] = {N(C6, 60), N(E6, 60), RING(G6, 200)};
static const note_t CUE_PLAY[] = {N(C6, 60), N(E6, 60), N(G6, 60), RING(C7, 320)};

static const struct {
	const note_t *notes;
	int count;
} CUES[] = {
#define CUE(a) {a, (int)(sizeof(a) / sizeof(a[0]))}
	[BLINDAUDIO_CUE_ENTER] = CUE(CUE_ENTER),   [BLINDAUDIO_CUE_LEAVE] = CUE(CUE_LEAVE),
	[BLINDAUDIO_CUE_UNIQUE] = CUE(CUE_UNIQUE),
	[BLINDAUDIO_CUE_NONE] = CUE(CUE_NONE),	   [BLINDAUDIO_CUE_DELETE] = CUE(CUE_DELETE),
	[BLINDAUDIO_CUE_SONG] = CUE(CUE_SONG),	   [BLINDAUDIO_CUE_LIST] = CUE(CUE_LIST),
	[BLINDAUDIO_CUE_EDGE] = CUE(CUE_EDGE),	   [BLINDAUDIO_CUE_QUEUED] = CUE(CUE_QUEUED),
	[BLINDAUDIO_CUE_PLAY] = CUE(CUE_PLAY),
#undef CUE
};
#define CUE_COUNT ((int)(sizeof(CUES) / sizeof(CUES[0])))

static double square(double phase, double duty) { return phase < duty ? 1.0 : -duty / (1.0 - duty); }

// Mono, at RATE. Rendered once, at the first start.
static int16_t *cue_pcm[CUE_COUNT];
static int cue_len[CUE_COUNT];

static void render_cues(void) {
	for (int c = 0; c < CUE_COUNT; c++) {
		if (cue_pcm[c]) {
			continue;
		}
		int frames = 0;
		for (int n = 0; n < CUES[c].count; n++) {
			frames += RATE * CUES[c].notes[n].ms / 1000;
		}
		int16_t *pcm = calloc((size_t)frames, sizeof(*pcm));
		if (!pcm) {
			continue;
		}
		int at = 0;
		for (int n = 0; n < CUES[c].count; n++) {
			const note_t *note = &CUES[c].notes[n];
			int len = RATE * note->ms / 1000;
			double decay = RATE * note->decay_ms / 1000.0;
			for (int i = 0; i < len && note->hz > 0; i++) {
				int step = (int)((ENVELOPE_STEPS - 1) * (1.0 - i / decay) + 0.999);
				double env = step > 0 ? (double)step / (ENVELOPE_STEPS - 1) : 0.0;
				pcm[at + i] = (int16_t)(32767.0 * LEVEL * env * square(fmod(i * note->hz / RATE, 1.0), note->duty));
			}
			at += len;
		}
		cue_pcm[c] = pcm;
		cue_len[c] = frames;
	}
}

// ---------------------------------------------------------------------------
// The state the mixer reads, under `lock`.
// ---------------------------------------------------------------------------

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t preview_cond = PTHREAD_COND_INITIALIZER;
static bool running;
static bool stopping;
static pthread_t mixer_thread, preview_thread;

static bool sidetone_on;
static int sidetone_level; // 0..SIDETONE_RAMP
static double sidetone_phase;

static int cue_now = -1; // waits while the voice speaks: one thing said at a time
static int cue_at;

static int16_t *voice;
static int voice_len, voice_at; // in voice samples, and output frames into it

// The preview: the decoder thread fills the ring, the mixer drains it.
// `preview_gen` moves on every request, and a decode that finds it moved has
// been overtaken and stops.
static int16_t ring[RING_FRAMES * 2];
static int ring_read, ring_fill;
static unsigned preview_gen;
static char preview_path[1024];
static bool preview_pending;

// ---------------------------------------------------------------------------
// The preview's decoder
// ---------------------------------------------------------------------------

// Pushes stereo frames into the ring, waiting for room. False once overtaken.
static bool ring_push(const int16_t *frames, int count, unsigned gen) {
	while (count > 0) {
		pthread_mutex_lock(&lock);
		if (gen != preview_gen || stopping) {
			pthread_mutex_unlock(&lock);
			return false;
		}
		int room = RING_FRAMES - ring_fill;
		int n = count < room ? count : room;
		for (int i = 0; i < n; i++) {
			int at = (ring_read + ring_fill + i) % RING_FRAMES;
			ring[2 * at] = frames[2 * i];
			ring[2 * at + 1] = frames[2 * i + 1];
		}
		ring_fill += n;
		pthread_mutex_unlock(&lock);
		frames += 2 * n;
		count -= n;
		if (count > 0) {
			usleep(10 * 1000);
		}
	}
	return true;
}

static void decode_preview(const char *path, unsigned gen) {
	decode_format_t format = decode_detect_format(path);
	if (format == DECODE_FORMAT_UNKNOWN && sndfile_available()) {
		format = DECODE_FORMAT_SNDFILE; // a plain WAV, as waveform.c reads one
	}
	decoder_t *dec = format == DECODE_FORMAT_UNKNOWN ? NULL : decoder_open(path, format);
	if (!dec) {
		fprintf(stderr, "blindaudio: no preview of %s\n", path);
		return;
	}
	if (decoder_passthrough(dec) && !decoder_dsd_to_pcm(dec)) {
		decoder_close(dec);
		return;
	}
	int channels = decoder_channels(dec);
	int rate = decoder_sample_rate(dec);
	if (channels <= 0 || rate <= 0) {
		decoder_close(dec);
		return;
	}
	printf("blindaudio: previewing %s\n", path);
	uint64_t total = decoder_total_pcm_frames(dec);
	if (total > (uint64_t)rate * 20) {
		decoder_seek_to_frame(dec, total / 3);
	}

	enum { IN = 1024 };
	short *in = malloc(sizeof(short) * (size_t)(IN + 1) * (size_t)channels);
	int16_t out[2 * 512];
	if (!in) {
		decoder_close(dec);
		return;
	}

	// Linear interpolation to RATE. `in` keeps the last frame of the chunk
	// before in its first slot, so a step can always look one frame ahead.
	double step = (double)rate / RATE;
	double pos = 0;
	int have = 0; // frames in `in`
	long made = 0;
	long length = (long)RATE * PREVIEW_MS / 1000;
	long fade_in = (long)RATE * PREVIEW_FADE_IN_MS / 1000;
	long fade_out = (long)RATE * PREVIEW_FADE_OUT_MS / 1000;
	bool alive = true;

	while (alive && made < length) {
		if (have >= 1) {
			memmove(in, in + (size_t)(have - 1) * (size_t)channels, sizeof(short) * (size_t)channels);
			pos -= have - 1;
			have = 1;
		}
		uint64_t got = decoder_read_pcm_frames_s16(dec, IN, in + (size_t)have * (size_t)channels);
		if (got == 0) {
			break;
		}
		have += (int)got;

		int n = 0;
		while (pos + 1 < have && made < length) {
			int i = (int)pos;
			double f = pos - i;
			const short *a = in + (size_t)i * (size_t)channels;
			const short *b = a + channels;
			double l = a[0] + (b[0] - a[0]) * f;
			double r = channels > 1 ? a[1] + (b[1] - a[1]) * f : l;
			double gain = PREVIEW_GAIN;
			if (made < fade_in) {
				gain *= (double)made / fade_in;
			} else if (made > length - fade_out) {
				gain *= (double)(length - made) / fade_out;
			}
			out[2 * n] = (int16_t)(l * gain);
			out[2 * n + 1] = (int16_t)(r * gain);
			made++;
			pos += step;
			if (++n == 512) {
				alive = ring_push(out, n, gen);
				n = 0;
				if (!alive) {
					break;
				}
			}
		}
		if (alive && n > 0) {
			alive = ring_push(out, n, gen);
		}
	}
	free(in);
	decoder_close(dec);
}

static void *preview_func(void *arg) {
	(void)arg;
	pthread_mutex_lock(&lock);
	while (!stopping) {
		if (!preview_pending) {
			pthread_cond_wait(&preview_cond, &lock);
			continue;
		}
		preview_pending = false;
		char path[sizeof(preview_path)];
		snprintf(path, sizeof(path), "%s", preview_path);
		unsigned gen = preview_gen;
		pthread_mutex_unlock(&lock);
		if (path[0]) {
			decode_preview(path, gen);
		}
		pthread_mutex_lock(&lock);
	}
	pthread_mutex_unlock(&lock);
	return NULL;
}

// ---------------------------------------------------------------------------
// The mixer
// ---------------------------------------------------------------------------

static void mix(int16_t *out, int frames) {
	pthread_mutex_lock(&lock);
	for (int i = 0; i < frames; i++) {
		double v = 0;
		if (sidetone_on && sidetone_level < SIDETONE_RAMP) {
			sidetone_level++;
		} else if (!sidetone_on && sidetone_level > 0) {
			sidetone_level--;
		}
		if (sidetone_level > 0) {
			v += 32767.0 * LEVEL * sidetone_level / SIDETONE_RAMP * square(sidetone_phase, DUTY);
			sidetone_phase = fmod(sidetone_phase + SIDETONE_HZ / RATE, 1.0);
		}
		if (voice) {
			int k = voice_at / VOICE_STRETCH;
			double f = (double)(voice_at % VOICE_STRETCH) / VOICE_STRETCH;
			double a = voice[k], b = k + 1 < voice_len ? voice[k + 1] : 0;
			v += VOICE_GAIN * (a + (b - a) * f);
			if (++voice_at >= voice_len * VOICE_STRETCH) {
				free(voice);
				voice = NULL;
			}
		} else if (cue_now >= 0) {
			v += cue_pcm[cue_now][cue_at++];
			if (cue_at >= cue_len[cue_now]) {
				cue_now = -1;
			}
		}
		double l = v, r = v;
		if (ring_fill > 0) {
			l += ring[2 * ring_read];
			r += ring[2 * ring_read + 1];
			ring_read = (ring_read + 1) % RING_FRAMES;
			ring_fill--;
		}
		out[2 * i] = (int16_t)(l > 32767 ? 32767 : l < -32768 ? -32768 : l);
		out[2 * i + 1] = (int16_t)(r > 32767 ? 32767 : r < -32768 ? -32768 : r);
	}
	pthread_mutex_unlock(&lock);
}

static void *mixer_func(void *arg) {
	(void)arg;
	int16_t buf[CHUNK * 2];
	for (;;) {
		pthread_mutex_lock(&lock);
		// Stopping waits for the cue sounding -- it is usually the one that
		// says what was done -- but not for a preview or a held key.
		bool done = stopping && cue_now < 0 && !voice;
		pthread_mutex_unlock(&lock);
		if (done || audio_external_wanted()) {
			break;
		}
		mix(buf, CHUNK);
		audio_external_write(buf, CHUNK);
	}
	memset(buf, 0, sizeof(buf));
	for (int at = 0; at < RATE * TAIL_MS / 1000; at += CHUNK) {
		audio_external_write(buf, CHUNK);
	}
	audio_external_end();
	return NULL;
}

bool blindaudio_start(void) {
	if (running) {
		return true;
	}
	render_cues();
	if (!audio_external_begin_yielding(RATE, 2, 16, BUFFER_MS)) {
		fprintf(stderr, "blindaudio: no output\n");
		return false;
	}
	pthread_mutex_lock(&lock);
	stopping = false;
	sidetone_on = false;
	sidetone_level = 0;
	cue_now = -1;
	free(voice);
	voice = NULL;
	ring_read = ring_fill = 0;
	preview_pending = false;
	pthread_mutex_unlock(&lock);
	if (pthread_create(&mixer_thread, NULL, mixer_func, NULL) != 0) {
		audio_external_end();
		return false;
	}
	if (pthread_create(&preview_thread, NULL, preview_func, NULL) != 0) {
		pthread_mutex_lock(&lock);
		stopping = true;
		pthread_mutex_unlock(&lock);
		pthread_join(mixer_thread, NULL);
		return false;
	}
	running = true;
	return true;
}

void blindaudio_stop(void) {
	if (!running) {
		return;
	}
	pthread_mutex_lock(&lock);
	stopping = true;
	sidetone_on = false;
	preview_gen++;
	ring_fill = 0;
	pthread_cond_signal(&preview_cond);
	pthread_mutex_unlock(&lock);
	pthread_join(preview_thread, NULL);
	pthread_join(mixer_thread, NULL);
	running = false;
}

bool blindaudio_running(void) { return running; }

void blindaudio_sidetone(bool on) {
	pthread_mutex_lock(&lock);
	sidetone_on = on;
	pthread_mutex_unlock(&lock);
}

void blindaudio_cue(blindaudio_cue_t cue) {
	if ((int)cue < 0 || (int)cue >= CUE_COUNT || !cue_pcm[cue]) {
		return;
	}
	pthread_mutex_lock(&lock);
	cue_now = (int)cue;
	cue_at = 0;
	pthread_mutex_unlock(&lock);
}

int blindaudio_say(char ch) {
	int samples = 0;
	int16_t *clip = blindvoice_decode(ch, &samples);
	if (!clip) {
		return 0;
	}
	pthread_mutex_lock(&lock);
	free(voice);
	voice = clip;
	voice_len = samples;
	voice_at = 0;
	cue_now = -1; // whatever was sounding gives way
	pthread_mutex_unlock(&lock);
	printf("blindaudio: saying %c\n", ch);
	return samples * 1000 / BLINDVOICE_RATE;
}

void blindaudio_preview(const char *path) {
	pthread_mutex_lock(&lock);
	preview_gen++;
	ring_fill = 0;
	snprintf(preview_path, sizeof(preview_path), "%s", path ? path : "");
	preview_pending = path != NULL;
	pthread_cond_signal(&preview_cond);
	pthread_mutex_unlock(&lock);
}
