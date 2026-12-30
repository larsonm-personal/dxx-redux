#ifndef CONSOLE_LINE_SHARED_H
#define CONSOLE_LINE_SHARED_H

#include <string.h>
#include "console.h"
#include "font_control_shared.h"

static inline size_t console_strip_formatting(char *text)
{
	char *out = text;
	const char *src = text;
	while (*src) {
		const int skip = font_draw_control_sequence_length(src);
		if (skip)
			src += skip;
		else
			*out++ = *src++;
	}
	*out = '\0';
	return (size_t) (out - text);
}

/* Keep the newline for logging but omit it from the displayed history */
static inline void console_append_line(console_buffer *lines, int priority, const char *text, size_t length)
{
	console_buffer *last = &lines[CON_LINES_MAX - 1];
	memmove(lines, lines + 1, (CON_LINES_MAX - 1) * sizeof(*lines));
	last->priority = priority;
	if (length && text[length - 1] == '\n')
		--length;
	memcpy(last->line, text, length);
	last->line[length] = '\0';
}

#endif
