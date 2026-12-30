/* gles3_shim.c -- GLES 1.x fixed-function compatibility shim for GLES 3.0
 *
 * Provides a CPU-side matrix stack, shader-based vertex pipeline, and
 * fixed-function state emulation for the ~40 unique GLES 1.x calls used
 * by the DXX-Redux rendering code.
 *
 * Android port -- not compiled on desktop builds.
 */

#include "gles3_shim.h"
#include "gles3_shim_array_sources.h"
#include "ogl_2d_batch.h"
#include "ogl_pixel_pack.h"

/* We need the real glDrawArrays/glEnable/glDisable, not our macro redirects */
#undef glDrawArrays
#undef glEnable
#undef glDisable
#undef glBindBuffer
#undef glDeleteBuffers
#undef glBindTexture
#undef glActiveTexture
#undef glDeleteTextures

#include <string.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>
#include <android/log.h>
#include "android_crash_handler.h"
#include "android_log.h"

#define TAG       "gles3_shim"
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, TAG, __VA_ARGS__)
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, TAG, __VA_ARGS__)

/* ------------------------------------------------------------------ */
/* Matrix helpers                                                      */
/* ------------------------------------------------------------------ */

#define STACK_DEPTH 16

typedef struct {
	float m[STACK_DEPTH][16];
	int top;
} mat_stack;

static mat_stack mv_stack;   /* GL_MODELVIEW   */
static mat_stack proj_stack; /* GL_PROJECTION  */
static mat_stack *cur_stack = &mv_stack;

static float mvp[16];
static int mvp_dirty = 1;
static GLuint current_array_buffer;

void gles3_shim_bind_buffer(GLenum target, GLuint buffer)
{
	glBindBuffer(target, buffer);
	if (target == GL_ARRAY_BUFFER)
		current_array_buffer = buffer;
}

void gles3_shim_delete_buffers(GLsizei count, const GLuint *buffers)
{
	glDeleteBuffers(count, buffers);
	for (GLsizei i = 0; i < count; ++i)
		if (buffers[i] == current_array_buffer)
			current_array_buffer = 0;
}

/* One texture-binding owner for native draws, enhanced models and diagnostics */
static GLuint bound_textures[GLES3_SHIM_TEXTURE_UNIT_COUNT];
static unsigned char texture_binding_known[GLES3_SHIM_TEXTURE_UNIT_COUNT];
static int active_texture_unit = -1;
static GLint max_texture_units;

void gles3_shim_reset_texture_bindings(void)
{
	memset(texture_binding_known, 0, sizeof(texture_binding_known));
}

void gles3_shim_active_texture(GLenum texture)
{
	glActiveTexture(texture);
	if (texture >= GL_TEXTURE0 && texture - GL_TEXTURE0 < (GLuint) max_texture_units)
		active_texture_unit = (int) (texture - GL_TEXTURE0);
}

void gles3_shim_bind_texture(GLenum target, GLuint texture)
{
	glBindTexture(target, texture);
	if (target == GL_TEXTURE_2D && active_texture_unit >= 0 &&
	    active_texture_unit < GLES3_SHIM_TEXTURE_UNIT_COUNT) {
		bound_textures[active_texture_unit] = texture;
		texture_binding_known[active_texture_unit] = 1;
	}
}

int gles3_shim_bind_texture_2d_cached(GLuint texture)
{
	if (active_texture_unit >= 0 && active_texture_unit < GLES3_SHIM_TEXTURE_UNIT_COUNT &&
	    texture_binding_known[active_texture_unit] && bound_textures[active_texture_unit] == texture)
		return 1;
	gles3_shim_bind_texture(GL_TEXTURE_2D, texture);
	return 0;
}

void gles3_shim_delete_textures(GLsizei count, const GLuint *textures)
{
	glDeleteTextures(count, textures);
	for (GLsizei i = 0; i < count; ++i)
		for (int unit = 0; unit < GLES3_SHIM_TEXTURE_UNIT_COUNT; ++unit)
			if (textures[i] && bound_textures[unit] == textures[i])
				texture_binding_known[unit] = 0;
}

static void mat4_identity(float *dst)
{
	memset(dst, 0, 16 * sizeof(float));
	dst[0] = dst[5] = dst[10] = dst[15] = 1.0f;
}

static void mat4_copy(float *dst, const float *src)
{
	memcpy(dst, src, 16 * sizeof(float));
}

static void mat4_mul(float *dst, const float *a, const float *b)
{
	float tmp[16];
	for (int i = 0; i < 4; i++)
		for (int j = 0; j < 4; j++) {
			float s = 0;
			for (int k = 0; k < 4; k++)
				s += a[i + k * 4] * b[k + j * 4];
			tmp[i + j * 4] = s;
		}
	memcpy(dst, tmp, 16 * sizeof(float));
}

static float *cur_mat(void)
{
	return cur_stack->m[cur_stack->top];
}

/* ------------------------------------------------------------------ */
/* Shader program                                                      */
/* ------------------------------------------------------------------ */

static GLuint shim_prog;
static GLint u_mvp;
static GLint u_tex;
static GLint u_tex_enabled;
static GLint u_alpha_test;
static GLint u_alpha_ref;
static GLint u_binary_texture;
static int binary_texture;
static GLint u_soft_surface_pass;
static int soft_surface_pass;
static GLint u_use_color_attr;
static GLint u_flat_color;
static GLint u_debug_mode;

