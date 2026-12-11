#include "bootchime.h"

#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "src/system/audio/audio.h"
#include "src/system/core/config.h"
#include "src/system/streaming/radio.h"

#define RATE 44100
#define CHUNK 1024 // frames a write

// The output is closed with a drop, not a drain (audio.c): whatever is still
// in its buffer is thrown away. So the buffer is kept short and the chime is
// followed by more silence than it holds, which is what pushes the last note
// out to the speaker before the close.
#define BUFFER_MS 100
#define TAIL_MS 300

// An 8-bit chime, to go with the mono theme: a square wave running up C, E and
// G to the C above, the last one left to ring, the way a console says it has
// switched on. The volume moves in sixteen steps, as a 4-bit envelope does on
// those chips. Quiet -- squares are loud for their level -- and a 12.5% duty
// cycle takes the buzz off.
#define LEVEL 0.055
#define DUTY 0.125
#define ENVELOPE_STEPS 16

static const struct {
	double hz;
	int ms;		  // how long the note sounds
	int decay_ms; // how long it takes to fade out, from the start of the note
} NOTES[] = {
	{1046.5, 70, 140},	// C6
	{1318.5, 70, 140},	// E6
	{1568.0, 70, 140},	// G6
	{2093.0, 520, 520}, // C7, ringing
};
#define NOTE_COUNT (sizeof(NOTES) / sizeof(NOTES[0]))

static int16_t *render(int *frames_out) {
	int frames = RATE * TAIL_MS / 1000;
	for (size_t n = 0; n < NOTE_COUNT; n++) {
		frames += RATE * NOTES[n].ms / 1000;
	}
	int16_t *pcm = calloc((size_t)frames * 2, sizeof(*pcm)); // the tail stays silent
	if (!pcm) {
		return NULL;
	}
	int at = 0;
	for (size_t n = 0; n < NOTE_COUNT; n++) {
		int len = RATE * NOTES[n].ms / 1000;
		double decay = RATE * NOTES[n].decay_ms / 1000.0;
		for (int i = 0; i < len; i++) {
			double phase = fmod(i * NOTES[n].hz / RATE, 1.0);
			// The envelope falls in whole steps, from 15 down to 0.
			int step = (int)((ENVELOPE_STEPS - 1) * (1.0 - i / decay) + 0.999);
			double env = step > 0 ? (double)step / (ENVELOPE_STEPS - 1) : 0.0;
			int16_t v = (int16_t)(32767.0 * LEVEL * env * (phase < DUTY ? 1.0 : -DUTY / (1.0 - DUTY)));
			pcm[2 * (at + i)] = v;
			pcm[2 * (at + i) + 1] = v;
		}
		at += len;
	}
	*frames_out = frames;
	return pcm;
}

// How long after the loop starts: the remembered track is put back a moment
// after the first frame, and the chime comes after it rather than under it.
#define DELAY_US (1200 * 1000)

static void *chime_thread(void *arg) {
	(void)arg;
	usleep(DELAY_US);
	if (audio_get_status() == AUDIO_STATUS_PLAYING || radio_is_playing() || radio_is_connecting()) {
		return NULL; // the music says it is up already
	}
	int frames;
	int16_t *pcm = render(&frames);
	if (!pcm) {
		return NULL;
	}
	if (audio_external_begin_yielding(RATE, 2, 16, BUFFER_MS)) {
		for (int at = 0; at < frames && !audio_external_wanted(); at += CHUNK) {
			int n = frames - at < CHUNK ? frames - at : CHUNK;
			audio_external_write(pcm + 2 * at, n);
		}
		audio_external_end();
		printf("bootchime: played\n");
	} else {
		fprintf(stderr, "bootchime: no output to ring on\n");
	}
	free(pcm);
	return NULL;
}

void bootchime_play(void) {
	if (!config_get_bool("ui", "boot_chime", true)) {
		return;
	}
	pthread_t thread;
	if (pthread_create(&thread, NULL, chime_thread, NULL) == 0) {
		pthread_detach(thread);
	}
}
