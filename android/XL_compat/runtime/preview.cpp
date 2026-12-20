// Detected XL requirements and runtime integration; developer previews remain explicit
#include "preview.h"
#ifdef __ANDROID__
extern "C" {
#include "android_loading_progress.h"
#include "android_lifecycle_diagnostics.h"
#include "android_profile.h"
#include "android_log.h"
#include "android_mission_assets.h"
}
#endif
#include "slow_motion_runtime.h"
#include "mission_progress.h"
#include "../door_obstruction.h"
#include "particle_world.h"
#include "geometry.h"
#include "../producer_layout.h"
#include "../sentinel_powerup.h"
#include "projectile.h"
#include "object_birth.h"
#include "explosion_motion.h"
#include "camera_controller.h"
#include "camera_collision.h"
#include "camera_flash.h"
#include "camera_renderer.h"
#include "speed_boost.h"
#include "spawn_points.h"
#include "fluids.h"
#include "fog.h"
#include "../fog.h"
#include "blocked.h"
#include "repair.h"
#include "doorway.h"
#include "changing_light.h"
#include "flicker.h"
#include "level_messages.h"
#include "named_audio.h"
#include "ambient_objects.h"
#include "particle_objects.h"
#include "particle_renderer.h"
#include "particle_resources.h"
#include "../particle_render.h"
#include "lightning_objects.h"
#include "skybox_collision.h"
#include "skybox_render.h"
#include "../skybox_render.h"
#include "transparency_scene.h"
#include "static_explosion_runtime.h"
#include "reactor_countdown.h"
#include "seismic_gameplay.h"
#include "robot_disarm.h"
#include "object_trigger.h"
#include "robot_generator.h"
#include "boss_spawn.h"
#include "equipment.h"
#include "doors.h"
#include "no_damage_test_binding.h"
#include "resource_validation.h"
#include "pog_resources.h"
#include "light_sources.h"
#include "companion_resources.h"
#include "../probe.h"
#include "../lighting.h"
#include "../admission.h"
#include "../texture_change.h"
#include "texture_brightness.h"
#include <cstring>
#include <cstdlib>
#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif
#include <fstream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <algorithm>
#include <limits>
#include <cmath>
#include <sstream>
#include <iomanip>
#include <cctype>
#include "asset_dependencies.h"
#include "level_requirements.h"
#include "target_sources.h"
#include "../static_explosion.h"
extern "C" {
#include "3d.h"
#include "mission_prepare.h"
#include "inferno.h"
#include "segment.h"
#include "gameseg.h"
#include "wall.h"
#include "cntrlcen.h"
#include "object.h"
#include "robot.h"
#include "render.h"
#include "lighting.h"
#include "player.h"
#include "playsave.h"
#include "weapon.h"
#include "laser.h"
#include "vclip.h"
#include "powerup.h"
#include "rle.h"
#include "rng_shared.h"
#include "args.h"
#include "console.h"
#include "mission.h"
#include "physfsx.h"
#include "strutil.h"
#include "gameseq.h"
#include "game.h"
#include "switch.h"
#include "textures.h"
#include "gameseg.h"
#include "fvi.h"
#include "dxxerror.h"
#include "digi.h"
#include "sounds.h"
#include "bm.h"
#include <physfs.h>
int xl_stock_load_level(const char *filename);
int xl_stock_wall_is_doorway(segment *seg, int side);
extern fix flash_scale, Seismic_tremor_magnitude;
extern int Do_dynamic_light;
}

namespace
{
#ifdef __ANDROID__
class LevelPreparationProgress
{
	const char *phase;
	bool owns_display;
	long long started;

  public:
	LevelPreparationProgress(const char *phase, bool interactive) : phase(phase), owns_display(interactive && !android_loading_progress_is_active()), started(android_profile_monotonic_us())
	{
		if (owns_display) {
			android_loading_progress_begin(phase, 0);
			android_loading_progress_update(phase, 0, 0);
		}
	}
	~LevelPreparationProgress()
	{
		if (owns_display) android_loading_progress_end();
		debug_log_force(DLOG_PROFILING, "XL %s took %lld us", phase, android_profile_monotonic_us() - started);
	}
};
#endif
std::unique_ptr<xl_compat::Inventory> source;
const xl_compat::Inventory *explicit_geometry = nullptr;
std::unique_ptr<xl_compat::ClassicAmbientLighting> classic_ambient;
std::vector<xl_compat::Rgb> classic_colors;
std::vector<xl_compat::Rgb> rebuilt_ambient;
#ifdef DXX_XL_DESCRIPTOR_TEST
std::unique_ptr<xl_compat::Inventory> no_damage_test_source;
#endif
bool water_test_profile = false;
bool classic_light_test_profile = false;
uint64_t vertex_calls = 0;
uint64_t corona_draws = 0;
uint64_t corona_textured_draws = 0;
uint64_t water_draws = 0, water_depth_failures = 0;
uint64_t corona_depth_failures = 0;
uint64_t corona_classic_requested_draws = 0;
float face_alpha = -1;
bool face_additive = false;
bool face_water_material = false;
std::vector<xl_compat::Rgb> room_ambient;
const xl_compat::Rgb *face_ambient = nullptr;
std::vector<xl_compat::DynamicVertexLight> dynamic_vertices;
std::vector<float> brightness;
unsigned unresolved_emitters = 0;
struct MuzzleLight {
	vms_vector position;
	fix intensity;
};
std::vector<MuzzleLight> muzzle_lights;
vms_vector player_thrust{};
std::string pending_level;
int loading_object_capacity = 0;
bool loading_wide_walls = false;
bool loading_extended_triggers = false;
bool admitted_pilot = false, completed_pilot = false, admitted_water_arena = false;
std::string rejection;
std::array<bool, DXX_XL_MAX_TRIGGERS> activated_triggers{};
// Game and metadata workers may share a PhysFS write directory.
const char *translated_path()
{
#ifdef _WIN32
	const auto pid = _getpid();
#else
	const auto pid = getpid();
#endif
	static const auto path = "xl_preview_cache/pilot-" + std::to_string(pid) + ".rl2";
	return path.c_str();
}

struct TranslationFile {
	bool created = false;
	~TranslationFile()
	{
		if (created) PHYSFS_delete(translated_path());
	}
};
// XL palette.h uses 31; stock GR_FADE_LEVELS is 34 and cannot be reused
constexpr int xl_fade_levels = 31;
constexpr int colored_wall_default_transparency = (5 * xl_fade_levels + 5) / 10;
int active_cloak_wall = -1, drawn_cloak_wall = -1, drawn_cloak_value = 0;
int flat_wall_palette = -1;
uint64_t cloak_draws = 0;
float drawn_cloak_alpha = 0;
bool missile_light(unsigned id)
{
	// Pinned XL CObject::InitTables and include/laser.h, including robot IDs
	// Mines and smart children are deliberately not missiles
	constexpr unsigned ids[] = { 8, 15, 17, 18, 21, 22, 28, 36, 37, 39, 40, 50, 54, 55, 57, 58, 59, 61, 62 };
	return std::find(std::begin(ids), std::end(ids), id) != std::end(ids);
}
xl_compat::Rgb animation_frame_color(bitmap_index index)
{
	if (index.index >= Num_bitmap_files) throw std::runtime_error("XL animation bitmap ID invalid");
	PIGGY_PAGE_IN(index);
	const auto &bitmap = GameBitmaps[index.index];
	if (bitmap.bm_type == BM_RGBA) {
		unsigned char rgb[3];
		if (!xl_pog_average_rgb(index.index, rgb)) throw std::runtime_error("XL animation bitmap has no owned average");
		// Pinned CBitmap::GetAvgColor uses the retained true-color image average
		return { rgb[0] / 255.0f, rgb[1] / 255.0f, rgb[2] / 255.0f };
	}
	if (!bitmap.bm_data || bitmap.bm_type != BM_LINEAR || bitmap.bm_w <= 0 || bitmap.bm_h <= 0)
		throw std::runtime_error("XL animation bitmap unavailable");
	unsigned average = bitmap.avg_color;
	if (!average) {
		// XL AvgColorIndex ignores black and both transparency indices
		std::int64_t sum[3] = {}, count = 0;
		std::vector<ubyte> row(bitmap.bm_w);
		const bool compressed = (bitmap.bm_flags & BM_FLAG_RLE) != 0;
		const int row_bytes = bitmap.bm_flags & BM_FLAG_RLE_BIG ? 2 : 1;
		const ubyte *encoded = compressed ? bitmap.bm_data + 4 + bitmap.bm_h * row_bytes : nullptr;
		for (int y = 0; y < bitmap.bm_h; ++y) {
			const ubyte *pixels = bitmap.bm_data + y * bitmap.bm_rowsize;
			if (compressed) {
				gr_rle_expand_scanline(row.data(), const_cast<ubyte *>(encoded), 0, bitmap.bm_w - 1);
				const auto *size = bitmap.bm_data + 4 + y * row_bytes;
				encoded += size[0] + (row_bytes == 2 ? unsigned(size[1]) * 256 : 0);
				pixels = row.data();
			}
			for (int x = 0; x < bitmap.bm_w; ++x) {
				const unsigned c = pixels[x];
				if (!c || c == 254 || c == 255) continue;
				for (unsigned channel = 0; channel < 3; ++channel) sum[channel] += gr_palette[c * 3 + channel];
				++count;
			}
		}
		if (count) {
			int best = (std::numeric_limits<int>::max)();
			// XL ClosestColor includes index 254; stock excludes it
			for (unsigned i = 0; i < 255; ++i) {
				int distance = 0;
				for (unsigned c = 0; c < 3; ++c) {
					const int delta = int(sum[c] / count) - gr_palette[i * 3 + c];
					distance += delta * delta;
				}
				if (distance < best) {
					best = distance;
					average = i;
				}
			}
		}
	}
	return { gr_palette[average * 3] / 255.0f, gr_palette[average * 3 + 1] / 255.0f, gr_palette[average * 3 + 2] / 255.0f };
}
const char *option(const char *name)
{
	for (int i = 1; i < Num_args; ++i)
		if (!std::strcmp(Args[i], name)) return i + 1 < Num_args ? Args[i + 1] : "";
	return nullptr;
}

std::unique_ptr<PHYSFS_file, decltype(&PHYSFS_close)> open_extended_level(const char *filename)
{
	std::string path = filename;
	if (!PHYSFSX_exists(path.c_str(), 1)) path = std::string(MISSION_DIR) + filename;
	std::unique_ptr<PHYSFS_file, decltype(&PHYSFS_close)> input(PHYSFSX_openReadBuffered(path.c_str()), PHYSFS_close);
	if (!input) throw std::runtime_error("level file is missing: " + std::string(filename));
	unsigned char header[8];
	if (PHYSFS_read(input.get(), header, 1, 8) != 8) throw std::runtime_error("level header is truncated");
	const uint32_t version = uint32_t(header[4]) | uint32_t(header[5]) << 8 | uint32_t(header[6]) << 16 | uint32_t(header[7]) << 24;
	if (std::memcmp(header, "LVLP", 4) || version <= 8) input.reset();
	return input;
}

xl_compat::Bytes read_extended_level(const char *filename)
{
	auto input = open_extended_level(filename);
	if (!input) return {};
	const auto size = PHYSFS_fileLength(input.get());
	if (size < 8 || size > 64 * 1024 * 1024) throw std::runtime_error("XL level exceeds the supported 64 MiB limit");
	xl_compat::Bytes bytes(static_cast<std::size_t>(size));
	PHYSFS_seek(input.get(), 0);
	if (PHYSFS_read(input.get(), bytes.data(), 1, PHYSFS_uint32(bytes.size())) != size) throw std::runtime_error("XL level read failed");
	return bytes;
}

static bool legacy_water_with_actors_layout(const xl_compat::Inventory &level)
{
	return level.level_version == 19 && level.game_version == 40;
}

// Pre-split geometry upgrades legacy type 7 to an ordinary function plus water.
bool water_profile(const xl_compat::Bytes &bytes, bool multiplayer, bool water_enabled)
{
	const auto level = xl_compat::inspect_mission_level(bytes);
	const bool water = std::any_of(level.segments.begin(), level.segments.end(), [&](const xl_compat::Segment &segment) {
		return (xl_compat::segment_property_bits(level.level_version, segment) & xl_compat::segment_water) != 0;
	});
	if (!water) return false;
	const bool with_actors = legacy_water_with_actors_layout(level);
	if (multiplayer) throw std::runtime_error("water physics multiplayer synchronization is unqualified");
	if (level.level_version < 21 && !with_actors && xl_compat::legacy_water_has_actors(level))
		throw std::runtime_error("water with robots: AI combat and robot generation in fluids remain unqualified");
	if (level.level_version < 21 && !water_enabled && !xl_compat::default_legacy_water_profile(level))
		throw std::runtime_error("water physics: the experimental fluid profile is not enabled; Android and presentation qualification is incomplete");
	return true;
}

#ifdef __ANDROID__
struct PreparedTransition {
	std::string filename, mission_key;
	unsigned mission_generation;
	uint64_t context_generation;
	int ordinal;
	std::unique_ptr<XlPreparedResources> resources;

