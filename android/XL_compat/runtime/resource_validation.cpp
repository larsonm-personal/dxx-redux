#include "resource_validation.h"
#include "texture_brightness.h"
#include "slow_motion_runtime.h"
#include "camera_collision.h"
#include "level_messages.h"
#include "../model_geometry.h"
#include "../afterburner_emission.h"
#include "../robot_gun_point.h"
#include "../model_hitbox.h"
#include "../model_hitbox_query.h"
#include "../model_sphere_query.h"
#include "../model_render_geometry.h"
#include "../camera_object_state.h"
#include <cstring>
#include <cstdlib>
#include <algorithm>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>
#include <array>
#include <map>
#include <filesystem>
#include "picosha2.h"
#include "asset_dependencies.h"
#include "input_demo_assets.h"
#include "pog_resources.h"
#include "pog_renderer.h"
#include "named_audio.h"
#include "companion_resources.h"
#include "../inventory.h"
#include "preview.h"
#include "particle_resources.h"
#include "oof_resource.h"
#include "oof_renderer.h"
#include "../oof_geometry.h"
#include "../ase_mesh.h"
#include "../model_names.h"
#include "../particle_image.h"
#include "../time_equipment.h"
#include <utility>
#include "prepared_ham.h"
#include "retained_resource.h"
#include "target_sources.h"
#include "metadata_addon_scope.h"
#include "level_requirements.h"
#include "scoped_texture_resources.h"
#include "scoped_texture_playback.h"
#include "mission_resource_scope.h"
#ifdef __ANDROID__
#include "../../app/src/main/cpp/shared/android_mission_assets.h"
#include "../../app/src/main/cpp/shared/android_sound_trace.h"
extern "C" {
#include "../../app/src/main/cpp/shared/android_profile.h"
#include "../../app/src/main/cpp/shared/android_log.h"
#include "../../app/src/main/cpp/shared/android_lifecycle_diagnostics.h"
}
#endif
#if defined(__ANDROID__) || defined(DXX_XL_CHECKPOINT_EXPORT)
#include "../../app/src/main/cpp/shared/mod_save_compat.h"
#endif
extern "C" {
#include "inferno.h"
#include "bm.h"
#include "d2_ham_validation.h"
#include "piggy.h"
#include "physfsx.h"
#include "d1_custom_validation.h"
#include "u_mem.h"
#include "strutil.h"
#include "dxxerror.h"
#include "mission.h"
#include "songs.h"
#include "switch.h"
#include "palette.h"
#include "gauges.h"
#include "ai.h"
#include "weapon.h"
#include "console.h"
extern int Robot_replacements_loaded;
void bm_read_extra_robots(const char *name, int type);
}

namespace
{
static_assert(MAX_SUBMODELS == 10, "Update the bounded XL model geometry capacity with native submodels");
using File = std::unique_ptr<PHYSFS_file, decltype(&PHYSFS_close)>;
std::string startup_ham_name, startup_ham_hash, startup_origin, base_rejection;
std::string owned_base_ham_hash;
constexpr char retail_ham_name[] = "descent2.ham";
std::optional<xl_compat::StartupTextureColors> startup_colors;
std::string startup_color_rejection;
char startup_model_names[MAX_POLYGON_MODELS][FILENAME_LEN]{};
std::string vertigo_rejection, mod_rejection;
constexpr const char original_vertigo_hash[] = "faa67189ccf5c7d6cdc8e37fa009fb21a1d57ee2c6c212ce091642e4366e3c0f";
const std::array<const char *, 2> sound_banks{ "descent2.s11", "descent2.s22" };
std::array<std::string, 2> startup_sound_hashes;
std::map<std::string, std::string> startup_graphics_hashes;
struct TrustedBankSource {
	std::string origin, member, hash;
};
std::map<std::string, TrustedBankSource> startup_bank_sources;
// Retain only the latest immutable pair; individual candidates own their references
std::shared_ptr<const XlResourceBanks> prepared_bank_cache;
bool mission_requires_xl = false;
std::map<std::string, std::string> mission_music_paths;
std::map<int, int> mission_secret_songs;
int mission_normal_songs;
std::map<int, std::shared_ptr<xl_compat::OofResource>> mission_oof_models;
std::map<std::string, std::string> mission_mod_sources;
std::map<std::string, std::string> mission_definition_sources;
std::set<int> mission_generated_models;
bool mission_hxm_robot_replacements = false;

bool mounted_mission_requires_xl(bool owned_only = false)
{
	if (!Current_mission || Current_mission->descent_version != 2) return false;
	if (Current_mission->enhanced == MISSION_ENHANCED_XL) return true;
	auto extended = [owned_only](const char *filename) {
		std::string path = filename;
		if (!PHYSFSX_exists(path.c_str(), 1)) path = std::string(MISSION_DIR) + filename;
		if (owned_only && !mission_owns_resource_archive(PHYSFS_getRealDir(path.c_str()))) return false;
		File file(PHYSFSX_openReadBuffered(path.c_str()), PHYSFS_close);
		unsigned char header[8];
		if (!file || PHYSFS_readBytes(file.get(), header, sizeof(header)) != sizeof(header)) return false;
		const auto version = uint32_t(header[4]) | uint32_t(header[5]) << 8 | uint32_t(header[6]) << 16 | uint32_t(header[7]) << 24;
		return !std::memcmp(header, "LVLP", 4) && version > 8;
	};
	for (int i = 0; i < Last_level; ++i)
		if (extended(Level_names[i])) return true;
	for (int i = 0; i < -Last_secret_level; ++i)
		if (extended(Secret_level_names[i])) return true;
	return false;
}

std::string resource_hash(PHYSFS_file *file, const std::string &name)
{
	const auto position = PHYSFS_tell(file);
	const auto length = PHYSFS_fileLength(file);
	if (position < 0 || length <= 0 || length > 64 * 1024 * 1024 || !PHYSFS_seek(file, 0))
		throw std::runtime_error("base resource cannot be read within supported bounds: " + name);
	std::vector<unsigned char> bytes(static_cast<std::size_t>(length));
	const auto read = PHYSFS_readBytes(file, bytes.data(), length);
	const bool restored = PHYSFS_seek(file, position) != 0;
	if (read != length || !restored) throw std::runtime_error("base resource read failed: " + name);
	if (prepared_bank_cache)
		if (const auto *hash = prepared_bank_cache->verified_hash(bytes)) return *hash;
	return picosha2::hash256_hex_string(bytes);
}

std::string optional_resource_hash(const char *name)
{
	File file(PHYSFSX_openReadBuffered(name), PHYSFS_close);
	if (file) return resource_hash(file.get(), name);
	if (PHYSFSX_exists(name, 1)) throw std::runtime_error(std::string("cannot read base resource: ") + name);
	return {};
}

std::string resource_key(std::string name)
{
	for (char &c : name)
		if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
	return name;
}

std::pair<std::string, std::string> graphics_bank_names(const std::string &palette)
{
	if (palette.empty() || palette.size() >= FILENAME_LEN || palette.find_first_of("/\\:") != std::string::npos)
		throw std::runtime_error("unsupported level palette name: " + palette);
	const auto name = resource_key(palette);
	const auto dot = name.find_last_of('.');
	if (dot == std::string::npos || name.substr(dot) != ".256")
		throw std::runtime_error("unsupported level palette extension: " + palette);
	return { name, name.substr(0, dot) + ".pig" };
}

void capture_bank_origin(const std::string &name, const std::string &hash)
{
	if (hash.empty()) return;
	std::string actual = name;
	if (PHYSFSEXT_locateCorrectCase(actual.data()) != 0) throw std::runtime_error("Cannot retain startup bank member identity");
	const char *origin = PHYSFS_getRealDir(actual.c_str());
	if (!origin || actual.find_first_of("/\\:") != std::string::npos) throw std::runtime_error("Cannot retain flat startup bank origin");
	startup_bank_sources[resource_key(name)] = { origin, actual, hash };
}

std::vector<unsigned char> retained_bank_source(const std::string &name)
{
	const auto found = startup_bank_sources.find(name);
	if (found == startup_bank_sources.end()) throw std::runtime_error("No qualified startup bank origin: " + name);
	auto bytes = xl_retain_origin_resource(found->second.origin, found->second.member);
	if (picosha2::hash256_hex_string(bytes) != found->second.hash)
		throw std::runtime_error("Qualified startup bank changed: " + name);
	return bytes;
}

struct MissionDefinitions {
	std::vector<robot_info> robots{ Robot_info, Robot_info + N_robot_types };
	std::vector<jointpos> joints{ Robot_joints, Robot_joints + N_robot_joints };
	std::vector<polymodel> models{ Polygon_models, Polygon_models + N_polygon_models };
	std::vector<int> dying{ Dying_modelnums, Dying_modelnums + N_polygon_models };
	std::vector<int> dead{ Dead_modelnums, Dead_modelnums + N_polygon_models };
	std::vector<bitmap_index> bitmaps{ ObjBitmaps, ObjBitmaps + MAX_OBJ_BITMAPS };
	std::vector<ushort> pointers{ ObjBitmapPtrs, ObjBitmapPtrs + MAX_OBJ_BITMAPS };
	std::vector<weapon_info> weapons{ Weapon_info, Weapon_info + N_weapon_types };
	std::vector<powerup_type_info> powerups{ Powerup_info, Powerup_info + N_powerup_types };
	std::vector<vclip> clips{ Vclip, Vclip + Num_vclips };
	std::vector<eclip> effects{ Effects, Effects + Num_effects };
	std::vector<wclip> wall_clips{ WallAnims, WallAnims + Num_wall_anims };
	std::vector<bitmap_index> textures{ Textures, Textures + NumTextures };
	std::vector<tmap_info> texture_info{ TmapInfo, TmapInfo + NumTextures };
	std::array<ubyte, MAX_SOUNDS> sounds, alternate_sounds;
	std::array<bitmap_index, N_COCKPIT_BITMAPS> cockpits{};
	std::array<bitmap_index, MAX_GAUGE_BMS> gauges{}, gauges_hires{};
	int object_bitmap_count = N_ObjBitmaps;
	int low_memory = GameArg.SysLowMem;
	int player_model = Player_ship->model_num, reactor_count = Num_reactors;
	char model_names[MAX_POLYGON_MODELS][FILENAME_LEN]{};
	std::vector<std::vector<ubyte>> payloads;
	std::vector<int> custom_radii;
	std::vector<int> base_radii;

