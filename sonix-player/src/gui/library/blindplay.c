#include "blindplay.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "src/gui/fonts/fonts.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/settings/musicsettings.h"
#include "src/gui/shell/gui.h"
#include "src/system/audio/audio.h"
#include "src/system/audio/blindaudio.h"
#include "src/system/device/power.h"
#include "src/system/library/library.h"
#include "src/system/library/playlists.h"
#include "src/system/playback/device_state.h"
#include "src/system/playback/playlist.h"

#include "lvgl/lvgl.h"

// The Morse key. Under DASH_MS a dot, from it a dash; LETTER_GAP_MS of quiet
// after a release ends the letter. Slow enough for someone who is still
// learning, which is everyone at first.
#define DASH_MS 250
#define LETTER_GAP_MS 700
#define KEY_LEAVE_MS 2000 // power held this long: out

#define PLAY_HOLD_MS 600 // play held this long: the other action
#define IDLE_MS 20000	 // nothing pressed for this long: out
#define PREVIEW_DELAY_MS 350 // after the cue, so the two do not talk over each other

#define MAX_QUERY 24
#define MAX_ELEMENTS 7
#define MAX_MATCHES 64

static volatile bool active;

bool blindplay_active(void) { return __atomic_load_n(&active, __ATOMIC_ACQUIRE); }

// ---------------------------------------------------------------------------
// Morse
// ---------------------------------------------------------------------------

static const struct {
	const char *code;
	char ch;
} MORSE[] = {
	{".-", 'a'},	{"-...", 'b'},	{"-.-.", 'c'},	{"-..", 'd'},	{".", 'e'},		{"..-.", 'f'},	{"--.", 'g'},
	{"....", 'h'},	{"..", 'i'},	{".---", 'j'},	{"-.-", 'k'},	{".-..", 'l'},	{"--", 'm'},	{"-.", 'n'},
	{"---", 'o'},	{".--.", 'p'},	{"--.-", 'q'},	{".-.", 'r'},	{"...", 's'},	{"-", 't'},		{"..-", 'u'},
	{"...-", 'v'},	{".--", 'w'},	{"-..-", 'x'},	{"-.--", 'y'},	{"--..", 'z'},	{"-----", '0'}, {".----", '1'},
	{"..---", '2'}, {"...--", '3'}, {"....-", '4'}, {".....", '5'}, {"-....", '6'}, {"--...", '7'}, {"---..", '8'},
	{"----.", '9'},
};

static char morse_letter(const char *code) {
	for (size_t i = 0; i < sizeof(MORSE) / sizeof(MORSE[0]); i++) {
		if (strcmp(MORSE[i].code, code) == 0) {
			return MORSE[i].ch;
		}
	}
	return 0;
}

// ---------------------------------------------------------------------------
// What can be found: every song and every playlist, by a folded name -- lower
// case ASCII letters and digits, words parted by single spaces, the accents
// of the Latin letters taken off and the apostrophes dropped ("Don't" is
// "dont"). Built as the mode comes in, dropped as it goes.
// ---------------------------------------------------------------------------

typedef struct {
	char *key;	 // the folded name
	char *title; // as it is shown
	char *path;	 // a song's file; NULL for a playlist
} entry_t;

static entry_t *entries;
static int entry_count, entry_cap;

// U+00C0..U+00FF.
static const char *const LATIN1[64] = {
	"a", "a", "a", "a", "a", "a", "ae", "c", "e", "e", "e", "e", "i", "i", "i", "i", "d", "n", "o", "o", "o", "o",
	"o", " ", "o", "u", "u", "u", "u", "y", "th", "ss", "a", "a", "a", "a", "a", "a", "ae", "c", "e", "e", "e", "e",
	"i", "i", "i", "i", "d", "n", "o", "o", "o", "o", "o", " ", "o", "u", "u", "u", "u", "y", "th", "y",
};