/* Debug visualization mode, settable from JNI.
 * 0 = normal, 1 = show alpha, 2 = no texture (vertex color only),
 * 3 = texcoord visualization */
volatile int gles3_shim_debug_mode = 0;

#define ATTR_POS       0 /* matches OGL_APOS */
#define ATTR_COLOR     1 /* matches OGL_ACOLOR */
#define ATTR_TEXCOORD  2 /* matches OGL_ATEXCOORD */
#define ATTR_TEXCOORD2 3 /* second texture in external merge shaders */
#define ATTR_COUNT     4

/* Vertex shader -- GLES 3.0 (ESSL 300) */
static const char *vs_src =
    "#version 300 es\n"
    "layout(location=0) in vec3 aPos;\n"
    "layout(location=1) in vec4 aColor;\n"
    "layout(location=2) in vec2 aTexCoord;\n"
    "uniform mat4 uMVP;\n"
    "uniform int uUseColorAttr;\n"
    "uniform vec4 uFlatColor;\n"
    "out vec4 vColor;\n"
    "out vec2 vTexCoord;\n"
    "void main() {\n"
    "  gl_Position = uMVP * vec4(aPos, 1.0);\n"
    "  gl_PointSize = 1.0;\n"
    "  vColor = (uUseColorAttr != 0) ? aColor : uFlatColor;\n"
    "  vTexCoord = aTexCoord;\n"
    "}\n";

/* Fragment shader */
static const char *fs_src =
    "#version 300 es\n"
    "precision highp float;\n"
    "in vec4 vColor;\n"
    "in vec2 vTexCoord;\n"
    "uniform sampler2D uTex;\n"
    "uniform int uTexEnabled;\n"
    "uniform int uAlphaTest;\n"
    "uniform float uAlphaRef;\n"
    "uniform int uBinaryTexture;\n"
    "uniform int uSoftSurfacePass;\n"
    "uniform int uDebugMode;\n"
    "out vec4 fragColor;\n"
    "void main() {\n"
    "  vec4 c = vColor;\n"
    "  vec4 tex = vec4(1.0);\n"
    "  if (uTexEnabled != 0)\n"
    "    tex = texture(uTex, vTexCoord);\n"
    "  if (uDebugMode == 1) {\n"
    "    fragColor = vec4(tex.aaa, 1.0);\n"
    "    return;\n"
    "  }\n"
    "  if (uDebugMode == 2) {\n"
    "    fragColor = vColor;\n"
    "    return;\n"
    "  }\n"
    "  if (uDebugMode == 3) {\n"
    "    fragColor = vec4(vTexCoord, 0.0, 1.0);\n"
    "    return;\n"
    "  }\n"
    "  if (uSoftSurfacePass != 0) {\n"
    "    if (uSoftSurfacePass == 1 && tex.a < 1.0) discard;\n"
    "    if (uSoftSurfacePass == 2 && (tex.a <= 0.0 || tex.a >= 1.0)) discard;\n"
    "    fragColor = vColor * tex;\n"
    "    return;\n"
    "  }\n"
    "  if (uBinaryTexture != 0) tex.a = step(0.5, tex.a);\n"
    "  c *= tex;\n"
    "  if (uAlphaTest != 0 && c.a < uAlphaRef)\n"
    "    discard;\n"
    "  fragColor = c;\n"
    "}\n";

static GLuint compile_shader(GLenum type, const char *src)
{
	char buf[512];
	GLuint s = glCreateShader(type);
	glShaderSource(s, 1, &src, NULL);
	glCompileShader(s);
	GLint ok = 0;
	glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
	buf[0] = '\0';
	{
		GLint log_len = 0;
		glGetShaderiv(s, GL_INFO_LOG_LENGTH, &log_len);
		if (log_len > 1) {
			const char *label = type == GL_VERTEX_SHADER ? "gles3-shim vertex" : "gles3-shim fragment";
			glGetShaderInfoLog(s, sizeof(buf), NULL, buf);
			if (ok)
				LOGI("%s: %s", label, buf);
			else
				LOGE("%s: %s", label, buf);
			debug_log(DLOG_GRAPHICS, "%s: %s", label, buf);
		}
	}
	if (!ok && !buf[0]) {
		const char *label = type == GL_VERTEX_SHADER ? "gles3-shim vertex" : "gles3-shim fragment";
		LOGE("%s: compile failed with no info log", label);
		debug_log(DLOG_GRAPHICS, "%s: compile failed with no info log", label);
	}
	return s;
}

/* ------------------------------------------------------------------ */
/* State tracking                                                      */
/* ------------------------------------------------------------------ */

static int tex2d_enabled;
static int alpha_test_enabled;
static float alpha_ref = 0.0f;
static GLenum alpha_func_val = GL_ALWAYS;

static float flat_color[4] = { 1, 1, 1, 1 };

/* Each deferred pointer belongs to the buffer bound when it was specified */
struct client_array {
	GLint size;
	GLenum type;
	GLsizei stride;
	const void *ptr;
	GLuint buffer;
	int enabled;
};

static struct client_array client_arrays[ATTR_COUNT];
static GLuint external_prog;
static GLuint current_prog;
static GLuint shim_vbo, shim_vao;
static int probing_arrays;
static unsigned char *shim_stream_data;
static int shim_stream_capacity;

