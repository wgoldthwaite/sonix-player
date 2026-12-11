#ifndef MONOWPS_H
#define MONOWPS_H

#include "src/gui/shell/gui.h"
#include "src/system/playback/device_state.h"

#include "lvgl/lvgl.h"

// The now-playing page of the mono theme: the CrazyBit Mono WPS from the iPod,
// stood up for the R1's portrait panel. A page of its own over the player
// sheet, shown while mono is on and hidden otherwise, so the player's three
// arrangements do not have to know about it.
//
//   status   the play mode, the place in the queue, the battery
//   artist   in the pixel face, the format boxed beside it
//   title    in the dot-matrix capitals, scrolling
//   album    and its year, small
//   meter    the track's shape in 1-bit bars, solid for what has played
//   volume   a line, solid up to the level and dotted after it
//   progress the times either side of a bar, solid then dotted
//   keys     previous, play/pause, next
//
// It reads the same snapshot the player does and keeps nothing of its own: the
// player calls monowps_update() from its poll and every track change.

// Builds the page on the player sheet. After the player's own widgets, so it
// sits over them.
void monowps_init(lv_obj_t *sheet, gui_config_t *cfg);

// Brings the page in line with `state`. `format` is the player's own format
// line ("16/44.1 FLAC", "320 kbps MP3"), split here into the boxes. Cheap when
// nothing changed: the texts are set only when they differ.
void monowps_update(const device_state_t *state, const char *format);

#endif // MONOWPS_H