static void fold(const char *in, char *out, size_t size) {
	size_t n = 0;
	bool space = true; // no space at the start
	const unsigned char *s = (const unsigned char *)in;
	while (*s && n + 3 < size) {
		const char *put = NULL;
		char one[2] = {0, 0};
		if (*s < 0x80) {
			unsigned char c = *s++;
			if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
				one[0] = (char)c;
			} else if (c >= 'A' && c <= 'Z') {
				one[0] = (char)(c - 'A' + 'a');
			} else if (c == '\'') {
				continue; // inside a word
			} else {
				one[0] = ' ';
			}
			put = one;
		} else if (*s == 0xC3 && s[1] >= 0x80 && s[1] <= 0xBF) {
			put = LATIN1[s[1] - 0x80];
			s += 2;
		} else if (*s == 0xE2 && s[1] == 0x80 && (s[2] == 0x98 || s[2] == 0x99)) {
			s += 3; // a typographic apostrophe, as the plain one
			continue;
		} else {
			// Anything else: a letter Morse has no way to type. Left out
			// without parting the word it sits in.
			s++;
			while ((*s & 0xC0) == 0x80) {
				s++;
			}
			continue;
		}
		for (; *put && n + 3 < size; put++) {
			if (*put == ' ') {
				if (!space) {
					out[n++] = ' ';
					space = true;
				}
			} else {
				out[n++] = *put;
				space = false;
			}
		}
	}
	if (n > 0 && out[n - 1] == ' ') {
		n--;
	}
	out[n] = '\0';
}

static void add_entry(const char *title, const char *path) {
	char key[256];
	fold(title, key, sizeof(key));
	if (!key[0]) {
		return;
	}
	if (entry_count == entry_cap) {
		int cap = entry_cap ? entry_cap * 2 : 1024;
		entry_t *grown = realloc(entries, sizeof(*entries) * (size_t)cap);
		if (!grown) {
			return;
		}
		entries = grown;
		entry_cap = cap;
	}
	entry_t *e = &entries[entry_count];
	e->key = strdup(key);
	e->title = strdup(title);
	e->path = path ? strdup(path) : NULL;
	if (!e->key || !e->title || (path && !e->path)) {
		free(e->key);
		free(e->title);
		free(e->path);
		return;
	}
	entry_count++;
}

static bool track_cb(const char *name, const char *path, const char *artist, void *user) {
	(void)artist;
	(void)user;
	if (path) {
		add_entry(name, path);
	}
	return true;
}

static bool playlist_cb(const char *name, void *user) {
	(void)user;
	add_entry(name, NULL);
	return true;
}

static void entries_build(void) {
	playlists_for_each(playlist_cb, NULL);
	library_for_each(LIBRARY_LIST_TRACKS, LIBRARY_FILTER_NONE, NULL, track_cb, NULL);
	printf("blindplay: %d songs and playlists to look through\n", entry_count);
}

static void entries_free(void) {
	for (int i = 0; i < entry_count; i++) {
		free(entries[i].key);
		free(entries[i].title);
		free(entries[i].path);
	}
	free(entries);
	entries = NULL;
	entry_count = entry_cap = 0;
}

// ---------------------------------------------------------------------------
// Matching
// ---------------------------------------------------------------------------

// Whether `s`, its spaces skipped, starts with `q`.
static bool starts_with(const char *s, const char *q) {
	for (; *q; q++) {
		while (*s == ' ') {
			s++;
		}
		if (*s++ != *q) {
			return false;
		}
	}
	return true;
}