	MissionDefinitions() : payloads(models.size()), custom_radii(models.size()), base_radii(models.size())
	{
		std::memcpy(model_names, Pof_names, sizeof(model_names));
		std::copy_n(cockpit_bitmap, cockpits.size(), cockpits.begin());
		std::copy_n(Gauges, gauges.size(), gauges.begin());
		std::copy_n(Gauges_hires, gauges_hires.size(), gauges_hires.begin());
		std::copy_n(Sounds, MAX_SOUNDS, sounds.begin());
		std::copy_n(AltSounds, MAX_SOUNDS, alternate_sounds.begin());
		for (std::size_t id = 0; id < models.size(); ++id) {
			auto &model = models[id];
			base_radii[id] = model.rad;
			if (model.model_data && model.model_data_size > 0) {
				payloads[id].assign(model.model_data, model.model_data + model.model_data_size);
				model.model_data = payloads[id].data();
			}
		}
	}
	explicit MissionDefinitions(const bm_ham_destination &target) : robots(target.Robot_info, target.Robot_info + *target.N_robot_types),
	                                                                joints(target.Robot_joints, target.Robot_joints + *target.N_robot_joints),
	                                                                models(target.Polygon_models, target.Polygon_models + *target.N_polygon_models),
	                                                                dying(target.Dying_modelnums, target.Dying_modelnums + *target.N_polygon_models),
	                                                                dead(target.Dead_modelnums, target.Dead_modelnums + *target.N_polygon_models),
	                                                                bitmaps(target.ObjBitmaps, target.ObjBitmaps + MAX_OBJ_BITMAPS),
	                                                                pointers(target.ObjBitmapPtrs, target.ObjBitmapPtrs + MAX_OBJ_BITMAPS),
	                                                                weapons(target.Weapon_info, target.Weapon_info + *target.N_weapon_types),
	                                                                powerups(target.Powerup_info, target.Powerup_info + *target.N_powerup_types),
	                                                                clips(target.Vclip, target.Vclip + *target.Num_vclips),
	                                                                effects(target.Effects, target.Effects + *target.Num_effects),
	                                                                wall_clips(target.WallAnims, target.WallAnims + *target.Num_wall_anims),
	                                                                textures(target.Textures, target.Textures + *target.NumTextures),
	                                                                texture_info(target.TmapInfo, target.TmapInfo + *target.NumTextures),
	                                                                object_bitmap_count(*target.N_ObjBitmaps),
	                                                                payloads(models.size()), custom_radii(models.size()), base_radii(models.size())
	{
		std::copy_n(target.Sounds, MAX_SOUNDS, sounds.begin());
		player_model = target.only_player_ship->model_num;
		reactor_count = *target.Num_reactors;
		std::memcpy(model_names, startup_model_names, sizeof(model_names));
		std::copy_n(target.cockpit_bitmap, cockpits.size(), cockpits.begin());
		std::copy_n(target.Gauges, gauges.size(), gauges.begin());
		std::copy_n(target.Gauges_hires, gauges_hires.size(), gauges_hires.begin());
		std::copy_n(target.AltSounds, MAX_SOUNDS, alternate_sounds.begin());
		for (std::size_t id = 0; id < models.size(); ++id) {
			auto &model = models[id];
			base_radii[id] = model.rad;
			if (model.model_data && model.model_data_size > 0) {
				payloads[id].assign(model.model_data, model.model_data + model.model_data_size);
				model.model_data = payloads[id].data();
			}
		}
	}
	void bind_dependencies(xl_assets::ObjectDependencies &graph) const
	{
		graph.player_model = player_model;
		graph.reactor_count = reactor_count;
		graph.model_names = model_names;
		graph.robot_data = robots.data();
		graph.joint_data = joints.data();
		graph.model_data = models.data();
		graph.object_bitmaps = bitmaps.data();
		graph.object_bitmap_ptrs = pointers.data();
		graph.dying_models = dying.data();
		graph.dead_models = dead.data();
		graph.robot_count = int(robots.size());
		graph.joint_count = int(joints.size());
		graph.model_count = int(models.size());
		graph.weapon_data = weapons.data();
		graph.powerup_data = powerups.data();
		graph.clip_data = clips.data();
		graph.effect_data = effects.data();
		graph.wall_clip_data = wall_clips.data();
		graph.texture_data = textures.data();
		graph.texture_info = texture_info.data();
		graph.weapon_count = int(weapons.size());
		graph.powerup_count = int(powerups.size());
		graph.clip_count = int(clips.size());
		graph.effect_count = int(effects.size());
		graph.wall_clip_count = int(wall_clips.size());
		graph.texture_count = int(textures.size());
		graph.object_bitmap_count = object_bitmap_count;
		graph.sound_mappings = sounds.data();
		graph.alternate_sounds = alternate_sounds.data();
		graph.low_memory = low_memory;
	}
};
std::unique_ptr<MissionDefinitions> mission_base;
std::unique_ptr<XlPreparedResources> prepared_resources;
// Native model tables belong to the last successful installation, which can
// differ from the level currently being prepared
XlPreparedResources *installed_resources = nullptr;
std::string prepared_level;

struct NativeModel {
	polymodel model;
	explicit NativeModel(const polymodel &source) : model(source)
	{
		model.model_data = static_cast<ubyte *>(d_malloc(source.model_data_size));
		if (!model.model_data) throw std::bad_alloc();
		std::memcpy(model.model_data, source.model_data, source.model_data_size);
		polygon_model_data_init_scoped(&model);
	}
	~NativeModel()
	{
		if (model.model_data) free_model(&model);
	}
};

File companion(const std::string &name)
{
	// Match the native HXM/POG loaders' mounted lookup exactly
	File file(PHYSFSX_openReadBuffered(name.c_str()), PHYSFS_close);
	if (!file && PHYSFSX_exists(name.c_str(), 1))
		throw std::runtime_error("cannot read level resource: " + name);
	return file;
}

struct HxmChanges {
	std::set<int> robots, joints, models, bitmaps, pointers, weapons;
};

struct DecodedHxm {
	int camera_robot = -1, camera_model = -1;
	bool replaces_robots = false;
};
DecodedHxm validate_hxm_dependencies(PHYSFS_file *file, MissionDefinitions &definitions, xl_assets::ObjectDependencies &graph, HxmChanges &changes, bool camera = false, bool defer_dependencies = false, bool defer_robots = false)
{
	// Native readers decode into the same owned tables used by the level walk
	auto &robots = definitions.robots;
	auto &joints = definitions.joints;
	auto &models = definitions.models;
	auto &dying = definitions.dying;
	auto &dead = definitions.dead;
	auto &bitmaps = definitions.bitmaps;
	auto &pointers = definitions.pointers;
	auto &payloads = definitions.payloads;
	auto &changed_robots = changes.robots;
	auto &changed_joints = changes.joints;
	auto &changed_models = changes.models;
	auto &changed_bitmaps = changes.bitmaps;
	auto &changed_pointers = changes.pointers;
	DecodedHxm decoded;
	PHYSFS_seek(file, 8);
	int count = PHYSFSX_readInt(file);
	decoded.replaces_robots = count > 0;
	if (camera && (count != 1 || robots.size() >= MAX_ROBOT_TYPES)) throw std::runtime_error("Camera addon requires one appended robot within native capacity");
	for (; count > 0; --count) {
		int id = PHYSFSX_readInt(file);
		if (camera) {
			id = int(robots.size());
			robots.emplace_back();
			decoded.camera_robot = id;
		}
		auto &robot = robots.at(id);
		robot_info_read_n(&robot, 1, file);
		if (defer_robots && !camera && robot.model_num >= MAX_POLYGON_MODELS) {
			// Keep the slot unusable. Preserve arbitrary-spawn eligibility so a
			// reference through that selection is rejected by the level dependency walk.
			const bool eligible = !robot.boss_flag && !robot.companion && robot.score_value >= 700;
			con_printf(CON_VERBOSE, "XL HXM left robot %d inert because model %d is outside native capacity\n", id, robot.model_num);
			robot = {};
			robot.model_num = -1;
			robot.score_value = eligible ? 700 : 0;
			robot.always_0xabcd = 0xabcd;
			changed_robots.insert(id);
			continue;
		}
		static_assert(sizeof(jointlist) == 4, "XL HXM joint-list storage must match the serialized pair");
		if (!d2_ham_normalize_xl_unused_joint_lists(
		        reinterpret_cast<uint8_t *>(&robot.anim_states[0][0]), robot.n_guns))
			throw std::runtime_error("HXM robot gun count invalid");
		changed_robots.insert(id);
	}
	count = PHYSFSX_readInt(file);
	if (camera && count) throw std::runtime_error("Animated camera addon joints are not qualified");
	for (; count > 0; --count) {
		const int id = PHYSFSX_readInt(file);
		jointpos_read_n(&joints.at(id), 1, file);
		changed_joints.insert(id);
	}
	count = PHYSFSX_readInt(file);
	if (camera && (count != 1 || models.size() >= MAX_POLYGON_MODELS)) throw std::runtime_error("Camera addon requires one appended model within native capacity");
	for (; count > 0; --count) {
		int id = PHYSFSX_readInt(file);
		if (camera) {
			id = int(models.size());
			decoded.camera_model = id;
			models.emplace_back();
			payloads.emplace_back();
			definitions.custom_radii.push_back(0);
			definitions.base_radii.push_back(0);
			dying.push_back(-1);
			dead.push_back(-1);
		}
		auto &model = models.at(id);
		const int base_radius = definitions.base_radii.at(id);
		polymodel_read(&model, file);
		auto &payload = payloads.at(id);
		payload.resize(model.model_data_size);
		if (PHYSFS_read(file, payload.data(), 1, static_cast<PHYSFS_uint32>(payload.size())) != static_cast<PHYSFS_sint64>(payload.size()))
			throw std::runtime_error("HXM model payload read failed");
		model.model_data = payload.data();
		static_assert(xl_compat::ModelGeometry::animation_slots == MAX_SUBMODELS, "POF animation slots must match the native object");
		definitions.custom_radii.at(id) = xl_compat::ModelGeometry(payload.data(), payload.size(), model.n_models).custom_radius();
		// XL keeps the base radius across replacements; projectiles request slot 1
		model.rad = base_radius ? base_radius : definitions.custom_radii.at(id);
		dying.at(id) = PHYSFSX_readInt(file);
		dead.at(id) = PHYSFSX_readInt(file);
		changed_models.insert(id);
	}
	for (int count = PHYSFSX_readInt(file); count > 0; --count) {
		const int id = PHYSFSX_readInt(file);
		bitmap_index_read(&bitmaps.at(id), file);
		changed_bitmaps.insert(id);
	}
	for (int count = PHYSFSX_readInt(file); count > 0; --count) {
		const int id = PHYSFSX_readInt(file);
		pointers.at(id) = PHYSFSX_readShort(file);
		changed_pointers.insert(id);
	}
	definitions.bind_dependencies(graph);
	if (camera) {
		// Pinned InitCamBots normalizes the appended definition, not serialized slot 38
		auto &robot = robots.at(decoded.camera_robot);
		robot.model_num = decoded.camera_model;
		robot.attack_type = 0;
		robot.contains_id = robot.contains_count = robot.contains_prob = robot.contains_type = 0;
		robot.score_value = 0;
		robot.strength = -1;
		robot.mass = F1_0 / 2;
		robot.drag = 0;
		robot.see_sound = robot.attack_sound = robot.claw_sound = robot.taunt_sound = 0;
		robot.behavior = 128;
		robot.aim = 0;
		// Indexed writes avoid binding C++ array references to packed robot fields
		for (int difficulty = 0; difficulty < NDL; ++difficulty) {
			robot.turn_time[difficulty] = 0;
			robot.max_speed[difficulty] = 0;
			robot.circle_distance[difficulty] = 0;
			robot.rapidfire_count[difficulty] = 0;
		}
		if (models[decoded.camera_model].n_models != 1 || models[decoded.camera_model].simpler_model ||
		    dying[decoded.camera_model] != -1 || dead[decoded.camera_model] != -1)
			throw std::runtime_error("Camera addon profile: guns=" + std::to_string(robot.n_guns) + ", submodels=" + std::to_string(models[decoded.camera_model].n_models) +
			                         ", simpler=" + std::to_string(models[decoded.camera_model].simpler_model) + ", dying=" + std::to_string(dying[decoded.camera_model]) + ", dead=" + std::to_string(dead[decoded.camera_model]));
	}
	// Mission HXM is followed by V-HAM; validate reachable closure after all layers
	if (defer_dependencies) return decoded;
	for (const int id : changed_models) graph.model(id);
	for (const int id : changed_bitmaps) graph.bitmap(bitmaps[id].index);
	for (const int id : changed_pointers) {
		if (pointers[id] >= graph.object_bitmap_count) throw std::runtime_error("HXM model texture references missing object bitmap");
		graph.bitmap(bitmaps[pointers[id]].index);
	}
	// XL level admission walks reachable robot profiles after HXM and model layers
	if (defer_robots) return decoded;
	// A changed joint/model can invalidate an otherwise unchanged robot
	for (int id = 0; id < int(robots.size()); ++id) {
		// Camera control never dispatches ordinary robot guns, combat or animation
		if (id == decoded.camera_robot) continue;
		bool affected = changed_robots.count(id) || changed_models.count(robots[id].model_num);
		for (int gun = 0; gun <= MAX_GUNS; ++gun)
			for (int animation = 0; animation < N_ANIM_STATES; ++animation) {
				const auto state = robots[id].anim_states[gun][animation];
				for (const int joint : changed_joints)
					if (joint >= state.offset && joint - state.offset < state.n_joints) affected = true;
			}
		if (affected) graph.robot(id);
	}
	return decoded;
}

std::optional<std::vector<unsigned char>> metadata_addon_bytes(const std::string &name)
{
	const auto path = xl_compat::metadata_addon_path(name);
	if (path.empty()) return std::nullopt;
	File file(PHYSFS_openRead(path.c_str()), PHYSFS_close);
	const auto length = file ? PHYSFS_fileLength(file.get()) : -1;
	if (length <= 0 || length > 64 * 1024 * 1024) throw std::runtime_error("Invalid selected XL resource: " + name);
	std::vector<unsigned char> bytes(static_cast<std::size_t>(length));
	if (PHYSFS_readBytes(file.get(), bytes.data(), length) != length) throw std::runtime_error("Cannot read selected XL resource: " + name);
	return bytes;
}

xl_compat::StartupTextureColors classic_default_texture_colors()
{
	if (startup_colors) return *startup_colors;
	if (!startup_color_rejection.empty()) throw std::runtime_error(startup_color_rejection);
	// Metadata requests mount the selected installation resources after startup.
	// Keep their decoded colors local to this request when the worker is reused.
	if (const auto archive = metadata_addon_bytes("d2x-xl.hog"))
		return xl_compat::decode_default_colors_from_hog(*archive);
	throw std::runtime_error("Classic mine LGT requires the startup D2 default descent2.clr");
}

struct CameraAddonFile {
	static constexpr const char *mount = "__xl_camera_resources__.hog";
	File file{ nullptr, PHYSFS_close };
	bool mounted = false;
	~CameraAddonFile()
	{
		file.reset();
		if (mounted) PHYSFS_unmount(mount);
	}
	static bool owned(std::string &path)
	{
		if (PHYSFSEXT_locateCorrectCase(path.data()) != 0) return false;
		const char *origin = PHYSFS_getRealDir(path.c_str());
		// Android mounts the selected mission's parent directory separately after
		// recording the descriptor search root, so these two owned roots can differ
		const auto directory = [](const std::filesystem::path &value) {
			auto result = value.lexically_normal().generic_string();
			while (result.size() > 1 && result.back() == '/') result.pop_back();
			return result;
		};
		const bool selected_parent = origin && *mission_resource_archive() &&
		                             directory(origin) == directory(std::filesystem::path(mission_resource_archive()).parent_path());
		if (!selected_parent && !mission_owns_resource_directory(origin) && !mission_owns_resource_archive(origin) && !xl_resource_owns_installation(origin))
			throw std::runtime_error("Camera addon is shadowed outside the selected mission or base installation: " + path);
		return true;
	}
	CameraAddonFile()
	{
		std::string path = "cambot.hxm";
		if (owned(path)) file.reset(PHYSFS_openRead(path.c_str()));
		else {
			path = "data/d2x-xl.hog";
			if (!owned(path)) {
				path = "d2x-xl.hog";
				if (!owned(path)) path = xl_compat::metadata_addon_path("d2x-xl.hog");
				if (path.empty()) throw std::runtime_error("Missing owned cambot.hxm or data/d2x-xl.hog camera addon. Import your XL resources and enable the XL resources mod in the launcher");
			}
			if (PHYSFS_getMountPoint(mount)) throw std::runtime_error("Camera addon private mount is already active");
			File archive(PHYSFS_openRead(path.c_str()), PHYSFS_close);
			if (!archive || !PHYSFS_mountHandle(archive.get(), mount, "__xl_camera_resources__", 0))
				throw std::runtime_error("Cannot mount owned camera addon archive");
			archive.release();
			mounted = true;
			file.reset(PHYSFSX_openReadBuffered("__xl_camera_resources__/cambot.hxm"));
		}
		// Constructor failure must release the temporary mount as well as its member
		if (!file) {
			if (mounted) {
				PHYSFS_unmount(mount);
				mounted = false;
			}
			throw std::runtime_error("Camera addon model is missing");
		}
	}
};

} // namespace

extern "C" void xl_resource_note_startup_ham(const char *name, PHYSFS_file *file)
{
	try {
		startup_ham_hash = resource_hash(file, name);
		startup_ham_name = name;
		std::memcpy(startup_model_names, Pof_names, sizeof(startup_model_names));
		auto corrected = startup_ham_name;
		const char *origin = PHYSFSEXT_locateCorrectCase(corrected.data()) == 0 ? PHYSFS_getRealDir(corrected.c_str()) : nullptr;
		startup_origin = origin ? origin : "";
		startup_colors.reset();
		startup_color_rejection.clear();
		try {
			startup_colors = xl_compat::read_startup_texture_colors();
		} catch (const std::exception &error) {
			// Other levels can supply their own colors or use ordinary D2 lighting
			startup_color_rejection = error.what();
		}
		if (origin) startup_ham_name = corrected;
		startup_bank_sources.clear();
		// Both banks matter: playback may fall back and authored durations use the canonical bank
		for (std::size_t i = 0; i < sound_banks.size(); ++i) {
			startup_sound_hashes[i] = optional_resource_hash(sound_banks[i]);
			capture_bank_origin(sound_banks[i], startup_sound_hashes[i]);
		}
		startup_graphics_hashes.clear();
		std::unique_ptr<char *, decltype(&PHYSFS_freeList)> files(PHYSFS_enumerateFiles(""), PHYSFS_freeList);
		if (!files) throw std::runtime_error("cannot enumerate startup graphics resources");
		for (char **entry = files.get(); *entry; ++entry) {
			const auto key = resource_key(*entry);
			const auto dot = key.find_last_of('.');
			if (dot != std::string::npos && (key.substr(dot) == ".256" || key.substr(dot) == ".pig")) {
				const auto hash = optional_resource_hash(*entry);
				startup_graphics_hashes.emplace(key, hash);
				capture_bank_origin(*entry, hash);
			}
		}
	} catch (...) {
		startup_ham_hash.clear();
		startup_ham_name.clear();
		startup_origin.clear();
		startup_colors.reset();
		startup_sound_hashes = {};
		startup_graphics_hashes.clear();
		startup_bank_sources.clear();
	}
}

extern "C" void xl_resource_select_mission(int requires_xl)
{
	mission_music_paths.clear();
	mission_secret_songs.clear();
	mission_normal_songs = 0;
	xl_oof_renderer_clear();
	mission_oof_models.clear();
	mission_mod_sources.clear();
	mission_definition_sources.clear();
	mission_hxm_robot_replacements = false;
	mission_generated_models.clear();
	mission_requires_xl = requires_xl != 0;
	owned_base_ham_hash.clear();
	base_rejection.clear();
	vertigo_rejection.clear();
	mod_rejection.clear();
}

// Pinned LoadModData stage zero tries the original Vertigo extension for D2
// Use the existing validated decoder, without admitting arbitrary custom HAMs
extern "C" int xl_resource_load_vertigo(void)
{
	if (!mission_requires_xl || !Current_mission || Current_mission->descent_version != 2) return 0;
	vertigo_rejection.clear();
	if (!owned_base_ham_hash.empty()) return 0; // The owned full HAM supersedes the initial Vertigo layer
	constexpr const char *mount = "__xl_vertigo_resources__.hog";
	bool mounted = false;
	try {
		std::string path;
		for (const char *candidate : { "d2x.ham", "data/d2x.ham" }) {
			std::string name = candidate;
			if (CameraAddonFile::owned(name)) {
				path = name;
				break;
			}
		}
		if (path.empty()) {
			for (const char *candidate : { "d2x.hog", "missions/d2x.hog", "data/d2x.hog" }) {
				std::string name = candidate;
				if (!CameraAddonFile::owned(name)) continue;
				if (PHYSFS_getMountPoint(mount)) throw std::runtime_error("Vertigo private mount is already active");
				File archive(PHYSFS_openRead(name.c_str()), PHYSFS_close);
				input_demo_assets_note_container(mount, name.c_str(), archive.get());
				if (!archive || !PHYSFS_mountHandle(archive.get(), mount, "__xl_vertigo_resources__", 0))
					throw std::runtime_error("Cannot mount owned Vertigo archive");
				archive.release();
				mounted = true;
				path = "__xl_vertigo_resources__/d2x.ham";
				break;
			}
		}
		if (path.empty()) path = xl_compat::metadata_addon_path("d2x.ham");
		if (path.empty()) return 0;
		{
			File file(PHYSFSX_openReadBuffered(path.c_str()), PHYSFS_close);
			if (!file || resource_hash(file.get(), path) != original_vertigo_hash)
				throw std::runtime_error("XL requires the qualified original Vertigo d2x.ham");
		}
		if (!bm_read_base_extra_robots(path.c_str(), 2) || N_robot_types != 78 || Robot_info[68].model_num < 0 || Robot_info[76].model_num < 0)
			throw std::runtime_error("Original Vertigo robot extension failed validated loading");
		if (mounted) PHYSFS_unmount(mount);
		return 1;
	} catch (const std::exception &error) {
		if (mounted) PHYSFS_unmount(mount);
		vertigo_rejection = error.what();
		con_printf(CON_URGENT, "XL Vertigo resources rejected: %s\n", error.what());
		return -1;
	}
}

