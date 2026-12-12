#ifndef BLINDPLAY_H
#define BLINDPLAY_H

#include <stdbool.h>

// Blind mode: picking music in a pocket, by feel and by ear.
//
// Tap power three times to come in, or hold power and press play (which also
// leaves). The screen stays as it was before the taps. The music pauses and
// the buttons change jobs until the mode ends:
//
//   power        the Morse key: a tap is a dot, a press a dash. A pause ends
//                the letter. Held two seconds, it leaves.
//   volume -/+   the next and the previous match
//   next         takes the last letter back; with none left, leaves
//   play         a song goes into the queue, a playlist plays shuffled.
//                Held: the song plays now, the playlist is shuffled into the
//                queue.
//
// Every letter narrows the songs and playlists to those whose name starts with
// what was typed, whose initials do, or with a word that does -- "BR" is
// Bohemian Rhapsody. Each letter is said aloud as it is taken, then the best
// match is previewed: a few seconds of it from a third of the way in. The rest
// is said in 8-bit cues (blindaudio.h).
// Twenty seconds without a press and it leaves on its own, the music as it was;
// so does the screen going to sleep while the mode is on.

typedef enum {
	BLINDPLAY_BTN_MORSE, // power
	BLINDPLAY_BTN_UP,	 // volume up
	BLINDPLAY_BTN_DOWN,	 // volume down
	BLINDPLAY_BTN_PLAY,
	BLINDPLAY_BTN_BACK,	 // next (and previous, where there is one)
	BLINDPLAY_BTN_COUNT,
} blindplay_button_t;

// Any thread. Whether the buttons belong to blind mode now.
bool blindplay_active(void);

// Any thread: in, or out.
void blindplay_toggle(void);

// Any thread: in, after three taps of power, with the screen put back on or
// off as it was before the first of them toggled it.
void blindplay_enter_from_taps(bool screen_was_on);

// Any thread: a button of blind mode went down or came up.
void blindplay_button(blindplay_button_t button, bool down);

#endif // BLINDPLAY_H
