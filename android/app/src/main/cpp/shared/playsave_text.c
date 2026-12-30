#include "playsave_text.h"

#include <ctype.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "playsave_transaction.h"

#define PLAYSAVE_TEXT_MAX_SIZE (16u * 1024u * 1024u)

struct text_buffer {
	unsigned char *data;
	size_t size;
	size_t capacity;
};

// Keep the original line ending when copying through untouched settings.
static size_t line_size(const unsigned char *line, size_t available, size_t *length)
{
	size_t size = 0;
	while (size < available && line[size] != '\r' && line[size] != '\n')
		++size;
	*length = size;
	if (size < available && line[size] == '\r')
		++size;
	if (size < available && line[size] == '\n')
		++size;
	return size;
}

static int is_header(const unsigned char *line, size_t length)
{
	return length >= 2 && line[0] == '[' && line[length - 1] == ']';
}

static int line_starts_with(const unsigned char *line, size_t length,
                            const char *prefix, size_t prefix_length)
{
	size_t i;

	if (length < prefix_length)
		return 0;
	for (i = 0; i < prefix_length; i++)
		if (tolower(line[i]) != tolower((unsigned char) prefix[i]))
			return 0;
	return 1;
}

static int line_equals(const unsigned char *line, size_t length, const char *expected)
{
	return length == strcspn(expected, "\r\n") && line_starts_with(line, length, expected, length);
}

static int is_options_header(const unsigned char *line, size_t length)
{
	return line_equals(line, length, "[D1X Options]") || line_equals(line, length, "[D2X Options]");
}

static int append(struct text_buffer *buffer, const void *data, size_t size)
{
	size_t capacity;
	unsigned char *resized;

	if (size > PLAYSAVE_TEXT_MAX_SIZE - buffer->size)
		return 0;
	if (buffer->size + size > buffer->capacity) {
		capacity = buffer->capacity ? buffer->capacity : 1024;
		while (capacity < buffer->size + size) {
			if (capacity > PLAYSAVE_TEXT_MAX_SIZE / 2) {
				capacity = PLAYSAVE_TEXT_MAX_SIZE;
				break;
			}
			capacity *= 2;
		}
		resized = realloc(buffer->data, capacity);
		if (!resized)
			return 0;
		buffer->data = resized;
		buffer->capacity = capacity;
	}
	memcpy(buffer->data + buffer->size, data, size);
	buffer->size += size;
	return 1;
}

static int finish_line(struct text_buffer *output)
{
	return !output->size || output->data[output->size - 1] == '\n' ||
	       output->data[output->size - 1] == '\r' ||
	       append(output, "\n", 1);
}

static int append_missing_entries(struct text_buffer *output,
                                  const struct playsave_text_entry *entries, size_t count,
                                  unsigned char *written)
{
	for (size_t i = 0; i < count; ++i) {
		if (written[i])
			continue;
		if (!append(output, entries[i].line, strlen(entries[i].line)))
			return 0;
		written[i] = 1;
	}
	return 1;
}

static int read_file(const char *path, unsigned char **data, size_t *size)
{
	FILE *f = fopen(path, "rb");
	long length;

	*data = NULL;
	*size = 0;
	if (!f)
		return errno == ENOENT;
	if (fseek(f, 0, SEEK_END) || (length = ftell(f)) < 0 ||
	    (unsigned long) length > PLAYSAVE_TEXT_MAX_SIZE ||
	    fseek(f, 0, SEEK_SET)) {
		fclose(f);
		return 0;
	}
	if (length) {
		*data = malloc((size_t) length + 1);
		if (!*data || fread(*data, 1, (size_t) length, f) != (size_t) length) {
			free(*data);
			*data = NULL;
			fclose(f);
			return 0;
		}
		(*data)[length] = 0;
	}
	*size = (size_t) length;
	fclose(f);
	return 1;
}