static int gl_type_size(GLenum type)
{
	switch (type) {
		case GL_BYTE:
		case GL_UNSIGNED_BYTE: return 1;
		case GL_SHORT:
		case GL_UNSIGNED_SHORT:
		case GL_HALF_FLOAT: return 2;
		default: return 4; /* GL_FLOAT, GL_INT, GL_UNSIGNED_INT */
	}
}

static struct gles3_shim_draw_stats draw_stats;

struct gles3_shim_draw_stats gles3_shim_get_draw_stats(void)
{
	return draw_stats;
}

static void gles3_shim_reserve_stream_data(int bytes)
{
	if (bytes > shim_stream_capacity) {
		unsigned char *new_data = realloc(shim_stream_data, bytes);
		if (!new_data)
			abort();
		shim_stream_data = new_data;
		shim_stream_capacity = bytes;
		draw_stats.stream_allocations++;
	}
}

void gles3_shim_bind_program(GLuint prog)
{
	if (current_prog == prog)
		return;
	glUseProgram(prog);
	current_prog = prog;
}

/* ------------------------------------------------------------------ */
/* Lifecycle                                                           */
/* ------------------------------------------------------------------ */

void gles3_shim_init(void)
{
	GLint binding;
	glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS, &max_texture_units);
	glGetIntegerv(GL_ACTIVE_TEXTURE, &binding);
	active_texture_unit = binding - GL_TEXTURE0;
	gles3_shim_reset_texture_bindings();
	glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &binding);
	current_array_buffer = (GLuint) binding;
	cur_stack = &mv_stack;
	mv_stack.top = 0;
	proj_stack.top = 0;
	mat4_identity(mv_stack.m[0]);
	mat4_identity(proj_stack.m[0]);
	mvp_dirty = 1;
	external_prog = 0;
	current_prog = 0;

	tex2d_enabled = 0;
	alpha_test_enabled = 0;
	alpha_ref = 0.0f;
	binary_texture = 0;
	soft_surface_pass = 0;
	flat_color[0] = flat_color[1] = flat_color[2] = flat_color[3] = 1.0f;

	memset(client_arrays, 0, sizeof(client_arrays));

	GLuint vs = compile_shader(GL_VERTEX_SHADER, vs_src);
	GLuint fs = compile_shader(GL_FRAGMENT_SHADER, fs_src);
	shim_prog = glCreateProgram();
	glAttachShader(shim_prog, vs);
	glAttachShader(shim_prog, fs);
	glLinkProgram(shim_prog);
	GLint ok = 0;
	glGetProgramiv(shim_prog, GL_LINK_STATUS, &ok);
	{
		char buf[512];
		GLint log_len = 0;
		buf[0] = '\0';
		glGetProgramiv(shim_prog, GL_INFO_LOG_LENGTH, &log_len);
		if (log_len > 1) {
			glGetProgramInfoLog(shim_prog, sizeof(buf), NULL, buf);
			if (ok)
				LOGI("gles3-shim link: %s", buf);
			else
				LOGE("gles3-shim link: %s", buf);
			debug_log(DLOG_GRAPHICS, "gles3-shim link: %s", buf);
		}
		if (!ok && !buf[0]) {
			LOGE("gles3-shim link: failed with no info log");
			debug_log(DLOG_GRAPHICS, "gles3-shim link: failed with no info log");
		}
	}
	glDeleteShader(vs);
	glDeleteShader(fs);

	u_mvp = glGetUniformLocation(shim_prog, "uMVP");
	u_tex = glGetUniformLocation(shim_prog, "uTex");
	u_tex_enabled = glGetUniformLocation(shim_prog, "uTexEnabled");
	u_alpha_test = glGetUniformLocation(shim_prog, "uAlphaTest");
	u_alpha_ref = glGetUniformLocation(shim_prog, "uAlphaRef");
	u_binary_texture = glGetUniformLocation(shim_prog, "uBinaryTexture");
	u_soft_surface_pass = glGetUniformLocation(shim_prog, "uSoftSurfacePass");
	u_use_color_attr = glGetUniformLocation(shim_prog, "uUseColorAttr");
	u_flat_color = glGetUniformLocation(shim_prog, "uFlatColor");
	u_debug_mode = glGetUniformLocation(shim_prog, "uDebugMode");

	gles3_shim_bind_program(shim_prog);
	glUniform1i(u_tex, 0);
	glUniform1i(u_tex_enabled, 0);
	glUniform1i(u_alpha_test, 0);
	glUniform1f(u_alpha_ref, 0.0f);
	glUniform1i(u_use_color_attr, 0);
	glUniform4f(u_flat_color, 1, 1, 1, 1);

	/* GLES 3.0 requires a VAO to be bound for vertex attrib calls */
	glGenVertexArrays(1, &shim_vao);
	glBindVertexArray(shim_vao);

	/* VBO for streaming client-side vertex data (GLES 3.0 has no client arrays) */
	glGenBuffers(1, &shim_vbo);

	LOGI("GLES3 shim initialized (prog=%u, vao=%u, vbo=%u)", shim_prog, shim_vao, shim_vbo);
}

void gles3_shim_shutdown(void)
{
	gles3_shim_reset_texture_bindings();
	active_texture_unit = -1;
	max_texture_units = 0;
	free(shim_stream_data);
	shim_stream_data = NULL;
	shim_stream_capacity = 0;
	if (shim_vao) {
		glDeleteVertexArrays(1, &shim_vao);
		shim_vao = 0;
	}
	if (shim_vbo) {
		gles3_shim_delete_buffers(1, &shim_vbo);
		shim_vbo = 0;
	}
	if (shim_prog) {
		glDeleteProgram(shim_prog);
		shim_prog = 0;
	}
	current_prog = 0;
	external_prog = 0;
}

