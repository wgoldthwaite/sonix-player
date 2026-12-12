#ifndef BLINDAUDIO_H
#define BLINDAUDIO_H

#include <stdbool.h>

// The sound of blind mode (blindplay.h): everything the player says while the
// screen is not being looked at. One output, held for as long as the mode is
// on, with four things mixed into it:
//
//   the sidetone   a tone for as long as the Morse key is down, as a keyer
//                  sounds one -- the press is heard as it is made
//   the cues       short 8-bit figures in the boot chime's voice: one match
//                  left, nothing found, queued, played
//   the voice      the letter just typed, spoken
//   the preview    a few seconds of a track, from a third of the way in, so the
//                  match is recognised by ear rather than read
//
// The music is paused while it runs: the output takes one writer.

typedef enum {
	BLINDAUDIO_CUE_ENTER,	// the mode is on: two notes up
	BLINDAUDIO_CUE_LEAVE,	// and off: the same two down
	BLINDAUDIO_CUE_UNIQUE,	// a letter taken, one match left
	BLINDAUDIO_CUE_NONE,	// nothing matches, or no such letter: a low buzz
	BLINDAUDIO_CUE_DELETE,	// a letter taken back
	BLINDAUDIO_CUE_SONG,	// the next match is a song: one blip
	BLINDAUDIO_CUE_LIST,	// the next match is a playlist: two
	BLINDAUDIO_CUE_EDGE,	// no match further that way
	BLINDAUDIO_CUE_QUEUED,	// added to the queue
	BLINDAUDIO_CUE_PLAY,	// playing it now
} blindaudio_cue_t;

// Opens the output. False when it could not be had.
bool blindaudio_start(void);

// Lets the cue that is sounding finish, then closes the output. Blocks for as
// long as that takes: a few hundred milliseconds at most.
void blindaudio_stop(void);

bool blindaudio_running(void);

// The Morse key's tone, on while it is held.
void blindaudio_sidetone(bool on);

// A cue, in place of whatever cue is sounding; after the voice, if it is
// speaking.
void blindaudio_cue(blindaudio_cue_t cue);

// Says the letter or digit `ch`; a cue asked for meanwhile waits for it. How
// long it takes, in milliseconds, or 0 when there is no such clip.
int blindaudio_say(char ch);

// A few seconds of `path`, in place of any preview playing; NULL stops it.
void blindaudio_preview(const char *path);

#endif // BLINDAUDIO_H
