#ifndef BLINDVOICE_H
#define BLINDVOICE_H

#include <stdint.h>

// The letters and digits blind mode says as they are typed: a-z and 0-9 in
// espeak-ng's voice, packed as IMA ADPCM by tools/blindvoice/voice2c.py.

#define BLINDVOICE_RATE 11025

typedef struct {
	char ch;
	const uint8_t *bits; // two samples a byte, the first in the low nibble
	int samples;
} blindvoice_clip_t;

extern const blindvoice_clip_t blindvoice_clips[];
extern const int blindvoice_clip_count;

// `ch` unpacked to 16-bit samples at BLINDVOICE_RATE, in a buffer the caller
// frees; NULL when there is no clip for it.
int16_t *blindvoice_decode(char ch, int *samples);

#endif // BLINDVOICE_H