/* ------------------------------------------------------------------ */
/* Matrix stack                                                        */
/* ------------------------------------------------------------------ */

void gles3_shim_matrix_mode(GLenum mode)
{
	cur_stack = (mode == GL_PROJECTION) ? &proj_stack : &mv_stack;
}

void gles3_shim_load_identity(void)
{
	mat4_identity(cur_mat());
	mvp_dirty = 1;
}

void gles3_shim_push_matrix(void)
{
	if (cur_stack->top < STACK_DEPTH - 1) {
		mat4_copy(cur_stack->m[cur_stack->top + 1], cur_mat());
		cur_stack->top++;
	}
}

void gles3_shim_pop_matrix(void)
{
	if (cur_stack->top > 0)
		cur_stack->top--;
	mvp_dirty = 1;
}

void gles3_shim_translatef(GLfloat x, GLfloat y, GLfloat z)
{
	float t[16];
	mat4_identity(t);
	t[12] = x;
	t[13] = y;
	t[14] = z;
	mat4_mul(cur_mat(), cur_mat(), t);
	mvp_dirty = 1;
}

void gles3_shim_scalef(GLfloat x, GLfloat y, GLfloat z)
{
	float *m = cur_mat();
	m[0] *= x;
	m[1] *= x;
	m[2] *= x;
	m[3] *= x;
	m[4] *= y;
	m[5] *= y;
	m[6] *= y;
	m[7] *= y;
	m[8] *= z;
	m[9] *= z;
	m[10] *= z;
	m[11] *= z;
	mvp_dirty = 1;
}

void gles3_shim_rotatef(GLfloat angle, GLfloat x, GLfloat y, GLfloat z)
{
	float rad = angle * 3.14159265358979323846f / 180.0f;
	float c = cosf(rad), s = sinf(rad);
	float len = sqrtf(x * x + y * y + z * z);
	if (len < 1e-6f) return;
	x /= len;
	y /= len;
	z /= len;
	float nc = 1.0f - c;
	float r[16];
	r[0] = x * x * nc + c;
	r[4] = x * y * nc - z * s;
	r[8] = x * z * nc + y * s;
	r[12] = 0;
	r[1] = y * x * nc + z * s;
	r[5] = y * y * nc + c;
	r[9] = y * z * nc - x * s;
	r[13] = 0;
	r[2] = z * x * nc - y * s;
	r[6] = z * y * nc + x * s;
	r[10] = z * z * nc + c;
	r[14] = 0;
	r[3] = 0;
	r[7] = 0;
	r[11] = 0;
	r[15] = 1;
	mat4_mul(cur_mat(), cur_mat(), r);
	mvp_dirty = 1;
}

void gles3_shim_orthof(GLfloat l, GLfloat r, GLfloat b, GLfloat t, GLfloat n, GLfloat f)
{
	float o[16];
	memset(o, 0, sizeof(o));
	o[0] = 2.0f / (r - l);
	o[5] = 2.0f / (t - b);
	o[10] = -2.0f / (f - n);
	o[12] = -(r + l) / (r - l);
	o[13] = -(t + b) / (t - b);
	o[14] = -(f + n) / (f - n);
	o[15] = 1.0f;
	mat4_mul(cur_mat(), cur_mat(), o);
	mvp_dirty = 1;
}

void gles3_shim_frustumf(GLfloat l, GLfloat r, GLfloat b, GLfloat t, GLfloat n, GLfloat f)
{
	float fr[16];
	memset(fr, 0, sizeof(fr));
	fr[0] = 2.0f * n / (r - l);
	fr[5] = 2.0f * n / (t - b);
	fr[8] = (r + l) / (r - l);
	fr[9] = (t + b) / (t - b);
	fr[10] = -(f + n) / (f - n);
	fr[11] = -1.0f;
	fr[14] = -2.0f * f * n / (f - n);
	mat4_mul(cur_mat(), cur_mat(), fr);
	mvp_dirty = 1;
}

void gles3_shim_load_matrixf(const GLfloat *m)
{
	mat4_copy(cur_mat(), m);
	mvp_dirty = 1;
}

void gles3_shim_mult_matrixf(const GLfloat *m)
{
	mat4_mul(cur_mat(), cur_mat(), m);
	mvp_dirty = 1;
}

/* Get the current MVP for external shader (e.g. OGL_MERGE programs) */
static void compute_mvp(void)
{
	mat4_mul(mvp, proj_stack.m[proj_stack.top], mv_stack.m[mv_stack.top]);
	mvp_dirty = 0;
}

/* ------------------------------------------------------------------ */
/* Client-state vertex arrays                                          */
/* ------------------------------------------------------------------ */

static void set_client_state(GLenum cap, int enabled)
{
	switch (cap) {
		case GL_VERTEX_ARRAY: client_arrays[ATTR_POS].enabled = enabled; break;
		case GL_COLOR_ARRAY: client_arrays[ATTR_COLOR].enabled = enabled; break;
		case GL_TEXTURE_COORD_ARRAY: client_arrays[ATTR_TEXCOORD].enabled = enabled; break;
	}
}

void gles3_shim_enable_client_state(GLenum cap)
{
	set_client_state(cap, 1);
}

