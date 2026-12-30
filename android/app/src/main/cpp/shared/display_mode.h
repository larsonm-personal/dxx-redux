#ifndef DXX_DISPLAY_MODE_H
#define DXX_DISPLAY_MODE_H

#include <limits.h>
#include <stdlib.h>
#include "gr.h"
#ifdef ANDROID
#include "android_render_resolution.h"
#endif

/* Both mode fields must fit before SM packs them into 16 bits each */
static inline u_int32_t display_dimensions(const char *text)
{
	char *separator, *end;
	if (!text || *text < '0' || *text > '9') return 0;
	const unsigned long width = strtoul(text, &separator, 10);
	if (!width || width > 65535 || *separator != 'x' || separator[1] < '0' || separator[1] > '9')
		return 0;
	const unsigned long height = strtoul(separator + 1, &end, 10);
	if (!height || height > 65535 || *end) return 0;
	return SM(width, height);
}

static inline u_int32_t display_aspect_ratio(u_int32_t dimensions)
{
	unsigned int a = SM_W(dimensions), b = SM_H(dimensions);
	if (!a || !b) return 0;
	while (b) {
		const unsigned int remainder = a % b;
		a = b;
		b = remainder;
	}
	return SM(SM_W(dimensions) / a, SM_H(dimensions) / a);
}

/* Leave the current mode intact on invalid input. A missing or invalid aspect
 * uses the native proportions of the requested resolution */
static inline int parse_custom_display_mode(const char *resolution, const char *aspect,
                                            u_int32_t *mode, u_int32_t *ratio)
{
	const u_int32_t requested = display_dimensions(resolution);
#ifdef ANDROID
	if (!android_render_resolution_valid(SM_W(requested), SM_H(requested))) return 0;
#else
	/* grs_screen and grs_bitmap store their dimensions as signed shorts */
	if (SM_W(requested) < 320 || SM_W(requested) > SHRT_MAX ||
	    SM_H(requested) < 200 || SM_H(requested) > SHRT_MAX) return 0;
#endif
	const u_int32_t custom = display_dimensions(aspect);
	*mode = requested;
	*ratio = display_aspect_ratio(custom ? custom : requested);
	return 1;
}

#endif
