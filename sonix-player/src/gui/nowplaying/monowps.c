#include "monowps.h"

#include <stdio.h>
#include <string.h>

#include "src/gui/fonts/fonts.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/monoicons.h"
#include "src/gui/shell/scrolltext.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/system/audio/waveform.h"
#include "src/system/library/metadata.h"

// The page is laid out for the R1's 800 rows and pulled up from the bottom on
// a shorter panel: everything from the meter down is placed from the bottom
// edge, and the meter takes whatever is left between.
#define PAD 20
#define STATUS_H 44 // the chevron's width, which the play mode sits beside
#define ARTIST_Y 96
#define TITLE_Y 146
#define ALBUM_Y 214
#define METER_TOP 270
#define METER_GAP 3 // between two bars
#define KEYS_H 96
#define KEYS_BOTTOM 18
#define PROGRESS_FROM_BOTTOM 160 // the progress row's top, up from the bottom edge
#define VOLUME_FROM_BOTTOM 222
#define METER_FROM_BOTTOM 262 // the meter's baseline
#define BAR_H 14			  // the played part of the progress bar
#define TIME_W 92
#define DOT_LEN 2			  // a dotted line: two on, four off
#define DOT_GAP 4

static lv_obj_t *root;
static int page_w, page_h;

static lv_obj_t *mode_icon;
static lv_obj_t *queue_label;
static lv_obj_t *battery_icon;
static lv_obj_t *artist_label;
static lv_obj_t *badge[2];
static lv_obj_t *title_label;
static lv_obj_t *album_label;

static lv_obj_t *bars[WAVEFORM_BARS];
static uint8_t levels[WAVEFORM_BARS];
static int levels_known;
static int bars_lit = -1;
static int meter_h;

static lv_obj_t *vol_label;
static lv_obj_t *vol_solid, *vol_dots;
static lv_point_precise_t vol_solid_pts[2], vol_dots_pts[2];
static int vol_x0, vol_w;

static lv_obj_t *time_now, *time_total;
static lv_obj_t *progress_box;
static lv_obj_t *progress_fill, *progress_dots;
static lv_point_precise_t progress_dots_pts[2];
static int progress_w;
static double shown_total;

static lv_obj_t *play_key_icon;

static char shown_file[512];

// --- building -------------------------------------------------------------

static lv_obj_t *text(lv_obj_t *parent, const lv_font_t *font, bool dim) {
	lv_obj_t *label = lv_label_create(parent);
	lv_obj_add_style(label, dim ? &theme_style_text_dim : &theme_style_text, 0);
	lv_obj_set_style_text_font(label, font, 0);
	lv_label_set_text(label, "");
	return label;
}

// A label in a box: the format beside the artist, as the theme draws "AAC" and
// "320K".
static lv_obj_t *boxed(lv_obj_t *parent) {
	lv_obj_t *label = text(parent, &font_ui_16, false);
	lv_obj_set_style_border_width(label, 2, 0);
	lv_obj_set_style_border_color(label, theme()->text_primary, 0);
	lv_obj_set_style_pad_hor(label, 6, 0);
	lv_obj_set_style_pad_ver(label, 2, 0);
	return label;
}

static lv_obj_t *line(lv_obj_t *parent, lv_point_precise_t *pts, int width, bool dotted) {
	lv_obj_t *l = lv_line_create(parent);
	lv_line_set_points(l, pts, 2);
	lv_obj_set_style_line_width(l, width, 0);
	lv_obj_set_style_line_color(l, theme()->text_primary, 0);
	if (dotted) {
		lv_obj_set_style_line_dash_width(l, DOT_LEN, 0);
		lv_obj_set_style_line_dash_gap(l, DOT_GAP, 0);
	}
	return l;
}

static void prev_cb(lv_event_t *e) {
	(void)e;
	player_screen_prev();
}

static void play_cb(lv_event_t *e) {
	(void)e;
	player_key_play_pause();
}

static void next_cb(lv_event_t *e) {
	(void)e;
	player_screen_next();
}