void gles3_shim_disable_client_state(GLenum cap)
{
	set_client_state(cap, 0);
}

static void set_array_pointer(int attribute, GLint size, GLenum type, GLsizei stride, const void *ptr)
{
	struct client_array *array = &client_arrays[attribute];
	array->size = size;
	array->type = type;
	array->stride = stride;
	array->ptr = ptr;
	array->buffer = current_array_buffer;
}

void gles3_shim_vertex_pointer(GLint size, GLenum type, GLsizei stride, const void *ptr)
{
	set_array_pointer(ATTR_POS, size, type, stride, ptr);
}

void gles3_shim_color_pointer(GLint size, GLenum type, GLsizei stride, const void *ptr)
{
	set_array_pointer(ATTR_COLOR, size, type, stride, ptr);
}

void gles3_shim_texcoord_pointer(GLint size, GLenum type, GLsizei stride, const void *ptr)
{
	set_array_pointer(ATTR_TEXCOORD, size, type, stride, ptr);
}

void gles3_shim_external_texcoord2_pointer(GLint size, GLenum type, GLsizei stride, const void *ptr)
{
	set_array_pointer(ATTR_TEXCOORD2, size, type, stride, ptr);
}

/* ------------------------------------------------------------------ */
/* Fixed-function state                                                */
/* ------------------------------------------------------------------ */

void gles3_shim_color4f(GLfloat r, GLfloat g, GLfloat b, GLfloat a)
{
	flat_color[0] = r;
	flat_color[1] = g;
	flat_color[2] = b;
	flat_color[3] = a;
}

int gles3_shim_set_soft_surface_pass(int pass)
{
	const int previous = soft_surface_pass;
	soft_surface_pass = pass >= 1 && pass <= 2 ? pass : 0;
	return previous;
}

int gles3_shim_external_active(void)
{
	return external_prog != 0;
}

int gles3_shim_set_binary_texture(int enabled)
{
	const int previous = binary_texture;
	binary_texture = enabled != 0;
	return previous;
}

void gles3_shim_alpha_func(GLenum func, GLfloat ref)
{
	alpha_func_val = func;
	alpha_ref = ref;
}

GLfloat gles3_shim_set_alpha_reference(GLfloat reference)
{
	const GLfloat previous = alpha_ref;
	alpha_ref = reference;
	return previous;
}

void gles3_shim_shade_model(GLenum mode)
{
	(void) mode; /* always smooth in our shader */
}

void gles3_shim_tex_envi(GLenum target, GLenum pname, GLint param)
{
	(void) target;
	(void) pname;
	(void) param;
	/* always modulate in our shader */
}

void gles3_shim_glEnable(GLenum cap)
{
	if (cap == GL_TEXTURE_2D) {
		tex2d_enabled = 1;
	} else if (cap == GL_ALPHA_TEST) {
		alpha_test_enabled = 1;
	} else {
		glEnable(cap);
	}
}

void gles3_shim_glDisable(GLenum cap)
{
	if (cap == GL_TEXTURE_2D) {
		tex2d_enabled = 0;
	} else if (cap == GL_ALPHA_TEST) {
		alpha_test_enabled = 0;
	} else {
		glDisable(cap);
	}
}

/* ------------------------------------------------------------------ */
/* Flush state before draw                                             */
/* ------------------------------------------------------------------ */

void gles3_shim_flush_state(void)
{
	if (external_prog) return; /* external shader is active */

	gles3_shim_bind_program(shim_prog);

	if (mvp_dirty) compute_mvp();
	glUniformMatrix4fv(u_mvp, 1, GL_FALSE, mvp);

	glUniform1i(u_tex_enabled, tex2d_enabled);
	glUniform1i(u_alpha_test, alpha_test_enabled);
	glUniform1f(u_alpha_ref, alpha_ref);
	glUniform1i(u_binary_texture, binary_texture);
	glUniform1i(u_soft_surface_pass, probing_arrays ? 0 : soft_surface_pass);

	glUniform1i(u_use_color_attr, client_arrays[ATTR_COLOR].enabled);
	glUniform4fv(u_flat_color, 1, flat_color);
	glUniform1i(u_debug_mode, probing_arrays ? 0 : gles3_shim_debug_mode);
}

/* ------------------------------------------------------------------ */
/* External shader override (for OGL_MERGE multi-texture programs)     */
/* ------------------------------------------------------------------ */

void gles3_shim_use_external(GLuint prog)
{
	if (prog) {
		external_prog = prog;
		gles3_shim_bind_program(prog);
		/* Update MVP for the external program */
		if (mvp_dirty) compute_mvp();
	} else {
		external_prog = 0;
		client_arrays[ATTR_TEXCOORD2] = (struct client_array) { 0 };
	}
}

/* Expose the computed MVP matrix for external programs that need it */
const float *gles3_shim_get_mvp(void)
{
	if (mvp_dirty) compute_mvp();
	return mvp;
}

const float *gles3_shim_get_projection(void)
{
	return proj_stack.m[proj_stack.top];
}

const float *gles3_shim_get_modelview(void)
{
	return mv_stack.m[mv_stack.top];
}

GLenum gles3_shim_get_matrix_mode(void)
{
	return cur_stack == &proj_stack ? GL_PROJECTION : GL_MODELVIEW;
}

GLuint gles3_shim_get_stream_vbo(void)
{
	return shim_vbo;
}

