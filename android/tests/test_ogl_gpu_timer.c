#include <stdio.h>
#include <stdlib.h>

#include "ogl_init.h"
#include "ogl_gpu_timer_android.h"

static int ready[3];
static int pending[3];
static int active;
static int begins;
static int reads;
static int disjoint;
static int allocations;
static int fail_allocation;

#define CHECK(condition)                                                                      \
	do {                                                                                      \
		if (!(condition)) {                                                                   \
			fprintf(stderr, "GPU timer check failed at line %d: %s\n", __LINE__, #condition); \
			exit(1);                                                                          \
		}                                                                                     \
	} while (0)

void glGenQueries(GLsizei count, GLuint *queries)
{
	CHECK(count == 3);
	++allocations;
	if (fail_allocation)
		return;
	for (int i = 0; i < count; ++i)
		queries[i] = i + 1;
}

void glGetIntegerv(GLenum name, GLint *value)
{
	CHECK(name == 0x8FBB);
	*value = disjoint;
	disjoint = 0;
}

void glGetQueryObjectuiv(GLuint query, GLenum name, GLuint *value)
{
	CHECK(query >= 1 && query <= 3 && pending[query - 1]);
	if (name == GL_QUERY_RESULT_AVAILABLE) {
		*value = ready[query - 1];
	} else {
		CHECK(name == GL_QUERY_RESULT && ready[query - 1]);
		pending[query - 1] = 0;
		*value = query * 1000000;
		++reads;
	}
}

void glBeginQuery(GLenum target, GLuint query)
{
	CHECK(query >= 1 && query <= 3);
	CHECK(target == 0x88BF && !active && !pending[query - 1]);
	active = (int) query;
	ready[query - 1] = 0;
	++begins;
}

void glEndQuery(GLenum target)
{
	CHECK(target == 0x88BF && active);
	pending[active - 1] = 1;
	active = 0;
}

int main(void)
{
	/* Never begin query zero. Retry allocation on the next frame. */
	fail_allocation = 1;
	android_ogl_gpu_timer_begin_frame();
	android_ogl_gpu_timer_end_frame();
	CHECK(!begins && !active && allocations == 1);
	fail_allocation = 0;

	/* Several delayed GPU frames must fill the ring without forcing a result read. */
	for (int frame = 0; frame < 12; ++frame) {
		android_ogl_gpu_timer_begin_frame();
		android_ogl_gpu_timer_begin_frame();
		android_ogl_gpu_timer_end_frame();
	}
	CHECK(allocations == 2 && begins == 3 && reads == 0 && !active);
	CHECK(pending[0] && pending[1] && pending[2]);

	/* Retire in order, recycle each slot, and survive wraparound. */
	for (int frame = 0; frame < 12; ++frame) {
		const int oldest = frame % 3;
		const int prior_gpu_us = g_gpu_time_us;
		ready[oldest] = 1;
		/* A single clock change invalidates all three outstanding samples.
		 * The first query issued after the change is usable on frame 11 */
		const int invalid = frame >= 8 && frame < 11;
		disjoint = frame == 8;
		android_ogl_gpu_timer_begin_frame();
		CHECK(g_gpu_time_us == (invalid ? prior_gpu_us : (oldest + 1) * 1000));
		CHECK(active == oldest + 1 && !pending[oldest]);
		android_ogl_gpu_timer_end_frame();
		CHECK(pending[oldest] && !active);
	}
	CHECK(reads == 12 && begins == 15 && g_gpu_time_us == 3000);

	/* A context can disappear between views. A late flip must not end
	 * the old query or try to read results from that context. */
	ready[0] = 1;
	android_ogl_gpu_timer_begin_frame();
	CHECK(active == 1);
	active = pending[0] = pending[1] = pending[2] = 0;
	android_ogl_gpu_timer_forget_context();
	android_ogl_gpu_timer_end_frame();
	CHECK(!g_gpu_time_us);
	android_ogl_gpu_timer_begin_frame();
	CHECK(active == 1 && allocations == 3);
	android_ogl_gpu_timer_end_frame();
	puts("PASS");
	return 0;
}
