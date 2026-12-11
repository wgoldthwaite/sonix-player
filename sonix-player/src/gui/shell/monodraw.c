#include "monodraw.h"

#include "lvgl/lvgl.h"
#include "lvgl/src/draw/lv_draw_private.h"

#include "src/gui/shell/theme.h"

// How far apart a colour's channels may be and still count as a grey. The
// presets' greys are exact; this is for the near-greys pages set by hand.
#define MONO_CHROMA_MAX 40

// What counts as light: text this light on a background this light is flipped.
#define MONO_LIGHT 150

// A fill this light is white. LVGL's own theme darkens a pressed button by a
// few percent, which would make the inverse bar a pale grey.
#define MONO_WHITE 200

static uint8_t lightness(lv_color_t c) { return (uint8_t)((c.red * 299 + c.green * 587 + c.blue * 114) / 1000); }

static lv_color_t mono_color(lv_color_t c) {
	uint8_t hi = LV_MAX(c.red, LV_MAX(c.green, c.blue));
	uint8_t lo = LV_MIN(c.red, LV_MIN(c.green, c.blue));
	if (hi - lo > MONO_CHROMA_MAX) {
		return lv_color_white();
	}
	uint8_t y = lightness(c);
	return lv_color_make(y, y, y);
}

// What is behind a widget: the first solid background from the part being
// drawn outwards through its parents, already in mono. Black when nothing
// solid is found -- the page itself.
static lv_color_t backdrop(lv_obj_t *obj, uint32_t part) {
	if (obj && part != LV_PART_MAIN && lv_obj_get_style_bg_opa(obj, part) >= LV_OPA_50) {
		return mono_color(lv_obj_get_style_bg_color(obj, part));
	}
	for (lv_obj_t *o = obj; o; o = lv_obj_get_parent(o)) {
		if (lv_obj_get_style_bg_opa(o, LV_PART_MAIN) >= LV_OPA_50) {
			return mono_color(lv_obj_get_style_bg_color(o, LV_PART_MAIN));
		}
	}
	return lv_color_black();
}

// A foreground colour for what it is drawn over: mono, and black where both it
// and the backdrop are light.
static lv_color_t ink(lv_color_t c, const lv_draw_dsc_base_t *base) {
	c = mono_color(c);
	if (lightness(c) >= MONO_LIGHT && lightness(backdrop(base->obj, base->part)) >= MONO_LIGHT) {
		return lv_color_black();
	}
	return c;
}

static void mono_grad(lv_grad_dsc_t *grad) {
	for (int i = 0; i < grad->stops_count; i++) {
		grad->stops[i].color = mono_color(grad->stops[i].color);
	}
}

static int32_t evaluate_cb(lv_draw_unit_t *unit, lv_draw_task_t *t) {
	(void)unit;
	if (!theme_is_mono()) {
		return 0;
	}
	void *dsc = t->draw_dsc;
	switch (t->type) {
	case LV_DRAW_TASK_TYPE_FILL: {
		lv_draw_fill_dsc_t *fill = dsc;
		fill->radius = 0;
		fill->color = mono_color(fill->color);
		if (lightness(fill->color) >= MONO_WHITE) {
			fill->color = lv_color_white();
		}
		if (fill->base.part == LV_PART_KNOB) {
			fill->color = lv_color_black();
		}
		mono_grad(&fill->grad);
		break;
	}
	case LV_DRAW_TASK_TYPE_BORDER: {
		lv_draw_border_dsc_t *border = dsc;
		border->radius = 0;
		border->color = mono_color(border->color);
		break;
	}
	case LV_DRAW_TASK_TYPE_BOX_SHADOW: {
		lv_draw_box_shadow_dsc_t *shadow = dsc;
		shadow->opa = LV_OPA_TRANSP;
		break;
	}
	case LV_DRAW_TASK_TYPE_LABEL: {
		lv_draw_label_dsc_t *label = dsc;
		label->color = ink(label->color, &label->base);
		break;
	}
	case LV_DRAW_TASK_TYPE_IMAGE: {
		lv_draw_image_dsc_t *image = dsc;
		image->clip_radius = 0;
		if (image->recolor_opa > LV_OPA_TRANSP) {
			image->recolor = ink(image->recolor, &image->base);
		}
		break;
	}
	case LV_DRAW_TASK_TYPE_LINE: {
		lv_draw_line_dsc_t *line = dsc;
		line->color = ink(line->color, &line->base);
		break;
	}
	case LV_DRAW_TASK_TYPE_ARC: {
		lv_draw_arc_dsc_t *arc = dsc;
		arc->color = ink(arc->color, &arc->base);
		break;
	}
	default:
		break;
	}
	// Never a taker: the task goes on to the unit that draws it.
	return 0;
}

static int32_t dispatch_cb(lv_draw_unit_t *unit, lv_layer_t *layer) {
	(void)unit;
	(void)layer;
	return LV_DRAW_UNIT_IDLE;
}

void monodraw_init(void) {
	static bool done;
	if (done) {
		return;
	}
	done = true;
	lv_draw_unit_t *unit = lv_draw_create_unit(sizeof(lv_draw_unit_t));
	unit->name = "MONO";
	unit->evaluate_cb = evaluate_cb;
	unit->dispatch_cb = dispatch_cb;
}