void gles3_shim_log_merge_probe(unsigned int serial, const char *stage)
{
	const struct client_array *vertex = &client_arrays[ATTR_POS];
	const struct client_array *color = &client_arrays[ATTR_COLOR];
	const struct client_array *uv = &client_arrays[ATTR_TEXCOORD];
	const struct client_array *uv2 = &client_arrays[ATTR_TEXCOORD2];
	debug_log_force(DLOG_TEXTURE,
	                "[mwall_create] serial=%u stage=%s shim_program=%u external=%u stream=%u vertex=%p/%u/%d/%d color=%p/%u/%d/%d uv=%p/%u/%d/%d uv2=%p/%u/%d/%d mvp_dirty=%d",
	                serial, stage, current_prog, external_prog, shim_vbo,
	                vertex->ptr, vertex->buffer, vertex->size, vertex->stride,
	                color->ptr, color->buffer, color->size, color->stride,
	                uv->ptr, uv->buffer, uv->size, uv->stride,
	                uv2->ptr, uv2->buffer, uv2->size, uv2->stride, mvp_dirty);
}

static int probe_interleaved_client_arrays(void)
{
	const long page = sysconf(_SC_PAGESIZE);
	if (page < 216) return 0;
	unsigned char *mapping = mmap(NULL, (size_t) page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (mapping == MAP_FAILED) return 0;
	if (mprotect(mapping + page, (size_t) page, PROT_NONE)) {
		munmap(mapping, (size_t) page * 2);
		return 0;
	}
	/* The final color ends exactly at a protected page. A full-stride copy
	 * from either interior UV/color pointer would cross into that page */
	float (*vertices)[9] = (float (*)[9])(mapping + page - 6 * 9 * sizeof(float));
	const float positions[3][2] = { { -0.8f, -0.8f }, { 0.8f, -0.8f }, { 0, 0.8f } };
	for (int i = 0; i < 6; ++i) {
		/* The second draw must start at vertex three to replace red with green */
		const float vertex[9] = { positions[i % 3][0], positions[i % 3][1], 0, 0, 0, i < 3, i >= 3, 0, 1 };
		memcpy(vertices[i], vertex, sizeof(vertex));
	}
	gles3_shim_bind_buffer(GL_ARRAY_BUFFER, 0);
	gles3_shim_vertex_pointer(3, GL_FLOAT, sizeof(vertices[0]), vertices[0]);
	gles3_shim_texcoord_pointer(2, GL_FLOAT, sizeof(vertices[0]), vertices[0] + 3);
	gles3_shim_color_pointer(4, GL_FLOAT, sizeof(vertices[0]), vertices[0] + 5);
	gles3_shim_enable_client_state(GL_VERTEX_ARRAY);
	gles3_shim_enable_client_state(GL_TEXTURE_COORD_ARRAY);
	gles3_shim_enable_client_state(GL_COLOR_ARRAY);
	int passed = 1;
	for (int external = 0; external < 2; ++external) {
		if (external) {
			gles3_shim_use_external(shim_prog);
			gles3_shim_external_texcoord2_pointer(2, GL_FLOAT, sizeof(vertices[0]), vertices[0] + 3);
		}
		glClear(GL_COLOR_BUFFER_BIT);
		gles3_shim_draw_arrays(GL_TRIANGLES, 0, 3);
		gles3_shim_draw_arrays(GL_TRIANGLES, 3, 3);
		unsigned char pixel[4] = { 0 };
		glReadPixels(4, 4, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
		passed = passed && glGetError() == GL_NO_ERROR && pixel[0] == 0 && pixel[1] == 255 && pixel[2] == 0 && pixel[3] == 255;
		gles3_shim_use_external(0);
	}
	munmap(mapping, (size_t) page * 2);
	return passed;
}

int gles3_shim_probe_vbo_arrays(void)
{
	static const float vertices[][5] = {
		{ -0.5f, -0.5f, 0.0f, 0.0f, 0.0f },
		{ 0.5f, -0.5f, 0.0f, 1.0f, 0.0f },
		{ 0.0f, 0.5f, 0.0f, 0.5f, 1.0f },
		{ -0.4f, -0.4f, 0.0f, 0.0f, 0.0f },
		{ 0.4f, -0.4f, 0.0f, 1.0f, 0.0f },
		{ 0.0f, 0.4f, 0.0f, 0.5f, 1.0f }
	};
	struct client_array saved_arrays[ATTR_COUNT];
	GLint previous_buffer, previous_array;
	GLuint probe_array = 0;
	GLint previous_read, previous_draw;
	GLboolean previous_mask[4];
	GLint previous_copy_read_buffer;
	GLint previous_texture;
	GLint previous_viewport[4];
	GLuint previous_program = current_prog;
	GLuint probe_vbo = 0;
	GLuint probe_texture = 0;
	GLuint probe_framebuffer = 0;
	GLenum error;
	GLfloat previous_clear_color[4];
	GLboolean previous_blend;
	GLboolean previous_cull;
	GLboolean previous_depth;
	GLboolean previous_scissor;
	unsigned char center_pixel[4] = { 0, 0, 0, 0 };
	mat_stack saved_mv_stack = mv_stack;
	mat_stack saved_proj_stack = proj_stack;
	mat_stack *saved_cur_stack = cur_stack;
	float saved_mvp[16];
	float saved_flat_color[4];
	int saved_mvp_dirty = mvp_dirty;
	int saved_tex2d_enabled = tex2d_enabled;
	int saved_alpha_test_enabled = alpha_test_enabled;
	GLint observed_buffer;
	int passed;

	if (external_prog)
		return 0;
	memcpy(saved_arrays, client_arrays, sizeof(saved_arrays));
	memcpy(saved_mvp, mvp, sizeof(saved_mvp));
	memcpy(saved_flat_color, flat_color, sizeof(saved_flat_color));
	while (glGetError() != GL_NO_ERROR);
	/* Attribute bindings belong to the VAO. Keep the probe's temporary
	 * buffer offsets out of the caller's array */
	glGenVertexArrays(1, &probe_array);
	if (!probe_array)
		return 0;
	glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &previous_array);
	glBindVertexArray(probe_array);
	glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &previous_buffer);
	glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &previous_read);
	glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &previous_draw);
	glGetBooleanv(GL_COLOR_WRITEMASK, previous_mask);
	const struct ogl_pixel_pack previous_pack = ogl_get_pixel_pack();
	glGetIntegerv(GL_COPY_READ_BUFFER_BINDING, &previous_copy_read_buffer);
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &previous_texture);
	glGetIntegerv(GL_VIEWPORT, previous_viewport);
	glGetFloatv(GL_COLOR_CLEAR_VALUE, previous_clear_color);
	previous_blend = glIsEnabled(GL_BLEND);
	previous_cull = glIsEnabled(GL_CULL_FACE);
	previous_depth = glIsEnabled(GL_DEPTH_TEST);
	previous_scissor = glIsEnabled(GL_SCISSOR_TEST);

	glGenTextures(1, &probe_texture);
	gles3_shim_bind_texture(GL_TEXTURE_2D, probe_texture);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 8, 8, 0, GL_RGBA,
	             GL_UNSIGNED_BYTE, NULL);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glGenFramebuffers(1, &probe_framebuffer);
	glBindFramebuffer(GL_FRAMEBUFFER, probe_framebuffer);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
	                       probe_texture, 0);
	error = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE
	            ? GL_NO_ERROR
	            : GL_INVALID_FRAMEBUFFER_OPERATION;
	probing_arrays = 1;
	ogl_pack_client_pixels();
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	glViewport(0, 0, 8, 8);
	glDisable(GL_BLEND);
	glDisable(GL_CULL_FACE);
	glDisable(GL_DEPTH_TEST);
	glDisable(GL_SCISSOR_TEST);
	glClearColor(0, 0, 0, 0);
	glClear(GL_COLOR_BUFFER_BIT);

	mv_stack.top = 0;
	proj_stack.top = 0;
	mat4_identity(mv_stack.m[0]);
	mat4_identity(proj_stack.m[0]);
	cur_stack = &mv_stack;
	mvp_dirty = 1;
	tex2d_enabled = 0;
	alpha_test_enabled = 0;
	flat_color[0] = flat_color[1] = flat_color[2] = flat_color[3] = 1.0f;
	glGenBuffers(1, &probe_vbo);
	gles3_shim_bind_buffer(GL_ARRAY_BUFFER, probe_vbo);
	glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STATIC_DRAW);
	gles3_shim_vertex_pointer(3, GL_FLOAT, sizeof(vertices[0]), (const void *) 0);
	gles3_shim_texcoord_pointer(2, GL_FLOAT, sizeof(vertices[0]),
	                            (const void *) (3 * sizeof(float)));
	gles3_shim_enable_client_state(GL_VERTEX_ARRAY);
	gles3_shim_enable_client_state(GL_TEXTURE_COORD_ARRAY);
	gles3_shim_disable_client_state(GL_COLOR_ARRAY);
	gles3_shim_draw_arrays(GL_TRIANGLES, 0, 3);
	gles3_shim_draw_arrays(GL_TRIANGLES, 3, 3);
	glReadPixels(4, 4, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, center_pixel);
	if (error == GL_NO_ERROR)
		error = glGetError();
	passed = error == GL_NO_ERROR &&
	         center_pixel[0] == 255 && center_pixel[1] == 255 &&
	         center_pixel[2] == 255 && center_pixel[3] == 255;
	if (passed)
		passed = probe_interleaved_client_arrays();
	if (passed)
		passed = ogl_2d_batch_probe();
	/* A bound buffer deletion resets ARRAY_BUFFER, while other targets do not */
	gles3_shim_bind_buffer(GL_ARRAY_BUFFER, probe_vbo);
	gles3_shim_bind_buffer(GL_COPY_READ_BUFFER, 0);
	glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &observed_buffer);
	passed = passed && current_array_buffer == (GLuint) observed_buffer &&
	         current_array_buffer == probe_vbo;
	gles3_shim_delete_buffers(1, &probe_vbo);
	glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &observed_buffer);
	passed = passed && current_array_buffer == 0 && observed_buffer == 0;

	probing_arrays = 0;
	memcpy(client_arrays, saved_arrays, sizeof(client_arrays));
	mv_stack = saved_mv_stack;
	proj_stack = saved_proj_stack;
	cur_stack = saved_cur_stack;
	memcpy(mvp, saved_mvp, sizeof(mvp));
	mvp_dirty = saved_mvp_dirty;
	tex2d_enabled = saved_tex2d_enabled;
	alpha_test_enabled = saved_alpha_test_enabled;
	memcpy(flat_color, saved_flat_color, sizeof(flat_color));
	glBindVertexArray((GLuint) previous_array);
	glDeleteVertexArrays(1, &probe_array);
	gles3_shim_bind_buffer(GL_ARRAY_BUFFER, (GLuint) previous_buffer);
	gles3_shim_bind_buffer(GL_COPY_READ_BUFFER, (GLuint) previous_copy_read_buffer);
	ogl_set_pixel_pack(previous_pack);
	glColorMask(previous_mask[0], previous_mask[1], previous_mask[2], previous_mask[3]);
	glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint) previous_read);
	glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint) previous_draw);
	glDeleteFramebuffers(1, &probe_framebuffer);
	gles3_shim_bind_texture(GL_TEXTURE_2D, (GLuint) previous_texture);
	gles3_shim_delete_textures(1, &probe_texture);
	glViewport(previous_viewport[0], previous_viewport[1],
	           previous_viewport[2], previous_viewport[3]);
	glClearColor(previous_clear_color[0], previous_clear_color[1],
	             previous_clear_color[2], previous_clear_color[3]);
	if (previous_blend) glEnable(GL_BLEND);
	if (previous_cull) glEnable(GL_CULL_FACE);
	if (previous_depth) glEnable(GL_DEPTH_TEST);
	if (previous_scissor) glEnable(GL_SCISSOR_TEST);
	gles3_shim_bind_program(previous_program);
	return passed;
}

