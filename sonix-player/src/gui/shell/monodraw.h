#ifndef MONODRAW_H
#define MONODRAW_H

// The drawing half of the mono theme (theme_set_mono). The palette makes the
// shared styles black and white, but the pages also round their corners, cast
// shadows and pick colours of their own in a few hundred places. Rather than
// reach into every one of them, a draw unit looks at each draw task as it is
// created -- before any other unit renders it -- and, while mono is on:
//
//   - squares every corner: fills, borders, shadows and clipped images;
//   - drops shadows;
//   - turns any colour white or grey: a colour with a hue becomes white, a
//     grey stays at its own lightness; knobs are black, so a switch or a
//     slider reads against its white indicator;
//   - draws text, icons and lines black where they sit on something light,
//     which is how a pressed row or a white button reads as Rockbox's inverse
//     selection bar.
//
// Pictures -- covers, photos -- are left alone: only images that are recoloured
// (the monochrome icons) are touched. With mono off the unit does nothing.

// Registers the unit. Once, after lv_init().
void monodraw_init(void);

#endif // MONODRAW_H
