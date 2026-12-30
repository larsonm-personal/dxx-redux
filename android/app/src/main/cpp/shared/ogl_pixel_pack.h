#ifndef DXX_OGL_PIXEL_PACK_H
#define DXX_OGL_PIXEL_PACK_H

#include <GLES3/gl3.h>

/* A probe reads tightly packed bytes into its own memory, even when the
 * caller uses a pixel buffer or a subrectangle of a larger image */
struct ogl_pixel_pack {
	GLint buffer, alignment, row_length, skip_rows, skip_pixels;
};

static inline struct ogl_pixel_pack ogl_get_pixel_pack(void)
{
	struct ogl_pixel_pack state;
	glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &state.buffer);
	glGetIntegerv(GL_PACK_ALIGNMENT, &state.alignment);
	glGetIntegerv(GL_PACK_ROW_LENGTH, &state.row_length);
	glGetIntegerv(GL_PACK_SKIP_ROWS, &state.skip_rows);
	glGetIntegerv(GL_PACK_SKIP_PIXELS, &state.skip_pixels);
	return state;
}

static inline void ogl_set_pixel_pack(struct ogl_pixel_pack state)
{
	glBindBuffer(GL_PIXEL_PACK_BUFFER, state.buffer);
	glPixelStorei(GL_PACK_ALIGNMENT, state.alignment);
	glPixelStorei(GL_PACK_ROW_LENGTH, state.row_length);
	glPixelStorei(GL_PACK_SKIP_ROWS, state.skip_rows);
	glPixelStorei(GL_PACK_SKIP_PIXELS, state.skip_pixels);
}

static inline void ogl_pack_client_pixels(void)
{
	const struct ogl_pixel_pack tight = { 0, 1, 0, 0, 0 };
	ogl_set_pixel_pack(tight);
}

#endif