/* ------------------------------------------------------------------ */
/* Draw wrapper                                                        */
/* ------------------------------------------------------------------ */

/* GLES 3.0 uses buffer objects for vertex data. Pack the active client
 * arrays into a single stream, preserving each array's original stride */
static int upload_client_arrays(const struct gles3_shim_array_source *sources, int count, int vertices,
                                struct gles3_shim_stream_range *ranges)
{
	int total = 0;
	for (int i = 0; i < count; ++i) {
		if (!sources[i].active)
			continue;
		const struct client_array *array = &client_arrays[i];
		if (array->size < 1 || array->size > 4 ||
		    !gles3_shim_append_stream_range(vertices, array->size * gl_type_size(array->type),
		                                    array->stride, &total, &ranges[i])) {
			LOGE("Invalid client array dimensions for attribute %d", i);
			return 0;
		}
	}

	gles3_shim_reserve_stream_data(total);
	int end = 0;
	for (int i = 0; i < count; ++i) {
		if (!sources[i].active)
			continue;
		const struct gles3_shim_stream_range range = ranges[i];
		if (range.offset > end)
			memset(shim_stream_data + end, 0, range.offset - end);
		memcpy(shim_stream_data + range.offset, client_arrays[i].ptr, range.bytes);
		end = range.offset + range.bytes;
	}
	gles3_shim_bind_buffer(GL_ARRAY_BUFFER, shim_vbo);
	if (total)
		glBufferData(GL_ARRAY_BUFFER, total, shim_stream_data, GL_STREAM_DRAW);
	return 1;
}