namespace
{
struct IncomingSourceFile {
	struct DirectoryLease {
		xl_mission_resource_scope scope{};
		std::string path;
		~DirectoryLease()
		{
			xl_mission_resource_release(&scope, path.c_str());
		}
	};
	// Declaration order closes the member before releasing its private mount
	std::unique_ptr<DirectoryLease> lease;
	File file{ nullptr, PHYSFS_close };
	PHYSFS_file *get() const
	{
		return file.get();
	}
	explicit operator bool() const
	{
		return bool(file);
	}
};

std::string incoming_mod_directory(mission_preparation *target, const std::string &name)
{
	std::filesystem::path directory(mission_prepared_directory(target));
	// Resolve only the two owned directory components; member case lookup inside
	// that subtree remains the existing PhysicsFS owner's job
	for (const auto &component : { std::string("mods"), name }) {
		if (!std::filesystem::is_directory(directory)) return {};
		std::filesystem::path selected;
		for (const auto &entry : std::filesystem::directory_iterator(directory)) {
			if (d_stricmp(entry.path().filename().string().c_str(), component.c_str()) || !entry.is_directory()) continue;
			if (!selected.empty()) throw std::runtime_error("Ambiguous incoming mod directory case");
			selected = entry.path();
		}
		if (selected.empty()) return {};
		directory = std::move(selected);
	}
	return directory.string();
}

IncomingSourceFile incoming_owned_file(mission_preparation *target, const std::string &path)
{
	IncomingSourceFile result;
	if (!target) {
		result.file.reset(PHYSFSX_openReadBuffered(path.c_str()));
		return result;
	}
	// Mount the target's mod subtree privately even when another mission shadows
	// the same logical basename. Never rearrange the outgoing search path
	const auto separator = path.find('/', 5);
	if (path.compare(0, 5, "mods/") || separator == std::string::npos)
		throw std::runtime_error("Invalid incoming mod resource path");
	const auto directory = incoming_mod_directory(target, path.substr(5, separator - 5));
	if (!directory.empty()) {
		result.lease = std::make_unique<IncomingSourceFile::DirectoryLease>();
		result.lease->path = directory;
		if (PHYSFS_getMountPoint(directory.c_str()))
			throw std::runtime_error("Incoming mod directory is already leased");
		result.file.reset(xl_mission_resource_open(&result.lease->scope, result.lease->path.c_str(), nullptr,
		                                           path.substr(separator + 1).c_str()));
		if (result.file) return result;
		result.lease.reset();
	}
	result.file.reset(mission_prepared_open(target, path.c_str()));
	if (result.file) return result;
	return result;
}

std::string owned_mod_path(const char *extension, const std::string &relative, mission_preparation *target)
{
	const std::string archive = target ? mission_prepared_archive(target) : mission_resource_archive();
	const auto slash = archive.find_last_of("/\\");
	const auto leaf = archive.substr(slash == std::string::npos ? 0 : slash + 1);
	const auto dot = leaf.find_last_of('.');
	if (dot == std::string::npos || resource_key(leaf.substr(dot)) != ".hog") return {};
	const auto name = leaf.substr(0, dot);
	if (name.empty() || name == "." || name == ".." || name.find_first_of(":/\\") != std::string::npos)
		throw std::runtime_error("Invalid XL mission resource identity");
	return "mods/" + name + "/" + (relative.empty() ? name + extension : relative);
}

std::string owned_mod_file(const char *extension, const std::string &relative = {}, mission_preparation *target = nullptr)
{
	auto path = owned_mod_path(extension, relative, target);
	if (path.empty()) return {};
	if (target) return incoming_owned_file(target, path) ? path : std::string{};
#ifdef __ANDROID__
	if (*android_mission_assets_key()) {
		char resolved[PATH_MAX];
		if (!android_mission_assets_find_owned_file(path.c_str(), resolved, sizeof(resolved))) return {};
		path = resolved;
	}
#endif
	if (PHYSFSEXT_locateCorrectCase(path.data()) != 0) return {};
	const char *origin = PHYSFS_getRealDir(path.c_str());
#ifdef __ANDROID__
	if (!*android_mission_assets_key())
#endif
		if (!mission_owns_resource_directory(origin) && !mission_owns_resource_archive(origin))
			throw std::runtime_error("XL mission definitions are shadowed outside their owner: " + path);
	return path;
}

// LoadModData tries the mission's typed extension after HXM only when
// there is no explicit V-HAM. Never reuse the installation's base tables.
std::string mission_extension_name(mission_preparation *target)
{
	const auto *mission = target ? mission_prepared_descriptor(target) : Current_mission;
	if (!mission || mission->enhanced != MISSION_ENHANCED_XL || !mission->filename || !*mission->filename) return {};
	const auto path = resource_key(std::string(mission->filename) + ".ham");
	if (path == retail_ham_name || path == "d2x.ham" || path.find_first_of(":/\\") != std::string::npos) return {};
	return path;
}

std::string selected_extension()
{
	auto path = owned_mod_file(".vham");
	if (!path.empty()) return path;
	path = mission_extension_name(nullptr);
	if (path.empty() || PHYSFSEXT_locateCorrectCase(path.data()) != 0) return {};
	if (mission_owns_resource_archive(PHYSFS_getRealDir(path.c_str()))) return path;
	// Ignore unrelated loose files, but don't silently substitute or skip a
	// masked archive member that an incoming transition would have loaded.
	xl_compat::TargetSources target(startup_origin);
	if (target.archive_contains(path)) throw std::runtime_error("XL mission extension shadowed outside its archive: " + path);
	return {};
}

bool install_mission_hxm(PHYSFS_file *file)
{
	if (!bm_validate_level_hxm(file)) throw std::runtime_error("Malformed XL mission HXM");
	MissionDefinitions definitions;
	xl_assets::ObjectDependencies graph;
	HxmChanges changes;
	validate_hxm_dependencies(file, definitions, graph, changes, false, true);
	std::map<int, std::unique_ptr<NativeModel>> models;
	for (int id : changes.models) models[id] = std::make_unique<NativeModel>(definitions.models[id]);
	// All decoding and allocations finish before native tables change
	for (int id : changes.robots) Robot_info[id] = definitions.robots[id];
	for (int id : changes.joints) Robot_joints[id] = definitions.joints[id];
	for (int id : changes.bitmaps) ObjBitmaps[id] = definitions.bitmaps[id];
	for (int id : changes.pointers) ObjBitmapPtrs[id] = definitions.pointers[id];
	for (auto &entry : models) {
		const int id = entry.first;
		free_model(&Polygon_models[id]);
		Polygon_models[id] = entry.second->model;
		entry.second->model.model_data = nullptr;
		Dying_modelnums[id] = definitions.dying[id];
		Dead_modelnums[id] = definitions.dead[id];
	}
	return !changes.robots.empty();
}

std::vector<uint8_t> read_model_resource(const std::string &path, mission_preparation *target)
{
	auto file = incoming_owned_file(target, path);
	const auto length = file ? PHYSFS_fileLength(file.get()) : -1;
	if (length <= 0 || length > 64 * 1024 * 1024) throw std::runtime_error("Invalid owned model resource: " + path);
	std::vector<uint8_t> bytes(static_cast<std::size_t>(length));
	if (PHYSFS_readBytes(file.get(), bytes.data(), length) != length) throw std::runtime_error("Cannot read owned model resource: " + path);
	return bytes;
}

std::string owned_skin_file(const std::string &texture, const std::string &selected_folder, mission_preparation *target)
{
	if (texture.empty() || texture == "." || texture == ".." || texture.find_first_of("/\\:") != std::string::npos)
		throw std::runtime_error("Invalid owned OOF skin name: " + texture);
	const auto dot = texture.find_last_of('.');
	const auto extension = dot == std::string::npos ? std::string{} : resource_key(texture.substr(dot));
	const auto stem = extension == ".tga" || extension == ".png" ? texture.substr(0, dot) : texture;
	// Keep existing TGA selections when both representations are installed.
	const auto find = [&](const std::string &folder) {
		const bool prefer_png = extension == ".png";
		for (const char *suffix : { prefer_png ? ".png" : ".tga", prefer_png ? ".tga" : ".png" }) {
			auto path = owned_mod_file("", folder + stem + suffix, target);
			if (!path.empty()) return path;
		}
		return std::string{};
	};
	auto path = find(selected_folder);
	if (path.empty() && selected_folder != "models/") path = find("models/");
	return path;
}

xl_compat::OwnedModelSet prepare_owned_models(int ordinal, mission_preparation *target = nullptr)
{
#ifdef __ANDROID__
	const auto started = android_profile_monotonic_us();
	unsigned reused_count = 0;
#endif
	xl_compat::OwnedModelSet result;
	auto &pending = result.models;
	auto &sources = result.sources;
	std::vector<std::string> folders;
	if (ordinal) {
		const auto number = std::to_string(ordinal < 0 ? -ordinal : ordinal);
		folders.push_back(std::string("models/") + (ordinal < 0 ? "slevel" : "level") + (number.size() < 2 ? "0" : "") + number + "/");
	}
	folders.push_back("models/");
	// A missing optional filename otherwise enumerates the same directory for
	// each model ID. Index the live view once and validate every match normally.
	std::map<std::string, std::set<std::string>> available;
	if (!target) {
		for (const auto &folder : folders) {
			auto path = owned_mod_path("", folder.substr(0, folder.size() - 1), nullptr);
			if (path.empty() || PHYSFSEXT_locateCorrectCase(path.data()) != 0) {
				available[folder];
				continue;
			}
			std::unique_ptr<char *, decltype(&PHYSFS_freeList)> entries(PHYSFS_enumerateFiles(path.c_str()), PHYSFS_freeList);
			if (!entries) continue;
			auto &names = available[folder];
			for (auto entry = entries.get(); *entry; ++entry) names.insert(resource_key(*entry));
		}
	}
	std::map<std::string, std::shared_ptr<xl_compat::OofResource>> by_path;
	std::map<std::string, std::shared_ptr<const xl_compat::PogBitmap>> skins_by_path;
	for (int id = 0; id < MAX_POLYGON_MODELS; ++id) {
		const auto mapping = xl_compat::model_name(id);
		if (mapping.shared >= 0) {
			const auto shared = pending.find(mapping.shared);
			if (shared != pending.end()) {
				pending.emplace(id, shared->second);
				continue;
			}
		}
		std::string path;
		std::string selected_folder;
		for (const auto &folder : folders) {
			const auto listing = available.find(folder);
			for (const auto &candidate : xl_compat::model_candidates(id)) {
				if (listing != available.end() && !listing->second.count(resource_key(candidate))) continue;
				path = owned_mod_file("", folder + candidate, target);
				if (!path.empty()) {
					selected_folder = folder;
					break;
				}
			}
			if (!path.empty()) break;
		}
		if (path.empty()) continue;
		const bool ase = resource_key(path).substr(path.size() - 4) == ".ase";
		const auto cached = by_path.find(path);
		if (cached != by_path.end()) {
			pending.emplace(id, cached->second);
			continue;
		}
		const auto model_bytes = read_model_resource(path, target);
		const auto model_hash = picosha2::hash256_hex_string(model_bytes);
		sources[path] = model_hash;
		// The published mission model is an immutable CPU owner. Reuse global
		// geometry only after rereading and hashing its model and every skin.
		// Level-local folders still take the normal decode path.
		if (!target && selected_folder == "models/") {
			const auto previous = mission_oof_models.find(id);
			const auto prior_model_hash = mission_mod_sources.find(path);
			if (previous != mission_oof_models.end() && previous->second->path == path && previous->second->ase == ase &&
			    prior_model_hash != mission_mod_sources.end() && prior_model_hash->second == model_hash) {
				bool same_skins = true;
				std::map<std::string, std::string> verified_skins;
				for (const auto &texture : previous->second->model.textures) {
					const auto skin_path = owned_skin_file(texture, selected_folder, target);
					const auto prior_skin_hash = mission_mod_sources.find(skin_path);
					if (skin_path.empty() || prior_skin_hash == mission_mod_sources.end()) {
						same_skins = false;
						break;
					}
					const auto bytes = read_model_resource(skin_path, target);
					const auto hash = picosha2::hash256_hex_string(bytes);
					if (hash != prior_skin_hash->second) {
						same_skins = false;
						break;
					}
					verified_skins.emplace(skin_path, hash);
				}
				if (same_skins) {
					for (const auto &entry : verified_skins) sources[entry.first] = entry.second;
					by_path.emplace(path, previous->second);
					pending.emplace(id, previous->second);
#ifdef __ANDROID__
					++reused_count;
#endif
					continue;
				}
			}
		}
		auto resource = std::make_shared<xl_compat::OofResource>();
		resource->path = path;
		resource->ase = ase;
		if (ase) {
			const std::string text(model_bytes.begin(), model_bytes.end());
			auto compiled = xl_compat::compile_ase_mesh(xl_compat::decode_ase_model(xl_compat::read_ase_records(text)));
			resource->model.textures = std::move(compiled.textures);
			resource->mesh = std::move(compiled.geometry);
			for (const auto &entry : compiled.gunpoints) {
				const auto &point = entry.second;
				resource->gunpoints.emplace(entry.first, xl_compat::GunVector{ xl_compat::gun_fixed(point[0] * 65536.0),
				                                                               xl_compat::gun_fixed(point[1] * 65536.0),
				                                                               xl_compat::gun_fixed(point[2] * 65536.0) });
			}
			resource->thrusters = std::move(compiled.thrusters);
		} else {
			resource->model = xl_compat::read_oof(model_bytes);
			resource->mesh = xl_compat::compile_oof_mesh(resource->model, mapping.flip_v, &resource->gunpoints);
		}
		for (const auto &texture : resource->model.textures) {
			const auto skin_path = owned_skin_file(texture, selected_folder, target);
			if (skin_path.empty()) throw std::runtime_error("Missing owned OOF skin: " + texture);
			auto &skin = skins_by_path[skin_path];
			if (!skin) {
				const auto bytes = read_model_resource(skin_path, target);
				skin = std::make_shared<const xl_compat::PogBitmap>(xl_compat::read_owned_image(bytes, skin_path));
				sources[skin_path] = picosha2::hash256_hex_string(bytes);
			}
			resource->skins.push_back(skin);
		}
		by_path.emplace(path, resource);
		pending.emplace(id, std::move(resource));
	}
#ifdef __ANDROID__
	if (reused_count)
		debug_log_force(DLOG_PROFILING, "XL reused verified model resources: ordinal=%d count=%u elapsed_us=%lld", ordinal, reused_count,
		                android_profile_monotonic_us() - started);
#endif
	return result;
}

void install_missing_oof_geometry()
{
	std::map<int, std::unique_ptr<NativeModel>> pending;
	for (const auto &entry : mission_oof_models) {
		if (entry.first < N_polygon_models && Polygon_models[entry.first].model_data) continue;
		const auto payload = xl_compat::oof_native_geometry(entry.second->mesh);
		polymodel model{};
		model.n_models = 1;
		model.model_data_size = int(payload.size());
		model.model_data = const_cast<ubyte *>(payload.data());
		model.rad = xl_compat::ModelGeometry(payload.data(), payload.size(), 1).custom_radius();
		model.submodel_rads[0] = model.rad;
		model.mins = { fix(entry.second->mesh.low[0] * 65536), fix(entry.second->mesh.low[1] * 65536), fix(entry.second->mesh.low[2] * 65536) };
		model.maxs = { fix(entry.second->mesh.high[0] * 65536), fix(entry.second->mesh.high[1] * 65536), fix(entry.second->mesh.high[2] * 65536) };
		model.submodel_mins[0] = model.mins;
		model.submodel_maxs[0] = model.maxs;
		pending.emplace(entry.first, std::make_unique<NativeModel>(model));
		mission_generated_models.insert(entry.first);
	}
	for (auto &entry : pending) {
		while (N_polygon_models <= entry.first) {
			Polygon_models[N_polygon_models] = {};
			Dying_modelnums[N_polygon_models] = Dead_modelnums[N_polygon_models] = -1;
			++N_polygon_models;
		}
		Polygon_models[entry.first] = entry.second->model;
		entry.second->model.model_data = nullptr;
	}
}
} // namespace