// A tap on the bar goes to that place in the track.
static void seek_cb(lv_event_t *e) {
	lv_indev_t *indev = lv_indev_active();
	if (!indev || shown_total <= 0) {
		return;
	}
	lv_point_t p;
	lv_indev_get_point(indev, &p);
	lv_area_t a;
	lv_obj_get_coords(lv_event_get_target(e), &a);
	double frac = (double)(p.x - a.x1) / (double)LV_MAX(1, lv_area_get_width(&a));
	device_state_seek(LV_CLAMP(0.0, frac, 1.0) * shown_total);
}

static lv_obj_t *key(lv_obj_t *parent, const lv_image_dsc_t *icon, lv_event_cb_t cb, int x, int w) {
	lv_obj_t *btn = lv_button_create(parent);
	lv_obj_add_style(btn, &theme_style_card, 0);
	lv_obj_add_style(btn, &theme_style_card_pressed, LV_STATE_PRESSED);
	lv_obj_set_style_shadow_width(btn, 0, 0);
	lv_obj_set_style_border_width(btn, 2, 0);
	lv_obj_set_style_border_color(btn, theme()->text_primary, 0);
	lv_obj_set_size(btn, w, KEYS_H);
	lv_obj_set_pos(btn, x, page_h - KEYS_BOTTOM - KEYS_H);
	lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, NULL);
	lv_obj_t *img = lv_image_create(btn);
	lv_image_set_src(img, icon);
	lv_obj_add_style(img, &theme_style_icon, 0);
	lv_obj_center(img);
	return img;
}

static void refresh_theme(void) {
	if (!root) {
		return;
	}
	lv_obj_set_hidden(root, !theme_is_mono());
	if (theme_is_mono()) {
		lv_obj_move_foreground(root);
	}
}

