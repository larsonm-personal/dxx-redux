#ifndef DXX_MIDI_MESSAGES_H
#define DXX_MIDI_MESSAGES_H

#include <limits.h>
#define TML_NO_STDIO
#include "tml.h"

/* Enumeration reports -1 for an unreadable track. A zero-time track is valid */
static inline int midi_message_duration_ms(const tml_message *messages)
{
	if (!messages) return -1;
	unsigned int last = 0;
	for (const tml_message *m = messages; m; m = m->next)
		if (m->time > last) last = m->time;
	return last > INT_MAX ? INT_MAX : (int) last;
}

#endif