	bool matches(const char *level, int requested_ordinal) const
	{
		android_lifecycle_diagnostic_snapshot lifecycle;
		android_lifecycle_diagnostics_get_snapshot(&lifecycle);
		return ordinal == requested_ordinal && filename == level &&
		       mission_key == android_mission_assets_key() &&
		       mission_generation == android_mission_assets_generation() &&
		       context_generation == lifecycle.context_generation;
	}
};
#endif

struct LevelTranslation {
	xl_compat::Bytes bytes;
	bool multiplayer, water_enabled, arena;
	xl_compat::GameplayProbe probe;
#ifdef __ANDROID__
	std::unique_ptr<PreparedTransition> transition{};
#endif
};
std::unique_ptr<LevelTranslation> preflight_translation;
#ifdef __ANDROID__
bool briefing_progress_owned = false;
#endif

std::unique_ptr<LevelTranslation> translate_level(xl_compat::Bytes bytes, bool multiplayer)
{
	const bool water_enabled = option("-xl-water-physics") || water_test_profile;
	auto cached = std::move(preflight_translation);
	if (cached && cached->multiplayer == multiplayer && cached->water_enabled == water_enabled && cached->bytes == bytes)
		return cached;
	cached.reset();
	const bool arena = water_profile(bytes, multiplayer, water_enabled);
	auto probe = xl_compat::prepare_source_runtime_probe(bytes, arena, !multiplayer);
	return std::unique_ptr<LevelTranslation>(new LevelTranslation{ std::move(bytes), multiplayer, water_enabled, arena, std::move(probe) });
}

void validate_mission_context()
{
	if (const char *reason = xl_resource_base_rejection(); *reason)
		throw std::runtime_error(reason);
}

bool mission_has_companion(const char *extension)
{
	auto exists = [&](const char *level) {
		std::string name = level;
		const auto dot = name.find_last_of('.');
		if (dot != std::string::npos) name.resize(dot);
		name += extension;
		// Use the same mounted lookup as the native level companion loaders
		return PHYSFSX_exists(name.c_str(), 1) != 0;
	};
	for (int i = 0; i < Last_level; ++i)
		if (exists(Level_names[i])) return true;
	for (int i = 0; i < -Last_secret_level; ++i)
		if (exists(Secret_level_names[i])) return true;
	return false;
}

void collect_dependencies(const xl_compat::Inventory &level, bool multiplayer, bool water_pilot,
                          xl_assets::ObjectDependencies &graph, bool incoming)
{
	graph.xl_boss_spawning = level.level_version > 8;
	const bool classic = level.level_version <= 8 && !multiplayer && !xl_compat::classic_effect_layout(level);
	graph.xl_time_equipment = level.level_version > 8;
	const int robot_count = incoming ? graph.robot_count : N_robot_types;
	const int clip_count = incoming ? graph.clip_count : Num_vclips;
	const auto *clips = incoming ? graph.clip_data : Vclip;
	const int reactor_count = incoming ? graph.reactor_count : Num_reactors;
	const int player_model = incoming ? graph.player_model : Player_ship->model_num;
	const int model_count = incoming ? graph.model_count : N_polygon_models;
	const auto *model_names = incoming ? graph.model_names : Pof_names;
	const auto *weapons = incoming ? graph.weapon_data : Weapon_info;
	// Weapons can be collected or restored even when not placed as weapon objects
	for (const auto id : Primary_weapon_to_weapon_info) graph.weapon(id);
	for (const auto id : Secondary_weapon_to_weapon_info) graph.weapon(id);
	for (int id = LASER_ID_L1; id <= LASER_ID_L4; ++id) graph.weapon(id);
	graph.weapon(LASER_ID_L5);
	graph.weapon(LASER_ID_L6);
	graph.weapon(FLARE_ID);
	// Both reactor death and authored countdowns consume these ordinary samples
	for (int id = SOUND_COUNTDOWN_0_SECS; id < SOUND_COUNTDOWN_0_SECS + 10; ++id) graph.sound(id);
	for (int id : { SOUND_COUNTDOWN_13_SECS, SOUND_COUNTDOWN_29_SECS, SOUND_CONTROL_CENTER_WARNING_SIREN, SOUND_MINE_BLEW_UP }) graph.sound(id);
	if (water_pilot) {
		graph.sound(SOUND_SHIP_IN_WATER);
		graph.sound(SOUND_SHIP_IN_WATERFALL);
	}
	if (std::any_of(level.triggers.begin(), level.triggers.end(), [](const xl_compat::Trigger &trigger) { return trigger.type == 14; })) {
		graph.sound(SOUND_SECRET_EXIT);
		graph.clip(VCLIP_PLAYER_APPEARANCE);
	}
	for (const auto &entry : level.object_trigger_records) {
		if (entry.object < 0) continue;
		if (entry.action.type == 26) {
			const auto &owner = level.objects.at(entry.object);
			if (owner.type == OBJ_POWERUP && !(entry.action.flags & 128)) continue;
			if (owner.type != OBJ_ROBOT || owner.id < 0 || owner.id >= robot_count || !graph.robot_data[owner.id].boss_flag)
				throw std::runtime_error("spawn-bot action requires a robot boss owner: object " + std::to_string(entry.object) + ", robot definition " + std::to_string(owner.id));
			graph.robot(owner.id);
			bool arbitrary = entry.action.targets.empty() || entry.action.targets[0][0] < 0;
			if (!arbitrary) {
				const auto producers = xl_compat::producer_layout(level);
				const auto &row = level.matcens.at(producers.robot_index.at(entry.action.targets[0][0]));
				// Even with implicit candidates, a fresh empty producer selects arbitrarily
				// until its normal handler has initialized the third selection word
				arbitrary = !row[0] && !row[1];
			}
			if (arbitrary) {
				int eligible = 0;
				for (int id = 0; id < robot_count; ++id) {
					const auto &robot = graph.robot_data[id];
					if (!robot.boss_flag && !robot.companion && robot.score_value >= 700) {
						graph.robot(id);
						++eligible;
					}
				}
				if (!eligible) throw std::runtime_error("spawn-bot action has no eligible arbitrary robot definitions");
			}
			graph.clip(VCLIP_MORPHING_ROBOT);
		}
	}
	// Surplus singleplayer starts have bounded transient ownership until cleanup
	const auto player_starts = std::count_if(level.objects.begin(), level.objects.end(), [](const auto &object) {
		return object.type == OBJ_PLAYER || object.type == OBJ_GHOST;
	});
	xl_assets::asset_require(player_starts <= (multiplayer ? MAX_PLAYERS : XL_SINGLEPLAYER_START_LIMIT), "player starts exceed qualified runtime capacity");
	if (player_starts > MAX_PLAYERS)
		xl_assets::asset_require(!level.objects.empty() && (level.objects[0].type == OBJ_PLAYER || level.objects[0].type == OBJ_GHOST),
		                         "extended player starts require player object zero");
	for (std::size_t i = 0; i < level.objects.size(); ++i) {
		const auto &obj = level.objects[i];
		// Cooperative starts are removed by singleplayer initialization
		if (obj.type == OBJ_NONE || obj.type == OBJ_COOP) continue;
		try {
			if (obj.type == OBJ_ROBOT) {
				graph.robot_behavior(obj.id, obj.control_data.empty() ? 0 : obj.control_data[0], level.level_version >= 21,
				                     classic && obj.control == CT_AI && obj.render == RT_POLYOBJ);
				if (!obj.control_data.empty() && obj.control_data[0] == 135 && !graph.robot_data[obj.id].attack_type)
					xl_assets::asset_require(obj.movement_data.empty() || (obj.movement_data.size() >= 3 &&
					                                                       !obj.movement_data[0] && !obj.movement_data[1] && !obj.movement_data[2]),
					                         "static robot with authored velocity requires source qualification");
				// The native collision handler only spawns robots for D2
				// profiles. Those share the standard eight spawn tables.
				const int boss = graph.robot_data[obj.id].boss_flag;
				if (boss && (!classic || boss >= 21)) {
					const bool authored_spawn = std::any_of(level.object_trigger_records.begin(), level.object_trigger_records.end(), [&](const xl_compat::ObjectTrigger &entry) { return entry.object == static_cast<int>(i) && entry.action.type == 26; });
					if (!authored_spawn)
						for (int index = 0, id; (id = xl_boss_spawn_default_type(graph.robot_data[obj.id].boss_flag, index)) >= 0; ++index) graph.robot(id);
					graph.clip(VCLIP_MORPHING_ROBOT);
				}
			}
			if (obj.type == 19) {
				int sample = -1;
				if (incoming && graph.resource_banks)
					for (int index = 0; index < graph.resource_banks->sound_count(); ++index)
						if (!std::strcmp(graph.resource_banks->sound_name(index), "explode2")) {
							sample = index;
							break;
						}
				const int sound = incoming ? xl_compat::static_explosion_logical_sound(sample, graph.low_memory ? graph.alternate_sounds : graph.sound_mappings, MAX_SOUNDS) : xl_static_explosion_sound();
				if (sound >= 0) graph.sound(sound);
				graph.clip(obj.id); // Explosion lighting uses the ID independently of rendering
				const int clip = sound >= 0 ? obj.id : obj.render_data.at(0);
				graph.clip(clip);
				if (obj.id < 0 || obj.id >= clip_count || clip < 0 || clip >= clip_count)
					throw std::runtime_error("static explosion references an invalid animation ID");
				const auto &animation = clips[clip];
				if (clips[obj.id].play_time <= 0 || animation.frame_time <= 0 ||
				    obj.render_data.at(2) < 0 || obj.render_data.at(2) >= animation.num_frames)
					throw std::runtime_error("static explosion requires a valid clip, positive timing and an in-range initial frame");
				graph.clip(VCLIP_POWERUP_DISAPPEARANCE);
			}
			if (obj.type == OBJ_POWERUP) {
				if (xl_compat::time_equipment_powerup(obj.id))
					xl_assets::asset_require(obj.render == RT_POWERUP && obj.size > 0, "time equipment requires an authored sprite and positive collision radius");
				graph.powerup(obj.id);
			}
			if (obj.type == OBJ_WEAPON) graph.weapon(obj.id);
			if (obj.type == OBJ_CNTRLCEN) {
				if (obj.id < 0 || obj.id >= reactor_count || obj.id >= MAX_REACTORS) throw std::runtime_error("required reactor definition is missing");
				graph.weapon(CONTROLCEN_WEAPON_NUM);
			}
			if (obj.contains_count > 0) graph.placed_contents(obj.type, obj.id, obj.contains_type, obj.contains_id);
			if (obj.render == RT_POLYOBJ || obj.render == RT_MORPH) {
				const int saved = obj.render_data.at(0);
				// Both source Verify and Redux verify_robot_object replace polygon robot
				// models from the validated definition before any saved-name lookup
				if (!(obj.type == OBJ_ROBOT && obj.render == RT_POLYOBJ) &&
				    (saved < 0 || std::size_t(saved) >= level.model_names.size())) throw std::runtime_error("model index outside level model table");
				int resolved = -1;
				if (obj.type == OBJ_PLAYER) resolved = player_model;
				else if (obj.type == OBJ_ROBOT) resolved = graph.robot_data[obj.id].model_num;
				// Both XL Verify and Redux verify_object replace placed-mine models
				else if (obj.type == OBJ_WEAPON && obj.id == PMINE_ID) {
					resolved = weapons[obj.id].model_num;
					if (resolved < 0) throw std::runtime_error("placed mine requires a polygon model");
				} else if (obj.type == OBJ_CNTRLCEN) resolved = saved;
				for (int model = 0; resolved < 0 && model < model_count; ++model)
					if (!d_stricmp(level.model_names[saved].c_str(), model_names[model])) {
						resolved = model;
						break;
					}
				// Verify retains the serialized camera model when no name matches;
				// InitCamBots reads that model's radius before installing the addon
				if (resolved < 0 && obj.type == 16) resolved = saved;
				if (resolved < 0) throw std::runtime_error("required model is missing: " + level.model_names[saved]);
				graph.model(resolved);
				const int texture = obj.render_data.back();
				if (texture != -1) graph.texture(texture);
			}
			if ((obj.render == RT_POWERUP && !(obj.type == OBJ_POWERUP && xl_compat::time_equipment_powerup(obj.id))) || obj.render == RT_HOSTAGE || obj.render == RT_FIREBALL || obj.render == RT_WEAPON_VCLIP)
				graph.clip(xl_compat::stationary_powerup_animation_fallback(obj.type, obj.id, obj.control, obj.movement, obj.render, obj.flags, obj.render_data.at(0))
				               ? graph.powerup_data[obj.id].vclip_num
				               : obj.render_data.at(0));
		} catch (const std::exception &error) {
			throw std::runtime_error("object " + std::to_string(i) + ": " + error.what());
		}
	}
	const auto assigned_robots = xl_compat::producer_layout(level).robots.size();
	for (std::size_t i = 0; i < assigned_robots && i < level.matcens.size(); ++i) {
		const auto &matcen = level.matcens[i];
		for (unsigned bit = 0; bit < 64; ++bit)
			if (uint32_t(matcen[bit / 32]) & (uint32_t(1) << (bit % 32))) {
				graph.robot(int(bit));
			}
	}
	if (assigned_robots) {
		graph.clip(VCLIP_MORPHING_ROBOT);
		graph.clip(VCLIP_PLAYER_HIT);
		graph.sound(SOUND_PLAYER_GOT_HIT);
		graph.sound(SOUND_ROBOT_HIT);
	}
	for (const auto &maker : level.equipment)
		for (unsigned id = 0; id < 50; ++id)
			if (std::uint32_t(maker[id / 32]) & (std::uint32_t(1) << (id % 32))) graph.powerup(static_cast<int>(id));
	if (!level.equipment.empty()) graph.clip(VCLIP_MORPHING_ROBOT);
	for (const auto &segment : level.segments)
		for (const auto &side : segment.sides) {
			if (side.texture >= 0) graph.texture(side.base_texture());
			if (side.overlay > 0) graph.texture(side.overlay & 0x3fff);
		}
	for (const auto &wall : level.walls) graph.wall(wall.type, wall.clip);
	const auto texture_action = [&](const xl_compat::Trigger &action, int index, const char *kind) {
		if (action.type != 19 || action.targets.empty()) return;
		try {
			const auto change = xl_compat::texture_change(action.value);
			graph.texture(change.base);
			if (change.overlay > 0) graph.texture(change.overlay);
		} catch (const std::exception &error) {
			throw std::runtime_error(std::string(kind) + " " + std::to_string(index) + ": " + error.what());
		}
	};
	for (std::size_t i = 0; i < level.triggers.size(); ++i) texture_action(level.triggers[i], int(i), "texture action");
	for (std::size_t i = 0; i < level.object_trigger_records.size(); ++i) texture_action(level.object_trigger_records[i].action, int(i), "object texture action");
}

bool level_without_robot_requirements(const Mission *mission, const xl_compat::Inventory &level)
{
	if (!mission) return false;
	if (level.triggers.empty()) return xl_compat::triggerless_robot_free_arena(level);
	if (mission->last_level != 1 || mission->n_secret_levels || !level.object_trigger_records.empty())
		return false;
	if (std::any_of(level.objects.begin(), level.objects.end(), [](const auto &object) {
		    return object.type == OBJ_ROBOT || (object.contains_count > 0 && object.contains_type == OBJ_ROBOT);
	    }))
		return false;

	// The Forest's 23/40 releases have only an exit. Centers start disabled
	// and an exit cannot activate one. The normal dependency walk still
	// checks the robot types in every assigned center
	if (level.level_version == 23 && level.game_version == 40 && level.triggers.size() == 1 &&
	    level.triggers.front().type == TT_EXIT && level.triggers.front().targets.empty())
		return true;

	// Subspace D3 has only named-sound actions and no producers
	return level.matcens.empty() &&
	       std::none_of(level.segments.begin(), level.segments.end(), [](const auto &segment) { return xl_compat::producer_function(segment) == 4; }) &&
	       std::all_of(level.triggers.begin(), level.triggers.end(), [](const auto &action) { return action.type == 30; });
}

void validate_requirements(const xl_compat::Inventory &level, bool multiplayer, bool water_pilot, xl_assets::ObjectDependencies &graph,
                           mission_preparation *incoming = nullptr, xl_compat::TargetSources *target = nullptr, bool owned_scoped_textures = false, bool mission_robot_replacements = false)
{
	const bool classic = level.level_version <= 8;
	const bool classic_effect = xl_compat::classic_effect_layout(level);
	// Selected-mission admission also checks the currently installed native tables
	const int texture_count = incoming ? graph.texture_count : NumTextures;

	if (classic) {
		if (!level.unknown.empty()) throw std::runtime_error(xl_compat::blocker_message(level.unknown));
		if (!classic_effect && !level.unsupported.empty()) {
			const auto blockers = xl_compat::classic_native_blockers(level, multiplayer);
			if (!blockers.empty()) throw std::runtime_error(xl_compat::blocker_message(blockers));
		}
		if (level.objects.size() > DXX_CLASSIC_MAX_OBJECTS || level.walls.size() > DXX_CLASSIC_MAX_WALLS ||
		    level.triggers.size() > DXX_CLASSIC_MAX_TRIGGERS || level.segments.size() > MAX_SEGMENTS || level.vertices.size() > MAX_VERTICES)
			throw std::runtime_error("Classic mine exceeds native level capacity");
		for (const auto &segment : level.segments)
			for (const auto &side : segment.sides)
				if (side.texture >= texture_count) throw std::runtime_error("Classic mine texture is outside the target bank");
	}
	if (!classic || classic_effect) {
		auto blockers = xl_compat::runtime_blockers(level, water_pilot);
		if (!blockers.empty()) throw std::runtime_error(xl_compat::blocker_message(blockers));
	}
	if (multiplayer) throw std::runtime_error("multiplayer: XL synchronization is not implemented; use singleplayer");
	// Both callers checked mission context before reading or translating the level
	const auto *mission = incoming ? mission_prepared_descriptor(incoming) : Current_mission;
	if (!incoming && mission && (mission->alternate_ham_file || (mission->enhanced && mission->enhanced != MISSION_ENHANCED_XL)))
		throw std::runtime_error("custom HAM definitions: XL gameplay-definition support is not verified");
	if (mission && mission->path) {
		const char *descriptor = incoming ? mission_prepared_descriptor_text(incoming) : mission_descriptor_snapshot();
		if (!descriptor) throw std::runtime_error("mission descriptor snapshot unavailable for XL requirement checks");
		std::istringstream input(descriptor);
		bool custom_robots = false, custom_textures = false;
		std::string text;
		while (std::getline(input, text)) {
			text = text.substr(0, text.find(';'));
			const auto equals = text.find('=');
			if (equals == std::string::npos) continue;
			auto key = text.substr(0, equals);
			key.erase(std::remove_if(key.begin(), key.end(), [](unsigned char c) { return std::isspace(c); }), key.end());
			std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) { return char(std::tolower(c)); });
			if (key == "custom_robots" || key == "custom_textures") {
				auto value = text.substr(equals + 1);
				value.erase(std::remove_if(value.begin(), value.end(), [](unsigned char c) { return std::isspace(c); }), value.end());
				std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) { return char(std::tolower(c)); });
				if (value == "yes" || value == "true" || value == "1") {
					if (key == "custom_robots") custom_robots = true;
					else custom_textures = true;
				} else if (value != "no" && value != "false" && value != "0")
					throw std::runtime_error("unrecognized mission resource declaration: " + key + " = " + value);
				continue;
			}
			// Remaining DLE/Hoggle metadata does not select runtime options
			// Multiplayer is gated independently; custom music is not gameplay admission
			const char *metadata[] = { "author", "web_site", "email", "date", "custom_music",
				                       "normal", "anarchy", "robo_anarchy", "coop", "capture_flag", "hoard", "editor", "build_time", "revision", "multi_author", "want_feedback" };
			if (std::find(std::begin(metadata), std::end(metadata), key) != std::end(metadata)) continue;
			if (key != "name" && key != "d2x-name" && key != "type" && key != "num_levels" && key != "num_secrets" && key != "briefing" && key != "ending")
				throw std::runtime_error("unsupported mission descriptor option: " + key);
		}
		// Declarations apply to the mission, not necessarily every individual level
		const auto has_companion = [&](const char *extension) {
			if (!incoming) return mission_has_companion(extension);
			for (int ordinal = mission->last_secret_level; ordinal <= mission->last_level; ++ordinal) {
				if (!ordinal) continue;
				const char *name = mission_prepared_level(incoming, ordinal);
				if (!name) continue;
				std::string member = name;
				const auto dot = member.find_last_of('.');
				if (dot != std::string::npos) member.resize(dot);
				if (target->archive_contains(member + extension)) return true;
			}
			return false;
		};
		if (custom_robots && !mission_robot_replacements && !has_companion(".HXM") && !level_without_robot_requirements(mission, level))
			throw std::runtime_error("mission declares custom robots, but no level HXM or validated mission robot replacements were found");
		if (custom_textures && !has_companion(".POG") && !owned_scoped_textures)
			throw std::runtime_error("mission declares custom textures, but no level POG or qualified scoped TGA set was found; install the complete mission package (custom PIG replacements remain unqualified)");
	}
	if (!incoming) xl_validate_level_graphics(level.palette);
	else xl_assets::asset_require(graph.require_owned_banks && graph.resource_banks, "Incoming requirement walk needs retained target banks");
	// Explicit no-render execution retains skybox geometry/collision and authored
	// fog state, but does not require a framebuffer for presentation qualification
	if (!GameArg.SysInputDemoNoRender && std::any_of(level.segments.begin(), level.segments.end(), [&level](const xl_compat::Segment &segment) { return xl_compat::segment_is_skybox(level, segment); }) && !xl_skybox_renderer_ready())
		throw std::runtime_error("XL skybox requires an active OpenGL renderer");
	if (xl_compat::volumetric_fog_required(level)) {
		(void) xl_compat::fog_colors(level);
		if (!GameArg.SysInputDemoNoRender)
			if (const char *reason = ogl_xl_fog_prepare()) throw std::runtime_error(reason);
	}
	if (texture_count <= 404 && std::any_of(level.segments.begin(), level.segments.end(), [&](const xl_compat::Segment &segment) { return (xl_compat::segment_property_bits(level.level_version, segment) & xl_compat::segment_lava) != 0; }))
		throw std::runtime_error("lava volumes require the loaded D2 texture 404 damage definition");
	collect_dependencies(level, multiplayer, water_pilot, graph, incoming != nullptr);
}