std::shared_ptr<const xl_compat::OofResource> xl_owned_oof_model(int id)
{
	const auto found = mission_oof_models.find(id);
	return found == mission_oof_models.end() ? nullptr : found->second;
}

xl_compat::OwnedModelSet xl_prepare_owned_models(int ordinal)
{
	if (!mission_requires_xl || !Current_mission || Current_mission->descent_version != 2) return {};
	if (ordinal > Last_level || ordinal < Last_secret_level) throw std::runtime_error("Invalid XL model level ordinal");
	return prepare_owned_models(ordinal);
}

extern "C" int xl_mission_music_path(const char *track, char *path, size_t capacity)
{
	const auto found = mission_music_paths.find(track);
	if (found == mission_music_paths.end() || found->second.size() >= capacity) return 0;
	std::memcpy(path, found->second.c_str(), found->second.size() + 1);
	return 1;
}

extern "C" void xl_apply_mission_music(bim_song_info **songs, int *count, const char *song_list_owner, int enabled)
{
	mission_music_paths.clear();
	mission_secret_songs.clear();
	mission_normal_songs = 0;
	if (!enabled || !mission_requires_xl || !Current_mission || !*songs || *count <= SONG_FIRST_LEVEL_SONG ||
	    mission_owns_resource_archive(song_list_owner) || mission_owns_resource_directory(song_list_owner)) return;
#ifdef __ANDROID__
	if (song_list_owner && *android_mission_assets_key()) {
		char resolved[PATH_MAX];
		for (const char *name : { "dxx-r.sng", "descent.sng" })
			if (android_mission_assets_find_owned_file(name, resolved, sizeof(resolved))) return;
	}
#endif
	try {
		const auto original = *songs;
		std::vector<bim_song_info> selected(original, original + SONG_FIRST_LEVEL_SONG);
		std::map<std::string, std::string> paths;
		const auto select = [&](bim_song_info &song, const std::string &name) {
			const auto path = owned_mod_file("", "music/" + name);
			if (path.empty()) return false;
			paths.emplace(name, path);
			std::snprintf(song.filename, sizeof(song.filename), "%s", name.c_str());
			return true;
		};
		select(selected[SONG_TITLE], "title.ogg");
		select(selected[SONG_BRIEFING], "briefing.ogg");
		select(selected[SONG_CREDITS], "credits.ogg");
		bool level_music = false;
		for (int level = 1; level <= Last_level; ++level) {
			char name[16];
			std::snprintf(name, sizeof(name), "level%02d.ogg", level);
			selected.push_back(original[SONG_FIRST_LEVEL_SONG + (level - 1) % (*count - SONG_FIRST_LEVEL_SONG)]);
			if (select(selected.back(), name)) level_music = true;
		}
		if (!level_music) {
			selected.resize(SONG_FIRST_LEVEL_SONG);
			selected.insert(selected.end(), original + SONG_FIRST_LEVEL_SONG, original + *count);
		}
		const int normal_songs = static_cast<int>(selected.size()) - SONG_FIRST_LEVEL_SONG;
		std::map<int, int> secret_songs;
		for (int level = -1; level >= Last_secret_level; --level) {
			char name[16];
			std::snprintf(name, sizeof(name), "slevel%02u.ogg", unsigned(-level));
			bim_song_info song{};
			if (select(song, name)) {
				secret_songs.emplace(level, static_cast<int>(selected.size()));
				selected.push_back(song);
			}
		}
		if (paths.empty()) return;
		auto *replacement = static_cast<bim_song_info *>(d_realloc(*songs, selected.size() * sizeof(bim_song_info)));
		if (!replacement) return;
		std::copy(selected.begin(), selected.end(), replacement);
		*songs = replacement;
		*count = static_cast<int>(selected.size());
		mission_music_paths.swap(paths);
		mission_secret_songs.swap(secret_songs);
		mission_normal_songs = normal_songs;
	} catch (const std::exception &error) {
		con_printf(CON_URGENT, "XL mission music: %s", error.what());
	}
}

extern "C" int xl_secret_music_slot(int ordinal, int fallback)
{
	if (ordinal >= 0 || !mission_normal_songs) return fallback;
	const auto match = mission_secret_songs.find(ordinal);
	return match == mission_secret_songs.end() ? SONG_FIRST_LEVEL_SONG + (-ordinal % mission_normal_songs) : match->second;
}

extern "C" int xl_resource_load_mod_data(void)
{
	if (!mission_requires_xl || !Current_mission || Current_mission->descent_version != 2) return 0;
	mod_rejection.clear();
	try {
		std::map<std::string, std::string> sources;
		if (!owned_base_ham_hash.empty()) sources.emplace(retail_ham_name, owned_base_ham_hash);
		const auto ham = owned_base_ham_hash.empty() ? owned_mod_file(".ham") : std::string{};
		const auto hxm = owned_mod_file(".hxm"), vham = selected_extension();
		for (const auto &path : { vham }) {
			if (!ham.empty() || path.empty()) continue;
			File file(PHYSFSX_openReadBuffered(path.c_str()), PHYSFS_close);
			if (!file) throw std::runtime_error("Cannot read XL mission definition: " + path);
			sources[path] = resource_hash(file.get(), path);
		}
		if (!ham.empty()) {
			File file(PHYSFSX_openReadBuffered(ham.c_str()), PHYSFS_close);
			auto target = XlPreparedResources::prepare_mission(nullptr);
			target->install_hxm();
#if defined(__ANDROID__) || defined(DXX_XL_CHECKPOINT_EXPORT)
			mod_save_capture_definitions();
#endif
			input_demo_assets_extra_ham_loaded(ham.c_str(), file.get());
			if (!vham.empty()) {
#ifdef __ANDROID__
				android_sound_trace_asset_open("extra_ham", vham.c_str());
#endif
#if defined(__ANDROID__) || defined(DXX_XL_CHECKPOINT_EXPORT)
				mod_save_capture_extra_ham(vham.c_str());
#endif
				File extension(PHYSFSX_openReadBuffered(vham.c_str()), PHYSFS_close);
				input_demo_assets_extra_ham_loaded(vham.c_str(), extension.get());
			}
			con_printf(CON_NORMAL, "XL mission definitions: HAM=%s HXM=%s VHAM=%s robots=%d models=%d\n",
			           ham.c_str(), hxm.c_str(), vham.c_str(), N_robot_types, N_polygon_models);
			return 1;
		}
		if (ham.empty() && !hxm.empty()) {
			File file(PHYSFSX_openReadBuffered(hxm.c_str()), PHYSFS_close);
			sources[hxm] = resource_hash(file.get(), hxm);
			mission_hxm_robot_replacements = install_mission_hxm(file.get());
		}
		if (ham.empty() && !vham.empty() && !bm_read_xl_extra_robots(vham.c_str()))
			throw std::runtime_error("Malformed XL mission V-HAM: " + vham);
		auto staged_models = xl_prepare_owned_models(0);
		mission_definition_sources = sources;
		sources.insert(staged_models.sources.begin(), staged_models.sources.end());
		mission_oof_models = std::move(staged_models.models);
		install_missing_oof_geometry();
		mission_mod_sources = std::move(sources);
		if (owned_base_ham_hash.empty() && ham.empty() && hxm.empty() && vham.empty() && mission_oof_models.empty()) return 0;
		con_printf(CON_NORMAL, "XL mission definitions: HAM=%s HXM=%s VHAM=%s robots=%d models=%d\n",
		           owned_base_ham_hash.empty() ? ham.c_str() : retail_ham_name, hxm.c_str(), vham.c_str(), N_robot_types, N_polygon_models);
		return 1;
	} catch (const std::exception &error) {
		// The caller has already reset to retail data; failed layers must not survive
		mod_rejection = error.what();
		mission_oof_models.clear();
		mission_mod_sources.clear();
		mission_definition_sources.clear();
		mission_hxm_robot_replacements = false;
		mission_generated_models.clear();
		piggy_load_mission_data();
		con_printf(CON_URGENT, "XL mission definitions rejected: %s\n", mod_rejection.c_str());
		return -1;
	}
}

const std::map<std::string, std::string> &xl_resource_mod_sources()
{
	return mission_mod_sources;
}

bool xl_resource_same_mod_sources(const std::map<std::string, std::string> &saved, const std::map<std::string, std::string> &incoming)
{
	if (saved == incoming) return true;
	// Multiple models can reference the same skin with different capitalization
	const auto canonical = [](const auto &sources) -> std::optional<std::map<std::string, std::string>> {
		std::map<std::string, std::string> result;
		for (const auto &[path, digest] : sources) {
			const auto [entry, inserted] = result.emplace(resource_key(path), digest);
			if (!inserted && entry->second != digest) return std::nullopt;
		}
		return result;
	};
	const auto expected = canonical(saved);
	return expected && expected == canonical(incoming);
}

#ifdef __ANDROID__
namespace
{
struct RestoreSourceCandidate {
	std::string filename, mission_key;
	std::vector<unsigned char> level_bytes;
	unsigned mission_generation = 0;
	uint64_t context_generation = 0;
	int ordinal = 0;
	std::size_t object_count = 0;
	bool approved = false;
	std::unique_ptr<XlPreparedResources> resources;
};
bool restore_resources_active = false;
std::unique_ptr<RestoreSourceCandidate> restore_source_candidate;
std::shared_ptr<const xl_compat::ScopedTextureResources> restore_texture_owner;
} // namespace

void xl_restore_resources_approve(bool sources_match)
{
	if (!sources_match) {
		restore_source_candidate.reset();
		restore_texture_owner.reset();
	} else if (restore_source_candidate) restore_source_candidate->approved = true;
}

void xl_restore_resources_finished()
{
	restore_source_candidate.reset();
	restore_texture_owner.reset();
	restore_resources_active = false;
}

std::unique_ptr<XlPreparedResources> xl_take_restore_resources(const char *filename, int ordinal,
                                                               const std::vector<unsigned char> &bytes,
                                                               const xl_compat::Inventory &level)
{
	auto candidate = std::move(restore_source_candidate);
	if (!restore_resources_active || !candidate || !candidate->approved ||
	    candidate->ordinal != ordinal || candidate->filename != filename ||
	    candidate->level_bytes != bytes || candidate->object_count != level.objects.size() ||
	    candidate->mission_key != android_mission_assets_key() ||
	    candidate->mission_generation != android_mission_assets_generation())
		return {};
	android_lifecycle_diagnostic_snapshot lifecycle;
	android_lifecycle_diagnostics_get_snapshot(&lifecycle);
	if (candidate->context_generation != lifecycle.context_generation) return {};
	XlPreparedResources::check_selected_definitions();
	debug_log_force(DLOG_PROFILING, "XL reused save-verified level resources: ordinal=%d file=%s", ordinal, filename);
	return std::move(candidate->resources);
}
#endif

std::map<std::string, std::string> xl_resource_sources_for_level(int ordinal, std::map<int, int> *effect_frames)
{
	if (effect_frames) effect_frames->clear();
#ifdef __ANDROID__
	if (restore_resources_active) restore_source_candidate.reset();
#endif
	if (!mission_requires_xl || !Current_mission || Current_mission->descent_version != 2) return {};
	if (!ordinal || ordinal > Last_level || ordinal < Last_secret_level)
		throw std::runtime_error("Invalid XL save source level ordinal");
	const char *filename = ordinal < 0 ? Secret_level_names[-ordinal - 1] : Level_names[ordinal - 1];
	xl_compat::TargetSources target(startup_origin);
	const auto bytes = target.archive_bytes(filename, 64 * 1024 * 1024);
	if (!bytes) throw std::runtime_error("XL save source level is missing from its original archive");
	const auto level = Current_mission->enhanced == MISSION_ENHANCED_XL ? xl_compat::inspect_mission_level(*bytes) : xl_compat::inspect_level(*bytes);
	// Reconstruct the same retained source set as level entry, including scoped
	// texture precedence and native HXM/bank dependencies, without installing it
	auto resources = std::make_unique<XlPreparedResources>(filename, &level, ordinal);
	if (effect_frames) *effect_frames = resources->effect_frame_counts();
	auto sources = resources->sources();
#ifdef __ANDROID__
	// Mission publication is fixed during one restore. Keep this freshly read
	// owner only when single-player translation will retain every source object.
	if (restore_resources_active && level.level_version > 8 &&
	    std::none_of(level.objects.begin(), level.objects.end(), [](const auto &object) { return object.multiplayer != 0; })) {
		android_lifecycle_diagnostic_snapshot lifecycle;
		android_lifecycle_diagnostics_get_snapshot(&lifecycle);
		auto candidate = std::make_unique<RestoreSourceCandidate>();
		candidate->filename = filename;
		candidate->mission_key = android_mission_assets_key();
		candidate->level_bytes = *bytes;
		candidate->mission_generation = android_mission_assets_generation();
		candidate->context_generation = lifecycle.context_generation;
		candidate->ordinal = ordinal;
		candidate->object_count = level.objects.size();
		candidate->resources = std::move(resources);
		restore_source_candidate = std::move(candidate);
	}
#endif
	return sources;
}

extern "C" int xl_model_gun_point(const object *shooter, int gun, vms_vector *point)
{
	if (!mission_requires_xl || !shooter || !point || gun < 0 || gun >= 8) return 0;
	const auto resource = xl_owned_oof_model(shooter->rtype.pobj_info.model_num);
	if (!resource || resource->gunpoints.empty()) return 0;
	if (!resource->ase && shooter->type != OBJ_ROBOT) return 0;
	// XL selects the model's complete gun array when it has any authored markers
	*point = {};
	const auto found = resource->gunpoints.find(gun);
	if (found != resource->gunpoints.end()) {
		point->x = found->second[0];
		point->y = found->second[1];
		point->z = found->second[2];
	}
	return 1;
}

extern "C" int xl_robot_gun_point(const object *robot, int gun, vms_vector *point)
{
	if (!mission_requires_xl) return 0;
	try {
		if (!robot || !point || robot->id >= N_robot_types || gun < 0 || gun >= MAX_GUNS ||
		    robot->rtype.pobj_info.model_num < 0 || robot->rtype.pobj_info.model_num >= N_polygon_models)
			throw std::runtime_error("XL gun transform requires installed robot and model definitions");
		static_assert(MAX_SUBMODELS == 10, "XL fixed gun header extent changed");
		const auto &definition = Robot_info[robot->id];
		const auto &model = Polygon_models[robot->rtype.pobj_info.model_num];
		const auto vector = [](const vms_vector &v) { return xl_compat::GunVector{ v.x, v.y, v.z }; };
		std::array<xl_compat::GunPart, MAX_SUBMODELS> parts{};
		for (int i = 0; i < MAX_SUBMODELS; ++i) {
			const auto &angle = robot->rtype.pobj_info.anim_angles[i];
			parts[i] = { model.submodel_parents[i], vector(model.submodel_offsets[i]), { angle.p, angle.b, angle.h } };
		}
		vms_vector local = definition.gun_points[gun];
		xl_model_gun_point(robot, gun, &local);
		const xl_compat::GunMatrix orientation{ vector(robot->orient.rvec), vector(robot->orient.uvec), vector(robot->orient.fvec) };
		const auto result = xl_compat::robot_gun_point(vector(local), definition.gun_submodels[gun], parts, orientation, vector(robot->pos));
		*point = { result[0], result[1], result[2] };
		return 1;
	} catch (const std::exception &error) {
		Error("Cannot transform XL robot gun point: %s", error.what());
	}
	return 0;
}

extern "C" void xl_resource_commit_mission(void)
{
	// Seal from the parsed descriptor or selected HOG, never from texture presence
	mission_requires_xl = mounted_mission_requires_xl(true);
}

extern "C" unsigned long long xl_route_resource_identity(void)
{
	if (!xl_resource_texture_scope_enabled())
		return 0;

	// A replacement overlay can change shot visibility without changing level geometry.
	// Use installed texture sources even when no mission model set was published.
	unsigned long long hash = 14695981039346656037ULL;
	const auto *textures = prepared_resources ? prepared_resources->scoped_textures() : nullptr;
	if (!textures)
		return hash;
	hash = (hash ^ textures->texture_target) * 1099511628211ULL;
	for (const auto &image : textures->images) {
		for (const auto *field : { &image.path, &image.hash }) {
			for (const unsigned char byte : *field)
				hash = (hash ^ byte) * 1099511628211ULL;
			hash *= 1099511628211ULL;
		}
	}
	return hash ? hash : 1;
}

extern "C" int xl_resource_texture_scope_enabled(void)
{
	return mission_requires_xl;
}

