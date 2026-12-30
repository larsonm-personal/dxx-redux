#pragma once

#include <errno.h>
#include <stdio.h>
#include <string>

#if defined(_WIN32)
#include <direct.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

inline int report_failure(const std::string &message)
{
	fprintf(stderr, "%s\n", message.c_str());
	return 1;
}

inline bool make_test_dir(const char *path)
{
#if defined(_WIN32)
	return _mkdir(path) == 0 || errno == EEXIST;
#else
	return mkdir(path, 0777) == 0 || errno == EEXIST;
#endif
}

inline void remove_test_dir(const char *path)
{
#if defined(_WIN32)
	_rmdir(path);
#else
	rmdir(path);
#endif
}

inline bool read_text_file(const char *path, std::string *text)
{
	FILE *file = fopen(path, "rb");
	if (!file)
		return false;
	text->clear();
	char buffer[4096];
	while (const size_t bytes = fread(buffer, 1, sizeof(buffer), file))
		text->append(buffer, bytes);
	const bool read_ok = !ferror(file);
	return fclose(file) == 0 && read_ok;
}

inline bool write_text_file(const char *path, const std::string &text)
{
	FILE *f = fopen(path, "wb");

	if (!f)
		return false;
	const bool wrote = fwrite(text.data(), 1, text.size(), f) == text.size();
	const bool closed = fclose(f) == 0;
	return wrote && closed;
}