xl_compat::Bytes read_classic_member(const char *filename, int &ordinal)
{
	if (!Current_mission || Current_mission->enhanced != MISSION_ENHANCED_XL) return {};
	xl_compat::TargetSources target("");
	if (!mission_owns_resource_archive(PHYSFS_getRealDir(filename)))
		throw std::runtime_error("d2x-name mission resources: classic level must come from its selected mission archive");
	ordinal = target.ordinal(filename, ordinal);
	auto bytes = target.archive_bytes(filename, 64 * 1024 * 1024);
	if (!bytes) throw std::runtime_error("Classic level is absent from its mission archive");
	return std::move(*bytes);
}

std::unique_ptr<XlPreparedResources> prepare_classic_member(const char *filename, int &ordinal, bool multiplayer, xl_compat::Bytes &runtime_bytes)
{
	auto bytes = read_classic_member(filename, ordinal);
	if (bytes.empty()) return {};
	const auto level = xl_compat::inspect_mission_level(bytes);
	if (level.level_version > 8) throw std::runtime_error("Selected level and mission archive disagree on level format");
	if (xl_compat::classic_effect_layout(level)) {
		runtime_bytes = std::move(bytes);
		return {};
	}
	auto resources = std::make_unique<XlPreparedResources>(filename, &level, ordinal);
	validate_requirements(level, multiplayer, false, resources->dependencies(), nullptr, nullptr, resources->has_scoped_textures(), resources->mission_replaces_robots());
	return resources;
}
} // namespace

void xl_collect_incoming_dependencies(const xl_compat::Inventory &level, bool water_pilot,
                                      xl_assets::ObjectDependencies &graph)
{
	xl_assets::asset_require(graph.require_owned_banks && graph.resource_banks, "Incoming dependency walk needs retained target banks");
	collect_dependencies(level, false, water_pilot, graph, true);
}

void xl_validate_incoming_requirements(const xl_compat::Inventory &level, bool multiplayer, bool water_pilot,
                                       xl_assets::ObjectDependencies &graph, mission_preparation *mission, xl_compat::TargetSources &sources, bool owned_scoped_textures, bool mission_robot_replacements)
{
	if (!mission) throw std::runtime_error("Incoming requirements need a retained mission descriptor");
	validate_requirements(level, multiplayer, water_pilot, graph, mission, &sources, owned_scoped_textures, mission_robot_replacements);
}

#ifdef __ANDROID__
extern "C" int xl_preview_set_water_test_profile(int enabled)
{
	if (Game_wind) return 0;
	water_test_profile = enabled != 0;
	return 1;
}
extern "C" int xl_preview_set_classic_light_test_profile(int enabled)
{
	if (Game_wind) return 0;
	classic_light_test_profile = enabled != 0;
	if (!classic_light_test_profile) xl_classic_lighting_release();
	return 1;
}
#endif

extern "C" const char *xl_level_rejection(void)
{
	return rejection.c_str();
}

extern "C" int xl_level_supported(const char *filename, int multiplayer)
{
	return xl_level_supported_at(filename, multiplayer, 0);
}

static int level_supported(const char *filename, int multiplayer, int ordinal, bool transition)
{
	rejection.clear();
	// Only a successful check for the current transition can supply resources
#ifdef __ANDROID__
	if (preflight_translation) preflight_translation->transition.reset();
#else
	(void) transition;
#endif
	try {
		validate_mission_context();
		auto bytes = read_extended_level(filename);
		if (bytes.empty()) {
			prepare_classic_member(filename, ordinal, multiplayer != 0, bytes);
		}
		if (bytes.empty()) {
			preflight_translation.reset();
			return 1;
		}
#ifdef __ANDROID__
		LevelPreparationProgress progress("Checking level resources and graphics", !multiplayer && !GameArg.SysInputDemoNoRender);
		const auto translate_started = android_profile_monotonic_us();
#endif
		auto translation = translate_level(std::move(bytes), multiplayer != 0);
		const auto &probe = translation->probe;
#ifdef __ANDROID__
		const auto resources_started = android_profile_monotonic_us();
#endif
		auto resources = std::make_unique<XlPreparedResources>(filename, &probe.source, ordinal);
		// Leave the prepared owner's dependency walk fresh for validation at load
		auto dependencies = resources->dependencies();
#ifdef __ANDROID__
		const auto validation_started = android_profile_monotonic_us();
#endif
		validate_requirements(probe.source, multiplayer != 0, translation->arena, dependencies, nullptr, nullptr, resources->has_scoped_textures(), resources->mission_replaces_robots());
#ifdef __ANDROID__
		debug_log_force(DLOG_PROFILING, "XL preflight phases: level=%s ordinal=%d translate_us=%lld resources_us=%lld validation_us=%lld", filename, ordinal,
		                resources_started - translate_started, validation_started - resources_started, android_profile_monotonic_us() - validation_started);
		// Published mission contexts stay fixed for the lifetime of this activation
		if (transition && !multiplayer && !GameArg.SysInputDemoNoRender &&
		    *android_mission_assets_key() && *mission_resource_archive()) {
			static const bool cleanup_registered = std::atexit(xl_clear_level_preflight) == 0;
			if (cleanup_registered) {
				android_lifecycle_diagnostic_snapshot lifecycle;
				android_lifecycle_diagnostics_get_snapshot(&lifecycle);
				translation->transition = std::make_unique<PreparedTransition>(PreparedTransition{
				    filename, android_mission_assets_key(), android_mission_assets_generation(), lifecycle.context_generation, ordinal, std::move(resources) });
			}
		}
#endif
		preflight_translation = std::move(translation);
		return 1;
	} catch (const std::exception &error) {
#ifdef __ANDROID__
		debug_log_force(DLOG_PROFILING, "XL preflight rejected: level=%s ordinal=%d reason=%s", filename, ordinal, error.what());
#endif
		rejection = std::string(filename) + "\n" + error.what();
		return 0;
	}
}

extern "C" int xl_level_supported_at(const char *filename, int multiplayer, int ordinal)
{
	return level_supported(filename, multiplayer, ordinal, false);
}

extern "C" int xl_prepare_level_transition(const char *filename, int multiplayer, int ordinal)
{
	return level_supported(filename, multiplayer, ordinal, true);
}

extern "C" void xl_clear_level_preflight(void)
{
#ifdef __ANDROID__
	xl_briefing_progress_end();
#endif
	preflight_translation.reset();
}

#ifdef __ANDROID__
extern "C" void xl_briefing_progress_begin(void)
{
	if (briefing_progress_owned || !preflight_translation || !preflight_translation->transition ||
	    android_loading_progress_is_active())
		return;
	android_loading_progress_begin("Opening briefing", 0);
	android_loading_progress_update("Preparing first page", 0, 0);
	briefing_progress_owned = true;
}

extern "C" void xl_briefing_progress_end(void)
{
	if (!briefing_progress_owned) return;
	briefing_progress_owned = false;
	android_loading_progress_end();
}
#endif

extern "C" int xl_test_stop_after_level(void)
{
#ifdef DXX_XL_DEVELOPER_PROBE
	return option("-fixture-path") && option("-xl-test-navigation") && !option("-xl-test-campaign");
#else
	return 0;
#endif
}

extern "C" void xl_classic_lighting_release(void)
{
	if (classic_ambient) {
		dynamic_vertices.clear();
		brightness.clear();
		muzzle_lights.clear();
	}
	classic_ambient.reset();
	std::vector<xl_compat::Rgb>().swap(classic_colors);
}

extern "C" int xl_classic_lighting_requested(void)
{
	return option("-xl-classic-light-preview") || classic_light_test_profile;
}

extern "C" int xl_classic_lighting_prepare(const char *filename)
{
	xl_classic_lighting_release();
	if (!Current_mission || (Game_mode & GM_MULTI)) return 1;
	const auto *companions = xl_prepared_classic_lighting();
	if (!companions && (Current_mission->descent_version != 1 || !xl_classic_lighting_requested())) return 1;
	rejection.clear();
	try {
		std::optional<xl_compat::MissionLightingCompanions> d1_companions;
		if (!companions) {
			d1_companions.emplace(xl_compat::load_mission_lighting_companions(filename));
			companions = &*d1_companions;
			if (!companions->brightness && !companions->colors) return 1;
		}
		if (!companions->brightness || !companions->colors) throw std::runtime_error("classic lighting requires effective brightness and color tables");
		const auto optics = xl_compat::classic_default_lighting_camera();
		const auto sources = xl_compat::compile_classic_geometry_lights(*companions->brightness, *companions->colors);
		auto pending = std::make_unique<xl_compat::ClassicAmbientLighting>(sources, optics);
		auto colors = pending->gather(xl_compat::ClassicAmbientProfile{});
		std::vector<float> level_brightness(colors.size(), 0);
		for (int segment = 0; segment <= Highest_segment_index; ++segment)
			for (int side = 0; side < 6; ++side)
				for (int corner = 0; corner < 4; ++corner) {
					const auto vertex = Segments[segment].verts[Side_to_verts_int[side][corner]];
					level_brightness.at(vertex) = (std::max) (level_brightness.at(vertex), Segments[segment].sides[side].uvls[corner].l / 65536.0f);
				}
		std::vector<xl_compat::DynamicVertexLight> level_dynamic(colors.size());
		classic_ambient = std::move(pending);
		classic_colors = std::move(colors);
		brightness = std::move(level_brightness);
		dynamic_vertices = std::move(level_dynamic);
		return 1;
	} catch (const std::exception &error) {
		xl_classic_lighting_release();
		rejection = std::string("Classic lighting: ") + error.what();
		return 0;
	}
}

extern "C" unsigned xl_classic_lighting_vertex_count(void)
{
	return static_cast<unsigned>(classic_colors.size());
}

extern "C" int xl_classic_legacy_fans_active(void)
{
	return classic_ambient && Game_wind && Current_mission && !(Game_mode & GM_MULTI);
}

extern "C" int xl_classic_lighting_color(int vertex, float rgb[3])
{
	if (!classic_ambient || !Current_mission || (Game_mode & GM_MULTI) ||
	    !rgb || vertex < 0 || static_cast<std::size_t>(vertex) >= classic_colors.size()) return 0;
	std::copy(classic_colors[vertex].begin(), classic_colors[vertex].end(), rgb);
	return 1;
}