// How well `key` answers `q`: 3 for the name itself, 2 for its initials, 1
// for a later word, 0 for not at all.
static int match_level(const char *key, const char *q) {
	if (starts_with(key, q)) {
		return 3;
	}
	size_t qlen = strlen(q);
	if (qlen >= 2) {
		char initials[MAX_QUERY + 1];
		size_t n = 0;
		for (const char *p = key; *p && n < qlen; p++) {
			if (p == key || p[-1] == ' ') {
				initials[n++] = *p;
			}
		}
		initials[n] = '\0';
		if (n == qlen && strcmp(initials, q) == 0) {
			return 2;
		}
	}
	for (const char *p = strchr(key, ' '); p; p = strchr(p + 1, ' ')) {
		if (starts_with(p + 1, q)) {
			return 1;
		}
	}
	return 0;
}

typedef struct {
	int entry;
	int level;
} match_t;

static match_t matches[MAX_MATCHES];
static int match_count; // how many matched, which may be more than were kept
static int match_kept;

// Better first: by how it matched, playlists before songs, the shorter name,
// then the library's own order.
static int match_cmp(const void *a, const void *b) {
	const match_t *x = a, *y = b;
	if (x->level != y->level) {
		return y->level - x->level;
	}
	bool xl = !entries[x->entry].path, yl = !entries[y->entry].path;
	if (xl != yl) {
		return xl ? -1 : 1;
	}
	size_t xn = strlen(entries[x->entry].key), yn = strlen(entries[y->entry].key);
	if (xn != yn) {
		return xn < yn ? -1 : 1;
	}
	return x->entry - y->entry;
}

static void find_matches(const char *q) {
	match_count = 0;
	match_kept = 0;
	for (int i = 0; i < entry_count; i++) {
		int level = match_level(entries[i].key, q);
		if (!level) {
			continue;
		}
		match_count++;
		match_t m = {i, level};
		if (match_kept < MAX_MATCHES) {
			matches[match_kept++] = m;
			continue;
		}
		// Full: the new one in place of the worst kept, if it is better.
		int worst = 0;
		for (int k = 1; k < match_kept; k++) {
			if (match_cmp(&matches[k], &matches[worst]) > 0) {
				worst = k;
			}
		}
		if (match_cmp(&m, &matches[worst]) < 0) {
			matches[worst] = m;
		}
	}
	qsort(matches, (size_t)match_kept, sizeof(matches[0]), match_cmp);
}

// ---------------------------------------------------------------------------
// The state, on the GUI thread
// ---------------------------------------------------------------------------

static char elements[MAX_ELEMENTS + 1];
static char query[MAX_QUERY + 1];
static int current = -1; // the match previewed and acted on, -1 for none
static bool was_playing;

static uint32_t morse_down_at;
static bool morse_down;
static bool morse_left; // the hold ran out to KEY_LEAVE_MS and left
static bool play_down;
static bool play_done; // the hold already acted

static lv_timer_t *letter_timer, *idle_timer, *preview_timer, *hold_timer;

static lv_obj_t *overlay, *overlay_morse, *overlay_query, *overlay_match;

static uint32_t ms_now(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint32_t)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}

static void timer_stop(lv_timer_t **t) {
	if (*t) {
		lv_timer_delete(*t);
		*t = NULL;
	}
}

static void timer_once(lv_timer_t **t, lv_timer_cb_t cb, uint32_t ms) {
	timer_stop(t);
	*t = lv_timer_create(cb, ms, NULL);
	lv_timer_set_repeat_count(*t, 1);
	lv_timer_set_auto_delete(*t, false);
}

// --- What the screen shows, for whoever does look ---------------------------

static void overlay_refresh(void) {
	if (!overlay) {
		return;
	}
	char morse[MAX_ELEMENTS * 4 + 1] = "";
	for (const char *e = elements; *e; e++) {
		strcat(morse, *e == '.' ? "\xc2\xb7 " : "\xe2\x80\x94 "); // middle dot, em dash
	}
	lv_label_set_text(overlay_morse, morse[0] ? morse : " ");

	char upper[MAX_QUERY + 2];
	size_t n = 0;
	for (; query[n]; n++) {
		upper[n] = (char)(query[n] >= 'a' && query[n] <= 'z' ? query[n] - 'a' + 'A' : query[n]);
	}
	upper[n++] = '_';
	upper[n] = '\0';
	lv_label_set_text(overlay_query, upper);

	if (current >= 0 && current < match_kept) {
		const entry_t *e = &entries[matches[current].entry];
		lv_label_set_text_fmt(overlay_match, "%s%s%s\n%d / %d", e->path ? "" : "[ ", e->title, e->path ? "" : " ]",
							  current + 1, match_count);
	} else {
		lv_label_set_text(overlay_match, query[0] ? "-" : " ");
	}
}