int playsave_text_read_section(const char *path, const char *section_header,
                               const struct playsave_text_field *fields, size_t count)
{
	unsigned char *input;
	size_t size;
	int in_section = 0, found = 0;
	unsigned depth = 0;

	if (!path || !section_header || !fields || !read_file(path, &input, &size))
		return 0;
	for (size_t position = 0; position < size;) {
		unsigned char *line = input + position;
		size_t length;
		position += line_size(line, size - position, &length);
		// Match the writer's scope and let later top-level settings override earlier ones
		if (is_header(line, length)) {
			if (line_equals(line, length, "[end]")) {
				if (!depth)
					break;
				--depth;
				in_section = 0;
			} else if (depth || !is_options_header(line, length)) {
				in_section = !depth && line_equals(line, length, section_header);
				++depth;
			}
			continue;
		}
		if (!in_section)
			continue;
		line[length] = '\0';
		for (size_t i = 0; i < count; ++i) {
			const struct playsave_text_field *field = &fields[i];
			const size_t key_length = strlen(field->key);
			if (!line_starts_with(line, length, field->key, key_length))
				continue;
			if (field->destination)
				*field->destination = field->parse((const char *) line + key_length);
			found = 1;
			break;
		}
	}
	free(input);
	return found;
}

int playsave_text_update_section(const char *path, const char *options_header,
                                 const char *section_header, const struct playsave_text_entry *entries,
                                 size_t entry_count)
{
	unsigned char *input = NULL;
	unsigned char written[64] = { 0 };
	struct text_buffer output = { 0 };
	size_t input_size, position = 0;
	int has_options = 0, section_exists = 0, in_section = 0;
	unsigned depth = 0;
	int ok = 0;

	if (!path || !options_header || !section_header ||
	    (!entries && entry_count) || entry_count > sizeof(written) ||
	    !read_file(path, &input, &input_size))
		goto cleanup;
	if (!input_size) {
		if (!append(&output, options_header, strlen(options_header)) || !finish_line(&output))
			goto cleanup;
		has_options = 1;
	}

	// The options block has its own [end]. Sections such as [observer] can
	// also contain subsections, so the last [end] need not close the file.
	while (position < input_size) {
		const unsigned char *line = input + position;
		size_t length;
		const size_t size = line_size(line, input_size - position, &length);
		if (line_equals(line, length, "[end]")) {
			if (!depth)
				break;
			--depth;
			if (in_section && !append_missing_entries(&output, entries, entry_count, written))
				goto cleanup;
			in_section = 0;
		} else if (is_header(line, length)) {
			// Editable sections contain keys only. If a write was interrupted,
			// finish this section before copying the next header.
			if (in_section) {
				if (!append_missing_entries(&output, entries, entry_count, written) ||
				    !append(&output, "[end]\n", 6))
					goto cleanup;
				--depth;
				in_section = 0;
			}
			if (!depth && is_options_header(line, length)) {
				has_options = 1;
			} else {
				in_section = !depth && line_equals(line, length, section_header);
				if (in_section)
					section_exists = 1;
				++depth;
			}
		} else if (in_section) {
			size_t i;
			for (i = 0; i < entry_count; ++i) {
				if (!line_starts_with(line, length, entries[i].key, strlen(entries[i].key)))
					continue;
				if (!written[i] && !append(&output, entries[i].line, strlen(entries[i].line)))
					goto cleanup;
				written[i] = 1;
				break;
			}
			if (i < entry_count) {
				position += size;
				continue;
			}
		}
		if (!append(&output, line, size))
			goto cleanup;
		position += size;
	}

	if (!finish_line(&output))
		goto cleanup;
	if (in_section && !append_missing_entries(&output, entries, entry_count, written))
		goto cleanup;
	for (; depth; --depth)
		if (!append(&output, "[end]\n", 6))
			goto cleanup;
	if (!section_exists &&
	    (!append(&output, section_header, strlen(section_header)) || !finish_line(&output) ||
	     !append_missing_entries(&output, entries, entry_count, written) ||
	     !append(&output, "[end]\n", 6)))
		goto cleanup;
	if (position < input_size) {
		if (!append(&output, input + position, input_size - position))
			goto cleanup;
	} else if (has_options && !append(&output, "[end]\n", 6)) {
		goto cleanup;
	}
	ok = playsave_atomic_replace_file(path, output.data, output.size);

cleanup:
	free(input);
	free(output.data);
	return ok;
}