void gles3_shim_draw_arrays(GLenum mode, GLint first, GLsizei count)
{
	if (first < 0 || count <= 0 || first > INT_MAX - count)
		return;

	/* Merge shaders specify their own arrays, including a second UV set.
	 * An offset of zero is valid when a caller's VBO was bound */
	const int attributes = external_prog ? ATTR_COUNT : ATTR_TEXCOORD2;
	struct gles3_shim_array_source sources[ATTR_COUNT];
	for (int i = 0; i < attributes; ++i) {
		const struct client_array *array = &client_arrays[i];
		sources[i].active = (external_prog || array->enabled) && (array->ptr || array->buffer);
		sources[i].buffer = array->buffer;
	}

	GLuint draw_buffer;
	const int source_kind = gles3_shim_choose_array_source(sources, attributes, &draw_buffer);
	if (source_kind == GLES3_SHIM_ARRAY_SOURCE_REJECT) {
		LOGE("Rejected draw with mixed client arrays or array-buffer bindings");
		return;
	}

	const GLuint previous_buffer = current_array_buffer;
	struct gles3_shim_stream_range ranges[ATTR_COUNT];
	if (source_kind == GLES3_SHIM_ARRAY_SOURCE_BUFFER)
		gles3_shim_bind_buffer(GL_ARRAY_BUFFER, draw_buffer);
	else if (!upload_client_arrays(sources, attributes, first + count, ranges))
		return;

	if (!external_prog)
		gles3_shim_flush_state();
	for (int i = 0; i < attributes; ++i) {
		if (!sources[i].active) {
			glDisableVertexAttribArray(i);
			continue;
		}
		const struct client_array *array = &client_arrays[i];
		const void *ptr = source_kind == GLES3_SHIM_ARRAY_SOURCE_BUFFER
		                      ? array->ptr
		                      : (const void *) (intptr_t) ranges[i].offset;
		glVertexAttribPointer(i, array->size, array->type, GL_FALSE, array->stride, ptr);
		glEnableVertexAttribArray(i);
	}

	draw_stats.calls++;
	if (mode == GL_LINES) draw_stats.line_vertices += count;
	if (mode == GL_TRIANGLES || mode == GL_TRIANGLE_FAN) draw_stats.triangle_vertices += count;
	glDrawArrays(mode, first, count);
	gles3_shim_bind_buffer(GL_ARRAY_BUFFER, previous_buffer);
	if (external_prog)
		glDisableVertexAttribArray(ATTR_TEXCOORD2);
}
