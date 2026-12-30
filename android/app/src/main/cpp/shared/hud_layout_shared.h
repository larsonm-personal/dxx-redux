#ifndef HUD_LAYOUT_SHARED_H
#define HUD_LAYOUT_SHARED_H

#include <stdint.h>

typedef struct hud_layout_rect {
	int x;
	int y;
	int w;
	int h;
} hud_layout_rect;

/* Measure in canvas coordinates and pad only after centering. */
static inline hud_layout_rect hud_layout_centered_row(int canvas_width, int y,
                                                      int width, int height,
                                                      int pad_x, int pad_y)
{
	const hud_layout_rect row = {
		(canvas_width - width) / 2 - pad_x, y - pad_y,
		width + 2 * pad_x, height + 2 * pad_y
	};
	return row;
}

static inline int hud_layout_rects_intersect(const hud_layout_rect *a, const hud_layout_rect *b)
{
	if (!a || !b || a->w <= 0 || a->h <= 0 || b->w <= 0 || b->h <= 0)
		return 0;

	return a->x < (int64_t) b->x + b->w && b->x < (int64_t) a->x + a->w &&
	       a->y < (int64_t) b->y + b->h && b->y < (int64_t) a->y + a->h;
}

/* Prepare with the HUD canvas and GAME_FONT selected. Each row returns
 * the next available y coordinate, unchanged if the row is absent. */
void hud_layout_reset(void);
int hud_layout_message_row(int y, const char *text);
int hud_layout_boss_row(int y, int queued_capacity, int queued_count);
#ifdef __ANDROID__
int hud_layout_restore_row(int y);
void hud_layout_draw_restore(void);
#endif

#endif
