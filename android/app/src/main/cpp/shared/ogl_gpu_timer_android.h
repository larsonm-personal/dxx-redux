#ifndef OGL_GPU_TIMER_ANDROID_H
#define OGL_GPU_TIMER_ANDROID_H

#ifdef ANDROID

/* Last completed GPU frame time, in microseconds. */
extern int g_gpu_time_us;

void android_ogl_gpu_timer_begin_frame(void);
void android_ogl_gpu_timer_end_frame(void);
void android_ogl_gpu_timer_forget_context(void);

#endif

#endif