static void overlay_show(void) {
	overlay = lv_obj_create(lv_layer_sys());
	lv_obj_remove_style_all(overlay);
	lv_obj_set_size(overlay, LV_PCT(100), LV_SIZE_CONTENT);
	lv_obj_align(overlay, LV_ALIGN_BOTTOM_MID, 0, 0);
	lv_obj_set_style_bg_color(overlay, lv_color_black(), 0);
	lv_obj_set_style_bg_opa(overlay, LV_OPA_COVER, 0);
	lv_obj_set_style_border_color(overlay, lv_color_white(), 0);
	lv_obj_set_style_border_width(overlay, 2, 0);
	lv_obj_set_style_border_side(overlay, LV_BORDER_SIDE_TOP, 0);
	lv_obj_set_style_pad_all(overlay, 16, 0);
	lv_obj_set_style_pad_row(overlay, 8, 0);
	lv_obj_set_flex_flow(overlay, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_clickable(overlay, false);

	overlay_morse = lv_label_create(overlay);
	overlay_query = lv_label_create(overlay);
	overlay_match = lv_label_create(overlay);
	lv_obj_set_width(overlay_match, LV_PCT(100));
	lv_label_set_long_mode(overlay_match, LV_LABEL_LONG_DOT);
	lv_obj_set_style_text_font(overlay_morse, &font_ui_28, 0);
	lv_obj_set_style_text_font(overlay_query, &font_ui_32, 0);
	lv_obj_set_style_text_font(overlay_match, &font_ui_22, 0);
	lv_obj_set_style_text_color(overlay_morse, lv_color_white(), 0);
	lv_obj_set_style_text_color(overlay_query, lv_color_white(), 0);
	lv_obj_set_style_text_color(overlay_match, lv_color_make(170, 170, 170), 0);
	overlay_refresh();
}

static void overlay_hide(void) {
	if (overlay) {
		lv_obj_delete(overlay);
		overlay = overlay_morse = overlay_query = overlay_match = NULL;
	}
}

// --- In and out -------------------------------------------------------------

static void leave(blindaudio_cue_t cue);

static void idle_cb(lv_timer_t *t) {
	(void)t;
	printf("blindplay: nothing pressed for a while, leaving\n");
	leave(BLINDAUDIO_CUE_LEAVE);
}

static void touch(void) { timer_once(&idle_timer, idle_cb, IDLE_MS); }

// The screen going dark while the mode is on -- its own timeout, with the mode
// begun in the hand -- ends the mode. Begun with the screen already dark, in a
// pocket, there is no going dark to see, and the mode carries on.
#define SCREEN_POLL_MS 200
static lv_timer_t *screen_timer;
static bool screen_was_on;

static void screen_cb(lv_timer_t *t) {
	(void)t;
	bool on = power_screen_is_on();
	if (screen_was_on && !on) {
		printf("blindplay: the screen went to sleep, leaving\n");
		leave(BLINDAUDIO_CUE_LEAVE);
		return;
	}
	screen_was_on = on;
}

static void enter(void) {
	if (blindplay_active()) {
		return;
	}
	was_playing = audio_get_status() == AUDIO_STATUS_PLAYING;
	if (was_playing) {
		device_state_toggle_play_pause();
	}
	if (!blindaudio_start()) {
		if (was_playing) {
			device_state_toggle_play_pause();
		}
		return;
	}
	entries_build();
	elements[0] = query[0] = '\0';
	current = -1;
	match_count = match_kept = 0;
	morse_down = play_down = false;
	__atomic_store_n(&active, true, __ATOMIC_RELEASE);
	blindaudio_cue(BLINDAUDIO_CUE_ENTER);
	overlay_show();
	touch();
	screen_was_on = power_screen_is_on();
	screen_timer = lv_timer_create(screen_cb, SCREEN_POLL_MS, NULL);
	printf("blindplay: on\n");
}

// Out, with `cue` said on the way. The music is put back as it was unless
// `resume` is false -- an action has already seen to it.
static void leave_with(blindaudio_cue_t cue, bool resume) {
	if (!blindplay_active()) {
		return;
	}
	__atomic_store_n(&active, false, __ATOMIC_RELEASE);
	timer_stop(&letter_timer);
	timer_stop(&idle_timer);
	timer_stop(&preview_timer);
	timer_stop(&hold_timer);
	timer_stop(&screen_timer);
	blindaudio_preview(NULL);
	blindaudio_sidetone(false);
	blindaudio_cue(cue);
	blindaudio_stop();
	overlay_hide();
	entries_free();
	match_count = match_kept = 0;
	current = -1;
	if (resume && was_playing && audio_get_status() == AUDIO_STATUS_PAUSED) {
		device_state_toggle_play_pause();
	}
	printf("blindplay: off\n");
}

static void leave(blindaudio_cue_t cue) { leave_with(cue, true); }

// --- The match --------------------------------------------------------------

// A song's own file; for a playlist one of its songs, at random.
static void preview_current(void) {
	if (current < 0 || current >= match_kept) {
		blindaudio_preview(NULL);
		return;
	}
	const entry_t *e = &entries[matches[current].entry];
	if (e->path) {
		blindaudio_preview(e->path);
		return;
	}
	char **paths = NULL;
	int count = playlists_load(e->title, &paths, NULL, NULL);
	if (count > 0) {
		blindaudio_preview(paths[lv_rand(0, (uint32_t)count - 1)]);
	} else {
		blindaudio_preview(NULL);
	}
	playlists_free_list(paths, count);
}

static void preview_cb(lv_timer_t *t) {
	(void)t;
	timer_stop(&preview_timer);
	preview_current();
}

// After `wait` ms of whatever is being said first, and the usual pause.
static void preview_after(int wait) {
	blindaudio_preview(NULL);
	timer_once(&preview_timer, preview_cb, (uint32_t)(wait + PREVIEW_DELAY_MS));
}

static void preview_soon(void) { preview_after(0); }

static void letter_cb(lv_timer_t *t) {
	(void)t;
	timer_stop(&letter_timer);
	char ch = morse_letter(elements);
	elements[0] = '\0';
	size_t len = strlen(query);
	if (!ch || len >= MAX_QUERY) {
		blindaudio_cue(BLINDAUDIO_CUE_NONE);
		overlay_refresh();
		return;
	}
	// The letter, said: what was keyed is heard back before what it found.
	int said = blindaudio_say(ch);
	query[len] = ch;
	query[len + 1] = '\0';
	find_matches(query);
	if (match_count == 0) {
		// Nothing goes on with that letter: it is taken back, and what was
		// found before it stands.
		printf("blindplay: '%s' finds nothing\n", query);
		query[len] = '\0';
		find_matches(query);
		blindaudio_cue(BLINDAUDIO_CUE_NONE);
		overlay_refresh();
		return;
	}
	current = 0;
	printf("blindplay: '%s' finds %d, the first '%s'\n", query, match_count, entries[matches[0].entry].title);
	if (match_count == 1) {
		blindaudio_cue(BLINDAUDIO_CUE_UNIQUE);
		said += 230;
	}
	preview_after(said);
	overlay_refresh();
}

static void step(int by) {
	if (match_kept == 0) {
		blindaudio_cue(BLINDAUDIO_CUE_EDGE);
		return;
	}
	int to = current + by;
	if (to < 0 || to >= match_kept) {
		blindaudio_cue(BLINDAUDIO_CUE_EDGE);
		return;
	}
	current = to;
	blindaudio_cue(entries[matches[current].entry].path ? BLINDAUDIO_CUE_SONG : BLINDAUDIO_CUE_LIST);
	preview_soon();
	overlay_refresh();
}

static void back(void) {
	timer_stop(&letter_timer);
	if (elements[0]) {
		elements[0] = '\0'; // a letter half keyed: dropped
		blindaudio_cue(BLINDAUDIO_CUE_DELETE);
		overlay_refresh();
		return;
	}
	size_t len = strlen(query);
	if (len == 0) {
		leave(BLINDAUDIO_CUE_LEAVE);
		return;
	}
	query[len - 1] = '\0';
	blindaudio_cue(BLINDAUDIO_CUE_DELETE);
	if (query[0]) {
		find_matches(query);
		current = 0;
		preview_soon();
	} else {
		match_count = match_kept = 0;
		current = -1;
		blindaudio_preview(NULL);
	}
	overlay_refresh();
}

// --- Doing it ---------------------------------------------------------------

static void shuffle(char **paths, int count) {
	for (int i = count - 1; i > 0; i--) {
		int j = (int)lv_rand(0, (uint32_t)i);
		char *t = paths[i];
		paths[i] = paths[j];
		paths[j] = t;
	}
}

static void play_song_now(const char *path) {
	if (playlist_count() > 0 && playlist_insert_next(path) && device_state_next(NULL, 0)) {
		device_state_queue_changed();
	} else {
		const char *one[] = {path};
		device_state_play_list(one, 1, 0);
	}
	player_refresh_now_playing();
}

static void act(bool held) {
	const entry_t *e = &entries[matches[current].entry];
	bool plays = e->path ? held || playlist_count() == 0 : !held;
	printf("blindplay: %s '%s'\n", plays ? "playing" : "queueing", e->title);

	// The cue first, and the output given back once it has been said: the
	// music needs it.
	bool song = e->path != NULL;
	char *title = strdup(e->title);
	char *path = song ? strdup(e->path) : NULL;
	leave_with(plays ? BLINDAUDIO_CUE_PLAY : BLINDAUDIO_CUE_QUEUED, false); // and e is gone
	if (!title || (song && !path)) {
		free(title);
		free(path);
		return;
	}

	if (path) {
		if (plays) {
			play_song_now(path);
		} else if (playlist_enqueue(path)) {
			device_state_queue_changed();
		}
	} else {
		char **paths = NULL;
		int count = playlists_load(title, &paths, NULL, NULL);
		if (count > 0 && plays) {
			playlist_set_mode(musicsettings_endless_shuffle() ? PLAYBACK_MODE_SHUFFLE_REPEAT : PLAYBACK_MODE_SHUFFLE);
			device_state_play_list((const char *const *)paths, count, (int)lv_rand(0, (uint32_t)count - 1));
			player_refresh_now_playing();
		} else if (count > 0) {
			shuffle(paths, count);
			bool start = playlist_count() == 0;
			for (int i = 0; i < count; i++) {
				playlist_enqueue(paths[i]);
			}
			device_state_queue_changed();
			if (start) {
				device_state_play_queue_index(0);
				player_refresh_now_playing();
			}
		}
		playlists_free_list(paths, count);
	}

	// Queued behind music that was playing: the music goes on.
	if (!plays && was_playing && audio_get_status() == AUDIO_STATUS_PAUSED) {
		device_state_toggle_play_pause();
	}
	free(title);
	free(path);
}

static void hold_cb(lv_timer_t *t) {
	(void)t;
	timer_stop(&hold_timer);
	if (morse_down) {
		// The key held far past a dash: out.
		morse_left = true;
		blindaudio_sidetone(false);
		leave(BLINDAUDIO_CUE_LEAVE);
	} else if (play_down && current >= 0) {
		play_done = true;
		act(true);
	}
}

// --- The buttons --------------------------------------------------------------

static void press(blindplay_button_t b, uint32_t at) {
	touch();
	switch (b) {
	case BLINDPLAY_BTN_MORSE:
		morse_down = true;
		morse_left = false;
		morse_down_at = at;
		timer_stop(&letter_timer);
		blindaudio_preview(NULL); // the key is listened to, not the song
		timer_stop(&preview_timer);
		blindaudio_sidetone(true);
		timer_once(&hold_timer, hold_cb, KEY_LEAVE_MS);
		break;
	case BLINDPLAY_BTN_PLAY:
		if (morse_down) {
			// Power and play again, the way in: the way out.
			blindaudio_sidetone(false);
			morse_left = true;
			leave(BLINDAUDIO_CUE_LEAVE);
			break;
		}
		play_down = true;
		play_done = false;
		if (current >= 0) {
			timer_once(&hold_timer, hold_cb, PLAY_HOLD_MS);
		}
		break;
	case BLINDPLAY_BTN_DOWN:
		step(+1);
		break;
	case BLINDPLAY_BTN_UP:
		step(-1);
		break;
	case BLINDPLAY_BTN_BACK:
		back();
		break;
	default:
		break;
	}
}

static void release(blindplay_button_t b, uint32_t at) {
	switch (b) {
	case BLINDPLAY_BTN_MORSE: {
		if (!morse_down) {
			break;
		}
		morse_down = false;
		timer_stop(&hold_timer);
		blindaudio_sidetone(false);
		if (morse_left) {
			break;
		}
		size_t n = strlen(elements);
		if (n < MAX_ELEMENTS) {
			elements[n] = at - morse_down_at < DASH_MS ? '.' : '-';
			elements[n + 1] = '\0';
		}
		timer_once(&letter_timer, letter_cb, LETTER_GAP_MS);
		overlay_refresh();
		break;
	}
	case BLINDPLAY_BTN_PLAY:
		if (!play_down) {
			break;
		}
		play_down = false;
		timer_stop(&hold_timer);
		if (play_done) {
			break;
		}
		if (current >= 0) {
			act(false);
		} else {
			leave(BLINDAUDIO_CUE_LEAVE); // nothing chosen: never mind
		}
		break;
	default:
		break;
	}
}

// ---------------------------------------------------------------------------
// From the button threads
// ---------------------------------------------------------------------------

typedef struct {
	blindplay_button_t button;
	bool down;
	uint32_t at; // when it happened, not when the GUI thread got to it
} button_event_t;

static void button_cb(void *user) {
	button_event_t *ev = user;
	if (blindplay_active()) {
		if (ev->down) {
			press(ev->button, ev->at);
		} else {
			release(ev->button, ev->at);
		}
	}
	free(ev);
}

void blindplay_button(blindplay_button_t button, bool down) {
	button_event_t *ev = malloc(sizeof(*ev));
	if (!ev) {
		return;
	}
	*ev = (button_event_t){button, down, ms_now()};
	if (!gui_post(button_cb, ev)) {
		free(ev);
	}
}

static void toggle_cb(void *user) {
	(void)user;
	if (blindplay_active()) {
		leave(BLINDAUDIO_CUE_LEAVE);
	} else {
		enter();
	}
}

void blindplay_toggle(void) { gui_post(toggle_cb, NULL); }

// Posted after the first tap's own toggle, so the screen is put back as it
// was before the taps once that has happened.
static void taps_cb(void *user) {
	if ((bool)(intptr_t)user) {
		power_screen_on();
	} else {
		power_screen_off();
	}
	enter();
}

void blindplay_enter_from_taps(bool screen_was_on) { gui_post(taps_cb, (void *)(intptr_t)screen_was_on); }
