#include "hud_layout_shared.h"

#include "boss_hud.h"
#include "game.h"
#include "gamefont.h"
#include "gr.h"
#include "hudmsg.h"
#ifdef __ANDROID__
#include "coop_save.h"
#include "coop/coop_restore_hud.h"
#endif

/* The boss and Guide-Bot each take a queued message slot. Guided view
 * and the co-op restore status can each add one row beyond that. */
enum { Max_rows = HUD_MAX_NUM_DISP + 2 };
static hud_layout_rect Rows[Max_rows];
static int Row_count;

#ifdef __ANDROID__
static const char *Restore_message;
static int Restore_error;
static int Restore_percent;
static int Restore_y;
#endif

void hud_layout_reset(void)
{
	Row_count = 0;
#ifdef __ANDROID__
	Restore_message = NULL;
#endif
}

static int message_row(int y, const char *text, float extra_height)
{
	int w, h;
	hud_layout_rect *row;
	if (Row_count >= Max_rows)
		return y;
	row = &Rows[Row_count++];
	gr_get_string_drawn_size(text, &w, &h);
	*row = hud_layout_centered_row(grd_curcanv->cv_bitmap.bm_w, y, w, h, FSPACX(1), FSPACY(1));
	row->h += extra_height;
	y += extra_height;
	y += LINE_SPACING;
	return y;
}

int hud_layout_message_row(int y, const char *text)
{
	return message_row(y, text, 0);
}

int hud_layout_boss_row(int y, int queued_capacity, int queued_count)
{
	if (Row_count < Max_rows &&
	    boss_hud_prepare_row(y, queued_capacity, queued_count, &Rows[Row_count])) {
		Row_count++;
		y += LINE_SPACING;
	}
	return y;
}

#ifdef __ANDROID__
int hud_layout_restore_row(int y)
{
	Restore_message = coop_restore_status_message(&Restore_error, &Restore_percent);
	if (!Restore_message)
		return y;

	Restore_y = y;
	return message_row(y, Restore_message, Restore_percent >= 0 ? FSPACY(5) : 0);
}

void hud_layout_draw_restore(void)
{
	if (!Restore_message)
		return;

	gr_set_fontcolor(Restore_error ? BM_XRGB(31, 0, 0) : BM_XRGB(31, 24, 0), -1);
	gr_string(0x8000, Restore_y, Restore_message);
	coop_restore_draw_download_bar(Restore_message, Restore_y, Restore_percent);
}
#endif

int HUD_message_area_intersects(int x, int y, int w, int h)
{
	const hud_layout_rect candidate = { x, y, w, h };
	int i;

	for (i = 0; i < Row_count; i++)
		if (hud_layout_rects_intersect(&candidate, &Rows[i]))
			return 1;
	return 0;
}

int HUD_get_message_rect_count(void)
{
	return Row_count;
}

int HUD_get_message_rect(int index, int *x, int *y, int *w, int *h)
{
	const hud_layout_rect *rect;

	if (index < 0 || index >= Row_count)
		return 0;
	rect = &Rows[index];
	if (x)
		*x = rect->x;
	if (y)
		*y = rect->y;
	if (w)
		*w = rect->w;
	if (h)
		*h = rect->h;
	return 1;
}
