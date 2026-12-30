#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <limits.h>
#include <string.h>

#include "boss_health_shared.h"
#include "boss_hud.h"
#include "font_control_shared.h"
#include "hud_layout_shared.h"
#include "hud_score_shared.h"

static void test_score_fallbacks(void)
{
	char text[64];
	assert(hud_score_format_fallback(text, sizeof(text), 123456, 1));
	assert(strcmp(text, "123456") == 0);
	assert(hud_score_format_fallback(text, sizeof(text), 123456, 2));
	assert(strcmp(text, "123k") == 0);
	assert(!hud_score_format_fallback(text, sizeof(text), 123456, 3));
	assert(hud_score_format_fallback(text, sizeof(text), 1234567, 2));
	assert(strcmp(text, "1.2M") == 0);
	assert(!hud_score_format_fallback(text, sizeof(text), 1234567, 3));
	assert(hud_score_format_fallback(text, sizeof(text), 0, 1));
	assert(strcmp(text, "0") == 0);
	assert(!hud_score_format_fallback(text, sizeof(text), 999, 2));
	assert(hud_score_format_fallback(text, sizeof(text), 1000, 2));
	assert(strcmp(text, "1k") == 0);
	assert(hud_score_format_fallback(text, sizeof(text), 999999, 2));
	assert(strcmp(text, "999k") == 0);
	assert(hud_score_format_fallback(text, sizeof(text), 1000000, 2));
	assert(strcmp(text, "1.0M") == 0);
	assert(hud_score_format_fallback(text, sizeof(text), 1000001, 2));
	assert(strcmp(text, "1.0M") == 0);
	assert(hud_score_format_fallback(text, sizeof(text), 1123000, 2));
	assert(strcmp(text, "1.1M") == 0);
	assert(hud_score_format_fallback(text, sizeof(text), INT_MIN, 2));
	assert(strcmp(text, "-2147.4M") == 0);
	assert(hud_score_format_fallback(text, sizeof(text), INT_MAX, 2));
	assert(strcmp(text, "2147.4M") == 0);
}

static int visible_character_count(const char *text)
{
	int count = 0;

	while (*text) {
		const int control_length = font_draw_control_sequence_length(text);
		if (control_length)
			text += control_length;
		else {
			count++;
			text++;
		}
	}
	return count;
}

static void test_embedded_font_controls_are_not_visible(void)
{
	const char guidebot_text[] = {
		1, 29, 'G', 'u', 'i', 'd', 'e', '-', 'B', 'o', 't', ':', ' ',
		3, 'G', 'o', 'i', 'n', 'g', 4, 0
	};

	assert(font_draw_control_sequence_length(guidebot_text) == 2);
	assert(font_draw_control_sequence_length(guidebot_text + 13) == 1);
	assert(font_draw_control_sequence_length(guidebot_text + 19) == 1);
	assert(visible_character_count(guidebot_text) ==
	       (int) strlen("Guide-Bot: Going"));
}

static void test_overlap(void)
{
	const hud_layout_rect a = { 10, 20, 30, 40 };
	const hud_layout_rect b = { 39, 59, 5, 5 };

	assert(hud_layout_rects_intersect(&a, &b));
	assert(hud_layout_rects_intersect(&b, &a));
}

static void test_touching_edges_do_not_overlap(void)
{
	const hud_layout_rect a = { 10, 20, 30, 40 };
	const hud_layout_rect right = { 40, 20, 5, 5 };
	const hud_layout_rect below = { 10, 60, 5, 5 };

	assert(!hud_layout_rects_intersect(&a, &right));
	assert(!hud_layout_rects_intersect(&a, &below));
}

static void test_containment_and_negative_coordinates(void)
{
	const hud_layout_rect outer = { -10, -10, 30, 30 };
	const hud_layout_rect inner = { 0, 0, 1, 1 };

	assert(hud_layout_rects_intersect(&outer, &inner));
}

static void test_centered_row(void)
{
	const hud_layout_rect normal = hud_layout_centered_row(320, 20, 51, 8, 3, 2);
	const hud_layout_rect wide = hud_layout_centered_row(100, 0, 103, 8, 1, 1);

	assert(normal.x == 131 && normal.y == 18);
	assert(normal.w == 57 && normal.h == 12);
	assert(wide.x == -2 && wide.y == -1);
	assert(wide.w == 105 && wide.h == 10);
}