extern "C" int xl_resource_owns_installation(const char *source)
{
#ifdef __ANDROID__
	// Launcher-owned file-set projections carry installed addons separately from retail HAM
	if (android_mission_assets_owns_installation(source)) return 1;
#endif
	return source && !startup_origin.empty() && startup_origin == source;
}

extern "C" const char *xl_resource_base_rejection(void)
{
	base_rejection.clear();
	try {
		// The browser flag is only a hint; mounted level headers remain authoritative
		if (!mission_requires_xl && !mounted_mission_requires_xl()) return base_rejection.c_str();
		if (!vertigo_rejection.empty()) throw std::runtime_error(vertigo_rejection);
		if (!mod_rejection.empty()) throw std::runtime_error(mod_rejection);
		if (startup_ham_hash.empty()) throw std::runtime_error("trusted startup base HAM is unavailable for XL resource admission");
		File file(PHYSFSX_openReadBuffered(startup_ham_name.c_str()), PHYSFS_close);
		if (!file) throw std::runtime_error("required base HAM is missing: " + startup_ham_name);
		const auto hash = resource_hash(file.get(), startup_ham_name);
		if (hash == startup_ham_hash) owned_base_ham_hash.clear();
		else {
			if (startup_ham_name != retail_ham_name || !mission_owns_resource_archive(PHYSFS_getRealDir(startup_ham_name.c_str())))
				throw std::runtime_error("mission overrides base HAM definitions outside the owned HOG; previous resources were retained");
			if (hash != owned_base_ham_hash) (void) XlPreparedHam(file.get());
			owned_base_ham_hash = hash;
		}
		for (std::size_t i = 0; i < sound_banks.size(); ++i)
			if (optional_resource_hash(sound_banks[i]) != startup_sound_hashes[i])
				throw std::runtime_error(std::string("mission changes base sound bank ") + sound_banks[i] + ": custom sound-bank initialization is unqualified; previous resources were retained");
		// Descriptor initialization may transition from D1 and reset the default graphics registry
		if (Current_mission && Current_mission->enhanced == MISSION_ENHANCED_XL)
			xl_validate_level_graphics(DEFAULT_LEVEL_PALETTE);
	} catch (const std::exception &error) {
		owned_base_ham_hash.clear();
		base_rejection = error.what();
	}
	return base_rejection.c_str();
}

void xl_validate_level_graphics(const std::string &palette)
{
	const auto names = graphics_bank_names(palette);
	const auto &name = names.first, &pig = names.second;
	for (const auto &resource : { name, pig }) {
		const auto trusted = startup_graphics_hashes.find(resource);
		if (trusted == startup_graphics_hashes.end() || trusted->second.empty())
			throw std::runtime_error("unqualified graphics resource: " + resource + "; no trusted startup definition");
		const auto current = optional_resource_hash(resource.c_str());
		if (current.empty()) throw std::runtime_error("required graphics resource is missing: " + resource);
		if (current != trusted->second)
			throw std::runtime_error("mission changes graphics resource " + resource + ": custom palette/PIG initialization is unqualified");
	}
}

extern "C" void xl_resource_baseline_clear(void)
{
	installed_resources = nullptr;
	mission_base.reset();
}

extern "C" void xl_resource_baseline_capture(void)
{
	installed_resources = nullptr;
	// Called after mission HAM initialization, before level replacements
	mission_base.reset();
	try {
		mission_base = std::make_unique<MissionDefinitions>();
	} catch (...) {
		// No exception may cross the native mission loader; preflight fails closed
	}
}

struct XlPreparedResources::State {
	struct Publication {
		xl_compat::OwnedModelSet owned_models;
		std::map<std::string, std::string> definition_sources;
		std::set<int> generated_models;
	};
	Publication publication;
	std::vector<unsigned char> level_bytes;
	std::unique_ptr<xl_compat::Inventory> level_inventory;
	std::shared_ptr<const xl_compat::ScopedTextureResources> scoped_textures;
	std::unique_ptr<const xl_compat::ScopedTexturePlayback> texture_playback;
	std::unique_ptr<const xl_compat::ScopedTexturePlayback> wall_playback;
	std::shared_ptr<const XlResourceBanks> banks;
	std::vector<unsigned char> palette_bytes;
	std::unique_ptr<XlPreparedHam> incoming_ham;
	std::unique_ptr<XlPreparedHam> incoming_extra;
	std::map<std::string, std::string> definition_sources;
	std::set<int> generated_models;
	bool complete_mission = false;
	bool mission_hxm_robots = false;
	std::vector<std::vector<unsigned char>> definition_layers;
	xl_compat::OwnedModelSet owned_models;
	MissionDefinitions definitions;
	xl_assets::ObjectDependencies graph;
	bool has_hxm = false;
	bool installed = false;
	bool mission_definitions = false;
	int camera_robot = -1, camera_model = -1;
	HxmChanges changes;
	xl_compat::MissionLightingCompanions lighting;
	bool classic_lighting = false;
	std::shared_ptr<const xl_compat::MessageResources> messages;
	std::shared_ptr<const xl_compat::AudioResources> audio;
	std::unique_ptr<xl_compat::PreparedAudioInstall> audio_install;
	std::shared_ptr<const xl_compat::ParticleImageResource> particle_image;
	std::shared_ptr<const xl_compat::ParticleImageResource> smoke_image;
	std::shared_ptr<const xl_compat::ParticleImageResource> bubble_image;
	std::shared_ptr<const xl_compat::ParticleImageResource> rain_image;
	std::shared_ptr<const xl_compat::ParticleImageResource> snow_image;
	std::shared_ptr<const xl_compat::ParticleImageResource> lightning_image;
	std::shared_ptr<const xl_compat::ParticleImageResource> powerup_glare_image;
	std::array<std::shared_ptr<const xl_compat::AnimatedImageResource>, 2> time_equipment_images;
	bool time_equipment_required = false;
	std::vector<std::unique_ptr<NativeModel>> native_models;
	struct CollisionModel {
		xl_compat::RenderModelSphere sphere;
		std::vector<xl_compat::ModelHitboxBounds> bounds;
		xl_compat::ModelHitboxTransform transform;
		explicit CollisionModel(const xl_compat::ModelRenderGeometry &geometry) : sphere(geometry.bounding_sphere()), bounds(geometry.hitbox_bounds()), transform(bounds) {}
	};
	std::vector<std::unique_ptr<CollisionModel>> hitboxes;
	int hitbox_frame = 1;
	std::unique_ptr<xl_pog_resources, decltype(&xl_pog_free)> pog{ nullptr, xl_pog_free };

	void prepare_native_models()
	{
		native_models.resize(definitions.models.size());
		for (const int id : changes.models)
			native_models[id] = std::make_unique<NativeModel>(definitions.models[id]);
	}

	void prepare_models(int ordinal, mission_preparation *target = nullptr)
	{
		owned_models = complete_mission ? prepare_owned_models(ordinal, target) : xl_prepare_owned_models(ordinal);
		const auto &sources = complete_mission ? definition_sources : mission_definition_sources;
		owned_models.sources.insert(sources.begin(), sources.end());
		for (const auto &entry : owned_models.models) {
			const int id = entry.first;
			if (changes.models.count(id)) continue;
			if (std::size_t(id) < definitions.models.size() && definitions.models[id].model_data && (complete_mission || !mission_generated_models.count(id))) continue;
			const std::size_t size = (std::max) (definitions.models.size(), std::size_t(id + 1));
			definitions.models.resize(size);
			definitions.payloads.resize(size);
			definitions.dying.resize(size, -1);
			definitions.dead.resize(size, -1);
			definitions.custom_radii.resize(size);
			definitions.base_radii.resize(size);
			auto &payload = definitions.payloads[id];
			payload = xl_compat::oof_native_geometry(entry.second->mesh);
			auto &model = definitions.models[id];
			model = {};
			model.n_models = 1;
			model.model_data_size = int(payload.size());
			model.model_data = payload.data();
			model.rad = xl_compat::ModelGeometry(payload.data(), payload.size(), 1).custom_radius();
			model.submodel_rads[0] = model.rad;
			const auto &mesh = entry.second->mesh;
			model.mins = { fix(mesh.low[0] * 65536), fix(mesh.low[1] * 65536), fix(mesh.low[2] * 65536) };
			model.maxs = { fix(mesh.high[0] * 65536), fix(mesh.high[1] * 65536), fix(mesh.high[2] * 65536) };
			model.submodel_mins[0] = model.mins;
			model.submodel_maxs[0] = model.maxs;
			definitions.custom_radii[id] = model.rad;
			changes.models.insert(id);
			if (complete_mission) generated_models.insert(id);
			has_hxm = true;
		}
		bind_graph();
		prepare_native_models();
		if (mission_definitions) publication = { owned_models, definition_sources, generated_models };
	}

	explicit State(MissionDefinitions base) : definitions(std::move(base))
	{
		// Vector copying owns bytes, but model headers still need their pointers rebound
		for (std::size_t id = 0; id < definitions.models.size(); ++id)
			if (!definitions.payloads[id].empty())
				definitions.models[id].model_data = definitions.payloads[id].data();
		bind_graph();
	}
	void bind_graph()
	{
		graph = xl_assets::ObjectDependencies{};
		definitions.bind_dependencies(graph);
		graph.resource_banks = banks.get();
		graph.require_owned_banks = mission_definitions;
		graph.xl_boss_spawning = true;
	}
};

#ifdef __ANDROID__
void xl_restore_resources_begin()
{
	restore_source_candidate.reset();
	// Mission selection can release the installed owner before save preflight
	restore_texture_owner = prepared_resources && prepared_resources->state->installed
	                            ? prepared_resources->state->scoped_textures
	                            : nullptr;
	restore_resources_active = true;
}
#endif

XlPreparedResources::~XlPreparedResources()
{
	if (installed_resources == this) installed_resources = nullptr;
}

xl_assets::ObjectDependencies &XlPreparedResources::dependencies()
{
	return state->graph;
}

XlPreparedResources::XlPreparedResources(XlPreparedHam incoming)
{
	state = std::make_unique<State>(MissionDefinitions(incoming.tables()));
	state->incoming_ham = std::make_unique<XlPreparedHam>(std::move(incoming));
	state->mission_definitions = true;
	state->bind_graph();
}

std::unique_ptr<XlPreparedResources> XlPreparedResources::prepare_mission(mission_preparation *mission)
{
	if (mission && (!mission_prepared_descriptor(mission) || mission_prepared_descriptor(mission)->descent_version != 2))
		throw std::runtime_error("Incoming resource preparation requires a D2 descriptor");
	std::optional<std::vector<unsigned char>> archive_ham;
	if (mission && startup_ham_name == retail_ham_name) {
		xl_compat::TargetSources target(mission, startup_origin);
		archive_ham = target.archive_bytes(retail_ham_name, 64 * 1024 * 1024);
		if (archive_ham && picosha2::hash256_hex_string(*archive_ham) == startup_ham_hash) archive_ham.reset();
	}
	const auto ham = archive_ham ? std::string{} : owned_mod_file(".ham", {}, mission);
	XlPreparedHam incoming = [&] {
		if (archive_ham) return XlPreparedHam(std::move(*archive_ham));
		if (ham.empty()) {
			if (startup_ham_hash.empty() || startup_origin.empty())
				throw std::runtime_error("Incoming mission has no trusted startup HAM origin");
			auto bytes = xl_retain_origin_resource(startup_origin, startup_ham_name);
			if (picosha2::hash256_hex_string(bytes) != startup_ham_hash)
				throw std::runtime_error("Captured startup HAM changed before incoming preparation");
			return XlPreparedHam(std::move(bytes));
		}
		auto file = incoming_owned_file(mission, ham);
		return XlPreparedHam(file.get());
	}();
	const auto hash = incoming.source_hash();
	auto result = std::make_unique<XlPreparedResources>(std::move(incoming));
	result->state->complete_mission = true;
	result->state->definition_sources[ham.empty() ? resource_key(startup_ham_name) : ham] = hash;
	// Source stage zero loads Vertigo before a full custom HAM replaces the tables
	if (!archive_ham && ham.empty() && mission && mission_prepared_descriptor(mission)->enhanced == MISSION_ENHANCED_XL) {
		xl_compat::TargetSources sources(mission, startup_origin);
		const auto owned_bytes = [&](const char *path) {
			auto bytes = sources.directory_bytes(path, 64 * 1024 * 1024);
			if (!bytes) bytes = sources.directory_bytes(path, 64 * 1024 * 1024, true);
			return bytes;
		};
		std::optional<std::vector<unsigned char>> vertigo;
		std::string origin;
		for (const char *path : { "d2x.ham", "data/d2x.ham" }) {
			vertigo = owned_bytes(path);
			if (vertigo) {
				origin = path;
				break;
			}
		}
		if (!vertigo)
			for (const char *path : { "d2x.hog", "missions/d2x.hog", "data/d2x.hog" }) {
				const auto archive = owned_bytes(path);
				if (!archive) continue;
				vertigo = xl_find_archive_resource(*archive, ".hog", "d2x.ham", 64 * 1024 * 1024);
				if (!vertigo) throw std::runtime_error("Incoming Vertigo archive lacks d2x.ham");
				origin = std::string(path) + "/d2x.ham";
				break;
			}
		if (!vertigo) {
			vertigo = metadata_addon_bytes("d2x.ham");
			if (vertigo) origin = "d2x.ham";
		}
		if (vertigo) {
			if (picosha2::hash256_hex_string(*vertigo) != original_vertigo_hash)
				throw std::runtime_error("Incoming XL requires the qualified original Vertigo d2x.ham");
			result->state->definition_sources[origin] = result->prepare_vham(std::move(*vertigo));
			if (result->dependencies().robot_count != 78)
				throw std::runtime_error("Incoming original Vertigo extension has unexpected robot count");
		}
	}
	const auto hxm = owned_mod_file(".hxm", {}, mission);
	if (!hxm.empty()) {
		auto replacement = incoming_owned_file(mission, hxm);
		result->state->definition_sources[hxm] = result->prepare_hxm(replacement.get(), &result->state->mission_hxm_robots);
	}
	const auto vham = mission ? owned_mod_file(".vham", {}, mission) : selected_extension();
	if (!vham.empty()) {
		auto extension = incoming_owned_file(mission, vham);
		result->state->definition_sources[vham] = result->prepare_vham(extension.get());
	} else if (mission) {
		const auto name = mission_extension_name(mission);
		if (!name.empty()) {
			xl_compat::TargetSources target(mission, startup_origin);
			if (auto bytes = target.archive_bytes(name, 64 * 1024 * 1024))
				result->state->definition_sources[name] = result->prepare_vham(std::move(*bytes));
		}
	}
	result->state->prepare_models(0, mission);
	return result;
}

const std::map<std::string, std::string> &XlPreparedResources::sources() const
{
	return state->owned_models.sources;
}

std::unique_ptr<XlPreparedResources> XlPreparedResources::prepare_level(mission_preparation *mission, int ordinal)
{
	auto result = prepare_level_inputs(mission, ordinal);
	xl_compat::TargetSources target(mission, startup_origin);
	xl_validate_incoming_requirements(result->level_inventory(), false, false, result->state->graph, mission, target, result->has_scoped_textures(), result->mission_replaces_robots());
	return result;
}

std::unique_ptr<XlPreparedResources> XlPreparedResources::prepare_level_inputs(mission_preparation *mission, int ordinal)
{
	xl_compat::TargetSources target(mission, startup_origin);
	const char *filename = mission_prepared_level(mission, ordinal);
	if (!filename) throw std::runtime_error("Incoming resource level is absent from its descriptor");
	auto bytes = target.archive_bytes(filename, 64 * 1024 * 1024);
	if (!bytes) throw std::runtime_error("Incoming level is missing from its target HOG");
	const auto *descriptor = mission_prepared_descriptor(mission);
	auto inventory = std::make_unique<xl_compat::Inventory>(descriptor->enhanced == MISSION_ENHANCED_XL ? xl_compat::inspect_mission_level(*bytes) : xl_compat::inspect_level(*bytes));
	auto result = prepare_mission(mission);
	result->prepare_level_resources(filename, inventory.get(), ordinal, mission, &target);
	result->prepare_scoped_textures(*inventory, ordinal, target);
	result->state->level_bytes = std::move(*bytes);
	result->state->level_inventory = std::move(inventory);
	return result;
}