void monowps_init(lv_obj_t *sheet, gui_config_t *cfg) {
	page_w = cfg->screen_width;
	page_h = cfg->screen_height;

	root = lv_obj_create(sheet);
	lv_obj_add_style(root, &theme_style_screen, 0);
	lv_obj_set_size(root, page_w, page_h);
	lv_obj_set_pos(root, 0, 0);
	lv_obj_set_style_pad_all(root, 0, 0);
	lv_obj_set_style_border_width(root, 0, 0);
	lv_obj_set_scrollable(root, false);
	// Pushed away the same way as the player it stands over.
	player_sheet_attach_drag(root, false);

	// The status line: the play mode, the place in the queue, the battery, on
	// the line of the shared chevron, which is the way back here as on every
	// page.
	int status_mid = back_btn_centre_y();
	mode_icon = lv_image_create(root);
	lv_image_set_src(mode_icon, &mono_wps_stop);
	lv_obj_add_style(mode_icon, &theme_style_icon, 0);
	lv_image_set_scale(mode_icon, LV_SCALE_NONE / 2); // the bitmap at twice, not four times
	lv_image_set_antialias(mode_icon, false);
	lv_obj_set_size(mode_icon, 26, 26);
	lv_image_set_inner_align(mode_icon, LV_IMAGE_ALIGN_CENTER);
	lv_obj_set_pos(mode_icon, PAD + STATUS_H, status_mid - 13);

	queue_label = text(root, &font_ui_20, false);
	lv_obj_align(queue_label, LV_ALIGN_TOP_MID, 0, status_mid - 12);

	battery_icon = lv_image_create(root);
	lv_image_set_src(battery_icon, mono_battery[9]);
	lv_obj_add_style(battery_icon, &theme_style_icon, 0);
	lv_obj_align(battery_icon, LV_ALIGN_TOP_RIGHT, -PAD, status_mid - 10);

	// The artist, and the format boxed at the end of the same line.
	lv_obj_t *badges = lv_obj_create(root);
	lv_obj_remove_style_all(badges);
	lv_obj_set_size(badges, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
	lv_obj_set_flex_flow(badges, LV_FLEX_FLOW_ROW);
	lv_obj_set_style_pad_gap(badges, 8, 0);
	lv_obj_align(badges, LV_ALIGN_TOP_RIGHT, -PAD, ARTIST_Y + 6);
	badge[0] = boxed(badges);
	badge[1] = boxed(badges);

	artist_label = text(root, &font_ui_28, false);
	lv_obj_set_pos(artist_label, PAD, ARTIST_Y);
	lv_obj_set_width(artist_label, page_w - 2 * PAD);
	lv_label_set_long_mode(artist_label, LV_LABEL_LONG_SCROLL_CIRCULAR);
	scrolltext_apply(artist_label);

	title_label = text(root, &font_mono_dots, false);
	lv_obj_set_pos(title_label, PAD, TITLE_Y);
	lv_obj_set_width(title_label, page_w - 2 * PAD);
	lv_label_set_long_mode(title_label, LV_LABEL_LONG_SCROLL_CIRCULAR);
	scrolltext_apply(title_label);

	album_label = text(root, &font_ui_20, false);
	lv_obj_set_pos(album_label, PAD, ALBUM_Y);
	lv_obj_set_width(album_label, page_w - 2 * PAD);
	lv_label_set_long_mode(album_label, LV_LABEL_LONG_SCROLL_CIRCULAR);
	scrolltext_apply(album_label);

	// The meter: one bar a column of the track's shape, standing on a line.
	int baseline = page_h - METER_FROM_BOTTOM;
	meter_h = LV_MAX(baseline - METER_TOP, 40);
	int pitch = (page_w - 2 * PAD) / WAVEFORM_BARS;
	int left = (page_w - pitch * WAVEFORM_BARS) / 2;
	for (int i = 0; i < WAVEFORM_BARS; i++) {
		bars[i] = lv_obj_create(root);
		lv_obj_remove_style_all(bars[i]);
		lv_obj_set_style_bg_opa(bars[i], LV_OPA_COVER, 0);
		lv_obj_set_style_bg_color(bars[i], theme()->text_primary, 0);
		lv_obj_set_size(bars[i], pitch - METER_GAP, 2);
		lv_obj_set_pos(bars[i], left + i * pitch, baseline - 2);
		lv_obj_set_clickable(bars[i], false);
	}

	// The volume: VOL, a line solid up to the level, the level.
	int vol_y = page_h - VOLUME_FROM_BOTTOM;
	lv_obj_t *vol = text(root, &font_ui_16, false);
	lv_label_set_text(vol, "VOL");
	lv_obj_set_pos(vol, PAD, vol_y);
	vol_label = text(root, &font_ui_16, false);
	lv_obj_align(vol_label, LV_ALIGN_TOP_RIGHT, -PAD, vol_y);
	vol_x0 = PAD + 56;
	vol_w = page_w - 2 * PAD - 56 - 72;
	int vol_line_y = vol_y + 12;
	vol_solid_pts[0] = (lv_point_precise_t){vol_x0, vol_line_y};
	vol_solid_pts[1] = (lv_point_precise_t){vol_x0, vol_line_y};
	vol_dots_pts[0] = (lv_point_precise_t){vol_x0, vol_line_y};
	vol_dots_pts[1] = (lv_point_precise_t){vol_x0 + vol_w, vol_line_y};
	vol_solid = line(root, vol_solid_pts, 2, false);
	vol_dots = line(root, vol_dots_pts, 2, true);

	// The progress: the times either side, the bar between, solid for what has
	// played and dotted for the rest. The whole row seeks.
	int prog_y = page_h - PROGRESS_FROM_BOTTOM;
	time_now = text(root, &font_ui_28, false);
	lv_obj_set_pos(time_now, PAD, prog_y);
	time_total = text(root, &font_ui_28, false);
	lv_obj_align(time_total, LV_ALIGN_TOP_RIGHT, -PAD, prog_y);
	progress_w = page_w - 2 * PAD - 2 * TIME_W;
	progress_box = lv_obj_create(root);
	lv_obj_remove_style_all(progress_box);
	lv_obj_set_size(progress_box, progress_w, 36);
	lv_obj_set_pos(progress_box, PAD + TIME_W, prog_y);
	lv_obj_set_clickable(progress_box, true);
	lv_obj_add_event_cb(progress_box, seek_cb, LV_EVENT_CLICKED, NULL);
	progress_fill = lv_obj_create(progress_box);
	lv_obj_remove_style_all(progress_fill);
	lv_obj_set_style_bg_opa(progress_fill, LV_OPA_COVER, 0);
	lv_obj_set_style_bg_color(progress_fill, theme()->text_primary, 0);
	lv_obj_set_size(progress_fill, 0, BAR_H);
	lv_obj_set_pos(progress_fill, 0, (36 - BAR_H) / 2);
	lv_obj_set_clickable(progress_fill, false);
	progress_dots_pts[0] = (lv_point_precise_t){0, 18};
	progress_dots_pts[1] = (lv_point_precise_t){progress_w, 18};
	progress_dots = line(progress_box, progress_dots_pts, 2, true);
	lv_obj_set_clickable(progress_dots, false);

	// The keys.
	int key_gap = 14;
	int key_w = (page_w - 2 * PAD - 2 * key_gap) / 3;
	key(root, &mono_wps_rew, prev_cb, PAD, key_w);
	play_key_icon = key(root, &mono_wps_play, play_cb, PAD + key_w + key_gap, key_w);
	key(root, &mono_wps_ff, next_cb, PAD + 2 * (key_w + key_gap), key_w);

	theme_register_refresh(refresh_theme);
	refresh_theme();
}

// --- keeping up -----------------------------------------------------------

static void set_text(lv_obj_t *label, const char *s) {
	if (strcmp(lv_label_get_text(label), s) != 0) {
		lv_label_set_text(label, s);
	}
}

// "16/44.1 FLAC" boxes as FLAC and 16/44.1; "320 kbps MP3" as MP3 and 320K.
static void set_badges(const char *format) {
	char first[32] = "", second[32] = "";
	const char *space = strrchr(format, ' ');
	if (!space) {
		snprintf(first, sizeof(first), "%s", format);
	} else {
		snprintf(first, sizeof(first), "%s", space + 1);
		int kbps;
		if (strstr(format, " kbps") && sscanf(format, "%d", &kbps) == 1) {
			snprintf(second, sizeof(second), "%dK", kbps);
		} else {
			snprintf(second, sizeof(second), "%.*s", (int)(space - format), format);
		}
	}
	const char *texts[2] = {first, second};
	for (int i = 0; i < 2; i++) {
		set_text(badge[i], texts[i]);
		lv_obj_set_hidden(badge[i], texts[i][0] == '\0');
	}
}

static void format_time(char *out, size_t size, double secs) {
	int s = secs > 0 ? (int)secs : 0;
	if (s >= 3600) {
		snprintf(out, size, "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
	} else {
		snprintf(out, size, "%d:%02d", s / 60, s % 60);
	}
}

// The bars' heights, from the shape as far as it is known.
static void meter_shape(void) {
	for (int i = 0; i < WAVEFORM_BARS; i++) {
		int h = i < levels_known ? 2 + (meter_h - 2) * levels[i] / 255 : 2;
		lv_obj_set_height(bars[i], h);
		lv_obj_set_y(bars[i], page_h - METER_FROM_BOTTOM - h);
	}
	bars_lit = -1;
}

// Solid up to the playhead, grey after it.
static void meter_light(int lit) {
	if (lit == bars_lit) {
		return;
	}
	bars_lit = lit;
	for (int i = 0; i < WAVEFORM_BARS; i++) {
		lv_obj_set_style_bg_color(bars[i], i < lit ? theme()->text_primary : lv_color_make(80, 80, 80), 0);
	}
}

void monowps_update(const device_state_t *state, const char *format) {
	if (!root || !theme_is_mono()) {
		return;
	}

	// The status line.
	bool playing = state->status == AUDIO_STATUS_PLAYING;
	const lv_image_dsc_t *mode = playing								   ? &mono_wps_play
								 : state->status == AUDIO_STATUS_PAUSED ? &mono_wps_pause
																		: &mono_wps_stop;
	if (lv_image_get_src(mode_icon) != mode) {
		lv_image_set_src(mode_icon, mode);
	}
	const lv_image_dsc_t *key_icon = playing ? &mono_wps_pause : &mono_wps_play;
	if (lv_image_get_src(play_key_icon) != key_icon) {
		lv_image_set_src(play_key_icon, key_icon);
	}
	char buf[300]; // an album name (255) and its year
	int position, count;
	if (player_queue_position(&position, &count)) {
		snprintf(buf, sizeof(buf), "%d / %d", position, count);
	} else {
		buf[0] = '\0';
	}
	set_text(queue_label, buf);
	int percent = 0;
	sscanf(state->battery_percent, "%d", &percent);
	const lv_image_dsc_t *battery = mono_battery[LV_CLAMP(0, (percent - 1) / 10, 9)];
	if (lv_image_get_src(battery_icon) != battery) {
		lv_image_set_src(battery_icon, battery);
	}

	// What is playing.
	const song_metadata_t *m = &state->metadata;
	const char *file = state->current_file;
	const char *slash = strrchr(file, '/');
	scrolltext_set(title_label, m->title[0] ? m->title : (slash ? slash + 1 : file));
	scrolltext_set(artist_label, state->live ? m->artist : metadata_shown_artist(m));
	if (m->album[0] && m->year > 0) {
		snprintf(buf, sizeof(buf), "%s (%d)", m->album, m->year);
	} else {
		snprintf(buf, sizeof(buf), "%s", m->album);
	}
	scrolltext_set(album_label, state->live ? "" : buf);
	set_badges(format ? format : "");
	// The artist line stops short of the boxes.
	lv_obj_update_layout(badge[0]);
	lv_obj_t *badges = lv_obj_get_parent(badge[0]);
	int artist_w = page_w - 2 * PAD - lv_obj_get_width(badges) - 12;
	if (lv_obj_get_width(artist_label) != artist_w) {
		lv_obj_set_width(artist_label, artist_w);
	}

	// The meter: a new file starts from nothing; the shape fills in as the
	// worker reads it.
	if (strcmp(file, shown_file) != 0) {
		snprintf(shown_file, sizeof(shown_file), "%s", file);
		levels_known = -1;
	}
	uint8_t now[WAVEFORM_BARS];
	int known = !state->live && file[0] ? waveform_get(file, now) : 0;
	if (known != levels_known || memcmp(now, levels, (size_t)LV_MAX(known, 0)) != 0) {
		memcpy(levels, now, sizeof(levels));
		levels_known = known;
		meter_shape();
	}
	double total = state->progress_total_secs;
	double pos = state->progress_current_secs;
	meter_light(total > 0 ? (int)(pos / total * WAVEFORM_BARS + 0.5) : 0);

	// The volume.
	long v = LV_CLAMP(0, state->volume, 100);
	snprintf(buf, sizeof(buf), "%ld%%", v);
	set_text(vol_label, buf);
	int vol_end = vol_x0 + (int)(vol_w * v / 100);
	if ((int)vol_solid_pts[1].x != vol_end) {
		vol_solid_pts[1].x = vol_end;
		vol_dots_pts[0].x = vol_end;
		lv_line_set_points(vol_solid, vol_solid_pts, 2);
		lv_line_set_points(vol_dots, vol_dots_pts, 2);
	}

	// The progress.
	shown_total = total;
	format_time(buf, sizeof(buf), pos);
	set_text(time_now, buf);
	format_time(buf, sizeof(buf), total);
	set_text(time_total, total > 0 ? buf : "");
	int fill = total > 0 ? (int)(progress_w * LV_CLAMP(0.0, pos / total, 1.0)) : 0;
	if (lv_obj_get_width(progress_fill) != fill) {
		lv_obj_set_width(progress_fill, fill);
		progress_dots_pts[0].x = fill;
		lv_line_set_points(progress_dots, progress_dots_pts, 2);
	}
}
