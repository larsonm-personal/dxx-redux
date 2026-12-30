#pragma once

#include <cctype>
#include <cerrno>
#include <climits>
#include <cstdlib>
#include <cstring>

// Tools share argv with the game. Inspect only the options each tool owns
struct HeadlessArgs {
	int argc;
	char *const *argv;
	const char *missing_value = nullptr;

	int index(const char *name) const
	{
		for (int i = 1; i < argc; ++i)
			if (!std::strcmp(argv[i], name))
				return i;
		return -1;
	}

	bool has(const char *name) const
	{
		return index(name) >= 0;
	}

	const char *following(int i) const
	{
		return i >= 0 && i + 1 < argc ? argv[i + 1] : nullptr;
	}

	const char *value(const char *name, bool allow_empty = false)
	{
		const int i = index(name);
		if (i < 0)
			return nullptr;
		const char *next = following(i);
		// A secret level such as -2 is a value, unlike a following option
		const bool option = next && next[0] == '-' &&
		                    (next[1] == '-' || std::isalpha(static_cast<unsigned char>(next[1])));
		if (next && (allow_empty || *next) && !option)
			return next;
		if (!missing_value)
			missing_value = name;
		return nullptr;
	}
};

// XL probes interpret their own values, including empty and option-like strings
static inline const char *find_arg_value(int argc, char *argv[], const char *name)
{
	const HeadlessArgs args{ argc, argv };
	return args.following(args.index(name));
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