static void validate_blastable_strips(const xl_compat::Inventory &level, const std::vector<xl_compat::ScopedTextureDoor> &strips)
{
	for (const auto &strip : strips)
		for (const auto &wall : level.walls) {
			if (wall.type != WALL_BLASTABLE || wall.clip != strip.clip) continue;
			if (wall.segment < 0 || std::size_t(wall.segment) >= level.segments.size() || wall.side < 0 || wall.side >= 6)
				throw std::runtime_error("Blastable strip has invalid incoming geometry");
			const int child = level.segments[wall.segment].children[wall.side];
			if (child < 0 || std::size_t(child) >= level.segments.size())
				throw std::runtime_error("Blastable strip requires a reciprocal wall pair");
			int back_side = -1;
			for (int side = 0; side < 6; ++side)
				if (level.segments[child].children[side] == wall.segment) {
					if (back_side >= 0) throw std::runtime_error("Blastable strip has ambiguous reciprocal geometry");
					back_side = side;
				}
			if (back_side < 0) throw std::runtime_error("Blastable strip requires reciprocal geometry");
			const int back_index = level.segments[child].sides[back_side].wall;
			// Source permits an open reciprocal side, but an authored back wall must own the same clip
			if (back_index < 0) continue;
			if (std::size_t(back_index) >= level.walls.size()) throw std::runtime_error("Blastable strip has an invalid reciprocal wall");
			const auto &back = level.walls[back_index];
			if (back.segment != child || back.side != back_side || back.type != WALL_BLASTABLE || back.clip != wall.clip)
				throw std::runtime_error("Blastable strip requires the same clip on both reciprocal walls");
		}
}

void XlPreparedResources::prepare_scoped_textures(const xl_compat::Inventory &level, int ordinal, xl_compat::TargetSources &target)
{
	auto dependencies = state->graph;
	if (!state->banks) throw std::runtime_error("Scoped textures require retained native banks");
	dependencies.require_owned_banks = true;
	xl_collect_incoming_dependencies(level, false, dependencies);
	xl_compat::ScopedTexturePreparationTiming *timing = nullptr;
#ifdef __ANDROID__
	const auto images_started = android_profile_monotonic_us();
	xl_compat::ScopedTexturePreparationTiming texture_timing;
	texture_timing.now = android_profile_monotonic_us;
	timing = &texture_timing;
#endif
	const auto *previous = prepared_resources ? prepared_resources->scoped_textures() : nullptr;
#ifdef __ANDROID__
	auto retained = std::move(restore_texture_owner);
	if (!previous) previous = retained.get();
#endif
	auto textures = std::make_shared<const xl_compat::ScopedTextureResources>(
	    xl_compat::ScopedTextureResources::prepare(target, dependencies, ordinal, state->pog.get(), timing, previous));
#ifdef __ANDROID__
	retained.reset();
	const auto playback_started = android_profile_monotonic_us();
	debug_log_force(DLOG_PROFILING, "XL scoped image phases: ordinal=%d count=%zu reused=%zu parallel=%zu headers_us=%lld reads_us=%lld decode_us=%lld shrink_us=%lld hash_us=%lld",
	                ordinal, textures->images.size(), textures->reused_images, texture_timing.parallel_images, texture_timing.headers_us, texture_timing.reads_us, texture_timing.decode_us,
	                texture_timing.shrink_us, texture_timing.hash_us);
#endif
	if (textures->texture_target)
		con_printf(CON_NORMAL, "XL scoped textures: selected %u pixel target for %zu authored images\n", textures->texture_target, textures->images.size());
	for (const auto &image : textures->images) state->owned_models.sources.emplace(image.path, image.hash);
	state->texture_playback = std::make_unique<const xl_compat::ScopedTexturePlayback>(
	    xl_compat::ScopedTexturePlayback::prepare(*textures, dependencies));
#ifdef __ANDROID__
	const auto storage_started = android_profile_monotonic_us();
#endif
	if (level.level_version <= 8 && (!state->texture_playback->effects.empty() || !state->texture_playback->clips.empty() || !state->texture_playback->doors.empty()))
		throw std::runtime_error("Clocked animation frames on a classic mine require XL texture playback");
	validate_blastable_strips(level, state->texture_playback->doors);
	if (!state->texture_playback->doors.empty()) {
		auto wall_playback = std::make_unique<xl_compat::ScopedTexturePlayback>();
		if (state->wall_playback) wall_playback->doors = state->wall_playback->doors;
		const auto &scoped_doors = state->texture_playback->doors;
		wall_playback->doors.insert(wall_playback->doors.end(), scoped_doors.begin(), scoped_doors.end());
		state->wall_playback = std::move(wall_playback);
	}
	if (!textures->images.empty()) {
		for (const auto &image : textures->images)
			if (const char *error = ogl_xl_rgba_prepare(int(image.bitmap.width), int(image.bitmap.frame_height())))
				throw std::runtime_error(std::string("Scoped texture: ") + error);
		std::unique_ptr<xl_pog_resources, decltype(&xl_pog_free)> pixels(
		    xl_pog_prepare_scoped(*textures, dependencies, state->pog.get()), xl_pog_free);
		if (!xl_pog_prepare_storage(pixels.get())) throw std::runtime_error("Cannot prepare native scoped texture storage");
		state->pog = std::move(pixels);
	}
	state->scoped_textures = std::move(textures);
#ifdef __ANDROID__
	debug_log_force(DLOG_PROFILING, "XL scoped phases: ordinal=%d images_us=%lld playback_us=%lld storage_us=%lld", ordinal,
	                playback_started - images_started, storage_started - playback_started, android_profile_monotonic_us() - storage_started);
#endif
}

const xl_compat::Inventory &XlPreparedResources::level_inventory() const
{
	if (!state || !state->level_inventory) throw std::runtime_error("Resource owner has no retained incoming level");
	return *state->level_inventory;
}

const xl_compat::ScopedTextureResources *XlPreparedResources::scoped_textures() const
{
	return state ? state->scoped_textures.get() : nullptr;
}

const xl_compat::ScopedTexturePlayback *XlPreparedResources::scoped_texture_playback() const
{
	return state ? state->texture_playback.get() : nullptr;
}

const xl_compat::ScopedTexturePlayback *XlPreparedResources::wall_texture_playback() const
{
	return state ? state->wall_playback.get() : nullptr;
}

std::map<int, int> XlPreparedResources::effect_frame_counts() const
{
	std::map<int, int> result;
	const auto *pog = state ? state->pog.get() : nullptr;
	for (int row = 0; row < xl_pog_effect_count(pog); ++row) {
		const auto *effect = xl_pog_effect_entry(pog, row);
		result.emplace(effect->effect, int(effect->frames));
	}
	return result;
}

bool XlPreparedResources::has_scoped_textures() const
{
	return state && state->scoped_textures && !state->scoped_textures->images.empty() &&
	       state->texture_playback && state->pog && xl_pog_scoped_owner(state->pog.get());
}

XlPreparedResources::XlPreparedResources(XlPreparedResources &&other) noexcept : state(std::move(other.state))
{
	if (installed_resources == &other) installed_resources = this;
}
XlPreparedResources &XlPreparedResources::operator=(XlPreparedResources &&other) noexcept
{
	if (this == &other) return *this;
	if (installed_resources == this) installed_resources = nullptr;
	state = std::move(other.state);
	if (installed_resources == &other) installed_resources = this;
	return *this;
}

void XlPreparedResources::prepare_banks(const std::string &palette)
{
	if (state->scoped_textures) throw std::runtime_error("Banks must be prepared before scoped textures");
	if (state->installed) throw std::runtime_error("Cannot prepare banks after resource publication");
	if (state->pog) throw std::runtime_error("Banks must be prepared before POG admission");
	const auto names = graphics_bank_names(palette);
	auto palette_bytes = retained_bank_source(names.first);
	std::size_t bank = GameArg.SndDigiSampleRate == 22050 ? 1 : 0;
	if (startup_sound_hashes[bank].empty()) bank = 1 - bank;
	const auto bitmap_source = startup_bank_sources.find(names.second);
	const auto sound_source = startup_bank_sources.find(sound_banks[bank]);
	if (bitmap_source == startup_bank_sources.end() || sound_source == startup_bank_sources.end())
		throw std::runtime_error("No qualified startup bitmap or sound bank origin");
	auto bitmap_bytes = xl_retain_origin_resource(bitmap_source->second.origin, bitmap_source->second.member);
	auto sound_bytes = xl_retain_origin_resource(sound_source->second.origin, sound_source->second.member);
	const int rate = bank ? 22050 : 11025;
	auto prepared = prepared_bank_cache;
	// Compare every reread byte against the previously hash-verified immutable owner
	if (!prepared || prepared->bitmap_hash() != bitmap_source->second.hash ||
	    prepared->sound_hash() != sound_source->second.hash || !prepared->matches(bitmap_bytes, sound_bytes, rate)) {
		prepared = std::make_shared<XlResourceBanks>(std::move(bitmap_bytes), std::move(sound_bytes), rate,
		                                             bitmap_source->second.hash, sound_source->second.hash);
		prepared_bank_cache = prepared;
	}
	state->banks = std::move(prepared);
	state->palette_bytes = std::move(palette_bytes);
	state->bind_graph();
}

bool XlPreparedResources::mission_replaces_robots() const
{
	return state->mission_hxm_robots;
}

std::string XlPreparedResources::prepare_hxm(PHYSFS_file *file, bool *replaced_robots)
{
	if (state->scoped_textures) throw std::runtime_error("HXM must be prepared before scoped textures");
	if (state->installed) throw std::runtime_error("Cannot prepare HXM after resource publication");
	if (state->pog) throw std::runtime_error("HXM must be prepared before POG admission");
	const auto &graph = state->graph;
	auto retained = xl_retain_resource(file);
	auto staged = std::make_unique<State>(state->definitions);
	staged->changes = state->changes;
	bool replaces_robots = false;
	xl_read_retained_resource(retained, [&](PHYSFS_file *input) {
		if (!bm_validate_hxm_for_tables(input, graph.robot_count, graph.joint_count, graph.model_count, 0))
			throw std::runtime_error("HXM definitions do not match the target tables");
		replaces_robots = validate_hxm_dependencies(input, staged->definitions, staged->graph, staged->changes, false, true).replaces_robots;
	});
	staged->prepare_native_models();
	auto hash = picosha2::hash256_hex_string(retained);
	state->definition_layers.push_back(std::move(retained));
	state->definitions = std::move(staged->definitions);
	state->changes = std::move(staged->changes);
	state->native_models = std::move(staged->native_models);
	state->bind_graph();
	state->has_hxm = true;
	if (replaced_robots) *replaced_robots = replaces_robots;
	return hash;
}

std::string XlPreparedResources::prepare_vham(PHYSFS_file *file)
{
	return prepare_vham(xl_retain_resource(file));
}

std::string XlPreparedResources::prepare_vham(std::vector<unsigned char> bytes)
{
	if (state->scoped_textures) throw std::runtime_error("VHAM must be prepared before scoped textures");
	if (state->installed) throw std::runtime_error("Cannot prepare VHAM after resource publication");
	if (state->pog) throw std::runtime_error("VHAM must be prepared before POG admission");
	auto extra = std::make_unique<XlPreparedHam>(XlPreparedHam::extra(std::move(bytes)));
	const auto &target = extra->tables();
	auto staged = std::make_unique<State>(state->definitions);
	staged->changes = state->changes;
	auto &definitions = staged->definitions;
	auto &changes = staged->changes;
	// Native VHAM replaces suffixes at fixed stock ordinals, after mission HXM
	auto replace = [](auto &values, const auto *source, int first, int total, auto &changed) {
		if (int(values.size()) < first) throw std::runtime_error("Incoming HAM lacks the native VHAM base tables");
		values.resize(total);
		changed.erase(changed.lower_bound(total), changed.end());
		for (int id = first; id < total; ++id) {
			values[id] = source[id];
			changed.insert(id);
		}
	};
	replace(definitions.weapons, target.Weapon_info, N_D2_WEAPON_TYPES, *target.N_weapon_types, changes.weapons);
	replace(definitions.robots, target.Robot_info, N_D2_ROBOT_TYPES, *target.N_robot_types, changes.robots);
	replace(definitions.joints, target.Robot_joints, N_D2_ROBOT_JOINTS, *target.N_robot_joints, changes.joints);
	replace(definitions.models, target.Polygon_models, N_D2_POLYGON_MODELS, *target.N_polygon_models, changes.models);
	definitions.payloads.resize(definitions.models.size());
	definitions.dying.resize(definitions.models.size());
	definitions.dead.resize(definitions.models.size());
	definitions.base_radii.resize(definitions.models.size());
	definitions.custom_radii.resize(definitions.models.size());
	for (int id = N_D2_POLYGON_MODELS; id < *target.N_polygon_models; ++id) {
		auto &model = definitions.models[id];
		auto &payload = definitions.payloads[id];
		payload.assign(model.model_data, model.model_data + model.model_data_size);
		model.model_data = payload.data();
		definitions.dying[id] = target.Dying_modelnums[id];
		definitions.dead[id] = target.Dead_modelnums[id];
		definitions.base_radii[id] = model.rad;
		definitions.custom_radii[id] = 0;
	}
	for (int id = N_D2_OBJBITMAPS; id < N_D2_OBJBITMAPS + extra->extra_bitmap_count(); ++id) {
		definitions.bitmaps[id] = target.ObjBitmaps[id];
		changes.bitmaps.insert(id);
	}
	for (int id = N_D2_OBJBITMAPPTRS; id < N_D2_OBJBITMAPPTRS + extra->extra_pointer_count(); ++id) {
		definitions.pointers[id] = target.ObjBitmapPtrs[id];
		changes.pointers.insert(id);
	}
	staged->bind_graph();
	staged->prepare_native_models();
	auto hash = extra->source_hash();
	state->definitions = std::move(staged->definitions);
	state->changes = std::move(staged->changes);
	state->native_models = std::move(staged->native_models);
	state->incoming_extra = std::move(extra);
	state->bind_graph();
	state->has_hxm = true;
	return hash;
}

void XlPreparedResources::check_selected_definitions()
{
	if (!mission_base) throw std::runtime_error("clean mission definitions are unavailable");
	const auto counts_match = [](const MissionDefinitions &definitions) {
		return definitions.robots.size() == std::size_t(N_robot_types) && definitions.joints.size() == std::size_t(N_robot_joints) && definitions.models.size() == std::size_t(N_polygon_models);
	};
	if (!counts_match(*mission_base) && !(prepared_resources && prepared_resources->state->installed && counts_match(prepared_resources->state->definitions)))
		throw std::runtime_error("definition registry changed outside the owned mission resources");
}

XlPreparedResources::XlPreparedResources(const char *level_filename, const xl_compat::Inventory *level, int ordinal)
{
	check_selected_definitions();
	state = std::make_unique<State>(*mission_base);
	state->mission_hxm_robots = mission_hxm_robot_replacements;
#ifdef __ANDROID__
	const auto level_started = android_profile_monotonic_us();
	const char *phase = "level";
	try {
#endif
		prepare_level_resources(level_filename, level, ordinal, nullptr, nullptr);
#ifdef __ANDROID__
		const auto scoped_started = android_profile_monotonic_us();
		phase = "scoped";
#endif
		if (level && xl_resource_texture_scope_enabled() && *mission_resource_archive()) {
			xl_compat::TargetSources target(startup_origin);
			prepare_scoped_textures(*level, target.ordinal(level_filename, ordinal), target);
		}
#ifdef __ANDROID__
		debug_log_force(DLOG_PROFILING, "XL resource phases: level=%s ordinal=%d level_us=%lld scoped_us=%lld", level_filename, ordinal,
		                scoped_started - level_started, android_profile_monotonic_us() - scoped_started);
	} catch (const std::exception &error) {
		debug_log_force(DLOG_PROFILING, "XL resource phase rejected: level=%s ordinal=%d phase=%s elapsed_us=%lld reason=%s", level_filename,
		                ordinal, phase, android_profile_monotonic_us() - level_started, error.what());
		throw;
	}
#endif
}

