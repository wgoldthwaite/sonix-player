#include "pixfont.h"

#include <stdlib.h>
#include <string.h>

typedef struct {
	const pixfont_data_t *data;
	int scale;
	pixfont_style_t style;
} pixfont_t;

static const pixfont_glyph_t *find(const pixfont_data_t *data, uint32_t code) {
	uint32_t lo = 0, hi = data->count;
	while (lo < hi) {
		uint32_t mid = (lo + hi) / 2;
		uint32_t c = data->glyphs[mid].code;
		if (c == code) {
			return &data->glyphs[mid];
		}
		if (c < code) {
			lo = mid + 1;
		} else {
			hi = mid;
		}
	}
	return NULL;
}

static bool src_pixel(const pixfont_data_t *data, const pixfont_glyph_t *g, int x, int y) {
	if (x < 0 || x >= g->width) {
		return false;
	}
	const uint8_t *row = data->bits + g->offset + (uint32_t)y * (uint32_t)((g->width + 7) / 8);
	return (row[x / 8] >> (7 - x % 8)) & 1;
}

static bool get_glyph_dsc(const lv_font_t *font, lv_font_glyph_dsc_t *dsc, uint32_t letter, uint32_t letter_next) {
	(void)letter_next;
	const pixfont_t *pf = font->dsc;
	const pixfont_glyph_t *g = find(pf->data, letter);
	if (!g) {
		return false;
	}
	int extra = pf->style == PIXFONT_BOLD ? 1 : 0;
	dsc->adv_w = (uint16_t)((g->width + extra) * pf->scale);
	dsc->box_w = (uint16_t)(g->height ? (g->width + extra) * pf->scale : 0);
	dsc->box_h = (uint16_t)(g->height * pf->scale);
	dsc->ofs_x = 0;
	// From the baseline up to the bottom of the ink.
	dsc->ofs_y = (int16_t)((pf->data->baseline - g->top - g->height) * pf->scale);
	dsc->format = LV_FONT_GLYPH_FORMAT_A8;
	dsc->gid.index = (uint32_t)(g - pf->data->glyphs);
	dsc->stride = 0;
	dsc->is_placeholder = 0;
	dsc->resolved_font = font;
	return true;
}

// The glyph written into `draw_buf` as A8, every source pixel a block of the
// scale -- or, for the dot face, a square dot centred in that block.
static const void *get_glyph_bitmap(lv_font_glyph_dsc_t *g_dsc, lv_draw_buf_t *draw_buf) {
	const lv_font_t *font = g_dsc->resolved_font;
	const pixfont_t *pf = font->dsc;
	const pixfont_glyph_t *g = &pf->data->glyphs[g_dsc->gid.index];
	if (!draw_buf || !g_dsc->box_w || !g_dsc->box_h) {
		return NULL;
	}
	int s = pf->scale;
	// The dot: 60% of its cell, at least one pixel, centred.
	int dot = pf->style == PIXFONT_DOTS ? LV_MAX(1, (s * 6 + 5) / 10) : s;
	int inset = (s - dot) / 2;
	uint32_t stride = draw_buf->header.stride;
	uint8_t *out = draw_buf->data;
	for (int y = 0; y < g_dsc->box_h; y++) {
		memset(out + (uint32_t)y * stride, 0, g_dsc->box_w);
	}
	int cols = g_dsc->box_w / s;
	for (int sy = 0; sy < g->height; sy++) {
		for (int sx = 0; sx < cols; sx++) {
			bool on = src_pixel(pf->data, g, sx, sy) ||
					  (pf->style == PIXFONT_BOLD && src_pixel(pf->data, g, sx - 1, sy));
			if (!on) {
				continue;
			}
			for (int y = sy * s + inset; y < sy * s + inset + dot; y++) {
				memset(out + (uint32_t)y * stride + sx * s + inset, 0xFF, (size_t)dot);
			}
		}
	}
	return draw_buf;
}

lv_font_t *pixfont_create(const pixfont_data_t *data, int scale, pixfont_style_t style) {
	pixfont_t *pf = malloc(sizeof(*pf));
	lv_font_t *font = calloc(1, sizeof(*font));
	if (!pf || !font) {
		free(pf);
		free(font);
		return NULL;
	}
	pf->data = data;
	pf->scale = scale;
	pf->style = style;
	font->dsc = pf;
	font->get_glyph_dsc = get_glyph_dsc;
	font->get_glyph_bitmap = get_glyph_bitmap;
	font->line_height = (data->ascent + data->descent) * scale;
	font->base_line = data->descent * scale;
	font->underline_position = (int8_t)-scale;
	font->underline_thickness = (int8_t)scale;
	return font;
}
