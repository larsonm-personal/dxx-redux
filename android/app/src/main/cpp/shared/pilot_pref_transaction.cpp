#include "pilot_pref_transaction.h"

#include "playsave_transaction.h"

#include <climits>
#include <filesystem>
#include <fstream>
#include <vector>

namespace
{
namespace fs = std::filesystem;
constexpr size_t max_file_size = 16u * 1024u * 1024u;
constexpr size_t max_total_size = 64u * 1024u * 1024u;

struct original_file {
	const char *path;
	fs::file_time_type modified;
	std::vector<char> bytes;
};

bool read_original(const char *path, original_file &original, size_t &total_size)
{
	std::error_code error;
	original.path = path;
	original.modified = fs::last_write_time(path, error);
	if (error)
		return false;
	const auto length = fs::file_size(path, error);
	if (error || length > max_file_size || length > max_total_size - total_size)
		return false;

	std::ifstream input(path, std::ios::binary);
	original.bytes.resize(static_cast<size_t>(length));
	if (!input || (length && !input.read(original.bytes.data(), static_cast<std::streamsize>(length))))
		return false;
	total_size += original.bytes.size();
	return true;
}

bool restore_originals(const std::vector<original_file> &originals, size_t count)
{
	bool restored = true;
	for (size_t i = 0; i < count; ++i) {
		const auto &original = originals[i];
		if (!playsave_atomic_replace_file(original.path, original.bytes.data(), original.bytes.size())) {
			restored = false;
			continue;
		}
		// Weapon order comes from the newest pilot, including after a failed edit
		std::error_code error;
		fs::last_write_time(original.path, original.modified, error);
		if (error)
			restored = false;
	}
	return restored;
}
} // namespace

extern "C" int pilot_pref_patch_transaction(
    const struct pilot_pref_patch_target *targets, size_t target_count)
{
	if ((!targets && target_count) || target_count > static_cast<size_t>(INT_MAX))
		return -1;

	std::vector<original_file> originals;
	originals.reserve(target_count);
	size_t total_size = 0;
	for (size_t i = 0; i < target_count; ++i) {
		if (!targets[i].path || !targets[i].patch) return -1;
		originals.emplace_back();
		if (!read_original(targets[i].path, originals.back(), total_size)) return -1;
	}

	for (size_t i = 0; i < target_count; ++i) {
		if (targets[i].patch(targets[i].path, targets[i].context) != 1)
			return restore_originals(originals, i + 1) ? -1 : -2;
	}
	return static_cast<int>(target_count);
}
