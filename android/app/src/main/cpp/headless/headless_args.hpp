#pragma once

#include <cerrno>
#include <climits>
#include <cstdlib>
#include <cstring>

static inline int find_arg_index(int argc, char *argv[], const char *name)
{
	for (int index = 1; index < argc; ++index)
		if (!std::strcmp(argv[index], name))
			return index;
	return -1;
}

static inline const char *find_arg_value(int argc, char *argv[], const char *name)
{
	const int index = find_arg_index(argc, argv, name);
	return index >= 0 && index + 1 < argc ? argv[index + 1] : nullptr;
}

// Do not accept partial values or silently clamp long overflow on Windows
static inline bool parse_headless_int(const char *text, int &value)
{
	if (!text)
		return false;
	char *end;
	errno = 0;
	const long parsed = std::strtol(text, &end, 10);
	if (text == end || *end || errno == ERANGE || parsed < INT_MIN || parsed > INT_MAX)
		return false;
	value = static_cast<int>(parsed);
	return true;
}