extern "C" void xl_preview_clear_mission(void)
{
	explicit_geometry = nullptr;
	xl_clear_level_preflight();
	xl_slow_motion_reset();
	xl_disarm_clear();
	xl_countdown_clear();
	xl_seismic_clear();
	xl_named_audio_clear();
	xl_ambient_objects_clear();
	xl_particle_objects_clear();
	xl_lightning_objects_clear();
	xl_skybox_collision_clear();
	xl_skybox_render_clear();
	xl_message_clear();
	xl_fog_bind(nullptr);
	xl_projectile_clear();
	xl_object_birth_clear();
	xl_explosion_motion_clear();
	xl_camera_controller_clear();
	xl_static_robot_restore_clear();
	xl_camera_flash_clear();
	xl_camera_renderer_clear();
	xl_wall_trigger_reset();
	xl_speed_boost_clear();
	xl_spawn_clear();
	xl_fluid_clear();
	xl_blocked_reset();
	xl_repair_clear();
	xl_object_trigger_clear();
	xl_robot_generator_clear();
	xl_boss_spawn_clear();
	xl_equipment_clear();
	xl_door_phases_clear();
	xl_classic_lighting_release();
	xl_discard_prepared_resources();
	xl_changing_light_clear();
	xl_flicker_clear();
	admitted_pilot = completed_pilot = admitted_water_arena = false;
	activated_triggers.fill(false);
	source.reset();
#ifdef DXX_XL_DESCRIPTOR_TEST
	no_damage_test_source.reset();
#endif
	vertex_calls = 0;
	corona_draws = 0;
	corona_textured_draws = 0;
	water_draws = water_depth_failures = 0;
	corona_depth_failures = 0;
	corona_classic_requested_draws = 0;
	face_alpha = -1;
	face_additive = false;
	face_water_material = false;
	active_cloak_wall = drawn_cloak_wall = -1;
	flat_wall_palette = -1;
	drawn_cloak_value = 0;
	cloak_draws = 0;
	drawn_cloak_alpha = 0;
	dynamic_vertices.clear();
	face_ambient = nullptr;
	room_ambient.clear();
	rebuilt_ambient.clear();
	brightness.clear();
	unresolved_emitters = 0;
	muzzle_lights.clear();
	player_thrust = {};
	pending_level.clear();
	loading_wide_walls = false;
	loading_extended_triggers = false;
}

// Method-0 GatherStaticLights when ReadColor did not register baked colors
static void rebuild_xl_ambient()
{
	// Classic members get their colors from the prepared lighting companions
	if (!source || source->level_version == 7 || admitted_water_arena || xl_compat::has_registered_colors(*source)) return;
	xl_compat::TextureBrightnessTable table{};
	for (const auto &entry : xl_compat::texture_brightness) table.at(entry.texture) = entry.brightness;
	for (unsigned i = 0; i < table.size(); ++i) {
		int value;
		if (xl_prepared_texture_brightness(i, &value)) table[i] = value;
	}
	xl_compat::TextureRgbTable colors{};
	for (unsigned i = 0; i < colors.size(); ++i) {
		if (source->texture_colors.empty()) {
			xl_prepared_companion_texture_rgb(i, colors[i].data());
			continue;
		}
		for (unsigned channel = 0; channel < 3; ++channel) {
			const auto serialized = source->texture_colors.at(i).rgb[channel];
			// Match ReadColor: floating v15 or integer v17, without narrowing v15 to int32
			const float loaded = source->level_version <= 15 ? static_cast<float>(serialized) : static_cast<float>(std::round(serialized * 2147483647.0)) / static_cast<float>(0x7fffffff);
			if (!std::isfinite(loaded)) throw std::runtime_error("XL ambient texture color exceeds finite float range");
			colors[i][channel] = loaded;
		}
	}
	const auto lights = xl_compat::compile_classic_geometry_lights(table, colors);
	const xl_compat::ClassicAmbientLighting ambient(lights, xl_compat::classic_default_lighting_camera());
	rebuilt_ambient = ambient.gather(xl_compat::ClassicAmbientProfile{});
#ifdef DXX_XL_DESCRIPTOR_TEST
	if (const char *path = option("-xl-ambient-report")) {
		std::ostringstream report;
		report << std::setprecision(9) << "{\n  \"vertices\": " << rebuilt_ambient.size() << ",\n  \"sources\": [";
		for (std::size_t i = 0; i < lights.size(); ++i) {
			const auto &entry = lights[i];
			report << (i ? "," : "") << "\n    {\"segment\": " << entry.segment << ", \"side\": " << entry.side
			       << ", \"brightness\": " << entry.material.brightness << ", \"rgb\": ["
			       << entry.material.rgb[0] << ", " << entry.material.rgb[1] << ", " << entry.material.rgb[2] << "]}";
		}
		report << "\n  ],\n  \"colors\": [";
		for (std::size_t i = 0; i < rebuilt_ambient.size(); ++i) {
			const auto &rgb = rebuilt_ambient[i];
			report << (i ? "," : "") << "\n    [" << rgb[0] << ", " << rgb[1] << ", " << rgb[2] << "]";
		}
		report << "\n  ]\n}\n";
		std::ifstream old(path, std::ios::binary);
		const std::string existing{ std::istreambuf_iterator<char>(old), std::istreambuf_iterator<char>() };
		if (existing != report.str()) {
			std::ofstream output(path, std::ios::binary | std::ios::trunc);
			output << report.str();
			if (!output) throw std::runtime_error("Cannot write ambient diagnostic report");
		}
	}
#endif
}

extern "C" unsigned xl_preview_rebuilt_ambient_vertices(void)
{
	return static_cast<unsigned>(rebuilt_ambient.size());
}

extern "C" int xl_preview_load_level(const char *filename)
{
	return xl_preview_load_level_at(filename, 0);
}

