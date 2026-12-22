#ifndef DXX_XL_TEXTURE_PIXELS_H
#define DXX_XL_TEXTURE_PIXELS_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
int xl_texture_pixel_transparency(int texture, int orientation, int32_t u, int32_t v);
int xl_side_pixel_transparency(int base, int overlay, int32_t u, int32_t v);
int xl_face_pixel_transparency(int segment, int side, int32_t u, int32_t v);
int xl_side_texture_transparency(int segment, int side);

/* XL's default CheckTransparency fallback affects doorway visibility.
 * Pixel hits still sample the authored texture, including any overlay. */
static inline int xl_auto_transparent_texture(int base, int d1_mission)
{
	return !d1_mission && (base == 353 || base == 378 || (base >= 399 && base <= 409) || base == 420 || base == 432);
}
#ifdef __cplusplus
}
#endif
#endif
