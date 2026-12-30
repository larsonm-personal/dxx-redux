#ifdef ANDROID

#include <string.h>

#include "ogl_init.h"
#include "ogl_gpu_timer_android.h"

#ifndef GL_TIME_ELAPSED_EXT
#define GL_TIME_ELAPSED_EXT 0x88BF
#endif

#ifndef GL_GPU_DISJOINT_EXT
#define GL_GPU_DISJOINT_EXT 0x8FBB
#endif

/* One timer per engine library. The current query joins the pending
 * queue only at flip, after all views have finished drawing. */
enum { GPU_QUERY_COUNT = 3 };
static GLuint queries[GPU_QUERY_COUNT];
static int next_query;
static int pending;
static int discard_pending;
static int in_flight;
int g_gpu_time_us;

void android_ogl_gpu_timer_forget_context(void)
{
	/* Query names from the lost context are invalid in the new one. */
	memset(queries, 0, sizeof(queries));
	next_query = 0;
	pending = 0;
	discard_pending = 0;
	in_flight = 0;
	g_gpu_time_us = 0;
}

static void read_oldest_query(void)
{
	const int oldest = (next_query + GPU_QUERY_COUNT - pending) % GPU_QUERY_COUNT;
	GLuint available = 0, ns = 0;
	GLint disjoint = 0;

	glGetQueryObjectuiv(queries[oldest], GL_QUERY_RESULT_AVAILABLE, &available);
	if (!available)
		return;

	glGetQueryObjectuiv(queries[oldest], GL_QUERY_RESULT, &ns);
	glGetIntegerv(GL_GPU_DISJOINT_EXT, &disjoint);
	/* Reading the disjoint flag clears it. All queries already queued
	 * may include the clock change, even if their results arrive later */
	if (disjoint)
		discard_pending = pending;
	if (discard_pending)
		--discard_pending;
	else
		g_gpu_time_us = (int) (ns / 1000);
	--pending;
}

void android_ogl_gpu_timer_begin_frame(void)
{
	/* A game frame can start more than one 3D view before the single flip. */
	if (in_flight)
		return;
	if (!queries[0]) {
		glGenQueries(GPU_QUERY_COUNT, queries);
		if (!queries[0])
			return;
	}
	if (pending)
		read_oldest_query();

	/* Profiling must not wait for the GPU. Skip a sample if every slot is busy. */
	if (pending == GPU_QUERY_COUNT)
		return;

	glBeginQuery(GL_TIME_ELAPSED_EXT, queries[next_query]);
	in_flight = 1;
}

void android_ogl_gpu_timer_end_frame(void)
{
	if (!in_flight)
		return;

	glEndQuery(GL_TIME_ELAPSED_EXT);
	next_query = (next_query + 1) % GPU_QUERY_COUNT;
	++pending;
	in_flight = 0;
}

#endif
