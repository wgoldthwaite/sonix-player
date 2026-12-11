#ifndef BOOTCHIME_H
#define BOOTCHIME_H

// A soft ding once the player is up, so a player started in a pocket says it
// has finished booting. An 8-bit chime made here -- no file to load -- played
// through the external output the metronome uses, which hands the output back
// at once if something else wants it. Nothing when music is already playing,
// and nothing at all when the chime is switched off ([ui] boot_chime = 0).

// Starts the chime on a thread of its own and returns at once. Call once the
// interface is drawn.
void bootchime_play(void);

#endif // BOOTCHIME_H