static void test_far_edges_beyond_int_range(void)
{
	const hud_layout_rect outer = { INT_MAX - 2, INT_MAX - 2, 5, 5 };
	const hud_layout_rect inner = { INT_MAX - 1, INT_MAX - 1, 1, 1 };
	const hud_layout_rect distant = { INT_MIN, INT_MIN, 1, 1 };

	assert(hud_layout_rects_intersect(&outer, &inner));
	assert(hud_layout_rects_intersect(&inner, &outer));
	assert(!hud_layout_rects_intersect(&outer, &distant));
}

static void test_empty_rectangles_do_not_overlap(void)
{
	const hud_layout_rect normal = { 0, 0, 10, 10 };
	const hud_layout_rect zero_width = { 5, 5, 0, 5 };
	const hud_layout_rect negative_height = { 5, 5, 5, -1 };

	assert(!hud_layout_rects_intersect(&normal, &zero_width));
	assert(!hud_layout_rects_intersect(&normal, &negative_height));
	assert(!hud_layout_rects_intersect(0, &normal));
}

static void test_padding_can_turn_a_near_miss_into_overlap(void)
{
	const hud_layout_rect message = { 10, 10, 10, 10 };
	const hud_layout_rect unpadded_item = { 20, 10, 5, 5 };
	const hud_layout_rect padded_item = { 19, 9, 7, 7 };

	assert(!hud_layout_rects_intersect(&message, &unpadded_item));
	assert(hud_layout_rects_intersect(&message, &padded_item));
}

static void test_boss_health_bar_widths(void)
{
	assert(boss_hud_green_width(100, 100, 98) == 98);
	assert(boss_hud_green_width(99, 100, 98) == 97);
	assert(boss_hud_green_width(50, 100, 98) == 49);
	assert(boss_hud_green_width(1, 100, 98) == 1);
	assert(boss_hud_green_width(0, 100, 98) == 0);
	assert(boss_hud_green_width(-1, 100, 98) == 0);
	assert(boss_hud_green_width(101, 100, 98) == 98);
	assert(boss_hud_green_width(1, 0, 98) == 0);
	assert(boss_hud_green_width(1, 100, 0) == 0);
}

static void test_boss_health_difficulty_scaling(void)
{
	const int32_t rookie_maximum = 239616000;
	const int32_t trainee_maximum = 95846400;

	assert(boss_health_rescale_value(rookie_maximum, rookie_maximum,
	                                 trainee_maximum) == trainee_maximum);
	assert(boss_health_rescale_value(rookie_maximum / 2, rookie_maximum,
	                                 trainee_maximum) == trainee_maximum / 2);
	assert(boss_health_rescale_value(trainee_maximum, trainee_maximum,
	                                 rookie_maximum) == rookie_maximum);
	assert(boss_health_rescale_value(1, rookie_maximum, trainee_maximum) == 1);
	assert(boss_health_rescale_value(0, rookie_maximum, trainee_maximum) == 0);
	assert(boss_health_rescale_value(-1, rookie_maximum, trainee_maximum) == -1);
}

static void test_d2_thief_and_guidebot_health(void)
{
	const int32_t strength = 80 * 65536;
	const int32_t level_maximum = 100 * 65536;

	assert(d2_thief_or_companion_health_maximum(strength, 3, 0, 0) ==
	       level_maximum);
	assert(d2_thief_or_companion_health_maximum(strength, -3, 4, 0) ==
	       level_maximum);
	assert(d2_thief_or_companion_health_maximum(strength, 3, 0, 1) ==
	       20000 * 65536);
	assert(d2_thief_or_companion_health_maximum(strength, 3, 1, 1) ==
	       level_maximum * 3);
	assert(d2_thief_or_companion_health_maximum(strength, 3, 2, 1) ==
	       level_maximum * 2);
	assert(d2_thief_or_companion_health_maximum(strength, 3, 4, 1) ==
	       level_maximum);
}

int main(void)
{
	test_score_fallbacks();
	test_embedded_font_controls_are_not_visible();
	test_overlap();
	test_touching_edges_do_not_overlap();
	test_containment_and_negative_coordinates();
	test_centered_row();
	test_far_edges_beyond_int_range();
	test_empty_rectangles_do_not_overlap();
	test_padding_can_turn_a_near_miss_into_overlap();
	test_boss_health_bar_widths();
	test_boss_health_difficulty_scaling();
	test_d2_thief_and_guidebot_health();
	return 0;
}