extern "C" int xl_preview_load_level_at(const char *filename, int ordinal)
{
	// A mode change must never leave singleplayer extensions active in multiplayer
	if (Game_mode & GM_MULTI) xl_preview_clear_mission();
	rejection.clear();
#ifdef DXX_XL_DEVELOPER_PROBE
	const bool translated_preview = option("-xl-static-light-preview") && !std::strcmp(filename, "xlprobe.rl2");
#else
	const bool translated_preview = false;
#endif
	int result = 0;
	bool committed = false;
	try {
		validate_mission_context();
		auto bytes = read_extended_level(filename);
		std::unique_ptr<XlPreparedResources> classic_resources;
		if (bytes.empty()) classic_resources = prepare_classic_member(filename, ordinal, (Game_mode & GM_MULTI) != 0, bytes);
		const bool original = !bytes.empty();
		if (!original) {
			if (!translated_preview) {
				committed = true;
				xl_preview_clear_mission();
				const int loaded = xl_stock_load_level(filename);
				if (!loaded && classic_resources) xl_set_prepared_resources(filename, std::move(classic_resources));
				return loaded;
			}
#ifdef DXX_XL_DEVELOPER_PROBE
			if (Game_mode & GM_MULTI) throw std::runtime_error("multiplayer: XL preview synchronization is not implemented");
			const char *path = option("-xl-source");
			if (!path || !*path) throw std::runtime_error("-xl-source is required for the developer preview");
			std::ifstream stream(path, std::ios::binary | std::ios::ate);
			if (!stream || stream.tellg() < 0 || stream.tellg() > 64 * 1024 * 1024) throw std::runtime_error("cannot read bounded XL source");
			const auto size = stream.tellg();
			stream.seekg(0);
			bytes.assign(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
			if (stream.bad() || bytes.size() != std::size_t(size)) throw std::runtime_error("XL source read failed");
#endif
		}
#ifdef __ANDROID__
		LevelPreparationProgress progress("Loading level", !(Game_mode & GM_MULTI) && !GameArg.SysInputDemoNoRender);
#endif
		auto translation = translate_level(std::move(bytes), (Game_mode & GM_MULTI) != 0);
		const bool arena = translation->arena;
		auto &probe = translation->probe;
		std::unique_ptr<XlPreparedResources> resources;
#ifdef __ANDROID__
		if (original && translation->transition && translation->transition->matches(filename, ordinal)) {
			XlPreparedResources::check_selected_definitions();
			resources = std::move(translation->transition->resources);
			debug_log_force(DLOG_PROFILING, "XL reused prepared level resources: ordinal=%d file=%s", ordinal, filename);
		}
		translation->transition.reset();
		if (!resources && original && !(Game_mode & GM_MULTI) && !GameArg.SysInputDemoNoRender)
			resources = xl_take_restore_resources(filename, ordinal, translation->bytes, probe.source);
#endif
		if (!resources) resources = std::make_unique<XlPreparedResources>(filename, &probe.source, ordinal);
		validate_requirements(probe.source, (Game_mode & GM_MULTI) != 0, arena, resources->dependencies(), nullptr, nullptr, resources->has_scoped_textures(), resources->mission_replaces_robots());
		TranslationFile translation_file;
		if (original) {
			if (!PHYSFS_mkdir("xl_preview_cache")) throw std::runtime_error("cannot create private pilot translation directory");
			std::unique_ptr<PHYSFS_file, decltype(&PHYSFS_close)> output(PHYSFS_openWrite(translated_path()), PHYSFS_close);
			translation_file.created = static_cast<bool>(output);
			if (!output || PHYSFS_write(output.get(), probe.stock_level.data(), 1, PHYSFS_uint32(probe.stock_level.size())) != PHYSFS_sint64(probe.stock_level.size())) throw std::runtime_error("cannot write private pilot translation");
			if (!PHYSFS_close(output.release())) throw std::runtime_error("cannot close private pilot translation");
		}
		std::unique_ptr<PHYSFS_file, decltype(&PHYSFS_close)> loaded(PHYSFS_openRead(original ? translated_path() : filename), PHYSFS_close);
		if (!loaded || PHYSFS_fileLength(loaded.get()) != PHYSFS_sint64(probe.stock_level.size()))
			throw std::runtime_error("loaded fixture is not the source translation");
		xl_compat::Bytes loaded_bytes(probe.stock_level.size());
		if (PHYSFS_read(loaded.get(), loaded_bytes.data(), 1, PHYSFS_uint32(loaded_bytes.size())) != PHYSFS_sint64(loaded_bytes.size()) || loaded_bytes != probe.stock_level)
			throw std::runtime_error("loaded fixture bytes differ from the source translation");
		loaded.reset();
		// All read-only admission and translated-byte checks precede the native commit
		committed = true;
		xl_preview_clear_mission();
		if (original) pending_level = filename;
		loading_object_capacity = static_cast<int>(xl_object_capacity_for_count(probe.source.objects.size()));
		loading_wide_walls = probe.source.walls.size() > DXX_CLASSIC_MAX_WALLS;
		loading_extended_triggers = probe.source.triggers.size() > DXX_CLASSIC_MAX_TRIGGERS;
		if (xl_compat::has_explicit_geometry(probe.source)) explicit_geometry = &probe.source;
		result = xl_stock_load_level(filename);
		explicit_geometry = nullptr;
		loading_object_capacity = 0;
		loading_wide_walls = false;
		loading_extended_triggers = false;
		pending_level.clear();
		if (result) return result;
		auto level = std::make_unique<xl_compat::Inventory>(std::move(probe.source));
		// XL level objects start with a zero hit count; Redux stores the last victim
		// Level files contain only weapon parent fields, never an earned hit history
		for (int i = 0; i <= Highest_object_index; ++i)
			if (Objects[i].type == OBJ_WEAPON && Objects[i].control_type == CT_WEAPON)
				Objects[i].ctype.laser_info.last_hitobj = -1;
		if (level->vertices.size() != std::size_t(Num_vertices) || level->segments.size() != std::size_t(Num_segments))
			throw std::runtime_error("XL source does not match loaded geometry counts");
		for (int i = 0; i < Num_vertices; ++i) {
			const auto &v = level->vertices[i];
			if (v[0] != Vertices[i].x || v[1] != Vertices[i].y || v[2] != Vertices[i].z)
				throw std::runtime_error("XL source does not match loaded vertices");
		}
		for (int i = 0; i < Num_segments; ++i)
			for (unsigned j = 0; j < 8; ++j)
				if (level->segments[i].vertices[j] < 0xfff8 && level->segments[i].vertices[j] != Segments[i].verts[j])
					throw std::runtime_error("XL source does not match loaded segment vertices");
		if (std::any_of(level->segments.begin(), level->segments.end(), [](const auto &room) { return room.ambient_light[0] != 0; })) {
			room_ambient.reserve(level->segments.size());
			for (const auto &room : level->segments) room_ambient.push_back(xl_compat::segment_ambient_floor(room.ambient_light));
		}
		brightness = xl_compat::vertex_brightness(*level);
		dynamic_vertices.resize(level->vertices.size());
		xl_door_phases_bind(*level, resources->dependencies(), resources->wall_texture_playback());
		xl_set_prepared_resources(filename, std::move(resources));
		source = std::move(level);
		if (xl_compat::has_explicit_geometry(*source)) explicit_geometry = source.get();
		xl_mission_progress_bind(ordinal);
		xl_seismic_bind();
		xl_compat::bind_ambient_objects(*source);
		xl_compat::bind_particle_objects(*source);
		xl_compat::bind_lightning_objects(*source);
		xl_compat::bind_skybox_collision(*source);
		xl_compat::bind_skybox_render(*source);
		xl_wall_trigger_bind_effect_targets();
		xl_fog_bind(source.get());
		xl_changing_light_bind(source.get());
		xl_flicker_bind(source.get());
		xl_object_trigger_load(*source);
		xl_robot_generator_load();
		xl_equipment_load(*source);
		admitted_water_arena = arena && source->level_version < 21 && !legacy_water_with_actors_layout(*source);
		admitted_pilot = original && !admitted_water_arena;
		rebuild_xl_ambient();
		con_printf(CON_NORMAL, admitted_water_arena ? "XL water physics: legacy arena profile, visual parity unqualified\n" : "XL active: detected level requirements and asset dependencies supported\n");
		return result;
	} catch (const std::exception &error) {
		loading_object_capacity = 0;
		loading_wide_walls = false;
		loading_extended_triggers = false;
		pending_level.clear();
		if (committed) xl_preview_clear_mission();
		rejection = std::string(filename) + "\n" + error.what();
		con_printf(CON_URGENT, "XL level rejected: %s\n", rejection.c_str());
		return 1;
	}
}

#ifdef DXX_XL_DESCRIPTOR_TEST
void xl_test_bind_no_damage(const xl_compat::Inventory &level)
{
	if (Game_mode & GM_MULTI || !((level.level_version == 17 && level.game_version == 36) || xl_compat::modern_runtime_layout(level)) ||
	    level.vertices.size() != std::size_t(Num_vertices) || level.segments.size() != std::size_t(Num_segments))
		throw std::runtime_error("no-damage qualification source profile/geometry mismatch");
	for (int i = 0; i < Num_vertices; ++i)
		if (level.vertices[i][0] != Vertices[i].x || level.vertices[i][1] != Vertices[i].y || level.vertices[i][2] != Vertices[i].z)
			throw std::runtime_error("no-damage qualification vertex mismatch");
	for (int i = 0; i < Num_segments; ++i)
		for (unsigned j = 0; j < 8; ++j)
			if (level.segments[i].vertices[j] != Segments[i].verts[j])
				throw std::runtime_error("no-damage qualification segment mismatch");
	no_damage_test_source = std::make_unique<xl_compat::Inventory>(level);
}
#endif

extern "C" int xl_preview_no_damage_segment(int segment)
{
	const auto *level = source.get();
#ifdef DXX_XL_DESCRIPTOR_TEST
	if (no_damage_test_source) level = no_damage_test_source.get();
#endif
	return level && !(Game_mode & GM_MULTI) && segment >= 0 &&
	       std::size_t(segment) < level->segments.size() &&
	       (xl_compat::segment_property_bits(level->level_version, level->segments[segment]) & xl_compat::segment_no_damage);
}

extern "C" int xl_preview_outdoors_segment(int segment)
{
	return source && !(Game_mode & GM_MULTI) && segment >= 0 &&
	       std::size_t(segment) < source->segments.size() &&
	       (xl_compat::segment_property_bits(source->level_version, source->segments[segment]) & xl_compat::segment_outdoors);
}

extern "C" int xl_preview_preserve_fusion_queue(void)
{
	// Reference FireGun retains queued fusion across the no-damage exit boundary
	if ((Game_mode & GM_MULTI) || Players[Player_num].primary_weapon != FUSION_INDEX ||
	    Fusion_charge <= 0 || Global_laser_firing_count <= 0) return 0;
	const auto *level = source.get();
#ifdef DXX_XL_DESCRIPTOR_TEST
	if (no_damage_test_source) level = no_damage_test_source.get();
#endif
	return level && std::any_of(level->segments.begin(), level->segments.end(), [&](const xl_compat::Segment &segment) {
		       return (xl_compat::segment_property_bits(level->level_version, segment) & xl_compat::segment_no_damage) != 0;
	       });
}

// Water is immutable authored state reconstructed on every level load/save restore
// Profile: legacy fluid physics enabled, speed scale zero; no general XL admission
extern "C" int xl_preview_water_segment(int segment)
{
	return source && !(Game_mode & GM_MULTI) && segment >= 0 &&
	       std::size_t(segment) < source->segments.size() &&
	       (xl_compat::segment_property_bits(source->level_version, source->segments[segment]) & xl_compat::segment_water);
}

extern "C" int32_t xl_preview_motion_time(int segment, int32_t time)
{
	return xl_preview_water_segment(segment) ? int32_t(int64_t(time) * 75 / 100) : xl_lava_segment(segment) ? int32_t(int64_t(time) * 66 / 100)
	                                                                                                        : time;
}

extern "C" int xl_unspawnable_robot_payload(int type, int id)
{
	// DropPowerup receives an unsigned byte and uses the original MAX_WEAPON_ID
	constexpr unsigned original_weapon_limit = 70;
	return type != OBJ_ROBOT && (type != OBJ_POWERUP || static_cast<uint8_t>(id) >= original_weapon_limit);
}

extern "C" int xl_blocked_segment(int segment)
{
	return source && !(Game_mode & GM_MULTI) && segment >= 0 && std::size_t(segment) < source->segments.size() &&
	       (xl_compat::segment_property_bits(source->level_version, source->segments[segment]) & xl_compat::segment_blocked);
}

extern "C" int xl_segment_damage_rates(int segment, int16_t *shield, int16_t *energy)
{
	if (shield) *shield = 0;
	if (energy) *energy = 0;
	if (!shield || !energy || !xl_level_extensions_active() || (Current_mission && Current_mission->descent_version == 1) || !xl_compat::modern_runtime_layout(*source) ||
	    segment < 0 || segment >= Num_segments || std::size_t(segment) >= source->segments.size()) return 0;
	*shield = static_cast<int16_t>(source->segments[segment].damage[0]);
	*energy = static_cast<int16_t>(source->segments[segment].damage[1]);
	return 1;
}

extern "C" int xl_source_level_version(void)
{
	return source ? source->level_version : 0;
}
extern "C" int xl_source_game_version(void)
{
	return source ? source->game_version : 0;
}

extern "C" int xl_repair_segment(int segment)
{
	return source && (xl_compat::modern_runtime_layout(*source) || (source->level_version == 17 && source->game_version == 36)) && !(Game_mode & GM_MULTI) && segment >= 0 && std::size_t(segment) < source->segments.size() && xl_compat::producer_function(source->segments[segment]) == 2;
}

extern "C" int xl_blocked_map_segment(int segment)
{
	if (!xl_blocked_segment(segment)) return 0;
	const auto function = source->segments[segment].function;
	return source->level_version < 21 ? function == 12 : function == 0;
}

extern "C" int xl_lava_segment(int segment)
{
	return source && source->level_version >= 21 && !(Game_mode & GM_MULTI) && segment >= 0 &&
	       std::size_t(segment) < source->segments.size() && (source->segments[segment].properties & xl_compat::segment_lava);
}

extern "C" int xl_preview_water_contact(int object_index, int segment)
{
	if (!xl_preview_water_segment(segment) || object_index < 0 || object_index > Highest_object_index) return 0;
	auto &obj = Objects[object_index];
	const auto &thrust = obj.mtype.phys_info.thrust;
	if (obj.type == OBJ_PLAYER && obj.id == Player_num && (thrust.x || thrust.y || thrust.z)) {
		obj.mtype.phys_info.rotvel.x = (16383 - d_rand()) / 2;
		obj.mtype.phys_info.rotvel.z = (16383 - d_rand()) / 2;
	}
	return 2;
}

extern "C" int xl_preview_water_frame(int object_index)
{
	if (object_index < 0 || object_index > Highest_object_index) return 0;
	auto &obj = Objects[object_index];
	if (obj.type != OBJ_PLAYER || obj.id != Player_num || !xl_preview_water_segment(obj.segnum)) return 0;
	const auto &thrust = obj.mtype.phys_info.thrust;
	if (!thrust.x && !thrust.y && !thrust.z) return 0;
	// Physical turbulence affects orientation: use saved simulation RNG, never FX
	char location[] = "XL water";
	const int divisor = get_seg_masks(&obj.pos, obj.segnum, obj.size, location, __LINE__).sidemask ? 2 : 8;
	obj.mtype.phys_info.rotvel.x = (16383 - d_rand()) / divisor;
	obj.mtype.phys_info.rotvel.z = (16383 - d_rand()) / divisor;
	return 1;
}

// Stock type 2 means texture water; XL also uses it for segment water
extern "C" int xl_preview_water_sound(int object_index, int side, int contact_sound)
{
	if (object_index < 0 || object_index > Highest_object_index) return contact_sound;
	const auto &obj = Objects[object_index];
	if (!xl_preview_water_segment(obj.segnum) || side < 0 || side >= 6) return contact_sound;
	const auto texture = Segments[obj.segnum].sides[side].tmap_num;
	if (TmapInfo[texture].damage || (TmapInfo[texture].flags & TMI_WATER)) return contact_sound;
	const auto &thrust = obj.mtype.phys_info.thrust;
	return thrust.x || thrust.y || thrust.z ? SOUND_SHIP_IN_WATER : -1;
}

extern "C" int xl_preview_fluid_loop(int object_index, int sound, int playing)
{
	if (object_index < 0 || object_index > Highest_object_index) return playing;
	// Preserve the classic one-loop behavior outside water and on classic builds
	const bool fluid = xl_level_extensions_active() || playing == SOUND_SHIP_IN_WATER + 1 || playing == SOUND_LAVAFALL_HISS + 1;
	// Native reset/restore can remove the sound while the frame-local marker survives
	if (fluid && playing && !xl_linked_sound_count(object_index, playing - 1, 0)) playing = 0;
	if (fluid && playing && playing != sound + 1) {
		digi_kill_sound_linked_to_object(object_index);
		playing = 0;
	}
	if (sound >= 0 && !playing) {
		digi_link_sound_to_object3(sound, object_index, 1, F1_0, i2f(256), -1, -1);
		if (!fluid || xl_linked_sound_count(object_index, sound, 0)) playing = sound + 1;
	}
	return playing;
}

extern "C" const char *xl_preview_level_path(const char *filename)
{
	return !pending_level.empty() && pending_level == filename ? translated_path() : filename;
}

extern "C" int xl_loading_extended_triggers(void)
{
	return loading_extended_triggers;
}
extern "C" int xl_loading_sentinel_powerup(int type, int id, int control, int movement, int render, int flags)
{
	return loading_object_capacity && !(Game_mode & GM_MULTI) &&
	       xl_compat::sentinel_fusion_header(type, id, control, movement, render, flags);
}
extern "C" int xl_loading_level_extensions(void)
{
	return loading_object_capacity != 0;
}
extern "C" void xl_initialize_loaded_powerup_animation(object *obj)
{
	if (!loading_object_capacity || (Game_mode & GM_MULTI) || !obj ||
	    !xl_compat::stationary_powerup_animation_fallback(obj->type, obj->id, obj->control_type, obj->movement_type,
	                                                      obj->render_type, obj->flags, obj->rtype.vclip_info.vclip_num)) return;
	// Incoming dependency validation has already checked both retained definitions
	obj->rtype.vclip_info.vclip_num = Powerup_info[obj->id].vclip_num;
	obj->rtype.vclip_info.frametime = Vclip[obj->rtype.vclip_info.vclip_num].frame_time;
	obj->rtype.vclip_info.framenum = 0;
	if (obj->id == POW_VULCAN_AMMO) obj->ctype.powerup_info.count = VULCAN_AMMO_AMOUNT;
}

extern "C" int xl_preserve_effect_position(int object_type)
{
	// Pinned VerifyPosition and FixObjectSegs exclude OBJ_EFFECT
	return object_type == 20 && !(Game_mode & GM_MULTI) && (loading_object_capacity || source);
}

extern "C" int xl_loading_inert_trigger(int type)
{
	// Every translated XL level has an active object-capacity scope while loading
	return loading_object_capacity && (type == 25 || type == 29 || type == 30 || type == 32 || type == 33 || type == 34 || type == 36);
}

extern "C" int object_capacity(void)
{
	if (loading_object_capacity) return loading_object_capacity;
	return xl_level_extensions_active() ? static_cast<int>(xl_object_capacity_for_count(source->objects.size())) : DXX_CLASSIC_MAX_OBJECTS;
}

extern "C" int xl_loading_wide_walls(void)
{
	return loading_wide_walls;
}

extern "C" const int *xl_level_geometry_corners(int segment, int side)
{
	if (!explicit_geometry || segment < 0 || std::size_t(segment) >= explicit_geometry->segments.size()) return nullptr;
	return explicit_geometry->segments[segment].sides[side].corners.data();
}

extern "C" unsigned xl_level_geometry_vertex_mask(int segment)
{
	if (!explicit_geometry || segment < 0 || std::size_t(segment) >= explicit_geometry->segments.size()) return 0xff;
	unsigned mask = 0;
	for (int i = 0; i < 8; ++i)
		if (explicit_geometry->segments[segment].vertices[i] < 0xfff8) mask |= 1u << i;
	return mask;
}

extern "C" int xl_preview_pilot_active(void)
{
	return admitted_pilot && source && !(Game_mode & GM_MULTI);
}

extern "C" int xl_runtime_active(void)
{
	// Loaded XL extensions, not a particular mission or build capability
	return (source || classic_ambient) && Game_wind && !(Game_mode & GM_MULTI);
}

extern "C" void xl_camera_controller_bind_level(void)
{
	if (!source) {
		xl_camera_controller_clear();
		return;
	}
	try {
		xl_camera_controller_load(*source);
		xl_camera_renderer_load(*source);
	} catch (const std::exception &error) {
		Error("Cannot bind XL camera controller: %s", error.what());
	}
}

#ifdef DXX_XL_NAVIGATION_FIXTURE
// The isolated public fixture supplies the geometry from its loaded demo.
// A test-only inventory enables native XL wall dispatch in that process.
extern "C" int xl_navigation_contact_fixture(int destination)
{
	if (source || destination < 0 || destination >= Num_segments || Num_triggers >= MAX_TRIGGERS || Num_triggers >= 127)
		return -1;
	source = std::make_unique<xl_compat::Inventory>();
	source->segments.resize(Num_segments);
	const int index = Num_triggers++;
	auto &contact = Triggers[index];
	contact = {};
	contact.type = 14;
	contact.time = -1;
	contact.num_links = 1;
	contact.seg[0] = destination;
	return index;
}
#endif

extern "C" int xl_level_extensions_active(void)
{
	return source && !(Game_mode & GM_MULTI);
}

extern "C" int xl_secret_restore_clock(int ordinal, int64_t saved_epoch, int64_t *clock)
{
	if (!Current_mission || !ordinal || ordinal > Last_level || ordinal < Last_secret_level) return 0;
	try {
		const char *filename = ordinal > 0 ? Level_names[ordinal - 1] : Secret_level_names[-ordinal - 1];
		// The incoming member owns the clock, including in mixed classic/XL campaigns
		if (!(Game_mode & GM_MULTI)) {
			if (open_extended_level(filename)) *clock = saved_epoch;
			else {
				const auto bytes = read_classic_member(filename, ordinal);
				if (!bytes.empty() && xl_compat::classic_effect_layout(xl_compat::inspect_mission_level(bytes))) *clock = saved_epoch;
			}
		}
		return 1;
	} catch (const std::exception &error) {
		con_printf(CON_URGENT, "XL secret restore: %s\n", error.what());
		return 0;
	}
}

extern "C" void xl_initialize_static_robot(int object_number, int behavior)
{
	if (!xl_level_extensions_active() || source->level_version < 21 || behavior != 135 ||
	    object_number < 0 || object_number > Highest_object_index || Objects[object_number].type != OBJ_ROBOT) return;
	// Pinned InitAIObject handles AIB_STATIC before ordinary AI initialization
	Objects[object_number].control_type = CT_NONE;
	Objects[object_number].movement_type = MT_NONE;
}

extern "C" int xl_speed_boost_destination_valid(const int32_t point[3])
{
	if (!source || !point) return 0;
	const auto matches = [&](const xl_compat::Trigger &action) {
		if (action.type != 15 || action.targets.empty()) return false;
		const auto &target = action.targets[0];
		if (target[0] < 0 || target[0] >= Num_segments || target[1] < 0 || target[1] >= 6) return false;
		const auto side = xl_compat::compile_classic_lighting_side(target[0], target[1]);
		return std::equal(side.center.begin(), side.center.end(), point);
	};
	for (const auto &action : source->triggers)
		if (matches(action)) return 1;
	for (const auto &record : source->object_trigger_records)
		if (matches(record.action)) return 1;
	return 0;
}

extern "C" int xl_speed_boost_segment(int segment)
{
	if (!source || segment < 0 || static_cast<std::size_t>(segment) >= source->segments.size()) return 0;
	return source->segments[segment].function == (source->level_version >= 21 ? 9 : 11);
}

extern "C" int xl_spawn_targets_valid(const xl_spawn_point *points, int count)
{
	if (!source || !points || count != XL_SPAWN_SLOTS) return 0;
	const auto matches = [&](const xl_compat::Trigger &action) {
		if (action.type != 28 || action.targets.empty()) return false;
		for (int slot = 0; slot < count; ++slot) {
			const auto &target = action.targets[slot % action.targets.size()];
			if (points[slot].segment != target[0] || points[slot].side != target[1]) return false;
		}
		return true;
	};
	for (const auto &action : source->triggers)
		if (matches(action)) return 1;
	for (const auto &record : source->object_trigger_records)
		if (matches(record.action)) return 1;
	return 0;
}

extern "C" int xl_level_segment_group(int segment)
{
	return source && segment >= 0 && static_cast<std::size_t>(segment) < source->segments.size() ? source->segments[segment].group : 0;
}

extern "C" int xl_level_segment_owner(int segment)
{
	return source && segment >= 0 && static_cast<std::size_t>(segment) < source->segments.size() ? source->segments[segment].owner : -1;
}

extern "C" int xl_level_trigger_state_required(void)
{
	// Surface scraping carries a simulation clock even in otherwise ordinary XL geometry
	return source != nullptr;
}

extern "C" uint64_t xl_level_trigger_identity(void)
{
	if (!source) return 0;
	std::uint64_t identity = UINT64_C(14695981039346656037);
	const auto field = [&](int value) {
		for (unsigned shift = 0; shift < 32; shift += 8) {
			identity ^= (std::uint32_t(value) >> shift) & 255;
			identity *= UINT64_C(1099511628211);
		}
	};
	field(source->level_version);
	field(source->game_version);
	for (unsigned index = 0; index < source->objects.size(); ++index) {
		const auto &object = source->objects[index];
		if (object.render != 13 && object.render != 11) continue;
		field(int(index));
		for (int value : { object.type, object.reader_id, object.control, object.movement, object.render, object.segment }) field(value);
		for (int value : object.position) field(value);
		if (object.render == 11)
			for (int value : object.orientation) field(value);
		for (int value : object.render_data) field(value);
	}
	field(source->countdown);
	// Earlier generator saves used pre-initialization row selection. Reject those
	// states rather than reinterpret their pending spawns with different definitions
	if (!source->matcens.empty() || !source->equipment.empty()) field(0x584c5032);
	if (source->level_version >= 25) {
		// These layouts were never admitted with the older identity. Keep earlier
		// save identities unchanged while binding new saves to the added layout data
		field(static_cast<int>(source->fog_settings.size()));
		for (const auto &fog : source->fog_settings)
			for (int value : fog) field(value);
		for (const auto &segment : source->segments) {
			for (int value : { segment.function, segment.producer, segment.value, segment.flags, segment.properties, segment.damage[0], segment.damage[1] }) field(value);
			for (const auto &side : segment.sides)
				for (int corner : side.corners) field(corner);
		}
	}
	// New nonzero modern profiles bind every ordered raw pair, including zero rooms
	// Existing all-zero identities remain unchanged; no save schema or mutable state
	if (xl_compat::modern_runtime_layout(*source) && std::any_of(source->segments.begin(), source->segments.end(), [](const xl_compat::Segment &segment) { return segment.damage[0] || segment.damage[1]; })) {
		field(0x584c5344);
		field(static_cast<int>(source->segments.size()));
		for (const auto &segment : source->segments) {
			field(segment.damage[0]);
			field(segment.damage[1]);
		}
	}
	// Earned light snapshots must belong to the same geometry and authored contributions
	field(static_cast<int>(source->vertices.size()));
	field(static_cast<int>(source->segments.size()));
	for (const auto &vertex : source->vertices)
		for (int value : vertex) field(value);
	for (const auto &segment : source->segments) {
		field(segment.light);
		for (int vertex : segment.vertices) field(vertex);
		for (const auto &side : segment.sides)
			for (int value : side.uvl) field(value);
	}
	field(static_cast<int>(source->light_indices.size()));
	field(static_cast<int>(source->delta_lights.size()));
	for (const auto &index : source->light_indices)
		for (int value : index) field(value);
	for (const auto &delta : source->delta_lights)
		for (int value : delta) field(value);
	field(static_cast<int>(source->flicker_lights.size()));
	for (const auto &flicker : source->flicker_lights)
		for (int value : flicker) field(value);
	const bool boosts = std::any_of(source->triggers.begin(), source->triggers.end(), [](const xl_compat::Trigger &action) { return action.type == 15; }) ||
	                    std::any_of(source->object_trigger_records.begin(), source->object_trigger_records.end(), [](const xl_compat::ObjectTrigger &record) { return record.action.type == 15; });
	const bool spawns = std::any_of(source->triggers.begin(), source->triggers.end(), [](const xl_compat::Trigger &action) { return action.type == 28; }) ||
	                    std::any_of(source->object_trigger_records.begin(), source->object_trigger_records.end(), [](const xl_compat::ObjectTrigger &record) { return record.action.type == 28; });
	if (boosts || spawns || xl_boss_authored_count() || !source->equipment.empty()) {
		field(xl_boss_authored_count());
		field(static_cast<int>(source->vertices.size()));
		field(static_cast<int>(source->segments.size()));
		field(static_cast<int>(source->walls.size()));
		field(static_cast<int>(source->objects.size()));
		for (const auto &vertex : source->vertices)
			for (int value : vertex) field(value);
		for (const auto &segment : source->segments) {
			field(segment.group);
			if (boosts || spawns) field(segment.function);
			for (int child : segment.children) field(child);
			for (int vertex : segment.vertices) field(vertex);
		}
		for (const auto &wall : source->walls)
			for (int value : { wall.segment, wall.side, wall.type, wall.flags, wall.state }) field(value);
		for (std::size_t i = 0; i < source->objects.size(); ++i) {
			const auto &object = source->objects[i];
			if (object.type == OBJ_ROBOT || !source->equipment.empty()) {
				field(static_cast<int>(i));
				if (!source->equipment.empty()) field(object.type);
				field(object.id);
				field(object.segment);
				for (int value : object.position) field(value);
			}
		}
	}
	if (!source->equipment.empty()) {
		field(static_cast<int>(source->equipment.size()));
		for (const auto &row : source->equipment)
			for (int value : row) field(value);
		for (const auto &segment : source->segments) {
			field(segment.function);
			field(segment.producer);
			field(segment.owner);
		}
	}
	if (!source->matcens.empty()) {
		field(static_cast<int>(source->matcens.size()));
		for (const auto &row : source->matcens)
			for (int value : row) field(value);
		for (const auto &segment : source->segments) {
			field(segment.function);
			field(segment.producer);
		}
		for (const auto &object : source->objects)
			if (object.type == OBJ_ROBOT) field(object.id);
	}
	field(static_cast<int>(source->triggers.size()));
	for (const auto &trigger : source->triggers) {
		for (int value : { trigger.type, trigger.flags, trigger.value, trigger.time, static_cast<int>(trigger.targets.size()) }) field(value);
		for (const auto &target : trigger.targets) {
			field(target[0]);
			field(target[1]);
		}
	}
	if (source->object_triggers) {
		field(source->object_triggers);
		for (const auto &entry : source->object_trigger_records) {
			field(entry.object);
			const auto &action = entry.action;
			for (int value : { action.type, action.flags, action.value, action.time, static_cast<int>(action.targets.size()) }) field(value);
			for (const auto &target : action.targets) {
				field(target[0]);
				field(target[1]);
			}
			if (entry.object >= 0) {
				field(source->objects[entry.object].type);
				field(source->objects[entry.object].id);
			}
		}
	}
	return identity;
}

extern "C" void xl_preview_complete_pilot(void)
{
	if (xl_preview_pilot_active()) completed_pilot = true;
}

extern "C" int xl_preview_pilot_completed(void)
{
	return completed_pilot;
}

extern "C" void xl_preview_trigger_result(int trigger, int shot, int result)
{
	if (!xl_preview_pilot_active() || trigger < 0 || trigger >= Num_triggers || trigger >= int(activated_triggers.size())) return;
	if (result && !(Triggers[trigger].type == TT_EXIT && completed_pilot)) return;
	if (activated_triggers[trigger]) return;
	activated_triggers[trigger] = true;
	con_printf(CON_DEBUG, "XL pilot trigger=%d type=%d shot=%d links=%d\n", trigger, Triggers[trigger].type, shot, Triggers[trigger].num_links);
}

extern "C" uint64_t xl_preview_trigger_mask(void)
{
	uint64_t mask = 0;
	for (unsigned index = 0; index < 64; ++index)
		if (activated_triggers[index]) mask |= uint64_t(1) << index;
	return mask;
}

extern "C" int xl_preview_trigger_activated(int index)
{
	return index >= 0 && index < int(activated_triggers.size()) && activated_triggers[index];
}

extern "C" int xl_door_is_free(int segment_index, int side)
{
	if (!source || source->game_version != 40 || (Game_mode & GM_MULTI)) return -1;
	if (segment_index < 0 || segment_index >= Num_segments || side < 0 || side >= 6) return 0;
	auto &front = Segments[segment_index];
	const int child = front.children[side], wall = front.sides[side].wall_num;
	if (child < 0 || child >= Num_segments || wall < 0 || std::size_t(wall) >= source->walls.size()) return 0;
	if (!xl_compat::modern_runtime_layout(*source) && !(source->walls[wall].flags & 256)) return -1;
	const int connected = find_connect_side(&front, &Segments[child]);
	if (connected < 0 || connected >= 6) return 0;
	struct World {
		int segment;
		std::array<xl_compat::ParticleSide, 2> sides;
		int first() const
		{
			return Segments[segment].objects;
		}
		int next(int object) const
		{
			return Objects[object].next;
		}
		int type(int object) const
		{
			return Objects[object].type;
		}
		bool pokes(int object, bool back) const
		{
			const auto &owner = Objects[object];
			const auto &plane = sides[back ? 1 : 0];
			return xl_compat::door_sphere_pokes(owner.size, plane.faces, plane.pokes_out, [&](unsigned face) {
				return xl_compat::particle_plane_distance({ owner.pos.x, owner.pos.y, owner.pos.z }, plane, face);
			});
		}
	} world{ segment_index, { xl_compat::compile_particle_side(segment_index, side, xl_compat::compile_classic_lighting_side(segment_index, side)), xl_compat::compile_particle_side(child, connected, xl_compat::compile_classic_lighting_side(child, connected)) } };
	return !xl_compat::door_is_blocked(world, (source->walls[wall].flags & 256) != 0);
}

extern "C" int xl_preview_texture_emitter(int segment_number, int side_number, xl_texture_emitter *emitter)
{
	if (emitter) *emitter = {};
	// The water pilot retains its previously qualified presentation profile
	const auto *classic = xl_prepared_classic_lighting();
	if (!emitter || (!source && !classic) || admitted_water_arena || Game_mode & GM_MULTI || segment_number < 0 || segment_number >= Num_segments || side_number < 0 || side_number >= 6) return 0;
	if (source) {
		const auto &authored_segment = source->segments.at(segment_number);
		if (!xl_compat::skybox_corona_segment_enabled(authored_segment.function, xl_compat::segment_property_bits(source->level_version, authored_segment))) return 0;
	}
	const auto &side = Segments[segment_number].sides[side_number];
	if (side.wall_num >= 0) {
		if (side.wall_num >= Num_walls) return 0;
		const auto &w = Walls[side.wall_num];
		if (w.type == WALL_BLASTABLE || w.type == WALL_DOOR || w.type == WALL_OPEN || w.type == WALL_CLOAKED || w.flags & (WALL_BLASTED | WALL_ILLUSION_OFF)) return 0;
	}
	if (Light_subtracted[segment_number] & (1 << side_number)) return 0;
	const auto light = [](int texture) {
		int brightness = 0;
		if (xl_prepared_texture_brightness(texture, &brightness)) return int32_t(brightness);
		for (const auto &entry : xl_compat::texture_brightness)
			if (entry.texture == texture) return entry.brightness;
		return int32_t(0);
	};
	int texture = side.tmap_num2 & 0x3fff;
	float intensity = 1;
	if (!texture || light(texture) < F1_0 / 8) {
		texture = side.tmap_num;
		if (!light(texture)) return 0;
		intensity = 0.5f;
	}
	// Pinned XL FaceHasCorona exclusions and bright strip-light scale
	switch (texture) {
		case 0:
		case 6:
		case 302:
		case 348:
		case 349:
		case 353:
		case 356:
		case 357:
		case 358:
		case 359:
		case 360:
		case 361:
		case 432:
		case 433:
		case 434: return 0;
		case 404:
		case 405:
		case 406:
		case 407:
		case 408:
		case 409: intensity *= 2; break;
		default: break;
	}
	if (texture < 0 || texture >= NumTextures) return 0;
	const auto bitmap = Textures[texture].index;
	if (bitmap >= Num_bitmap_files) return 0;
	const char *name = piggy_game_bitmap_name(&GameBitmaps[bitmap]);
	if (!name || std::strstr(name, "metl") || std::strstr(name, "rock") || std::strstr(name, "water")) return 0;
	if (classic || source->texture_colors.empty()) {
		if (!xl_prepared_companion_texture_rgb(texture, emitter->rgb)) return 0;
	} else {
		if (std::size_t(texture) >= source->texture_colors.size()) return 0;
		for (unsigned c = 0; c < 3; ++c) emitter->rgb[c] = float(source->texture_colors[texture].rgb[c]);
	}
	emitter->texture = texture;
	emitter->intensity = intensity;
	return 1;
}

void xl_compat::skybox_corona_native_controls()
{
	if (!source) throw std::runtime_error("Corona segment controls require a loaded XL source");
	int selected = -1, selected_side = -1;
	xl_texture_emitter expected{};
	for (int segment = 0; segment < Num_segments && selected < 0; ++segment)
		for (int side = 0; side < 6; ++side)
			if (xl_preview_texture_emitter(segment, side, &expected)) {
				selected = segment;
				selected_side = side;
				break;
			}
	if (selected < 0) throw std::runtime_error("Corona segment controls require an eligible loaded emitter");
	auto &segment = source->segments.at(selected);
	struct Restore {
		Segment &segment;
		Segment saved;
		int version = source->level_version;
		~Restore()
		{
			segment = saved;
			source->level_version = version;
		}
	} restore{ segment, segment };
	unsigned cases = 0;
	for (int version : { 20, 21, 27 })
		for (int function : { 0, 10, 16 })
			for (int properties : { 0, 1, 16, 32, 60, 127 }) {
				source->level_version = version;
				segment.function = function;
				segment.properties = properties;
				xl_texture_emitter actual{};
				const bool enabled = function != 10 && !(version < 21 ? function == 16 : properties & 16);
				const bool outdoors = version < 21 ? function == 16 : (properties & 16) != 0;
				if ((xl_preview_outdoors_segment(selected) != 0) != outdoors || xl_preview_outdoors_segment(-1) || xl_preview_outdoors_segment(Num_segments))
					throw std::runtime_error("Loaded outdoors lighting flag differs from authored semantics");
				const bool found = xl_preview_texture_emitter(selected, selected_side, &actual) != 0;
				if (found != enabled || (found && (actual.texture != expected.texture || actual.intensity != expected.intensity || !std::equal(actual.rgb, actual.rgb + 3, expected.rgb))))
					throw std::runtime_error("Loaded corona segment exclusion differs from authored semantics");
				if (!found && (actual.texture || actual.intensity || actual.rgb[0] || actual.rgb[1] || actual.rgb[2]))
					throw std::runtime_error("Excluded corona retained emitter output");
				++cases;
			}
	// Exercise the loaded material compiler with a base-only light
	auto &surface = Segments[selected].sides[selected_side];
	struct RestoreOverlay {
		decltype(surface.tmap_num2) &target;
		decltype(surface.tmap_num2) saved;
		~RestoreOverlay()
		{
			target = saved;
		}
	} restore_overlay{ surface.tmap_num2, surface.tmap_num2 };
	surface.tmap_num2 = 0;
	TextureBrightnessTable strengths{};
	strengths.at(surface.tmap_num) = 65536;
	TextureRgbTable colors{};
	colors.at(surface.tmap_num) = { 1, 1, 1 };
	for (int version : { 20, 27 })
		for (bool outdoors : { false, true }) {
			source->level_version = version;
			segment.function = version < 21 && outdoors ? 16 : 0;
			segment.properties = version >= 21 && outdoors ? segment_outdoors : 0;
			const auto lights = compile_classic_geometry_lights(strengths, colors);
			const auto light = std::find_if(lights.begin(), lights.end(), [&](const auto &entry) { return entry.segment == selected && entry.side == selected_side; });
			if (light == lights.end() || light->material.ambient != outdoors || light->material.brightness != 1)
				throw std::runtime_error("Loaded outdoors light material is not face-local");
			if (outdoors) {
				const std::vector<std::vector<bool>> visible(Num_segments, std::vector<bool>(Num_vertices, true));
				ClassicAmbientLighting ambient({ *light }, visible);
				const auto gathered = ambient.gather(ClassicAmbientProfile{});
				unsigned lit = 0;
				for (int vertex = 0; vertex < Num_vertices; ++vertex) {
					bool own = false;
					for (int corner = 0; corner < 4; ++corner)
						own |= Segments[selected].verts[Side_to_verts_int[selected_side][corner]] == vertex;
					const bool colored = gathered.at(vertex) != Rgb{};
					if (colored != own) throw std::runtime_error("Outdoors ambient light escaped its face or lost a source vertex");
					lit += colored;
				}
				if (lit != 4) throw std::runtime_error("Outdoors ambient control requires four lit source vertices");
				ambient.set_source_state(0, false, 0);
				const auto disabled = ambient.gather(ClassicAmbientProfile{});
				if (std::any_of(disabled.begin(), disabled.end(), [](const auto &color) { return color != Rgb{}; }))
					throw std::runtime_error("Disabled outdoors source retained ambient color");
			}
		}
	{
		struct RestoreSkybox {
			~RestoreSkybox()
			{
				bind_skybox_render(*source);
			}
		} restore_skybox;
		auto boxed = *source;
		boxed.level_version = 23;
		boxed.segments.at(selected).function = 10;
		bind_skybox_render(boxed);
		const auto lights = compile_classic_geometry_lights(strengths, colors);
		if (std::any_of(lights.begin(), lights.end(), [&](const auto &light) { return light.segment == selected; }))
			throw std::runtime_error("Skybox face remained an ambient light source");
	}
	con_printf(CON_NORMAL, "XL corona/outdoors controls: %u flags, four materials, face-local ambient colors, disabled source and skybox exclusion passed", cases);
}

extern "C" int xl_preview_corona_geometry(int segment_number, int side_number, const int32_t eye[3], int eye_segment,
                                          int32_t center[3], int32_t *radius, float *facing)
{
	if ((!source && !xl_prepared_classic_lighting()) || segment_number < 0 || segment_number >= Num_segments || side_number < 0 || side_number >= 6 || eye_segment < 0 || eye_segment >= Num_segments) return 0;
	auto &seg = Segments[segment_number];
	if (!(WALL_IS_DOORWAY(&seg, side_number) & WID_RENDER_FLAG)) return 0;
	vms_vector point{}, inside{}, observer{ eye[0], eye[1], eye[2] }, direction{}, normals[2];
	compute_center_point_on_side(&point, &seg, side_number);
	compute_segment_center(&inside, &seg);
#ifdef COMPACT_SEGS
	get_side_normals(&seg, side_number, &normals[0], &normals[1]);
#else
	normals[0] = seg.sides[side_number].normals[0];
	normals[1] = seg.sides[side_number].normals[1];
#endif
	vm_vec_normalized_dir(&direction, &observer, &point);
	const fix cosine = (std::max) (vm_vec_dot(&direction, &normals[0]), vm_vec_dot(&direction, &normals[1]));
	if (cosine <= 0) return 0;
	// Place the sprite just inside the surface to avoid depth fighting
	point.x += (inside.x - point.x) / 256;
	point.y += (inside.y - point.y) / 256;
	point.z += (inside.z - point.z) / 256;
	fvi_query query{};
	query.p0 = &observer;
	query.p1 = &point;
	query.startseg = eye_segment;
	query.thisobjnum = -1;
	query.flags = FQ_TRANSWALL;
	fvi_info hit{};
	if (find_vector_intersection(&query, &hit) != HIT_NONE) return 0;
	int vertices[4];
	get_side_verts(vertices, segment_number, side_number);
	fix extent = (std::numeric_limits<fix>::max)();
	for (unsigned i = 0; i < 4; ++i)
		extent = (std::min) (extent, vm_vec_dist(&Vertices[vertices[i]], &Vertices[vertices[(i + 1) % 4]]));
	if (extent <= 0) return 0;
	center[0] = point.x;
	center[1] = point.y;
	center[2] = point.z;
	*radius = extent / 2;
	*facing = std::sqrt(float(cosine) / F1_0);
	return 1;
}

static std::optional<xl_compat::ParticleQuad> wall_glare_quad(int segment_number, int side_number, const xl_texture_emitter &emitter)
{
	using Point = std::array<float, 3>;
	const auto view_point = [](const vms_vector &world) -> Point {
		g3s_point view{};
		g3_rotate_point(&view, &world);
		return { float(view.p3_vec.x) / 65536.f, float(view.p3_vec.y) / 65536.f, float(view.p3_vec.z) / 65536.f };
	};
	const auto dot = [](const Point &a, const Point &b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
	const auto length = [&](const Point &point) { return std::sqrt(dot(point, point)); };
	const auto scale = [](const Point &point, float factor) -> Point { return { point[0] * factor, point[1] * factor, point[2] * factor }; };
	int vertices[4];
	get_side_verts(vertices, segment_number, side_number);
	std::array<Point, 4> corners{};
	for (unsigned i = 0; i < corners.size(); ++i) corners[i] = view_point(Vertices[vertices[i]]);
	vms_vector center_world{};
	compute_center_point_on_side(&center_world, &Segments[segment_number], side_number);
	const auto center = view_point(center_world);
	Point u{}, v{};
	for (unsigned axis = 0; axis < 3; ++axis) {
		u[axis] = (corners[1][axis] + corners[2][axis] - corners[0][axis] - corners[3][axis]) * .25f;
		v[axis] = (corners[0][axis] + corners[1][axis] - corners[2][axis] - corners[3][axis]) * .25f;
	}
	Point normal{ v[1] * u[2] - v[2] * u[1], v[2] * u[0] - v[0] * u[2], v[0] * u[1] - v[1] * u[0] };
	const float u_length = length(u), v_length = length(v), normal_length = length(normal), center_length = length(center);
	if (!(u_length > 0 && v_length > 0 && normal_length > 0 && center_length > 0)) return {};
	const auto eye = scale(center, -1.f / center_length);
	normal = scale(normal, (dot(eye, normal) >= 0 ? 1.f : -1.f) / normal_length);
	const float shorter_axis = (std::min) (u_length, v_length);
	// Widen the face-aligned glare using its two axes and the view direction
	const auto expand = [&](Point axis, float extent) {
		const float along_normal = -shorter_axis * dot(eye, axis) / extent;
		for (unsigned i = 0; i < 3; ++i) axis[i] += normal[i] * along_normal;
		const float along_eye = dot(eye, axis);
		for (unsigned i = 0; i < 3; ++i) axis[i] = 1.8f * (axis[i] + eye[i] * along_eye);
		return axis;
	};
	u = expand(u, u_length);
	v = expand(v, v_length);
	const float intensity = .5f * emitter.intensity * std::sqrt((std::max) (0.f, dot(eye, normal)));
	constexpr std::array<std::array<float, 2>, 4> uv{ { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } } };
	xl_compat::ParticleQuad quad{};
	quad.blend = xl_compat::ParticleBlend::additive;
	for (unsigned i = 0; i < quad.vertices.size(); ++i) {
		auto &vertex = quad.vertices[i];
		for (unsigned axis = 0; axis < 3; ++axis)
			vertex.position[axis] = center[axis] + (1 - 2 * uv[i][1]) * u[axis] + (1 - 2 * uv[i][0]) * v[axis];
		vertex.position[2] = -vertex.position[2];
		vertex.uv = uv[i];
		vertex.color = { emitter.rgb[0] * intensity, emitter.rgb[1] * intensity, emitter.rgb[2] * intensity, 1 };
	}
	return quad;
}

extern "C" void xl_preview_render_emitters(const short *segments, int count, const int32_t eye[3], int eye_segment)
{
	if (!PlayerCfg.XlWallLightGlow || (!source && !xl_prepared_classic_lighting()) || Game_mode & GM_MULTI) return;
	const auto *glare = xl_prepared_powerup_glare_image();
	std::vector<xl_compat::ParticleQuad> quads;
	for (int i = 0; i < count; ++i) {
		for (int side = 0; side < 6; ++side) {
			xl_texture_emitter emitter{};
			if (!xl_preview_texture_emitter(segments[i], side, &emitter)) continue;
			int32_t center[3], radius;
			float facing;
			if (!xl_preview_corona_geometry(segments[i], side, eye, eye_segment, center, &radius, &facing)) continue;
			ogl_record_xl_corona_depth();
			if (glare && glare->texture) {
				if (auto quad = wall_glare_quad(segments[i], side, emitter)) {
					quads.push_back(*quad);
					continue;
				}
			}
			corona_draws += ogl_draw_xl_corona(center, radius, emitter.rgb, emitter.intensity * facing * 0.5f);
		}
	}
	if (quads.empty()) return;
	xl_particle_soft_begin_scene();
	try {
		glare->texture->draw_wall_glare(quads.data(), quads.size());
		corona_textured_draws += quads.size();
		corona_draws += quads.size();
	} catch (const std::runtime_error &error) {
		con_printf(CON_URGENT, "XL textured wall glare: %s", error.what());
	}
	xl_particle_soft_end_scene();
}

extern "C" uint64_t xl_preview_corona_draws(void)
{
	return corona_draws;
}

extern "C" uint64_t xl_preview_corona_textured_draws(void)
{
	return corona_textured_draws;
}

extern "C" void xl_preview_record_corona_depth(int enabled, int classic_requested)
{
	if (!enabled) ++corona_depth_failures;
	if (classic_requested) ++corona_classic_requested_draws;
}

extern "C" uint64_t xl_preview_corona_classic_requested_draws(void)
{
	return corona_classic_requested_draws;
}

extern "C" uint64_t xl_preview_corona_depth_failures(void)
{
	return corona_depth_failures;
}

extern "C" int xl_preview_room_light(int segment, int32_t *r, int32_t *g, int32_t *b)
{
	if (!source || segment < 0 || std::size_t(segment) >= room_ambient.size() ||
	    !source->segments[segment].ambient_light[0] || option("-xl-preview-stock-materials")) return 0;
	const auto &color = room_ambient[segment];
	*r = int32_t(color[0] * 65536);
	*g = int32_t(color[1] * 65536);
	*b = int32_t(color[2] * 65536);
	return 1;
}

extern "C" void xl_preview_vertex(int vertex, int32_t light, int32_t *r, int32_t *g, int32_t *b)
{
	xl_compat::Rgb classic_color;
	const bool classic = xl_classic_lighting_color(vertex, classic_color.data()) != 0;
	if (!classic && (!source || vertex < 0 || std::size_t(vertex) >= source->vertex_colors.size())) return;
	try {
		xl_compat::VertexLighting input;
		if (classic) input.ambient = classic_color;
		else if (!rebuilt_ambient.empty()) input.ambient = rebuilt_ambient.at(vertex);
		else
			for (unsigned i = 0; i < 3; ++i) input.ambient[i] = float(source->vertex_colors[vertex].rgb[i]);
		if (face_ambient)
			for (unsigned i = 0; i < 3; ++i) input.ambient[i] = (std::max) (input.ambient[i], (*face_ambient)[i]);
		input.static_light = light;
		const auto &dynamic = dynamic_vertices.at(vertex);
		input.dynamic_light = dynamic.intensity;
		input.dynamic_color = dynamic.color;
		input.has_dynamic_color = dynamic.has_color;
		input.extra_game_info = true;
		input.vertex_brightness = brightness.at(vertex);
		input.flashing = Control_center_destroyed || Seismic_tremor_magnitude;
		input.flash_scale = flash_scale;
		// XL FlashFrame keeps the reactor branch at least one fixed-point unit
		if (Control_center_destroyed && !Seismic_tremor_magnitude && input.flash_scale == 0)
			input.flash_scale = 1;
		auto shaded = face_water_material ? xl_compat::shade_water_vertex(input, true) : xl_compat::shade_vertex(input);
		if (face_ambient && !face_water_material) xl_compat::apply_room_floor(shaded, *face_ambient);
		*r = int32_t(shaded.rgb[0] * 65536);
		*g = int32_t(shaded.rgb[1] * 65536);
		*b = int32_t(shaded.rgb[2] * 65536);
		++vertex_calls;
	} catch (const std::exception &error) {
		Error("XL preview lighting failed: %s", error.what());
	}
}

extern "C" uint64_t xl_preview_vertex_calls(void)
{
	return vertex_calls;
}

extern "C" int xl_preview_wall_is_doorway(int segment_index, int side)
{
	segment *seg = &Segments[segment_index];
	const int stock = xl_stock_wall_is_doorway(seg, side);
	if (!source || option("-xl-preview-stock-materials")) return stock;
	const int doorway = xl_wall_doorway(-1, segment_index, side);
	return doorway >= 0 ? doorway : stock;
}

static int water_boundary_function(int level_version, int function)
{
	if (level_version >= 21 || function < 7) return function;
	switch (function) {
		case 9: return 7;
		case 10: return 8;
		case 11: return 9;
		case 14: return 10;
		case 15: return 11;
		default: return 0;
	}
}

extern "C" void xl_preview_begin_face(int segment_number, int side)
{
	face_ambient = nullptr;
	face_alpha = -1;
	face_additive = false;
	face_water_material = false;
	flat_wall_palette = -1;
	if (!source || option("-xl-preview-stock-materials") || segment_number < 0 || segment_number >= Num_segments || side < 0 || side >= 6) return;
	if (!room_ambient.empty() && source->segments[segment_number].ambient_light[0]) face_ambient = &room_ambient[segment_number];
	const int index = Segments[segment_number].sides[side].wall_num;
	if (!xl_fog_active()) {
		xl_compat::WaterFace face;
		const auto &original = source->segments[segment_number];
		const int child = Segments[segment_number].children[side];
		face.water = xl_preview_water_segment(segment_number) != 0;
		face.has_child = child >= 0 && child < Num_segments;
		face.child_water = face.has_child && xl_preview_water_segment(child);
		face.function = water_boundary_function(source->level_version, original.function);
		face.child_function = face.has_child ? water_boundary_function(source->level_version, source->segments[child].function) : 0;
		face.has_wall = index >= 0 && index < Num_walls;
		// Match XL HasTexture, including its child-or-wall condition
		if (face.has_child || face.has_wall) {
			const auto &s = Segments[segment_number].sides[side];
			const auto fluid = [](int texture) { return texture >= 0 && texture < NumTextures && (TmapInfo[texture].damage || (TmapInfo[texture].flags & TMI_WATER)); };
			face.fluid_texture = fluid(s.tmap_num) || ((s.tmap_num2 & 0x3fff) && fluid(s.tmap_num2 & 0x3fff));
		}
		face_water_material = xl_compat::water_face_colored(face);
	}
	if (index < 0 || index >= Num_walls) return;
	const wall &w = Walls[index];
	// Flat surfaces have a separate material calculation
	if (w.type == WALL_CLOAKED || w.type == xl_compat::colored_wall_type) return;
	face_additive = (w.flags & xl_compat::wall_render_additive) != 0;
	const int c = w.cloak_value;
	face_alpha = c > 0 && c < xl_fade_levels ? float(xl_fade_levels - c) / xl_fade_levels : 1.0f;
}

extern "C" void xl_preview_end_face(void)
{
	face_ambient = nullptr;
	face_alpha = -1;
	face_additive = false;
	face_water_material = false;
	active_cloak_wall = -1;
	flat_wall_palette = -1;
}

extern "C" int xl_preview_water_portal(int segment_number, int side, int32_t points[4][3], float colors[4][4])
{
	if (!source || Game_mode & GM_MULTI || segment_number < 0 || segment_number >= Num_segments || side < 0 || side >= 6) return 0;
	const auto &segment = Segments[segment_number];
	const auto &face = segment.sides[side];
	// Wall-backed faces keep their normal visibility/material dispatch
	// -1 is a textured outer wall; -2 is the open external-exit boundary
	if (segment.children[side] == -1 || face.wall_num >= 0) return 0;
	xl_preview_begin_face(segment_number, side);
	if (!face_water_material) {
		xl_preview_end_face();
		return 0;
	}
	int vertices[4];
	get_side_verts(vertices, segment_number, side);
	for (int i = 0; i < 4; ++i) {
		// A rotated fan preserves the compiled 1-3 diagonal
		const int corner = (i + (face.type == SIDE_IS_TRI_13 ? 1 : 0)) % 4;
		const int vertex = vertices[corner];
		const auto &p = Vertices[vertex];
		points[i][0] = p.x;
		points[i][1] = p.y;
		points[i][2] = p.z;
		int32_t r = 0, g = 0, b = 0;
		// XL SetupFace leaves bTextured=true for a no-wall colored face
		xl_preview_vertex(vertex, face.uvls[corner].l, &r, &g, &b);
		colors[i][0] = float(r) / F1_0;
		colors[i][1] = float(g) / F1_0;
		colors[i][2] = float(b) / F1_0;
		colors[i][3] = 0.333f;
	}
	xl_preview_end_face();
	return 1;
}

extern "C" void xl_preview_draw_water_portal(int segment_number, int side)
{
	int32_t points[4][3];
	float colors[4][4];
	if (xl_preview_water_portal(segment_number, side, points, colors) && !xl_transparency_water(segment_number, side, points, colors)) ogl_draw_xl_water_portal(points, colors);
}

extern "C" void xl_preview_record_water_draw(int depth_enabled)
{
	++water_draws;
	if (!depth_enabled) ++water_depth_failures;
}

extern "C" uint64_t xl_preview_water_draws(void)
{
	return water_draws;
}

extern "C" uint64_t xl_preview_water_depth_failures(void)
{
	return water_depth_failures;
}

extern "C" float xl_preview_alpha(float stock_alpha)
{
	return face_alpha < 0 ? stock_alpha : face_alpha;
}

extern "C" int xl_preview_additive_face(void)
{
	return face_additive;
}

extern "C" int xl_preview_begin_cloak_face(int segment_number, int side)
{
	face_additive = false;
	if (!xl_level_extensions_active() || segment_number < 0 || segment_number >= Num_segments || side < 0 || side >= 6) return 0;
	const int index = Segments[segment_number].sides[side].wall_num;
	if (index < 0 || index >= Num_walls) return 0;
	const auto &wall = Walls[index];
	if (wall.type != WALL_CLOAKED && wall.state != WALL_DOOR_CLOAKING && wall.state != WALL_DOOR_DECLOAKING) return 0;
	face_additive = !option("-xl-preview-stock-materials") && (wall.flags & xl_compat::wall_render_additive);
	// Method-0 WallAlpha uses a flat face throughout both transition halves
	const int cloak = wall.cloak_value;
	face_alpha = cloak >= xl_fade_levels ? 0.0f : 1.0f - float(cloak) / xl_fade_levels;
	active_cloak_wall = index;
	return 1;
}

extern "C" int xl_preview_begin_flat_wall_face(int segment_number, int side, int doorway)
{
	flat_wall_palette = -1;
	if (xl_preview_begin_cloak_face(segment_number, side)) return 1;
	if (!(doorway & XL_WID_COLORED_FLAG) || option("-xl-preview-stock-materials") ||
	    !xl_level_extensions_active() || segment_number < 0 || segment_number >= Num_segments || side < 0 || side >= 6 ||
	    xl_camera_monitor_face(segment_number, side)) return 0;
	const int index = Segments[segment_number].sides[side].wall_num;
	if (index < 0 || index >= Num_walls) return 0;
	const auto &wall = Walls[index];
	if (wall.type != xl_compat::colored_wall_type) return 0;
	const float alpha = wall.hps ? std::fabs(1.0f - float(wall.hps) / (100 * F1_0))
	                             : 1.0f - float(colored_wall_default_transparency) / xl_fade_levels;
	if (alpha >= 1.0f) return 0;
	face_alpha = alpha;
	flat_wall_palette = static_cast<uint8_t>(wall.cloak_value);
	return 1;
}

extern "C" void xl_preview_flat_wall_color(float *red, float *green, float *blue)
{
	if (flat_wall_palette < 0) return;
	const auto *color = &gr_palette[flat_wall_palette * 3];
	*red = color[0] / 64.0f;
	*green = color[1] / 64.0f;
	*blue = color[2] / 64.0f;
}

extern "C" void xl_preview_record_cloak_draw(float alpha)
{
	if (active_cloak_wall < 0 || active_cloak_wall >= Num_walls) return;
	++cloak_draws;
	drawn_cloak_wall = active_cloak_wall;
	drawn_cloak_value = Walls[active_cloak_wall].cloak_value;
	drawn_cloak_alpha = alpha;
}
extern "C" uint64_t xl_preview_cloak_draws(void)
{
	return cloak_draws;
}
extern "C" int xl_preview_cloak_draw_wall(void)
{
	return drawn_cloak_wall;
}
extern "C" int xl_preview_cloak_draw_value(void)
{
	return drawn_cloak_value;
}
extern "C" float xl_preview_cloak_draw_alpha(void)
{
	return drawn_cloak_alpha;
}

extern "C" unsigned xl_preview_unresolved_emitters(void)
{
	return unresolved_emitters;
}

extern "C" void xl_preview_reset_player_thrust(void)
{
	player_thrust = {};
}

extern "C" void xl_preview_player_thrust(int player, int32_t x, int32_t y, int32_t z)
{
	if (player != Player_num) return;
	// Reference profile: ship 0 speed=1, damage model off gives 2*DriveDamage=1
	player_thrust = Player_is_dead ? vms_vector{} : vms_vector{ x, y, z };
}

extern "C" void xl_preview_muzzle_snapshot(int64_t current_time)
{
	muzzle_lights.clear();
	if (!source && !classic_ambient) return;
	// Called with the stock loop's timestamp, before its one queue-expiration pass
	// Pinned XL also narrows elapsed time to int16, including its wrap behavior
	constexpr fix duration = F1_0 / 3, scale = 3 * F1_0 / duration;
	for (const auto &flash : Muzzle_data) {
		if (!flash.create_time) continue;
		const auto elapsed = int16_t(uint16_t(uint64_t(current_time) - uint64_t(flash.create_time)));
		if (elapsed < duration) muzzle_lights.push_back({ flash.pos, (duration - elapsed) * scale });
	}
}

extern "C" int xl_preview_dynamic_vertex(int vertex, int32_t *intensity, float rgb[3], int *has_color)
{
	if ((!source && !classic_ambient) || vertex < 0 || std::size_t(vertex) >= dynamic_vertices.size() || !intensity || !rgb || !has_color) return 0;
	const auto &light = dynamic_vertices[vertex];
	*intensity = light.intensity;
	std::copy(light.color.begin(), light.color.end(), rgb);
	*has_color = light.has_color;
	return 1;
}

extern "C" void xl_preview_dynamic_frame(void)
{
	if ((!source && !classic_ambient) || (classic_ambient && (Game_mode & GM_MULTI))) return;
	try {
		std::fill(dynamic_vertices.begin(), dynamic_vertices.end(), xl_compat::DynamicVertexLight{});
		unresolved_emitters = 0;
		if (!Do_dynamic_light) return;
		std::vector<bool> visible(Num_vertices, false);
		for (int i = 0; i < N_render_segs; ++i) {
			const int seg = Render_list[i];
			if (seg < 0 || seg >= Num_segments) continue;
			for (const int vertex : Segments[seg].verts) visible.at(vertex) = true;
		}
		// XL casts non-object flashes before object sources, without source color
		for (const auto &flash : muzzle_lights) {
			for (int vertex = 0; vertex < Num_vertices; ++vertex) {
				if (!visible[vertex]) continue;
				const fix distance = vm_vec_dist(&flash.position, &Vertices[vertex]);
				if (distance >= int64_t(flash.intensity) * 64) continue;
				const fix bounded = (std::max) (distance, fix(MIN_LIGHT_DIST));
				dynamic_vertices[vertex].add(int32_t(int64_t(flash.intensity) * F1_0 / bounded), nullptr, false);
			}
		}
		const auto lightning = xl_compat::lightning_object_lights();
		for (int i = 0; i < N_render_segs; ++i) {
			const auto found = lightning.find(Render_list[i]);
			if (found == lightning.end() || !found->second.brightness) continue;
			const auto &light = found->second;
			const xl_compat::Rgb color{ light.color[0], light.color[1], light.color[2] };
			const auto radius = std::int64_t(light.brightness) * 64;
			if (radius > INT32_MAX) throw std::runtime_error("Lightning light radius exceeds the defined source range");
			for (int vertex = 0; vertex < Num_vertices; ++vertex) {
				if (!visible[vertex]) continue;
				const xl_compat::FixedLightPoint position{ Vertices[vertex].x, Vertices[vertex].y, Vertices[vertex].z };
				const fix distance = xl_compat::geometry_default_magnitude(xl_compat::lightning_detail::subtract(light.position, position));
				if (distance >= radius) continue;
				const fix bounded = (std::max) (distance, fix(MIN_LIGHT_DIST));
				dynamic_vertices[vertex].add(int32_t(std::int64_t(light.brightness) * F1_0 / bounded), &color, false);
			}
		}
		// First live emitter slice; unresolved sources remain explicit, never certified
		for (int i = 0; i <= Highest_object_index; ++i) {
			const object &obj = Objects[i];
			fix intensity = 0;
			xl_compat::Rgb color{ 1, 1, 1 };
			bool has_color = false;
			bool force_color = false;
			bool headlight = false;
			switch (obj.type) {
				case OBJ_ROBOT:
					intensity = Robot_info[obj.id].lightcast ? (Robot_info[obj.id].lighting ? Robot_info[obj.id].lighting : F1_0) : 0;
					has_color = true;
					break;
				case OBJ_DEBRIS: intensity = F1_0 / 4; break;
				case OBJ_LIGHT: intensity = obj.ctype.light_info.intensity; break;
				// Saved reference profile disables powerup lights; runtime parity pending
				case OBJ_POWERUP: break;
				case OBJ_WEAPON:
					if (obj.id >= N_weapon_types) throw std::runtime_error("XL weapon light ID invalid");
					if ((Game_mode & GM_MULTI) && obj.id == OMEGA_ID) {
						++unresolved_emitters;
						break;
					}
					intensity = Weapon_info[obj.id].light;
					if (obj.id == FLARE_ID) intensity = xl_compat::flare_intensity(intensity, obj.lifeleft, unsigned(source ? d_rand_presentation() : d_rand_fx()));
					// CWeaponData::Create initializes all non-missile colors to white
					if (missile_light(obj.id)) color = { 1, 0.3f, 0 };
					has_color = force_color = true;
					break;
				case OBJ_MARKER:
					intensity = 8 * std::abs(F1_0 / 2 - (obj.lifeleft & 0xffff));
					color = { 0.1f, 1, 0.1f };
					has_color = true;
					// Stock emission already extends lifetime by F1_0, preserving low bits
					// This hook runs after it; do not mutate lifetime a second time
					break;
				case OBJ_PLAYER:
					if (Game_mode & (GM_MULTI | GM_HOARD)) {
						++unresolved_emitters;
						break;
					}
					if (obj.id != Player_num) {
						++unresolved_emitters;
						break;
					}
					headlight = (Players[obj.id].flags & (PLAYER_FLAGS_HEADLIGHT | PLAYER_FLAGS_HEADLIGHT_ON)) == (PLAYER_FLAGS_HEADLIGHT | PLAYER_FLAGS_HEADLIGHT_ON);
					intensity = headlight ? 10 * F1_0 : (std::max) (vm_vec_mag(&player_thrust) / 4, fix(2 * F1_0)) + F1_0 / 2;
					force_color = headlight;
					has_color = true;
					break;
				case 19: // XL static explosion
				case OBJ_FIREBALL: {
					if (obj.id == 255 || obj.id >= Num_vclips) break;
					const auto &clip = Vclip[obj.id];
					if (clip.num_frames <= 0 || clip.num_frames > VCLIP_MAX_FRAMES || clip.play_time <= 0)
						throw std::runtime_error("XL explosion animation invalid");
					color = {};
					for (int frame = 0; frame < clip.num_frames; ++frame) {
						const auto frame_color = animation_frame_color(clip.frames[frame]);
						for (unsigned c = 0; c < 3; ++c) color[c] += frame_color[c];
					}
					for (auto &c : color) c /= clip.num_frames;
					const float peak = *std::max_element(color.begin(), color.end());
					if (peak > 0)
						for (auto &c : color) c /= peak;
					intensity = obj.lifeleft < 4 * F1_0 ? fixmul(fixdiv(obj.lifeleft, clip.play_time), clip.light_value) : clip.light_value;
					has_color = force_color = true;
					break;
				}
				default: break;
			}
			if (!intensity) continue;
			const auto radius = std::int64_t(intensity) * 64;
			const auto magnitude = radius < 0 ? -radius : radius;
			const bool local = magnitude <= F1_0 * 8 || obj.type == OBJ_MARKER;
			if (obj.segnum < 0 || obj.segnum >= Num_segments) throw std::runtime_error("XL emitter segment invalid");
			for (int vertex = 0; vertex < Num_vertices; ++vertex) {
				if (local) {
					const auto &vertices = Segments[obj.segnum].verts;
					if (std::find(std::begin(vertices), std::end(vertices), vertex) == std::end(vertices)) continue;
				} else if (!visible[vertex]) continue;
				fix distance = vm_vec_dist(&obj.pos, &Vertices[vertex]);
				if (local) distance = fixmul(distance / 4, distance / 4);
				if ((distance >> (headlight ? 3 : 0)) >= magnitude) continue;
				distance = (std::max) (distance, fix(MIN_LIGHT_DIST));
				auto contribution = std::int64_t(intensity) * F1_0 / distance;
				if (headlight) {
					vms_vector direction;
					vm_vec_sub(&direction, &Vertices[vertex], &obj.pos);
					vm_vec_normalize(&direction);
					const fix dot = vm_vec_dot(&direction, &obj.orient.fvec);
					contribution = dot < F1_0 / 2
					                   ? fixdiv(intensity, fixmul(10 * F1_0, distance))
					                   : fixmul(fixmul(dot, dot), intensity) / 8;
				}
				if (contribution < (std::numeric_limits<int32_t>::min)() || contribution > (std::numeric_limits<int32_t>::max)())
					throw std::runtime_error("XL dynamic contribution overflow");
				dynamic_vertices[vertex].add(int32_t(contribution), has_color ? &color : nullptr, force_color);
			}
		}
	} catch (const std::exception &error) {
		Error("XL dynamic preview failed: %s", error.what());
	}
}
