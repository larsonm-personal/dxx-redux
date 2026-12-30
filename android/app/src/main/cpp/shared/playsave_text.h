#ifndef PLAYSAVE_TEXT_H
#define PLAYSAVE_TEXT_H

#include <stddef.h>

struct playsave_text_entry {
	const char *key;
	const char *line;
};

struct playsave_text_field {
	const char *key;
	int *destination;
	int (*parse)(const char *value);
};

/* Returns true if the section contained any requested key. Missing fields
 * leave the caller's defaults untouched. Keys include the trailing '='. */
int playsave_text_read_section(const char *path, const char *section_header,
                               const struct playsave_text_field *fields, size_t count);

int playsave_text_update_section(const char *path, const char *options_header,
                                 const char *section_header, const struct playsave_text_entry *entries,
                                 size_t entry_count);

#endif
