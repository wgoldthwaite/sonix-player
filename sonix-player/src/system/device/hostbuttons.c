// The simulator's side of the case: a window of its own beside the screen,
// with the R1's buttons on it, top to bottom as they sit on its right flank --
// power, volume up, volume down, play and next. A click presses a button for
// as long as the mouse is down; a right click latches it down until the next
// right click, so two can be held at once (power + play, power + volume).
//
// The keyboard does the same (see HOST_BUTTONS in main.c); this is for not
// having to remember which key is which.

#ifdef HOST_BUILD

#include "hostbuttons.h"

#include <SDL2/SDL.h>
#include <linux/input.h>
#include <stdlib.h>

#include "src/gui/fonts/pixfont.h"
#include "src/system/device/system.h"

#define WIDTH 230
#define SCALE 2 // the pixel font, doubled
#define EDGE_X 8
#define PANEL_X (EDGE_X + 2) // the buttons stand out of the flank, to the right
#define PANEL_W 20
#define TEXT_X 46

static const struct {
	int code;
	const char *name;
	const char *key;
	int top, height; // in panel pixels, as on the case
} BUTTONS[] = {
	{KEY_POWER, "POWER", "P", 70, 60},		 {KEY_VOLUMEUP, "VOL +", "U", 190, 64},
	{KEY_VOLUMEDOWN, "VOL -", "I", 254, 64}, {KEY_PLAYPAUSE, "PLAY", "N", 360, 66},
	{KEY_NEXTSONG, "NEXT", "B", 426, 67},
};
#define COUNT ((int)(sizeof(BUTTONS) / sizeof(BUTTONS[0])))

static const char *const HELP[] = {
	"click: press", "right click: hold", "", "power + play:", "blind mode",
};

static SDL_Window *window;
static SDL_Renderer *renderer;
static Uint32 window_id, main_id;
static int height;
static bool down[COUNT];
static bool latched[COUNT];
static int mouse_button = -1; // the one the left button is holding

static const pixfont_glyph_t *glyph(uint32_t code) {
	uint32_t lo = 0, hi = pixfont_lana.count;
	while (lo < hi) {
		uint32_t mid = (lo + hi) / 2;
		if (pixfont_lana.glyphs[mid].code == code) {
			return &pixfont_lana.glyphs[mid];
		}
		if (pixfont_lana.glyphs[mid].code < code) {
			lo = mid + 1;
		} else {
			hi = mid;
		}
	}
	return NULL;
}

static void text(int x, int y, const char *s) {
	for (; *s; s++) {
		const pixfont_glyph_t *g = glyph((unsigned char)*s);
		if (!g) {
			continue;
		}
		int stride = (g->width + 7) / 8;
		for (int row = 0; row < g->height; row++) {
			const uint8_t *bits = pixfont_lana.bits + g->offset + row * stride;
			for (int col = 0; col < g->width; col++) {
				if ((bits[col / 8] >> (7 - col % 8)) & 1) {
					SDL_Rect px = {x + col * SCALE, y + (g->top + row) * SCALE, SCALE, SCALE};
					SDL_RenderFillRect(renderer, &px);
				}
			}
		}
		x += g->width * SCALE;
	}
}

static int scaled(int v) { return v * height / 720; }

static void draw(void) {
	SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
	SDL_RenderClear(renderer);

	// The flank: a white edge, the buttons standing out of it.
	SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255);
	SDL_Rect edge = {EDGE_X, 0, 2, height};
	SDL_RenderFillRect(renderer, &edge);
	text(TEXT_X, 14, "HIBY R1");

	for (int i = 0; i < COUNT; i++) {
		SDL_Rect r = {PANEL_X, scaled(BUTTONS[i].top), PANEL_W, scaled(BUTTONS[i].height) - 6};
		if (down[i]) {
			SDL_RenderFillRect(renderer, &r);
		} else {
			SDL_RenderDrawRect(renderer, &r);
		}
		int y = r.y + r.h / 2 - 12;
		text(TEXT_X, y, BUTTONS[i].name);
		SDL_SetRenderDrawColor(renderer, 150, 150, 150, 255);
		char hint[8] = {'[', BUTTONS[i].key[0], ']', latched[i] ? '*' : 0, 0};
		text(WIDTH - 46, y, hint);
		SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255);
	}

	SDL_SetRenderDrawColor(renderer, 150, 150, 150, 255);
	int y = height - (int)(sizeof(HELP) / sizeof(HELP[0])) * 26 - 10;
	for (size_t i = 0; i < sizeof(HELP) / sizeof(HELP[0]); i++, y += 26) {
		text(TEXT_X, y, HELP[i]);
	}
	SDL_RenderPresent(renderer);
}

static int button_at(int x, int y) {
	if (x > WIDTH) {
		return -1;
	}
	for (int i = 0; i < COUNT; i++) {
		if (y >= scaled(BUTTONS[i].top) && y < scaled(BUTTONS[i].top + BUTTONS[i].height)) {
			return i;
		}
	}
	return -1;
}

static void set(int i, bool on) {
	if (i < 0 || down[i] == on) {
		return;
	}
	down[i] = on;
	input_host_button(BUTTONS[i].code, on);
	draw();
}

static int watch(void *userdata, SDL_Event *ev) {
	(void)userdata;
	if (ev->type == SDL_WINDOWEVENT) {
		if (ev->window.windowID == main_id && ev->window.event == SDL_WINDOWEVENT_CLOSE) {
			exit(0); // the screen closed: the simulator with it, as with one window
		}
		if (ev->window.windowID == window_id) {
			if (ev->window.event == SDL_WINDOWEVENT_CLOSE) {
				SDL_HideWindow(window);
			} else if (ev->window.event == SDL_WINDOWEVENT_EXPOSED) {
				draw();
			}
		}
		return 1;
	}
	if (ev->type == SDL_MOUSEBUTTONDOWN && ev->button.windowID == window_id) {
		int i = button_at(ev->button.x, ev->button.y);
		if (i < 0) {
			return 1;
		}
		if (ev->button.button == SDL_BUTTON_RIGHT) {
			latched[i] = !latched[i];
			set(i, latched[i]);
			draw();
		} else if (ev->button.button == SDL_BUTTON_LEFT && !latched[i]) {
			mouse_button = i;
			set(i, true);
		}
	} else if (ev->type == SDL_MOUSEBUTTONUP && ev->button.button == SDL_BUTTON_LEFT && mouse_button >= 0) {
		set(mouse_button, false);
		mouse_button = -1;
	}
	return 1;
}

void hostbuttons_open(SDL_Window *main_window) {
	int x, y, w;
	SDL_GetWindowPosition(main_window, &x, &y);
	SDL_GetWindowSize(main_window, &w, &height);
	window = SDL_CreateWindow("R1 buttons", x + w + 8, y, WIDTH, height, 0);
	if (!window) {
		return;
	}
	renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
	if (!renderer) {
		SDL_DestroyWindow(window);
		window = NULL;
		return;
	}
	window_id = SDL_GetWindowID(window);
	main_id = SDL_GetWindowID(main_window);
	SDL_AddEventWatch(watch, NULL);
	draw();
}

#endif