void XlPreparedResources::prepare_level_resources(const char *level_filename, const xl_compat::Inventory *level, int ordinal, mission_preparation *mission, xl_compat::TargetSources *target)
{
#ifdef __ANDROID__
	auto phase_started = android_profile_monotonic_us();
#endif
	if (target) ordinal = target->ordinal(level_filename, ordinal);
	if (level) prepare_banks(level->palette);
#ifdef __ANDROID__
	const auto banks_us = android_profile_take_elapsed_us(&phase_started);
#endif
	if (!ordinal) {
		for (int candidate = Last_secret_level; candidate <= Last_level; ++candidate) {
			if (!candidate) continue;
			const char *name = candidate < 0 ? Secret_level_names[-candidate - 1] : Level_names[candidate - 1];
			if (d_stricmp(level_filename, name)) continue;
			if (ordinal) throw std::runtime_error("XL resources require an explicit incoming level number for a repeated level filename");
			ordinal = candidate;
		}
	}
	if (level) state->messages = xl_compat::prepare_messages(level_filename, *level, target);
	if (level) state->audio = xl_compat::prepare_named_audio(level_filename, *level, ordinal, state->banks.get(), target);
#ifdef __ANDROID__
	const auto audio_us = android_profile_take_elapsed_us(&phase_started);
#endif
	if (level) {
		state->particle_image = xl_compat::prepare_particle_image(*level, 3, target);
		state->smoke_image = xl_compat::prepare_particle_image(*level, 0, target);
		state->bubble_image = xl_compat::prepare_particle_image(*level, 2, target);
		// Partial bubble atlases still require the qualified multi-texture path
		if (state->bubble_image && !state->smoke_image)
			throw std::runtime_error("XL bubble rendering requires its smoke support image when the bubble image is present");
		state->rain_image = xl_compat::prepare_particle_image(*level, 5, target);
		state->snow_image = xl_compat::prepare_particle_image(*level, 6, target);
		state->lightning_image = xl_compat::prepare_lightning_image(*level, target);
		state->powerup_glare_image = xl_compat::prepare_powerup_glare_image(target);
		state->time_equipment_required = xl_runtime::time_equipment_resources_required(*level);
		if (state->time_equipment_required)
			for (unsigned i = 0; i < 2; ++i) state->time_equipment_images[i] = xl_compat::prepare_time_equipment_image(i, target);
	}
#ifdef __ANDROID__
	const auto effects_us = android_profile_take_elapsed_us(&phase_started);
#endif
	std::string base = level_filename;
	const auto dot = base.find_last_of('.');
	if (dot != std::string::npos) base.resize(dot);
	if (target || PHYSFSX_exists((base + ".lgt").c_str(), 1) || PHYSFSX_exists((base + ".clr").c_str(), 1)) {
		if (target ? target->archive().empty() : !*mission_resource_archive())
			throw std::runtime_error("D2 XL lighting companions require an owned mission HOG: " + base);
		state->lighting = xl_compat::load_mission_lighting_companions(level_filename, target);
		if (level && level->level_version == 7 && level->game_version == 31 && (state->lighting.brightness || state->lighting.colors)) {
			// Pinned D2 defaults precede the two independent level overrides.
			if (!state->lighting.brightness) {
				auto &table = state->lighting.brightness.emplace();
				for (const auto &entry : xl_compat::texture_brightness) table[entry.texture] = entry.brightness;
			}
			if (std::any_of(level->triggers.begin(), level->triggers.end(), [](const xl_compat::Trigger &trigger) {
				    return trigger.type == TT_LIGHT_OFF || trigger.type == TT_LIGHT_ON;
			    }))
				throw std::runtime_error("Classic mine lighting requires native wall light trigger integration: " + std::string(level_filename));
			if (!state->lighting.colors) {
				const auto defaults = classic_default_texture_colors();
				state->lighting.colors = defaults.colors;
				state->lighting.sources.emplace(defaults.source, defaults.hash);
			}
			state->classic_lighting = true;
		} else if (level && xl_compat::legacy_level10_layout(*level)) {
			// The early mine does not replace its level or startup CLR table.
			if (!state->lighting.colors && startup_colors) {
				state->lighting.colors = startup_colors->colors;
				state->lighting.sources.emplace(startup_colors->source, startup_colors->hash);
			}
		} else if (state->lighting.colors) {
			// These layouts read and validate the companion before replacing all 910 colors from geometry
			const bool embedded = level && (xl_compat::supported_xl_layout(*level) && level->level_version >= 17);
			if (!embedded || level->texture_colors.size() != xl_compat::companion_texture_count)
				throw std::runtime_error("D2 XL CLR companion overrides are not supported: " + std::string(level_filename));
		}
		if (level && level->level_version <= 8 && state->lighting.brightness && !state->classic_lighting)
			throw std::runtime_error("Classic mine LGT brightness requires native lighting integration: " + std::string(level_filename));
	}
	const auto hxm_name = base + ".HXM";
	const auto prepare_level_hxm = [&](PHYSFS_file *file) {
		if (!bm_validate_hxm_for_tables(file, state->graph.robot_count, state->graph.joint_count, state->graph.model_count, 1))
			throw std::runtime_error("HXM definitions are malformed or require unsupported normalization: " + hxm_name);
		try {
			validate_hxm_dependencies(file, state->definitions, state->graph, state->changes, false, false, true);
			state->has_hxm = true;
			state->prepare_native_models();
		} catch (const std::exception &error) {
			throw std::runtime_error("HXM dependencies: " + hxm_name + ": " + error.what());
		}
	};
	if (target) {
		if (const auto bytes = target->archive_bytes(hxm_name, 64 * 1024 * 1024)) xl_read_retained_resource(*bytes, prepare_level_hxm);
	} else if (auto file = companion(hxm_name)) prepare_level_hxm(file.get());
#ifdef __ANDROID__
	const auto definitions_us = android_profile_take_elapsed_us(&phase_started);
#endif
	state->prepare_models(ordinal, mission);
#ifdef __ANDROID__
	const auto models_us = android_profile_take_elapsed_us(&phase_started);
#endif
	if (state->classic_lighting)
		state->owned_models.sources.insert(state->lighting.sources.begin(), state->lighting.sources.end());
	if (level && std::any_of(level->objects.begin(), level->objects.end(), [](const xl_compat::Object &object) { return object.type == 16; })) {
		if (!target) prepare_camera_model();
		else {
			auto camera = target->archive_bytes("cambot.hxm", 64 * 1024 * 1024);
			if (!camera) camera = target->directory_bytes("cambot.hxm", 64 * 1024 * 1024);
			if (!camera) camera = target->directory_bytes("cambot.hxm", 64 * 1024 * 1024, true);
			if (!camera) {
				for (const char *path : { "data/d2x-xl.hog", "d2x-xl.hog" }) {
					auto archive = target->directory_bytes(path, 64 * 1024 * 1024);
					if (!archive) archive = target->directory_bytes(path, 64 * 1024 * 1024, true);
					if (!archive && !std::strcmp(path, "d2x-xl.hog")) archive = metadata_addon_bytes(path);
					if (!archive) continue;
					camera = xl_find_archive_resource(*archive, ".hog", "cambot.hxm", 64 * 1024 * 1024);
					if (!camera) throw std::runtime_error("Incoming camera addon lacks cambot.hxm");
					break;
				}
			}
			if (!camera) throw std::runtime_error("Missing incoming target or startup camera addon");
			xl_read_retained_resource(*camera, [&](PHYSFS_file *file) { prepare_camera_model(file); });
		}
	}
	const auto pog_name = base + ".POG";
	const auto prepare_level_pog = [&](PHYSFS_file *file) {
		try {
			prepare_pog(file, level);
		} catch (const std::exception &error) {
			throw std::runtime_error(pog_name + ": " + error.what());
		}
	};
	if (target) {
		if (const auto bytes = target->archive_bytes(pog_name, 64 * 1024 * 1024)) xl_read_retained_resource(*bytes, prepare_level_pog);
	} else if (auto file = companion(pog_name)) prepare_level_pog(file.get());
	state->audio_install = std::make_unique<xl_compat::PreparedAudioInstall>(state->audio);
#ifdef __ANDROID__
	if (level)
		debug_log_force(DLOG_PROFILING, "XL level resource detail: ordinal=%d banks_us=%lld audio_us=%lld effects_us=%lld definitions_us=%lld models_us=%lld finish_us=%lld",
		                ordinal, banks_us, audio_us, effects_us, definitions_us, models_us, android_profile_take_elapsed_us(&phase_started));
#endif
}

void XlPreparedResources::prepare_pog(PHYSFS_file *file, const xl_compat::Inventory *level)
{
	if (state->scoped_textures) throw std::runtime_error("POG must be prepared before scoped textures");
	if (state->installed) throw std::runtime_error("Cannot prepare POG after resource publication");
	if (state->mission_definitions && !state->banks) throw std::runtime_error("Incoming POG requires prepared target banks");
	char error[256]{};
	const int bitmap_count = state->banks ? state->banks->bitmap_count() : Num_bitmap_files;
	std::unique_ptr<xl_pog_resources, decltype(&xl_pog_free)> prepared(xl_pog_prepare(file, bitmap_count, error, sizeof(error)), xl_pog_free);
	if (!prepared) throw std::runtime_error(std::string("POG: ") + error);
	auto dependencies = state->graph;
	if (level && xl_compat::supported_xl_layout(*level))
		for (const auto &wall : level->walls) dependencies.wall(wall.type, wall.clip);
	auto doors = xl_pog_bind_animation(*prepared, dependencies, bitmap_count);
	std::unique_ptr<xl_compat::ScopedTexturePlayback> wall_playback;
	if (!doors.empty()) {
		validate_blastable_strips(*level, doors);
		wall_playback = std::make_unique<xl_compat::ScopedTexturePlayback>();
		wall_playback->doors = std::move(doors);
	}
	for (int i = 0; i < xl_pog_count(prepared.get()); ++i) {
		const auto *entry = xl_pog_entry(prepared.get(), i);
		if (!entry->rgba) continue;
		bool cockpit = false;
		for (const auto &bitmap : state->definitions.cockpits) cockpit = cockpit || bitmap.index == entry->index;
		for (int gauge = 0; gauge < MAX_GAUGE_BMS; ++gauge)
			cockpit = cockpit || state->definitions.gauges[gauge].index == entry->index || state->definitions.gauges_hires[gauge].index == entry->index;
		if (cockpit) throw std::runtime_error(std::string("POG: RGBA bitmap ") + std::to_string(entry->index) +
			                                  " replaces a cockpit/HUD image; true-color cockpit layout is not implemented");
		if (const char *reason = ogl_xl_rgba_prepare(int(entry->width), int(entry->frame_height)))
			throw std::runtime_error(std::string("POG: ") + reason);
	}
	if (!xl_pog_prepare_storage(prepared.get())) throw std::runtime_error("Cannot prepare native POG pixel storage");
	state->pog = std::move(prepared);
	state->wall_playback = std::move(wall_playback);
}

void XlPreparedResources::prepare_camera_model(PHYSFS_file *file)
{
	if (state->scoped_textures) throw std::runtime_error("Camera definitions must be prepared before scoped textures");
	xl_camera_validate_weapon_definitions(state->graph.weapon_data, state->graph.weapon_count);
	if (state->camera_model >= 0) return;
	if (state->pog) throw std::runtime_error("Camera definitions must be prepared before POG admission");
	if (state->installed) throw std::runtime_error("Camera resources must be prepared before installation");
	std::unique_ptr<CameraAddonFile> addon;
	if (!file) {
		addon = std::make_unique<CameraAddonFile>();
		file = addon->file.get();
	}
	if (!bm_validate_hxm_for_tables(file, state->graph.robot_count, state->graph.joint_count, state->graph.model_count, 0))
		throw std::runtime_error("Camera addon HXM is malformed or uses unqualified serialized indices");
	// Prepare transactionally; a rejected addon leaves this owner's prior definitions intact
	auto staged = std::make_unique<State>(state->definitions);
	staged->graph = state->graph;
	const auto ids = validate_hxm_dependencies(file, staged->definitions, staged->graph, staged->changes, true);
	// Validate the camera append independently of earlier level model replacements
	// Those robots are checked by the level walk with their authored activation mode
	staged->changes.robots.insert(state->changes.robots.begin(), state->changes.robots.end());
	staged->changes.joints.insert(state->changes.joints.begin(), state->changes.joints.end());
	staged->changes.models.insert(state->changes.models.begin(), state->changes.models.end());
	staged->changes.bitmaps.insert(state->changes.bitmaps.begin(), state->changes.bitmaps.end());
	staged->changes.pointers.insert(state->changes.pointers.begin(), state->changes.pointers.end());
	staged->prepare_native_models();
	state->definitions = std::move(staged->definitions);
	state->changes = std::move(staged->changes);
	state->graph = std::move(staged->graph);
	// Inline definition arrays move by value; bind views to the surviving owner
	state->definitions.bind_dependencies(state->graph);
	state->native_models = std::move(staged->native_models);
	state->camera_robot = ids.camera_robot;
	state->camera_model = ids.camera_model;
	state->has_hxm = true;
}

int XlPreparedResources::camera_robot_id() const
{
	return state->camera_robot;
}
int XlPreparedResources::camera_model_id() const
{
	return state->camera_model;
}

void XlPreparedResources::begin_hitbox_frame()
{
	if (state->hitbox_frame == INT32_MAX) {
		state->hitboxes.clear();
		state->hitbox_frame = 1;
	} else ++state->hitbox_frame;
}
int XlPreparedResources::camera_hitbox_query(const object &camera, const object &moving, const vms_vector &start, const vms_vector &end, vms_vector &hit, vms_vector &normal)
{
	if (installed_resources != this) throw std::runtime_error("Camera query resource owner is no longer installed");
	return camera_hitbox_query(camera, moving, start, end, state->hitbox_frame, hit, normal);
}
extern "C" void xl_hitbox_begin_frame(void)
{
	if (installed_resources) installed_resources->begin_hitbox_frame();
}
extern "C" int xl_camera_hitbox_query(const object *camera, const object *moving, const vms_vector *start, const vms_vector *end, vms_vector *hit, vms_vector *normal)
{
	try {
		if (!xl_level_extensions_active() || !installed_resources || !camera || !moving || !start || !end || !hit || !normal)
			throw std::runtime_error("Camera query has no active native resource context");
		return installed_resources->camera_hitbox_query(*camera, *moving, *start, *end, *hit, *normal);
	} catch (const std::exception &error) {
		Error("Cannot query XL camera geometry: %s", error.what());
	}
	return 0;
}
void XlPreparedResources::validate_camera_query(const object &camera, const object &moving) const
{
	if (!state->installed || camera.type != 16 || camera.control_type != 18 || camera.movement_type != MT_NONE ||
	    camera.id != state->camera_robot || camera.render_type != RT_POLYOBJ || camera.rtype.pobj_info.model_num != state->camera_model ||
	    (camera.ctype.ai_info.behavior != 128 && camera.ctype.ai_info.behavior != 129 && camera.ctype.ai_info.behavior != 135))
		throw std::runtime_error("Camera query exceeds installed camera profile");
	if (moving.type != OBJ_PLAYER && moving.type != OBJ_WEAPON && moving.type != OBJ_ROBOT && moving.type != OBJ_FIREBALL) throw std::runtime_error("Camera query actor is not qualified");
}
int XlPreparedResources::camera_query(const object &camera, const object &moving, const vms_vector &start, const vms_vector &end, int radius, vms_vector &hit, vms_vector &normal)
{
	if (installed_resources != this) throw std::runtime_error("Camera query resource owner is no longer installed");
	validate_camera_query(camera, moving);
	if (Game_mode & GM_MULTI) throw std::runtime_error("Camera query requires the single-player source profile");
	// Default player profile nHitboxes=2 makes source UseHitbox false for every actor
	// The camera RegisterHit returns unchanged for OBJ_CAMBOT, without hit-state writes
	const auto point = [](const vms_vector &v) { return xl_compat::FixedLightPoint{ v.x, v.y, v.z }; };
	xl_compat::FixedLightPoint intersection{};
	const int size = radius < 0 ? 0 : camera.size;
	const auto result = xl_compat::model_sphere_query(intersection, point(start), point(end), point(camera.pos), xl_compat::hitbox_fixed(double(size) + radius));
	if (result < 0) return 0;
	hit = { intersection[0], intersection[1], intersection[2] };
	normal = {};
	return result;
}
extern "C" int xl_camera_query(const object *camera, const object *moving, const vms_vector *start, const vms_vector *end, int radius, vms_vector *hit, vms_vector *normal)
{
	try {
		if (!xl_level_extensions_active() || !installed_resources || !camera || !moving || !start || !end || !hit || !normal)
			throw std::runtime_error("Camera query has no active native resource context");
		return installed_resources->camera_query(*camera, *moving, *start, *end, radius, *hit, *normal);
	} catch (const std::exception &error) {
		Error("Cannot query XL camera geometry: %s", error.what());
	}
	return 0;
}
int XlPreparedResources::camera_hitbox_query(const object &camera, const object &moving, const vms_vector &start, const vms_vector &end, int frame, vms_vector &hit, vms_vector &normal)
{
	validate_camera_query(camera, moving);
	if (moving.type != OBJ_PLAYER && moving.type != OBJ_WEAPON) throw std::runtime_error("Forced camera hitbox profile requires a player or weapon");
	if (moving.type == OBJ_WEAPON && (moving.id == PROXIMITY_ID || moving.id == SUPERPROX_ID || moving.id == PMINE_ID || moving.id == ROBOT_SUPERPROX_ID)) throw std::runtime_error("Camera mine query requires source sphere routing");
	const auto point = [](const vms_vector &v) { return xl_compat::FixedLightPoint{ v.x, v.y, v.z }; };
	const auto matrix = [&](const vms_matrix &m) { return std::array<xl_compat::FixedLightPoint, 3>{ point(m.rvec), point(m.uvec), point(m.fvec) }; };
	const auto radius = [&](const object &actor) {
		const int model = actor.rtype.pobj_info.model_num;
		if (actor.render_type != RT_POLYOBJ || model < 0) return actor.size;
		if (std::size_t(model) >= state->definitions.models.size()) throw std::runtime_error("Camera query model is missing");
		return model_collision_radius(model);
	};
	const auto p0 = point(start), p1 = point(end), position = point(camera.pos);
	const bool polygon = moving.render_type == RT_POLYOBJ && moving.rtype.pobj_info.model_num >= 0 &&
	                     !(moving.type == OBJ_WEAPON && (moving.id == GAUSS_ID || moving.id == VULCAN_ID));
	xl_compat::FixedLightPoint intersection{}, surface_normal{};
	int16_t model = -1;
	const xl_compat::HitboxQueryActor target{ &model_hitboxes(state->camera_model), matrix(camera.orient), position, camera.size, radius(camera), model_sphere(state->camera_model).center };
	const xl_compat::HitboxQueryActor actor{ polygon ? &model_hitboxes(moving.rtype.pobj_info.model_num) : nullptr, matrix(moving.orient), point(moving.pos), moving.size, radius(moving), polygon ? model_sphere(moving.rtype.pobj_info.model_num).center : xl_compat::FixedLightPoint{} };
	const auto result = xl_compat::hitbox_object_query(intersection, surface_normal, model, target, actor, frame, 1, p0, p1);
	if (result) {
		hit = { intersection[0], intersection[1], intersection[2] };
		normal = { surface_normal[0], surface_normal[1], surface_normal[2] };
	}
	return result;
}

