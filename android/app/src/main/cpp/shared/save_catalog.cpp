#include "save_catalog.hpp"

#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <algorithm>
#include <cerrno>
#include <string>
#include <vector>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include <memory>
#include "checkpoint_file.h"

extern "C" {
#include "android_save_format.h"
#include "android_save_meta.h"
#include "android_save_set.h"
}

namespace save_catalog
{

using nlohmann::json;

static void collect_save_paths(const std::string &directory, std::vector<std::string> &paths, int depth = 0)
{
	if (depth > 8 || directory.size() >= ANDROID_SAVE_META_PATH_LEN)
		return;

	checkpoint_file_recover_directory(directory.c_str());
	std::unique_ptr<DIR, decltype(&closedir)> dir(opendir(directory.c_str()), closedir);
	if (!dir)
		return;
	while (const auto *entry = readdir(dir.get())) {
		const auto *name = entry->d_name;
		if (!strcmp(name, ".") || !strcmp(name, ".."))
			continue;
		const std::string path = directory + "/" + name;
		if (path.size() >= ANDROID_SAVE_META_PATH_LEN)
			continue;
		struct stat st;
		if (stat(path.c_str(), &st) != 0)
			continue;
		if (S_ISDIR(st.st_mode))
			collect_save_paths(path, paths, depth + 1);
		else if (S_ISREG(st.st_mode) && android_save_set_parse_slot(name, nullptr) >= 0 &&
		         checkpoint_file_recover_save(path.c_str()))
			paths.emplace_back(path);
	}
}

static std::vector<std::string> all_save_paths(const char *files_dir)
{
	std::vector<std::string> paths;
	for (const char *game : { "d1x-redux", "d2x-redux" })
		collect_save_paths(std::string(files_dir) + "/" + game, paths);
	return paths;
}

static std::string sanitize_text(const char *text)
{
	std::string out;

	if (!text)
		return out;

	for (const unsigned char *p = reinterpret_cast<const unsigned char *>(text); *p; ++p) {
		unsigned char ch = *p;

		if (ch >= 32 && ch <= 126)
			out.push_back((char) ch);
		else if (ch == '\t' || ch == '\n' || ch == '\r')
			out.push_back(' ');
		else
			out.push_back('?');
	}
	while (!out.empty() && out.back() == ' ')
		out.pop_back();
	return out;
}

struct HeaderPreview {
	std::string description;
	std::string mission;
	int level_num = 0;
};

// Called after reading the version. Both current save layouts have a 100 x 50 RGB thumbnail
static bool read_save_header_preview(FILE *file, bool d1, bool swap, HeaderPreview &out)
{
	constexpr long thumbnail_bytes = 100L * 50 * 3;
	auto read = [&](void *buffer, size_t bytes) { return fread(buffer, 1, bytes, file) == bytes; };
	char description[21]{};
	char mission[129]{};
	// Skip the thumbnail and the between-levels flag
	if (!read(description, 20) || fseek(file, thumbnail_bytes + 4, SEEK_CUR) != 0 ||
	    !read(mission, 9))
		return false;
	const char *name = mission;
	if (mission[8] == 1) {
		if (!read(mission, 128) || mission[127])
			return false;
		if (const char *slash = strrchr(mission, '/'))
			name = slash + 1;
	} else {
		mission[8] = '\0';
	}
	uint32_t level;
	if (!read(&level, sizeof(level)))
		return false;
	out.description = sanitize_text(description);
	out.mission = sanitize_text(name);
	out.level_num = static_cast<int32_t>(swap ? __builtin_bswap32(level) : level);
	// D1's built-in mission has an empty filename
	return !out.mission.empty() || (d1 && !mission[0]);
}

static const char *save_kind_name(uint8_t save_kind)
{
	switch (save_kind) {
		case ANDROID_SAVE_META_KIND_AUTO_MINIMIZE:
			return "auto_minimize";
		case ANDROID_SAVE_META_KIND_AUTO_EXIT:
			return "auto_exit";
		case ANDROID_SAVE_META_KIND_AUTO_PROGRESS:
			return "auto_progress";
		case ANDROID_SAVE_META_KIND_AUTO_ABORT:
			return "auto_abort";
		case ANDROID_SAVE_META_KIND_AUTO_PERIODIC:
			return "auto_periodic";
		default:
			return "manual";
	}
}

static std::string callsign_from_path(const char *path)
{
	const char *slash;
	const char *dot;

	if (!path)
		return std::string();
	slash = strrchr(path, '/');
	path = slash ? slash + 1 : path;
	dot = strrchr(path, '.');
	if (!dot || dot == path)
		return std::string();
	return std::string(path, dot - path);
}

static bool is_sentinel_callsign(const std::string &callsign)
{
	return strcasecmp(callsign.c_str(), ANDROID_SAVE_SET_COOP_CALLSIGN) == 0;
}

static std::vector<std::string> split_path(const std::string &path)
{
	std::vector<std::string> out;
	size_t start = 0;

	while (start <= path.size()) {
		size_t slash = path.find('/', start);
		size_t end = slash == std::string::npos ? path.size() : slash;
		if (end > start)
			out.emplace_back(path.substr(start, end - start));
		if (slash == std::string::npos)
			break;
		start = slash + 1;
	}
	return out;
}

struct SavePath {
	std::string path;
	std::string relative;
	std::string game;
	std::string scope;
	std::string pilot;
	std::string mission;
	int slot;
	bool coop;
};

static SavePath describe_path(const char *files_dir, const std::string &path)
{
	SavePath file;
	file.path = path;
	file.relative = path.substr(strlen(files_dir) + 1);
	int coop;
	file.slot = android_save_set_parse_slot(path.c_str(), &coop);
	file.coop = coop != 0;
	const auto parts = split_path(file.relative);
	if (!parts.empty()) {
		if (parts[0] == "d1x-redux")
			file.game = "d1";
		else if (parts[0] == "d2x-redux")
			file.game = "d2";
	}
	if (parts.size() >= 6 && parts[1] == "Players" && parts[2] == "save_sets") {
		if (parts.size() >= 7 && parts[3] == "single") {
			file.scope = "single";
			file.pilot = parts[4];
			file.mission = parts[5];
		} else if (parts[3] == "coop") {
			file.scope = "coop";
			file.pilot = ANDROID_SAVE_SET_COOP_CALLSIGN;
			file.mission = parts[4];
		}
	}
	if (file.pilot.empty())
		file.pilot = callsign_from_path(path.c_str());
	return file;
}

struct SaveStatus {
	const char *metadata_error;
	const char *header_error;
	bool game_available = false;
};

static SaveStatus read_save(const SavePath &file, android_save_meta_disk &meta,
                            GameData games, HeaderPreview *preview = nullptr)
{
	std::unique_ptr<FILE, decltype(&fclose)> stream(fopen(file.path.c_str(), "rb"), fclose);
	if (!stream)
		return { "open_failed", "open_failed" };

	// Metadata and game saves have independent versions. Check both on the same file
	const char *meta_error = android_save_meta_read_file_error(stream.get(), &meta);
	int swap;
	const int version = android_save_read_version(stream.get(), &swap);
	const bool d1 = file.game == "d1";
	if (!version || (!d1 && file.game != "d2"))
		return { meta_error, "legacy_save_header_invalid" };
	if (!android_save_engine_version_supported(version, d1))
		return { meta_error, "incompatible_save_version" };
	if (meta_error && preview && !read_save_header_preview(stream.get(), d1, swap, *preview))
		return { meta_error, "legacy_save_header_invalid" };
	if (d1)
		return { meta_error, nullptr, games.d1 };
	return { meta_error, nullptr, version == ANDROID_D1_IN_D2_SAVE_VERSION ? games.d1_in_d2 : games.d2 };
}

static struct stat file_status(const char *path)
{
	struct stat info{};
	if (stat(path, &info) != 0)
		return {};
	return info;
}

static bool text_identity_matches(const std::string &path_value,
                                  const char *meta_value,
                                  const char *fallback)
{
	char normalized[32];
	std::string metadata = sanitize_text(meta_value);

	if (path_value.empty())
		return false;
	android_save_set_sanitize_component(normalized, sizeof(normalized),
	                                    metadata.c_str(), fallback);
	return strcasecmp(path_value.c_str(), normalized) == 0;
}

static bool save_kind_matches_slot(uint8_t save_kind, int slot)
{
	switch (save_kind) {
		case ANDROID_SAVE_META_KIND_AUTO_PERIODIC:
			return slot == ANDROID_SAVE_META_SLOT_AUTO_PERIODIC_A ||
			       slot == ANDROID_SAVE_META_SLOT_AUTO_PERIODIC_B;
		case ANDROID_SAVE_META_KIND_AUTO_ABORT:
			return slot == ANDROID_SAVE_META_SLOT_AUTO_ABORT;
		case ANDROID_SAVE_META_KIND_AUTO_PROGRESS:
			return slot == ANDROID_SAVE_META_SLOT_AUTO_PROGRESS;
		case ANDROID_SAVE_META_KIND_AUTO_EXIT:
			return slot == ANDROID_SAVE_META_SLOT_AUTO_EXIT;
		case ANDROID_SAVE_META_KIND_AUTO_MINIMIZE:
			return slot == ANDROID_SAVE_META_SLOT_AUTO_MINIMIZE;
		default:
			return slot >= 0;
	}
}

static const char *save_metadata_path_identity_error(const SavePath &file,
                                                     const android_save_meta_disk &meta)
{
	const bool d1 = meta.game_id == ANDROID_SAVE_META_GAME_D1;
	if (file.game != (d1 ? "d1" : "d2") ||
	    file.relative.find(d1 ? "/d2x-redux/" : "/d1x-redux/") != std::string::npos)
		return "metadata_game_path_mismatch";
	if ((file.scope == "single" && file.coop) || (file.scope == "coop" && !file.coop))
		return "metadata_scope_extension_mismatch";
	if (!save_kind_matches_slot(meta.save_kind, file.slot))
		return "metadata_save_kind_slot_mismatch";
	if (!file.coop && !file.pilot.empty() && !text_identity_matches(file.pilot, meta.callsign, "player"))
		return "metadata_pilot_path_mismatch";
	if (!file.mission.empty() && !text_identity_matches(file.mission, meta.mission_name, ANDROID_SAVE_SET_DEFAULT_MISSION))
		return "metadata_mission_path_mismatch";
	return nullptr;
}

static const char *load_error(const SavePath &file, const android_save_meta_disk &meta, bool coop)
{
	if (const auto error = save_metadata_path_identity_error(file, meta))
		return error;
	if (file.coop != coop)
		return "not_loadable_from_launcher";
	if (!coop) {
		auto callsign = sanitize_text(meta.callsign);
		if (callsign.empty())
			callsign = callsign_from_path(file.path.c_str());
		if (callsign.empty() || is_sentinel_callsign(callsign))
			return "not_loadable_from_launcher";
	}
	return nullptr;
}

struct Candidate {
	SavePath file;
	android_save_meta_disk meta;
};

// A single save can win more than one category. Retain one copy of its thumbnail
using Choice = std::shared_ptr<const Candidate>;

static Choice read_candidate(SavePath file, bool coop, GameData games)
{
	if (file.coop != coop)
		return {};
	auto candidate = std::make_shared<Candidate>();
	auto &meta = candidate->meta;
	const auto status = read_save(file, meta, games);
	if (status.metadata_error || status.header_error || !status.game_available || load_error(file, meta, coop))
		return {};
	if (!meta.wall_clock_unix_seconds)
		meta.wall_clock_unix_seconds = file_status(file.path.c_str()).st_mtime;
	candidate->file = std::move(file);
	return candidate;
}

static bool is_newer(const Candidate &save, const Candidate &best)
{
	return android_save_meta_is_newer(save.file.path.c_str(), &save.meta, best.file.path.c_str(), &best.meta);
}

static bool higher_progress(const Candidate &save, const Candidate &best)
{
	if (save.meta.level_num != best.meta.level_num)
		return save.meta.level_num > best.meta.level_num;
	if (save.meta.total_seconds != best.meta.total_seconds)
		return save.meta.total_seconds > best.meta.total_seconds;
	if (save.meta.level_seconds != best.meta.level_seconds)
		return save.meta.level_seconds > best.meta.level_seconds;
	return is_newer(save, best);
}

static void keep_newest(Choice &best, const Choice &save)
{
	if (!best || is_newer(*save, *best))
		best = save;
}

static json save_summary(const SavePath &file, const android_save_meta_disk *meta, uint64_t modified = 0,
                         const HeaderPreview *preview = nullptr)
{
	json out;
	const auto name = callsign_from_path(file.path.c_str());
	const auto callsign = meta ? sanitize_text(meta->callsign) : name;
	out["path"] = file.path;
	out["relative_path"] = file.relative;
	out["game"] = file.game.empty() ? "unknown" : file.game;
	out["save_kind"] = meta ? save_kind_name(meta->save_kind) : "unknown";
	out["save_time_unix_seconds"] = meta && meta->wall_clock_unix_seconds ? meta->wall_clock_unix_seconds : modified;
	out["callsign"] = callsign.empty() ? name : callsign;
	out["description"] = meta ? sanitize_text(meta->description) : name;
	out["mission_name"] = meta ? sanitize_text(meta->mission_name) : file.mission;
	out["level_num"] = meta ? meta->level_num : 0;
	out["level_name"] = meta ? sanitize_text(meta->level_name) : "";
	out["level_seconds"] = meta ? meta->level_seconds : 0;
	out["total_seconds"] = meta ? meta->total_seconds : 0;
	out["difficulty_changed"] = meta && meta->difficulty_changed != 0;
	out["difficulty_min"] = meta ? meta->difficulty_min : 0;
	out["difficulty_max"] = meta ? meta->difficulty_max : 0;
	out["music_type"] = meta ? meta->music_type : 2;
	out["slot"] = file.slot;
	out["has_thumbnail"] = meta && meta->thumbnail_format == ANDROID_SAVE_META_THUMB_RGB6;
	out["thumbnail_width"] = meta ? meta->thumbnail_width : 0;
	out["thumbnail_height"] = meta ? meta->thumbnail_height : 0;
	out["metadata_backed"] = meta != nullptr;
	if (preview) {
		if (!preview->description.empty())
			out["description"] = preview->description;
		out["level_num"] = preview->level_num;
	}
	return out;
}

json resume_options(const char *files_dir, GameData games)
{
	Choice latest, progress, last_exit, last_abort, minimize;
	const auto paths = all_save_paths(files_dir);
	if (paths.empty())
		return nullptr;
	for (const auto &path : paths) {
		const auto save = read_candidate(describe_path(files_dir, path), false, games);
		if (!save)
			continue;
		keep_newest(latest, save);
		switch (save->meta.save_kind) {
			case ANDROID_SAVE_META_KIND_AUTO_PROGRESS:
				if (!progress || higher_progress(*save, *progress))
					progress = save;
				break;
			case ANDROID_SAVE_META_KIND_AUTO_EXIT:
				keep_newest(last_exit, save);
				break;
			case ANDROID_SAVE_META_KIND_AUTO_ABORT:
				keep_newest(last_abort, save);
				break;
			case ANDROID_SAVE_META_KIND_AUTO_MINIMIZE:
				keep_newest(minimize, save);
				break;
		}
	}

	json result = json::object();
	auto add = [&](const char *name, const Choice &save) {
		if (save)
			result[name] = save_summary(save->file, &save->meta);
	};
	add("latest_overall", latest);
	add("highest_progress", progress);
	add("last_exit", last_exit);
	add("last_abort", last_abort);
	add("last_minimize", minimize);
	return result;
}

static json save_explorer_slot_json(SavePath file, GameData games)
{
	const auto path = file.path.c_str();
	const auto info = file_status(path);
	android_save_meta_disk meta;
	HeaderPreview preview;
	const auto status = read_save(file, meta, games, &preview);
	const bool meta_valid = !status.metadata_error;
	const char *error = status.header_error;
	if (!error && meta_valid)
		error = load_error(file, meta, false);
	if (file.scope.empty())
		file.scope = file.coop ? "coop" : "single";
	if (file.mission.empty())
		file.mission = meta_valid ? sanitize_text(meta.mission_name) : preview.mission;
	if (file.pilot.empty() && meta_valid)
		file.pilot = sanitize_text(meta.callsign);

	const bool legacy_loadable = !meta_valid && !error && file.scope == "single" && !file.coop &&
	                             !file.game.empty() && !file.pilot.empty() && !is_sentinel_callsign(file.pilot);
	const bool loadable = meta_valid ? !error : legacy_loadable;
	json out = save_summary(file, meta_valid ? &meta : nullptr, info.st_mtime, legacy_loadable ? &preview : nullptr);
	out["scope"] = file.scope;
	out["pilot"] = file.pilot;
	out["mission_key"] = file.mission;
	out["save_kind_priority"] = meta_valid ? android_save_meta_kind_priority(meta.save_kind) : 0;
	out["loadable"] = loadable && status.game_available;
	out["orphan"] = !meta_valid || !loadable;
	out["orphan_reason"] = error ? error : (meta_valid ? "" : status.metadata_error);
	out["size_bytes"] = info.st_size;
	out["modified_unix_seconds"] = info.st_mtime;
	return out;
}

json list_slots(const char *files_dir, GameData games)
{
	json result;
	result["slots"] = json::array();
	auto &slots = result["slots"];
	for (const auto &path : all_save_paths(files_dir))
		slots.push_back(save_explorer_slot_json(describe_path(files_dir, path), games));
	std::sort(slots.begin(), slots.end(), [](const json &a, const json &b) {
		const auto &a_time = a.at("save_time_unix_seconds");
		const auto &b_time = b.at("save_time_unix_seconds");
		if (a_time != b_time)
			return a_time > b_time;
		return a.at("relative_path") < b.at("relative_path");
	});
	return result;
}

static bool last_save_set_matches(const std::string &path, const SavePath &file)
{
	char value[128];
	FILE *record = fopen(path.c_str(), "rb");
	if (!record)
		return false;
	const size_t length = fread(value, 1, sizeof(value) - 1, record);
	const bool complete = !ferror(record) && feof(record);
	fclose(record);
	if (!complete)
		return false;
	value[length] = '\0';

	// The engine writes the original names. Only the directory components are normalized
	char *mission = strchr(value, '\n');
	if (!mission || mission == value)
		return false;
	*mission++ = '\0';
	char *end = strchr(mission, '\n');
	if (!end || end == mission || end[1])
		return false;
	*end = '\0';
	return text_identity_matches(file.mission, mission, ANDROID_SAVE_SET_DEFAULT_MISSION) &&
	       (file.scope == "coop" || text_identity_matches(file.pilot, value, "player"));
}

static bool publish_last_save_set(const std::string &path, const Choice &fallback)
{
	if (!fallback)
		return unlink(path.c_str()) == 0 || errno == ENOENT;
	auto pilot = sanitize_text(fallback->meta.callsign);
	auto mission = sanitize_text(fallback->meta.mission_name);
	if (pilot.empty())
		pilot = fallback->file.pilot;
	if (mission.empty())
		mission = fallback->file.mission;
	const std::string temporary = path + ".tmp";
	const std::string contents = pilot + "\n" + mission + "\n";
	FILE *file = fopen(temporary.c_str(), "wb");
	if (!file)
		return false;
	const bool written = fwrite(contents.data(), 1, contents.size(), file) == contents.size() &&
	                     fflush(file) == 0 && fsync(fileno(file)) == 0;
	if (fclose(file) != 0 || !written || rename(temporary.c_str(), path.c_str()) != 0) {
		unlink(temporary.c_str());
		return false;
	}
	return true;
}

static bool repair_deleted_save_set(const char *files_dir, const SavePath &deleted)
{
	if (deleted.game.empty() || deleted.scope.empty())
		return true;
	const auto directory = deleted.path.substr(0, deleted.path.rfind('/'));
	std::vector<std::string> paths;
	collect_save_paths(directory, paths);
	if (!paths.empty())
		return true;
	// A set with no remaining slots can still contain pair locks or co-op history
	if (rmdir(directory.c_str()) != 0 && errno != ENOENT && errno != ENOTEMPTY && errno != EEXIST)
		return false;

	const auto root = std::string(files_dir) + "/" + deleted.game + "x-redux/" ANDROID_SAVE_SET_ROOT_PLAYERS;
	const auto last = root + "/last_" + deleted.scope + ".txt";
	if (!last_save_set_matches(last, deleted))
		return true;

	collect_save_paths(root + "/" + deleted.scope, paths);
	Choice fallback;
	for (const auto &path : paths) {
		auto file = describe_path(files_dir, path);
		if (file.scope != deleted.scope)
			continue;
		// Pointer repair is independent of the active file set
		if (const auto save = read_candidate(std::move(file), deleted.scope == "coop", {}))
			keep_newest(fallback, save);
	}
	return publish_last_save_set(last, fallback);
}

static bool path_is_under_game_root(const char *files_dir, const char *path)
{
	char prefix[ANDROID_SAVE_META_PATH_LEN];
	int wrote;
	size_t prefix_len;

	if (!files_dir || !path)
		return false;
	for (const char *root : { "d1x-redux", "d2x-redux" }) {
		wrote = snprintf(prefix, sizeof(prefix), "%s/%s/", files_dir, root);
		if (wrote <= 0 || wrote >= (int) sizeof(prefix))
			continue;
		prefix_len = strlen(prefix);
		if (strncmp(path, prefix, prefix_len) == 0)
			return true;
	}
	return false;
}

json delete_slot(const char *files_dir, const char *path,
                 int64_t expected_timestamp, int expected_slot)
{
	if (!files_dir || !path)
		return { { "deleted", false }, { "reason", "missing_path" } };
	if (!path_is_under_game_root(files_dir, path))
		return { { "deleted", false }, { "reason", "outside_game_roots" } };
	const auto file = describe_path(files_dir, path);
	if (file.slot < 0 || (expected_slot >= 0 && file.slot != expected_slot))
		return { { "deleted", false }, { "reason", "slot_changed" } };

	android_save_meta_disk meta;
	const uint64_t timestamp = android_save_meta_read_path(path, &meta) && meta.wall_clock_unix_seconds
	                               ? meta.wall_clock_unix_seconds
	                               : file_status(path).st_mtime;
	if (expected_timestamp > 0 && timestamp != static_cast<uint64_t>(expected_timestamp))
		return { { "deleted", false }, { "reason", "timestamp_changed" } };
	if (unlink(path) != 0)
		return { { "deleted", false }, { "reason", errno == ENOENT ? "already_deleted" : "delete_failed" } };
	const bool repaired = repair_deleted_save_set(files_dir, file);
	return { { "deleted", true }, { "reason", repaired ? "" : "save_set_cleanup_failed" } };
}

} // namespace save_catalog