xl_compat::ModelHitboxTransform &XlPreparedResources::model_hitboxes(int model)
{
	if (!state->installed || model < 0 || std::size_t(model) >= state->definitions.models.size())
		throw std::runtime_error("Hitbox model is not installed in this level");
	state->hitboxes.resize(state->definitions.models.size());
	auto &cached = state->hitboxes[model];
	if (!cached) {
		const auto &header = state->definitions.models[model];
		const auto &bytes = state->definitions.payloads[model];
		if (bytes.empty() || bytes.size() != std::size_t(header.model_data_size))
			throw std::runtime_error("Hitbox model payload is missing or truncated");
		cached = std::make_unique<State::CollisionModel>(xl_compat::ModelRenderGeometry(bytes.data(), bytes.size()));
	}
	return cached->transform;
}
const xl_compat::RenderModelSphere &XlPreparedResources::model_sphere(int model)
{
	model_hitboxes(model);
	return state->hitboxes[model]->sphere;
}
int XlPreparedResources::model_collision_radius(int model)
{
	const auto &sphere = model_sphere(model);
	const int base = state->definitions.base_radii.at(model);
	return base ? base : sphere.radius;
}

xl_compat::AfterburnerModel XlPreparedResources::afterburner_model(int model, bool player)
{
	if (!state->installed) throw std::runtime_error("Afterburner models require installed level resources");
	const auto found = state->owned_models.models.find(model);
	const auto owned = found == state->owned_models.models.end() ? nullptr : found->second;
	// Source high-resolution non-ASE ships use size offsets without reading a hitbox
	if (player && (!owned || !owned->ase)) return {};
	if (owned) {
		if (owned->mesh.hitboxes.empty()) throw std::runtime_error("Owned afterburner model has no retained body bounds");
		const auto &body = owned->mesh.hitboxes.front();
		return { owned->ase, body.low[2], body.high[2] };
	}
	model_hitboxes(model);
	const auto &body = state->hitboxes[model]->bounds.front();
	return { false, body.low[2], body.high[2] };
}
xl_compat::AfterburnerModel xl_prepared_afterburner_model(int model, bool player)
{
	if (!prepared_resources) throw std::runtime_error("Afterburner model resources are unavailable");
	return prepared_resources->afterburner_model(model, player);
}

void XlPreparedResources::initialize_camera_objects()
{
	if (state->camera_model < 0) return;
	if (!state->installed) throw std::runtime_error("Camera objects require installed addon definitions");
	static_assert(IMMORTAL_TIME == 0x3fffffff && MT_NONE == 0 && AIM_STILL == 0, "Camera source constants differ from native runtime");
	// Validate every old model before changing any object
	for (int i = 0; i <= Highest_object_index; ++i) {
		const auto &object = Objects[i];
		if (object.type == 16 && object.render_type == RT_POLYOBJ &&
		    (object.rtype.pobj_info.model_num < 0 || object.rtype.pobj_info.model_num >= N_polygon_models))
			throw std::runtime_error("Camera object references an unavailable pre-initialization model");
	}
	for (int i = 0; i <= Highest_object_index; ++i) {
		auto &object = Objects[i];
		if (object.type != 16) continue; // OBJ_CAMBOT, distinct from transient OBJ_CAMERA 6
		const int radius = object.render_type == RT_POLYOBJ ? Polygon_models[object.rtype.pobj_info.model_num].rad : object.size;
		xl_compat::CameraObjectState normalized{ object.id, object.control_type, object.movement_type, object.rtype.pobj_info.model_num, Ai_local_info[i].mode, object.size, object.lifeleft };
		xl_compat::initialize_camera_object(normalized, state->camera_robot, state->camera_model, radius);
		object.id = normalized.id;
		object.control_type = normalized.control;
		object.movement_type = normalized.movement;
		object.size = normalized.size;
		object.lifeleft = normalized.life;
		object.rtype.pobj_info.model_num = normalized.model;
		Ai_local_info[i].mode = normalized.ai_mode;
	}
}

void XlPreparedResources::install_pog()
{
	if (!xl_pog_install_prepared(state->pog.get())) throw std::runtime_error("Prepared POG storage or animation tables are unavailable");
}

extern "C" void xl_initialize_camera_objects(void)
{
	if (!prepared_resources) return;
	try {
		prepared_resources->initialize_camera_objects();
	} catch (const std::exception &error) {
		Error("Cannot initialize prepared XL cameras: %s", error.what());
	}
}

void XlPreparedResources::install_messages()
{
	if (!state->audio_install) throw std::runtime_error("Level audio publication has not been prepared");
	state->audio_install->validate();
	xl_compat::install_messages(state->messages);
	state->audio_install->install();
}

const xl_compat::ParticleImageResource *XlPreparedResources::particle_image(int subtype) const
{
	return subtype == 3 ? state->particle_image.get() : subtype == 2 ? state->bubble_image.get()
	                                                : subtype == 0   ? state->smoke_image.get()
	                                                : subtype == 5   ? state->rain_image.get()
	                                                : subtype == 6   ? state->snow_image.get()
	                                                                 : nullptr;
}

const xl_compat::ParticleImageResource *xl_prepared_particle_image(int subtype)
{
	return prepared_resources ? prepared_resources->particle_image(subtype) : nullptr;
}

xl_compat::ParticleImages XlPreparedResources::particle_images() const
{
	return { state->smoke_image, state->smoke_image, state->bubble_image, state->particle_image, state->smoke_image, state->rain_image, state->snow_image };
}

xl_compat::ParticleImages xl_prepared_particle_images()
{
	return prepared_resources ? prepared_resources->particle_images() : xl_compat::ParticleImages{};
}

const xl_compat::ParticleImageResource *XlPreparedResources::lightning_image() const
{
	return state->lightning_image.get();
}

const xl_compat::ParticleImageResource *xl_prepared_lightning_image()
{
	return prepared_resources ? prepared_resources->lightning_image() : nullptr;
}

const xl_compat::ParticleImageResource *XlPreparedResources::powerup_glare_image() const
{
	return state->powerup_glare_image.get();
}

const xl_compat::ParticleImageResource *xl_prepared_powerup_glare_image()
{
	return prepared_resources ? prepared_resources->powerup_glare_image() : nullptr;
}
const xl_compat::AnimatedImageResource *XlPreparedResources::time_equipment_image(unsigned index) const
{
	return state->time_equipment_images.at(index).get();
}
const xl_compat::AnimatedImageResource *xl_prepared_time_equipment_image(unsigned index)
{
	return prepared_resources ? prepared_resources->time_equipment_image(index) : nullptr;
}

bool XlPreparedResources::time_equipment_required() const
{
	return state->time_equipment_required;
}

bool xl_prepared_time_equipment_required()
{
	return prepared_resources && prepared_resources->time_equipment_required();
}

bool XlPreparedResources::texture_brightness(int texture, int &brightness) const
{
	if (!state->lighting.brightness || texture < 0 || std::size_t(texture) >= state->lighting.brightness->size()) return false;
	brightness = (*state->lighting.brightness)[texture];
	return true;
}

bool XlPreparedResources::companion_texture_rgb(int texture, float rgb[3]) const
{
	const auto &colors = state->lighting.colors;
	if (!colors || texture < 0 || std::size_t(texture) >= colors->size()) return false;
	for (unsigned channel = 0; channel < 3; ++channel)
		rgb[channel] = float((*colors)[texture].channels[channel]) / float(0x7fffffff);
	return true;
}

bool xl_prepared_companion_texture_rgb(int texture, float rgb[3])
{
	return prepared_resources && prepared_resources->companion_texture_rgb(texture, rgb);
}

const xl_compat::MissionLightingCompanions *XlPreparedResources::classic_lighting() const
{
	return state->classic_lighting ? &state->lighting : nullptr;
}

const xl_compat::MissionLightingCompanions *xl_prepared_classic_lighting()
{
	return prepared_resources ? prepared_resources->classic_lighting() : nullptr;
}

extern "C" int xl_prepared_texture_brightness(int texture, int *brightness)
{
	return brightness && prepared_resources && prepared_resources->texture_brightness(texture, *brightness);
}

bool XlPreparedResources::pog_receipt(int bitmap, unsigned *bytes, unsigned *fnv1a) const
{
	return xl_pog_bitmap_receipt(state->pog.get(), bitmap, bytes, fnv1a) != 0;
}

extern "C" int xl_prepared_pog_receipt(int bitmap, unsigned *bytes, unsigned *fnv1a)
{
	return prepared_resources && prepared_resources->pog_receipt(bitmap, bytes, fnv1a);
}

void XlPreparedResources::install_hxm()
{
	if (state->mission_definitions && state->installed)
		throw std::runtime_error("Incoming definitions have already been published");
	std::unique_ptr<State::Publication> selected_publication;
	auto *publication = &state->publication;
	if (state->mission_definitions) {
		// All incoming model buffers and registry nodes were allocated during preparation
		for (const int id : state->changes.models)
			if (!state->native_models[id] || !state->native_models[id]->model.model_data)
				throw std::runtime_error("Incoming model publication storage is unavailable");
	} else {
		selected_publication = std::make_unique<State::Publication>(State::Publication{ state->owned_models, state->definition_sources, state->generated_models });
		publication = selected_publication.get();
		// Selected-mission reloads may have freed the previously transferred buffers
		for (const int id : state->changes.models)
			if (!state->native_models[id]->model.model_data) {
				state->prepare_native_models();
				break;
			}
	}
	if (state->incoming_ham) {
		state->incoming_ham->install();
		std::memcpy(Pof_names, state->definitions.model_names, sizeof(Pof_names));
		state->incoming_ham.reset();
	}
	if (state->complete_mission) {
		mission_definition_sources.swap(publication->definition_sources);
		mission_hxm_robot_replacements = state->mission_hxm_robots;
		mission_generated_models.swap(publication->generated_models);
	}
	if (!state->has_hxm) {
		xl_oof_renderer_clear();
		mission_oof_models.swap(publication->owned_models.models);
		mission_mod_sources.swap(publication->owned_models.sources);
		state->installed = true;
		installed_resources = this;
		return;
	}
	state->hitboxes.clear();
	auto &definitions = state->definitions;
	if (state->incoming_extra) {
		bm_free_extra_objbitmaps();
		for (int id = int(definitions.models.size()); id < N_polygon_models; ++id) {
			free_model(&Polygon_models[id]);
			Polygon_models[id].model_data = nullptr;
		}
	}
	for (const int id : state->changes.weapons) Weapon_info[id] = definitions.weapons[id];
	if (state->incoming_extra) N_weapon_types = int(definitions.weapons.size());
	for (const int id : state->changes.robots) Robot_info[id] = definitions.robots[id];
	for (const int id : state->changes.joints) Robot_joints[id] = definitions.joints[id];
	for (const int id : state->changes.bitmaps) ObjBitmaps[id] = definitions.bitmaps[id];
	for (const int id : state->changes.pointers) ObjBitmapPtrs[id] = definitions.pointers[id];
	for (const int id : state->changes.models) {
		if (Polygon_models[id].model_data) free_model(&Polygon_models[id]);
		Polygon_models[id] = state->native_models[id]->model;
		Dying_modelnums[id] = definitions.dying[id];
		Dead_modelnums[id] = definitions.dead[id];
		state->native_models[id]->model.model_data = nullptr;
	}
	N_robot_types = int(definitions.robots.size());
	N_robot_joints = int(definitions.joints.size());
	N_polygon_models = int(definitions.models.size());
	if (!state->mission_definitions) Robot_replacements_loaded = 1;
	xl_oof_renderer_clear();
	mission_oof_models.swap(publication->owned_models.models);
	mission_mod_sources.swap(publication->owned_models.sources);
	state->installed = true;
	state->hitbox_frame = 1;
	installed_resources = this;
}

int XlPreparedResources::custom_model_radius(int model, int fallback) const
{
	if (!state->installed || model < 0 || std::size_t(model) >= state->definitions.custom_radii.size()) return fallback;
	const auto radius = state->definitions.custom_radii[model];
	return radius ? radius : fallback;
}

extern "C" int xl_custom_model_radius(int model, int fallback)
{
	if (!xl_level_extensions_active() || !prepared_resources) return fallback;
	return prepared_resources->custom_model_radius(model, fallback);
}

void xl_set_prepared_resources(const char *level_filename, std::unique_ptr<XlPreparedResources> resources)
{
	// Register after the native memory tracker, so retained native allocations
	// retire before its exit sweep and before static C++ owner destruction
	static const bool cleanup_registered = [] {
		if (std::atexit(xl_discard_prepared_resources) != 0)
			throw std::runtime_error("Cannot register prepared resource shutdown");
		return true;
	}();
	(void) cleanup_registered;
	if (!resources || !level_filename) throw std::runtime_error("Prepared level publication requires an owner and name");
	std::string level(level_filename);
	resources->install_messages();
	prepared_level.swap(level);
	prepared_resources = std::move(resources);
}

extern "C" void xl_discard_prepared_resources(void)
{
	prepared_resources.reset();
	prepared_level.clear();
}

extern "C" int xl_install_prepared_hxm(const char *level_filename)
{
	if (!prepared_resources || d_stricmp(prepared_level.c_str(), level_filename)) return 0;
	try {
		prepared_resources->install_hxm();
	} catch (const std::exception &error) {
		Error("Cannot install prepared XL definitions: %s", error.what());
	}
	return 1;
}

extern "C" int xl_install_prepared_pog(const char *level_filename)
{
	if (!prepared_resources || d_stricmp(prepared_level.c_str(), level_filename)) return 0;
	try {
		prepared_resources->install_pog();
	} catch (const std::exception &error) {
		Error("Cannot install prepared XL textures: %s", error.what());
	}
	return 1;
}
