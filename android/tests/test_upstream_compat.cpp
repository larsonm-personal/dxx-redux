// Classic D1/D2 wire, save and trace widths must stay fixed in XL-capable builds
static constexpr int classic_object_capacity = 1000;
#include <algorithm>
#include <chrono>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <sstream>
#include <vector>
#include <zlib.h>
#ifdef _WIN32
#include <direct.h>
#else
#include <unistd.h>
#endif
#include "input_demo_object_trace.h"
#include "input_demo_ai_trace.h"
#include "input_demo_world_trace.h"
#include "input_demo_state_trace.h"
#include "input_demo_recorder.h"
#include "input_demo_debug_logging.h"
#include "input_demo_rng_trace.h"
#include "render_gameplay_view.h"
#include <nlohmann/json.hpp>
#include "flyout_metadata.hpp"
#include "mission_movie_scan.hpp"
#include <SDL.h>
#ifdef USE_SDLMIXER
#include <SDL_mixer.h>
#endif
#undef main
#ifdef HAVE_LIBPNG
#include <png.h>
#endif

extern "C" {
#include "args.h"
#include "ai.h"
#include "automap.h"
#include "bm.h"
#include "boss_health_shared.h"
#include "config.h"
#include "collide.h"
#include "display_mode.h"
#include "cntrlcen.h"
#include "console.h"
#include "console_line_shared.h"
#include "digi.h"
#include "d1_shareware_table.h"
#include "sounds.h"
#include "songs.h"
extern bim_song_info *BIMSongs;
extern int Num_bim_songs;
void songs_init(void);
#include "songlist_path.h"
#include "dxxerror.h"
#ifdef USE_SDLMIXER
#include "digi_mixer.h"
void mixdigi_convert_sound(int sample);
void digi_mixer_free_cached_sounds(void);
extern Mix_Chunk SoundChunks[];
#endif
#include "endlevel.h"
#include "endlevel_multi.h"
extern vms_vector mine_side_exit_point;
extern vms_matrix mine_exit_orient;
#include "effects.h"
#include "fuelcen.h"
#include "fireball.h"
#include "game.h"
void game_render_frame(void);
void dead_player_frame(void);
void start_player_death_sequence(object *player);
void set_camera_pos(vms_vector *camera_pos, object *objp);
extern fix Camera_to_player_dist_goal;
#include "gamefont.h"
#include "gameseg.h"
#include "fvi.h"
#include "gameseq.h"
#include "gamemine.h"
#include "gamesave.h"
#include "gauges.h"
void cockpit_decode_alpha(grs_bitmap *bm);
#include "hash.h"
#include "iff.h"
#include "laser.h"
#include "maths.h"
#include "mission.h"
#include "morph.h"
#ifdef DXX_BUILD_DESCENT_II
#include "interp.h"
#endif
#include "menu.h"
#include "hudmsg.h"
#include "multi.h"
#include "net_udp.h"
#include "net/net_udp_android.h"
void multi_compute_kill(int killer, int killed);
void multi_do_obs_message(const ubyte *message);
void net_udp_reset_connection_statuses(void);
extern ubyte last_pdata_received[MAX_PLAYERS];
extern fix64 last_pdata_received_at[MAX_PLAYERS];
void net_udp_read_object_packet(ubyte *data, int length);
void multi_do_remobj(const ubyte *data, int authenticated_sender);
int valid_size(ubyte *data, int data_len, struct _sockaddr sender_addr);
int net_udp_receive_sequence_packet(ubyte *data, UDP_sequence_packet *seq, struct _sockaddr sender_addr);
int net_udp_mdata_source_is_authorized(ubyte pnum, struct _sockaddr sender_addr, int needack);
#include "newdemo.h"
#include "newmenu.h"
#include "object.h"
#include "player_death_runtime.h"
#include "palette.h"
#include "playsave.h"
#include "physfsx.h"
#include "cadence_runtime.h"
#include "exploding_wall_runtime.h"
#include "physics.h"
#include "piggy.h"
#include "polyobj.h"
#include "powerup.h"
#include "pcx.h"
#include "pngfile.h"
#include "robot.h"
#include "rle.h"
#include "render.h"
#include "screens.h"
#include "secretarea.h"
#include "secret_area_item_names.h"
#include "state.h"
#ifdef DXX_BUILD_DESCENT_II
#include "guidebot_routing.h"
#include "object_decode_context.h"
int find_exit_segment(void);
int read_hamfile(void);
void state_object_to_object_rw(object *obj, object_rw *saved);
void state_object_rw_to_object(object_rw *saved, object *obj, int native_ai_format);
#endif
#include "input_demo_hooks.h"
#include "input_demo_hooks_shared.h"
#include "input_demo_start.h"
#include "inferno.h"
#include "key.h"
#include "kconfig.h"
#include "mouse.h"
#include "switch.h"
#include "trigger_navigation_actions.h"
#include "text.h"
#include "titles.h"
#include "textures.h"
#include "timer.h"
#include "texmerge.h"
#include "u_mem.h"
#include "wall.h"
extern hashtable AllBitmapsNames, AllDigiSndNames;
extern int Num_sound_files;
#ifdef DXX_BUILD_DESCENT_II
int do_robot_dying_frame(object *, fix64, fix, sbyte *, int, fix, fix);
#endif
void start_endlevel_flythrough(int n, object *obj, fix speed);
void gameseq_init_network_players(void);
void do_endlevel_flythrough(int n);
void draw_stars();
extern vms_matrix surface_orient;
extern vms_vector mine_ground_exit_point;
extern ubyte *height_array, *light_array;
extern int grid_w, grid_h, mine_tiles_drawn;
void apply_force_damage(object *obj, fix force, object *other);
void kill_stuck_objects(int wallnum);
void InitWeaponOrdering(void);
void CyclePrimary(void);
void CycleSecondary(void);
void ReorderPrimary(void);
void ReorderSecondary(void);
extern fix ThisLevelTime;
#include "input_demo_newdemo_shared.h"
#include "input_demo_start_shared.h"
void FireLaser(void);
int check_collision_delayfunc_exec(void);
int object_create_egg(object *obj);
int drop_powerup(int type, int id, int num, vms_vector *velocity, vms_vector *position, int segment);
void collide_robot_and_player(object *robot, object *player, vms_vector *point);
void collide_player_and_player(object *player1, object *player2, vms_vector *point);
extern point_seg Point_segs[];
extern point_seg *Point_segs_free_ptr;
extern ai_cloak_info Ai_cloak_info[];
extern int Overall_agitation;
extern int delayed_primary_autoselect_weapon_index;
extern int delayed_secondary_autoselect_weapon_index;
extern int ai_evaded;
extern int Num_awareness_events;
extern fix Boss_teleport_interval;
extern fix Boss_cloak_interval, Gate_interval;
extern fix64 Last_gate_time;
extern fix64 Boss_dying_start_time;
#ifdef DXX_BUILD_DESCENT_II
extern int Final_boss_is_dead;
#else
extern int Boss_dying_sound_playing;
#endif
extern int Num_boss_gate_segs;
extern short Boss_gate_segs[MAX_BOSS_TELEPORT_SEGS];
int find_hli_entry(void);
int gate_in_robot(int type, int segnum);
#ifdef DXX_BUILD_DESCENT_II
int create_gated_robot(int segnum, int object_id, vms_vector *pos);
#endif
void collide_robot_and_weapon(object *robot, object *weapon, vms_vector *point);
extern int Hit_type, Hit_seg;
extern fvi_info Hit_data;
extern vms_vector Hit_pos;
void do_firing_stuff(object *obj, int visibility, vms_vector *direction);
void compute_vis_and_vec(object *obj, vms_vector *pos, ai_local *local, vms_vector *direction, int *visibility, robot_info *info, int *computed);
int find_homing_object_complete(vms_vector *curpos, object *tracker, int type1, int type2);
int find_homing_object(vms_vector *curpos, object *tracker);
int track_track_goal(int goal, object *tracker, fix *dot, unsigned frame, int original);
#ifdef OGL
#include "ogl_init.h"
extern grs_bitmap nm_background;
extern grs_bitmap nm_background1;
void nm_draw_background1(char *filename);
void newmenu_free_background(void);
void ogl_smash_texture_list_internal(void);
#endif
#ifdef DXX_BUILD_DESCENT_II
#include "gamepal.h"
#include "d1_in_d2/d1_in_d2.h"
#include "d1_in_d2_save_format.h"
#include "d1_in_d2/d1_in_d2_ai.h"
#include "d1_in_d2/d1_in_d2_levels.h"
#include "d1_in_d2/d1_in_d2_semantics.h"
#include "d1_in_d2/d1_save_translate.h"
#include "input_demo_start_shared.h"
#include "d1_in_d2/d1_in_d2_assets.h"
#include "mac_d1_sound_resource.h"
#include "d1_in_d2/d1_custom.h"
#include "d1_in_d2/d1_in_d2_bitmaps.h"
#include "d1_in_d2/d1_in_d2_presentation.h"
#include "d1_in_d2/d1_in_d2_cockpit.h"
int digi_unxlat_sound(int soundno);
extern ubyte *SoundBits;
void free_bitmap_replacements(void);
void free_d1_tmap_nums(void);
extern int Robot_replacements_loaded;
extern int Gamesave_num_players;
void bm_read_extra_robots(const char *filename, int type);
void load_robot_replacements(char *level_name);
void maybe_delete_object(object *del_obj);
void verify_object(object *obj);
void blast_nearby_glass(object *obj, fix damage);
void do_physics_sim_rot(object *obj);
void set_next_fire_time(object *obj, ai_local *local, robot_info *info, int gun);
void ai_fire_laser_at_player(object *obj, vms_vector *fire_point, int gun, vms_vector *believed_player_pos);
const char *gamefont_curfontname(int gf);
void update_cockpits(void);
#else
void load_hxm(char *filename);
void load_custom_data(char *filename);
void custom_remove(void);
extern int GameBitmapOffset[];
void ai_move_relative_to_player(object *obj, ai_local *local, fix distance, vms_vector *direction, fix circle_distance, int evade_only);
void ai_fire_laser_at_player(object *obj, vms_vector *fire_point);
void ai_do_actual_firing_stuff(object *obj, ai_static *state, ai_local *local, robot_info *info,
                               vms_vector *direction, fix distance, vms_vector *gun, int visibility, int animates);
#endif
}

#pragma push_macro("PATH_MAX")
#undef PATH_MAX
#ifdef DXX_BUILD_DESCENT_II
#include "../../d2/xmodel/xcfile.h"
#else
#include "../../d1/xmodel/xcfile.h"
#endif
#pragma pop_macro("PATH_MAX")

// Legacy GL headers define integer macros for these C++ boolean keywords
// Fixture JSON must retain actual booleans
#undef true
#undef false

static void require(bool condition, const char *message)
{
	if (!condition) {
		std::fprintf(stderr, "FAIL: %s\n", message);
		std::exit(1);
	}
}

#if defined(DXX_BUILD_DESCENT_II) && !defined(DXX_MATCEN_CAPTURE_ONLY_MAIN)
static void test_sorted_submodel_morph_points()
{
	alignas(vms_vector) std::array<ubyte, 192> model = {};
	const auto word = [&](int location, ushort value) { std::memcpy(model.data() + location, &value, sizeof(value)); };
	g3_morph_point_span span = {};
	// Two sort records surround a single indexed vertex block and two independent child draws.
	word(0, 4);
	word(28, 34);
	word(30, 56);
	word(34, 6);
	word(50, 128);
	word(56, 4);
	word(84, 56);
	word(86, 34);
	word(90, 6);
	word(106, 72);
	word(112, 7);
	word(114, 2);
	word(116, 18);
	const vms_vector vertices[2] = { { F1_0, 0, 0 }, { 0, F1_0, 0 } };
	std::memcpy(model.data() + 120, vertices, sizeof(vertices));
	require(g3_get_morph_points(model.data(), model.size(), 0, 20, &span) &&
	            span.first == 18 && span.count == 2 && span.points[0].x == F1_0 && span.points[1].y == F1_0,
	        "sorted child draws leave the submodel's own indexed morph vertices intact");
	require(!g3_get_morph_points(model.data(), model.size(), 0, 19, &span), "indexed morph vertices fit the animation buffer");
	require(!g3_get_morph_points(model.data(), model.size(), 34, 20, &span), "a child draw supplies no vertices for its parent");
	word(0, 1);
	word(2, 2);
	require(g3_get_morph_points(model.data(), model.size(), 0, 2, &span) && span.first == 0 && span.count == 2,
	        "ordinary zero-based morph vertex blocks retain their indices");
}
#endif

using bytes = std::vector<unsigned char>;

static nlohmann::json boss_hit_state()
{
#ifdef DXX_BUILD_DESCENT_II
	return nlohmann::json::array({ d1_in_d2_ai_boss_hit_pending(), d1_in_d2_ai_boss_been_hit() });
#else
	return nlohmann::json::array({ Boss_hit_this_frame, Boss_been_hit });
#endif
}

static void set_int(bytes &data, size_t offset, int value)
{
	for (unsigned i = 0; i < 4; ++i)
		data[offset + i] = static_cast<unsigned char>(static_cast<unsigned>(value) >> (i * 8));
}

static void set_short(bytes &data, size_t offset, int value)
{
	data[offset] = static_cast<unsigned char>(value);
	data[offset + 1] = static_cast<unsigned char>(static_cast<unsigned>(value) >> 8);
}

static void append_int(bytes &data, int value)
{
	const size_t offset = data.size();
	data.resize(offset + 4);
	set_int(data, offset, value);
}

static void append(bytes &data, const bytes &record)
{
	data.insert(data.end(), record.begin(), record.end());
}

static bytes model_record(fix radius)
{
	// Disk polymodels have a 32-bit pointer placeholder regardless of host ABI
	bytes record(734);
	set_int(record, 0, 1);
	set_int(record, 4, 2); // a two-byte OP_EOF model
	set_int(record, 726, radius);
	return record;
}

static void write_fixture(const char *name, const bytes &data)
{
	PHYSFS_file *file = PHYSFS_openWrite(name);
	require(file != nullptr, "create fixture");
	require(PHYSFS_writeBytes(file, data.data(), data.size()) == static_cast<PHYSFS_sint64>(data.size()), "write fixture");
	require(PHYSFS_close(file) != 0, "close fixture");
}

static bytes read_fixture(const char *name)
{
	PHYSFS_file *file = PHYSFS_openRead(name);
	require(file != nullptr, "open fixture");
	const PHYSFS_sint64 length = PHYSFS_fileLength(file);
	require(length >= 0, "measure fixture");
	bytes data(static_cast<size_t>(length));
	require(PHYSFS_readBytes(file, data.data(), length) == length, "read fixture");
	require(PHYSFS_close(file) != 0, "close fixture after read");
	return data;
}

static bytes hxm_header()
{
	bytes data;
	append_int(data, 0x21584d48);
	append_int(data, 1);
	return data;
}

static bytes d1_custom_definition_fixture()
{
	bytes data = hxm_header();
	append_int(data, 1);
	append_int(data, 0);
	bytes robot(480);
	set_int(robot, 136, 7 * F1_0);
	set_int(robot, 140, F1_0 / 4);
	robot[116] = 100; // native D1 falls back to weapon zero
	robot[117] = 9;
	robot[118] = 1;
	robot[123] = robot[126] = robot[127] = 8;
	set_int(robot, 184, F1_0); // D2-only second-weapon firing wait
	robot[279] = 8;
	for (int i = 281; i < 296; ++i) robot[i] = 8;
	robot[296] = 1; // body/gun animation uses replaced joint zero
	set_int(robot, 476, 0xabcd);
	append(data, robot);
	append_int(data, 1);
	append_int(data, 0);
	append(data, { 0, 0, 100, 0, 200, 0, 44, 1 });
	append_int(data, 1);
	append_int(data, 0);
	bytes model = model_record(7 * F1_0);
	set_int(model, 8, -1); // disk pointer must never become an owned allocation
	append(data, model);
	append(data, bytes(2));
	append_int(data, 1);
	append_int(data, 2);
	append_int(data, 1);
	append_int(data, 0);
	append(data, { 1, 0 });
	return data;
}

static bytes d1_custom_dpog_fixture()
{
	bytes data;
	append_int(data, 0x474f5044);
	append_int(data, 1);
	append_int(data, 1);
	append(data, { 1, 0 });
	bytes header(18);
	std::memcpy(header.data(), "ignored", 7);
	header[9] = header[10] = 2;
	append(data, header);
	append(data, { 9, 10, 11, 12 });
	return data;
}

static bytes d1_custom_dtx_fixture()
{
	bytes data;
	append_int(data, 1);
	append_int(data, 1);
	bytes bitmap(17), sound(20);
	std::memcpy(bitmap.data(), "SOURCE", 6);
	bitmap[9] = bitmap[10] = 2;
	bitmap[12] = 7;
	std::memcpy(sound.data(), "SOUND", 5);
	set_int(sound, 8, 3);
	set_int(sound, 12, 3);
	set_int(sound, 16, 4);
	append(data, bitmap);
	append(data, sound);
	append(data, { 21, 22, 23, 24, 31, 32, 33 });
	return data;
}

static void test_seek()
{
	write_fixture("seek.dat", { 1, 2, 3, 4 });
	CFile file;
	require(file.Open("seek.dat", "", "rb", 0) != 0, "open seek fixture");
	require(file.Seek(2, SEEK_SET) == 0, "seek success returns zero at nonzero offset");
	require(file.Seek(-1, SEEK_CUR) == 0, "relative seek");
	require(file.Seek(-1, SEEK_END) == 0, "end-relative seek");
	require(file.Seek(0, -99) == -1, "invalid seek method returns error");
}

static void test_pcx_short_header()
{
	for (int size : { 0, 3, 64, 127 }) {
		write_fixture("short.pcx", bytes(size, 0));
		grs_bitmap bitmap = {};
		ubyte palette[768] = {};
		char name[] = "short.pcx";
		require(pcx_read_bitmap(name, &bitmap, BM_LINEAR, palette) == PCX_ERROR_NO_HEADER && !bitmap.bm_data,
		        "truncated PCX header returns an error without terminating or allocating pixels");
	}
}

static bytes pcx_fixture(int width, int height, int bytes_per_line, const bytes &pixels)
{
	bytes data(128);
	data[0] = 10;
	data[1] = 5;
	data[2] = 1;
	data[3] = 8;
	set_short(data, 8, width - 1);
	set_short(data, 10, height - 1);
	data[65] = 1;
	set_short(data, 66, bytes_per_line);
	append(data, pixels);
	return data;
}

#ifndef DXX_BUILD_DESCENT_II
static bytes bald_guy_fixture(const bytes &decoded)
{
	bytes encoded(decoded.size() + 1);
	const unsigned char sentinel = 200;
	for (size_t i = 0; i < decoded.size(); ++i)
		encoded[decoded.size() - i - 1] = decoded[i] ^ static_cast<unsigned char>(sentinel - 1 - i);
	encoded.back() = sentinel;
	return encoded;
}
#endif

static void test_pcx_bounds()
{
	char name[] = "bounded.pcx";
	grs_bitmap bitmap = {};

	write_fixture(name, pcx_fixture(2, 1, 4, { 1, 2, 3, 4 }));
	require(pcx_read_bitmap(name, &bitmap, BM_LINEAR, nullptr) == PCX_ERROR_NONE,
	        "PCX accepts scanline padding");
	require(bitmap.bm_w == 2 && bitmap.bm_h == 1 && bitmap.bm_data[0] == 1 && bitmap.bm_data[1] == 2,
	        "PCX copies only visible scanline bytes");
	gr_free_bitmap_data(&bitmap);

	for (const bytes &run : { bytes{ 0xc3, 7 }, bytes{ 0xc0, 7 } }) {
		bitmap = {};
		write_fixture(name, pcx_fixture(2, 1, 2, run));
		require(pcx_read_bitmap(name, &bitmap, BM_LINEAR, nullptr) == PCX_ERROR_READING && !bitmap.bm_data,
		        "PCX rejects a zero or overlong RLE run without publishing pixels");
	}

	bitmap = {};
	write_fixture(name, pcx_fixture(2, 1, 1, {}));
	require(pcx_read_bitmap(name, &bitmap, BM_LINEAR, nullptr) == PCX_ERROR_WRONG_VERSION && !bitmap.bm_data,
	        "PCX rejects encoded rows shorter than the visible width before allocation");
	bitmap = {};
	write_fixture(name, pcx_fixture(8193, 1, 8193, {}));
	require(pcx_read_bitmap(name, &bitmap, BM_LINEAR, nullptr) == PCX_ERROR_WRONG_VERSION && !bitmap.bm_data,
	        "PCX rejects dimensions above the bounded image limit before allocation");

	bytes reversed = pcx_fixture(1, 1, 1, {});
	set_short(reversed, 4, 2);
	set_short(reversed, 8, 1);
	write_fixture(name, reversed);
	require(pcx_read_bitmap(name, &bitmap, BM_LINEAR, nullptr) == PCX_ERROR_WRONG_VERSION && !bitmap.bm_data,
	        "PCX rejects reversed coordinates before allocation");

	bitmap = {};
	ubyte palette[768] = {};
	const bytes short_palette = pcx_fixture(2, 1, 2, { 1, 2, 12 });
	write_fixture(name, short_palette);
	require(pcx_read_bitmap(name, &bitmap, BM_LINEAR, palette) == PCX_ERROR_READING && !bitmap.bm_data,
	        "PCX releases its bitmap if the palette ends early");

	ubyte existing_pixel = 42;
	gr_init_bitmap(&bitmap, BM_LINEAR, 0, 0, 1, 1, 1, &existing_pixel);
	write_fixture(name, pcx_fixture(2, 1, 2, { 1, 2 }));
	require(pcx_read_bitmap(name, &bitmap, BM_LINEAR, nullptr) == PCX_ERROR_READING && existing_pixel == 42,
	        "PCX does not overrun a caller-owned bitmap");

#ifndef DXX_BUILD_DESCENT_II
	bitmap = {};
	write_fixture("btexture.xxx", bald_guy_fixture(pcx_fixture(2, 1, 2, { 7, 8 })));
	require(bald_guy_load("btexture.xxx", &bitmap, BM_LINEAR, nullptr) == PCX_ERROR_NONE &&
	            bitmap.bm_w == 2 && bitmap.bm_h == 1 && bitmap.bm_data[0] == 7 && bitmap.bm_data[1] == 8,
	        "obfuscated PCX path decodes a bounded valid image");
	gr_free_bitmap_data(&bitmap);
	bitmap = {};
	write_fixture("btexture.xxx", bald_guy_fixture(pcx_fixture(2, 1, 2, { 0xc3, 7 })));
	require(bald_guy_load("btexture.xxx", &bitmap, BM_LINEAR, nullptr) == PCX_ERROR_READING && !bitmap.bm_data,
	        "obfuscated PCX path rejects an overlong run without publishing pixels");
	write_fixture("btexture.xxx", bald_guy_fixture(short_palette));
	require(bald_guy_load("btexture.xxx", &bitmap, BM_LINEAR, palette) == PCX_ERROR_READING && !bitmap.bm_data,
	        "obfuscated PCX path releases its bitmap if the palette ends early");
#endif
}

static void test_iff_roundtrip()
{
	ubyte palette[768] = {};
	char name[] = "bounded.bbm";
	for (int width : { 3, 65, 127 }) {
		std::vector<ubyte> pixels(static_cast<size_t>(width) * 2);
		for (size_t i = 0; i < pixels.size(); ++i)
			pixels[i] = static_cast<ubyte>((i * 17) & 0xff);
		grs_bitmap source = {}, decoded = {};
		gr_init_bitmap(&source, BM_LINEAR, 0, 0, width, 2, width, pixels.data());
		require(iff_write_bitmap(name, &source, palette) == IFF_NO_ERROR, "write bounded IFF roundtrip fixture");
		require(iff_read_bitmap(name, &decoded, BM_LINEAR, palette) == IFF_NO_ERROR,
		        "bounded IFF decoder accepts writer output");
		require(decoded.bm_w == width && decoded.bm_h == 2 &&
		            std::memcmp(decoded.bm_data, pixels.data(), pixels.size()) == 0,
		        "bounded IFF decoder preserves raw and compressed pixels");
		gr_free_bitmap_data(&decoded);

		ubyte guard = 91;
		gr_init_bitmap(&decoded, BM_LINEAR, 0, 0, 1, 1, 1, &guard);
		require(iff_read_into_bitmap(name, &decoded, reinterpret_cast<sbyte *>(palette)) == IFF_BM_MISMATCH &&
		            guard == 91,
		        "bounded IFF decoder does not overrun a caller-owned bitmap");
	}
}

#ifdef HAVE_LIBPNG
static const unsigned char png_colors[4][3] = { { 17, 93, 201 }, { 230, 41, 7 }, { 120, 88, 128 }, { 6, 182, 79 } };

static void write_png_fixture(const char *name, int depth, int color_type, bool transparent, bool interlaced)
{
	FILE *file = std::fopen(name, "wb");
	require(file != nullptr, "create PNG fixture");
	png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
	png_infop info = png_create_info_struct(png);
	require(png && info, "allocate PNG encoder");
	if (setjmp(png_jmpbuf(png))) require(false, "encode PNG fixture");
	png_init_io(png, file);
	png_set_IHDR(png, info, 5, 3, depth, color_type, interlaced ? PNG_INTERLACE_ADAM7 : PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_BASE, PNG_FILTER_TYPE_BASE);
	png_color palette[4];
	std::memcpy(palette, png_colors, sizeof(palette));
	const bool indexed = color_type == PNG_COLOR_TYPE_PALETTE;
	const int colors = depth == 1 ? 2 : 4;
	if (indexed) {
		png_set_PLTE(png, info, palette, colors);
		if (transparent) {
			png_byte alpha[3] = { 255, 0, 128 };
			png_set_tRNS(png, info, alpha, colors == 2 ? 2 : 3, nullptr);
		}
	}
	png_write_info(png, info);
	unsigned char pixels[3][20] = {};
	png_bytep rows[3] = { pixels[0], pixels[1], pixels[2] };
	for (int y = 0; y < 3; ++y) {
		for (int x = 0; x < 5; ++x) {
			const int index = (x + y) % colors;
			if (indexed)
				pixels[y][x * depth / 8] |= index << (8 - depth - (x * depth % 8));
			else {
				const int channels = color_type == PNG_COLOR_TYPE_RGBA ? 4 : 3;
				std::memcpy(&pixels[y][x * channels], png_colors[index], 3);
				if (channels == 4) pixels[y][x * channels + 3] = index == 1 ? 0 : index == 2 ? 128
					                                                                         : 255;
			}
		}
	}
	png_write_image(png, rows);
	png_write_end(png, info);
	png_destroy_write_struct(&png, &info);
	std::fclose(file);
}

static void test_png_decode()
{
	for (int depth : { 1, 2, 4, 8 }) {
		for (bool alpha : { false, true }) {
			for (bool interlaced : { false, true }) {
				write_png_fixture("palette.png", depth, PNG_COLOR_TYPE_PALETTE, alpha, interlaced);
				png_data decoded = {};
				require(read_png("palette.png", &decoded) != 0, "read indexed PNG");
				require(decoded.width == 5 && decoded.height == 3 && decoded.depth == 8, "expanded PNG dimensions and depth");
				require(!decoded.paletted && decoded.color && decoded.alpha == alpha && decoded.channels == (alpha ? 4u : 3u), "expanded PNG channel metadata");
				require(!decoded.palette && decoded.num_palette == 0, "expanded pixels need no palette lookup");
				for (int y = 0; y < 3; ++y) {
					for (int x = 0; x < 5; ++x) {
						const int index = (x + y) % (depth == 1 ? 2 : 4);
						const unsigned char *pixel = decoded.data + (y * 5 + x) * decoded.channels;
						require(std::memcmp(pixel, png_colors[index], 3) == 0, "PNG palette colors including supertransparent marker");
						if (alpha) require(pixel[3] == (index == 1 ? 0 : index == 2 ? 128
							                                                        : 255),
							               "tRNS preserves transparent, partial, and implicit opaque alpha");
					}
				}
				std::free(decoded.data);
			}
		}
	}
	for (int type : { PNG_COLOR_TYPE_RGB, PNG_COLOR_TYPE_RGBA }) {
		write_png_fixture("truecolor.png", 8, type, false, false);
		png_data decoded = {};
		require(read_png("truecolor.png", &decoded) != 0 && !decoded.paletted, "existing truecolor PNG path");
		require(decoded.channels == (type == PNG_COLOR_TYPE_RGBA ? 4u : 3u), "truecolor channels preserved");
		require(std::memcmp(decoded.data, png_colors[0], 3) == 0, "truecolor pixels preserved");
		std::free(decoded.data);
	}
	write_fixture("broken.png", { 137, 80, 78, 71, 13, 10, 26, 10 });
	png_data decoded = {};
	require(!read_png("broken.png", &decoded) && !decoded.data && !decoded.palette, "truncated PNG fails cleanly");
	require(!read_png("no-such-texture.png", &decoded), "missing PNG permits stock fallback");
}

#ifdef OGL
static void check_menu_png()
{
	nm_draw_background(10, 10, 200, 150);
	const ogl_texture *texture = nm_background.gltexture;
	require(texture && texture->handle && texture->is_png && texture->w == 5 && texture->h == 3, "menu uses explicit scores PNG");
	bytes pixels(texture->tw * texture->th * 4);
	glBindTexture(GL_TEXTURE_2D, texture->handle);
	glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
	require(std::memcmp(pixels.data(), png_colors[0], 3) == 0, "menu uploads PNG palette colors instead of game palette");
	require(pixels[7] == 0 && pixels[11] == 128 && pixels[15] == 255, "menu upload preserves PNG alpha");
	require(glGetError() == GL_NO_ERROR, "menu rendering has no GL errors");
}

static void test_menu_png()
{
	require(SDL_Init(SDL_INIT_VIDEO) == 0, "initialize SDL video for menu integration");
	Game_mode = 0;
	GameArg.SysWindow = 1;
	GameCfg.WindowMode = 1;
	GameCfg.AspectX = 4;
	GameCfg.AspectY = 3;
	GameCfg.TexFilt = 0;
	require(gr_init(SM(320, 200)) == 0, "initialize menu renderer");
	glPixelStorei(GL_PACK_ALIGNMENT, 1);
	grs_bitmap *stock = gr_create_bitmap(320, 200);
	std::memset(stock->bm_data, 1, 320 * 200);
	unsigned char palette[768] = {};
	palette[3] = 63;
	std::memcpy(gr_palette, palette, sizeof(palette));
	// A 3D subview must preserve its surrounding frame and the caller's clip state
	gr_set_current_canvas(nullptr);
	glDisable(GL_SCISSOR_TEST);
	glClearColor(1, 0, 0, 1);
	glClear(GL_COLOR_BUFFER_BIT);
	grs_canvas subview;
	gr_init_sub_canvas(&subview, &grd_curscreen->sc_canvas, 20, 30, 64, 40);
	gr_set_current_canvas(&subview);
	glEnable(GL_SCISSOR_TEST);
	glScissor(1, 2, 3, 4);
	g3_start_frame();
	g3_end_frame();
	GLint restored_scissor[4];
	glGetIntegerv(GL_SCISSOR_BOX, restored_scissor);
	require(glIsEnabled(GL_SCISSOR_TEST) && restored_scissor[0] == 1 && restored_scissor[1] == 2 && restored_scissor[2] == 3 && restored_scissor[3] == 4, "subview clear restores the caller's scissor state");
	ubyte inside[3], outside[3];
	glReadPixels(30, SHEIGHT - 40, 1, 1, GL_RGB, GL_UNSIGNED_BYTE, inside);
	glReadPixels(120, SHEIGHT - 40, 1, 1, GL_RGB, GL_UNSIGNED_BYTE, outside);
	require(inside[0] == 0 && inside[1] == 0 && inside[2] == 0 && outside[0] >= 250, "3D clear affects only the current subview in both engines");
	glDisable(GL_SCISSOR_TEST);
	gr_set_current_canvas(nullptr);
	// Preparing the camera surround must not paint over gauges already drawn
	glClearColor(0, 1, 0, 1);
	glClear(GL_COLOR_BUFFER_BIT);
	ubyte cockpit_before[3], cockpit_after[3];
	glReadPixels(0, 0, 1, 1, GL_RGB, GL_UNSIGNED_BYTE, cockpit_before);
	cockpit_decode_alpha(stock);
	glReadPixels(0, 0, 1, 1, GL_RGB, GL_UNSIGNED_BYTE, cockpit_after);
	require(std::memcmp(cockpit_before, cockpit_after, sizeof(cockpit_before)) == 0 && glGetError() == GL_NO_ERROR,
	        "cockpit overlay preparation preserves the framebuffer in both engines");
	close_gauges();
	char filename[] = "scores.pcx";
	require(pcx_write_bitmap(filename, stock, palette) == PCX_ERROR_NONE, "write stock menu fallback");
	gr_free_bitmap(stock);
	write_png_fixture("scores.png", 2, PNG_COLOR_TYPE_PALETTE, true, true);
	check_menu_png();
	const GLuint cached = nm_background.gltexture->handle;
	check_menu_png();
	require(nm_background.gltexture->handle == cached, "cached menu draw reuses uploaded texture");
	ogl_smash_texture_list_internal();
	check_menu_png();
	newmenu_free_background();
	GameCfg.TexFilt = 2;
	check_menu_png();
	GLint filter = 0;
	glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, &filter);
	require(filter == GL_LINEAR_MIPMAP_LINEAR, "menu keeps requested texture filtering");
	newmenu_free_background();
	Game_mode = GM_MULTI;
	Netgame.AllowCustomModelsTextures = 0;
	nm_draw_background(10, 10, 200, 150);
	require(nm_background.gltexture && !nm_background.gltexture->is_png && nm_background.gltexture->w == 320, "replacement permission retains stock menu");
	newmenu_free_background();
	Game_mode = 0;
	check_menu_png();
	require(PHYSFS_delete("scores.png") != 0, "remove menu replacement fixture");
	ogl_smash_texture_list_internal();
	nm_draw_background(10, 10, 200, 150);
	require(nm_background.gltexture && !nm_background.gltexture->is_png && nm_background.gltexture->w == 320, "removed replacement restores stock dimensions after cache reset");
	newmenu_free_background();
	write_fixture("scores.png", { 137, 80, 78, 71, 13, 10, 26, 10 });
	nm_draw_background(10, 10, 200, 150);
	require(nm_background.gltexture && !nm_background.gltexture->is_png, "invalid replacement retains stock menu");
	newmenu_free_background();
	write_png_fixture("opaque.png", 4, PNG_COLOR_TYPE_PALETTE, false, false);
	grs_bitmap *wall = gr_create_bitmap(5, 3);
	wall->bm_flags = BM_FLAG_TRANSPARENT | BM_FLAG_SUPER_TRANSPARENT;
	ogl_loadbmtexture_f(wall, 0, "opaque");
	require(wall->gltexture && wall->gltexture->is_png && wall->gltexture->format == GL_RGB, "opaque palette replacement uses RGB despite stock transparency flags");
	bytes pixels(wall->gltexture->tw * wall->gltexture->th * 4);
	glBindTexture(GL_TEXTURE_2D, wall->gltexture->handle);
	glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
	require(std::memcmp(pixels.data() + 4, png_colors[1], 3) == 0 && pixels[7] == 255, "opaque replacement upload keeps RGB stride and alpha");
#ifdef OGL_MERGE
	require(wall->gltexture_mask && wall->gltexture_mask->handle, "palette replacement generates supertransparency mask");
	glBindTexture(GL_TEXTURE_2D, wall->gltexture_mask->handle);
	glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
	require(pixels[3] == 255 && pixels[11] == 0, "supertransparency mask follows decoded marker color");
#endif
	require(glGetError() == GL_NO_ERROR, "replacement and mask upload have no GL errors");
	gr_free_bitmap(wall);
	gr_close();
	SDL_Quit();
}
#endif
#endif

static void init_test_corridor(int cells = 2)
{
	Highest_segment_index = cells - 1;
	Num_segments = cells;
	Num_vertices = (cells + 1) * 4;
	Highest_vertex_index = Num_vertices - 1;
	const int xy[4][2] = { { -10, 10 }, { 10, 10 }, { 10, -10 }, { -10, -10 } };
	for (int plane = 0; plane <= cells; ++plane)
		for (int corner = 0; corner < 4; ++corner)
			Vertices[plane * 4 + corner] = { xy[corner][0] * F1_0, xy[corner][1] * F1_0, (plane * 20 - 10) * F1_0 };
	for (int cell = 0; cell < cells; ++cell) {
		segment &seg = Segments[cell];
		std::memset(&seg, 0, sizeof(seg));
		for (int vertex = 0; vertex < 8; ++vertex) seg.verts[vertex] = cell * 4 + vertex;
		for (int face = 0; face < 6; ++face) {
			seg.children[face] = -1;
			seg.sides[face].wall_num = -1;
			seg.sides[face].tmap_num = 1;
			for (auto &uv : seg.sides[face].uvls) {
				uv.u = F1_0 / 4;
				uv.v = 5 * F1_0 / 8;
			}
		}
	}
	for (int cell = 0; cell < cells; ++cell) {
		Segments[cell].children[4] = cell + 1 < cells ? cell + 1 : -1;
		Segments[cell].children[5] = cell > 0 ? cell - 1 : -1;
	}
	validate_segment_all();
	// D2 init_objects retains unused fields; each authored fixture starts fresh
	std::memset(Objects, 0, MAX_OBJECTS * sizeof(*Objects));
	init_objects();
	reset_objects(1);
	Num_walls = 0;
}

static void test_console_lines()
{
	std::vector<console_buffer> lines(CON_LINES_MAX);
	char message[] = { CC_COLOR, 29, 'A', CC_LSPACING, '2', CC_UNDERLINE, 'B', 4, '\n', 0 };
	const auto length = console_strip_formatting(message);
	console_append_line(lines.data(), CON_HUD, message, length);
	require(length == 3 && !std::strcmp(message, "AB\n") && !std::strcmp(lines.back().line, "AB"),
	        "console logs keep the final newline and history omits it");

	char empty[] = "";
	char color_only[] = { CC_COLOR, 0 };
	for (char *text : { color_only, empty }) {
		const auto size = console_strip_formatting(text);
		console_append_line(lines.data(), CON_NORMAL, text, size);
		require(!size && !*text && !lines.back().line[0], "empty console messages add a blank line");
	}
	const auto &previous = lines[CON_LINES_MAX - 3];
	require(previous.priority == CON_HUD && !std::strcmp(previous.line, "AB"), "console history keeps text and priority together");
}

static void test_custom_display_modes()
{
	u_int32_t mode = SM(640, 480), aspect = SM(4, 3);
	for (const char *invalid : { "", "0x0", "319x200", "640x199", "-640x480", "32768x480", "640x32768",
	                             "65536x480", "640x480junk" }) {
		require(!parse_custom_display_mode(invalid, "16x9", &mode, &aspect), "reject invalid screen dimensions");
		require(mode == SM(640, 480) && aspect == SM(4, 3), "invalid dimensions preserve the current display");
	}
	for (const char *fallback : { "", "x", "0x0", "0x9", "16x0", "65537x1" }) {
		require(parse_custom_display_mode("1920x1080", fallback, &mode, &aspect) &&
		            mode == SM(1920, 1080) && aspect == SM(16, 9),
		        "invalid custom aspect uses the requested resolution's proportions");
	}
	require(parse_custom_display_mode("640x480", "32x18", &mode, &aspect) &&
	            mode == SM(640, 480) && aspect == SM(16, 9),
	        "a valid custom aspect overrides the panel ratio and reduces to lowest terms");
}

static void test_headless_connectivity_warning()
{
#if !defined(NDEBUG) && !defined(COMPACT_SEGS) && !defined(DXX_MATCEN_CAPTURE_ONLY_MAIN)
	const int old_no_render = GameArg.SysInputDemoNoRender;
	grs_canvas *old_canvas = grd_curcanv;
	grd_curcanv = nullptr;
	init_test_corridor();
	GameArg.SysInputDemoNoRender = 0;
	require(!gamesave_check_segment_connections(), "valid corridor has no connectivity warning");
	// Break the reciprocal connection without invalid indices or private level data
	Segments[1].children[5] = -1;
	GameArg.SysInputDemoNoRender = 1;
	require(gamesave_check_segment_connections(), "headless validation still detects broken connectivity");
	grd_curcanv = old_canvas;
	GameArg.SysInputDemoNoRender = old_no_render;
	std::puts("PASS: headless connectivity warning without a graphical canvas");
#endif
}

static void test_death_camera_sim_isolation()
{
	const fix old_distance = Camera_to_player_dist_goal;
#ifdef DXX_BUILD_DESCENT_II
	Mission mission = {};
	Current_mission = &mission;
#endif
	for (const int profile : { 2, 1, 2 }) {
#ifdef DXX_BUILD_DESCENT_II
		mission.descent_version = profile;
#else
		(void) profile;
#endif
		init_test_corridor(1);
		object &player = Objects[0];
		player.segnum = 0;
		compute_segment_center(&player.pos, &Segments[0]);
		// A distant camera cannot fit in this closed cell, forcing wall retries
		Camera_to_player_dist_goal = 40 * F1_0;
		for (const int updates : { 1, 2, 8 }) {
			d_srand(9341);
			d_srand_stream(D_RNG_FX, 9342 + updates);
			unsigned int before = 0, after = 0;
			require(d_rand_get_state(&before), "death-camera test can observe SIM state");
			const auto sim = d_rand_get_call_count();
			const auto fx = d_rand_get_stream_call_count(D_RNG_FX);
			for (int update = 0; update < updates; ++update) {
				vms_vector camera = player.pos;
				set_camera_pos(&camera, &player);
			}
			require(d_rand_get_state(&after) && before == after && sim == d_rand_get_call_count(),
			        "death-camera wall avoidance must not consume or reseed SIM RNG");
			require(d_rand_get_stream_call_count(D_RNG_FX) > fx, "closed cell exercises random camera wall retries through FX RNG");
		}
	}
	Camera_to_player_dist_goal = old_distance;
#ifdef DXX_BUILD_DESCENT_II
	Current_mission = nullptr;
#endif
}

static void test_multiplayer_bump_cadence()
{
	const auto old_netgame = Netgame;
	const auto old_mode = Game_mode;
	const fix64 old_time = GameTime64;
#ifdef DXX_BUILD_DESCENT_II
	Mission mission = {};
	Current_mission = &mission;
#endif
	for (const int profile : { 2, 1, 2 }) {
#ifdef DXX_BUILD_DESCENT_II
		mission.descent_version = profile;
#endif
		init_test_corridor();
		Netgame = {};
		Netgame.PacketsPerSec = 20;
		Game_mode = GM_NETWORK; // Exercise local collision policy without opening a transport
		GameArg.SndNoSound = 1;
		Player_num = 0;
		N_players = 3;
		Player_is_dead = Player_exploded = Endlevel_sequence = 0;
		Players[0].flags = 0;
		Players[0].objnum = 0;
		object &local = Objects[0];
		local.type = OBJ_PLAYER;
		local.id = 0;
		local.movement_type = MT_PHYSICS;
		local.flags = 0;
		local.mtype.phys_info = {};
		local.mtype.phys_info.mass = F1_0;
		vms_vector point = {};
		const int slot = obj_create(OBJ_PLAYER, 1, 0, &point, &vmd_identity_matrix, F1_0, CT_NONE, MT_PHYSICS, RT_NONE);
		require(slot > 0, "create real remote contact actor");
		object &remote = Objects[slot];
		remote.mtype.phys_info.mass = F1_0;
		const auto contact = [&](fix64 time, int peer, bool damage, bool reverse = false) {
			GameTime64 = time;
			remote.id = peer;
			local.mtype.phys_info.velocity = { 128 * F1_0, 0, 0 };
			remote.mtype.phys_info.velocity = {};
			Players[0].shields = local.shields = 100 * F1_0;
			collide_player_and_player(reverse ? &remote : &local, reverse ? &local : &remote, &point);
			require(Players[0].shields == (damage ? 96 : 100) * F1_0,
			        "multiplayer contact damage follows per-peer packet cadence and backwards-time recovery");
			require(local.mtype.phys_info.velocity.x == 96 * F1_0 && remote.mtype.phys_info.velocity.x == 32 * F1_0,
			        "throttled damage does not suppress the actual collision impulse");
		};
		const fix64 base = (1LL << 40) + profile * 100 * F1_0;
		const fix interval = F1_0 / Netgame.PacketsPerSec;
		contact(base, 1, true);
		contact(base + 1, 1, false);
		contact(base + interval, 1, false);
		contact(base + interval + 1, 1, true, true);
		contact(base + interval + 1, 2, true);
		contact(10 * F1_0, 1, true); // Restore/travel moves the world epoch backwards
		contact(10 * F1_0, 1, false);
		for (const int invalid : { MAX_PLAYERS, 255 }) {
			remote.id = invalid;
			local.mtype.phys_info.velocity = { 128 * F1_0, 0, 0 };
			remote.mtype.phys_info.velocity = {};
			collide_player_and_player(&local, &remote, &point);
			require(local.mtype.phys_info.velocity.x == 128 * F1_0 && remote.mtype.phys_info.velocity.x == 0,
			        "invalid peer identifiers are rejected before indexing contact history or applying impulses");
		}
	}
	Game_mode = old_mode;
	GameTime64 = old_time;
	Netgame = old_netgame;
	N_players = 1;
#ifdef DXX_BUILD_DESCENT_II
	Current_mission = nullptr;
#endif
}

// Run actual door allocation, animation and repeated contact without a renderer
static nlohmann::json exercise_door_open_completion(bool native)
{
	const auto previous_clip = WallAnims[0];
	auto result = nlohmann::json::array();
	Game_mode = 0;
	Newdemo_state = ND_STATE_NORMAL;
	GameArg.SndNoSound = 1;
	Player_num = 0;
	Players[0].objnum = 0;
	Players[0].flags = 0;
	FrameTime = F1_0 / 16;
	for (const bool automatic : { false, true })
		for (const bool from_back : { false, true }) {
			init_test_corridor(4);
			Num_walls = 4;
			Num_open_doors = 0;
			std::memset(ActiveDoors, 0, sizeof(ActiveDoors));
			WallAnims[0] = {};
			WallAnims[0].num_frames = 8;
			WallAnims[0].play_time = F1_0;
			WallAnims[0].flags = WCF_TMAP1;
			WallAnims[0].open_sound = WallAnims[0].close_sound = -1;
			for (int i = 0; i < 8; ++i) WallAnims[0].frames[i] = i + 1;
			for (int i = 0; i < 4; ++i) {
				Walls[i] = {};
				Walls[i].segnum = i;
				Walls[i].sidenum = i % 2 ? 5 : 4;
				Walls[i].linked_wall = -1;
				Walls[i].type = WALL_DOOR;
				Walls[i].flags = automatic ? WALL_DOOR_AUTO : 0;
				Walls[i].state = WALL_DOOR_CLOSED;
				Segments[i].sides[Walls[i].sidenum].wall_num = i;
			}
			for (int pair = 0; pair < 2; ++pair) {
				const auto &w = Walls[pair * 2 + from_back];
				wall_open_door(&Segments[w.segnum], w.sidenum);
			}
			require(Num_open_doors == 2, "two real doors allocate distinct active animations");
			auto frames = nlohmann::json::array();
			for (int frame = 0; frame < 16; ++frame) {
				wall_frame_process();
				auto walls = nlohmann::json::array();
				for (int i = 0; i < 4; ++i)
					walls.push_back({ Walls[i].state, Walls[i].flags, Segments[i].sides[Walls[i].sidenum].tmap_num });
				frames.push_back({ Num_open_doors, walls });
			}
			int expected_state = automatic ? WALL_DOOR_WAITING : WALL_DOOR_OPENING;
#ifdef DXX_BUILD_DESCENT_II
			if (!native && !automatic) expected_state = WALL_DOOR_OPEN;
#else
			(void) native;
#endif
			require(Num_open_doors == (automatic ? 2 : 0), "only automatic doors remain in the active queue after opening");
			for (int i = 0; i < 4; ++i) {
				const auto &w = Walls[i];
				auto &seg = Segments[w.segnum];
				require(w.state == expected_state && (w.flags & WALL_DOOR_OPENED) && seg.sides[w.sidenum].tmap_num == 8,
				        "completed door preserves native state, open collision flags and final texture on both sides");
				require(wall_is_doorway(&seg, w.sidenum) & WID_FLY_FLAG, "completed door is traversable from both sides");
				wall_open_door(&seg, w.sidenum);
				require(wall_hit_process(&seg, w.sidenum, F1_0, Player_num, ConsoleObject) == WHP_DOOR,
				        "repeated player contact still recognizes the completed door");
				require(w.state == expected_state && Num_open_doors == (automatic ? 2 : 0) && seg.sides[w.sidenum].tmap_num == 8,
				        "repeated opening and contact do not restart the animation or change completed state");
			}
			result.push_back({ { "automatic", automatic }, { "from_back", from_back }, { "frames", frames } });
		}
	WallAnims[0] = previous_clip;
	return result;
}

#ifdef DXX_BUILD_DESCENT_II
static void test_cloaking_wall_capacity()
{
	const auto old_clip = WallAnims[0];
	Game_mode = 0;
	Newdemo_state = ND_STATE_NORMAL;
	GameArg.SndNoSound = 1;
	FrameTime = F1_0 / 16;
	for (const bool closing : { false, true }) {
		const int wall_count = 4 + 2 * (MAX_CLOAKING_WALLS + 1);
		init_test_corridor(wall_count);
		Num_walls = wall_count;
		Num_open_doors = Num_cloaking_walls = 0;
		std::memset(ActiveDoors, 0, sizeof(ActiveDoors));
		std::memset(CloakingWalls, 0, sizeof(CloakingWalls));
		WallAnims[0] = {};
		WallAnims[0].num_frames = 8;
		WallAnims[0].play_time = F1_0;
		WallAnims[0].flags = WCF_TMAP1;
		WallAnims[0].open_sound = WallAnims[0].close_sound = -1;
		for (int i = 0; i < 8; ++i) WallAnims[0].frames[i] = i + 1;
		for (int i = 0; i < wall_count; ++i) {
			Walls[i] = {};
			Walls[i].segnum = i;
			Walls[i].sidenum = i % 2 ? 5 : 4;
			Walls[i].linked_wall = -1;
			Walls[i].type = i < 4 ? WALL_DOOR : (closing ? WALL_OPEN : WALL_CLOSED);
			Walls[i].flags = i < 4 ? WALL_DOOR_AUTO : 0;
			Walls[i].state = WALL_DOOR_CLOSED;
			Segments[i].sides[Walls[i].sidenum].wall_num = i;
		}
		wall_open_door(&Segments[0], 4);
		wall_open_door(&Segments[2], 4);
		for (int pair = 0; pair < MAX_CLOAKING_WALLS; ++pair) {
			if (closing) start_wall_decloak(&Segments[4 + pair * 2], 4);
			else start_wall_cloak(&Segments[4 + pair * 2], 4);
		}
		require(Num_cloaking_walls == MAX_CLOAKING_WALLS && Num_open_doors == 2,
		        "fill the actual wall transition queue while two doors are opening");
		active_door doors[MAX_DOORS];
		cloaking_wall cloaks[MAX_CLOAKING_WALLS];
		std::memcpy(doors, ActiveDoors, sizeof(doors));
		std::memcpy(cloaks, CloakingWalls, sizeof(cloaks));
		const int extra = wall_count - 2;
		if (closing) start_wall_decloak(&Segments[extra], 4);
		else start_wall_cloak(&Segments[extra], 4);
		require(Num_cloaking_walls == MAX_CLOAKING_WALLS && Num_open_doors == 2 &&
		            std::memcmp(doors, ActiveDoors, sizeof(doors)) == 0 &&
		            std::memcmp(cloaks, CloakingWalls, sizeof(cloaks)) == 0,
		        "exhausted cloaking capacity preserves all active wall and door animations");
		require(Walls[extra].type == WALL_OPEN && Walls[extra + 1].type == WALL_OPEN &&
		            Walls[extra].state == WALL_DOOR_CLOSED && Walls[extra + 1].state == WALL_DOOR_CLOSED,
		        "capacity exhaustion preserves the original immediate-open or deferred-close fallback");
		for (int frame = 0; frame < 16; ++frame) wall_frame_process();
		for (int i = 0; i < 4; ++i)
			require((wall_is_doorway(&Segments[i], Walls[i].sidenum) & WID_FLY_FLAG) &&
			            Walls[i].state == WALL_DOOR_WAITING,
			        "unrelated doors finish opening after cloaking capacity exhaustion");
	}
	Num_cloaking_walls = 0;
	WallAnims[0] = old_clip;
}
#endif

static void test_door_open_completion()
{
#ifdef DXX_BUILD_DESCENT_II
	Mission mission = {};
	mission.descent_version = 1;
	Current_mission = &mission;
#endif
	exercise_door_open_completion(true);
#ifdef DXX_BUILD_DESCENT_II
	mission.descent_version = 2;
	exercise_door_open_completion(false);
	test_cloaking_wall_capacity();
	Current_mission = nullptr;
#endif
}

// Preserve original D1 fireball blocking and the different D2 type filters
static void test_fireball_door_isolation()
{
#ifdef DXX_BUILD_DESCENT_II
	Mission mission = {};
	Current_mission = &mission;
#endif
	const auto original_clip = WallAnims[0];
	Game_mode = 0;
	Newdemo_state = ND_STATE_NORMAL;
	GameArg.SndNoSound = 1;
	FrameTime = F1_0 / 16;
	for (const int profile : { 1, 2 }) {
#ifdef DXX_BUILD_DESCENT_II
		mission.descent_version = profile;
		const bool native = profile == 1;
#else
		(void) profile;
		const bool native = true;
#endif
		for (const auto type : { OBJ_PLAYER, OBJ_ROBOT, OBJ_WEAPON, OBJ_FIREBALL })
			for (const int back : { 0, 1 })
				for (const unsigned seed : { 1u, 5678u, 3896797992u }) {
					init_test_corridor();
					Num_walls = 2;
					Num_open_doors = 1;
					std::memset(ActiveDoors, 0, sizeof(ActiveDoors));
					WallAnims[0] = {};
					WallAnims[0].num_frames = 8;
					WallAnims[0].play_time = F1_0;
					WallAnims[0].flags = WCF_TMAP1;
					WallAnims[0].open_sound = WallAnims[0].close_sound = -1;
					for (int i = 0; i < 8; ++i) WallAnims[0].frames[i] = i + 1;
					for (int i = 0; i < 2; ++i) {
						Walls[i] = {};
						Walls[i].segnum = i;
						Walls[i].sidenum = i ? 5 : 4;
						Walls[i].linked_wall = -1;
						Walls[i].type = WALL_DOOR;
						Walls[i].flags = WALL_DOOR_AUTO | WALL_DOOR_OPENED;
						Walls[i].state = WALL_DOOR_CLOSING;
						Segments[i].sides[Walls[i].sidenum].wall_num = i;
					}
					ActiveDoors[0].n_parts = 1;
					ActiveDoors[0].front_wallnum[0] = 0;
					ActiveDoors[0].back_wallnum[0] = 1;
					d_srand(1234);
					d_srand_fx(seed);
					const auto calls = d_rand_get_call_count();
					vms_vector point = { d_rand_fx() - 16384, d_rand_fx() - 16384, 10 * F1_0 + (back ? 1 : -1) * (d_rand_fx() + 1) };
					const int blocker = obj_create(type, 0, back, &point, &vmd_identity_matrix, F1_0 + d_rand_fx() * 4, type == OBJ_WEAPON ? CT_WEAPON : CT_NONE, MT_NONE, RT_NONE);
					require(blocker > 0, "create actual doorway overlap with FX-varied geometry");
					do_door_close(0);
					const bool blocked = native || (type != OBJ_WEAPON && type != OBJ_FIREBALL);
					require(d_rand_get_call_count() == calls, "cosmetic door geometry consumes no SIM RNG");
					require(blocked ? (native ? ActiveDoors[0].time == 0 : Walls[0].state == WALL_DOOR_OPENING) : ActiveDoors[0].time > 0,
					        "original D1 fireball/weapon blockers and native D2 exclusions remain intact");
				}
	}
	WallAnims[0] = original_clip;
#ifdef DXX_BUILD_DESCENT_II
	Current_mission = nullptr;
#endif
}

// Shared native/imported activation scenarios, through the real crossing entry
static void install_native_trigger(int index, short flags)
{
#ifdef DXX_BUILD_DESCENT_II
	v29_trigger source = {};
	source.flags = flags;
	source.num_links = 1;
	source.seg[0] = 0;
	source.side[0] = 4;
	source.value = 3 * F1_0;
	source.time = 9 * F1_0;
	require(d1_in_d2_decode_trigger(&Triggers[index], &source, 1), "decode native trigger");
#else
	trigger &source = Triggers[index];
	source = {};
	source.flags = flags;
	source.num_links = 1;
	source.seg[0] = 0;
	source.side[0] = 4;
	source.value = 3 * F1_0;
	source.time = 9 * F1_0;
#endif
}

static void test_object_endian_angles()
{
	const auto swap = [](object_rw &value, int enabled) {
#ifdef DXX_BUILD_DESCENT_II
		object_rw_swap(&value, enabled, 1);
#else
		object_rw_swap(&value, enabled);
#endif
	};
	for (int render : { RT_POLYOBJ, RT_MORPH, RT_NONE }) {
		for (int value : { 0, 1, -1, 0x1234, -0x1234, SHRT_MIN, SHRT_MAX }) {
			object_rw original = {};
			original.type = render == RT_NONE ? OBJ_GHOST : OBJ_PLAYER;
			original.control_type = CT_NONE;
			original.movement_type = MT_PHYSICS;
			original.render_type = static_cast<ubyte>(render);
			original.signature = 0x12345678;
			original.mtype.phys_info.turnroll = static_cast<fixang>(value);
			original.mtype.phys_info.flags = 0x53a5;
			original.rtype.pobj_info.model_num = 0x01020304;
			for (auto &angle : original.rtype.pobj_info.anim_angles) {
				angle.p = static_cast<fixang>(value);
				angle.b = static_cast<fixang>(value ^ 0x5a5a);
				angle.h = static_cast<fixang>(~value);
			}
			static_assert(sizeof(original.mtype.phys_info.turnroll) == 2 && sizeof(original.rtype.pobj_info.anim_angles[0]) == 6,
			              "object bank and joint angles use 16-bit serialized fields");
			const auto *start = reinterpret_cast<const ubyte *>(&original);
			bytes expected(start, start + sizeof(original));
			const auto reverse = [&](const void *field, size_t width) {
				const size_t offset = static_cast<const ubyte *>(field) - start;
				std::reverse(expected.begin() + offset, expected.begin() + offset + width);
			};
			// Construct opposite-endian bytes independently of the engine swap macros
			reverse(&original.signature, 4);
			reverse(&original.mtype.phys_info.turnroll, 2);
			reverse(&original.mtype.phys_info.flags, 2);
			reverse(&original.rtype.pobj_info.model_num, 4);
			for (const auto &angle : original.rtype.pobj_info.anim_angles) {
				reverse(&angle.p, 2);
				reverse(&angle.b, 2);
				reverse(&angle.h, 2);
			}
			object_rw actual = original;
			swap(actual, 0);
			require(!std::memcmp(&actual, &original, sizeof(actual)), "native-endian object input retains all bytes");
			std::memcpy(&actual, expected.data(), sizeof(actual));
			swap(actual, 1);
			require(!std::memcmp(&actual, &original, sizeof(actual)), "opposite-endian object input retains signed 16-bit bank and joint angles");
			swap(actual, 1);
			require(!std::memcmp(&actual, expected.data(), sizeof(actual)), "object endian conversion also emits the independently specified byte layout");
		}
	}
}

static void test_robot_watch_slot_reuse()
{
	init_test_corridor();
	input_demo_recorder_settings settings;
	input_demo_recorder_settings_clear(&settings);
#ifdef DXX_BUILD_DESCENT_II
	settings.game = INPUT_DEMO_GAME_D2;
#else
	settings.game = INPUT_DEMO_GAME_D1;
#endif
	settings.mission = "robot-watch";
	settings.level = 1;
	settings.difficulty = 2;
	settings.rng_mode = "lcg_state";
	settings.ordered_input = 0;
	settings.record_per_frame_state = 1;
	char error[256] = {};
	input_demo_control_state controls = {};
	input_demo_control_pulse pulse = {};
	require(input_demo_recorder_start(&settings, error, sizeof(error)), error);
	require(input_demo_recorder_capture_frame(F1_0 / 25, &controls, &pulse, 100, 0, 0,
	                                          nullptr, nullptr, error, sizeof(error)),
	        error);

	const int was_enabled = input_demo_debug_is_enabled();
	input_demo_debug_set_enabled(1);
	vms_vector point = {};
	auto spawn = [&]() {
		return obj_create(OBJ_ROBOT, 0, 0, &point, &vmd_identity_matrix, F1_0, CT_NONE, MT_PHYSICS, RT_NONE);
	};
	const int slot = spawn();
	require(slot > 0, "create watched robot");
	const int signature = Objects[slot].signature;
	input_demo_debug_log_object_watch_after_slot(slot);
	obj_delete(slot);
	point.x = F1_0;
	require(spawn() == slot && Objects[slot].signature != signature, "reuse robot slot in the same frame");
	input_demo_debug_log_object_watch_after_slot(slot);
	Objects[slot].pos.x += F1_0;
	input_demo_debug_log_object_watch_after_slot(slot);
	input_demo_debug_log_object_watch_after_slot(slot);
	input_demo_debug_set_enabled(was_enabled);

	const char *path = "robot-watch.dximdemo";
	require(input_demo_recorder_flush(path, error, sizeof(error)), error);
	input_demo_recorder_cancel();
	input_demo_file recorded;
	std::string failure;
	require(input_demo_file_read(path, &recorded, &failure), failure.c_str());
	std::remove(path);
	std::remove("robot-watch.dximdemo" INPUT_DEMO_RNG_TRACE_SUFFIX);
	require(recorded.frames.size() == 1, "record one robot watch frame");
	// D2 records allocation events in the same frame
	int deltas = 0;
	for (const auto &line : recorded.frames.front().events) {
		const auto event = nlohmann::json::parse(line);
		if (event["kind"] != "robot_watch_delta") continue;
		++deltas;
		require(event["robot_sig"] == Objects[slot].signature &&
		            event["old_x"] == F1_0 && event["x"] == 2 * F1_0,
		        "report only the actual movement of the replacement robot");
	}
	require(deltas == 1, "slot reuse and unchanged observations emit no additional motion");
}

static void test_object_state_trace()
{
	for (const char *path : { "object-state-test.jsonl", "object-state-test.jsonl.gz" }) {
		init_test_corridor();
		vms_vector point = {};
		const int slot = obj_create(OBJ_WEAPON, VULCAN_ID, 0, &point, &vmd_identity_matrix, F1_0, CT_WEAPON, MT_PHYSICS, RT_NONE);
		require(slot > 0, "create observed weapon");
		const int signature = Objects[slot].signature;
		char error[256] = {};
		require(input_demo_state_trace_start(path, "replay", "d1", "d1", 1, 0, "save_checkpoint", 5, error, sizeof(error)), "open object trace");
		const auto sim_calls = d_rand_get_call_count();
		const auto fx_calls = d_rand_get_stream_call_count(D_RNG_FX);
		require(input_demo_object_trace_write(0, error, sizeof(error)), "initial object snapshot");
		require(input_demo_object_trace_write(1, error, sizeof(error)), "unchanged object delta");
		Objects[slot].orient.fvec.z = 123;
		Objects[slot].mtype.phys_info.rotthrust.y = 456;
		Objects[slot].ctype.laser_info.hitobj_list[classic_object_capacity - 1] = 1;
		require(input_demo_object_trace_write(2, error, sizeof(error)), "object field delta");
		obj_delete(slot);
		require(input_demo_object_trace_write(3, error, sizeof(error)), "object deletion delta");
		require(obj_create(OBJ_WEAPON, VULCAN_ID, 0, &point, &vmd_identity_matrix, F1_0, CT_WEAPON, MT_PHYSICS, RT_NONE) == slot, "reuse observed slot");
		require(input_demo_object_trace_write(4, error, sizeof(error)), "object reuse delta");
		input_demo_state_trace_stop();
		require(sim_calls == d_rand_get_call_count() && fx_calls == d_rand_get_stream_call_count(D_RNG_FX), "object observation consumes no RNG");
		gzFile file = gzopen(path, "rb");
		require(file != nullptr, "read plain or compressed object trace");
		std::string text;
		char block[4096];
		int size;
		while ((size = gzread(file, block, sizeof(block))) > 0) text.append(block, size);
		require(size == 0 && gzclose(file) == Z_OK, "object trace stream is complete");
		std::remove(path);
		std::istringstream lines(text);
		std::string line;
		std::vector<nlohmann::json> rows;
		while (std::getline(lines, line)) rows.push_back(nlohmann::json::parse(line));
		const auto key = std::to_string(slot);
		require(rows.size() == 6 && rows[1]["reset"].is_boolean() && rows[1]["reset"].get<bool>(), "initial object trace is complete");
		require(rows[1]["slots"][key]["signature"] == signature && rows[1]["slots"][key]["orient"][2][2] == F1_0, "trace retains source identity and orientation");
		require(rows[2]["slots"].empty(), "unchanged slots are losslessly elided");
		require(rows[3]["slots"][key]["orient"][2][2] == 123 && rows[3]["slots"][key]["physics"]["rotthrust"][1] == 456 &&
		            rows[3]["slots"][key]["weapon"]["hitobj_list"][classic_object_capacity - 1] == 1,
		        "observe fields absent from old hashes");
		require(rows[4]["slots"].contains(key) && rows[4]["slots"][key].is_null(), "deleted slots emit tombstones");
		require(rows[5]["slots"][key]["signature"] != signature && rows[5]["slots"][key]["weapon"]["hitobj_list"][classic_object_capacity - 1] == 0, "reused slot replaces its complete state");
		require(rows[5]["allocator"]["free_obj_list"].size() == classic_object_capacity && rows[5]["rng"].size() == 2, "allocator and both actual RNG streams are observed");
	}
}

static void test_world_state_trace()
{
	init_test_corridor();
	const int saved_selection[] = { PrimaryWeaponPickedUp, SecondaryWeaponPickedUp,
		                            delayed_primary_autoselect_weapon_index, delayed_secondary_autoselect_weapon_index };
	PrimaryWeaponPickedUp = 1;
	SecondaryWeaponPickedUp = 0;
	delayed_primary_autoselect_weapon_index = 16;
	delayed_secondary_autoselect_weapon_index = 4;
	const std::vector<expl_wall> saved_blasts(expl_wall_list, expl_wall_list + MAX_EXPLODING_WALLS);
	init_exploding_walls();
	expl_wall_list[MAX_EXPLODING_WALLS - 1] = { 0, 4, F1_0 / 2 };
	const fix64 saved_collision_clock = collide_get_collision_delay_last_play_time();
	const fix64 saved_fusion_clock = game_get_fusion_next_sound_time();
	const fix64 saved_refuel_clock = fuelcen_get_last_sound_time();
	const fix64 collision_clock = (static_cast<fix64>(1) << 40) + 123;
	collide_set_collision_delay_last_play_time(collision_clock);
	game_set_fusion_next_sound_time(collision_clock + 1);
	fuelcen_set_last_sound_time(collision_clock + 2);
	N_players = 1;
	Players[0].shields = 77 * F1_0;
	Num_walls = 1;
	Walls[0] = {};
	Walls[0].hps = 100 * F1_0;
	const int inactive = classic_object_capacity - 1;
	require(Objects[inactive].type == OBJ_NONE, "AI observation fixture uses an inactive object slot");
	const std::vector<ai_local> saved_locals(Ai_local_info, Ai_local_info + MAX_OBJECTS);
	ai_local baseline = {};
	baseline.time_player_seen = -7 * F1_0;
	baseline.time_player_sound_attacked = -9 * F1_0;
	baseline.next_misc_sound_time = -11 * F1_0;
#ifdef DXX_BUILD_DESCENT_II
	baseline.d1_saved.last_see_time = 123;
	baseline.d1_saved.last_attack_time = -456;
	baseline.d1_saved.wait_time = 789;
#endif
	std::fill_n(Ai_local_info, classic_object_capacity, baseline);
	const auto saved_point = Point_segs[MAX_POINT_SEGS - 1];
	const auto saved_awareness = Awareness_events[MAX_AWARENESS_EVENTS - 1];
	Ai_local_info[inactive].next_fire = 123456;
	Point_segs[MAX_POINT_SEGS - 1].segnum = 17;
	Point_segs[MAX_POINT_SEGS - 1].point = { 11, 22, 33 };
	Awareness_events[MAX_AWARENESS_EVENTS - 1].pos = { 44, 55, 66 };
	std::vector<nlohmann::json> complete_locals;
	for (int i = 0; i < classic_object_capacity; ++i) complete_locals.push_back(input_demo_ai_local_trace_snapshot(i));
	char error[256] = {};
	const char *path = "world-state-test.jsonl";
	require(input_demo_state_trace_start(path, "replay", "d1", "d1", 1, 0, "save_checkpoint", 2, error, sizeof(error)), "open real world observation stream");
	const auto sim_calls = d_rand_get_call_count(), fx_calls = d_rand_get_stream_call_count(D_RNG_FX);
	require(input_demo_world_trace_write(0, "restored", error, sizeof(error)), "capture restored world before simulation");
	require(input_demo_world_trace_write(0, nullptr, error, sizeof(error)), "initial world frame has independent reset");
	require(input_demo_world_trace_write(1, nullptr, error, sizeof(error)), "unchanged world frame emits empty delta");
	collide_set_collision_delay_last_play_time(-collision_clock);
	game_set_fusion_next_sound_time(-collision_clock - 1);
	fuelcen_set_last_sound_time(-collision_clock - 2);
	Players[0].shields -= F1_0;
	Walls[0].hps -= 3 * F1_0;
	Ai_local_info[inactive].next_fire++;
	Ai_local_info[0].time_player_seen++;
	expl_wall_list[MAX_EXPLODING_WALLS - 1].time++;
	PrimaryWeaponPickedUp = 0;
	SecondaryWeaponPickedUp = 1;
	delayed_primary_autoselect_weapon_index = -1;
	delayed_secondary_autoselect_weapon_index = -1;
	require(input_demo_world_trace_write(2, "terminal", error, sizeof(error)), "capture terminal-only inventory and world changes");
	require(input_demo_world_trace_write(2, nullptr, error, sizeof(error)), "boundary does not replace the per-frame delta baseline");
	input_demo_state_trace_stop();
	require(sim_calls == d_rand_get_call_count() && fx_calls == d_rand_get_stream_call_count(D_RNG_FX), "world observer never consumes RNG");
	PHYSFS_file *file = PHYSFS_openRead(path);
	require(file != nullptr, "read world observation stream");
	std::string text(static_cast<size_t>(PHYSFS_fileLength(file)), '\0');
	require(PHYSFS_readBytes(file, &text[0], text.size()) == static_cast<PHYSFS_sint64>(text.size()) && PHYSFS_close(file), "read complete world records");
	std::istringstream lines(text);
	std::string line;
	std::vector<nlohmann::json> rows;
	while (std::getline(lines, line)) rows.push_back(nlohmann::json::parse(line));
	require(rows.size() == 6 && rows[1]["phase"] == "restored" && rows[1]["state"]["players"][0]["shields"] == 77 * F1_0, "restored inventory is observed before later changes");
	require(rows[1]["state"]["globals"]["Collision_delay_last_play_time"] == collision_clock &&
	            rows[4]["state"]["globals"]["Collision_delay_last_play_time"] == -collision_clock &&
	            rows[5]["state"]["globals"]["Collision_delay_last_play_time"] == -collision_clock,
	        "world boundaries and deltas retain the complete signed collision clock");
	for (int row : { 1, 2, 4, 5 }) {
		const fix64 sign = row < 4 ? 1 : -1;
		require(rows[row]["state"]["globals"]["Fusion_next_sound_time"] == sign * (collision_clock + 1) &&
		            rows[row]["state"]["globals"]["Fuelcen_last_sound_time"] == sign * (collision_clock + 2),
		        "world boundaries and deltas retain full-width Fusion and refueling clocks");
	}
	const auto &ai = rows[1]["state"]["ai"];
#ifdef DXX_BUILD_DESCENT_II
	require(ai["local_default"]["d1_saved"] == nlohmann::json({ { "last_see_time", 123 }, { "last_attack_time", -456 }, { "wait_time", 789 } }),
	        "world observer retains all original saved AI fields in its complete default");
#endif
	require(rows[1]["version"] == 10 && ai["local_capacity"] == classic_object_capacity &&
	            ai["locals"][std::to_string(inactive)]["next_fire"] == 123456,
	        "complete AI observation retains populated inactive local storage");
	require(ai["locals"].size() == 1 && ai["local_default"]["time_player_seen"] == -7 * F1_0,
	        "rebased inactive AI storage uses an explicit nonzero default and one changed slot");
	for (int i = 0; i < classic_object_capacity; ++i) {
		const auto key = std::to_string(i);
		const auto &reconstructed = ai["locals"].contains(key) ? ai["locals"][key] : ai["local_default"];
		require(reconstructed == complete_locals[i], "default plus exceptions reconstructs every field of every AI local slot");
	}
	require(ai["paths"].size() == MAX_POINT_SEGS && ai["paths"].back()["segment"] == 17 &&
	            ai["paths"].back()["point"] == nlohmann::json({ 11, 22, 33 }) &&
	            ai["awareness"].size() == MAX_AWARENESS_EVENTS && ai["awareness"].back()["position"] == nlohmann::json({ 44, 55, 66 }),
	        "AI observation includes unused path and queue storage");
	require(ai["cloak"].size() == MAX_AI_CLOAK_INFO && ai["boss"]["Boss_cloak_start_time"] == Boss_cloak_start_time &&
	            ai["path_free_index"] == Point_segs_free_ptr - Point_segs,
	        "AI observation retains boss clocks, cloak beliefs and path allocator");
	if (rows[2]["state"] != rows[1]["state"] || !rows[3]["state"].empty())
		std::fprintf(stderr, "World observer initial difference=%s unchanged delta=%s\n", nlohmann::json::diff(rows[1]["state"], rows[2]["state"]).dump().c_str(), rows[3]["state"].dump().c_str());
	require(rows[2]["reset"].is_boolean() && rows[2]["reset"].get<bool>() && rows[2]["state"] == rows[1]["state"] && rows[3]["state"].empty(), "initial and unchanged world deltas retain the boundary state");
	require(rows[4]["phase"] == "terminal" && rows[4]["state"]["walls"][0]["hps"] == 97 * F1_0 && rows[4]["state"]["players"][0]["shields"] == 76 * F1_0, "terminal snapshot retains final world and inventory changes");
	require(rows[5]["state"].size() == 6 && rows[5]["state"].contains("walls") && rows[5]["state"].contains("players") &&
	            rows[5]["state"]["ai"]["locals"][std::to_string(inactive)]["next_fire"] == 123457,
	        "terminal observation does not consume later world or inactive AI deltas");
	for (int i = 0; i < classic_object_capacity; ++i) {
		const auto key = std::to_string(i);
		auto expected = complete_locals[i];
		if (i == 0) expected["time_player_seen"] = -7 * F1_0 + 1;
		if (i == inactive) expected["next_fire"] = 123457;
		for (int record : { 4, 5 }) {
			const auto &terminal_ai = rows[record]["state"]["ai"];
			const auto &reconstructed = terminal_ai["locals"].contains(key) ? terminal_ai["locals"][key] : terminal_ai["local_default"];
			require(reconstructed == expected, "changing the default slot never changes another slot's reconstructed state");
		}
	}
	std::copy(saved_locals.begin(), saved_locals.end(), Ai_local_info);
	for (int row : { 1, 2, 4, 5 }) {
		const auto &blasts = rows[row]["state"]["exploding_walls"];
		require(blasts["capacity"] == MAX_EXPLODING_WALLS && blasts["slots"].size() == 1 &&
		            blasts["slots"]["9"] == nlohmann::json({ 0, 4, F1_0 / 2 + (row >= 4) }),
		        "world boundaries and deltas retain active wall-blast slot and exact lifetime");
		const auto &selection = rows[row]["state"]["weapons"];
		require(selection["PrimaryWeaponPickedUp"] == (row < 4 ? 1 : 0) &&
		            selection["SecondaryWeaponPickedUp"] == (row >= 4 ? 1 : 0) &&
		            selection["delayed_primary_autoselect_weapon_index"] == (row < 4 ? 16 : -1) &&
		            selection["delayed_secondary_autoselect_weapon_index"] == (row < 4 ? 4 : -1),
		        "world boundaries and deltas retain pending native selection and both pickup latches");
	}
	PrimaryWeaponPickedUp = saved_selection[0];
	SecondaryWeaponPickedUp = saved_selection[1];
	delayed_primary_autoselect_weapon_index = saved_selection[2];
	delayed_secondary_autoselect_weapon_index = saved_selection[3];
	std::copy(saved_blasts.begin(), saved_blasts.end(), expl_wall_list);
	Point_segs[MAX_POINT_SEGS - 1] = saved_point;
	Awareness_events[MAX_AWARENESS_EVENTS - 1] = saved_awareness;
	collide_set_collision_delay_last_play_time(saved_collision_clock);
	game_set_fusion_next_sound_time(saved_fusion_clock);
	fuelcen_set_last_sound_time(saved_refuel_clock);
	PHYSFS_delete(path);
}

static void test_cadence_saved_record()
{
	const cadence_runtime_state original = { game_get_fusion_next_sound_time(), fuelcen_get_last_sound_time(), collide_get_collision_delay_last_play_time() };
	const fix64 epoch = (1LL << 40) + 123;
	const cadence_runtime_state populated = { epoch + F1_0 / 8, -epoch, epoch - F1_0 / 4 };
	cadence_runtime_apply(&populated);
	PHYSFS_file *file = PHYSFS_openWrite("cadence.bin");
	require(file != nullptr, "open real cadence serializer fixture");
	cadence_runtime_write(file, epoch);
	require(PHYSFS_close(file), "finish cadence serializer fixture");
	file = PHYSFS_openRead("cadence.bin");
	bytes data(CADENCE_RUNTIME_DISK_BYTES);
	require(file && PHYSFS_fileLength(file) == CADENCE_RUNTIME_DISK_BYTES &&
	            PHYSFS_readBytes(file, data.data(), data.size()) == static_cast<PHYSFS_sint64>(data.size()) && PHYSFS_close(file),
	        "cadence serializer writes exactly three full-width relative clocks");
	for (const int swap : { 0, 1 }) {
		auto encoded = data;
		if (swap)
			for (size_t offset = 0; offset < encoded.size(); offset += 4) std::reverse(encoded.begin() + offset, encoded.begin() + offset + 4);
		for (const fix64 restored_epoch : { fix64(0), epoch, -epoch }) {
			const cadence_runtime_state expected = { restored_epoch + F1_0 / 8, restored_epoch - 2 * epoch, restored_epoch - F1_0 / 4 };
			for (size_t length = 0; length <= encoded.size(); ++length) {
				write_fixture("cadence-read.bin", bytes(encoded.begin(), encoded.begin() + length));
				cadence_runtime_apply(&original);
				file = PHYSFS_openRead("cadence-read.bin");
				require(file && cadence_runtime_read(file, swap, 1, restored_epoch) == (length == encoded.size()) && PHYSFS_close(file),
				        "cadence restore rejects every truncated record in both byte orders");
				const auto &wanted = length == encoded.size() ? expected : original;
				require(game_get_fusion_next_sound_time() == wanted.fusion && fuelcen_get_last_sound_time() == wanted.refuel &&
				            collide_get_collision_delay_last_play_time() == wanted.collision,
				        "cadence restore rebases all 64 bits atomically without changing clocks on failure");
			}
		}
	}
	cadence_runtime_apply(&original);
}

static void test_fusion_cadence_state()
{
#ifdef DXX_BUILD_DESCENT_II
	Mission mission = {};
	Current_mission = &mission;
	const int profiles[] = { 2, 1, 2 };
#else
	const int profiles[] = { 1 };
#endif
	const fix64 saved_clock = game_get_fusion_next_sound_time(), saved_time = GameTime64;
	const fix saved_frame = FrameTime;
	const auto saved_controls = Controls;
	for (int profile : profiles) {
#ifdef DXX_BUILD_DESCENT_II
		mission.descent_version = profile;
#endif
		for (bool overcharge : { false, true }) {
			fix64 baseline_deadline = 0;
			fix baseline_shields = 0;
			for (int fx_noise : { 0, 37 }) {
				init_test_corridor();
				Game_mode = 0;
				GameTime64 = 10 * F1_0;
				FrameTime = F1_0 / 64;
				Players[0].primary_weapon = FUSION_INDEX;
				Players[0].energy = 100 * F1_0;
				Players[0].shields = 100 * F1_0;
				Players[0].flags = 0;
				Weapon_info[Primary_weapon_to_weapon_info[FUSION_INDEX]].fire_count = 1;
				Fusion_charge = overcharge ? 3 * F1_0 : 0;
				Auto_fire_fusion_cannon_time = 0;
				Controls = {};
				Controls.fire_primary_state = 1;
				Num_awareness_events = 0;
				d_srand(123);
				for (int noise = 0; noise < fx_noise; ++noise)
					d_rand_fx();
				game_set_fusion_next_sound_time(GameTime64);
				const auto sim = d_rand_get_call_count(), fx = d_rand_get_stream_call_count(D_RNG_FX);
				FireLaser();
				require(game_get_fusion_next_sound_time() == GameTime64 && Players[0].shields == 100 * F1_0 &&
				            Num_awareness_events == 0 && sim == d_rand_get_call_count() && fx == d_rand_get_stream_call_count(D_RNG_FX),
				        "Fusion cadence suppresses sound, awareness and overcharge damage at its exact deadline");
				++GameTime64;
				FireLaser();
				require(game_get_fusion_next_sound_time() >= GameTime64 + F1_0 / 8 &&
				            game_get_fusion_next_sound_time() <= GameTime64 + F1_0 / 8 + D_RAND_MAX / 4 &&
				            d_rand_get_call_count() == sim + 2 && d_rand_get_stream_call_count(D_RNG_FX) == fx,
				        "Fusion advances its simulation deadline without consuming effects RNG");
				require(overcharge ? (Players[0].shields < 100 * F1_0 && Num_awareness_events == 0) : (Players[0].shields == 100 * F1_0 && Num_awareness_events == 1),
				        "Fusion's observed clock gates real damage or AI awareness, not only audio");
				if (!fx_noise) {
					baseline_deadline = game_get_fusion_next_sound_time();
					baseline_shields = Players[0].shields;
				} else {
					require(game_get_fusion_next_sound_time() == baseline_deadline && Players[0].shields == baseline_shields,
					        "Effects RNG activity cannot change Fusion awareness or damage cadence");
				}
			}
		}
	}
	Controls = saved_controls;
	FrameTime = saved_frame;
	GameTime64 = saved_time;
	game_set_fusion_next_sound_time(saved_clock);
	Fusion_charge = 0;
	Auto_fire_fusion_cannon_time = 0;
	Global_laser_firing_count = 0;
#ifdef DXX_BUILD_DESCENT_II
	Current_mission = nullptr;
#endif
}

static void test_refueling_sound_cadence()
{
#ifdef DXX_BUILD_DESCENT_II
	Mission mission = {};
	Current_mission = &mission;
	const int profiles[] = { 2, 1, 2 };
#else
	const int profiles[] = { 1 };
#endif
	const fix64 saved_clock = fuelcen_get_last_sound_time(), saved_time = GameTime64;
	const fix saved_frame = FrameTime;
	init_test_corridor();
	Game_mode = 0;
	FrameTime = F1_0 / 64;
#ifdef DXX_BUILD_DESCENT_II
	Segment2s[0].special = SEGMENT_IS_FUELCEN;
#else
	Segments[0].special = SEGMENT_IS_FUELCEN;
#endif
	for (int profile : profiles) {
#ifdef DXX_BUILD_DESCENT_II
		mission.descent_version = profile;
#endif
		for (fix64 start : { static_cast<fix64>(10 * F1_0), (static_cast<fix64>(1) << 40) + 123 }) {
			const fix delay = F1_0 / (profile == 1 ? 3 : 4);
			fuelcen_set_last_sound_time(start);
			const auto sim = d_rand_get_call_count(), fx = d_rand_get_stream_call_count(D_RNG_FX);
			GameTime64 = start + delay;
			require(fuelcen_give_fuel(&Segments[0], F1_0) == fixmul(FrameTime, 25 * F1_0), "refueling retains the original energy rate");
			if (fuelcen_get_last_sound_time() != start)
				std::fprintf(stderr, "Refuel profile=%d elapsed=%d expected clock=%lld actual=%lld\n", profile, delay, static_cast<long long>(start), static_cast<long long>(fuelcen_get_last_sound_time()));
			require(fuelcen_get_last_sound_time() == start, "refueling sound waits through the exact native cadence boundary");
			++GameTime64;
			fuelcen_give_fuel(&Segments[0], F1_0);
			require(fuelcen_get_last_sound_time() == GameTime64, "refueling sound advances immediately beyond its cadence boundary");
			GameTime64 = start - 1;
			fuelcen_give_fuel(&Segments[0], 0);
			require(fuelcen_get_last_sound_time() == start + delay + 1, "full energy does not advance the refueling sound clock");
			fuelcen_give_fuel(&Segments[0], F1_0);
			require(fuelcen_get_last_sound_time() == GameTime64, "refueling restarts its cadence when game time moves backward");
			require(sim == d_rand_get_call_count() && fx == d_rand_get_stream_call_count(D_RNG_FX), "refueling cadence consumes neither RNG stream");
		}
	}
	fuelcen_set_last_sound_time(saved_clock);
	GameTime64 = saved_time;
	FrameTime = saved_frame;
#ifdef DXX_BUILD_DESCENT_II
	Current_mission = nullptr;
#endif
}

static input_demo_state_trace_diag capture_ai_diagnostics(bool reset_history = true)
{
	if (reset_history) input_demo_reset_object_state_diag_history();
	input_demo_state_trace_diag result = {};
	input_demo_capture_object_state_diag(&result);
	input_demo_capture_robot_ai_local_diag(&result);
	return result;
}

static void test_reactor_diagnostic_identity()
{
#ifdef DXX_BUILD_DESCENT_II
	Mission mission = {};
	Current_mission = &mission;
	const int profiles[] = { 2, 1, 2 };
#else
	const int profiles[] = { 1 };
#endif
	for (int profile : profiles) {
#ifdef DXX_BUILD_DESCENT_II
		mission.descent_version = profile;
#else
		(void) profile;
#endif
		init_test_corridor();
		vms_vector point = {};
		const int slot = obj_create(OBJ_CNTRLCEN, 0, 0, &point, &vmd_identity_matrix, F1_0, CT_CNTRLCEN, MT_NONE, RT_POLYOBJ);
		require(slot > 0, "create diagnostic reactor");
		auto &reactor = Objects[slot];
		reactor.rtype.pobj_info.model_num = 8;
		const auto baseline = capture_ai_diagnostics();
		reactor.id = 7;
		const auto changed = capture_ai_diagnostics();
#ifdef DXX_BUILD_DESCENT_II
		const bool selector_matters = true;
#else
		const bool selector_matters = false;
#endif
		require((baseline.live_object_hash != changed.live_object_hash) == selector_matters &&
		            (baseline.object_slot_hashes[0] != changed.object_slot_hashes[0]) == selector_matters &&
		            (baseline.object_focus_slot_hashes[slot] != changed.object_focus_slot_hashes[slot]) == selector_matters &&
		            (baseline.segment_object_list_hash != changed.segment_object_list_hash) == selector_matters &&
		            (baseline.segment_trace_hashes[0] != changed.segment_trace_hashes[0]) == selector_matters,
		        "only native D1 ignores the unused reactor selector in diagnostics");
		require(reactor.id == 7, "diagnostics preserve the raw reactor identity");
		++reactor.rtype.pobj_info.model_num;
		require(capture_ai_diagnostics().live_object_hash != changed.live_object_hash,
		        "reactor model changes remain observable");
		--reactor.rtype.pobj_info.model_num;
		++reactor.shields;
		require(capture_ai_diagnostics().live_object_hash != changed.live_object_hash,
		        "reactor shield changes remain observable");
	}
#ifdef DXX_BUILD_DESCENT_II
	Current_mission = nullptr;
#endif
}

static void test_ai_diagnostic_profiles()
{
#ifdef DXX_BUILD_DESCENT_II
	Mission mission = {};
	Current_mission = &mission;
	const int profiles[] = { 2, 1, 2 };
#else
	const int profiles[] = { 1 };
#endif
	for (int profile : profiles) {
#ifdef DXX_BUILD_DESCENT_II
		mission.descent_version = profile;
#endif
		init_test_corridor();
		Robot_info[0] = {};
		vms_vector point = {};
		const int slot = obj_create(OBJ_ROBOT, 0, 0, &point, &vmd_identity_matrix, F1_0, CT_AI, MT_NONE, RT_NONE);
		require(slot > 0, "create diagnostic robot");
		auto &aip = Objects[slot].ctype.ai_info;
		auto &local = Ai_local_info[slot];
		local = {};
#ifdef DXX_BUILD_DESCENT_II
		auto original_static = aip.d1_saved;
		const auto publish_original_static = [&]() { aip.d1_saved = original_static; };
		auto &original_local = local.d1_saved;
#else
		auto original_static = aip;
		const auto publish_original_static = [&]() { aip = original_static; };
		auto &original_local = local;
#endif
		original_static.follow_path_start_seg = -123;
		original_static.follow_path_end_seg = 456;
		publish_original_static();
		original_local.last_see_time = -234;
		original_local.last_attack_time = 567;
		original_local.wait_time = -890;
		const auto baseline = capture_ai_diagnostics();
		require(baseline.robot_ai_static_trace_follow_starts[0] == (profile == 1 ? -123 : -1) &&
		            baseline.robot_ai_static_trace_follow_ends[0] == (profile == 1 ? 456 : -1),
		        "diagnostics expose original follow fields only for native actors");
		for (int field = 0; field < 2; ++field) {
			const auto before = capture_ai_diagnostics();
			if (field == 0) ++original_static.follow_path_start_seg;
			else ++original_static.follow_path_end_seg;
			publish_original_static();
			const auto changed = capture_ai_diagnostics(false);
			require((changed.robot_ai_static_state_hash != before.robot_ai_static_state_hash) == (profile == 1),
			        "native static hashes include both original follow fields; D2 ignores that extension");
			if (profile == 1)
				require(changed.robot_ai_static_changed_obj == slot &&
				            changed.robot_ai_static_changed_follow_start == original_static.follow_path_start_seg &&
				            changed.robot_ai_static_changed_follow_end == original_static.follow_path_end_seg,
				        "changed-object diagnostics retain signed original follow fields");
		}
		for (int field = 0; field < 3; ++field) {
			const auto before = capture_ai_diagnostics();
			if (field == 0) ++original_local.last_see_time;
			else if (field == 1) ++original_local.last_attack_time;
			else ++original_local.wait_time;
			const auto changed = capture_ai_diagnostics();
			require((changed.robot_ai_local_state_hash != before.robot_ai_local_state_hash) == (profile == 1),
			        "native local hashes include original timing fields; D2 ignores that extension");
		}
#ifdef DXX_BUILD_DESCENT_II
		// Ordinary D2 and optional engine actors retain the original D2 layout
		for (int companion : { 0, 1 }) {
			Robot_info[0].companion = companion;
			const auto before = capture_ai_diagnostics();
			++aip.dying_sound_playing;
			++local.next_action_time;
			const auto after = capture_ai_diagnostics();
			const bool engine_actor = profile == 2 || companion;
			require((after.robot_ai_static_state_hash != before.robot_ai_static_state_hash) == engine_actor &&
			            (after.robot_ai_local_state_hash != before.robot_ai_local_state_hash) == engine_actor,
			        "D2 and companion diagnostics retain D2-only AI fields");
		}
		Robot_info[0].companion = 0;
#endif
	}
#ifdef DXX_BUILD_DESCENT_II
	Current_mission = nullptr;
#endif
}

static short native_trigger_flags(int index)
{
#ifdef DXX_BUILD_DESCENT_II
	short flags;
	require(d1_in_d2_trigger_source_flags(&Triggers[index], &flags), "retain native trigger identity");
	return flags;
#else
	return Triggers[index].flags;
#endif
}

// Copy packed scalar fields by value before forwarding them to JSON constructors
static nlohmann::json snapshot_native_triggers()
{
	auto result = nlohmann::json::array();
	for (int i = 0; i < Num_triggers; ++i) {
		auto links = nlohmann::json::array();
		std::vector<short> segments(MAX_WALLS_PER_LINK), sides(MAX_WALLS_PER_LINK);
		for (int j = 0; j < MAX_WALLS_PER_LINK; ++j) {
			segments[j] = Triggers[i].seg[j];
			sides[j] = Triggers[i].side[j];
		}
		for (int j = 0; j < Triggers[i].num_links; ++j) links.push_back({ +Triggers[i].seg[j], +Triggers[i].side[j] });
#ifdef DXX_BUILD_DESCENT_II
		const auto &original = Triggers[i].d1_saved;
#else
		const auto &original = Triggers[i];
#endif
		result.push_back({ { "type", static_cast<int>(original.type) }, { "link_num", static_cast<int>(original.link_num) }, { "flags", native_trigger_flags(i) }, { "value", +Triggers[i].value }, { "time", +Triggers[i].time }, { "links", links }, { "segments", segments }, { "sides", sides } });
	}
	return result;
}

static void test_trigger_exit_queries()
{
	init_test_corridor();
	Game_mode = 0;
	Num_walls = Num_triggers = 1;
	Walls[0] = {};
	Walls[0].segnum = 0;
	Walls[0].sidenum = 4;
	Walls[0].trigger = 0;
	Segments[0].sides[4].wall_num = 0;
#ifdef DXX_BUILD_DESCENT_II
	const int saved_routing = guidebot_routing_mode();
#endif
	for (const short exits : { 0, TRIGGER_EXIT, TRIGGER_SECRET_EXIT, TRIGGER_EXIT | TRIGGER_SECRET_EXIT }) {
		install_native_trigger(0, exits | TRIGGER_CONTROL_DOORS | TRIGGER_ONE_SHOT);
		require(trigger_exit_flags(0) == exits, "native exit queries retain both compound actions with source ON clear");
		require(!trigger_exit_flags(-1) && !trigger_exit_flags(Num_triggers) && !trigger_exit_flags(MAX_TRIGGERS),
		        "invalid trigger references never identify an exit");
#ifdef DXX_BUILD_DESCENT_II
		guidebot_routing_restore_mode(GUIDEBOT_ROUTING_ENHANCED);
		require(find_exit_segment() == ((exits & TRIGGER_EXIT) ? 0 : -1),
		        "enhanced Guide-Bot finds the normal exit even when its native record also contains a secret exit");
		guidebot_routing_restore_mode(GUIDEBOT_ROUTING_ORIGINAL);
		require(find_exit_segment() == -1, "original Guide-Bot retains its external-endpoint destination policy");
		Segments[1].children[0] = -2;
		require(find_exit_segment() == 1, "original Guide-Bot still selects an external exit endpoint");
		Segments[1].children[0] = -1;
#endif
	}
#ifdef DXX_BUILD_DESCENT_II
	guidebot_routing_restore_mode(GUIDEBOT_ROUTING_ENHANCED);
	for (int type = 0; type < NUM_TRIGGER_TYPES; ++type) {
		Triggers[0] = {};
		Triggers[0].type = type;
		Triggers[0].flags = TF_DISABLED | TF_ONE_SHOT;
		const int expected = type == TT_EXIT ? TRIGGER_EXIT : type == TT_SECRET_EXIT ? TRIGGER_SECRET_EXIT
		                                                                             : 0;
		require(trigger_exit_flags(0) == expected, "ordinary D2 exit queries retain type semantics independently of admission flags");
		int types[LEVEL_METADATA_MAX_TRIGGER_ACTIONS] = {};
		require(trigger_navigation_action_types(0, types) == 1 && types[0] == type,
		        "ordinary D2 metadata retains exactly its stored action");
		require(trigger_navigation_primary_type(0) == type, "ordinary D2 wall contacts preserve the stored action");
		require(trigger_navigation_flags(0) == Triggers[0].flags, "ordinary D2 routing preserves one-shot and disabled admission flags");
		require(find_exit_segment() == (type == TT_EXIT ? 0 : -1), "ordinary D2 Guide-Bot destinations retain normal-exit semantics");
	}
	guidebot_routing_restore_mode(saved_routing);
#endif
	for (int flags = 0; flags < 1024; ++flags) {
		install_native_trigger(0, static_cast<short>(flags));
		int types[LEVEL_METADATA_MAX_TRIGGER_ACTIONS] = {};
		const int count = trigger_navigation_action_types(0, types);
#ifdef DXX_BUILD_DESCENT_II
		require(!(trigger_navigation_flags(0) & TF_ONE_SHOT), "imported routing admits repeated native one-shot crossings");
#else
		require(!(trigger_navigation_flags(0) & TRIGGER_ONE_SHOT), "native routing admits repeated native one-shot crossings");
#endif
		std::vector<int> expected;
#ifdef DXX_BUILD_DESCENT_II
		if (flags & TRIGGER_EXIT) expected.push_back(TT_EXIT);
		if (flags & TRIGGER_SECRET_EXIT) expected.push_back(TT_SECRET_EXIT);
		if (flags & TRIGGER_CONTROL_DOORS) expected.push_back(TRIGGER_NAVIGATION_TOGGLE_DOOR);
		if (flags & TRIGGER_ILLUSION_ON) expected.push_back(TT_ILLUSION_ON);
		if (flags & TRIGGER_ILLUSION_OFF) expected.push_back(TT_ILLUSION_OFF);
#else
		for (const int action : { TRIGGER_EXIT, TRIGGER_SECRET_EXIT, TRIGGER_CONTROL_DOORS, TRIGGER_ILLUSION_ON, TRIGGER_ILLUSION_OFF })
			if (flags & action) expected.push_back(action);
#endif
		require(std::vector<int>(types, types + count) == expected, "metadata retains all native navigation actions in engine execution order");
		int primary = expected.empty() ? -1 : expected.front();
#ifdef DXX_BUILD_DESCENT_II
		if ((flags & ~(TRIGGER_ON | TRIGGER_ONE_SHOT)) == TRIGGER_MATCEN)
			primary = TT_MATCEN;
#endif
		require(trigger_navigation_primary_type(0) == primary, "only pure imported robot generators supply a non-navigation contact");
		const bool opener = !(flags & (TRIGGER_EXIT | TRIGGER_SECRET_EXIT)) &&
		                    ((flags & TRIGGER_ILLUSION_OFF) || (!(flags & TRIGGER_ILLUSION_ON) && (flags & TRIGGER_CONTROL_DOORS)));
		require((trigger_navigation_opens_links(0) != 0) == opener, "metadata openers honor final compound wall effect and terminal exits");
	}
	for (const short exits : { TRIGGER_EXIT, TRIGGER_SECRET_EXIT, TRIGGER_EXIT | TRIGGER_SECRET_EXIT }) {
		install_native_trigger(0, exits | TRIGGER_CONTROL_DOORS);
		const auto metadata = flyout_metadata::collect(1, nullptr);
		require(metadata["exit_trigger"] == ((exits & TRIGGER_EXIT) ? "present" : "absent"),
		        "published flyout metadata retains a normal exit inside compound native triggers");
	}
	Num_triggers = Num_walls = 0;
}

static void test_native_triggers()
{
#ifdef DXX_BUILD_DESCENT_II
	Mission mission = {};
	mission.descent_version = 1;
	Current_mission = &mission;
#endif
	Game_mode = 0;
	Newdemo_state = ND_STATE_NORMAL;
	GameArg.SndNoSound = 1;
	Player_num = 0;
	Players[0].objnum = 0;
	const short choices[] = { TRIGGER_SHIELD_DAMAGE, TRIGGER_ENERGY_DRAIN, TRIGGER_ILLUSION_ON,
		                      TRIGGER_ILLUSION_OFF, TRIGGER_ON, TRIGGER_ONE_SHOT };
	for (int mask = 0; mask < 64; ++mask) {
		init_test_corridor();
		Num_walls = 2;
		Num_triggers = 2;
		for (int w = 0; w < 2; ++w) {
			Walls[w] = {};
			Walls[w].segnum = w;
			Walls[w].sidenum = w ? 5 : 4;
			Walls[w].type = WALL_ILLUSION;
			Walls[w].trigger = w;
			Segments[w].sides[w ? 5 : 4].wall_num = w;
		}
		short flags = 0;
		for (int bit = 0; bit < 6; ++bit)
			if (mask & (1 << bit)) flags |= choices[bit];
		install_native_trigger(0, flags);
		install_native_trigger(1, TRIGGER_ON);
		Players[0].shields = Players[0].energy = 100 * F1_0;
		for (int repeat = 1; repeat <= 3; ++repeat) {
			check_trigger(&Segments[0], 4, 0, 0);
			require(Players[0].shields == (100 - ((flags & TRIGGER_SHIELD_DAMAGE) ? 3 * repeat : 0)) * F1_0,
			        "native crossing applies shield action repeatedly even when source ON is clear");
			require(Players[0].energy == (100 - ((flags & TRIGGER_ENERGY_DRAIN) ? 3 * repeat : 0)) * F1_0,
			        "compound native crossing also applies energy action");
			require((Walls[0].flags & WALL_ILLUSION_OFF) == ((flags & TRIGGER_ILLUSION_OFF) ? WALL_ILLUSION_OFF : 0) &&
			            Walls[0].flags == Walls[1].flags,
			        "native illusion actions affect both sides in source order");
			require(native_trigger_flags(0) == (flags & ((flags & TRIGGER_ONE_SHOT) ? ~TRIGGER_ON : ~0)),
			        "one-shot crossing retains actions and clears only native ON");
			require(native_trigger_flags(1) == ((flags & TRIGGER_ONE_SHOT) ? 0 : TRIGGER_ON),
			        "one-shot crossing clears paired trigger state");
		}
		const fix shields = Players[0].shields, energy = Players[0].energy;
		require(check_trigger_sub(0, 1, 0) == 0, "remote activation handles linked actions");
		require(Players[0].shields == shields && Players[0].energy == energy, "remote activation does not damage local ship");
		Newdemo_state = ND_STATE_PLAYBACK;
		check_trigger(&Segments[0], 4, 0, 0);
		require(Players[0].shields == shields && Players[0].energy == energy, "playback crossings do not replay native damage");
		Newdemo_state = ND_STATE_NORMAL;
	}
#ifdef DXX_BUILD_DESCENT_II
	install_native_trigger(0, TRIGGER_SHIELD_DAMAGE | TRIGGER_ILLUSION_OFF);
	Segments[0].children[4] = -1;
	const fix shields = Players[0].shields;
	require(check_trigger_sub(0, 0, 0) == 1 && Players[0].shields == shields, "malformed illusion pair rejects before mutation");
	Current_mission = nullptr;
#endif
	Num_triggers = Num_walls = 0;
}

#ifdef DXX_BUILD_DESCENT_II
static void test_native_trigger_serialization()
{
	static_assert(TRIGGER_DISK_SIZE == 52, "core D2 trigger disk record must stay unchanged");
	static_assert(sizeof(trigger) == TRIGGER_DISK_SIZE + 2, "original trigger bytes are runtime-only storage");
	Num_triggers = 1;
	for (const int version : { 29, 30, 31 }) {
		PHYSFS_file *file = PHYSFS_openWrite("triggers.bin");
		require(file != nullptr, "open trigger round-trip output");
		for (int flags = 0; flags < 1024; ++flags) {
			install_native_trigger(0, flags);
			Triggers[0].d1_saved.link_num = static_cast<sbyte>(flags % 256 - 128);
			trigger_write(&Triggers[0], version, file);
		}
		PHYSFS_close(file);
		file = PHYSFS_openRead("triggers.bin");
		for (int flags = 0; flags < 1024; ++flags) {
			if (version == 31)
				trigger_read(&Triggers[0], file);
			else {
				v29_trigger source = {};
				if (version == 29) v29_trigger_read(&source, file);
				else {
					v30_trigger old;
					v30_trigger_read(&old, file);
					source.flags = old.flags;
					source.num_links = old.num_links;
					source.value = old.value;
					source.time = old.time;
					std::memcpy(source.seg, old.seg, sizeof(source.seg));
					std::memcpy(source.side, old.side, sizeof(source.side));
				}
				require(d1_in_d2_decode_trigger(&Triggers[0], &source, 1), "decode written native flags");
			}
			require(native_trigger_flags(0) == flags && Triggers[0].value == 3 * F1_0 &&
			            Triggers[0].time == 9 * F1_0 && Triggers[0].num_links == 1 && Triggers[0].side[0] == 4,
			        "all native flag combinations and linked state survive trigger serialization");
			require(trigger_exit_flags(0) == (flags & (TRIGGER_EXIT | TRIGGER_SECRET_EXIT)),
			        "runtime exit queries use compound actions restored from every supported trigger record layout");
			require(Triggers[0].d1_saved.type == 0 && Triggers[0].d1_saved.link_num == (version == 29 ? flags % 256 - 128 : 0),
			        "legacy D1 output retains signed link bytes; newer core-only records clear unavailable source bytes");
		}
		PHYSFS_close(file);
	}
	PHYSFS_delete("triggers.bin");
	v29_trigger source = {};
	source.flags = TRIGGER_CONTROL_DOORS;
	source.type = -127;
	source.link_num = 126;
	require(d1_in_d2_decode_trigger(&Triggers[0], &source, 1) && Triggers[0].d1_saved.type == -127 && Triggers[0].d1_saved.link_num == 126,
	        "native decoding retains both signed source bytes instead of its representative D2 type");
	const trigger before = Triggers[0];
	for (const int count : { -1, 11, 256, 257, 32767 }) {
		source.num_links = count;
		require(!d1_in_d2_decode_trigger(&Triggers[0], &source, 1) &&
		            std::memcmp(&before, &Triggers[0], sizeof(before)) == 0,
		        "reject wide invalid link counts without truncation or publication");
	}
	source.num_links = 0;
	source.flags = TRIGGER_UNLOCK_DOORS;
	require(!d1_in_d2_decode_trigger(&Triggers[0], &source, 1), "D2 extension is not a native D1 action");
	require(d1_in_d2_decode_trigger(&Triggers[0], &source, 0) && Triggers[0].type == TT_UNLOCK_DOOR,
	        "explicit old D2 adapter retains D2 extension action");
	require(Triggers[0].d1_saved.type == 0 && Triggers[0].d1_saved.link_num == 0,
	        "ordinary D2 trigger replacement clears source storage");
	short flags;
	require(!d1_in_d2_trigger_source_flags(&Triggers[0], &flags), "old D2 conversion is not marked native");
	Triggers[0].flags |= TF_DISABLED;
	Num_triggers = 1;
	require(check_trigger_sub(0, 0, 0) == 1, "ordinary D2 disabled gate is unchanged");
	const int saved_highest_segment = Highest_segment_index;
	Highest_segment_index = 2;
	source.flags = 0x1500;
	require(d1_in_d2_decode_level_trigger(&Triggers[0], &source) && native_trigger_flags(0) == TRIGGER_SECRET_EXIT,
	        "Orion level trigger ignores nonnative editor flag bits");
	source.flags = 0;
	for (const int count : { -1, -256, 1280 }) {
		source.num_links = count;
		require(d1_in_d2_decode_level_trigger(&Triggers[0], &source) && Triggers[0].num_links == 0,
		        "Orion inert trigger tolerates an unused invalid link count");
	}
	source.flags = TRIGGER_CONTROL_DOORS;
	require(!d1_in_d2_decode_level_trigger(&Triggers[0], &source), "active links still require a bounded count");
	for (const int count : { 257, 258, 260 }) {
		source.num_links = count;
		require(d1_in_d2_decode_level_trigger(&Triggers[0], &source) && Triggers[0].num_links == count % 256,
		        "Orion variants retain bounded legacy byte counts despite editor high-byte garbage");
	}
	source.flags = TRIGGER_MATCEN;
	source.num_links = 4;
	source.seg[0] = 1;
	source.seg[1] = -1;
	source.seg[2] = 3;
	source.seg[3] = 2;
	source.side[0] = source.side[1] = source.side[2] = source.side[3] = 0;
	require(d1_in_d2_decode_level_trigger(&Triggers[0], &source) && Triggers[0].num_links == 2 &&
	            Triggers[0].seg[0] == 1 && Triggers[0].seg[1] == 2,
	        "Descend Again malformed matcen links retain the valid linked centers");
	Highest_segment_index = saved_highest_segment;
	const int saved_num_vclips = Num_vclips;
	const vclip saved_clip = Vclip[1];
	Num_vclips = 2;
	Vclip[1].num_frames = 2;
	Vclip[1].frame_time = F1_0;
	object powerup = {};
	powerup.type = OBJ_POWERUP;
	powerup.render_type = RT_POWERUP;
	powerup.rtype.vclip_info.vclip_num = 1;
	d1_in_d2_fixup_level_object(&powerup, 1);
	require(powerup.rtype.vclip_info.vclip_num == 1, "retain valid custom D1 object animations");
	for (const int clip : { -1, 2, 81, VCLIP_MAXNUM }) {
		powerup.rtype.vclip_info.vclip_num = clip;
		d1_in_d2_fixup_level_object(&powerup, 1);
		require(powerup.rtype.vclip_info.vclip_num == 0, "unavailable D1 object clips use the native fallback");
	}
	Vclip[1].frame_time = 0;
	powerup.rtype.vclip_info.vclip_num = 1;
	d1_in_d2_fixup_level_object(&powerup, 1);
	require(powerup.rtype.vclip_info.vclip_num == 0, "zero-duration D1 object clips cannot enter animation loops");
	powerup.rtype.vclip_info.vclip_num = 81;
	d1_in_d2_fixup_level_object(&powerup, 2);
	require(powerup.rtype.vclip_info.vclip_num == 81, "D1 fallback does not remap D2 level clips");
	Num_vclips = saved_num_vclips;
	Vclip[1] = saved_clip;
	Num_triggers = 0;
}
#endif

// The same movement must reach the exit when a slow frame crosses its whole cell
static void test_endlevel_flythrough()
{
	const fix saved_frame_time = FrameTime;
	for (const bool bend : { false, true })
		for (const int actor : { 0, 1 })
			for (const fix frame_time : { F1_0 / 60, F1_0 / 2, F1_0 }) {
				init_test_corridor();
				const int exit = bend ? 2 : 1;
				if (bend) {
					// Third cell turns down Y through the second cell's side 0
					Highest_segment_index = 2;
					Num_segments = 3;
					Highest_vertex_index = 15;
					Num_vertices = 16;
					Vertices[12] = { 10 * F1_0, -30 * F1_0, 10 * F1_0 };
					Vertices[13] = { -10 * F1_0, -30 * F1_0, 10 * F1_0 };
					Vertices[14] = { 10 * F1_0, -30 * F1_0, 30 * F1_0 };
					Vertices[15] = { -10 * F1_0, -30 * F1_0, 30 * F1_0 };
					Segments[2] = Segments[1];
					const int vertices[] = { 7, 6, 12, 13, 11, 10, 14, 15 };
					for (int v = 0; v < 8; ++v) Segments[2].verts[v] = vertices[v];
					for (auto &child : Segments[2].children) child = -1;
					Segments[1].children[0] = 2;
					Segments[2].children[2] = 1;
					Segments[2].children[0] = -2;
					validate_segment_all();
					init_objects();
				} else
					Segments[1].children[4] = -2;
				object &ship = Objects[0];
				ship.pos = { 0, 0, 0 };
				ship.last_pos = { 0, 0, -F1_0 };
				ship.orient = vmd_identity_matrix;
				start_endlevel_flythrough(actor, &ship, actor ? 125 * F1_0 / 2 : 50 * F1_0);
				FrameTime = frame_time;
				do_endlevel_flythrough(actor);
				for (int frame = 0; frame < 120 && ship.segnum != exit; ++frame)
					do_endlevel_flythrough(actor);
				require(ship.segnum == exit, "player/camera flyout follows bends and reaches the exit even when a frame ends outside the mine");
			}
	FrameTime = saved_frame_time;
}

#if defined(DXX_BUILD_DESCENT_II) && defined(NETWORK) && !defined(DXX_MATCEN_CAPTURE_ONLY_MAIN)
static void test_afterburner_sound_message()
{
	const int saved_mode = Game_mode, saved_player = Player_num;
	Game_mode = GM_NORMAL; // Build the message without sending it
	Player_num = 2;
	ubyte saved[7];
	std::memcpy(saved, multibuf, sizeof(saved));
	std::memset(multibuf, 0x5a, sizeof(saved));
	multi_send_sound_function(3, SOUND_AFTERBURNER_IGNITE);
	const ubyte expected[] = { MULTI_SOUND_FUNCTION, 2, 3, SOUND_AFTERBURNER_IGNITE, 0x5a, 0x5a, 0x5a };
	require(!std::memcmp(multibuf, expected, sizeof(expected)), "afterburner sound uses exactly four bytes");
	std::memcpy(multibuf, saved, sizeof(saved));
	Player_num = saved_player;
	Game_mode = saved_mode;
}
#endif

// Exercise the real cinematic movement independently of gameplay objects/time
static void test_multiplayer_endlevel_tracks()
{
	const int saved_mode = Game_mode, saved_players = N_players, saved_player = Player_num;
	const auto saved_time = GameTime64;
	init_test_corridor();
	Segments[1].children[4] = -2;
	for (int v = 8; v < 12; ++v) Vertices[v].z = 300 * F1_0;
	validate_segment_all();
	exit_segnum = 1;
	mine_side_exit_point = { 0, 0, 300 * F1_0 };
	mine_exit_orient = vmd_identity_matrix;
	Game_mode = GM_MULTI | GM_MULTI_COOP;
	N_players = 4;
	Player_num = 0;
	Netgame.max_numobservers = 0;
	ConsoleObject = &Objects[0];
	ConsoleObject->pos = { 0, 0, 0 };
	ConsoleObject->last_pos = { 0, 0, -F1_0 };
	ConsoleObject->orient = vmd_identity_matrix;
	for (int p = 0; p < N_players; ++p) Players[p].connected = CONNECT_ESCAPE_TUNNEL;
	const object original = *ConsoleObject;
	const int objects = Highest_object_index;
	const auto sim_draws = d_rand_get_call_count();
	endlevel_multi_reset();
	endlevel_multi_begin();
	endlevel_multi_note_exit(1, 2000);
	endlevel_multi_note_exit(2, 1000);
	endlevel_multi_frame();
	endlevel_multi_actor_state ahead, behind, absent;
	endlevel_multi_get_actor(1, &ahead);
	endlevel_multi_get_actor(2, &behind);
	endlevel_multi_get_actor(3, &absent);
	require(ahead.active && behind.active && !ahead.outside && !behind.outside,
	        "staggered peers follow a long tunnel before emerging");
	require(abs(ahead.position.z - behind.position.z - 50 * F1_0) < 2 * F1_0,
	        "a one-second exit gap separates ships by 50 tunnel units");
	require(!absent.active && absent.age_ms == UINT32_MAX,
	        "a player still in the mine has no cinematic ship");
	const auto age = ahead.age_ms;
	endlevel_multi_note_exit(1, 0);
	require(endlevel_multi_exit_age(1) >= age, "duplicate exit notifications never restart a ship");
	endlevel_multi_note_exit(1, 8000);
	endlevel_multi_frame();
	endlevel_multi_get_actor(1, &ahead);
	require(ahead.active && ahead.outside && ahead.position.z > mine_side_exit_point.z,
	        "late status catches an already-exited peer up to the exterior");
	endlevel_multi_note_exit(1, 20000);
	endlevel_multi_note_exit(3, 0);
	endlevel_multi_frame();
	endlevel_multi_get_actor(1, &ahead);
	endlevel_multi_get_actor(3, &absent);
	require(ahead.finished && !ahead.active && absent.active && !absent.outside,
	        "a twenty-second gap retires the first ship while the late ship enters the tunnel");
	require(!std::memcmp(&original, ConsoleObject, sizeof(original)) && objects == Highest_object_index &&
	            GameTime64 == saved_time && sim_draws == d_rand_get_call_count(),
	        "remote flyouts leave gameplay objects, clock and SIM RNG untouched");
	Players[3].connected = CONNECT_DISCONNECTED;
	endlevel_multi_frame();
	endlevel_multi_get_actor(3, &absent);
	require(!absent.active, "disconnected peers leave the cinematic roster");
	Players[3].connected = CONNECT_FOUND_SECRET;
	endlevel_multi_frame();
	endlevel_multi_get_actor(3, &absent);
	require(!absent.active, "secret exits do not appear at the normal mine opening");
	endlevel_multi_end();
	endlevel_multi_get_actor(2, &behind);
	require(!behind.active && behind.age_ms != UINT32_MAX, "scene teardown preserves exit timing for waiting peers");
	endlevel_multi_reset();
	endlevel_multi_get_actor(3, &absent);
	require(!absent.active && absent.age_ms == UINT32_MAX, "new worlds clear all flyout actors and exit clocks");
	Game_mode = saved_mode;
	N_players = saved_players;
	Player_num = saved_player;
}

// Compare actual target acquisition and retention against the native D1 engine
static void test_robot_initialization()
{
	const auto old_time = GameTime64;
	GameTime64 = 7 * F1_0;
#ifdef DXX_BUILD_DESCENT_II
	Mission mission = {};
	Current_mission = &mission;
	const int profiles[] = { 2, 1, 2 };
#else
	const int profiles[] = { 1 };
#endif
	for (const int profile : profiles) {
#ifdef DXX_BUILD_DESCENT_II
		mission.descent_version = profile;
#endif
		for (int behavior : { 0, 0x80, 0x81, 0x82, 0x83, 0x84, 0x85, -1 }) {
			for (const int attack : { 0, 1 }) {
				object &robot = Objects[0];
				std::memset(&robot, 0, sizeof(robot));
				robot.type = OBJ_ROBOT;
				robot.ctype.ai_info.behavior = 0x86; // valid D2 behavior, outside native D1's range
				robot.ctype.ai_info.hide_segment = 4;
				robot.ctype.ai_info.hide_index = 19;
				robot.mtype.phys_info.velocity.x = F1_0;
				robot_info &info = Robot_info[0];
				std::memset(&info, 0, sizeof(info));
				info.attack_type = attack;
				info.cloak_type = RI_CLOAKED_ALWAYS;
				const auto rng_before = d_rand_get_call_count();
				init_ai_object(0, behavior, 9);
				const ai_static &state = robot.ctype.ai_info;
				const ai_local &local = Ai_local_info[0];
				const int effective = behavior == 0 ? 0x81 : behavior;
				int expected_mode = AIM_STILL;
				if (effective == 0x81) expected_mode = AIM_CHASE_OBJECT;
				if (effective == 0x82) expected_mode = 5; // native D1 hide / D2 behind
				if (effective == 0x83) expected_mode = AIM_RUN_FROM_OBJECT;
				if (effective == 0x84 && profile == 1) expected_mode = AIM_FOLLOW_PATH;
				int expected_behavior = effective == -1 ? (profile == 1 ? 0x81 : 0x86) : effective;
				if (attack && profile == 2) {
					expected_behavior = AIB_NORMAL;
					expected_mode = AIM_CHASE_OBJECT;
				}
				require(state.behavior == expected_behavior && local.mode == expected_mode,
				        "robot initialization interprets source behavior codes and attack policy in the active game");
				const bool path = effective == 0x83 || effective == 0x84 || effective == 0x85 || (profile == 1 && effective == 0x82);
				require(state.hide_segment == (path ? 9 : 4) && state.hide_index == (path ? -1 : 19) && local.goal_segment == (path ? 9 : 0),
				        "robot initialization installs native path goals for hide, follow, station and run-from behavior");
				require(state.GOAL_STATE == AIS_SRCH && state.CURRENT_STATE == AIS_REST && state.CLOAKED && state.REMOTE_OWNER == -1 && state.danger_laser_num == -1,
				        "owned behavior initialization retains shared cloak, state and ownership setup");
				require(local.time_player_seen == GameTime64 && local.next_misc_sound_time == GameTime64 && !robot.mtype.phys_info.velocity.x &&
				            (robot.mtype.phys_info.flags & (PF_BOUNCE | PF_TURNROLL)) == (PF_BOUNCE | PF_TURNROLL) && rng_before == d_rand_get_call_count(),
				        "initialization preserves shared clocks and physics without consuming RNG");
			}
		}
#ifdef DXX_BUILD_DESCENT_II
		Robot_info[0].attack_type = 0;
		Robot_info[0].companion = 1;
		init_ai_object(0, AIB_NORMAL, 9);
		require(Ai_local_info[0].mode == AIM_GOTO_PLAYER, "optional companion retains D2 initialization in either content profile");
		Robot_info[0].companion = 0;
#endif
	}
#ifdef DXX_BUILD_DESCENT_II
	Current_mission = nullptr;
#endif
	GameTime64 = old_time;
}

static void test_d1_follow_path_frame()
{
	const int old_model_count = N_polygon_models;
#ifdef DXX_BUILD_DESCENT_II
	Mission mission = {};
	Current_mission = &mission;
	const int profiles[] = { 1, 2, 1 };
#else
	const int profiles[] = { 1 };
#endif
	for (const int profile : profiles) {
#ifdef DXX_BUILD_DESCENT_II
		mission.descent_version = profile;
#endif
		const fix old_frame = FrameTime;
		FrameTime = F1_0 / 64;
		Game_mode = 0;
		GameArg.SndNoSound = 1;
		init_test_corridor();
		init_objects();
		Player_num = 0;
		Players[0].objnum = 0;
		Players[0].flags = 0;
		ConsoleObject = &Objects[0];
		ConsoleObject->orient = vmd_identity_matrix;
		ConsoleObject->pos = { 0, 0, 0 };
		robot_info &info = Robot_info[0];
		std::memset(&info, 0, sizeof(info));
		info.always_0xabcd = 0xabcd;
#ifdef DXX_BUILD_DESCENT_II
		info.weapon_type2 = -1;
#endif
		for (int i = 0; i < NDL; ++i) {
			info.turn_time[i] = F1_0;
			info.max_speed[i] = 10 * F1_0;
			info.field_of_view[i] = -F1_0;
		}
		N_robot_types = 1;
		vms_vector origin = { 0, 0, 20 * F1_0 };
		const int objnum = obj_create(OBJ_ROBOT, 0, 1, &origin, &vmd_identity_matrix, F1_0, CT_AI, MT_PHYSICS, RT_NONE);
		require(objnum > 0, "create a real robot for the native follow-path frame");
		object &robot = Objects[objnum];
		init_ai_object(objnum, 0x84, 0);
		robot.ctype.ai_info.hide_index = 0;
		robot.ctype.ai_info.path_length = 2;
		robot.ctype.ai_info.cur_path_index = 0;
		robot.ctype.ai_info.PATH_DIR = 1;
		Point_segs[0].segnum = 1;
		Point_segs[0].point = origin;
		Point_segs[1].segnum = 0;
		Point_segs[1].point = ConsoleObject->pos;
		Point_segs_free_ptr = Point_segs + 2;
		Ai_local_info[objnum].previous_visibility = 1;
		Ai_local_info[objnum].next_fire = 10 * F1_0;
		do_ai_frame(&robot);
		if (profile == 1) {
			require(robot.ctype.ai_info.behavior == 0x84 && Ai_local_info[objnum].mode == AIM_FOLLOW_PATH && robot.ctype.ai_info.cur_path_index == 1,
			        "native follow-path behavior reaches the path follower without entering D2 sniper logic");
			require(robot.mtype.phys_info.velocity.z < 0, "native follow-path frame moves toward the next segment");
		}
#ifdef DXX_BUILD_DESCENT_II
		else
			require(robot.ctype.ai_info.behavior == AIB_SNIPE && Ai_local_info[objnum].mode >= AIM_SNIPE_ATTACK && Ai_local_info[objnum].mode <= AIM_SNIPE_WAIT,
			        "D2 content retains its sniper phase for the same serialized behavior code");
#endif
		// Exercise the factory's public creation path, including its final mode assignment
		init_test_corridor(8);
		Point_segs_free_ptr = Point_segs;
		N_robot_types = 11;
		N_polygon_models = 1;
		Polygon_models[0].rad = F1_0;
		Robot_info[10] = info;
		const int old_level_robots = Players[Player_num].num_robots_level;
		const int old_total_robots = Players[Player_num].num_robots_total;
		const int old_objects = Highest_object_index;
		const auto old_rng_calls = d_rand_get_call_count();
		for (const int id : { -1, N_robot_types, 30, MAX_ROBOT_TYPES })
			require(create_morph_robot(&Segments[1], &origin, id) == nullptr,
			        "unavailable factory robots are safely skipped in native D1, imported D1 and D2");
		for (const int model : { -1, N_polygon_models }) {
			Robot_info[0].model_num = model;
			require(create_morph_robot(&Segments[1], &origin, 0) == nullptr,
			        "factory rejects unavailable models before indexing model storage");
		}
		Robot_info[0].model_num = 0;
		require(Players[Player_num].num_robots_level == old_level_robots &&
		            Players[Player_num].num_robots_total == old_total_robots &&
		            Highest_object_index == old_objects && d_rand_get_call_count() == old_rng_calls,
		        "rejected factory creation does not allocate robots, change kill totals or consume RNG");
#ifdef DXX_BUILD_DESCENT_II
		const int old_centers = Num_robot_centers;
		const auto old_center = RobotCenters[0];
		Num_robot_centers = 1;
		RobotCenters[0].robot_flags[0] = (1u << 30) | 1u;
		RobotCenters[0].robot_flags[1] = 0;
		require(d1_in_d2_initialize_level_ambience() == (profile == 1),
		        "a mixed valid/unavailable factory mask does not reject an imported D1 level");
		require(RobotCenters[0].robot_flags[0] == ((1u << 30) | 1u),
		        "level initialization preserves authored robot choices and their selection weights");
		RobotCenters[0] = old_center;
		Num_robot_centers = old_centers;
#endif
		for (const int id : { 0, 10 }) {
#ifdef DXX_BUILD_DESCENT_II
			Robot_info[id].behavior = id == 10 ? AIB_RUN_FROM : AIB_NORMAL;
#endif
			object *spawned = create_morph_robot(&Segments[1], &origin, id);
			require(spawned && spawned->ctype.ai_info.path_length > 1, "factory spawn constructs a usable exit path");
			const int expected_mode = id == 10 ? AIM_RUN_FROM_OBJECT : profile == 1 ? AIM_FOLLOW_PATH
			                                                                        : AIM_CHASE_OBJECT;
			require(Ai_local_info[spawned - Objects].mode == expected_mode,
			        "native factory robots retain their exit path mode while D2 retains behavior-based startup");
		}
		FrameTime = old_frame;
		Point_segs_free_ptr = Point_segs;
	}
	N_polygon_models = old_model_count;
#ifdef DXX_BUILD_DESCENT_II
	Current_mission = nullptr;
#endif
}

static void test_robot_perception()
{
#ifdef DXX_BUILD_DESCENT_II
	Mission mission = {};
	Current_mission = &mission;
	// Imported D1 is covered through the complete frame comparison runner
	// These direct engine-helper checks retain native D1 and ordinary D2 baselines
	const int profiles[] = { 2 };
#else
	const int profiles[] = { 1 };
#endif
	const auto old_time = GameTime64;
	const int old_agitation = Overall_agitation;
	GameTime64 = 20 * F1_0;
	Overall_agitation = 0;
	Game_mode = 0;
	GameArg.SndNoSound = 1;
	for (const int profile : profiles) {
#ifdef DXX_BUILD_DESCENT_II
		mission.descent_version = profile;
#endif
		init_test_corridor();
		Player_num = 0;
		Players[0].objnum = 0;
		Players[0].flags = 0;
		ConsoleObject = &Objects[0];
		ConsoleObject->pos = { 0, 0, 20 * F1_0 };
		ConsoleObject->size = F1_0;
		obj_relink(0, 1);
		Believed_player_pos = ConsoleObject->pos;
		vms_vector origin = {}, direction = { 0, 0, F1_0 };
		const int objnum = obj_create(OBJ_ROBOT, 0, 0, &origin, &vmd_identity_matrix, F1_0, CT_AI, MT_PHYSICS, RT_NONE);
		require(objnum > 0, "create perception scene robot");
		object &robot = Objects[objnum];
		robot_info &info = Robot_info[0];
		std::memset(&info, 0, sizeof(info));
		info.turn_time[Difficulty_level] = F1_0;
		info.field_of_view[Difficulty_level] = F1_0 / 2;
		ai_local &local = Ai_local_info[objnum];
		init_ai_object(objnum, AIB_STILL, 0);
		const auto sim_before = d_rand_get_call_count();
		require(player_is_visible_from_object(&robot, &origin, F1_0 / 2, &direction) == 2,
		        "perception sees the player across real connected segments");
		require(Hit_type == (profile == 1 ? HIT_OBJECT : HIT_NONE) && (profile != 1 || Hit_data.hit_object == 0),
		        "D1 sight rays hit the player while D2 rays ignore objects");
		vms_vector blocker_pos = { 0, 0, 5 * F1_0 };
		const int blocker = obj_create(OBJ_PLAYER, 1, 0, &blocker_pos, &vmd_identity_matrix, 2 * F1_0, CT_NONE, MT_NONE, RT_NONE);
		require(blocker > 0, "create another ship occluding the local player");
		require(player_is_visible_from_object(&robot, &origin, F1_0 / 2, &direction) == (profile == 1 ? 0 : 2),
		        "D1 perception respects intervening objects while ordinary D2 retains wall-only sight");
		obj_delete(blocker);
		Segments[0].children[4] = -1;
		require(player_is_visible_from_object(&robot, &origin, F1_0 / 2, &direction) == 0 && Hit_type == HIT_WALL,
		        "both profiles reject sight through an actual solid wall");
		Segments[0].children[4] = 1;
		robot.ctype.ai_info.flags[4] = 1; // D1 hiding submode / D2 gun-segment flag
		player_is_visible_from_object(&robot, &origin, F1_0 / 2, &direction);
		require(robot.ctype.ai_info.flags[4] == (profile == 1 ? 1 : 0),
		        "D1 sight preserves hiding submode rather than applying D2 gun-segment flags");
		robot.ctype.ai_info.flags[4] = 0;
		vms_vector gun = { 0, 0, 12 * F1_0 };
		player_is_visible_from_object(&robot, &gun, F1_0 / 2, &direction);
		require(robot.ctype.ai_info.flags[4] == (profile == 1 ? 0 : 1),
		        "a gun in another segment only sets D2's gun-segment flag");
		gun = { 100 * F1_0, 0, 0 };
		player_is_visible_from_object(&robot, &gun, F1_0 / 2, &direction);
		require(!std::memcmp(&gun, &robot.pos, sizeof(gun)), "an invalid sight origin recovers to the robot position");
		require(sim_before == d_rand_get_call_count(), "ray visibility and origin recovery consume no simulation RNG");

		robot.orient.fvec.z = -F1_0;
		local = {};
		local.player_awareness_type = PA_NEARBY_ROBOT_FIRED;
		int computed = 0, visibility = -1;
		compute_vis_and_vec(&robot, &origin, &local, &direction, &visibility, &info, &computed);
		require(visibility == (profile == 1 ? 1 : 2) && local.previous_visibility == 1 && computed == 1,
		        "D1 preserves outside-field-of-view visibility while D2 awareness promotes the result");
#ifdef DXX_BUILD_DESCENT_II
		info.companion = 1;
		computed = 0;
		compute_vis_and_vec(&robot, &origin, &local, &direction, &visibility, &info, &computed);
		require(visibility == 2, "companion perception retains D2 awareness promotion inside D1 content");
		info.companion = 0;
#endif
		robot.orient = vmd_identity_matrix;
		robot.ctype.ai_info.GOAL_STATE = robot.ctype.ai_info.CURRENT_STATE = AIS_REST;
		local = {};
		local.time_player_seen = GameTime64;
		local.next_misc_sound_time = GameTime64 + 10 * F1_0;
		computed = 0;
		compute_vis_and_vec(&robot, &origin, &local, &direction, &visibility, &info, &computed);
		require(visibility == 2 && local.previous_visibility == 2 && local.time_player_seen == GameTime64 &&
		            robot.ctype.ai_info.GOAL_STATE == AIS_FIRE && robot.ctype.ai_info.CURRENT_STATE == AIS_FIRE,
		        "first unobstructed sight wakes a resting robot and updates its perception clocks");
		const auto cached_local = local;
		const auto cached_direction = direction;
		const auto cached_rng = d_rand_get_call_count();
		const auto cached_fx = d_rand_get_stream_call_count(D_RNG_FX);
		Believed_player_pos.x += 3 * F1_0;
		compute_vis_and_vec(&robot, &origin, &local, &direction, &visibility, &info, &computed);
		require(!std::memcmp(&local, &cached_local, sizeof(local)) && !std::memcmp(&direction, &cached_direction, sizeof(direction)) &&
		            cached_rng == d_rand_get_call_count() && cached_fx == d_rand_get_stream_call_count(D_RNG_FX),
		        "a cached perception result performs no second state update or RNG draw");
		Believed_player_pos = ConsoleObject->pos;

		Players[0].flags = PLAYER_FLAGS_CLOAKED;
		auto &cloak = Ai_cloak_info[objnum]; // fixture indices are below either engine's cloak-slot count
		cloak.last_time = GameTime64;
		cloak.last_position = { 0, 0, 5 * F1_0 };
		local = {};
		local.previous_visibility = 1;
		local.next_fire = 2 * F1_0;
		computed = 0;
		const auto cloak_fx = d_rand_get_stream_call_count(D_RNG_FX);
		compute_vis_and_vec(&robot, &origin, &local, &direction, &visibility, &info, &computed);
		require(local.previous_visibility == 1 && cloak.last_time == GameTime64,
		        "cloaked perception retains previous visibility and recent belief position");
		require(d_rand_get_stream_call_count(D_RNG_FX) == cloak_fx + (profile == 2 ? 1 : 0),
		        "D1 cloaked chatter uses only its primary firing clock");
		cloak.last_time = GameTime64 - 3 * F1_0;
		const auto drift_before = cloak.last_position;
		local.next_misc_sound_time = GameTime64 + 10 * F1_0;
		computed = 0;
		const auto drift_rng = d_rand_get_call_count();
		compute_vis_and_vec(&robot, &origin, &local, &direction, &visibility, &info, &computed);
		require(cloak.last_time == GameTime64 && std::memcmp(&cloak.last_position, &drift_before, sizeof(drift_before)) && d_rand_get_call_count() == drift_rng + 3,
		        "stale cloak belief drifts once using the original three simulation draws");
		Players[0].flags = 0;
		Player_exploded = 1;
		local = {};
		local.next_misc_sound_time = GameTime64 + 10 * F1_0;
		computed = 0;
		const auto exploded_fx = d_rand_get_stream_call_count(D_RNG_FX);
		compute_vis_and_vec(&robot, &origin, &local, &direction, &visibility, &info, &computed);
		require(d_rand_get_stream_call_count(D_RNG_FX) == exploded_fx + (profile == 2 ? 1 : 0),
		        "native D1 suppresses new sight chatter after the player has exploded");
		Player_exploded = 0;
	}
	GameTime64 = old_time;
	Overall_agitation = old_agitation;
#ifdef DXX_BUILD_DESCENT_II
	Current_mission = nullptr;
#endif
}

static void test_robot_scheduling()
{
#ifdef DXX_BUILD_DESCENT_II
	Mission mission = {};
	Current_mission = &mission;
	const int profiles[] = { 2, 1, 2 };
#else
	const int profiles[] = { 1 };
#endif
	struct schedule_case {
		int distance;
		fix elapsed;
		bool alerted, station, d1_skip, d2_skip;
	};
	const schedule_case cases[] = {
		{ 100, 0, false, false, false, false },
		{ 101, F1_0 / 2, false, false, true, false },
		{ 101, F1_0 / 2 + 1, false, false, false, false },
		{ 151, F1_0, false, false, true, false },
		{ 151, F1_0 + 1, false, false, false, false },
		{ 251, 2 * F1_0, false, false, true, false },
		{ 251, 2 * F1_0 + 1, false, false, false, false },
		{ 251, 0, true, false, false, false },
		{ 200, 0, false, true, false, false },
		{ 251, 2 * F1_0, false, true, true, true },
		{ 251, 2 * F1_0 + 1, false, true, false, true }
	};
	const fix old_frame = FrameTime;
	FrameTime = F1_0 / 64;
	Game_mode = 0;
	GameArg.SndNoSound = 1;
	for (const int profile : profiles) {
#ifdef DXX_BUILD_DESCENT_II
		mission.descent_version = profile;
#endif
		for (const auto &sample : cases) {
			init_test_corridor();
			for (int i = 0; i < Num_vertices; ++i) vm_vec_scale(&Vertices[i], 20 * F1_0);
			validate_segment_all();
			Player_num = 0;
			Players[0].objnum = 0;
			Players[0].flags = 0;
			ConsoleObject = &Objects[0];
			ConsoleObject->pos = { 0, 0, sample.distance * F1_0 };
			if (sample.distance > 200) obj_relink(0, 1);
			robot_info &info = Robot_info[0];
			std::memset(&info, 0, sizeof(info));
			info.always_0xabcd = 0xabcd;
			info.turn_time[Difficulty_level] = F1_0;
			info.max_speed[Difficulty_level] = 10 * F1_0;
#ifdef DXX_BUILD_DESCENT_II
			info.weapon_type2 = -1;
#endif
			N_robot_types = 1;
			vms_vector origin = {};
			const int objnum = obj_create(OBJ_ROBOT, 0, 0, &origin, &vmd_identity_matrix, F1_0, CT_AI, MT_PHYSICS, RT_NONE);
			require(objnum > 0, "create a scheduling scene robot");
			object &robot = Objects[objnum];
			init_ai_object(objnum, sample.station ? AIB_STATION : AIB_STILL, 1);
			ai_local &local = Ai_local_info[objnum];
			local.previous_visibility = 1;
			local.time_since_processed = sample.elapsed - FrameTime;
			local.next_fire = 10 * F1_0;
			local.next_misc_sound_time = GameTime64 + 100 * F1_0;
			local.player_awareness_type = sample.alerted ? PA_WEAPON_ROBOT_COLLISION - 1 : 0;
			local.player_awareness_time = 100 * F1_0;
			if (sample.station) {
				local.mode = AIM_FOLLOW_PATH;
				robot.ctype.ai_info.hide_index = 0;
				robot.ctype.ai_info.path_length = 2;
				robot.ctype.ai_info.PATH_DIR = 1;
				Point_segs[0].point = origin;
				Point_segs[0].segnum = 0;
				Point_segs[1].point = { 0, 0, 400 * F1_0 };
				Point_segs[1].segnum = 1;
				Point_segs_free_ptr = Point_segs + 2;
			}
#ifdef DXX_BUILD_DESCENT_II
			const ai_local before_schedule = local;
			const auto schedule_rng = d_rand_get_call_count();
			const auto schedule_fx = d_rand_get_stream_call_count(D_RNG_FX);
			info.companion = 1;
			require(!d1_in_d2_ai_run_frame(&robot) &&
			            !std::memcmp(&local, &before_schedule, sizeof(local)) && schedule_rng == d_rand_get_call_count() && schedule_fx == d_rand_get_stream_call_count(D_RNG_FX),
			        "native D1 frame declines companion actors without changing clocks or RNG");
			info.companion = 0;
#endif
			do_ai_frame(&robot);
			const bool skip = profile == 1 ? sample.d1_skip : sample.d2_skip;
			require(local.time_since_processed == (skip ? sample.elapsed : -((objnum & 3) * FrameTime) / 2),
			        "actual robot frames preserve native distance/time thresholds, alert bypass and station-return scheduling");
		}
	}
	Point_segs_free_ptr = Point_segs;
	FrameTime = old_frame;
#ifdef DXX_BUILD_DESCENT_II
	Current_mission = nullptr;
#endif
}

static object &create_frame_robot(int behavior, fix distance, int scale = 20)
{
	init_test_corridor();
	for (int i = 0; i < Num_vertices; ++i) vm_vec_scale(&Vertices[i], scale * F1_0);
	validate_segment_all();
	Point_segs_free_ptr = Point_segs;
	Game_mode = 0;
	GameArg.SndNoSound = 1;
	Player_num = 0;
	Player_is_dead = Player_exploded = 0;
	Players[0].objnum = 0;
	Players[0].flags = 0;
	Overall_agitation = 0;
	std::memset(&cheats, 0, sizeof(cheats));
	ConsoleObject = &Objects[0];
	ConsoleObject->pos = { 0, 0, distance };
	ConsoleObject->orient = vmd_identity_matrix;
	if (distance > 10 * scale * F1_0) obj_relink(0, 1);
	robot_info &info = Robot_info[0];
	std::memset(&info, 0, sizeof(info));
	info.always_0xabcd = 0xabcd;
	info.turn_time[Difficulty_level] = F1_0;
	info.max_speed[Difficulty_level] = 10 * F1_0;
#ifdef DXX_BUILD_DESCENT_II
	info.weapon_type2 = -1;
#endif
	N_robot_types = 1;
	vms_vector origin = {};
	const int objnum = obj_create(OBJ_ROBOT, 0, 0, &origin, &vmd_identity_matrix, F1_0, CT_AI, MT_PHYSICS, RT_NONE);
	require(objnum > 0, "create a robot frame scene");
	init_ai_object(objnum, behavior, 1);
	Ai_local_info[objnum].next_fire = 10 * F1_0;
	Ai_local_info[objnum].next_misc_sound_time = GameTime64 + 100 * F1_0;
	Ai_cloak_info[objnum].last_position = ConsoleObject->pos;
	Ai_cloak_info[objnum].last_time = GameTime64;
	return Objects[objnum];
}

static void test_robot_path_creation()
{
#ifdef DXX_BUILD_DESCENT_II
	Mission mission = {};
	Current_mission = &mission;
	const int profiles[] = { 2, 1, 2 };
#else
	const int profiles[] = { 1 };
#endif
	for (const int profile : profiles) {
#ifdef DXX_BUILD_DESCENT_II
		mission.descent_version = profile;
#endif
		object &robot = create_frame_robot(AIB_NORMAL, 20 * F1_0, 1);
		ai_static &ai = robot.ctype.ai_info;
		ai_local &local = Ai_local_info[&robot - Objects];
		Segments[0].sides[4].wall_num = 0;
		Walls[0] = {};
		Walls[0].type = WALL_DOOR;
		Walls[0].keys = KEY_NONE;
		Walls[0].state = WALL_DOOR_CLOSED;
		Num_walls = 1;
		for (const int behavior : { AIB_NORMAL, AIB_RUN_FROM, 0x84 }) {
			ai.behavior = behavior;
			require(ai_door_is_openable(&robot, &Segments[0], 4) ==
			            (behavior == AIB_RUN_FROM || (profile == 2 && behavior == 0x84)),
			        "path door permissions interpret native follow versus D2 sniper");
		}
		ai.behavior = AIB_RUN_FROM;
		Walls[0].keys = KEY_BLUE;
		Players[0].flags = PLAYER_FLAGS_BLUE_KEY;
		require(ai_door_is_openable(&robot, &Segments[0], 4) == (profile == 2),
		        "native fleeing robots do not borrow player keys");
		require(ai_door_is_openable(ConsoleObject, &Segments[0], 4) == 1,
		        "ordinary player path query can plan through a door");
		Walls[0].keys = KEY_NONE;
		Walls[0].flags = WALL_DOOR_LOCKED;
		require(!ai_door_is_openable(&robot, &Segments[0], 4), "locked doors block fleeing robots");
		Walls[0].flags = 0;
		const robot_info old_brain = Robot_info[ROBOT_BRAIN];
		Robot_info[ROBOT_BRAIN] = Robot_info[0];
		robot.id = ROBOT_BRAIN;
		ai.behavior = AIB_NORMAL;
		require(ai_door_is_openable(&robot, &Segments[0], 4), "native brain can open an unlocked keyless door");
		robot.id = 0;
		Robot_info[ROBOT_BRAIN] = old_brain;
		Segments[0].sides[4].wall_num = -1;
		Num_walls = 0;
		ai.behavior = AIB_NORMAL;
		short count = 0;
		d_srand(17);
		const unsigned before = d_rand_get_call_count();
		require(create_path_points(&robot, 0, 1, Point_segs, &count, 10, 1, 1, -1) == 0,
		        "construct actual corridor path with safety points");
		require(count == (profile == 1 ? 3 : 2), "native safety points retain the doorway point");
		require(Point_segs[0].segnum == 0 && Point_segs[count - 1].segnum == 1,
		        "path reconstruction preserves endpoints");
		if (profile == 1) {
			require(d_rand_get_call_count() - before == 6, "native path shuffles once without per-node RNG refresh");
			require(Point_segs[1].segnum == 1 && Point_segs[1].point.z == 10 * F1_0 + 10 * F1_0 / 16,
			        "native safety point keeps its original coordinate and destination segment");
		} else
			require(d_rand_get_call_count() - before > 6, "D2 path keeps per-node randomization");
		Point_segs_free_ptr = Point_segs;
		ai.flags[4] = 17;
#ifdef DXX_BUILD_DESCENT_II
		Believed_player_seg = 0;
#endif
		create_path_to_player(&robot, 10, 0);
		require(local.goal_segment == (profile == 1 ? 1 : 0), "native pursuit uses actual player segment");
		require(ai.flags[4] == (profile == 1 ? 0 : 17), "native pursuit initializes hide submode only for native actor");
		require(local.mode == AIM_FOLLOW_PATH && local.player_awareness_type == 0 && ai.PATH_DIR == 1,
		        "path request commits robot following state");
		Point_segs_free_ptr = Point_segs;
		ai.flags[4] = 17;
		ai.hide_segment = 1;
		create_path_to_station(&robot, 10);
		require(ai.flags[4] == 17 && ai.path_length == (profile == 1 ? 3 : 2),
		        "station path retains submode and native safety points");
		Point_segs_free_ptr = Point_segs;
		local.previous_visibility = 0;
		create_n_segment_path(&robot, 5, -1);
		require(ai.flags[4] == (profile == 1 ? -1 : 17) && ai.path_length == 2,
		        "random request clears native hide submode and retains reachable partial path");
		ai.hide_segment = -1;
		const short old_length = ai.path_length;
		local.mode = AIM_STILL;
		create_path_to_station(&robot, 10);
		require(ai.path_length == old_length && local.mode == AIM_STILL, "absent station destination does not publish a new path");
		// Extend the actual corridor to test depth, avoidance and disconnected routes
		for (int plane = 3; plane < 5; ++plane)
			for (int corner = 0; corner < 4; ++corner) {
				Vertices[plane * 4 + corner] = Vertices[corner];
				Vertices[plane * 4 + corner].z = (plane * 20 - 10) * F1_0;
			}
		for (int cell = 2; cell < 4; ++cell) {
			Segments[cell] = Segments[1];
			for (int vertex = 0; vertex < 8; ++vertex) Segments[cell].verts[vertex] = cell * 4 + vertex;
			Segments[cell].children[5] = cell - 1;
			Segments[cell].children[4] = cell == 3 ? -1 : cell + 1;
		}
		Segments[1].children[4] = 2;
		Num_segments = 4;
		Highest_segment_index = 3;
		Num_vertices = 20;
		Highest_vertex_index = 19;
		validate_segment_all();
		for (const int depth : { 1, 2, 3, 10 }) {
			const unsigned calls = d_rand_get_call_count();
			require(create_path_points(&robot, 0, 3, Point_segs, &count, depth, 0, 0, -1) == 0 &&
			            count == (depth < 3 ? depth + 1 : 4),
			        "path depth returns the native reachable endpoint");
			require(Point_segs[count - 1].segnum == count - 1 && d_rand_get_call_count() == calls,
			        "unrandomized path has ordered source segments and no RNG draws");
		}
		require(create_path_points(&robot, 0, 3, Point_segs, &count, 10, 0, 0, 1) == 0 && count == 1,
		        "avoided connecting segment returns a start-only partial path");
		Segments[1].children[4] = -1;
		Segments[2].children[5] = -1;
		require(create_path_points(&robot, 0, 3, Point_segs, &count, 10, 0, 0, -1) == 0 && count == 2,
		        "disconnected target returns the last reachable segment");
		Point_segs_free_ptr = Point_segs + MAX_POINT_SEGS - 10;
		ai.flags[4] = 17;
		local.mode = AIM_STILL;
		create_path_to_player(&robot, 10, 0);
		require(Point_segs_free_ptr == Point_segs && ai.path_length == 0 && ai.flags[4] == 17 && local.mode == AIM_STILL,
		        "near-full pool resets paths before destination request changes mode or submode");
#ifdef DXX_BUILD_DESCENT_II
		Robot_info[0].companion = 1;
		Point_segs_free_ptr = Point_segs;
		ai.flags[4] = 17;
		const object unchanged_robot = robot;
		const ai_local unchanged_local = local;
		const unsigned untouched_rng = d_rand_get_call_count();
		count = 123;
		Point_segs[0].segnum = 42;
		require(d1_in_d2_ai_create_path_points(&robot, 0, 1, Point_segs, &count, 10, 1, 1, -1) == D1_AI_PATH_NOT_APPLICABLE &&
		            !d1_in_d2_ai_create_path_to_player(&robot, 10, 0) &&
		            !d1_in_d2_ai_create_path_to_station(&robot, 10) &&
		            !d1_in_d2_ai_create_random_path(&robot, 5, -1) &&
		            d1_in_d2_ai_door_is_openable(&robot, &Segments[0], 4) == D1_AI_NOT_APPLICABLE &&
		            d1_in_d2_ai_door_is_openable(nullptr, &Segments[0], 4) == D1_AI_NOT_APPLICABLE,
		        "native path operations decline companion and null door queries");
		require(count == 123 && Point_segs[0].segnum == 42 && Point_segs_free_ptr == Point_segs &&
		            !std::memcmp(&robot, &unchanged_robot, sizeof(robot)) && !std::memcmp(&local, &unchanged_local, sizeof(local)) &&
		            d_rand_get_call_count() == untouched_rng,
		        "inactive path operations leave robot, path output and RNG untouched");
		create_path_to_player(&robot, 10, 0);
		require(local.goal_segment == (profile == 1 ? ConsoleObject->segnum : Believed_player_seg) && ai.flags[4] == 17,
		        "uncloaked D1 companion rejoins the player while D2 keeps its believed destination");
		Players[Player_num].flags |= PLAYER_FLAGS_CLOAKED;
		create_path_to_player(&robot, 10, 0);
		require(local.goal_segment == Believed_player_seg && ai.flags[4] == 17,
		        "companion respects the believed destination while the player is cloaked");
		Players[Player_num].flags &= ~PLAYER_FLAGS_CLOAKED;
		d_srand(17);
		const unsigned companion_before = d_rand_get_call_count();
		require(create_path_points(&robot, 0, 1, Point_segs, &count, 10, 1, 1, -1) == 0 && count == 2,
		        "companion keeps engine path point processing");
		require(d_rand_get_call_count() - companion_before > 6, "companion keeps engine path RNG in D1 world");
		Robot_info[0].companion = 0;
		if (profile == 1) {
			Point_segs_free_ptr = Point_segs + MAX_POINT_SEGS;
			require(create_path_points(&robot, 0, 1, Point_segs_free_ptr, &count, 10, 0, 0, -1) == -1 &&
			            count == 0 && Point_segs_free_ptr == Point_segs,
			        "native pool exhaustion resets safely without falling through to a D2 route");
		}
#endif
	}
#ifdef DXX_BUILD_DESCENT_II
	Current_mission = nullptr;
#endif
}

static void follow_test_robot(object &robot, int visibility)
{
#ifdef DXX_BUILD_DESCENT_II
	ai_follow_path(&robot, visibility, visibility, nullptr);
#else
	ai_follow_path(&robot, visibility);
#endif
}

static void install_test_robot_path(object &robot)
{
	ai_static &ai = robot.ctype.ai_info;
	ai.hide_index = 0;
	ai.path_length = 2;
	ai.cur_path_index = 1;
	ai.PATH_DIR = 1;
	Point_segs_free_ptr = Point_segs + 2;
	for (int i = 0; i < 2; ++i) {
		Point_segs[i].segnum = i;
		compute_segment_center(&Point_segs[i].point, &Segments[i]);
	}
}

static void test_robot_path_following()
{
#ifdef DXX_BUILD_DESCENT_II
	Mission mission = {};
	Current_mission = &mission;
	const int profiles[] = { 2, 1, 2 };
#else
	const int profiles[] = { 1 };
#endif
	const fix old_frame = FrameTime;
	const auto old_tick = d_tick_count;
	FrameTime = F1_0 / 64;
	d_tick_count = 100;
	for (const int profile : profiles) {
#ifdef DXX_BUILD_DESCENT_II
		mission.descent_version = profile;
#endif
		{
			object &hider = create_frame_robot(0x82, 20 * F1_0, 1);
			install_test_robot_path(hider);
			hider.ctype.ai_info.flags[4] = 1;
			hider.mtype.phys_info.velocity = { F1_0, 2 * F1_0, 3 * F1_0 };
			const vms_vector velocity = hider.mtype.phys_info.velocity;
			follow_test_robot(hider, 2);
			require((std::memcmp(&velocity, &hider.mtype.phys_info.velocity, sizeof(velocity)) == 0) == (profile == 1),
			        "native hiding submode leaves path motion untouched");
		}
		{
			object &follower = create_frame_robot(0x84, 20 * F1_0, 1);
			install_test_robot_path(follower);
			follow_test_robot(follower, 0);
			require(follower.mtype.phys_info.velocity.z == (profile == 1 ? 10 * F1_0 : 15 * F1_0),
			        "native patrol speed does not inherit D2 sniper acceleration");
		}
		{
			object &follower = create_frame_robot(0x84, 20 * F1_0, 1);
			install_test_robot_path(follower);
			follower.pos = Point_segs[1].point;
			obj_relink(&follower - Objects, 1);
			Ai_local_info[&follower - Objects].mode = AIM_FOLLOW_PATH;
#ifdef DXX_BUILD_DESCENT_II
			Believed_player_seg = 1;
#endif
			const unsigned rng = d_rand_get_call_count();
			follow_test_robot(follower, 2);
			if (profile == 1)
				require(follower.ctype.ai_info.cur_path_index == 0 && follower.ctype.ai_info.path_length == 2 &&
				            Point_segs_free_ptr == Point_segs + 2 && d_rand_get_call_count() == rng,
				        "native patrol wraps to reachable opposite endpoint without replanning");
			else
				require(follower.ctype.ai_info.path_length == 1 && d_rand_get_call_count() > rng,
				        "D2 follow mode retains its player-path replan");
		}
		{
			object &hider = create_frame_robot(0x82, 20 * F1_0, 1);
			install_test_robot_path(hider);
			hider.ctype.ai_info.flags[4] = 0;
			hider.pos = Point_segs[1].point;
			obj_relink(&hider - Objects, 1);
			follow_test_robot(hider, 2);
			require(Ai_local_info[&hider - Objects].mode == (profile == 1 ? AIM_STILL : 5),
			        "native hide arrival stops instead of running D2 behind behavior");
		}
		{
			object &fleeing = create_frame_robot(AIB_RUN_FROM, 20 * F1_0, 1);
			install_test_robot_path(fleeing);
			fleeing.pos.z = -5 * F1_0;
			fleeing.ctype.ai_info.cur_path_index = 0;
			ai_local &local = Ai_local_info[&fleeing - Objects];
			local.player_awareness_type = 0;
			local.player_awareness_time = 0;
			const unsigned rng = d_rand_get_call_count();
			follow_test_robot(fleeing, 2);
			require(d_rand_get_call_count() - rng == (profile == 1 ? 6 : 0),
			        "native fleeing checks player obstruction on every follow call");
			require(local.player_awareness_type == (profile == 1 ? 1 : 0) &&
			            local.player_awareness_time == (profile == 1 ? F1_0 : 0),
			        "native fleeing visibility refreshes awareness in the follow phase");
		}
		{
			object &fleeing = create_frame_robot(AIB_RUN_FROM, 20 * F1_0, 1);
			install_test_robot_path(fleeing);
			Ai_local_info[&fleeing - Objects].player_awareness_type = 0;
			fleeing.mtype.phys_info.velocity = { 0, 0, 8 * F1_0 };
			follow_test_robot(fleeing, 0);
			require(fleeing.mtype.phys_info.velocity.z == fixmul(8 * F1_0, F1_0 - FrameTime / 2),
			        "unseen unaware fleeing robot slows without replanning");
		}
		if (profile == 1) {
			object &hider = create_frame_robot(0x82, 20 * F1_0, 1);
			hider.ctype.ai_info.hide_index = -1;
			hider.ctype.ai_info.path_length = 0;
			Ai_local_info[&hider - Objects].goal_segment = 1;
			const unsigned rng = d_rand_get_call_count();
			follow_test_robot(hider, 2);
			require(hider.ctype.ai_info.path_length == 2 && hider.ctype.ai_info.flags[4] == 1 &&
			            d_rand_get_call_count() == rng && hider.mtype.phys_info.velocity.z == 0,
			        "missing native hide path uses its assigned goal and hiding submode without randomization");
		}
		{
			object &patrol = create_frame_robot(0x84, 20 * F1_0, 1);
			install_test_robot_path(patrol);
			Ai_local_info[&patrol - Objects].mode = AIM_STILL;
			patrol.pos = Point_segs[1].point;
			obj_relink(&patrol - Objects, 1);
			Segments[0].sides[4].wall_num = 0;
			Segments[1].sides[5].wall_num = 1;
			Num_walls = 2;
			Walls[0] = {};
			Walls[1] = {};
			Walls[0].type = Walls[1].type = WALL_CLOSED;
			follow_test_robot(patrol, 0);
			require(patrol.ctype.ai_info.PATH_DIR == -1 && patrol.ctype.ai_info.cur_path_index == (profile == 1 ? 2 : 1),
			        "blocked opposite endpoint preserves native reversal cursor timing");
			patrol.ctype.ai_info.behavior = AIB_STATION;
			patrol.ctype.ai_info.hide_segment = 0;
			patrol.ctype.ai_info.cur_path_index = 1;
			patrol.ctype.ai_info.PATH_DIR = 1;
			follow_test_robot(patrol, 0);
			require(Ai_local_info[&patrol - Objects].mode == AIM_STILL && patrol.ctype.ai_info.path_length == 1,
			        "unreachable station replan stops at the reachable segment");
		}
#ifdef DXX_BUILD_DESCENT_II
		{
			object &companion = create_frame_robot(AIB_NORMAL, 20 * F1_0, 1);
			Robot_info[0].companion = 1;
			install_test_robot_path(companion);
			const object saved = companion;
			const ai_local saved_local = Ai_local_info[&companion - Objects];
			const unsigned rng = d_rand_get_call_count();
			require(!d1_in_d2_ai_follow_path(&companion, 2) && !d1_in_d2_ai_run_frame(&companion) &&
			            !std::memcmp(&saved, &companion, sizeof(saved)) &&
			            !std::memcmp(&saved_local, &Ai_local_info[&companion - Objects], sizeof(saved_local)) &&
			            rng == d_rand_get_call_count() &&
			            Point_segs_free_ptr == Point_segs + 2,
			        "native follow and frame operations leave companion state and RNG untouched");
			Robot_info[0].companion = 0;
		}
		if (profile == 1) {
			object &robot = create_frame_robot(AIB_NORMAL, 20 * F1_0, 1);
			install_test_robot_path(robot);
			robot.ctype.ai_info.hide_index = MAX_POINT_SEGS - 1;
			follow_test_robot(robot, 0);
			require(robot.ctype.ai_info.path_length == 0 && Point_segs_free_ptr == Point_segs &&
			            Ai_local_info[&robot - Objects].mode == AIM_STILL,
			        "invalid native shared path is reset before dereference");
			install_test_robot_path(robot);
			robot.ctype.ai_info.behavior = AIB_STATION;
			robot.ctype.ai_info.hide_segment = 1;
			robot.pos = Point_segs[1].point;
			obj_relink(&robot - Objects, 1);
			Point_segs_free_ptr = Point_segs + MAX_POINT_SEGS;
			follow_test_robot(robot, 0);
			require(robot.ctype.ai_info.path_length == 0 && Point_segs_free_ptr == Point_segs &&
			            Ai_local_info[&robot - Objects].mode == AIM_STILL,
			        "native station follow handles allocation reset before checking its destination");
		}
#endif
	}
	FrameTime = old_frame;
	d_tick_count = old_tick;
#ifdef DXX_BUILD_DESCENT_II
	Current_mission = nullptr;
#endif
}

static void test_hide_and_brain_frame()
{
#ifdef DXX_BUILD_DESCENT_II
	Mission mission = {};
	Current_mission = &mission;
	const int profiles[] = { 2, 1, 2 };
#else
	const int profiles[] = { 1 };
#endif
	const fix old_frame = FrameTime;
	FrameTime = F1_0 / 64;
	for (const int profile : profiles) {
#ifdef DXX_BUILD_DESCENT_II
		mission.descent_version = profile;
#endif
		{
			object &hider = create_frame_robot(0x82, 100 * F1_0);
			install_test_robot_path(hider);
			hider.ctype.ai_info.flags[4] = 1;
			Robot_info[0].field_of_view[Difficulty_level] = -F1_0;
			ai_local &local = Ai_local_info[&hider - Objects];
			local.player_awareness_type = PA_NEARBY_ROBOT_FIRED;
			local.player_awareness_time = 10 * F1_0;
			local.previous_visibility = 2;
			local.time_since_processed = 10 * F1_0;
			Believed_player_pos = ConsoleObject->pos;
			do_ai_frame(&hider);
			const vms_vector zero = {};
			require((std::memcmp(&zero, &hider.mtype.phys_info.velocity, sizeof(zero)) == 0) == (profile == 1),
			        "actual native hide frame stays hidden instead of moving behind the player");
		}
		{
			object &brain = create_frame_robot(AIB_NORMAL, 20 * F1_0, 1);
			const robot_info saved_brain = Robot_info[ROBOT_BRAIN];
			Robot_info[ROBOT_BRAIN] = Robot_info[0];
			N_robot_types = ROBOT_BRAIN + 1;
			brain.id = ROBOT_BRAIN;
			ai_local &local = Ai_local_info[&brain - Objects];
			local.mode = AIM_CHASE_OBJECT;
			local.player_awareness_type = PA_WEAPON_ROBOT_COLLISION;
			local.player_awareness_time = 10 * F1_0;
			local.time_since_processed = 10 * F1_0;
#ifdef DXX_BUILD_DESCENT_II
			local.next_action_time = 10 * F1_0;
			Believed_player_seg = 1;
#endif
			Believed_player_pos = ConsoleObject->pos;
			Segments[0].sides[4].wall_num = 0;
			Walls[0] = {};
			Walls[0].type = WALL_DOOR;
			Walls[0].state = WALL_DOOR_CLOSED;
			Walls[0].keys = KEY_NONE;
			Walls[0].clip_num = 0;
			Num_walls = 1;
			const auto saved_flags = WallAnims[0].flags;
			WallAnims[0].flags = WCF_HIDDEN;
			do_ai_frame(&brain);
			require((local.mode == AIM_OPEN_DOOR && brain.ctype.ai_info.GOALSIDE == 4) == (profile == 1),
			        "native brain chooses the hidden door through the actual frame");
			WallAnims[0].flags = saved_flags;
			Robot_info[ROBOT_BRAIN] = saved_brain;
		}
	}
	FrameTime = old_frame;
#ifdef DXX_BUILD_DESCENT_II
	Current_mission = nullptr;
#endif
}

// Compare these normalized full-frame results between the two executables with
// helpers/test_d1_ai_frames.ps1; no assets or private AI entry points are used
static void write_robot_frame_trace(const char *filename)
{
	using nlohmann::json;
#ifdef DXX_BUILD_DESCENT_II
	Mission mission = {};
	mission.descent_version = 1;
	Current_mission = &mission;
#endif
	const auto vector = [](const vms_vector &v) { return json::array({ v.x, v.y, v.z }); };
	json cases = json::array();
	Difficulty_level = 2;
	FrameTime = F1_0 / 64;
	for (int behavior = 0x80; behavior <= 0x85; ++behavior)
		for (int state = AIS_NONE; state <= AIS_RECO; ++state)
			for (int sight = 0; sight <= 2; ++sight)
				for (int variant = 0; variant < 10; ++variant) {
					GameTime64 = 20 * F1_0;
					d_tick_count = 100;
					const fix distance = (variant == 4 ? 10 : variant == 8 ? 300
					                                                       : 100) *
					                     F1_0;
					object &robot = create_frame_robot(behavior, distance, variant == 8 ? 20 : 5);
					ai_static &aip = robot.ctype.ai_info;
					ai_local &local = Ai_local_info[&robot - Objects];
					robot_info &info = Robot_info[0];
					info.n_guns = 2;
					info.gun_points[0] = { F1_0 / 2, 0, F1_0 };
					info.gun_points[1] = { -F1_0 / 2, 0, F1_0 };
					info.field_of_view[Difficulty_level] = F1_0 / 2;
					info.circle_distance[Difficulty_level] = 20 * F1_0;
					info.firing_wait[Difficulty_level] = F1_0;
					info.rapidfire_count[Difficulty_level] = 3;
					info.attack_type = variant == 4;
					info.evade_speed[Difficulty_level] = 2;
					info.strength = robot.shields = F1_0;
					robot.render_type = RT_POLYOBJ;
					Polygon_models[0] = {};
					Polygon_models[0].n_models = 1;
					ConsoleObject->size = F1_0;
					if (sight == 1) {
						robot.orient.fvec = { F1_0, 0, 0 };
						robot.orient.rvec = { 0, 0, -F1_0 };
					}
					if (variant == 5 || variant == 9) {
						vms_vector position = { 0, 0, 10 * F1_0 };
						const int laser = obj_create(OBJ_WEAPON, 0, 0, &position, &vmd_identity_matrix, F1_0 / 8, CT_WEAPON, MT_PHYSICS, RT_NONE);
						require(laser > 0, "create a danger laser in the full-frame scene");
						Objects[laser].mtype.phys_info.velocity = { 0, 0, -F1_0 };
						aip.danger_laser_num = laser;
						aip.danger_laser_signature = Objects[laser].signature + (variant == 9);
					}
					if (sight == 0) {
						Num_walls = 2;
						Walls[0] = Walls[1] = {};
						Walls[0].type = Walls[1].type = WALL_CLOSED;
						Segments[0].sides[4].wall_num = 0;
						Segments[1].sides[5].wall_num = 1;
					}
					N_weapon_types = PROXIMITY_ID + 1;
					for (int weapon = 0; weapon < N_weapon_types; ++weapon) {
						Weapon_info[weapon] = {};
						Weapon_info[weapon].render_type = WEAPON_RENDER_NONE;
						Weapon_info[weapon].flash_sound = Weapon_info[weapon].flash_vclip = -1;
						Weapon_info[weapon].mass = F1_0;
						Weapon_info[weapon].lifetime = 10 * F1_0;
						Weapon_info[weapon].speed[Difficulty_level] = 40 * F1_0;
#ifdef DXX_BUILD_DESCENT_II
						Weapon_info[weapon].speedvar = 128;
						Weapon_info[weapon].children = -1;
#endif
					}
					Weapon_info[0].homing_flag = variant == 6;
					require(Weapon_info[info.weapon_type].homing_flag == (variant == 6), "full-frame fixture preserves the selected homing weapon");
					if (behavior == 0x82 || behavior == 0x84 || behavior == AIB_RUN_FROM)
						install_test_robot_path(robot);
					aip.CURRENT_STATE = aip.GOAL_STATE = state;
					aip.CURRENT_GUN = 1;
					aip.SKIP_AI_COUNT = variant == 3;
					local.player_awareness_type = PA_NEARBY_ROBOT_FIRED;
					local.player_awareness_time = 10 * F1_0;
					local.time_since_processed = (variant == 8 ? 0 : 10 * F1_0);
					local.previous_visibility = sight;
					local.time_player_seen = GameTime64 - 10 * F1_0;
					local.next_fire = variant == 1 || variant == 4 ? F1_0 : 0;
					if (variant == 2 || variant == 7) Players[0].flags = PLAYER_FLAGS_CLOAKED;
					if (variant == 7) Ai_cloak_info[&robot - Objects].last_time = GameTime64 - 3 * F1_0;
					Num_awareness_events = 0;
					ai_evaded = 0;
					d_srand(0x1234);
					d_srand_fx(0x5678);
					const auto sim = d_rand_get_call_count(), fx = d_rand_get_stream_call_count(D_RNG_FX);
					json frames = json::array();
					for (int frame = 0; frame < 4; ++frame) {
						do_ai_frame(&robot);
						json path = json::array(), shots = json::array();
						for (int i = 0; i < aip.path_length; ++i) {
							require(aip.hide_index >= 0 && aip.hide_index + i < Point_segs_free_ptr - Point_segs, "frame path stays in shared storage");
							const point_seg &p = Point_segs[aip.hide_index + i];
							path.push_back({ { "segment", p.segnum }, { "point", vector(p.point) } });
						}
						for (int i = 0; i <= Highest_object_index; ++i)
							if (Objects[i].type == OBJ_WEAPON) {
								const object &shot = Objects[i];
								shots.push_back({ { "id", shot.id }, { "parent", shot.ctype.laser_info.parent_num }, { "position", vector(shot.pos) }, { "velocity", vector(shot.mtype.phys_info.velocity) }, { "life", shot.lifeleft } });
							}
						// A visible player outside the direct-fire cone admits only homing fire
						if (frame == 0 && behavior == AIB_NORMAL && state == AIS_FIRE && sight == 1 && (variant == 0 || variant == 6))
							require(local.previous_visibility == 1 && shots.size() == (variant == 6 ? 1u : 0u) &&
							            (local.next_fire > 0) == (variant == 6) && aip.GOAL_STATE == (variant == 6 ? AIS_RECO : AIS_FIRE),
							        "public frame fires an off-cone homing shot while the ordinary weapon stays idle");
						frames.push_back({ { "mode", local.mode }, { "behavior", +aip.behavior }, { "state", +aip.CURRENT_STATE }, { "goal", +aip.GOAL_STATE }, { "gun", +aip.CURRENT_GUN }, { "skip", +aip.SKIP_AI_COUNT }, { "submode", +aip.flags[4] }, { "position", vector(robot.pos) }, { "segment", +robot.segnum }, { "velocity", vector(robot.mtype.phys_info.velocity) }, { "forward", vector(robot.orient.fvec) }, { "right", vector(robot.orient.rvec) }, { "up", vector(robot.orient.uvec) }, { "rotvel", vector(robot.mtype.phys_info.rotvel) }, { "next_fire", local.next_fire }, { "burst", local.rapidfire_count }, { "danger_laser", +aip.danger_laser_num }, { "cloak_belief", vector(Ai_cloak_info[&robot - Objects].last_position) }, { "cloak_time", Ai_cloak_info[&robot - Objects].last_time }, { "previous_visibility", local.previous_visibility }, { "last_seen", local.time_player_seen }, { "awareness", local.player_awareness_type }, { "awareness_time", local.player_awareness_time }, { "processed_time", local.time_since_processed }, { "path_index", +aip.cur_path_index }, { "path_direction", +aip.PATH_DIR }, { "path", path }, { "shots", shots }, { "events", Num_awareness_events }, { "agitation", Overall_agitation }, { "sim_draws", d_rand_get_call_count() - sim }, { "fx_draws", d_rand_get_stream_call_count(D_RNG_FX) - fx } });
						GameTime64 += FrameTime;
						++d_tick_count;
					}
					cases.push_back({ { "behavior", behavior }, { "state", state }, { "sight", sight }, { "variant", variant }, { "frames", frames } });
				}
	FILE *out = std::fopen(filename, "wb");
	require(out != nullptr, "open native frame trace");
	const std::string text = json({ { "cases", cases } }).dump(2) + "\n";
	require(std::fwrite(text.data(), 1, text.size(), out) == text.size(), "write native frame trace");
	require(std::fclose(out) == 0, "close native frame trace");
#ifdef DXX_BUILD_DESCENT_II
	Current_mission = nullptr;
#endif
}

static void test_robot_chase_timeout()
{
#ifdef DXX_BUILD_DESCENT_II
	Mission mission = {};
	Current_mission = &mission;
	const int profiles[] = { 2, 1, 2 };
#else
	const int profiles[] = { 1 };
#endif
	const fix saved_frame = FrameTime;
	FrameTime = 0;
	for (const int profile : profiles) {
#ifdef DXX_BUILD_DESCENT_II
		mission.descent_version = profile;
#endif
		object &robot = create_frame_robot(AIB_NORMAL, 20 * F1_0, 1);
		ai_local &local = Ai_local_info[&robot - Objects];
		local.mode = AIM_CHASE_OBJECT;
		local.player_awareness_type = PA_PLAYER_COLLISION;
		local.player_awareness_time = 10 * F1_0;
		local.time_since_processed = 10 * F1_0;
		local.time_player_seen = GameTime64 - 8 * F1_0 - 1;
		local.previous_visibility = 0;
		robot.ctype.ai_info.CURRENT_STATE = robot.ctype.ai_info.GOAL_STATE = AIS_LOCK;
		Segments[0].sides[4].wall_num = 0;
		Segments[1].sides[5].wall_num = 1;
		Num_walls = 2;
		std::memset(Walls, 0, sizeof(Walls[0]) * 2);
		Walls[0].type = Walls[1].type = WALL_CLOSED;
		do_ai_frame(&robot);
		require(local.mode == (profile == 1 ? AIM_FOLLOW_PATH : AIM_CHASE_OBJECT),
		        "native chase timeout requests a pursuit path even near an occluded player");
		require(profile != 1 || (robot.ctype.ai_info.path_length == 1 && local.time_player_seen == GameTime64),
		        "native timeout commits the reachable partial path and pursuit clock");
	}
	FrameTime = saved_frame;
	Point_segs_free_ptr = Point_segs;
#ifdef DXX_BUILD_DESCENT_II
	Current_mission = nullptr;
#endif
}

static void test_fleeing_robot_path_state()
{
#ifdef DXX_BUILD_DESCENT_II
	Mission mission = {};
	Current_mission = &mission;
	const int profiles[] = { 2, 1, 2 };
#else
	const int profiles[] = { 1 };
#endif
	const fix old_frame = FrameTime;
	const int old_difficulty = Difficulty_level;
	FrameTime = 0;
	Difficulty_level = 2;
	for (const int profile : profiles) {
#ifdef DXX_BUILD_DESCENT_II
		mission.descent_version = profile;
#endif
		object &robot = create_frame_robot(AIB_RUN_FROM, 100 * F1_0);
		Robot_info[0].field_of_view[Difficulty_level] = -F1_0;
		weapon_info &mine = Weapon_info[PROXIMITY_ID];
		mine = {};
		mine.render_type = WEAPON_RENDER_NONE;
		mine.flash_sound = mine.flash_vclip = -1;
		mine.mass = F1_0;
		mine.lifetime = 20 * F1_0;
		mine.strength[Difficulty_level] = 10 * F1_0;
		N_weapon_types = PROXIMITY_ID + 1;
#ifdef DXX_BUILD_DESCENT_II
		mine.children = -1;
		mine.speedvar = 128;
#endif
		create_n_segment_path(&robot, 5, -1);
		ai_local &local = Ai_local_info[&robot - Objects];
		local.mode = AIM_RUN_FROM_OBJECT;
		local.next_fire = 0;
		local.player_awareness_type = PA_WEAPON_ROBOT_COLLISION;
		local.player_awareness_time = 3 * F1_0;
		local.previous_visibility = 2;
		local.time_since_processed = F1_0;
		robot.ctype.ai_info.CURRENT_STATE = AIS_LOCK;
		robot.ctype.ai_info.GOAL_STATE = AIS_LOCK;
		Believed_player_pos = ConsoleObject->pos;
		do_ai_frame(&robot);
		int mines = 0;
		for (int i = 0; i <= Highest_object_index; ++i)
			if (Objects[i].type == OBJ_WEAPON) {
				require(Objects[i].id == PROXIMITY_ID, "native random-path submode cannot select a D2 super proximity mine");
				++mines;
			}
		if (mines != 1 || local.next_fire != (profile == 1 ? 5 * F1_0 : 4 * F1_0))
			std::fprintf(stderr, "Fleeing profile=%d mines=%d next_fire=%d mode=%d flags=%d\n", profile, mines, local.next_fire, local.mode, robot.ctype.ai_info.flags[4]);
		require(mines == 1 && local.next_fire == (profile == 1 ? 5 * F1_0 : 4 * F1_0),
		        "actual fleeing frame drops one original mine with native five-second cooldown");
		if (profile == 1)
			require(robot.ctype.ai_info.flags[4] == -1, "frame preserves native path submode");
	}
	FrameTime = old_frame;
	Difficulty_level = old_difficulty;
#ifdef DXX_BUILD_DESCENT_II
	Current_mission = nullptr;
#endif
}

static void test_robot_frame_entry()
{
#ifdef DXX_BUILD_DESCENT_II
	Mission mission = {};
	Current_mission = &mission;
	const int profiles[] = { 2, 1, 2 };
#else
	const int profiles[] = { 1 };
#endif
	const fix old_frame = FrameTime;
	FrameTime = F1_0 / 64;
	for (const int profile : profiles) {
#ifdef DXX_BUILD_DESCENT_II
		mission.descent_version = profile;
#endif
		object &skipped = create_frame_robot(AIB_NORMAL, 400 * F1_0);
		ai_local &local = Ai_local_info[&skipped - Objects];
		local.mode = AIM_STILL;
		local.previous_visibility = 1;
		local.player_awareness_type = PA_NEARBY_ROBOT_FIRED;
		skipped.ctype.ai_info.SKIP_AI_COUNT = 2;
		skipped.mtype.phys_info.flags |= PF_USES_THRUST;
		skipped.mtype.phys_info.rotthrust = { 16 * F1_0, 8 * F1_0, 4 * F1_0 };
#ifdef DXX_BUILD_DESCENT_II
		local.next_action_time = 5 * F1_0;
#endif
		const auto skip_rng = d_rand_get_call_count();
		for (int remaining = 1; remaining >= 0; --remaining) {
			do_ai_frame(&skipped);
			require(skipped.ctype.ai_info.SKIP_AI_COUNT == remaining && local.mode == AIM_STILL && local.next_fire == 10 * F1_0 && local.time_since_processed == 0,
			        "skipped native D1 frames do not wake robots or advance AI firing/processing clocks");
			const fix thrust = profile == 1 ? 16 * F1_0 : (remaining ? 15 * F1_0 : 225 * F1_0 / 16);
			require(skipped.mtype.phys_info.rotthrust.x == thrust && ((skipped.mtype.phys_info.flags & PF_USES_THRUST) != 0) == (profile == 1 || remaining != 0),
			        "D1 skip handling preserves thrust while D2 retains its rotational-thrust decay");
#ifdef DXX_BUILD_DESCENT_II
			require(local.next_action_time == 5 * F1_0 - (profile == 2 ? (2 - remaining) * FrameTime : 0),
			        "only D2 actors advance the D2 action clock during skipped frames");
#endif
		}
		require(skip_rng == d_rand_get_call_count(), "skipped AI frames consume no simulation RNG");
		Game_mode = GM_OBSERVER;
		local.next_fire = -F1_0;
		skipped.ctype.ai_info.GOAL_STATE = AIS_FLIN;
		do_ai_frame(&skipped);
		require(local.next_fire == -F1_0 && skipped.ctype.ai_info.GOAL_STATE == AIS_FLIN,
		        "observer frames do not unflinch or tick ordinary robots");
#ifdef DXX_BUILD_DESCENT_II
		object &companion = create_frame_robot(AIB_NORMAL, 400 * F1_0);
		Robot_info[0].companion = 1;
		companion.ctype.ai_info.SKIP_AI_COUNT = 1;
		Ai_local_info[&companion - Objects].next_action_time = F1_0;
		do_ai_frame(&companion);
		require(!companion.ctype.ai_info.SKIP_AI_COUNT && Ai_local_info[&companion - Objects].next_action_time == F1_0 - FrameTime,
		        "optional companion keeps the D2 entry clock in either content profile");
#endif
		for (const fix firing_clock : { F1_0 / 2, -8 * F1_0, -8 * F1_0 + 1 }) {
			object &robot = create_frame_robot(AIB_NORMAL, 400 * F1_0);
			ai_local &clock = Ai_local_info[&robot - Objects];
			Robot_info[0].cloak_type = RI_CLOAKED_EXCEPT_FIRING;
			robot.ctype.ai_info.behavior = 0x86;
			clock.mode = AIM_STILL;
			clock.next_fire = firing_clock;
#ifdef DXX_BUILD_DESCENT_II
			clock.next_fire2 = 3 * F1_0;
#endif
			do_ai_frame(&robot);
			require(clock.next_fire == firing_clock - (firing_clock > -8 * F1_0 ? FrameTime : 0) && clock.time_since_processed == FrameTime,
			        "frame entry preserves the native firing-clock floor and processing-clock order");
			require(robot.ctype.ai_info.behavior == (profile == 1 ? AIB_NORMAL : 0x86) && robot.ctype.ai_info.CLOAKED == (profile == 1),
			        "native D1 frame entry validates source behavior and updates firing-dependent cloaking");
#ifdef DXX_BUILD_DESCENT_II
			require(clock.next_fire2 == (profile == 1 ? 3 * F1_0 : 8 * F1_0), "D1 frame preparation leaves D2-only secondary clocks untouched");
#endif
		}
	}
	Game_mode = 0;
	FrameTime = old_frame;
#ifdef DXX_BUILD_DESCENT_II
	Current_mission = nullptr;
#endif
}

static void test_robot_awareness_frame()
{
#ifdef DXX_BUILD_DESCENT_II
	Mission mission = {};
	Current_mission = &mission;
	const int profiles[] = { 2, 1, 2 };
#else
	const int profiles[] = { 1 };
#endif
	const fix old_frame = FrameTime;
	for (const int profile : profiles) {
#ifdef DXX_BUILD_DESCENT_II
		mission.descent_version = profile;
#endif
		FrameTime = F1_0 / 64;
		object &robot = create_frame_robot(AIB_STILL, 400 * F1_0);
		ai_local &local = Ai_local_info[&robot - Objects];
		local.player_awareness_type = PA_NEARBY_ROBOT_FIRED;
		local.player_awareness_time = FrameTime;
		robot.ctype.ai_info.GOAL_STATE = AIS_LOCK;
		do_ai_frame(&robot);
		require(!local.player_awareness_type && local.player_awareness_time == 2 * F1_0 && robot.ctype.ai_info.GOAL_STATE == AIS_LOCK,
		        "awareness expiry reduces the level before the next frame returns the robot to rest");
		do_ai_frame(&robot);
		require(robot.ctype.ai_info.GOAL_STATE == AIS_REST, "the next unaware frame restores the rest goal");
		FrameTime = 8 * F1_0; // every valid first RNG roll enters the dead-player path branch
		object &follower = create_frame_robot(0x84, 100 * F1_0, 5);
		if (profile == 1) {
			// A valid unfinished path prevents the path follower from independently
			// generating a route and masking the dead-player awareness decision
			follower.ctype.ai_info.hide_index = 0;
			follower.ctype.ai_info.path_length = 2;
			follower.ctype.ai_info.cur_path_index = 1;
			follower.ctype.ai_info.PATH_DIR = 1;
			Point_segs[0].point = follower.pos;
			Point_segs[0].segnum = 0;
			Point_segs[1].point = { 30 * F1_0, 0, 0 };
			Point_segs[1].segnum = 0;
			Point_segs_free_ptr = Point_segs + 2;
		}
		Player_is_dead = 1;
		do_ai_frame(&follower);
		require(profile == 1 ? Point_segs_free_ptr > Point_segs + 2 : Point_segs_free_ptr == Point_segs,
		        "native follow-path robots can re-path toward a dead player while D2 sniper behavior keeps its own policy");
		Player_is_dead = 0;
	}
	Point_segs_free_ptr = Point_segs;
	FrameTime = old_frame;
#ifdef DXX_BUILD_DESCENT_II
	Current_mission = nullptr;
#endif
}

static void test_cloak_world_frame()
{
#ifdef DXX_BUILD_DESCENT_II
	Mission mission = {};
	Current_mission = &mission;
	const int profiles[] = { 2, 1, 2 };
	const int reveal_count = 3;
#else
	const int profiles[] = { 1 };
	const int reveal_count = 1;
#endif
	Game_mode = 0;
	Player_num = 0;
	Players[0].objnum = 0;
	for (int profile : profiles) {
#ifdef DXX_BUILD_DESCENT_II
		mission.descent_version = profile;
#endif
		for (bool cloaked : { false, true })
			for (int reveal = 0; reveal < reveal_count; ++reveal) {
				init_test_corridor();
				GameTime64 = 123 * F1_0;
				ConsoleObject->pos = { 7 * F1_0, 8 * F1_0, 9 * F1_0 };
				Players[0].flags = cloaked ? PLAYER_FLAGS_CLOAKED : 0;
#ifdef DXX_BUILD_DESCENT_II
				if (reveal == 1) Players[0].flags |= PLAYER_FLAGS_HEADLIGHT_ON;
				if (reveal == 2) Players[0].flags |= PLAYER_FLAGS_AFTERBURNER;
				Players[0].afterburner_charge = F1_0;
				Controls.afterburner_state = reveal == 2;
#endif
				for (int i = 0; i < MAX_AI_CLOAK_INFO; ++i) {
					Ai_cloak_info[i].last_position = { i * F1_0, -F1_0, 3 * F1_0 };
					Ai_cloak_info[i].last_time = i * F1_0;
#ifdef DXX_BUILD_DESCENT_II
					Ai_cloak_info[i].last_segment = -1;
#endif
				}
				const auto sim = d_rand_get_call_count(), fx = d_rand_get_stream_call_count(D_RNG_FX);
#ifdef DXX_BUILD_DESCENT_II
				init_ai_frame();
#endif
				const bool refresh = profile == 2 && (!cloaked || reveal != 0);
				for (int i = 0; i < MAX_AI_CLOAK_INFO; ++i) {
					const vms_vector expected = refresh ? ConsoleObject->pos : vms_vector{ i * F1_0, -F1_0, 3 * F1_0 };
					require(Ai_cloak_info[i].last_time == (refresh ? GameTime64 : i * F1_0) &&
					            std::memcmp(&Ai_cloak_info[i].last_position, &expected, sizeof(expected)) == 0,
					        "native D1 retains event-driven cloak memory while ordinary D2 refreshes visible players each frame");
#ifdef DXX_BUILD_DESCENT_II
					require(Ai_cloak_info[i].last_segment == (refresh ? ConsoleObject->segnum : -1), "per-frame cloak segment refresh follows the selected engine policy");
#endif
				}
				require(sim == d_rand_get_call_count() && fx == d_rand_get_stream_call_count(D_RNG_FX), "AI world entry does not consume RNG");
				Num_awareness_events = 0;
				create_awareness_event(ConsoleObject, PA_PLAYER_COLLISION);
				for (const auto &cloak : Ai_cloak_info)
					require(cloak.last_time == GameTime64 && std::memcmp(&cloak.last_position, &ConsoleObject->pos, sizeof(cloak.last_position)) == 0,
					        "real player collision awareness still refreshes cloak memory in both games");
			}
	}
#ifdef DXX_BUILD_DESCENT_II
	Controls.afterburner_state = 0;
	Current_mission = nullptr;
#endif
}

static void test_world_awareness()
{
#ifdef DXX_BUILD_DESCENT_II
	Mission mission = {};
	Current_mission = &mission;
	const int profiles[] = { 2, 1, 2 };
#else
	const int profiles[] = { 1 };
#endif
	// Chain 0-1-2-3-4-5, triangle 1-2-6, and disconnected segment 7
	const int from_zero[] = { 0, 1, 2, 3, 4, 5, 2, 99 };
	const int from_five[] = { 5, 4, 3, 2, 1, 0, 4, 99 };
	for (const int profile : profiles) {
#ifdef DXX_BUILD_DESCENT_II
		mission.descent_version = profile;
#endif
		for (int strength : { 1, 2, 3, 4 })
			for (int initial : { 0, 2, 4 })
				for (bool overlapping : { false, true })
					for (int mode : { 0, GM_MULTI, GM_MULTI | GM_MULTI_ROBOTS }) {
						create_frame_robot(AIB_STILL, 10 * F1_0);
						Highest_segment_index = 7;
						for (int seg = 0; seg < 8; ++seg)
							for (auto &child : Segments[seg].children) child = -1;
						for (int seg = 0; seg < 5; ++seg) {
							Segments[seg].children[0] = seg + 1;
							Segments[seg + 1].children[1] = seg;
						}
						Segments[1].children[2] = 6;
						Segments[6].children[0] = 1;
						Segments[2].children[2] = 6;
						Segments[6].children[1] = 2;
						int roles = 1;
#ifdef DXX_BUILD_DESCENT_II
						roles = 2;
						Robot_info[1] = {};
						Robot_info[1].companion = 1;
						N_robot_types = 2;
#endif
						Highest_object_index = 8 * roles;
						for (int i = 1; i <= Highest_object_index; ++i) {
							Objects[i] = {};
							Objects[i].type = OBJ_ROBOT;
							Objects[i].id = (i - 1) / 8;
							Objects[i].control_type = CT_AI;
							Objects[i].segnum = (i - 1) % 8;
							Objects[i].ctype.ai_info.flags[4] = -1;
							Ai_local_info[i] = {};
							Ai_local_info[i].player_awareness_type = initial;
							Ai_local_info[i].player_awareness_time = F1_0 / 2;
						}
						Boss_dying = 0;
						Num_awareness_events = 0;
						create_awareness_event(&Objects[1], strength);
						if (overlapping) create_awareness_event(&Objects[6], 3);
						require(Num_awareness_events == (overlapping ? 2 : 1), "publish real events before the world update");
						// Populate in single-player, then exercise the delivery gate alone
						Game_mode = mode;
						const auto rng = d_rand_get_call_count();
						const auto fx = d_rand_get_stream_call_count(D_RNG_FX);
#ifdef DXX_BUILD_DESCENT_II
						if (profile == 2) {
							const ai_local before = Ai_local_info[1];
							require(!d1_in_d2_ai_deliver_awareness() && Num_awareness_events == (overlapping ? 2 : 1) &&
							            !std::memcmp(&before, &Ai_local_info[1], sizeof(before)),
							        "inactive native world operation leaves queued events and actor state untouched");
						}
#endif
						do_ai_frame_all();
						for (int i = 1; i <= Highest_object_index; ++i) {
							const int seg = Objects[i].segnum;
							const int depth = profile == 1 && Objects[i].id == 0 ? 4 : 3;
							int propagated = from_zero[seg] <= depth ? (strength == 4 && seg != 0 ? 3 : strength) : 0;
							if (overlapping && from_five[seg] <= depth) propagated = (std::max) (propagated, 3);
							if (mode == GM_MULTI && !(profile == 1 && Objects[i].id == 0)) propagated = 0;
							require(Ai_local_info[i].player_awareness_type == (std::max) (initial, propagated),
							        "world delivery uses native four-edge or companion/D2 three-edge propagation and maximum event strength");
							require(Ai_local_info[i].player_awareness_time == (propagated > initial ? PLAYER_AWARENESS_INITIAL_TIME : F1_0 / 2),
							        "only stronger world awareness refreshes its timer");
							require(Objects[i].ctype.ai_info.flags[4] == -1, "awareness delivery preserves native submode and existing engine flags");
							Ai_local_info[i].player_awareness_type = 0;
							Ai_local_info[i].player_awareness_time = F1_0 / 4;
						}
						require(!Num_awareness_events, "mixed-role world consumes the shared queue once");
						do_ai_frame_all();
						for (int i = 1; i <= Highest_object_index; ++i)
							require(!Ai_local_info[i].player_awareness_type && Ai_local_info[i].player_awareness_time == F1_0 / 4,
							        "an empty next world update cannot redeliver the previous events");
						require(rng == d_rand_get_call_count() && fx == d_rand_get_stream_call_count(D_RNG_FX),
						        "world propagation and delivery consume neither SIM nor FX RNG");
					}
	}
#ifdef DXX_BUILD_DESCENT_II
	Current_mission = nullptr;
#endif
	Game_mode = 0;
	init_test_corridor();
}

static void test_awareness_event_creation()
{
#ifdef DXX_BUILD_DESCENT_II
	Mission mission = {};
	Current_mission = &mission;
	const int profiles[] = { 2, 1, 2 };
#else
	const int profiles[] = { 1 };
#endif
	const auto old_time = GameTime64;
	const int queued_counts[] = {
		0, 63,
#ifdef NDEBUG
		64 // Native D1 debug builds assert on a full queue
#endif
	};
	for (int profile : profiles) {
#ifdef DXX_BUILD_DESCENT_II
		mission.descent_version = profile;
#endif
		for (int mode : { 0, GM_MULTI, GM_MULTI | GM_MULTI_ROBOTS, GM_MULTI | GM_MULTI_ROBOTS | GM_OBSERVER })
			for (int type : { 1, 2, 3, 4 })
				for (int source_kind : { 0, 1, 2 })
					for (int queued : queued_counts)
						for (int agitation : { 0, 99, 100 })
							for (unsigned seed : { 0u, 1u, 12345u }) {
								create_frame_robot(AIB_STILL, 10 * F1_0);
								GameTime64 = 50 * F1_0;
								const int weapon = obj_create(OBJ_WEAPON, source_kind == 1 ? VULCAN_ID : 0, 1, &ConsoleObject->pos,
								                              &vmd_identity_matrix, F1_0, CT_WEAPON, MT_NONE, RT_NONE);
								require(weapon > 0, "create a real awareness-event source");
								object *source = source_kind == 2 ? ConsoleObject : &Objects[weapon];
								Num_awareness_events = 0;
								awareness_event expected_queue[64];
								std::memset(Awareness_events, 0x5a, sizeof(expected_queue));
								for (int i = 0; i < queued; ++i) create_awareness_event(ConsoleObject, 1);
								require(Num_awareness_events == queued, "populate the shared queue through actual event creation");
								std::memcpy(expected_queue, Awareness_events, sizeof(expected_queue));
								for (int i = 0; i < 8; ++i) {
									Ai_cloak_info[i].last_position = { i * F1_0, -F1_0, 3 * F1_0 };
									Ai_cloak_info[i].last_time = i * F1_0;
#ifdef DXX_BUILD_DESCENT_II
									Ai_cloak_info[i].last_segment = -1;
#endif
								}
								Believed_player_pos = { -F1_0, 0, 0 };
								Overall_agitation = agitation;
								Game_mode = mode;
								d_srand(seed);
								const int first = d_rand(), second = d_rand();
								d_srand(seed);
								const bool enabled = (profile == 1 || !(mode & GM_MULTI) || (mode & GM_MULTI_ROBOTS)) &&
								                     !((mode & GM_OBSERVER) && source == ConsoleObject);
								const bool filtered = source_kind == 1 && (type == 2 || type == 4) && queued < 64;
								const bool accepted = enabled && (!filtered || first <= 3276);
								const bool appended = accepted && queued < 64;
								const bool refreshed = enabled && type != 1;
								const int expected_draws = enabled ? (filtered ? 1 : 0) + (accepted ? 1 : 0) : 0;
								const int agitation_roll = filtered ? second : first;
								const int expected_agitation = accepted ? (std::min) (100, agitation + (((agitation_roll * (type + 4)) >> 15) > 4)) : agitation;
								if (appended) {
									expected_queue[queued].segnum = source->segnum;
									expected_queue[queued].type = type;
									expected_queue[queued].pos = source->pos;
								}
#ifdef DXX_BUILD_DESCENT_II
								input_demo_set_awareness_source("event_fixture", source - Objects, type);
#endif
								const auto sim = d_rand_get_call_count(), fx = d_rand_get_stream_call_count(D_RNG_FX);
#ifdef DXX_BUILD_DESCENT_II
								if (profile == 2) {
									const char *pending_tag;
									int pending_source, pending_auxiliary;
									require(!d1_in_d2_ai_create_awareness_event(source, type), "native event operation declines ordinary D2");
									input_demo_consume_awareness_source(&pending_tag, &pending_source, &pending_auxiliary);
									require(!std::strcmp(pending_tag, "event_fixture") && pending_source == source - Objects && pending_auxiliary == type &&
									            sim == d_rand_get_call_count() && fx == d_rand_get_stream_call_count(D_RNG_FX),
									        "inactive event operation preserves pending diagnostic correlation and RNG");
									input_demo_set_awareness_source(pending_tag, pending_source, pending_auxiliary);
								}
#endif
								create_awareness_event(source, type);
								if (Num_awareness_events != queued + appended || std::memcmp(Awareness_events, expected_queue, sizeof(expected_queue)))
									std::fprintf(stderr, "Event case: profile=%d mode=%d type=%d source=%d queued=%d seed=%u expected_count=%d actual_count=%d\n",
									             profile, mode, type, source_kind, queued, seed, queued + appended, Num_awareness_events);
								require(Num_awareness_events == queued + appended && !std::memcmp(Awareness_events, expected_queue, sizeof(expected_queue)),
								        "event creation preserves source admission, payload, Vulcan filtering and queue capacity");
								require(Overall_agitation == expected_agitation && sim + expected_draws == d_rand_get_call_count() &&
								            fx == d_rand_get_stream_call_count(D_RNG_FX),
								        "event creation preserves exact SIM draw order and agitation saturation, including a full queue");
								for (int i = 0; i < 8; ++i) {
									const vms_vector position = refreshed ? ConsoleObject->pos : vms_vector{ i * F1_0, -F1_0, 3 * F1_0 };
									require(!std::memcmp(&Ai_cloak_info[i].last_position, &position, sizeof(position)) &&
									            Ai_cloak_info[i].last_time == (refreshed ? GameTime64 : i * F1_0),
									        "cloak belief refresh precedes impact filtering and queue capacity checks");
#ifdef DXX_BUILD_DESCENT_II
									require(Ai_cloak_info[i].last_segment == (refreshed ? ConsoleObject->segnum : -1), "common refresh also maintains the engine actor segment cache");
#endif
								}
								const vms_vector belief = refreshed ? ConsoleObject->pos : vms_vector{ -F1_0, 0, 0 };
								require(!std::memcmp(&Believed_player_pos, &belief, sizeof(belief)), "event refresh updates the control-center belief at the native boundary");
#ifdef DXX_BUILD_DESCENT_II
								const char *tag;
								int source_index, auxiliary;
								input_demo_consume_awareness_source(&tag, &source_index, &auxiliary);
								require(!std::strcmp(tag, "unset") && source_index == -1 && auxiliary == -1,
								        "event diagnostics consume their source correlation even when the event is rejected");
#endif
							}
	}
	Num_awareness_events = Overall_agitation = Game_mode = 0;
	GameTime64 = old_time;
#ifdef DXX_BUILD_DESCENT_II
	Current_mission = nullptr;
#endif
}

static void test_robot_hit_response()
{
#ifdef DXX_BUILD_DESCENT_II
	Mission mission = {};
	Current_mission = &mission;
	const int profiles[] = { 2, 1, 2 };
#else
	const int profiles[] = { 1 };
#endif
	for (int profile : profiles) {
#ifdef DXX_BUILD_DESCENT_II
		mission.descent_version = profile;
#endif
		for (int behavior : { 0x80, 0x81, 0x82, 0x83, 0x84, 0x85, 0, 5 })
			for (int type : { 1, 2, 3, 4 })
				for (int control : { CT_AI, CT_NONE }) {
					int roles = 1;
#ifdef DXX_BUILD_DESCENT_II
					roles = 2;
#endif
					for (int companion = 0; companion < roles; ++companion) {
						object &robot = create_frame_robot(AIB_STILL, 10 * F1_0);
#ifdef DXX_BUILD_DESCENT_II
						Robot_info[0].companion = companion;
#endif
						robot.control_type = control;
						robot.ctype.ai_info.behavior = behavior;
						robot.ctype.ai_info.flags[4] = 1;
						ai_local &local = Ai_local_info[&robot - Objects];
						local.mode = AIM_FOLLOW_PATH;
						object expected = robot;
						ai_local expected_local = local;
						const bool native = profile == 1 && !companion;
						const bool reacts = control == CT_AI && (type == PA_WEAPON_ROBOT_COLLISION || type == PA_PLAYER_COLLISION);
						if (native && reacts && behavior == 0) expected_local.mode = AIM_CHASE_OBJECT;
						if (native && reacts && behavior == 5) expected.ctype.ai_info.flags[4] = 0;
						d_srand(12345);
						require(d_rand() >= 12288, "hit fixture selects the ordinary D2 no-path branch");
						d_srand(12345);
						const auto sim = d_rand_get_call_count(), fx = d_rand_get_stream_call_count(D_RNG_FX);
#ifdef DXX_BUILD_DESCENT_II
						if (!native || control != CT_AI)
							require(!d1_in_d2_ai_robot_hit(&robot, type), "native hit operation declines inactive actors");
#endif
						do_ai_robot_hit(&robot, type);
						require(!std::memcmp(&robot, &expected, sizeof(robot)) && !std::memcmp(&local, &expected_local, sizeof(local)),
						        "actual hit response preserves the native mode-code quirk and engine actor behavior");
						require(d_rand_get_call_count() == sim + (!native && reacts && behavior == AIB_STILL) &&
						            d_rand_get_stream_call_count(D_RNG_FX) == fx && Point_segs_free_ptr == Point_segs,
						        "native hit response consumes no RNG or paths while companions retain the D2 decision draw");
					}
				}
	}
#ifdef DXX_BUILD_DESCENT_II
	Current_mission = nullptr;
#endif
}

static void test_world_camera_completion()
{
#ifdef DXX_BUILD_DESCENT_II
	Mission mission = {};
	Current_mission = &mission;
	const int old_tick = d_tick_count;
	for (int profile : { 2, 1, 2 }) {
		mission.descent_version = profile;
		for (int camera_state : { 0, 1, 2, 3 }) {
			object &native = create_frame_robot(0x82, 10 * F1_0);
			Robot_info[1] = {};
			Robot_info[1].companion = 1;
			N_robot_types = 2;
			const int companion = obj_create(OBJ_ROBOT, 1, 0, &native.pos, &native.orient, F1_0, CT_AI, MT_NONE, RT_NONE);
			const int camera = obj_create(OBJ_WEAPON, 0, 0, &native.pos, &native.orient, F1_0, CT_WEAPON, MT_NONE, RT_NONE);
			require(companion > 0 && camera > 0, "create actors for the real world completion phase");
			native.ctype.ai_info.flags[4] = -1;
			Objects[companion].ctype.ai_info.SUB_FLAGS = -1;
			if (camera_state == 2) Objects[camera].type = OBJ_NONE;
			Ai_last_missile_camera = camera_state ? camera : -1;
			d_tick_count = camera_state == 3 ? 16 : 1;
			Boss_dying = 0;
			Num_awareness_events = 0;
			const auto sim = d_rand_get_call_count(), fx = d_rand_get_stream_call_count(D_RNG_FX);
			if (profile == 2)
				require(!d1_in_d2_ai_finish_world_frame() && Ai_last_missile_camera == (camera_state ? camera : -1) &&
				            native.ctype.ai_info.flags[4] == -1 && Objects[companion].ctype.ai_info.SUB_FLAGS == -1,
				        "inactive world completion leaves camera and actor state to D2");
			do_ai_frame_all();
			const bool retired = camera_state >= 2;
			require(Ai_last_missile_camera == (camera_state && !retired ? camera : -1), "camera reference retires at the existing validity/tick boundary");
			require(native.ctype.ai_info.flags[4] == (profile == 1 || !retired ? -1 : ~SUB_FLAGS_CAMERA_AWAKE),
			        "world completion preserves native hide submode while ordinary D2 clears its camera bit");
			require(Objects[companion].ctype.ai_info.SUB_FLAGS == (retired ? ~SUB_FLAGS_CAMERA_AWAKE : -1),
			        "companion camera retirement is identical in both content profiles");
			require(sim == d_rand_get_call_count() && fx == d_rand_get_stream_call_count(D_RNG_FX), "camera completion consumes no simulation or effect RNG");
		}
	}
	Ai_last_missile_camera = -1;
	d_tick_count = old_tick;
	Current_mission = nullptr;
#endif
}

static void test_missile_camera_awareness()
{
#ifdef DXX_BUILD_DESCENT_II
	Mission mission = {};
	Current_mission = &mission;
	const int old_tick = d_tick_count;
	for (const int profile : { 2, 1, 2 }) {
		mission.descent_version = profile;
		for (const int blocked : { 0, 1 })
			for (const int guided : { 0, 1 })
				for (const int stale : { 0, 1 }) {
					object &native = create_frame_robot(0x82, -5 * F1_0, 1);
					ConsoleObject->pos = { 0, 0, -5 * F1_0 };
					obj_relink(0, 0);
					native.pos = { -2 * F1_0, 0, 20 * F1_0 };
					obj_relink(&native - Objects, 1);
					Robot_info[1] = {};
					Robot_info[1].companion = 1;
					N_robot_types = 2;
					vms_vector point = { 2 * F1_0, 0, 20 * F1_0 };
					const int companion = obj_create(OBJ_ROBOT, 1, 1, &point, &vmd_identity_matrix, F1_0, CT_AI, MT_NONE, RT_NONE);
					point = {};
					const int camera = obj_create(OBJ_WEAPON, guided ? GUIDEDMISS_ID : CONCUSSION_ID, 0, &point, &vmd_identity_matrix, F1_0 / 4, CT_WEAPON, MT_NONE, RT_NONE);
					require(companion > 0 && camera > 0, "create real camera and companion actors");
					Objects[camera].ctype.laser_info.parent_type = OBJ_PLAYER;
					Objects[camera].ctype.laser_info.parent_num = 0;
					Objects[camera].ctype.laser_info.parent_signature = ConsoleObject->signature;
					if (stale) Objects[camera].ctype.laser_info.parent_signature++;
					Missile_viewer = guided ? nullptr : &Objects[camera];
					Missile_viewer_sig = Objects[camera].signature;
					Guided_missile[0] = guided ? &Objects[camera] : nullptr;
					Guided_missile_sig[0] = Objects[camera].signature + stale;
					Ai_last_missile_camera = -1;
					if (blocked) {
						Segments[0].children[4] = -1;
						Segments[1].children[5] = -1;
					}
					Ai_local_info[&native - Objects] = {};
					Ai_local_info[companion] = {};
					native.ctype.ai_info.flags[4] = 1; // Native hide submode, not D2 camera flags
					Objects[companion].ctype.ai_info.SUB_FLAGS = 0;
					const object before = native;
					const ai_local local_before = Ai_local_info[&native - Objects];
					const auto sim = d_rand_get_call_count(), fx = d_rand_get_stream_call_count(D_RNG_FX);
					for (int tick = 0; tick < 4; ++tick) {
						d_tick_count = tick;
						wake_up_missile_camera_robots();
					}
					const bool awake = !blocked && !stale;
					require(Ai_local_info[companion].player_awareness_type == (awake ? PA_WEAPON_ROBOT_COLLISION : 0) &&
					            Objects[companion].ctype.ai_info.SUB_FLAGS == (awake ? SUB_FLAGS_CAMERA_AWAKE : 0),
					        "optional companion retains D2 camera wake behavior and visibility/signature rejection");
					if (profile == 1)
						require(!std::memcmp(&native, &before, sizeof(native)) && !std::memcmp(&Ai_local_info[&native - Objects], &local_before, sizeof(local_before)),
						        "camera update leaves every native enemy object/AI byte intact, including hide submode");
					else
						require(Ai_local_info[&native - Objects].player_awareness_type == (awake ? PA_WEAPON_ROBOT_COLLISION : 0), "ordinary D2 enemy camera wake remains active");
					require(sim == d_rand_get_call_count() && fx == d_rand_get_stream_call_count(D_RNG_FX), "camera wake consumes neither RNG stream");
				}
	}
	Missile_viewer = Guided_missile[0] = nullptr;
	Missile_viewer_sig = Ai_last_missile_camera = -1;
	d_tick_count = old_tick;
	Current_mission = nullptr;
#endif
}

#include "missile_camera_ownership_fixture.hpp"

static void test_companion_physics()
{
#ifdef DXX_BUILD_DESCENT_II
	Mission mission = {};
	Current_mission = &mission;
	nlohmann::json expected;
	const fix old_frame = FrameTime;
	FrameTime = F1_0 / 16;
	for (const int profile : { 2, 1, 2 }) {
		mission.descent_version = profile;
		auto trace = nlohmann::json::array();
		for (const int free_spin : { 0, 1 })
			for (const int thrust : { 0, 1 })
				for (const int bounce : { 0, 1 }) {
					object &robot = create_frame_robot(AIB_NORMAL, 0, 1);
					Robot_info[0].companion = 1;
					ConsoleObject->pos = { -8 * F1_0, -8 * F1_0, -8 * F1_0 };
					ConsoleObject->size = F1_0 / 4;
					robot.pos = { 8 * F1_0, 0, 0 };
					robot.mtype.phys_info = {};
					robot.mtype.phys_info.mass = F1_0;
					robot.mtype.phys_info.drag = F1_0 / 8;
					robot.mtype.phys_info.rotvel = { F1_0 / 2, F1_0 / 4, 0 };
					robot.mtype.phys_info.rotthrust.x = thrust * F1_0 / 8;
					robot.mtype.phys_info.velocity.x = 32 * F1_0;
					robot.mtype.phys_info.flags = (free_spin ? PF_FREE_SPINNING : 0) | (thrust ? PF_USES_THRUST : 0) | (bounce ? PF_BOUNCE : 0);
					d_srand(177);
					d_rand_reset_call_count();
					vms_vector force = { 16 * F1_0, 0, 0 };
					phys_apply_rot(&robot, &force);
					for (int frame = 0; frame < 8; ++frame) {
						robot.last_pos = robot.pos;
						do_physics_sim(&robot);
						const auto &p = robot.mtype.phys_info;
						const auto &o = robot.orient;
						trace.push_back({ free_spin, thrust, bounce, frame, +robot.pos.x, +robot.pos.y, +robot.pos.z,
						                  p.velocity.x, p.velocity.y, p.velocity.z, p.rotvel.x, p.rotvel.y, p.rotvel.z,
						                  o.rvec.x, o.rvec.y, o.rvec.z, o.uvec.x, o.uvec.y, o.uvec.z, o.fvec.x, o.fvec.y, o.fvec.z,
						                  +robot.ctype.ai_info.SKIP_AI_COUNT, d_rand_get_call_count() });
					}
				}
		if (expected.is_null()) expected = trace;
		else require(trace == expected, "optional companion hit, rotation, bounce and motion remain D2 across content profiles");
	}
	FrameTime = old_frame;
	Current_mission = nullptr;
#endif
}

static void test_robot_navigation_preparation()
{
#ifdef DXX_BUILD_DESCENT_II
	Mission mission = {};
	Current_mission = &mission;
	const int profiles[] = { 2, 1, 2 };
#else
	const int profiles[] = { 1 };
#endif
	const fix old_frame = FrameTime;
	for (const int profile : profiles) {
#ifdef DXX_BUILD_DESCENT_II
		mission.descent_version = profile;
#endif
		for (const int agitation : { 0, 80 }) {
			FrameTime = F1_0 / 64;
			object &hider = create_frame_robot(0x82, 400 * F1_0);
			ai_local &local = Ai_local_info[&hider - Objects];
			local.retry_count = 4;
			hider.mtype.phys_info.velocity = { F1_0, F1_0, F1_0 };
			Overall_agitation = agitation;
			d_srand(1);
			do_ai_frame(&hider);
			require(!local.retry_count && !local.consecutive_retries && vm_vec_mag(&hider.mtype.phys_info.velocity) == 0,
			        "stuck hide/behind robots complete recovery and clear their velocity");
			require((Point_segs_free_ptr > Point_segs) == (profile == 1),
			        "native D1 hide recovery creates a route while D2 behind recovery only recenters");
			if (profile == 1 && agitation == 80)
				require(local.mode == AIM_FOLLOW_PATH && local.goal_segment == ConsoleObject->segnum,
				        "an agitated stuck D1 hider chooses a route toward the player");
		}
		object &remote = create_frame_robot(AIB_NORMAL, 400 * F1_0);
		ai_local &remote_local = Ai_local_info[&remote - Objects];
		remote_local.retry_count = 4;
		remote_local.consecutive_retries = 6;
		Game_mode = GM_MULTI | GM_MULTI_ROBOTS;
		const auto remote_rng = d_rand_get_call_count();
		do_ai_frame(&remote);
		require(remote_local.retry_count == 4 && remote_local.consecutive_retries == 3 && Point_segs_free_ptr == Point_segs && d_rand_get_call_count() == remote_rng,
		        "ordinary multiplayer robots skip local recovery and decay consecutive retries");

		object &follower = create_frame_robot(0x84, 100 * F1_0, 5);
		FrameTime = 2 * F1_0;
		Overall_agitation = 100;
		d_srand(1);
		do_ai_frame(&follower);
		require((Point_segs_free_ptr > Point_segs) == (profile == 1),
		        "D1 follow-path robots participate in agitation path selection while D2 snipers do not");

		FrameTime = F1_0 / 64;
		object &factory_robot = create_frame_robot(AIB_NORMAL, 400 * F1_0);
		ai_static &factory_state = factory_robot.ctype.ai_info;
		ai_local &factory_local = Ai_local_info[&factory_robot - Objects];
		factory_local.mode = AIM_FOLLOW_PATH;
		factory_local.player_awareness_type = PA_NEARBY_ROBOT_FIRED;
		factory_local.player_awareness_time = F1_0;
		factory_state.hide_index = 0;
		factory_state.path_length = 2;
		factory_state.cur_path_index = 1;
		factory_state.PATH_DIR = 1;
		Point_segs[0].point = factory_robot.pos;
		Point_segs[0].segnum = 0;
		Point_segs[1].point = ConsoleObject->pos;
		Point_segs[1].segnum = 1;
		Point_segs_free_ptr = Point_segs + 2;
		Station[0].Enabled = 0;
#ifdef DXX_BUILD_DESCENT_II
		Segment2s[0].special = SEGMENT_IS_ROBOTMAKER;
		Segment2s[0].value = 0;
#else
		Segments[0].special = SEGMENT_IS_ROBOTMAKER;
		Segments[0].value = 0;
#endif
		do_ai_frame(&factory_robot);
		require(factory_local.player_awareness_time == F1_0 - (profile == 1 ? 0 : FrameTime),
		        "D1 exits even a disabled robot factory before awareness decay while D2 checks factory activation");
#ifdef DXX_BUILD_DESCENT_II
		Segment2s[0].special = SEGMENT_IS_NOTHING;
		object &companion = create_frame_robot(AIB_NORMAL, 100 * F1_0);
		Robot_info[0].companion = 1;
		Overall_agitation = 100;
		Ai_local_info[&companion - Objects].retry_count = 4;
		const object untouched = companion;
		const ai_local untouched_local = Ai_local_info[&companion - Objects];
		const auto inactive_rng = d_rand_get_call_count();
		const auto inactive_fx = d_rand_get_stream_call_count(D_RNG_FX);
		require(!d1_in_d2_ai_run_frame(&companion) &&
		            !std::memcmp(&companion, &untouched, sizeof(companion)) &&
		            !std::memcmp(&Ai_local_info[&companion - Objects], &untouched_local, sizeof(untouched_local)) &&
		            Point_segs_free_ptr == Point_segs && inactive_rng == d_rand_get_call_count() && inactive_fx == d_rand_get_stream_call_count(D_RNG_FX),
		        "optional companions fall through the D1 frame without state, path or RNG mutation");
#else
		Segments[0].special = SEGMENT_IS_NOTHING;
#endif
	}
	Game_mode = 0;
	Overall_agitation = 0;
	Point_segs_free_ptr = Point_segs;
	FrameTime = old_frame;
#ifdef DXX_BUILD_DESCENT_II
	Current_mission = nullptr;
#endif
}

static object &create_firing_robot()
{
	object &robot = create_frame_robot(AIB_NORMAL, 100 * F1_0);
	Robot_info[0].n_guns = 2;
	Robot_info[0].weapon_type = 0;
	Robot_info[0].firing_wait[Difficulty_level] = F1_0;
	Robot_info[0].rapidfire_count[Difficulty_level] = 3;
	Ai_local_info[&robot - Objects].next_fire = 0;
	N_weapon_types = 2;
	for (int i = 0; i < N_weapon_types; ++i) {
		weapon_info &info = Weapon_info[i];
		std::memset(&info, 0, sizeof(info));
		info.render_type = WEAPON_RENDER_NONE;
		info.flash_sound = info.flash_vclip = -1;
		info.mass = F1_0;
		info.lifetime = 10 * F1_0;
		info.strength[Difficulty_level] = 10 * F1_0;
		info.speed[Difficulty_level] = 40 * F1_0;
#ifdef DXX_BUILD_DESCENT_II
		info.speedvar = 128;
		info.children = -1;
#endif
	}
	Believed_player_pos = ConsoleObject->pos;
	Num_awareness_events = 0;
	return robot;
}

static void fire_test_robot(object &robot, vms_vector &gun)
{
#ifdef DXX_BUILD_DESCENT_II
	ai_fire_laser_at_player(&robot, &gun, robot.ctype.ai_info.CURRENT_GUN, &Believed_player_pos);
#else
	ai_fire_laser_at_player(&robot, &gun);
#endif
}

static void decide_test_robot_fire(object &robot, vms_vector &gun, vms_vector direction, int visibility, int animates)
{
	ai_do_actual_firing_stuff(&robot, &robot.ctype.ai_info, &Ai_local_info[&robot - Objects], &Robot_info[robot.id],
	                          &direction, 100 * F1_0, &gun, visibility, animates
#ifdef DXX_BUILD_DESCENT_II
	                          ,
	                          robot.ctype.ai_info.CURRENT_GUN
#endif
	);
}

static int count_test_projectiles()
{
	int count = 0;
	for (int i = 0; i <= Highest_object_index; ++i)
		if (Objects[i].type == OBJ_WEAPON) ++count;
	return count;
}

static void test_robot_firing()
{
#ifdef DXX_BUILD_DESCENT_II
	Mission mission = {};
	Current_mission = &mission;
	// Imported D1 is covered through the complete frame comparison runner
	// These direct engine-helper checks retain native D1 and ordinary D2 baselines
	const int profiles[] = { 2 };
#else
	const int profiles[] = { 1 };
#endif
	const int old_difficulty = Difficulty_level;
	const fix64 old_teleport = Last_teleport_time;
	Difficulty_level = 2;
	for (const int profile : profiles) {
#ifdef DXX_BUILD_DESCENT_II
		mission.descent_version = profile;
#endif
		for (const int flags : { 0, 1, 4 }) {
			object &robot = create_firing_robot();
			robot.ctype.ai_info.flags[4] = flags;
			vms_vector gun = { F1_0, 0, F1_0 };
			d_srand(1);
			const auto before_rng = d_rand_get_call_count();
			fire_test_robot(robot, gun);
			const bool fired = profile == 1 || flags != 4;
			require(count_test_projectiles() == (fired ? 1 : 0) && Num_awareness_events == (fired ? 1 : 0),
			        "D1 firing does not interpret hide-state storage as D2 camera flags; each shot publishes one awareness event");
			require(Ai_local_info[&robot - Objects].next_fire == (fired ? F1_0 / 8 : 0), "robot shots advance the burst clock once");
			if (profile == 1)
				require(d_rand_get_call_count() == before_rng + 5, "D1 firing consumes four aim draws and one awareness draw");
			if (fired) {
				const object &shot = Objects[Highest_object_index];
				require(shot.type == OBJ_WEAPON && shot.id == 0 && shot.ctype.laser_info.parent_num == &robot - Objects &&
				            shot.pos.x == gun.x && shot.pos.z == gun.z && shot.mtype.phys_info.velocity.z > 0,
				        "actual robot projectile retains its source weapon, parent, gun origin and forward velocity");
			}
		}
		for (int suppression = 0; suppression < 4; ++suppression) {
			object &robot = create_firing_robot();
			if (suppression == 0) cheats.robotfiringsuspended = 1;
			if (suppression == 1) robot.control_type = CT_MORPH;
			if (suppression == 2) Player_exploded = 1;
			if (suppression == 3) {
				Players[Player_num].flags |= PLAYER_FLAGS_CLOAKED;
				Ai_cloak_info[&robot - Objects].last_time = GameTime64 - CLOAK_TIME_MAX / 2;
			}
			vms_vector gun = { F1_0, 0, F1_0 };
			d_srand(1);
			const auto before_rng = d_rand_get_call_count();
			fire_test_robot(robot, gun);
			require(count_test_projectiles() == 0 && Num_awareness_events == 0 && d_rand_get_call_count() == before_rng + (suppression == 3 ? 1 : 0),
			        "suppressed robot shots preserve native gate and RNG order");
			require(Ai_local_info[&robot - Objects].next_fire == (suppression == 3 ? F1_0 / 8 : 0),
			        "only cloak suppression advances the native firing clock");
		}
		object &boss = create_firing_robot();
		Robot_info[0].boss_flag = 1;
		Last_teleport_time = 10 * F1_0;
		vms_vector gun = { F1_0, 0, F1_0 };
		fire_test_robot(boss, gun);
		require(Last_teleport_time == 10 * F1_0 - (profile == 1 ? Boss_teleport_interval / 2 : 0),
		        "a native D1 boss shot advances eligibility for its next teleport");

		for (const int animates : { 0, 1 }) {
			object &robot = create_firing_robot();
			Ai_local_info[&robot - Objects].next_fire = F1_0;
			decide_test_robot_fire(robot, gun, vmd_identity_matrix.fvec, 2, animates);
			require(count_test_projectiles() == (profile == 1 && !animates ? 1 : 0),
			        "native firing readiness distinguishes animation eligibility from D2 inner cooldown checks");
		}
		for (const fix forward_dot : { 7 * F1_0 / 8 - 1, 7 * F1_0 / 8 }) {
			object &robot = create_firing_robot();
			Robot_info[0].boss_flag = 1;
			vms_vector direction = { 0, 0, forward_dot };
			decide_test_robot_fire(robot, gun, direction, 2, 0);
			require(count_test_projectiles() == (profile == 2 || forward_dot == 7 * F1_0 / 8 ? 1 : 0),
			        "D1 bosses require the native direct-fire cone; D2 retains its wider boss cone");
		}
		object &no_gun = create_firing_robot();
		vms_vector empty_gun = {};
		const auto null_rng = d_rand_get_call_count();
		decide_test_robot_fire(no_gun, empty_gun, vmd_identity_matrix.fvec, 2, 0);
		require(count_test_projectiles() == 0 && no_gun.ctype.ai_info.CURRENT_GUN == 1 && no_gun.ctype.ai_info.GOAL_STATE == AIS_RECO && d_rand_get_call_count() == null_rng,
		        "a null direct gun origin preserves recoil and gun cycling without firing or RNG");
		for (const int visible : { 0, 1 }) {
			object &robot = create_firing_robot();
			Weapon_info[0].homing_flag = 1;
			Hit_pos = { 0, 0, 100 * F1_0 };
#ifdef DXX_BUILD_DESCENT_II
			Dist_to_last_fired_upon_player_pos = 1000 * F1_0;
			Ai_local_info[&robot - Objects].next_fire2 = F1_0;
#endif
			decide_test_robot_fire(robot, gun, vmd_identity_matrix.fvec, visible, 0);
			require(count_test_projectiles() == (profile == 1 ? 1 : 0) && robot.ctype.ai_info.CURRENT_GUN == 1,
			        "native homing fire uses the primary clock even at gun zero and advances to the next gun");
		}
		for (const int visible : { 0, 1 })
			for (const fix forward_dot : { F1_0 / 2 - 1, F1_0 / 2, 7 * F1_0 / 8 }) {
				object &robot = create_firing_robot();
				robot.ctype.ai_info.GOAL_STATE = AIS_REST;
				vms_vector direction = { 0, 0, forward_dot };
#ifdef DXX_BUILD_DESCENT_II
				Dist_to_last_fired_upon_player_pos = 0;
#endif
				const auto prepare_rng = d_rand_get_call_count();
				do_firing_stuff(&robot, visible, &direction);
				const int expected = profile == 1 && !visible ? AIS_REST : forward_dot >= 7 * F1_0 / 8 ? AIS_FIRE
				                                                       : forward_dot >= F1_0 / 2       ? AIS_LOCK
				                                                                                       : AIS_REST;
				require(robot.ctype.ai_info.GOAL_STATE == expected && count_test_projectiles() == 0 && prepare_rng == d_rand_get_call_count(),
				        "D1 lock/fire preparation requires sight while D2 retains the recent-target shortcut");
				require(Ai_local_info[&robot - Objects].player_awareness_type == (expected == AIS_FIRE ? PA_NEARBY_ROBOT_FIRED : 0),
				        "fire preparation raises awareness only when selecting the fire goal");
			}
#ifdef DXX_BUILD_DESCENT_II
		object &companion = create_firing_robot();
		Robot_info[0].companion = 1;
		Robot_info[0].weapon_type2 = 1;
		Robot_info[0].firing_wait2[Difficulty_level] = 2 * F1_0;
		ai_local &local = Ai_local_info[&companion - Objects];
		local.next_fire = F1_0;
		local.next_fire2 = 0;
		require(ready_to_fire(&Robot_info[0], &local), "companion secondary readiness is independent of the world's content profile");
		const object before_robot = companion;
		const ai_local before_local = local;
		const auto inactive_rng = d_rand_get_call_count();
		vms_vector direction = vmd_identity_matrix.fvec;
		require(!d1_in_d2_ai_run_frame(&companion) &&
		            !std::memcmp(&before_robot, &companion, sizeof(companion)) && !std::memcmp(&before_local, &local, sizeof(local)) &&
		            count_test_projectiles() == 0 && Num_awareness_events == 0 && inactive_rng == d_rand_get_call_count(),
		        "inactive D1 firing leaves companion state, projectile and awareness registries and RNG untouched");
		fire_test_robot(companion, gun);
		require(count_test_projectiles() == 1 && Objects[Highest_object_index].id == 1 && local.next_fire == F1_0 && local.next_fire2 == 2 * F1_0,
		        "optional companion retains its D2 secondary projectile and firing clock in both profiles");
		companion.ctype.ai_info.GOAL_STATE = AIS_REST;
		Dist_to_last_fired_upon_player_pos = 0;
		do_firing_stuff(&companion, 0, &direction);
		require(companion.ctype.ai_info.GOAL_STATE == AIS_FIRE, "optional companion retains D2 recent-target fire preparation in D1 content");
#endif
	}
	Last_teleport_time = old_teleport;
	Difficulty_level = old_difficulty;
	Player_exploded = 0;
#ifdef DXX_BUILD_DESCENT_II
	Current_mission = nullptr;
#endif
}

static void move_test_robot(object &robot, fix distance, int evade_only = 0)
{
	vms_vector direction = vmd_identity_matrix.fvec;
	ai_move_relative_to_player(&robot, &Ai_local_info[&robot - Objects], distance, &direction, 20 * F1_0, evade_only
#ifdef DXX_BUILD_DESCENT_II
	                           ,
	                           2
#endif
	);
}

static void test_robot_relative_movement()
{
#ifdef DXX_BUILD_DESCENT_II
	Mission mission = {};
	Current_mission = &mission;
	// Imported D1 is covered through the complete frame comparison runner
	// These direct engine-helper checks retain native D1 and ordinary D2 baselines
	const int profiles[] = { 2 };
#else
	const int profiles[] = { 1 };
#endif
	const fix old_frame = FrameTime;
	const int old_tick = d_tick_count, old_difficulty = Difficulty_level;
	FrameTime = F1_0 / 64;
	d_tick_count = 0;
	Difficulty_level = 2;
	for (const int profile : profiles) {
#ifdef DXX_BUILD_DESCENT_II
		mission.descent_version = profile;
#endif
		for (const fix distance : { 20 * F1_0 - 1, 20 * F1_0, 40 * F1_0 - 1, 40 * F1_0 }) {
			object &robot = create_frame_robot(AIB_NORMAL, 100 * F1_0);
			require(&robot - Objects == 1, "movement boundary scene has a stable robot slot");
			const auto before_rng = d_rand_get_call_count();
			move_test_robot(robot, distance);
			const vms_vector &velocity = robot.mtype.phys_info.velocity;
			const bool retreat = distance < 20 * F1_0;
			const bool approach = profile == 1 && distance >= 40 * F1_0;
			require(velocity.x == (!retreat && !approach ? -F1_0 / 2 : 0) && velocity.y == 0 &&
			            velocity.z == (retreat ? -F1_0 / 4 : approach ? F1_0 / 2
			                                                          : 0) &&
			            before_rng == d_rand_get_call_count(),
			        "native D1 retreats, circles and approaches at its original distance boundaries with no RNG");
		}
		for (const int filler : { 0, 1 }) {
			object &first = create_frame_robot(AIB_NORMAL, 100 * F1_0);
			object *robot = &first;
			if (filler) {
				vms_vector origin = {};
				const int objnum = obj_create(OBJ_ROBOT, 0, 0, &origin, &vmd_identity_matrix, F1_0, CT_AI, MT_PHYSICS, RT_NONE);
				require(objnum == 2, "create a second robot for slot-independent D1 speed limiting");
				init_ai_object(objnum, AIB_NORMAL, 1);
				Ai_local_info[objnum].next_fire = F1_0;
				robot = &Objects[objnum];
			}
			Robot_info[0].max_speed[Difficulty_level] = F1_0 / 4;
			move_test_robot(*robot, 25 * F1_0);
			const fix expected_speed = profile == 2 && !filler ? F1_0 / 2 : 3 * F1_0 / 8;
			require(vm_vec_mag(&robot->mtype.phys_info.velocity) == expected_speed,
			        "D1 circling applies speed reduction to every robot; D2 keeps its existing slot-one exception");
		}
		for (const bool aligned : { false, true }) {
			object &robot = create_frame_robot(AIB_NORMAL, 100 * F1_0);
			robot.mtype.phys_info.velocity = aligned ? vms_vector{ 0, 0, F1_0 } : vms_vector{ 2 * F1_0, 0, 0 };
			move_test_robot(robot, 200 * F1_0);
			require(robot.mtype.phys_info.velocity.x == (aligned ? 0 : F1_0) &&
			            robot.mtype.phys_info.velocity.z == (aligned ? 11 * F1_0 / 4 : F1_0 / 2),
			        "shared forward acceleration preserves native aligned and turning fixed-point arithmetic");
		}
		for (const unsigned seed : { 0u, 1u }) {
			object &robot = create_frame_robot(AIB_NORMAL, 100 * F1_0);
			Robot_info[0].attack_type = 1;
			Robot_info[0].firing_wait[Difficulty_level] = F1_0;
			d_srand(seed);
			const auto before_rng = d_rand_get_call_count();
			move_test_robot(robot, 10 * F1_0, 1);
			const vms_vector &velocity = robot.mtype.phys_info.velocity;
			require(d_rand_get_call_count() == before_rng + 1 && velocity.x == (seed ? 0 : -F1_0 / 2) &&
			            velocity.y == (seed ? -F1_0 / 2 : 0) && velocity.z == (seed ? -F1_0 / 4 : 0),
			        "melee robots retain native circling/retreat RNG and continue moving in evade-only mode");
		}
		for (const int stale : { 0, 1 })
			for (const fix shields : { 0, F1_0 / 2, F1_0 }) {
				object &robot = create_frame_robot(AIB_NORMAL, 100 * F1_0);
				Robot_info[0].strength = F1_0;
				Robot_info[0].field_of_view[Difficulty_level] = F1_0 / 2;
				Robot_info[0].evade_speed[Difficulty_level] = 2;
				robot.shields = shields;
				vms_vector laser_pos = { 0, 0, 10 * F1_0 };
				const int laser = obj_create(OBJ_WEAPON, 0, 0, &laser_pos, &vmd_identity_matrix, F1_0 / 8, CT_WEAPON, MT_PHYSICS, RT_NONE);
				require(laser >= 0, "create an approaching danger laser");
				Objects[laser].mtype.phys_info.velocity = { 0, 0, -F1_0 };
				robot.ctype.ai_info.danger_laser_num = laser;
				robot.ctype.ai_info.danger_laser_signature = Objects[laser].signature + stale;
				ai_evaded = 0;
				const auto before_rng = d_rand_get_call_count();
				move_test_robot(robot, 100 * F1_0, 1);
				require(robot.mtype.phys_info.velocity.x == (stale ? 0 : -F1_0 - shields / 2) && ai_evaded == !stale &&
				            robot.ctype.ai_info.danger_laser_num == laser && before_rng == d_rand_get_call_count(),
				        "valid danger lasers trigger scaled native evasion; stale evade-only references do not move or consume RNG");
			}
#ifdef DXX_BUILD_DESCENT_II
		object &companion = create_frame_robot(AIB_NORMAL, 100 * F1_0);
		Robot_info[0].companion = 1;
		const object before_companion = companion;
		const auto before_rng = d_rand_get_call_count();
		const auto before_fx = d_rand_get_stream_call_count(D_RNG_FX);
		ai_evaded = 0;
		require(!d1_in_d2_ai_run_frame(&companion) &&
		            !std::memcmp(&companion, &before_companion, sizeof(companion)) && !ai_evaded &&
		            before_rng == d_rand_get_call_count() && before_fx == d_rand_get_stream_call_count(D_RNG_FX),
		        "inactive D1 movement leaves companion state and both RNG streams untouched");
		move_test_robot(companion, 40 * F1_0);
		require(companion.mtype.phys_info.velocity.x == -F1_0 / 2 && companion.mtype.phys_info.velocity.z == 0,
		        "optional companion keeps D2 circling decisions when hosted in D1 content");
#endif
	}
	FrameTime = old_frame;
	d_tick_count = old_tick;
	Difficulty_level = old_difficulty;
	ai_evaded = 0;
#ifdef DXX_BUILD_DESCENT_II
	Current_mission = nullptr;
#endif
}

static void test_boss_preparation_and_gating()
{
	const int old_model_count = N_polygon_models;
	N_polygon_models = 1;
#ifdef DXX_BUILD_DESCENT_II
	Mission mission = {};
	Current_mission = &mission;
	const int profiles[] = { 2, 1, 2 };
#else
	const int profiles[] = { 1 };
#endif
	const int old_difficulty = Difficulty_level, old_level = Current_level_num;
	const fix64 old_time = GameTime64;
	const polymodel old_model = Polygon_models[0];
	const vclip old_clip = Vclip[VCLIP_MORPHING_ROBOT];
	struct {
		short opcode, count;
		vms_vector point;
		short end;
	} model = { 1, 1, { F1_0, F1_0, F1_0 }, 0 };
	Polygon_models[0] = {};
	Polygon_models[0].n_models = 1;
	Polygon_models[0].model_data = reinterpret_cast<ubyte *>(&model);
	Polygon_models[0].model_data_size = sizeof(model);
	Polygon_models[0].rad = F1_0 / 2;
	Vclip[VCLIP_MORPHING_ROBOT] = {};
	Vclip[VCLIP_MORPHING_ROBOT].num_frames = 1;
	Vclip[VCLIP_MORPHING_ROBOT].play_time = F1_0;
	Vclip[VCLIP_MORPHING_ROBOT].sound_num = -1;
	GameTime64 = 100 * F1_0;
	for (const int profile : profiles) {
#ifdef DXX_BUILD_DESCENT_II
		mission.descent_version = profile;
		mission.last_level = 27;
#endif
		for (const int level : { 1, 27 }) {
			for (const int geometry : { 0, 1, 2 }) {
				object &boss = create_frame_robot(AIB_NORMAL, 100 * F1_0, 1);
				Robot_info[0].boss_flag = 1;
				boss.size = geometry == 2 ? 12 * F1_0 : F1_0;
				if (geometry == 1) {
					Num_walls = 2;
					for (int i = 0; i < 2; ++i) {
						const int side = i ? 5 : 4;
						Segments[i].sides[side].wall_num = i;
						Walls[i] = {};
						Walls[i].segnum = i;
						Walls[i].sidenum = side;
						Walls[i].type = WALL_CLOSED;
					}
				}
				Current_level_num = level;
				const object before = boss;
				const auto rng_before = d_rand_get_call_count();
				init_ai_objects();
				require(boss.size == before.size && boss.segnum == before.segnum &&
				            !std::memcmp(&boss.pos, &before.pos, sizeof(boss.pos)),
				        "boss destination preparation restores live radius, position and segment");
				require(Num_boss_gate_segs == (geometry == 1 ? 1 : 3),
				        "gate destination order preserves the native connected walk, including its start revisit");
				const int expected_teleports = geometry == 0 || (geometry == 2 && profile == 1) ? 3 : geometry == 1 && profile == 2 ? 2
				                                                                                                                    : 1;
				require(Num_boss_teleport_segs == expected_teleports,
				        "D1 boss destinations use the native reduced fit radius and never the D2 through-wall fallback");
				require(Boss_teleport_interval == (profile == 1 ? 8 : level == 27 ? 10
				                                                                  : 7) *
				                                      F1_0 &&
				            Boss_cloak_interval == (profile == 2 && level == 27 ? 15 : 10) * F1_0 &&
				            rng_before == d_rand_get_call_count(),
				        "boss preparation keeps native intervals on ordinary and final levels without RNG");
			}
		}
		for (int difficulty = 0; difficulty < NDL; ++difficulty) {
			Difficulty_level = difficulty;
			difficulty_refresh_runtime_parameters();
			require(Gate_interval == (profile == 1 ? 5 * F1_0 - difficulty * F1_0 / 2 : 4 * F1_0 - difficulty * i2f(2) / 3),
			        "live difficulty refresh uses the active content's boss gate interval");
		}
		Difficulty_level = 0;
		difficulty_refresh_runtime_parameters();
		for (const int type : { 8, 10 })
			for (const int situation : { 0, 1, 2, 3, 4 }) {
				create_frame_robot(AIB_NORMAL, 100 * F1_0);
				init_morphs();
				N_robot_types = 11;
				Robot_info[type] = Robot_info[0];
				Robot_info[type].mass = 2 * F1_0;
				Robot_info[type].drag = F1_0 / 4;
				Robot_info[type].strength = 30 * F1_0;
#ifdef DXX_BUILD_DESCENT_II
				Robot_info[type].behavior = AIB_STILL;
#endif
				Num_boss_gate_segs = 1;
				Boss_gate_segs[0] = 1;
				Last_gate_time = GameTime64 - (situation == 1 ? Gate_interval / 2 : 2 * Gate_interval);
				const int cap_count = situation == 2 ? 4 : situation == 3 ? 7
				                                                          : 0;
				for (int i = 0; i < cap_count; ++i) {
					vms_vector origin = {};
					const int objnum = obj_create(OBJ_ROBOT, 0, 0, &origin, &vmd_identity_matrix, F1_0, CT_AI, MT_PHYSICS, RT_NONE);
					require(objnum > 0, "create pre-existing boss-gated robots");
					Objects[objnum].matcen_creator = BOSS_GATE_MATCEN_NUM;
				}
				if (situation == 4) {
					obj_relink(0, 1);
					ConsoleObject->size = 10000 * F1_0;
				}
				const int previous_highest = Highest_object_index;
				const int previous_total = Players[0].num_robots_total;
				d_srand(17);
				const auto rng_before = d_rand_get_call_count();
				const int result = gate_in_robot(type, -1);
				const bool success = situation == 0 || (situation == 1 && profile == 1) || (situation == 2 && profile == 2);
#ifdef DXX_BUILD_DESCENT_II
				require((result >= 0) == success, "D2 gate API reports object index or failure for either content profile");
#else
				require((result != 0) == success, "native D1 gate success matches the scenario");
#endif
				int spawned = -1;
				for (int i = previous_highest + 1; i <= Highest_object_index; ++i)
					if (Objects[i].type == OBJ_ROBOT) spawned = i;
				require((spawned >= 0) == success && Players[0].num_robots_total == previous_total + success,
				        "gating creates and counts exactly one robot only on success");
				const bool rejected_before_placement = situation == 3 || (situation == 2 && profile == 1) || (situation == 1 && profile == 2);
				require(d_rand_get_call_count() == rng_before + (rejected_before_placement ? 1 : 3),
				        "gating consumes the native segment and placement draws only at their original phases");
				if (success) {
					const object &robot = Objects[spawned];
					require(robot.id == type && robot.segnum == 1 && robot.control_type == CT_MORPH && robot.render_type == RT_MORPH &&
					            robot.shields == 30 * F1_0 && robot.mtype.phys_info.mass == 2 * F1_0 && robot.mtype.phys_info.drag == F1_0 / 4 &&
					            robot.matcen_creator == BOSS_GATE_MATCEN_NUM && robot.lifeleft == (profile == 1 ? IMMORTAL_TIME : 30 * F1_0) &&
					            robot.ctype.ai_info.behavior == (profile == 1 ? type == 10 ? AIB_RUN_FROM : AIB_NORMAL : AIB_STILL),
					        "gated robot retains native definition, morph, permanent lifetime and toaster behavior");
				}
				const fix64 expected_time = success ? GameTime64 : situation == 1 && profile == 2 ? GameTime64 - Gate_interval / 2
				                                                                                  : GameTime64 - 3 * Gate_interval / 4;
				require(Last_gate_time == expected_time, "gate success and failed placement/cap preserve native retry timing");
			}
#ifdef DXX_BUILD_DESCENT_II
		if (profile == 2) {
			create_frame_robot(AIB_NORMAL, 100 * F1_0);
			init_morphs();
			N_robot_types = 11;
			Robot_info[10] = Robot_info[0];
			Robot_info[10].model_num = -1;
			vms_vector origin = {};
			const int previous_highest = Highest_object_index;
			const int previous_total = Players[0].num_robots_total;
			const fix64 previous_gate_time = Last_gate_time;
			require(create_gated_robot(1, 10, &origin) == -1 &&
			            Highest_object_index == previous_highest &&
			            Players[0].num_robots_total == previous_total &&
			            Last_gate_time == previous_gate_time,
			        "boss gating leaves an accepted inert robot definition unspawned");
		}
#endif
		if (profile == 1) {
			const fix old_frame = FrameTime;
			const eclip old_effect = Effects[ECLIP_NUM_BOSS];
			FrameTime = 0;
			for (const fix distance : { 600 * F1_0 - 1, 600 * F1_0 })
				for (const fix elapsed : { Gate_interval / 2, Gate_interval / 2 + 1, Gate_interval, Gate_interval + 1 }) {
					object &boss = create_frame_robot(AIB_STILL, distance, 100);
					init_morphs();
					for (int i = 1; i < 24; ++i) Robot_info[i] = Robot_info[0];
					N_robot_types = 24;
					boss.id = 17;
					Robot_info[17].boss_flag = 2;
					init_ai_objects();
					Players[0].flags = PLAYER_FLAGS_CLOAKED;
					Ai_cloak_info[&boss - Objects].last_time = GameTime64;
					Ai_cloak_info[&boss - Objects].last_position = ConsoleObject->pos;
					Boss_cloak_end_time = GameTime64;
					Last_gate_time = GameTime64 - elapsed;
					Num_boss_gate_segs = 1;
					Boss_gate_segs[0] = 1;
					Effects[ECLIP_NUM_BOSS] = {};
					Effects[ECLIP_NUM_BOSS].flags = EF_STOPPED;
					Effects[ECLIP_NUM_BOSS].changing_wall_texture = -1;
					Effects[ECLIP_NUM_BOSS].changing_object_texture = -1;
					const int before_highest = Highest_object_index;
					d_srand(17);
					const auto before_rng = d_rand_get_call_count();
					do_ai_frame(&boss);
					const bool player_near = distance < 600 * F1_0;
					const bool spawn = player_near && elapsed > Gate_interval;
					require(!!(Effects[ECLIP_NUM_BOSS].flags & EF_STOPPED) == !(player_near && elapsed > Gate_interval / 2),
					        "actual super-boss frame honors native effect clock and cloaked-player distance boundaries");
					int spawned = -1;
					for (int i = before_highest + 1; i <= Highest_object_index; ++i)
						if (Objects[i].type == OBJ_ROBOT) spawned = i;
					require((spawned >= 0) == spawn && d_rand_get_call_count() == before_rng + (spawn ? 4 : 0),
					        "actual super-boss frame gates one native robot with exactly four SIM draws at the interval boundary");
					if (spawn) require(Objects[spawned].id == 11 && Objects[spawned].lifeleft == IMMORTAL_TIME,
						               "seeded super-boss selection uses the original D1 type list and permanent lifetime");
				}
			Effects[ECLIP_NUM_BOSS] = old_effect;
			FrameTime = old_frame;
			Players[0].flags = 0;
		}
	}
	init_morphs();
	Polygon_models[0] = old_model;
	N_polygon_models = old_model_count;
	Vclip[VCLIP_MORPHING_ROBOT] = old_clip;
	Current_level_num = old_level;
	Difficulty_level = old_difficulty;
	GameTime64 = old_time;
#ifdef DXX_BUILD_DESCENT_II
	Current_mission = nullptr;
#endif
	difficulty_refresh_runtime_parameters();
}

static object &create_boss_frame_scene()
{
	object &boss = create_frame_robot(AIB_STILL, 300 * F1_0, 40);
	Robot_info[0].boss_flag = 1;
	init_ai_objects();
	Ai_local_info[&boss - Objects].next_fire = 10 * F1_0;
	Ai_local_info[&boss - Objects].next_misc_sound_time = GameTime64 + 100 * F1_0;
	Boss_cloak_start_time = 0;
	Boss_cloak_end_time = 20 * F1_0;
	Last_teleport_time = 0;
	Boss_dying_start_time = 0;
	Control_center_destroyed = 0;
	ControlCenterTriggers.num_links = 0;
#ifndef DXX_BUILD_DESCENT_II
	Boss_hit_this_frame = 0;
#endif
	return boss;
}

#include "fx_gameplay_isolation_fixture.hpp"

#ifdef DXX_BUILD_DESCENT_II
static void test_boss_sound_storage()
{
	Mission mission = {};
	Current_mission = &mission;
	// Header-selected fields other than sound are zero; appended vectors always
	// use little endian, with no path allocation, boss destinations or awareness events
	const size_t boss_start = 8 + classic_object_capacity * 200 + MAX_POINT_SEGS * 16 + MAX_AI_CLOAK_INFO * 20;
	const size_t sound_offset = boss_start + 10 * 4;
	const size_t state_size = boss_start + 12 * 4 + 5 * 4 + MAX_STOLEN_ITEMS + 4 + 8 + 4 + 28;
	for (const int profile : { 2, 1, 2 }) {
		mission.descent_version = profile;
		create_boss_frame_scene();
		for (const int value : { 0, 1, 127, 128, 255, 256, -129, INT_MIN, INT_MAX, 0x76543201 }) {
			for (const int version : { 31, 34, 35 }) {
				for (const int swap : { 0, 1 }) {
					bytes state(state_size);
					set_int(state, sound_offset, value);
					if (swap) std::reverse(state.begin() + sound_offset, state.begin() + sound_offset + 4);
					set_int(state, state_size - 28, 0x123456);
					set_int(state, state_size - 24, -0x234567);
					set_int(state, state_size - 20, 0x345678);
					write_fixture("boss-sound-state.bin", state);
					Boss_dying_sound_playing = 42;
					// Match production save I/O instead of issuing a filesystem call for each AI field
					PHYSFS_file *handle = PHYSFSX_openReadBuffered("boss-sound-state.bin");
					REWIND_PHYSFS_FILE(reader, handle);
					const auto before = input_demo_ai_trace_snapshot();
					auto *candidate = handle ? ai_prepare_restore(reader, version, swap, classic_object_capacity, Highest_segment_index, GameTime64) : nullptr;
					require(candidate && PHYSFS_tell(handle) == static_cast<PHYSFS_sint64>(state_size) &&
					            PHYSFS_close(handle) && input_demo_ai_trace_snapshot() == before,
					        "decode a complete retained AI candidate without publishing globals or D1 markers");
					const auto epoch = GameTime64;
					GameTime64 += F1_0;
					require(!ai_apply_restore(candidate) && input_demo_ai_trace_snapshot() == before,
					        "reject a changed candidate epoch without partial publication");
					GameTime64 = epoch;
					const int geometry = Highest_segment_index;
					Highest_segment_index = geometry + 1;
					require(!ai_apply_restore(candidate) && input_demo_ai_trace_snapshot() == before,
					        "reject changed candidate geometry without publishing AI tables");
					Highest_segment_index = geometry;
					require(ai_apply_restore(candidate), "publish the decoded candidate after closing its source stream");
					const int expected = version < 35 ? static_cast<sbyte>(value) : value;
					require(Boss_dying_sound_playing == expected,
					        "current saves preserve full integers; old saves retain signed-byte decoding");
					require(Believed_player_pos.x == 0x123456 && Believed_player_pos.y == -0x234567 && Believed_player_pos.z == 0x345678,
					        "appended vectors retain explicit little endian in either header byte order");
					if (version == 35 && !swap) {
						require(input_demo_ai_trace_snapshot()["boss"]["Boss_dying_sound_playing"] == expected,
						        "raw observation preserves full-width boss sound state");
						handle = PHYSFSX_openWriteBuffered("boss-sound-written.bin");
						REWIND_PHYSFS_FILE(writer, handle);
						require(handle && ai_save_state(writer) && PHYSFS_close(handle), "write actual full-width boss sound state");
						handle = PHYSFSX_openReadBuffered("boss-sound-written.bin");
						require(handle && PHYSFS_seek(handle, sound_offset) && PHYSFSX_readSXE32(handle, 0) == value && PHYSFS_close(handle),
						        "actual AI writer serializes exactly the full boss sound integer");
					}
					if (profile == 2 && version == 35 && !swap && value == 1) {
						const auto published = input_demo_ai_trace_snapshot();
						handle = PHYSFSX_openReadBuffered("boss-sound-state.bin");
						REWIND_PHYSFS_FILE(other_reader, handle);
						auto *other = ai_prepare_restore(other_reader, version, swap, classic_object_capacity, geometry, epoch + 1234);
						require(other && PHYSFS_close(handle) && input_demo_ai_trace_snapshot() == published && !ai_apply_restore(other),
						        "prepare against a future candidate epoch without using or changing the live epoch");
						GameTime64 = epoch + 1234;
						require(ai_apply_restore(other) && Ai_local_info[0].time_player_seen == GameTime64 &&
						            Ai_cloak_info[0].last_time == GameTime64 && Boss_cloak_start_time == GameTime64,
						        "retained native clock offsets bind to the explicit candidate epoch");
						ai_discard_restore(other);
						GameTime64 = epoch;
						require(ai_apply_restore(candidate) && input_demo_ai_trace_snapshot() == published,
						        "candidate application retains its decoded state independently of other candidates");
						for (const size_t cut : { size_t(0), size_t(1), size_t(7), size_t(8), boss_start - 1, boss_start + 4, state_size - 1 }) {
							write_fixture("ai-candidate-short.bin", bytes(state.begin(), state.begin() + cut));
							handle = PHYSFSX_openReadBuffered("ai-candidate-short.bin");
							REWIND_PHYSFS_FILE(short_reader, handle);
							require(handle && !ai_prepare_restore(short_reader, version, swap, classic_object_capacity, geometry, epoch) &&
							            PHYSFS_tell(handle) == 0 && PHYSFS_close(handle) && input_demo_ai_trace_snapshot() == published,
							        "short scalar, local-byte, path, cloak and trailing records reject without publication or fatal EOF");
						}
					}
					ai_discard_restore(candidate);
					state.pop_back();
					write_fixture("boss-sound-truncated.bin", state);
					Boss_dying_sound_playing = 42;
					handle = PHYSFSX_openReadBuffered("boss-sound-truncated.bin");
					REWIND_PHYSFS_FILE(invalid, handle);
					const auto before_invalid = input_demo_ai_trace_snapshot();
					require(handle && !ai_restore_state(invalid, version, swap) && PHYSFS_tell(handle) == 0 &&
					            PHYSFS_close(handle) && input_demo_ai_trace_snapshot() == before_invalid,
					        "truncated AI input restores its cursor without changing any observed AI state");
				}
			}
			if (profile == 2) {
				object &boss = create_boss_frame_scene();
				Robot_info[boss.id].boss_flag = BOSS_D2;
				Boss_dying_sound_playing = value;
				Boss_dying_start_time = GameTime64 - BOSS_DEATH_DURATION + F1_0 / 2;
				const int sample_rate = GameArg.SndDigiSampleRate;
				GameArg.SndDigiSampleRate = 0;
				do_boss_dying_frame(&boss);
				GameArg.SndDigiSampleRate = sample_rate;
				require(Boss_dying_sound_playing == (value ? value : 1) && !Control_center_destroyed,
				        "ordinary D2 death rolls start an absent sound once and retain a populated integer flag");
			}
		}
	}
	Boss_dying_sound_playing = 0;
	Current_mission = nullptr;
}
#endif

static void hit_boss_with_repeat_weapon(object &boss)
{
	const int laser = obj_create(OBJ_WEAPON, 0, boss.segnum, &boss.pos, &vmd_identity_matrix, F1_0 / 8, CT_WEAPON, MT_PHYSICS, RT_NONE);
	require(laser >= 0, "create a boss weapon-hit event");
	Objects[laser].mtype.phys_info.flags |= PF_PERSISTENT;
	Objects[laser].ctype.laser_info.hitobj_list[&boss - Objects] = 1;
	collide_robot_and_weapon(&boss, &Objects[laser], &boss.pos);
}

static void test_boss_frame_updates()
{
#ifdef DXX_BUILD_DESCENT_II
	Mission mission = {};
	mission.descent_version = 1;
	mission.last_level = 27;
	mission.builtin_hogsize = 6856701;
	Current_mission = &mission;
#endif
	const fix old_frame = FrameTime;
	const fix64 old_time = GameTime64;
	const int old_level = Current_level_num;
	FrameTime = 0;
	GameTime64 = 30 * F1_0;
	object &boss = create_boss_frame_scene();
	do_ai_frame(&boss);
	require(!boss.ctype.ai_info.CLOAKED, "boss waits through the exact native cloak interval");
	++GameTime64;
	do_ai_frame(&boss);
	require(boss.ctype.ai_info.CLOAKED && Boss_cloak_start_time == GameTime64 && Boss_cloak_end_time == GameTime64 + 7 * F1_0,
	        "actual native boss frame starts a seven-second cloak after its interval");
	GameTime64 = Boss_cloak_start_time + 3 * F1_0;
	Num_boss_teleport_segs = 1;
	Boss_teleport_segs[0] = 1;
	const auto before_teleport = d_rand_get_call_count();
	do_ai_frame(&boss);
	vms_vector center;
	compute_segment_center(&center, &Segments[1]);
	require(boss.segnum == 1 && !std::memcmp(&boss.pos, &center, sizeof(center)) && Last_teleport_time == GameTime64 &&
	            Ai_local_info[&boss - Objects].next_fire == 0 && d_rand_get_call_count() == before_teleport + 1,
	        "native boss teleport selects one destination, relinks, resets primary fire and consumes one SIM draw");
	GameTime64 = Boss_cloak_end_time;
	do_ai_frame(&boss);
	require(boss.ctype.ai_info.CLOAKED, "boss remains cloaked at the exact end time");
	++GameTime64;
	do_ai_frame(&boss);
	require(!boss.ctype.ai_info.CLOAKED, "boss uncloaks after its native end time");

	GameTime64 = 21 * F1_0;
	object &hit = create_boss_frame_scene();
	hit_boss_with_repeat_weapon(hit);
	do_ai_frame(&hit);
	require(hit.ctype.ai_info.CLOAKED && Boss_cloak_start_time == GameTime64, "weapon contact forces an early native boss cloak");
	Last_teleport_time = GameTime64;
	hit_boss_with_repeat_weapon(hit);
	do_ai_frame(&hit);
	require(Last_teleport_time == GameTime64 - Boss_teleport_interval / 4, "cloaked boss consumes a hit to accelerate its teleport clock");
	do_ai_frame(&hit);
	require(Last_teleport_time == GameTime64 - Boss_teleport_interval / 4, "consumed boss hit does not accelerate twice");

	for (int guard = 0; guard < 3; ++guard) {
		object &damaged = create_boss_frame_scene();
		damaged.shields = guard == 1 ? -1 : 10 * F1_0;
		if (guard == 2) damaged.flags |= OF_EXPLODING;
#ifdef DXX_BUILD_DESCENT_II
		const fix64 old_hit_time = Boss_hit_time;
#endif
		require(boss_hit_state() == nlohmann::json::array({ 0, 0 }), "fresh level resets both native boss hit fields");
		require(!apply_damage_to_robot(&damaged, F1_0, 0), "nonlethal or guarded boss damage does not kill");
		require(boss_hit_state() == nlohmann::json::array({ 0, guard == 0 ? 1 : 0 }),
		        "damage marker follows native live/exploding guards without creating pending weapon contact");
#ifdef DXX_BUILD_DESCENT_II
		require(Boss_hit_time == old_hit_time, "native boss damage leaves D2's unused hit timestamp untouched");
		require(input_demo_ai_trace_snapshot()["boss"]["d1_been_hit"] == (guard == 0 ? 1 : 0),
		        "raw AI observer retains the actual boss damage marker");
#endif
		if (guard == 0) {
			hit_boss_with_repeat_weapon(damaged);
			require(boss_hit_state() == nlohmann::json::array({ 1, 1 }), "weapon contact and actual damage remain independent flags");
#ifdef DXX_BUILD_DESCENT_II
			d1_in_d2_ai_restore_boss_hit(0);
			require(boss_hit_state() == nlohmann::json::array({ 0, 1 }), "network cloak acknowledgement clears contact without erasing damage history");
			hit_boss_with_repeat_weapon(damaged);
#endif
			ai_init_boss_for_ship();
			require(boss_hit_state() == nlohmann::json::array({ 1, 0 }), "new ship clears damage history without consuming pending contact");
		}
	}

	for (const bool pending : { false, true }) {
		object &saved = create_boss_frame_scene();
		if (pending) hit_boss_with_repeat_weapon(saved);
		Num_awareness_events = 0;
#ifdef DXX_BUILD_DESCENT_II
		Believed_player_seg = 0;
#endif
		PHYSFS_file *write_handle = PHYSFS_openWrite("boss-ai-state.bin");
		REWIND_PHYSFS_FILE(writer, write_handle);
		require(write_handle && ai_save_state(writer) && PHYSFS_close(write_handle), "write actual AI state with pending/clear boss hit");
		/* Consume an existing hit, or create one absent from the saved state */
		if (!pending) hit_boss_with_repeat_weapon(saved);
		do_ai_frame(&saved);
		saved.ctype.ai_info.CLOAKED = 0;
		PHYSFS_file *read_handle = PHYSFS_openRead("boss-ai-state.bin");
		REWIND_PHYSFS_FILE(reader, read_handle);
#ifdef DXX_BUILD_DESCENT_II
		require(read_handle && ai_restore_state(reader, 31, 0), "restore actual D2 AI record for D1 content");
#else
		require(read_handle && ai_restore_state(reader, 17, 0, 0), "restore native D1 AI record");
#endif
		require(PHYSFS_close(read_handle), "close restored boss AI record");
		do_ai_frame(&saved);
		require(!!saved.ctype.ai_info.CLOAKED == pending, "restored pending boss hit affects exactly the next native frame");
	}

	GameTime64 = 100 * F1_0;
	object &dying = create_boss_frame_scene();
	Current_level_num = 27;
	Players[0].shields = 20 * F1_0;
	const int before_kills = Players[0].num_kills_total;
	dying.shields = F1_0;
	require(apply_damage_to_robot(&dying, 2 * F1_0, 0) && Boss_dying && Boss_dying_start_time == GameTime64 &&
	            Players[0].num_kills_total == before_kills + 1 && !(Players[0].flags & PLAYER_FLAGS_INVULNERABLE),
	        "actual lethal native boss hit begins death once without D2 final-level invulnerability");
#ifdef DXX_BUILD_DESCENT_II
	require(!Final_boss_is_dead, "native boss death does not enable D2's automatic ending");
#endif
	GameTime64 += 6 * F1_0 - 0x2ae14;
	do_ai_frame(&dying);
	require(!Boss_dying_sound_playing, "native death sound waits through its exact fixed-duration boundary");
	const auto before_world = d_rand_get_stream_call_count(D_RNG_FX);
	do_ai_frame_all();
	require(!Boss_dying_sound_playing && before_world == d_rand_get_stream_call_count(D_RNG_FX), "world AI does not repeat a native boss death update");
	++GameTime64;
	for (const int sound_state : { 256, -129, INT_MIN, INT_MAX }) {
		Boss_dying_sound_playing = sound_state;
		do_ai_frame(&dying);
		require(Boss_dying_sound_playing == sound_state && !Control_center_destroyed,
		        "a populated full-width native sound flag prevents restarting the boss death sound");
	}
	Boss_dying_sound_playing = 0;
	do_ai_frame(&dying);
	require(Boss_dying_sound_playing && !Control_center_destroyed, "native fixed death sound starts before destruction");
	GameTime64 = Boss_dying_start_time + 6 * F1_0 + 1;
	do_ai_frame(&dying);
	require(Control_center_destroyed && (dying.flags & OF_EXPLODING) && Boss_dying_start_time == GameTime64,
	        "native six-second death completes with reactor destruction and boss explosion");
	require(Countdown_timer == (50 - 5 * Difficulty_level) * F1_0, "boss destruction uses the original D1 reactor countdown");
#ifdef DXX_BUILD_DESCENT_II
	mission.descent_version = 2;
	object &d2_boss = create_boss_frame_scene();
	Robot_info[0].boss_flag = BOSS_D2;
	const object before_d2 = d2_boss;
	const auto sim_before = d_rand_get_call_count(), fx_before = d_rand_get_stream_call_count(D_RNG_FX);
	require(!d1_in_d2_ai_run_frame(&d2_boss) &&
	            !d1_in_d2_ai_note_boss_damage(&d2_boss) &&
	            d1_in_d2_ai_finish_boss_damage(&d2_boss, 0) == -1 && !d1_in_d2_ai_boss_weapon_hit(&d2_boss) &&
	            !std::memcmp(&d2_boss, &before_d2, sizeof(d2_boss)) &&
	            d_rand_get_call_count() == sim_before && d_rand_get_stream_call_count(D_RNG_FX) == fx_before,
	        "inactive native frame and boss operations leave ordinary D2 actors and both RNG streams untouched");
	d2_boss.shields = 10 * F1_0;
	const int prior_native_damage = d1_in_d2_ai_boss_been_hit();
	require(!apply_damage_to_robot(&d2_boss, F1_0, 0) && Boss_hit_time == GameTime64 && d1_in_d2_ai_boss_been_hit() == prior_native_damage,
	        "ordinary D2 damage retains its timestamp and does not publish native damage history");
	Boss_hit_time = GameTime64 - F1_0;
	do_ai_frame(&d2_boss);
	require(d2_boss.ctype.ai_info.CLOAKED && Boss_cloak_start_time == GameTime64, "ordinary D2 boss still runs its original update after a D1 session");
	require(d1_in_d2_ai_save_boss_hit(-F1_0) == -F1_0 && d1_in_d2_ai_restore_boss_hit_time(-F1_0) == GameTime64 - F1_0,
	        "ordinary D2 hit-time serialization values remain unchanged");
	for (const int profile : { 2, 1, 2 }) {
		mission.descent_version = profile;
		const int old_difficulty = Difficulty_level;
		const int old_base_time = Base_control_center_explosion_time;
		const int native_d2_times[] = { 90, 60, 45, 35, 30 };
		for (int difficulty = 0; difficulty < NDL; ++difficulty) {
			Difficulty_level = difficulty;
			Base_control_center_explosion_time = DEFAULT_CONTROL_CENTER_EXPLOSION_TIME;
			do_controlcen_destroyed_stuff(nullptr);
			require(Countdown_timer == (profile == 1 ? 50 - 5 * difficulty : native_d2_times[difficulty]) * F1_0,
			        "reactor countdown keeps each game's original duration at every difficulty");
		}
		Base_control_center_explosion_time = old_base_time;
		Difficulty_level = old_difficulty;
	}
#endif
	Boss_dying = Boss_dying_sound_playing = 0;
	Control_center_destroyed = 0;
	Current_level_num = old_level;
	GameTime64 = old_time;
	FrameTime = old_frame;
#ifdef DXX_BUILD_DESCENT_II
	Current_mission = nullptr;
#endif
}

static void test_force_kill_credit()
{
#ifdef DXX_BUILD_DESCENT_II
	Mission mission = {};
	Current_mission = &mission;
	const int versions[] = { 1, 2, 1 };
#else
	const int versions[] = { 1 };
#endif
	const auto old_robot = Robot_info[0];
	const auto old_player = Players[0];
	for (const int version : versions) {
#ifdef DXX_BUILD_DESCENT_II
		mission.descent_version = version;
#endif
		// Local contact, local weapon, foreign weapon, robot and foreign player
		for (int source_kind = 0; source_kind < 5; ++source_kind) {
			init_test_corridor();
			Game_mode = 0;
			Player_num = 0;
			Players[0] = {};
			Players[0].lives = 3;
			Players[0].objnum = 0;
			ConsoleObject = &Objects[0];
#ifndef DXX_BUILD_DESCENT_II
			// Native D1 level objects retain their source signature
			ConsoleObject->signature = 1;
#endif
			cheats.enabled = 0;
			Robot_info[0] = {};
			Robot_info[0].score_value = 200;
			vms_vector origin = {};
			const int robot = obj_create(OBJ_ROBOT, 0, 0, &origin, &vmd_identity_matrix, F1_0, CT_AI, MT_PHYSICS, RT_NONE);
			require(robot > 0, "create a real force-damage victim");
			Objects[robot].shields = F1_0;
			Objects[robot].mtype.phys_info.mass = F1_0;
			object *source = ConsoleObject;
			if (source_kind) {
				int parent = 0;
				if (source_kind == 2) {
					parent = obj_create(OBJ_PLAYER, 1, 0, &origin, &vmd_identity_matrix, F1_0, CT_NONE, MT_NONE, RT_NONE);
					require(parent > 0 && Objects[parent].signature != ConsoleObject->signature, "create a distinct foreign player weapon owner");
				}
				const auto type = source_kind <= 2 ? OBJ_WEAPON : source_kind == 3 ? OBJ_ROBOT
				                                                                   : OBJ_PLAYER;
				const int control = type == OBJ_WEAPON ? CT_WEAPON : CT_NONE;
				const int index = obj_create(type, type == OBJ_PLAYER ? 1 : 0, 0, &origin, &vmd_identity_matrix, F1_0, control, MT_NONE, RT_NONE);
				require(index > 0, "create a real force-damage source");
				source = &Objects[index];
				if (type == OBJ_WEAPON) {
					source->ctype.laser_info.parent_type = OBJ_PLAYER;
					source->ctype.laser_info.parent_num = parent;
					source->ctype.laser_info.parent_signature = Objects[parent].signature;
				}
			}
			// Keep D2's legacy zeroed non-weapon-union credit outside this D1 fix
			const bool credited = source_kind == 1 || (version == 2 && source_kind != 2);
			apply_force_damage(&Objects[robot], 32 * F1_0, source);
			require(Objects[robot].shields < 0 && (Objects[robot].flags & OF_EXPLODING) && Players[0].num_kills_total == 1,
			        "force damage actually kills one robot and schedules its explosion");
			if (Players[0].score != (credited ? 200 : 0))
				std::fprintf(stderr, "Force credit mismatch: version=%d source=%d score=%d\n", version, source_kind, Players[0].score);
			require(Players[0].score == (credited ? 200 : 0), "force-kill credit matches loaded-level D1 observations without changing legacy D2 policy");
			apply_force_damage(&Objects[robot], 32 * F1_0, source);
			require(Players[0].score == (credited ? 200 : 0) && Players[0].num_kills_total == 1,
			        "an exploding robot cannot award force-kill credit twice");
		}
	}
	Robot_info[0] = old_robot;
	Players[0] = old_player;
#ifdef DXX_BUILD_DESCENT_II
	Current_mission = nullptr;
#endif
}

static void test_projectile_collision_relationships()
{
#ifdef DXX_BUILD_DESCENT_II
	Mission mission = {};
	Current_mission = &mission;
	const int versions[] = { 2, 1, 2 };
#else
	const int versions[] = { 1 };
#endif
	for (const int version : versions) {
#ifdef DXX_BUILD_DESCENT_II
		mission.descent_version = version;
#endif
		init_test_corridor();
		collide_init();
		Game_mode = 0;
		GameTime64 = 10 * F1_0;
		vms_vector origin = { 0, 0, 0 }, crossing = { 0, 0, 4 * F1_0 }, end = { 0, 0, 8 * F1_0 };
		const int first = obj_create(OBJ_WEAPON, 0, 0, &origin, &vmd_identity_matrix, F1_0 / 4, CT_WEAPON, MT_PHYSICS, RT_NONE);
		const int second = obj_create(OBJ_WEAPON, 0, 0, &crossing, &vmd_identity_matrix, F1_0 / 4, CT_WEAPON, MT_PHYSICS, RT_NONE);
		require(first >= 0 && second >= 0, "create crossing projectile scene");
		object &a = Objects[first], &b = Objects[second];
		a.ctype.laser_info.parent_num = 0;
		a.ctype.laser_info.parent_signature = Objects[0].signature;
		b.ctype.laser_info.parent_num = -1;
		b.ctype.laser_info.parent_signature = Objects[0].signature + 100;
		require(laser_are_related(first, second) == (version == 2), "foreign ordinary projectiles collide only in D1");
		fvi_query query = {};
		fvi_info hit = {};
		query.p0 = &origin;
		query.p1 = &end;
		query.startseg = 0;
		query.rad = a.size;
		query.thisobjnum = first;
		query.flags = FQ_CHECK_OBJS;
		const int fate = find_vector_intersection(&query, &hit);
		require(fate == (version == 1 ? HIT_OBJECT : HIT_NONE), "real collision traversal retains D1 foreign projectile contacts");
		if (version == 1) require(hit.hit_object == second && hit.hit_pnt.z < end.z, "D1 movement must split at the crossing projectile");
		b.ctype.laser_info.parent_signature = a.ctype.laser_info.parent_signature;
		require(laser_are_related(first, second), "ordinary siblings ignore one another in both games");
		a.id = PROXIMITY_ID;
		a.ctype.laser_info.creation_time = b.ctype.laser_info.creation_time = GameTime64;
		require(laser_are_related(first, second) == (version == 2), "D1 mines can collide with siblings immediately");
		a.ctype.laser_info.creation_time = GameTime64 - 2 * F1_0;
		require(laser_are_related(first, 0), "mine still ignores its owner at the grace boundary");
		--a.ctype.laser_info.creation_time;
		require(laser_are_related(first, 0) == (version == 2), "D1 mine owner grace expires just after two seconds");
		a.ctype.laser_info.creation_time = GameTime64 - 5 * F1_0;
		require(!laser_are_related(first, 0) && laser_are_related(0, first) == (version == 1), "native D1 preserves the directional parent check for old mines");
		require(!laser_are_related(-1, first), "invalid object indices are unrelated");

		// The weapon still deals damage if its parent is gone or the slot has been reused
		GameArg.SndNoSound = 1;
		Player_num = 0;
		Player_is_dead = Endlevel_sequence = 0;
		Players[0].flags = 0;
		Players[0].objnum = 0;
		object &local = Objects[0];
		local.type = OBJ_PLAYER;
		local.id = 0;
		local.mtype.phys_info.mass = b.mtype.phys_info.mass = F1_0;
		Weapon_info[b.id].damage_radius = 0;
		b.ctype.laser_info.parent_type = OBJ_PLAYER;
		b.ctype.laser_info.multiplier = F1_0;
		const auto hit_player = [&](int parent, int signature, int expected_killer) {
			local.flags = b.flags = 0;
			Players[0].shields = local.shields = F1_0;
			Players[0].killer_objnum = 123;
			b.shields = 2 * F1_0;
			b.ctype.laser_info.parent_num = parent;
			b.ctype.laser_info.parent_signature = signature;
			collide_player_and_weapon(&local, &b, &crossing);
			require(Players[0].shields == -F1_0 && (local.flags & OF_SHOULD_BE_DEAD),
			        "direct damage applies independently of the weapon owner");
			require(Players[0].killer_objnum == expected_killer, "only a matching owner gets credit");
		};
		hit_player(0, local.signature, 0);
		hit_player(0, local.signature + 1, -1);
		hit_player(-1, local.signature, -1);
		const int old_count = N_players;
		N_players = 1;
		const int kills = Players[0].net_kills_total;
		const int deaths = Players[0].net_killed_total;
		Kill_streak[0] = 2;
		multi_compute_kill(Players[0].killer_objnum, 0);
		require(Players[0].net_killed_total == deaths + 1, "an ownerless hit still counts as a death");
		require(Players[0].net_kills_total == kills && !Kill_streak[0] && Last_death[0] &&
		            Last_death[0]->obs_event == OBSEV_DEATH,
		        "an unknown owner gets no kill or suicide attribution");
		reset_observatory_stats();
		Players[0].net_killed_total = deaths;
		N_players = old_count;
	}
#ifdef DXX_BUILD_DESCENT_II
	Current_mission = nullptr;
#endif
}

static void test_stuck_projectiles()
{
#ifdef DXX_BUILD_DESCENT_II
	Mission mission = {};
	Current_mission = &mission;
	const int versions[] = { 2, 1, 2 };
#else
	const int versions[] = { 1 };
#endif
	for (const int version : versions) {
#ifdef DXX_BUILD_DESCENT_II
		mission.descent_version = version;
#endif
		init_test_corridor();
		Num_walls = 2;
		Walls[1] = {};
		Walls[1].state = WALL_DOOR_CLOSED;
		Segments[0].sides[4].wall_num = 1;
		vms_vector origin = {};
		const int flare = obj_create(OBJ_WEAPON, FLARE_ID, 0, &origin, &vmd_identity_matrix, F1_0 / 4, CT_WEAPON, MT_PHYSICS, RT_NONE);
		require(flare >= 0, "create flare stuck in a doorway");
		for (auto &entry : Stuck_objects) entry.wallnum = -1;
		Num_stuck_objects = 0;
		add_stuck_object(&Objects[flare], 0, 4);
		kill_stuck_objects(1);
		require(!Num_stuck_objects && Objects[flare].lifeleft == (version == 1 ? F1_0 / 4 : F1_0 / 8), "opening a door preserves native flare retirement timing");
		add_stuck_object(&Objects[flare], 0, 4);
		++Objects[flare].signature;
		Objects[flare].lifeleft = 10 * F1_0;
		d_tick_count = 0;
		remove_obsolete_stuck_objects();
		require(!Num_stuck_objects && Stuck_objects[0].wallnum == -1, "retire stale stuck-object signature");
		require(Objects[flare].lifeleft == (version == 1 ? 10 * F1_0 : F1_0 / 8), "native stale-entry cleanup leaves the replacement object's lifetime alone");
	}
#ifdef DXX_BUILD_DESCENT_II
	Current_mission = nullptr;
#endif
}

static void test_homing_targets()
{
#ifdef DXX_BUILD_DESCENT_II
	Mission mission = {};
	Current_mission = &mission;
	const int versions[] = { 2, 1, 2 };
#else
	const int versions[] = { 1 };
#endif
	for (const int version : versions)
		for (const int original : { 0, 1 }) {
#ifdef DXX_BUILD_DESCENT_II
			mission.descent_version = version;
#endif
			init_test_corridor();
			Game_mode = 0;
			Player_num = 0;
			Players[0].objnum = 0;
			Players[0].flags = 0;
			ConsoleObject = Viewer = &Objects[0];
			ConsoleObject->type = OBJ_PLAYER;
			ConsoleObject->id = 0;
			std::memset(&cheats, 0, sizeof(cheats));
			std::memset(&Robot_info[0], 0, sizeof(Robot_info[0]));
			Weapon_info[HOMING_ID].homing_flag = 1;
			set_homing_update_rate(25, original);
			vms_vector origin = { 0, 0, 0 }, wide = { 6 * F1_0, 0, 8 * F1_0 };
			const int missile = obj_create(OBJ_WEAPON, HOMING_ID, 0, &origin, &vmd_identity_matrix, F1_0 / 4, CT_WEAPON, MT_PHYSICS, RT_NONE);
			const int target = obj_create(OBJ_ROBOT, 0, 0, &wide, &vmd_identity_matrix, F1_0 / 2, CT_AI, MT_NONE, RT_NONE);
			require(missile >= 0 && target >= 0, "create homing target scene");
			object &homer = Objects[missile];
			homer.ctype.laser_info.parent_num = 0;
			homer.ctype.laser_info.parent_type = OBJ_PLAYER;
			homer.ctype.laser_info.parent_signature = ConsoleObject->signature;
			homer.ctype.laser_info.creation_framecount = 0;
			const unsigned rng_before = d_rand_get_call_count();
			require(find_homing_object_complete(&origin, &homer, OBJ_ROBOT, -1) == (version == 1 ? target : -1), "D1 keeps its original acquisition cone under both homing settings; D2 keeps its narrower cone");
			Objects[target].pos = { 0, 0, 8 * F1_0 };
			vms_vector mine_pos = { 0, 0, 5 * F1_0 };
			const int mine = obj_create(OBJ_WEAPON, PROXIMITY_ID, 0, &mine_pos, &vmd_identity_matrix, F1_0 / 2, CT_WEAPON, MT_NONE, RT_NONE);
			require(mine >= 0, "create foreign proximity bomb candidate");
			Objects[mine].ctype.laser_info.parent_signature = ConsoleObject->signature + 1;
			require(find_homing_object_complete(&origin, &homer, OBJ_ROBOT, -1) == (version == 1 ? target : mine), "D1 excludes proximity bombs from reacquisition while D2 retains its mine preference");
			obj_delete(mine);
			Objects[target].pos.x = F1_0;
			vms_vector ahead = { 0, 0, 9 * F1_0 };
			const int better = obj_create(OBJ_ROBOT, 0, 0, &ahead, &vmd_identity_matrix, F1_0 / 2, CT_AI, MT_NONE, RT_NONE);
			require(better >= 0, "create a better aligned replacement target");
			homer.ctype.laser_info.track_goal = target;
			fix dot = -1;
			const unsigned scan_frame = original ? missile : 0;
			require(track_track_goal(target, &homer, &dot, scan_frame, original) == (version == 2 && original ? better : target), "D1 retains a valid lock while original D2 periodically scans for a better one");
			require(dot > F1_0 * 9 / 10, "retention computes the target alignment");
			Objects[target].ctype.ai_info.CLOAKED = 1;
			dot = 123;
			require(track_track_goal(target, &homer, &dot, scan_frame ^ 1, original) == -1 && dot == 123, "cloaked lock is lost between scans without changing the unused dot");
			require(track_track_goal(target, &homer, &dot, scan_frame, original) == better, "the next scheduled scan reacquires an eligible target");
			Objects[better].ctype.ai_info.CLOAKED = 1;
			require(find_homing_object_complete(&origin, &homer, OBJ_ROBOT, -1) == -1, "cloaked robots cannot be acquired");
			Objects[better].ctype.ai_info.CLOAKED = 0;
			Objects[better].pos = { 0, 0, 20 * F1_0 };
			obj_relink(better, 1);
			Segments[0].children[4] = -1;
			require(find_homing_object_complete(&origin, &homer, OBJ_ROBOT, -1) == -1, "target acquisition uses real wall visibility");
			// A rendered target beyond the full-scan range remains eligible in D1
			for (int i = 0; i < Num_vertices; ++i) {
				Vertices[i].x *= 100;
				Vertices[i].y *= 100;
				Vertices[i].z *= 100;
			}
			validate_segment_all();
			Objects[target].ctype.ai_info.CLOAKED = 0;
			Objects[target].pos = { 0, 0, 300 * F1_0 };
#ifdef DXX_BUILD_DESCENT_II
			std::memset(Window_rendered_data, 0, sizeof(Window_rendered_data));
			Window_rendered_data[0].time = timer_query();
			Window_rendered_data[0].viewer = ConsoleObject;
			Window_rendered_data[0].num_objects = 1;
			Window_rendered_data[0].rendered_objects[0] = target;
#else
			Num_rendered_objects = 1;
			Ordered_rendered_object_list[0] = target;
#endif
			Gameplay_num_rendered_objects = 1;
			Gameplay_rendered_object_list[0] = target;
			require(find_homing_object(&origin, &homer) == (version == 1 ? target : -1), "D1 rendered acquisition retains its original range while D2 keeps its distance cap");
			{
				// All initial local-player acquisition uses the preceding fixed gameplay view
				Objects[target].pos = { F1_0, 0, 8 * F1_0 };
				Objects[better].pos = { 0, 0, 9 * F1_0 };
				obj_relink(better, 0);
				auto main_candidates = [&](std::initializer_list<int> candidates) {
					Gameplay_num_rendered_objects = static_cast<int>(candidates.size());
					std::copy(candidates.begin(), candidates.end(), Gameplay_rendered_object_list);
#ifdef DXX_BUILD_DESCENT_II
					Window_rendered_data[0].num_objects = static_cast<int>(candidates.size());
					std::copy(candidates.begin(), candidates.end(), Window_rendered_data[0].rendered_objects);
#else
					Num_rendered_objects = static_cast<int>(candidates.size());
					std::copy(candidates.begin(), candidates.end(), Ordered_rendered_object_list);
#endif
				};
				main_candidates({ target });
#ifdef DXX_BUILD_DESCENT_II
				Window_rendered_data[0].time = timer_query() - 2 * F1_0;
#endif
				require(find_homing_object(&origin, &homer) == target, "native main-view candidates do not expire with wall-clock time");
				for (int view_case = 0; view_case < 3; ++view_case) {
#ifdef DXX_BUILD_DESCENT_II
					// Keep the HUD camera eligible under D2 rules; it must never replace the D1 main list
					Window_rendered_data[1].time = timer_query() + F1_0;
					Window_rendered_data[1].viewer = ConsoleObject;
					Window_rendered_data[1].rear_view = 0;
					Window_rendered_data[1].num_objects = 1;
					Window_rendered_data[1].rendered_objects[0] = better;
					Window_rendered_data[0].time = timer_query() + F1_0;
					Window_rendered_data[0].rear_view = view_case == 1;
					Window_rendered_data[0].viewer = view_case == 2 ? &Objects[better] : ConsoleObject;
#endif
					require(find_homing_object(&origin, &homer) == target, "native main-view candidates survive rear/external views and competing HUD cameras");
					main_candidates({});
					require(find_homing_object(&origin, &homer) == -1, "an empty native main list does not trigger a complete scan or a HUD-camera search");
					main_candidates({ target });
				}
				Objects[better].pos = { -F1_0, 0, 8 * F1_0 };
				main_candidates({ target, better });
				require(find_homing_object(&origin, &homer) == better, "equal native alignments prefer the last candidate in render order");
				main_candidates({ better, target });
				require(find_homing_object(&origin, &homer) == target, "reversing equal candidates reverses the native winner");
				main_candidates({ target });
#ifdef DXX_BUILD_DESCENT_II
				std::memset(Window_rendered_data, 0, sizeof(Window_rendered_data));
#endif
				// Restore the surrounding fixture's target and blocked second-segment candidate
				Objects[target].pos = { 0, 0, 300 * F1_0 };
				Objects[better].pos = { 0, 0, 20 * F1_0 };
				obj_relink(better, 1);
			}
			homer.ctype.laser_info.parent_num = target;
			homer.ctype.laser_info.parent_type = OBJ_ROBOT;
			homer.ctype.laser_info.track_goal = -1;
			ConsoleObject->pos = { 0, 0, 8 * F1_0 };
			require(find_homing_object(&origin, &homer) == 0 && track_track_goal(-1, &homer, &dot, scan_frame, original) == 0, "robot-fired missiles acquire and reacquire the player");
			// Keep the stored target in sync with the acquired target passed on the next frame
			homer.ctype.laser_info.track_goal = 0;
			Players[0].flags = PLAYER_FLAGS_CLOAKED;
			require(find_homing_object(&origin, &homer) == -1 && track_track_goal(0, &homer, &dot, scan_frame, original) == -1, "robot-fired missiles lose the cloaked player");
			Players[0].flags = 0;
			homer.ctype.laser_info.parent_num = 0;
			homer.ctype.laser_info.parent_type = OBJ_PLAYER;
			homer.ctype.laser_info.track_goal = target;
			Objects[target].pos = { 0, 0, 8 * F1_0 };
			Game_mode = GM_NETWORK | GM_MULTI_COOP | GM_MULTI_ROBOTS;
			require(find_homing_object(&origin, &homer) == target, "cooperative player missiles acquire robots");
			require(track_track_goal(target, &homer, &dot, scan_frame ^ 1, original) == -1 && track_track_goal(target, &homer, &dot, scan_frame, original) == target, "cooperative tracking preserves the native rescan cadence");
			Game_mode = 0;
#ifdef DXX_BUILD_DESCENT_II
			Robot_info[0].companion = 1;
			require(find_homing_object_complete(&origin, &homer, OBJ_ROBOT, -1) == -1 && track_track_goal(target, &homer, &dot, scan_frame, original) == -1, "optional companions remain excluded from player homing targets in either profile");
			Robot_info[0].companion = 0;
#endif
			homer.id = CONCUSSION_ID;
			homer.lifeleft = 10 * F1_0;
			Weapon_info[CONCUSSION_ID].homing_flag = 0;
			Weapon_info[CONCUSSION_ID].damage_radius = 0;
			Weapon_info[CONCUSSION_ID].speed[Difficulty_level] = 20 * F1_0;
			for (const int thrust : { 0, 1 }) {
				Weapon_info[CONCUSSION_ID].thrust = thrust;
				homer.mtype.phys_info.velocity = { 0, 0, 40 * F1_0 };
				Laser_do_weapon_sequence(&homer, 0, F1_0 / 25, 0, original);
				require(homer.mtype.phys_info.velocity.z == (version == 1 && !thrust ? 40 : 20) * F1_0, "D1 caps only thrust-driven weapons while D2 retains its general speed cap");
			}
			require(d_rand_get_call_count() == rng_before, "target selection and retention do not consume simulation RNG");
		}
#ifdef DXX_BUILD_DESCENT_II
	Current_mission = nullptr;
	std::memset(Window_rendered_data, 0, sizeof(Window_rendered_data));
#else
	Num_rendered_objects = 0;
#endif
}

// Exercise actual collision traversal and texture sampling in both executables
static void test_wall_crossing()
{
	init_test_corridor();
	Segments[0].sides[4].wall_num = 0;
	Segments[1].sides[5].wall_num = 1;
	Game_mode = 0;
	std::memset(&cheats, 0, sizeof(cheats));
	Num_walls = 2;
	std::memset(Walls, 0, 2 * sizeof(Walls[0]));
	Walls[0].segnum = 0;
	Walls[0].sidenum = 4;
	Walls[1].segnum = 1;
	Walls[1].sidenum = 5;
	Walls[0].type = Walls[1].type = WALL_CLOSED;
	const grs_bitmap old_base = GameBitmaps[1], old_overlay = GameBitmaps[2];
	const bitmap_index old_texture1 = Textures[1], old_texture2 = Textures[2];
	bytes base(64 * 64), overlay(64 * 64);
	Textures[1].index = 1;
	Textures[2].index = 2;
	texmerge_init(4);
	auto query = [](int flags) {
		vms_vector start = { 0, 0, 0 }, end = { 0, 0, 20 * F1_0 };
		fvi_query request = {};
		request.p0 = &start;
		request.p1 = &end;
		request.startseg = 0;
		request.thisobjnum = -1;
		request.flags = flags;
		fvi_info hit = {};
		const int result = find_vector_intersection(&request, &hit);
		require(result == HIT_WALL || (result == HIT_NONE && hit.hit_seg == 1), "collision reaches the wall or the adjoining fixture cell");
		return result;
	};
#ifdef DXX_BUILD_DESCENT_II
	Mission mission = {};
	Current_mission = &mission;
	for (int version : { 2, 1, 2 }) {
		mission.descent_version = version;
#else
	{
#endif
		for (int encoded = 0; encoded < 2; ++encoded) {
			Segments[0].sides[4].tmap_num2 = 0;
			for (int pixel = 0; pixel < 64 * 64; ++pixel) base[pixel] = pixel % 64 < 32 ? TRANSPARENCY_COLOR : 7;
			gr_init_bitmap(&GameBitmaps[1], BM_LINEAR, 0, 0, 64, 64, 64, base.data());
			GameBitmaps[1].bm_flags = BM_FLAG_TRANSPARENT;
			if (encoded) require(gr_bitmap_rle_compress(&GameBitmaps[1]) != 0, "encode the actual collision bitmap as RLE");
			rle_cache_flush();
			Walls[0].type = WALL_CLOSED;
			for (auto &uv : Segments[0].sides[4].uvls) uv.u = F1_0 / 4;
			require(query(FQ_TRANSPOINT) == HIT_NONE, "transparent pixels admit a point query through a solid wall");
			require(query(0) == HIT_WALL, "ordinary collision still blocks at a transparent wall");
			for (auto &uv : Segments[0].sides[4].uvls) uv.u = -3 * F1_0 / 4;
			require(query(FQ_TRANSPOINT) == HIT_NONE, "negative UVs wrap to the same transparent pixel");
			for (auto &uv : Segments[0].sides[4].uvls) uv.u = 3 * F1_0 / 4;
			require(query(FQ_TRANSPOINT) == HIT_WALL, "opaque pixels stop a point query");
			require(query(FQ_TRANSWALL) == HIT_NONE, "whole-wall visibility queries ignore the sampled opaque pixel");
			Walls[0].type = WALL_DOOR;
			Walls[0].state = WALL_DOOR_CLOSED;
			require(query(FQ_TRANSPOINT) == HIT_WALL, "closed door opaque pixels block projectiles");
			for (auto &uv : Segments[0].sides[4].uvls) uv.u = F1_0 / 4;
			require(query(FQ_TRANSPOINT) == HIT_NONE, "closed door transparent pixels retain native D1 point-query semantics");
			Walls[0].state = WALL_DOOR_OPENING;
			require(query(FQ_TRANSPOINT) == HIT_NONE, "opening door transparent pixels admit projectiles");
			Walls[0].type = WALL_OPEN;
			require(query(0) == HIT_NONE, "open doorway admits ordinary collision traversal");
			Walls[0].type = WALL_CLOSED;
			std::fill(base.begin(), base.end(), 7);
			for (int y = 0; y < 64; ++y)
				for (int x = 0; x < 64; ++x) overlay[y * 64 + x] = x >= 32 && y >= 32 ? 254 : 7;
			gr_init_bitmap(&GameBitmaps[1], BM_LINEAR, 0, 0, 64, 64, 64, base.data());
			gr_init_bitmap(&GameBitmaps[2], BM_LINEAR, 0, 0, 64, 64, 64, overlay.data());
			GameBitmaps[2].bm_flags = BM_FLAG_SUPER_TRANSPARENT;
			if (encoded) {
				require(gr_bitmap_rle_compress(&GameBitmaps[1]) != 0 && gr_bitmap_rle_compress(&GameBitmaps[2]) != 0, "encode both layers of the merged collision texture");
			}
			rle_cache_flush();
			texmerge_flush();
			for (int rotation = 0; rotation < 4; ++rotation) {
				Segments[0].sides[4].tmap_num2 = static_cast<short>(2 | (rotation << 14));
				require(query(FQ_TRANSPOINT) == (rotation == 3 ? HIT_NONE : HIT_WALL), "rotated overlay supertransparency controls crossing through an opaque base");
			}
		}
	}
#ifdef DXX_BUILD_DESCENT_II
	Current_mission = nullptr;
#endif
	texmerge_close();
	rle_cache_close();
	GameBitmaps[1] = old_base;
	GameBitmaps[2] = old_overlay;
	Textures[1] = old_texture1;
	Textures[2] = old_texture2;
}

static void test_secret_area_powerup_names()
{
	auto named = [](int id, const char *expected) {
		const char *name = secret_area_powerup_name(nullptr, id);
		return name && !std::strcmp(name, expected);
	};
	require(named(POW_FULL_MAP, "Full map") && named(POW_HEADLIGHT, "Headlight"),
	        "secret area labels follow each game's map and headlight slots");
#ifdef DXX_BUILD_DESCENT_II
	require(named(POW_FLAG_RED, "Red flag") && !secret_area_powerup_name(nullptr, POW_HOARD_ORB),
	        "D2 flags have labels without importing the D1 radar slots");
#else
	require(named(POW_RADAR_ROBOTS, "Robot radar") && named(POW_RADAR_POWERUPS, "Powerup radar"),
	        "D1 retains both radar labels");
#endif
	require(!secret_area_powerup_name(nullptr, -1) && !secret_area_powerup_name(nullptr, MAX_POWERUP_TYPES),
	        "unknown powerups have no fallback label");
}

static void test_lives()
{
	Player_num = 0;
	Game_mode = 0;
	Newdemo_state = ND_STATE_NORMAL;
	cheats.enabled = 0;
	ConsoleObject = &Objects[0];
	ConsoleObject->type = OBJ_PLAYER;
	Players[0].shields = F1_0;
	Powerup_info[POW_EXTRA_LIFE].hit_sound = -1;
	Text_string[10] = const_cast<char *>("Extra life");
	object pickup = {};
	pickup.type = OBJ_POWERUP;
	pickup.id = POW_EXTRA_LIFE;
	Players[0].lives = 254;
	require(do_powerup(&pickup) != 0 && Players[0].lives == 255, "254 lives can consume one life");
	require(do_powerup(&pickup) == 0 && Players[0].lives == 255, "255 lives cannot wrap on pickup");
	Players[0].score = 49999;
	add_points_to_score(1);
	require(Players[0].lives == 255, "normal scoring cannot wrap lives");
	Players[0].lives = 254;
	Players[0].score = 49999;
	add_bonus_points_to_score(100001);
	require(Players[0].lives == 255, "multiple bonus lives saturate");
	add_bonus_points_to_score(50000);
	require(Players[0].lives == 255, "bonus scoring at cap");
}

#ifdef DXX_BUILD_DESCENT_II
static void make_d1_monitor_fixture()
{
	// Registered D1 table layout: textures, tmap info, sound maps, vclips, effects
	const size_t vclips = 8 + 800 * 2 + 800 * 26 + 250 * 2;
	const size_t effects = vclips + 4 + 70 * 82;
	const size_t bitmap_start = effects + 4 + 60 * 130;
	bytes pig(bitmap_start);
	set_int(pig, 0, static_cast<int>(bitmap_start));
	set_int(pig, 4, 9);
	set_short(pig, 8 + 1 * 2, 1); // D1 texture 1 -> D2 texture 0: live monitor
	set_short(pig, 8 + 3 * 2, 2); // D1 texture 3 -> D2 texture 1: destroyed monitor
	set_short(pig, 8 + 8 * 2, 3); // D1 texture 8 -> D2 texture 2: ordinary wall
	set_int(pig, effects, 2);
	const size_t clip = effects + 4;
	set_int(pig, clip, F1_0 / 2);
	set_int(pig, clip + 4, 2);
	set_int(pig, clip + 8, F1_0 / 4);
	set_short(pig, clip + 18, 4);
	set_short(pig, clip + 20, 5);
	set_short(pig, clip + 90, 1); // changing wall texture
	set_short(pig, clip + 92, -1);
	set_int(pig, clip + 102, 3); // destroyed texture
	const size_t lava = clip + 130;
	set_int(pig, lava, F1_0 / 2);
	set_int(pig, lava + 4, 2);
	set_int(pig, lava + 8, F1_0 / 4);
	set_short(pig, lava + 18, 4);
	set_short(pig, lava + 20, 5);
	set_short(pig, lava + 90, 333); // D1 misc11 -> D2 texture 409, in a different effect slot
	set_short(pig, lava + 92, -1);
	set_int(pig, lava + 98, -1);
	set_int(pig, lava + 102, -1);
	append_int(pig, 5);
	append_int(pig, 0);
	for (int i = 0; i < 5; ++i) {
		bytes header(17);
		header[0] = 'm';
		header[1] = '0' + i;
		header[9] = header[10] = 2;
		set_int(header, 13, i * 4);
		append(pig, header);
	}
	for (int i = 0; i < 5; ++i) append(pig, bytes(4, 10 + i));
	write_fixture("descent.pig", pig);
	bytes palette(9472);
	for (int i = 0; i < 256; ++i) {
		palette[i * 3] = i % 64;
		palette[i * 3 + 1] = i / 64;
	}
	std::memcpy(gr_palette, palette.data(), sizeof(gr_palette));
	write_fixture("palette.256", palette);
	// Remap D2's border index to an escaped RLE value to exercise size growth
	std::memcpy(palette.data() + 154 * 3, gr_palette + 240 * 3, 3);
	write_fixture("groupa.256", palette);
}

static void test_d1_monitors()
{
	const std::string original_write_dir = PHYSFS_getWriteDir();
	const std::string fixture_dir = original_write_dir + "/d1-monitor-fixtures";
	require(PHYSFS_mkdir("d1-monitor-fixtures") && PHYSFS_mount(fixture_dir.c_str(), nullptr, 0) && PHYSFS_setWriteDir(fixture_dir.c_str()), "isolate monitor PIG from exit-model fixtures");
	make_d1_monitor_fixture();
	grs_bitmap extra = {};
	require(!read_extra_bitmap_d1_pig("missing", &extra) && !extra.bm_data, "a missing exit texture leaves its slot empty");
	require(read_extra_bitmap_d1_pig("M4", &extra) && extra.bm_data && extra.bm_w == 2 && extra.bm_h == 2,
	        "the last D1 bitmap remains available to the exit texture fallback");
	gr_free_bitmap_data(&extra);
	hashtable_init(&AllBitmapsNames, MAX_BITMAP_FILES);
	Num_bitmap_files = 0;
	unsigned char stock_pixels[10][4];
	for (int i = 0; i < 10; ++i) {
		char name[13];
		std::snprintf(name, sizeof(name), i < 6 ? "monitor#%d" : "light%d", i);
		std::memset(stock_pixels[i], 40 + i, sizeof(stock_pixels[i]));
		piggy_register_bitmap(&GameBitmaps[i], name, 1);
	}
	NumTextures = 410;
	Textures[0].index = 1;
	Textures[1].index = 3;
	Textures[2].index = 4;
	Textures[3].index = 6;
	Textures[4].index = 7;
	Textures[409].index = 8;
	for (int i = 0; i < NumTextures; ++i) TmapInfo[i].destroyed = -1;
	TmapInfo[2].destroyed = 3;
	TmapInfo[3].destroyed = 4;
	Num_effects = 3;
	std::memset(Effects, 0, sizeof(Effects));
	Effects[0].vc.num_frames = 2;
	Effects[0].vc.frame_time = F1_0 / 8;
	Effects[0].vc.frames[0].index = 1;
	Effects[0].vc.frames[1].index = 2;
	Effects[0].changing_wall_texture = 0;
	Effects[0].changing_object_texture = -1;
	Effects[0].dest_bm_num = 1;
	Effects[0].crit_clip = -1;
	Effects[1].vc.num_frames = -1;
	Effects[1].changing_wall_texture = -1;
	Effects[1].changing_object_texture = -1;
	Effects[2] = Effects[0];
	Effects[2].changing_wall_texture = 409;
	Effects[2].dest_bm_num = -1;
	Effects[2].vc.frames[0].index = 8;
	Effects[2].vc.frames[1].index = 9;
	for (int pass = 0; pass < 2; ++pass) {
		for (int i = 0; i < 10; ++i) {
			gr_init_bitmap(&GameBitmaps[i], BM_LINEAR, 0, 0, 2, 2, 2, stock_pixels[i]);
			piggy_bitmap_set_file_state(i, 100 + i, BM_FLAG_TRANSPARENT);
		}
		unsigned char light_rle[] = { 14, 0, 0, 0, 4, 4, 154, 0xe1, 255, 0xe0, 154, 0xe1, 254, 0xe0 };
		unsigned char light_raw[] = { 154, 255, 154, 254 };
		GameBitmaps[6].bm_data = light_rle;
		GameBitmaps[6].bm_flags = BM_FLAG_RLE | BM_FLAG_TRANSPARENT | BM_FLAG_SUPER_TRANSPARENT;
		GameBitmaps[7].bm_data = light_raw;
		GameBitmaps[7].bm_flags = BM_FLAG_TRANSPARENT | BM_FLAG_SUPER_TRANSPARENT;
		for (int i : { 6, 7 }) piggy_bitmap_set_file_state(i, 100 + i, GameBitmaps[i].bm_flags);
		load_d1_bitmap_replacements();
		for (int i : { 6, 7 }) {
			grs_bitmap *light = &GameBitmaps[i];
			if (light->bm_flags & BM_FLAG_RLE) light = rle_expand_texture(light);
			require(light->bm_data[0] == 240 && light->bm_data[1] == 255 && light->bm_data[2] == 240 && light->bm_data[3] == 254, "destroyed D2 light uses D1 colors and preserves both transparency indices");
			require(piggy_bitmap_get_offset(i) == 0 && (GameBitmaps[i].bm_flags & (BM_FLAG_TRANSPARENT | BM_FLAG_SUPER_TRANSPARENT)) == (BM_FLAG_TRANSPARENT | BM_FLAG_SUPER_TRANSPARENT), "remapped light keeps transparency flags and cannot page in unconverted D2 pixels");
		}
		require(GameBitmaps[6].bm_data[0] == 16, "converted light RLE can grow without overlapping the next bitmap");
		require(light_rle[6] == 154 && light_raw[0] == 154, "retained light conversion leaves source pixels unchanged");
		for (int i : { 1, 2, 3 }) {
			require(GameBitmaps[i].bm_data == stock_pixels[i] && GameBitmaps[i].bm_data[0] == 40 + i, "generic D1 replacement preserves monitor frames and destroyed image");
			require(piggy_bitmap_get_offset(i) == 100 + i && piggy_bitmap_get_file_flags(i) == BM_FLAG_TRANSPARENT, "protected monitor paging state preserved");
		}
		require(GameBitmaps[4].bm_data[0] == 12 && GameBitmaps[5].bm_data == GameBitmaps[4].bm_data, "ordinary walls and unprotected animation clones still replaced");
		Textures[0].index = 1;
		if (pass == 1) {
			// A new PIG or custom image can replace the slot before arena cleanup
			GameBitmaps[7].bm_data = light_raw;
			piggy_bitmap_set_file_state(7, 207, BM_FLAG_TRANSPARENT);
		}
		free_bitmap_replacements();
		require(piggy_bitmap_get_offset(6) == 106 && GameBitmaps[6].bm_flags == BM_FLAG_PAGED_OUT && piggy_bitmap_get_file_flags(6) == (BM_FLAG_RLE | BM_FLAG_TRANSPARENT | BM_FLAG_SUPER_TRANSPARENT), "light cleanup restores original D2 paging for the next level");
		if (pass == 0)
			require(piggy_bitmap_get_offset(7) == 107 && GameBitmaps[7].bm_flags == BM_FLAG_PAGED_OUT, "raw light cleanup restores D2 paging");
		else
			require(piggy_bitmap_get_offset(7) == 207 && GameBitmaps[7].bm_data == light_raw, "light cleanup preserves a newer replacement");
	}
	free_bitmap_replacements();
	rle_cache_close();
	free_d1_tmap_nums();
	hashtable_free(&AllBitmapsNames);
	for (int i = 0; i < 10; ++i) GameBitmaps[i].bm_data = nullptr;
	write_fixture("palette.256", bytes(64));
	require(!read_extra_bitmap_d1_pig("m0", &extra) && !extra.bm_data, "the exit fallback needs a complete D1 palette");
	require(PHYSFS_delete("descent.pig") != 0 && PHYSFS_delete("palette.256") != 0, "remove D1 monitor fixtures");
	require(PHYSFS_delete("groupa.256") != 0, "remove retained light palette fixture");
	require(PHYSFS_setWriteDir(original_write_dir.c_str()) && PHYSFS_unmount(fixture_dir.c_str()), "restore fixture search path");
}

static void test_d1_native_bitmaps()
{
	bytes pig(12 + 3 * 17);
	set_int(pig, 0, 4);
	set_int(pig, 4, 3);
	const size_t raw_header = 12;
	const size_t rle_header = raw_header + 17;
	const size_t anim_header = rle_header + 17;
	std::memcpy(pig.data() + raw_header, "cockpit", 7);
	pig[raw_header + 8] = 128;
	pig[raw_header + 9] = 64;
	pig[raw_header + 10] = 1;
	pig[raw_header + 11] = BM_FLAG_TRANSPARENT | BM_FLAG_SUPER_TRANSPARENT;
	pig[raw_header + 12] = 154;
	std::memcpy(pig.data() + rle_header, "sprdblob", 8);
	pig[rle_header + 9] = 3;
	pig[rle_header + 10] = 1;
	pig[rle_header + 11] = BM_FLAG_RLE | BM_FLAG_TRANSPARENT | BM_FLAG_SUPER_TRANSPARENT;
	set_int(pig, rle_header + 13, 320);
	std::memcpy(pig.data() + anim_header, "misc11", 6);
	pig[anim_header + 8] = 64 | 3;
	pig[anim_header + 9] = 2;
	pig[anim_header + 10] = 1;
	set_int(pig, anim_header + 13, 331);
	bytes cockpit(320, 154);
	cockpit[318] = 254;
	cockpit[319] = 255;
	append(pig, cockpit);
	const bytes encoded = { 11, 0, 0, 0, 6, 154, 225, 254, 225, 255, 224 };
	append(pig, encoded);
	append(pig, { 2, 3 });
	bytes palette(9472);
	for (int i = 0; i < 768; ++i) palette[i] = static_cast<unsigned char>(i % 64);
	for (size_t i = 768; i < palette.size(); ++i) palette[i] = static_cast<unsigned char>(i % 251);
	write_fixture("native-d1.pig", pig);
	write_fixture("native-d1.256", palette);
	unsigned char previous_palette[768];
	std::memcpy(previous_palette, gr_palette, sizeof(previous_palette));
	std::memset(gr_palette, 0, sizeof(previous_palette));
	const int previous_count = Num_bitmap_files;
	Num_bitmap_files = 0;
	grs_bitmap previous_live_bitmap;
	std::memcpy(&previous_live_bitmap, &GameBitmaps[1], sizeof(previous_live_bitmap));
	d1_bitmap_generation *generation = d1_in_d2_read_bitmaps("native-d1.pig", "native-d1.256");
	require(generation && generation->bitmap_count == 3, "prepare every D1 bitmap without a D2 bitmap registry");
	require(generation->bitmaps[1].bm_w == 320 && generation->bitmaps[1].bm_rowsize == 320, "native D1 cockpit preserves its large-width flag");
	require(std::memcmp(generation->bitmaps[1].bm_data, cockpit.data(), cockpit.size()) == 0 && generation->bitmaps[1].avg_color == 154, "native D1 bitmap colors and transparency survive an unrelated live palette");
	require(std::memcmp(generation->bitmaps[2].bm_data, encoded.data(), encoded.size()) == 0, "native D1 RLE data retains original palette indices");
	require(std::strcmp(generation->names[1], "cockpit") == 0 && std::strcmp(generation->names[3], "misc11#3") == 0 && generation->bitmaps[3].bm_data[0] == 2, "native D1 bitmap source indices and animation names are preserved");
	require(std::memcmp(generation->palette, palette.data(), sizeof(generation->palette)) == 0 && gr_palette[1] == 0, "preparation owns the original D1 palette without publishing it");
	require(std::memcmp(generation->fade_table, palette.data() + 768, sizeof(generation->fade_table)) == 0, "original D1 light-level lookup colors are retained");
	require(Num_bitmap_files == 0 && std::memcmp(&GameBitmaps[1], &previous_live_bitmap, sizeof(previous_live_bitmap)) == 0, "preparation leaves active engine bitmap tables untouched");
	set_int(pig, rle_header + 13, static_cast<int>(pig.size()));
	write_fixture("native-d1.pig", pig);
	require(!d1_in_d2_read_bitmaps("native-d1.pig", "native-d1.256"), "invalid bitmap after a valid frame rejects the whole staged generation");
	require(generation->bitmaps[1].bm_data[0] == 154, "failed preparation leaves the earlier generation intact");
	d1_in_d2_free_bitmaps(generation);
	Num_bitmap_files = previous_count;
	std::memcpy(gr_palette, previous_palette, sizeof(previous_palette));
	require(PHYSFS_delete("native-d1.pig") && PHYSFS_delete("native-d1.256"), "remove native D1 bitmap fixtures");
}

static void test_d1_text_resources()
{
	bytes text;
	for (int i = 0; i < 622; ++i) {
		const std::string line = i == 116 ? "SPREADFIRE\r\n" : "original-" + std::to_string(i) + "\\nline\\tend\r\n";
		text.insert(text.end(), line.begin(), line.end());
	}
	write_fixture("d1-text.tex", text);
	require(d1_in_d2_read_text("d1-text.tex", 0), "read original text without a D2 text bank");
	require(std::strcmp(TXT_NEW_GAME, "original-0\nline\tend") == 0, "D1 text preserves escapes and handles CRLF");
	require(std::strcmp(TXT_SECRET_EXIT, "original-547\nline\tend") == 0, "D2 symbolic text resolves to the original D1 ordinal");
	require(std::strcmp(TXT_W_SPREADFIRE_S, "SPREAD") == 0, "original Spreadfire label fits the D1 weapon box");
	require(std::strcmp(TXT_HELP, "Type '%s -help' for a list of command-line options.") == 0, "format-incompatible text uses its call-site contract");
	require(std::strcmp(TXT_CONTROL_WINJOY, "Windows 95 Joystick") == 0, "D2-only controls use built-in text without D2 assets");
	write_fixture("d1-text.tex", { 'b', 'a', 'd', '\n' });
	require(!d1_in_d2_read_text("d1-text.tex", 0) && std::strcmp(TXT_SECRET_EXIT, "original-547\nline\tend") == 0, "failed text preparation leaves the active text intact");
	free_text();
	require(!d1_in_d2_free_text() && Text_string[350] == nullptr, "D1 text retirement avoids the D2 separately allocated string cleanup");
	require(PHYSFS_delete("d1-text.tex"), "remove text fixture");
}

static void test_loaded_d1_weapon_firing(bool d1)
{
	Player_num = 0;
	Player_is_dead = 0;
	Difficulty_level = 2;
	Game_mode = 0;
	FrameTime = F1_0 / 64;
	player &player = Players[Player_num];
	ConsoleObject = Viewer = &Objects[player.objnum];
	player.primary_weapon = SPREADFIRE_INDEX;
	player.primary_weapon_flags |= HAS_SPREADFIRE_FLAG;
	player.energy = 100 * F1_0;
	Next_laser_fire_time = GameTime64;
	const int accounting = Primary_weapon_to_weapon_info[SPREADFIRE_INDEX];
	require(accounting == 12, "Spreadfire accounting remains record 12");
	Num_awareness_events = 0;
	do_laser_firing_player();
	require(Num_awareness_events == (d1 ? 0 : 3), "D1 leaves awareness to impacts while each D2 Spreadfire shot retains its firing event");
	int shots = 0;
	for (int i = 0; i <= Highest_object_index; ++i) {
		const object &shot = Objects[i];
		if (shot.type == OBJ_WEAPON && shot.ctype.laser_info.parent_num == player.objnum) {
			++shots;
			require(shot.id == (d1 ? 20 : 12), "normal player firing selects the profile's Spreadfire projectile");
			require(shot.shields == Weapon_info[shot.id].strength[Difficulty_level], "Spreadfire damage comes from its projectile record");
		}
	}
	require(shots == 3, "normal Spreadfire firing creates all three bolts");
	require(player.energy == 100 * F1_0 - Weapon_info[accounting].energy_usage / Weapon_info[accounting].fire_count, "Spreadfire charges the accounting record rather than the projectile");
	require(Next_laser_fire_time == GameTime64 + Weapon_info[accounting].fire_wait, "Spreadfire uses the accounting record's cooldown");

	// A target straight ahead of the missile's orientation but perpendicular to its velocity
	vms_vector position;
	vm_vec_scale_add(&position, &ConsoleObject->pos, &ConsoleObject->orient.fvec, -2 * F1_0);
	const int missile = Laser_create_new(&ConsoleObject->orient.fvec, &position, ConsoleObject->segnum, player.objnum, HOMING_ID, 0);
	require(missile >= 0, "create a homing missile in the loaded level");
	object &homer = Objects[missile];
	homer.pos = position;
	homer.orient = ConsoleObject->orient;
	vm_vec_copy_scale(&homer.mtype.phys_info.velocity, &ConsoleObject->orient.rvec, 40 * F1_0);
	homer.ctype.laser_info.creation_time = GameTime64 - F1_0;
	homer.ctype.laser_info.track_goal = player.objnum;
	homer.lifeleft = 10 * F1_0;
	player.flags &= ~PLAYER_FLAGS_CLOAKED;
	Laser_do_weapon_sequence(&homer, 1, FrameTime, missile ^ 1, 1);
	require(homer.lifeleft == 10 * F1_0 - (d1 ? 4 * FrameTime : 0), "D1 steering measures the velocity turn with its capped lifetime cost; D2 keeps its existing rule");

	require(digi_xlat_sound(SOUND_GOOD_SELECTION_PRIMARY) >= 0 &&
	            digi_xlat_sound(SOUND_GOOD_SELECTION_SECONDARY) >= 0,
	        "both weapon selection sounds resolve in the loaded sound bank");
	if (d1) {
		const auto saved_player = player;
		player.primary_weapon_flags |= HAS_LASER_FLAG | HAS_VULCAN_FLAG;
		player.primary_ammo[VULCAN_INDEX] = 1000;
		// Repeat the touch wheel's direct number-key selection, including reselects
		for (int variant = 0; variant < 8; ++variant) {
			player.laser_level = variant % 4;
			player.flags = variant >= 4 ? PLAYER_FLAGS_QUAD_LASERS : 0;
			for (int weapon : { VULCAN_INDEX, LASER_INDEX, LASER_INDEX, VULCAN_INDEX, VULCAN_INDEX }) {
				do_weapon_select(weapon, 0);
				require(player.primary_weapon == weapon, "D1 repeated direct selection never toggles into a D2 super weapon");
				const fix energy = player.energy;
				const int ammo = player.primary_ammo[VULCAN_INDEX];
				Next_laser_fire_time = GameTime64;
				do_laser_firing_player();
				require(weapon == VULCAN_INDEX ? player.primary_ammo[VULCAN_INDEX] < ammo : player.energy < energy,
				        "primary fire still consumes the selected weapon's resource after switching");
			}
			select_weapon(variant + 5, 0, 0, 0);
			require(player.primary_weapon == LASER_INDEX, "D1 direct laser aliases resolve to the real laser inventory slot");
		}
		player = saved_player;
	} else {
		const auto saved_player = player;
		ubyte saved_last_super[MAX_PRIMARY_WEAPONS];
		std::memcpy(saved_last_super, Primary_last_was_super, sizeof(saved_last_super));
		// D2 super lasers upgrade laser_level; they never own inventory slot 5
		player.primary_weapon_flags = HAS_LASER_FLAG | HAS_VULCAN_FLAG;
		for (int level = 0; level <= MAX_SUPER_LASER_LEVEL; ++level) {
			for (int quad = 0; quad < 2; ++quad) {
				player.laser_level = level;
				player.flags = quad ? PLAYER_FLAGS_QUAD_LASERS : 0;
				player.energy = 100 * F1_0;
				player.primary_ammo[VULCAN_INDEX] = 1000;
				player.primary_weapon = LASER_INDEX;
				// Also exercise fallback from remembered upgrades that are no longer owned
				Primary_last_was_super[LASER_INDEX] = Primary_last_was_super[VULCAN_INDEX] = 1;
				require(!(player_has_weapon(Player_num, SUPER_LASER_INDEX, 0) & HAS_WEAPON_FLAG),
				        "D2 laser upgrades never make the dummy super-laser inventory slot selectable");
				for (int weapon : { VULCAN_INDEX, LASER_INDEX, LASER_INDEX, VULCAN_INDEX, VULCAN_INDEX }) {
					do_weapon_select(weapon, 0);
					require(player.primary_weapon == weapon, "D2 direct selection and reselects retain the owned laser or Vulcan slot");
					const fix energy = player.energy;
					const int ammo = player.primary_ammo[VULCAN_INDEX];
					Next_laser_fire_time = GameTime64;
					do_laser_firing_player();
					require(weapon == VULCAN_INDEX ? player.primary_ammo[VULCAN_INDEX] < ammo : player.energy < energy,
					        "D2 lasers and Vulcan still fire after reselecting, with or without super laser upgrades");
				}
			}
		}
		std::memcpy(Primary_last_was_super, saved_last_super, sizeof(saved_last_super));
		player = saved_player;
	}
}

static void check_profile_fonts(bool d1)
{
	gamefont_choose_game_font(640, 480);
	const char *prefix = d1 ? "d1-original/" : "d2-original/";
	for (int i = 0; i < MAX_FONTS; ++i) {
		const char *name = gamefont_curfontname(i);
		require(std::strncmp(name, prefix, std::strlen(prefix)) == 0, "font resolves from the selected game's own archive");
		require((std::strstr(name, "h.fnt") == nullptr) == d1, "original D1 does not inherit D2 high-resolution fonts");
		PHYSFS_file *file = PHYSFSX_openReadBuffered(name);
		require(file != nullptr, "open selected source font");
		require(PHYSFS_seek(file, 8) != 0, "seek original font geometry");
		const int width = PHYSFSX_readShort(file), height = PHYSFSX_readShort(file);
		PHYSFS_close(file);
		require(Gamefonts[i] && Gamefonts[i]->ft_w == width && Gamefonts[i]->ft_h == height, "font geometry matches the original archive definition");
	}
	// Remapping reopens saved font paths and must retain the full archive prefix
	gr_remap_color_fonts();
	gr_remap_mono_fonts();
	gr_set_curfont(GAME_FONT);
	gr_set_fontcolor(1, -1);
	gr_string(0, 0, "Original profile font");
	load_palette(MENU_PALETTE, 0, 1);
	if (d1) {
		ubyte original_palette[768];
		PHYSFS_file *file = PHYSFSX_openReadBuffered("d1-original/palette.256");
		require(file && PHYSFS_readBytes(file, original_palette, sizeof(original_palette)) == sizeof(original_palette), "read original D1 menu palette");
		PHYSFS_close(file);
		require(std::memcmp(gr_palette, original_palette, sizeof(original_palette)) == 0, "interactive menu palette uses original D1 colors");
	}
	nm_draw_background1(Menu_pcx_name);
	require(nm_background1.bm_data && (!d1 || (nm_background1.bm_w == 320 && nm_background1.bm_h == 200)), "draw the original fullscreen menu without substituting D2 art");
	nm_draw_background1(STARS_BACKGROUND);
	load_palette(MENU_PALETTE, 0, 1);
	nm_draw_background(0, 0, 320, 200);
	require(nm_background.bm_data && (!d1 || (nm_background.bm_w == 320 && nm_background.bm_h == 200)), "draw the original framed menu background");
}

static void check_profile_resources(bool d1)
{
	char path[PATH_MAX];
	const char *prefix = d1 ? "d1-original/" : "d2-original/";
	require(d1_in_d2_presentation_resource("font1-1.fnt", path, sizeof(path)) != 0, "resolve the selected game's base font");
	require(std::strncmp(path, prefix, std::strlen(prefix)) == 0, "base resources use the selected profile regardless of archive order");
	if (d1) {
		require(!d1_in_d2_presentation_resource("font1-1h.fnt", path, sizeof(path)), "missing D1 high-resolution art must not fall back to the D2 archive");
		require(d1_in_d2_presentation_resource("brief03.pcx", path, sizeof(path)) != 0, "resolve the original D1 robot briefing background");
		grs_bitmap screen = {};
		ubyte colors[768];
		require(pcx_read_bitmap(path, &screen, BM_LINEAR, colors) == PCX_ERROR_NONE, "decode the original D1 briefing image and its palette");
		require(screen.bm_w == 320 && screen.bm_h == 200, "retain original registered D1 briefing geometry");
		gr_free_bitmap_data(&screen);
	}
	bytes custom = { 'D', 'H', 'F' };
	const char name[13] = "font1-1.fnt";
	custom.insert(custom.end(), name, name + sizeof(name));
	append_int(custom, 4);
	append(custom, { 19, 20, 21, 22 });
	write_fixture("presentation-override.hog", custom);
	require(PHYSFS_mount("presentation-override.hog", nullptr, 0) != 0, "mount a mission's same-named presentation replacement");
	require(d1_in_d2_presentation_resource("FONT1-1.FNT", path, sizeof(path)) && std::strcmp(path, "FONT1-1.FNT") == 0, "custom resource precedence remains case insensitive");
	PHYSFS_file *file = PHYSFSX_openReadBuffered(path);
	ubyte replacement[4] = {};
	require(file && PHYSFS_readBytes(file, replacement, sizeof(replacement)) == 4 && replacement[0] == 19, "resolved custom resource supplies the mission's bytes");
	PHYSFS_close(file);
	require(PHYSFS_unmount("presentation-override.hog") != 0, "retire mission presentation replacement");
	require(d1_in_d2_presentation_resource("font1-1.fnt", path, sizeof(path)) && std::strncmp(path, prefix, std::strlen(prefix)) == 0, "custom-to-stock transition restores the selected base resource");
}

static const char *Cockpit_dump_prefix;

static void check_profile_cockpit(bool d1)
{
	const auto saved_player = Players[Player_num];
	const int saved_mode = PlayerCfg.CurrentCockpitMode, saved_screen = Screen_mode;
	const int saved_hires = GameArg.GfxHiresGFXAvailable, saved_hud = PlayerCfg.HudMode;
	const int saved_rear = Rear_view;
	object *saved_viewer = Viewer;
	Viewer = &Objects[Players[Player_num].objnum];
	GameArg.GfxHiresGFXAvailable = 1; // D2 startup capability must not choose D1 source layout
	PlayerCfg.HudMode = 0;
	Screen_mode = SCREEN_GAME;
	Game_screen_mode = SM(640, 480);
	GameCfg.TexFilt = 0;
	// Restore the level palette after the preceding menu presentation checks
	load_palette(Current_level_palette, 0, 1);
	gr_palette_load(gr_palette);
	Players[Player_num].energy = 70 * F1_0;
	Players[Player_num].shields = 80 * F1_0;
	Players[Player_num].flags = PLAYER_FLAGS_BLUE_KEY | PLAYER_FLAGS_GOLD_KEY | PLAYER_FLAGS_RED_KEY | PLAYER_FLAGS_QUAD_LASERS;
	Players[Player_num].laser_level = 2;
	Players[Player_num].primary_weapon = LASER_INDEX;
	Players[Player_num].secondary_weapon = HOMING_INDEX;
	Players[Player_num].secondary_ammo[HOMING_INDEX] = 7;
	Players[Player_num].secondary_ammo[PROXIMITY_INDEX] = 3;
	Players[Player_num].homing_object_dist = -1;
	for (int mode : { CM_FULL_COCKPIT, CM_STATUS_BAR, CM_REAR_VIEW }) {
		std::fprintf(stderr, "Drawing %s cockpit mode %d: viewport\n", d1 ? "D1" : "D2", mode);
		PlayerCfg.CurrentCockpitMode = mode;
		Rear_view = mode == CM_REAR_VIEW;
		init_cockpit();
		init_gauges();
		std::fprintf(stderr, "Cockpit mode %d: background\n", mode);
		if (d1 && mode == CM_STATUS_BAR)
			require(Screen_3d_window.cv_bitmap.bm_h == int(480 * 2 / 2.72), "D1 status-bar viewport scales from the source artwork, not D2 high-resolution capability");
		gr_set_current_canvas(nullptr);
		gr_clear_canvas(BM_XRGB(0, 0, 20));
		gr_set_current_canvas(&Screen_3d_window);
		render_frame(0, 0);
		gr_set_current_canvas(nullptr);
		update_cockpits();
		std::fprintf(stderr, "Cockpit mode %d: gauges\n", mode);
		if (mode != CM_REAR_VIEW) render_gauges();
		require(glGetError() == GL_NO_ERROR, "cockpit and gauge draw uses valid graphics resources");
		std::fprintf(stderr, "Cockpit mode %d: pixels\n", mode);
		if (mode == CM_FULL_COCKPIT) {
			grs_bitmap *key = &GameBitmaps[(d1 ? Gauges[24] : Gauges_hires[24]).index];
			if (key->bm_flags & BM_FLAG_RLE) key = rle_expand_texture(key);
			int checked = 0;
			for (int y = 0; y < key->bm_h; ++y)
				for (int x = 0; x < key->bm_w; ++x) {
					const int color = key->bm_data[y * key->bm_rowsize + x];
					if (color == TRANSPARENCY_COLOR) continue;
					ubyte pixel[3];
					glReadPixels(d1 ? int((45 + x + .5) * 2) : 535 + x,
					             479 - (d1 ? int((152 + y + .5) * 2.4) : 374 + y), 1, 1, GL_RGB, GL_UNSIGNED_BYTE, pixel);
					for (int c = 0; c < 3; ++c) {
						if (std::abs(int(pixel[c]) - int(gr_palette[color * 3 + c]) * 4) > 3)
							std::fprintf(stderr, "D%d key (%d,%d) palette index %d channel %d: actual %u palette %u current %u player %d mode %d\n",
							             d1 ? 1 : 2, x, y, color, c, pixel[c], gr_palette[color * 3 + c], gr_current_pal[color * 3 + c], Player_num, Game_mode);
						require(std::abs(int(pixel[c]) - int(gr_palette[color * 3 + c]) * 4) <= 3, "key gauge renders original pixels at its profile's source position");
					}
					++checked;
				}
			require(checked > 5, "key placement verification covers opaque source pixels");
		}
		if (mode != CM_REAR_VIEW) {
			std::fprintf(stderr, "Cockpit mode %d: camera\n", mode);
			ubyte surround_before[3], surround_after[3];
			glReadPixels(320, 240, 1, 1, GL_RGB, GL_UNSIGNED_BYTE, surround_before);
			object *viewer = &Objects[Players[Player_num].objnum];
			object *saved_viewer = Viewer;
			Viewer = viewer;
			do_cockpit_window_view(0, viewer, 1, WBU_REAR, "REAR");
			do_cockpit_window_view(1, viewer, 0, WBU_COOP, "FRONT");
			glReadPixels(320, 240, 1, 1, GL_RGB, GL_UNSIGNED_BYTE, surround_after);
			require(std::memcmp(surround_before, surround_after, sizeof(surround_before)) == 0, "cockpit cameras preserve pixels outside their viewports");
			require(Viewer == viewer && glGetError() == GL_NO_ERROR, "shared camera rendering restores the viewer and uses valid cockpit resources");
			Viewer = saved_viewer;
		}
#ifdef HAVE_LIBPNG
		if (Cockpit_dump_prefix) {
			bytes pixels(640 * 480 * 3);
			glPixelStorei(GL_PACK_ALIGNMENT, 1);
			glReadPixels(0, 0, 640, 480, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());
			std::string path = std::string(Cockpit_dump_prefix) + (d1 ? "-d1-" : "-d2-") + std::to_string(mode) + ".png";
			png_image image = {};
			image.version = PNG_IMAGE_VERSION;
			image.width = 640;
			image.height = 480;
			image.format = PNG_FORMAT_RGB;
			require(png_image_write_to_file(&image, path.c_str(), 0, pixels.data(), -640 * 3, nullptr) != 0, "write cockpit visual review artifact");
		}
#endif
	}
	close_gauges();
	Players[Player_num] = saved_player;
	PlayerCfg.CurrentCockpitMode = saved_mode;
	PlayerCfg.HudMode = saved_hud;
	Screen_mode = saved_screen;
	GameArg.GfxHiresGFXAvailable = saved_hires;
	Rear_view = saved_rear;
	Viewer = saved_viewer;
	std::fprintf(stderr, "Original %s cockpit/full/status/rear drawing passed\n", d1 ? "D1" : "D2");
}

static bytes snapshot_feature_consumers()
{
	bytes result;
	auto capture = [&](const void *data, size_t size) {
		const auto *first = static_cast<const unsigned char *>(data);
		result.insert(result.end(), first, first + size);
	};
	// Preparation must not modify any live definitions, palette, sample rate,
	// registry counters or model pointers, regardless of the active profile
	for (const auto &entry : { std::make_pair(static_cast<const void *>(Robot_info), sizeof(Robot_info)),
	                           { Robot_joints, sizeof(Robot_joints) },
	                           { Polygon_models, sizeof(Polygon_models) },
	                           { Weapon_info, sizeof(Weapon_info) },
	                           { Powerup_info, sizeof(Powerup_info) },
	                           { Vclip, sizeof(Vclip) },
	                           { Effects, sizeof(Effects) },
	                           { Textures, sizeof(Textures) },
	                           { TmapInfo, sizeof(TmapInfo) },
	                           { ObjBitmaps, sizeof(ObjBitmaps) },
	                           { ObjBitmapPtrs, sizeof(ObjBitmapPtrs) },
	                           { Sounds, sizeof(Sounds) },
	                           { AltSounds, sizeof(AltSounds) },
	                           { GameSounds, sizeof(GameSounds) },
	                           { GameBitmaps, sizeof(GameBitmaps) },
	                           { gr_palette, sizeof(gr_palette) },
	                           { gr_fade_table, sizeof(gr_fade_table) } })
		capture(entry.first, entry.second);
	const int counts[] = { N_robot_types, N_robot_joints, N_polygon_models, N_weapon_types, N_powerup_types,
		                   Num_vclips, Num_effects, NumTextures, N_ObjBitmaps, Num_sound_files, Num_bitmap_files,
		                   GameArg.SndDigiSampleRate, Piggy_hamfile_version, d1_in_d2_use_d1_gameplay() };
	capture(counts, sizeof(counts));
	return result;
}

static void test_guidebot_source()
{
	d1_sound_generation bank = {};
	bank.count = 2;
	bank.bytes = 8;
	bank.data = static_cast<ubyte *>(d_malloc(bank.bytes));
	const ubyte input[] = { 1, 2, 3, 4, 21, 22, 23, 24 };
	std::memcpy(bank.data, input, sizeof(input));
	for (int i = 0; i < 2; ++i) {
		bank.samples[i].data = bank.data + i * 4;
		bank.samples[i].length = 4;
		bank.samples[i].bits = 8;
		bank.samples[i].freq = i ? SAMPLE_RATE_22K : SAMPLE_RATE_11K;
	}
	ubyte *arena = bank.data;
	require(d1_in_d2_prepare_sound_output(&bank, 0) && bank.data == arena && bank.samples[0].freq == SAMPLE_RATE_11K,
	        "mixer preparation retains original per-sample rates and data");
	require(d1_in_d2_prepare_sound_output(&bank, SAMPLE_RATE_22K) && bank.bytes == 12 &&
	            bank.samples[0].length == 8 && bank.samples[0].data[1] == 1 && bank.samples[0].data[2] == 2 &&
	            bank.samples[1].length == 4 && std::memcmp(bank.samples[1].data, input + 4, 4) == 0,
	        "mixed-rate preparation resamples only according to each source rate");
	arena = bank.data;
	require(d1_in_d2_prepare_sound_output(&bank, SAMPLE_RATE_22K) && bank.data == arena, "output preparation is idempotent");
	require(d1_in_d2_prepare_sound_output(&bank, SAMPLE_RATE_11K) && bank.bytes == 6 &&
	            bank.samples[0].length == 4 && std::memcmp(bank.samples[0].data, input, 4) == 0 &&
	            bank.samples[1].length == 2 && bank.samples[1].data[0] == 21 && bank.samples[1].data[1] == 23,
	        "22 kHz sources also retain their duration at an 11 kHz output rate");
	arena = bank.data;
	bank.samples[1].freq = 0;
	require(!d1_in_d2_prepare_sound_output(&bank, SAMPLE_RATE_22K) && bank.data == arena && bank.samples[0].length == 4,
	        "invalid later source rate rejects the whole conversion before mutating earlier samples");
	bank.samples[1].freq = SAMPLE_RATE_11K;
	bank.samples[0].length = INT_MAX;
	require(!d1_in_d2_prepare_sound_output(&bank, SAMPLE_RATE_22K) && bank.data == arena,
	        "oversized output is rejected before sample reads or allocation");
	d_free(bank.data);
	bytes disk_robot(480);
	for (size_t i = 0; i < disk_robot.size(); ++i) disk_robot[i] = static_cast<unsigned char>(i * 37 + 19);
	// Empty nonnegative offsets are part of exact HAM patch preconditions
	set_short(disk_robot, 296, 0);
	set_short(disk_robot, 298, 685);
	write_fixture("robot-codec.bin", disk_robot);
	PHYSFS_file *robot_file = PHYSFS_openRead("robot-codec.bin");
	robot_info decoded = {};
	require(robot_file && robot_info_read_n(&decoded, 1, robot_file) == 1 && PHYSFS_tell(robot_file) == 480,
	        "runtime robot sound widths do not change disk decoding");
	PHYSFS_close(robot_file);
	require(decoded.anim_states[0][0].n_joints == 0 && decoded.anim_states[0][0].offset == 685,
	        "robot loader preserves empty nonnegative joint offsets for exact HAM patches");
	robot_file = PHYSFS_openWrite("robot-roundtrip.bin");
	require(robot_file && robot_info_write_n(&decoded, 1, robot_file) && PHYSFS_tell(robot_file) == 480,
	        "robot writer emits the original fixed disk record");
	PHYSFS_close(robot_file);
	robot_file = PHYSFS_openRead("robot-roundtrip.bin");
	bytes roundtrip(480);
	require(robot_file && PHYSFS_readBytes(robot_file, roundtrip.data(), roundtrip.size()) == 480 && roundtrip == disk_robot,
	        "every original robot field, signed byte, pad and joint round-trips byte for byte");
	PHYSFS_close(robot_file);
	robot_info records[2] = { decoded, decoded };
	records[1].see_sound = 256;
	robot_file = PHYSFS_openWrite("robot-extended.bin");
	require(robot_file && !robot_info_write_n(records, 2, robot_file) && PHYSFS_tell(robot_file) == 0,
	        "original robot export rejects extended references before writing any record");
	PHYSFS_close(robot_file);
	bytes ham = { 'H', 'A', 'M', '!', 3, 0, 0, 0 };
	std::vector<size_t> boundaries;
	auto count = [&](int value) {
		boundaries.push_back(ham.size());
		append_int(ham, value);
		return ham.size();
	};
	count(2);
	append(ham, { 1, 0, 2, 0 });
	bytes texture(20);
	set_short(texture, 12, -1);
	set_short(texture, 14, -1);
	append(ham, texture);
	set_short(texture, 14, 0);
	append(ham, texture);
	const size_t sound_map = count(52);
	ham.resize(ham.size() + 52, 0);
	ham[sound_map + 51] = 1;
	ham.resize(ham.size() + 52, 255);
	ham[sound_map + 52] = 0;
	ham[sound_map + 52 + 51] = 0;
	bytes clip(82);
	set_int(clip, 0, F1_0);
	set_int(clip, 4, 2);
	set_int(clip, 8, F1_0 / 2);
	set_short(clip, 18, 1);
	set_short(clip, 20, 2);
	const size_t clips = count(11);
	for (int i = 0; i < 11; ++i) append(ham, clip);
	const size_t effects = count(1);
	bytes effect = clip;
	effect.resize(130);
	set_short(effect, 18, 3);
	set_short(effect, 90, -1);
	set_short(effect, 92, 0);
	set_int(effect, 98, -1);
	set_int(effect, 102, 1);
	set_int(effect, 106, 0);
	set_int(effect, 110, -1);
	set_int(effect, 122, -1);
	append(ham, effect);
	count(0); // wall animations are not part of the feature
	const size_t robots = count(1);
	bytes robot(480);
	robot[117] = 255;
	robot[281] = 1;
	set_short(robot, 296, 1);
	append(ham, robot);
	const size_t joints = count(1);
	append(ham, { 1, 0, 0, 0, 0, 0, 0, 0 });
	const size_t weapons = count(FLARE_ID + 1);
	bytes weapon(125);
	weapon[0] = WEAPON_RENDER_BLOB;
	weapon[26] = 255;
	set_short(weapon, 39, 1);
	for (int i = 0; i <= FLARE_ID; ++i) {
		if (i == FLARE_ID) weapon[26] = 0; // a shared child dependency
		append(ham, weapon);
	}
	count(0); // powerups
	const size_t models = count(2);
	bytes model = model_record(F1_0);
	set_int(model, 0, 2);
	set_int(model, 4, 4);
	set_int(model, 8, 0x12345678); // serialized pointer is never freed
	set_int(model, 16, 2);
	model[730] = 1;
	model[733] = 2;
	append(ham, model);
	model = model_record(F1_0);
	model[730] = 1;
	append(ham, model);
	const size_t model_data = ham.size();
	ham.resize(ham.size() + 6);
	const size_t destroyed = ham.size();
	append_int(ham, 1);
	append_int(ham, -1);
	append_int(ham, 1);
	append_int(ham, -1);
	count(0); // gauges
	const size_t object_bitmaps = count(1);
	append(ham, { 1, 0, 0, 0 });

	bytes pig = { 'P', 'P', 'I', 'G', 2, 0, 0, 0, 3, 0, 0, 0 };
	for (int i = 0; i < 3; ++i) {
		bytes header(18);
		header[0] = 'a' + i;
		header[9] = header[10] = 2;
		header[12] = i == 2 ? BM_FLAG_RLE : 0;
		set_int(header, 14, i * 4);
		append(pig, header);
	}
	append(pig, { 5, 6, 254, 255, 7, 8, 9, 10 });
	append(pig, { 12, 0, 0, 0, 3, 3, 11, 12, 0xe0, 13, 14, 0xe0 });
	bytes palette(9472);
	for (int i = 0; i < 768; ++i) palette[i] = i % 64;
	bytes sounds = { 'D', 'S', 'N', 'D', 1, 0, 0, 0, 2, 0, 0, 0 };
	for (int i = 0; i < 2; ++i) {
		bytes header(20);
		header[0] = 's' + i;
		set_int(header, 8, 4);
		set_int(header, 12, 4);
		set_int(header, 16, i * 4);
		append(sounds, header);
	}
	append(sounds, { 21, 22, 23, 24, 31, 32, 33, 34 });
	const d1_guidebot_source source = { "feature.ham", "feature.pig", "feature.256", "feature.s22", SAMPLE_RATE_22K };
	write_fixture(source.ham_path, ham);
	write_fixture(source.pig_path, pig);
	write_fixture(source.palette_path, palette);
	write_fixture(source.sound_path, sounds);
	const bytes before = snapshot_feature_consumers();
	const char *error = nullptr;
	auto prepare = [&]() {
		d1_guidebot_assets *assets = d1_in_d2_read_guidebot_source(&source, &error);
		require(assets && !error, error ? error : "prepare explicit companion source");
		d1_guidebot_asset_stats stats = {};
		d1_in_d2_guidebot_source_stats(assets, &stats);
		require(stats.source_robot == 0 && stats.robots == 1 && stats.models == 2 && stats.joints == 1 && stats.weapons == 2 &&
		            stats.vclips == 2 && stats.effects == 1 && stats.textures == 2 && stats.bitmaps == 3 &&
		            stats.sounds == 2 && stats.logical_sounds == 2 && stats.model_bytes == 6 && stats.sound_bytes == 8,
		        "dependency closure includes model indirection, effects, destroyed models, child weapons and alternate sounds exactly once");
		d1_in_d2_free_guidebot_source(assets);
		require(snapshot_feature_consumers() == before, "optional preparation and retirement leave all live engine consumers untouched");
	};
	prepare();
	ubyte selected[MAX_BITMAP_FILES] = {};
	selected[1] = selected[3] = 1;
	d1_bitmap_generation *images = d1_in_d2_read_feature_bitmaps(source.pig_path, source.palette_path, selected, MAX_BITMAP_FILES);
	require(images && !images->bitmaps[2].bm_data && std::memcmp(images->palette, palette.data(), 768) == 0 &&
	            std::memcmp(images->bitmaps[1].bm_data, pig.data() + 66, 4) == 0 &&
	            std::memcmp(images->bitmaps[3].bm_data, pig.data() + 74, 12) == 0,
	        "selective bitmap preparation retains source pixels, transparency, RLE and palette without consulting the live palette");
	d1_in_d2_free_bitmaps(images);

	// Mac PIGs store black and transparent pixels at opposite indices
	bytes mac_pig = pig;
	mac_pig.resize(4929684); // Original Mac groupa.pig, also used by Mac shareware
	mac_pig[66] = 0;
	mac_pig[67] = 255;
	mac_pig[80] = 0; // First pixel in the RLE bitmap's first row
	write_fixture(source.pig_path, mac_pig);
	images = d1_in_d2_read_feature_bitmaps(source.pig_path, source.palette_path, selected, MAX_BITMAP_FILES);
	require(images && images->bitmaps[1].bm_data[0] == 255 && images->bitmaps[1].bm_data[1] == 0 &&
	            images->bitmaps[1].bm_data[2] == 254 && images->bitmaps[1].bm_data[3] == 0,
	        "Mac optional images normalize black and transparency before D1 palette conversion");
	ubyte mac_row[2] = {};
	gr_rle_decode(images->bitmaps[3].bm_data + 6, mac_row);
	require(mac_row[0] == 255 && mac_row[1] == 12,
	        "Mac optional RLE images normalize transparency while retaining row boundaries");
	d1_in_d2_free_bitmaps(images);
	write_fixture(source.pig_path, pig);

	int rejected = 0;
	auto reject = [&](const char *path, const bytes &bad) {
		write_fixture(path, bad);
		require(!d1_in_d2_read_guidebot_source(&source, &error) && error, "invalid optional source is rejected before publication");
		require(snapshot_feature_consumers() == before, "rejected optional source leaves the active game intact");
		++rejected;
	};
	for (size_t offset : boundaries) {
		reject(source.ham_path, bytes(ham.begin(), ham.begin() + offset + 3));
		bytes bad = ham;
		set_int(bad, offset, INT_MAX);
		reject(source.ham_path, bad);
	}
	for (const auto &mutation : std::vector<std::pair<size_t, int>>{
	         { 4, 2 }, { robots, MAX_POLYGON_MODELS }, { models + 4, INT_MAX }, { destroyed, MAX_POLYGON_MODELS }, { clips + 4, 31 }, { effects + 110, MAX_EFFECTS } }) {
		bytes bad = ham;
		set_int(bad, mutation.first, mutation.second);
		reject(source.ham_path, bad);
	}
	for (const auto &mutation : std::vector<std::pair<size_t, int>>{
	         { robots + 296, 2 }, { joints, 2 }, { object_bitmaps + 2, MAX_OBJ_BITMAPS }, { models + 731, MAX_OBJ_BITMAPS }, { clips + 18, MAX_BITMAP_FILES }, { model_data, 999 } }) {
		bytes bad = ham;
		set_short(bad, mutation.first, mutation.second);
		reject(source.ham_path, bad);
	}
	for (const auto &mutation : std::vector<std::pair<size_t, int>>{
	         { robots + 281, 0 }, { models + 733, 1 }, { models + 453, 1 }, { weapons + 26, 0 }, { sound_map + 51, 253 }, { sound_map + 52 + 51, 254 } }) {
		bytes bad = ham;
		bad[mutation.first] = static_cast<unsigned char>(mutation.second);
		reject(source.ham_path, bad);
	}
	write_fixture(source.ham_path, ham);
	for (size_t length : { size_t(7), size_t(12), pig.size() - 1 })
		reject(source.pig_path, bytes(pig.begin(), pig.begin() + length));
	bytes bad = pig;
	set_int(bad, 26, -1);
	reject(source.pig_path, bad);
	bad = pig;
	bad[78] = 255; // malformed RLE row length
	reject(source.pig_path, bad);
	write_fixture(source.pig_path, pig);
	for (size_t length : { size_t(7), size_t(12), sounds.size() - 1 })
		reject(source.sound_path, bytes(sounds.begin(), sounds.begin() + length));
	bad = sounds;
	set_int(bad, 28, -1);
	reject(source.sound_path, bad);
	write_fixture(source.sound_path, sounds);
	reject(source.palette_path, bytes(palette.begin(), palette.end() - 1));
	bad = palette;
	bad[0] = 64;
	reject(source.palette_path, bad);
	write_fixture(source.palette_path, palette);
	prepare();
	d1_guidebot_source missing = source;
	missing.ham_path = "unavailable-feature.ham";
	require(!d1_in_d2_read_guidebot_source(&missing, &error) && error && snapshot_feature_consumers() == before,
	        "missing optional content cannot fall back to the active D2 tables");
	std::fprintf(stderr, "Independent companion source: dependency closure and %d malformed inputs passed\n", rejected);
}

static void test_guidebot_publication(const char *pig_path, const char *palette_path, const d1_guidebot_source &source)
{
	const int saved_rate = GameArg.SndDigiSampleRate, saved_lowmem = GameArg.SysLowMem;
#ifdef USE_SDLMIXER
	const int saved_mixer = GameArg.SndDisableSdlMixer;
	GameArg.SndDisableSdlMixer = 1;
#endif
	GameArg.SndDigiSampleRate = SAMPLE_RATE_22K;
	const char *error = nullptr;
	int last_sound = -1;
	for (int pass = 0; pass < 3; ++pass) {
		d1_asset_generation *base = d1_in_d2_read_assets(pig_path, palette_path, &error);
		require(base != nullptr, error ? error : "prepare native baseline for optional publication");
		const int native_robots = base->num_robot_types, native_models = base->num_polygon_models;
		const int native_samples = base->sound_bank.count, native_bitmaps = base->bitmap_data->bitmap_count + 1;
		const int native_weapons = base->num_weapon_types, native_effects = base->num_effects;
		const bytes before = snapshot_feature_consumers();
		if (pass != 1) {
			const int previous_count = base->sound_bank.count;
			base->sound_bank.count = MAX_SOUND_FILES;
			require(!d1_in_d2_prepare_guidebot_extension(base, &source, &error) && !base->guidebot && error,
			        "extension capacity failure discards optional storage without attaching partial data");
			base->sound_bank.count = previous_count;
			require(snapshot_feature_consumers() == before, "capacity rejection cannot alter the current game");
			require(d1_in_d2_prepare_guidebot_extension(base, &source, &error) && base->guidebot &&
			            d1_in_d2_validate_guidebot_extension(base) && snapshot_feature_consumers() == before,
			        error ? error : "prepare all extension slots and palette conversions before live publication");
			++base->sound_bank.count;
			require(!d1_in_d2_validate_guidebot_extension(base) && !d1_in_d2_publish_assets(base, &error) &&
			            snapshot_feature_consumers() == before,
			        "changed base namespace rejects publication before replacing the active generation");
			--base->sound_bank.count;
		}
		d1_guidebot_asset_stats stats = {};
		d1_in_d2_guidebot_source_stats(base->guidebot, &stats);
		require(d1_in_d2_publish_assets(base, &error), error ? error : "publish native definitions and optional extension together");
		require(std::memcmp(Textures, base->textures, base->num_textures * sizeof(*Textures)) == 0 &&
		            std::memcmp(TmapInfo, base->texture_info, base->num_textures * sizeof(*TmapInfo)) == 0 &&
		            std::memcmp(Robot_info, base->robots, native_robots * sizeof(*Robot_info)) == 0 &&
		            std::memcmp(Weapon_info, base->weapons, native_weapons * sizeof(*Weapon_info)) == 0 &&
		            std::memcmp(Effects, base->effects, native_effects * sizeof(*Effects)) == 0 &&
		            std::memcmp(Sounds, base->sound_maps[0], D1_MAX_PIG_SOUNDS) == 0 &&
		            std::memcmp(AltSounds, base->sound_maps[1], D1_MAX_PIG_SOUNDS) == 0,
		        "extension publication preserves every native definition and even undefined logical sound slots");
		require(N_robot_types == native_robots + stats.robots && N_polygon_models == native_models + stats.models &&
		            N_weapon_types == native_weapons + stats.weapons && Num_effects == native_effects + stats.effects &&
		            Num_bitmap_files == native_bitmaps + stats.bitmaps && Num_sound_files == native_samples + stats.sounds,
		        "extension resources append deterministic distinct slots without accumulating on reload");
		for (int i = 1; i < native_bitmaps; ++i)
			require(GameBitmaps[i].bm_data == base->bitmap_data->bitmaps[i].bm_data, "native source pixels remain the published images");
		if (pass == 1) {
			require(digi_xlat_sound(last_sound) == -1 && !d1_in_d2_ensure_spawnable_guidebot(), "removing an extension retires its logical references and availability");
			continue;
		}
		const robot_info &companion = Robot_info[native_robots];
		require(d1_in_d2_ensure_spawnable_guidebot(), "native generation publication makes the prepared companion available without legacy flags");
		require(companion.companion && companion.model_num >= native_models && companion.weapon_type >= native_weapons &&
		            companion.exp1_vclip_num >= base->num_vclips && companion.see_sound >= 256,
		        "published companion references stay in their mapped namespaces");
		for (int lowmem : { 0, 1 }) {
			GameArg.SysLowMem = lowmem;
			const int sound = digi_xlat_sound(companion.see_sound);
			require(sound >= native_samples && sound < Num_sound_files && GameSounds[sound].bits == 8 &&
			            GameSounds[sound].freq == SAMPLE_RATE_22K && GameSounds[sound].data,
			        "ordinary audio translation resolves extended references at the correct sample rate");
			require(digi_xlat_sound(digi_unxlat_sound(sound)) == sound, "linked-sound recording reverses extended references without entering the native map");
		}
		last_sound = companion.see_sound;
		for (int i = native_models; i < N_polygon_models; ++i) {
			const polymodel &model = Polygon_models[i];
			require(d1_in_d2_is_spawnable_guidebot_model(i), "all imported model slots retain their own artwork instead of unrelated D2 model replacements");
			require(model.model_data && (!model.n_textures || model.first_texture >= D1_MAX_OBJ_BITMAPS), "optional model stream and indirection are published");
			for (int j = 0; j < model.n_textures; ++j) {
				const int bitmap = ObjBitmaps[ObjBitmapPtrs[model.first_texture + j]].index;
				require(bitmap >= native_bitmaps && bitmap < Num_bitmap_files && GameBitmaps[bitmap].bm_data,
				        "every mapped model texture reaches its own resident image");
			}
		}
		for (int i = native_effects; i < Num_effects; ++i) {
			const eclip &effect = Effects[i];
			require(effect.changing_object_texture == -1 || effect.changing_object_texture >= D1_MAX_OBJ_BITMAPS,
			        "optional animations cannot replace native object textures");
			for (int frame = 0; frame < effect.vc.num_frames; ++frame)
				require(effect.vc.frames[frame].index >= native_bitmaps && effect.vc.frames[frame].index < Num_bitmap_files,
				        "every effect frame maps into its own bitmap namespace");
		}
		if (source.ham_path == std::string("feature.ham")) {
			require(GameBitmaps[native_bitmaps].bm_data[0] == 0 && GameBitmaps[native_bitmaps].bm_data[2] == 254 &&
			            GameBitmaps[native_bitmaps].bm_data[3] == 255,
			        "optional palette conversion uses the prepared D1 palette and retains both transparency markers");
			const int goal = companion.see_sound + 1;
			GameArg.SysLowMem = 1;
			require(digi_xlat_sound(goal) == native_samples, "extended low-memory sound mapping follows the source alternate logical ID");
			GameArg.SysLowMem = 0;
			require(digi_xlat_sound(goal) == native_samples + 1, "extended normal sound mapping selects the source sample");
			const int sample = digi_xlat_sound(companion.see_sound);
			require(GameSounds[sample].length == 4 && GameSounds[sample].data[0] == 21 && GameSounds[sample].data[3] == 24,
			        "22 kHz optional samples are not erroneously doubled by native 11 kHz conversion");
		}
	}
	free_polygon_models();
	piggy_reset_asset_registry();
	const int object_bitmaps = N_ObjBitmaps;
	bm_free_extra_objbitmaps();
	require(N_ObjBitmaps == object_bitmaps, "retiring a larger registry leaves no extra exit bitmaps in the new registry");
	require(digi_xlat_sound(last_sound) == -1, "generation retirement clears extended sound translation");
	d1_asset_generation *stock = d1_in_d2_read_assets(pig_path, palette_path, &error);
	require(stock && d1_in_d2_publish_assets(stock, &error) && digi_xlat_sound(last_sound) == -1,
	        "stock restoration cannot retain retired feature sound references");
	GameArg.SndDigiSampleRate = saved_rate;
	GameArg.SysLowMem = saved_lowmem;
#ifdef USE_SDLMIXER
	GameArg.SndDisableSdlMixer = saved_mixer;
#endif
	std::fprintf(stderr, "Companion extension publication, native invariance, sound translation and retirement passed\n");
}

static void test_mac_d1_resources()
{
	const char *pig = "native-d1/descent.pig", *palette = "native-d1/palette.256";
	if (PHYSFSX_fsize(pig) != D1_MAC_PIGSIZE)
		return;
	const bytes original = read_fixture("native-d1/descent.rsrc");
	mac_d1_sample samples[MAC_D1_SOUND_COUNT];
	require(mac_d1_parse_sound_resource(original.data(), original.size(), samples), "parse the authentic MacPlay sound bank");
	const char *error = nullptr;
	d1_asset_generation *base = d1_in_d2_read_assets(pig, palette, &error);
	require(base && base->sound_bank.count == MAC_D1_SOUND_COUNT, error ? error : "prepare Mac D1 sounds");
	for (int i = 0; i < MAC_D1_SOUND_COUNT; ++i) {
		const digi_sound &sound = base->sound_bank.samples[i];
		require(sound.freq == SAMPLE_RATE_11K && sound.bits == 8 &&
		            sound.length == samples[i].length && !std::memcmp(sound.data, samples[i].data, sound.length),
		        "every imported Mac sample matches its original PCM bytes and playback rate");
	}
	int cockpits = 0;
	for (int i = 1; i <= base->bitmap_data->bitmap_count; ++i) {
		const char *name = base->bitmap_data->names[i];
		if (!std::strncmp(name, "cockpit", 7) || !std::strncmp(name, "rearview", 8)) {
			const grs_bitmap &bitmap = base->bitmap_data->bitmaps[i];
			require(bitmap.bm_w == 640 && bitmap.bm_h == 480 &&
			            (!(bitmap.bm_flags & BM_FLAG_RLE) || (bitmap.bm_flags & BM_FLAG_RLE_BIG)),
			        "Mac cockpit images retain native high-resolution dimensions and row encoding");
			++cockpits;
		}
	}
	require(cockpits >= 2, "authentic Mac cockpit and rear-view artwork are present");
	const std::string override_dir = std::string(PHYSFS_getWriteDir()) + "/mac-sound-override";
	require(PHYSFS_mkdir("mac-sound-override") && PHYSFS_mount(override_dir.c_str(), "native-d1", 0),
	        "isolate Mac resource overrides without modifying original media");
	bytes changed = original;
	changed[static_cast<size_t>(samples[0].data - original.data())] ^= 1;
	write_fixture("mac-sound-override/descent.rsrc", changed);
	d1_asset_generation *modified = d1_in_d2_read_assets(pig, palette, &error);
	require(modified && std::memcmp(base->base_identity, modified->base_identity, 32) != 0 &&
	            modified->sound_bank.samples[0].data[0] != base->sound_bank.samples[0].data[0],
	        "changing Mac PCM changes the save identity as well as the owned sound data");
	d1_in_d2_free_assets(modified);
	write_fixture("mac-sound-override/descent.rsrc", bytes(16));
	require(!d1_in_d2_read_assets(pig, palette, &error) && error, "malformed Mac resources cannot publish a partial generation");
	require(PHYSFS_unmount(override_dir.c_str()), "retire the isolated Mac resource override");
	d1_in_d2_free_assets(base);
	std::puts("Authentic Mac D1 PCM, cockpit layout, source identity and malformed-bank checks passed");
}

static d1_guidebot_asset_stats test_registered_guidebot_source(const char *directory)
{
	const std::string hog = std::string(directory) + "/DESCENT2.HOG";
	require(PHYSFS_mount(directory, "optional-d2", 0) && PHYSFS_mount(hog.c_str(), "optional-d2", 0), "mount explicit optional package independently of base content");
	d1_guidebot_source source = { "optional-d2/descent2.ham", "optional-d2/groupa.pig", "optional-d2/groupa.256", "optional-d2/descent2.s22", SAMPLE_RATE_22K };
	const bytes before = snapshot_feature_consumers();
	d1_guidebot_asset_stats previous = {};
	for (int rate : { SAMPLE_RATE_22K, SAMPLE_RATE_11K, SAMPLE_RATE_22K }) {
		source.sound_path = rate == SAMPLE_RATE_22K ? "optional-d2/descent2.s22" : "optional-d2/descent2.s11";
		source.sample_rate = rate;
		const char *error = nullptr;
		d1_guidebot_assets *assets = d1_in_d2_read_guidebot_source(&source, &error);
		require(assets && !error, error ? error : "prepare registered Guide-Bot directly from its source package");
		d1_guidebot_asset_stats stats = {};
		d1_in_d2_guidebot_source_stats(assets, &stats);
		require(stats.source_robot == 33 && stats.robots == 1 && stats.models >= 1 && stats.weapons >= 2 &&
		            stats.vclips >= 3 && stats.bitmaps > 2 && stats.sounds > 1 && stats.model_bytes >= 6392 && stats.sound_bytes > 0,
		        "registered dependency set includes companion art and its sound/weapon/clip dependencies");
		if (rate == SAMPLE_RATE_22K) {
			if (previous.model_bytes) require(std::memcmp(&previous, &stats, sizeof(stats)) == 0, "repeated preparation is independent of intermediate sound sources");
			previous = stats;
		}
		std::fprintf(stderr, "Registered companion source at %d Hz: %d models, %d weapons, %d clips, %d effects, %d bitmaps, %d samples (%zu bytes)\n",
		             rate, stats.models, stats.weapons, stats.vclips, stats.effects, stats.bitmaps, stats.sounds, stats.sound_bytes);
		d1_in_d2_free_guidebot_source(assets);
		require(snapshot_feature_consumers() == before, "registered optional source neither installs D2 tables nor modifies the active D1 generation");
	}
	test_guidebot_publication("native-d1/DESCENT.PIG", "native-d1/palette.256", source);
	source.sound_path = "optional-d2/descent2.s11";
	source.sample_rate = SAMPLE_RATE_11K;
	test_guidebot_publication("native-d1/DESCENT.PIG", "native-d1/palette.256", source);
	require(PHYSFS_unmount(hog.c_str()) && PHYSFS_unmount(directory), "release isolated optional package mounts");
	return previous;
}

static void check_shareware_sound_mappings()
{
	PHYSFS_file *file = PHYSFSX_openReadBuffered("bitmaps.tbl");
	const bool encoded = !file;
	if (!file) file = PHYSFSX_openReadBuffered("bitmaps.bin");
	require(file != nullptr, "open the authentic shareware sound declarations");
	d1_shareware_table_reader reader;
	d1_shareware_table_init(&reader, [](void *source) {
		ubyte value;
		const auto count = PHYSFS_readBytes(static_cast<PHYSFS_file *>(source), &value, 1);
		return count == 1 ? int(value) : (count == 0 ? -1 : -2); }, file, encoded);
	std::vector<int> referenced(Num_sound_files, 0);
	int active = 0, excluded = 0, result;
	const int saved_lowmem = GameArg.SysLowMem;
	char line[4096];
	while ((result = d1_shareware_table_next(&reader, line, sizeof(line))) > 0) {
		char directive[32], sample[32];
		int logical;
		if (std::sscanf(line, "%31s %d %31s", directive, &logical, sample) != 3) continue;
		const bool skipped = !std::strcmp(directive, "@$SOUND");
		if (!skipped && std::strcmp(directive, "$SOUND")) continue;
		require(logical >= 0 && logical < 250, "source sound ID fits the D1 logical table");
		if (skipped) {
			++excluded;
			continue;
		}
		++active;
		if (char *extension = std::strchr(sample, '.')) *extension = 0;
		const int expected = piggy_find_sound(sample);
		require(expected >= 0 && expected < Num_sound_files, "every active shareware sound declaration names a packaged sample");
		referenced[expected] = 1;
		for (int lowmem : { 0, 1 }) {
			GameArg.SysLowMem = lowmem;
			if (digi_xlat_sound(logical) != expected)
				std::fprintf(stderr, "Shareware sound %d (%s), lowmem=%d: expected %d, got %d\n", logical, sample, lowmem, expected, digi_xlat_sound(logical));
			require(digi_xlat_sound(logical) == expected, "every active shareware sound resolves to its authored sample in both memory modes");
			require(GameSounds[expected].data && GameSounds[expected].length > 0, "mapped shareware samples contain audio");
		}
	}
	require(result == 0 && PHYSFS_close(file), "read the complete shareware sound list");
	require(active == 82 && excluded == 7, "audit all active declarations and explicitly excluded registered-only sounds");
	require(std::find(referenced.begin(), referenced.end(), 0) == referenced.end(), "all 70 packaged shareware samples are reachable through the source sound list");
	for (int lowmem : { 0, 1 }) {
		GameArg.SysLowMem = lowmem;
		require(digi_xlat_sound(SOUND_GOOD_SELECTION_PRIMARY) == digi_xlat_sound(155) &&
		            digi_xlat_sound(SOUND_GOOD_SELECTION_SECONDARY) == digi_xlat_sound(155) &&
		            digi_xlat_sound(SOUND_CHEATER) == digi_xlat_sound(156),
		        "D2 selection and cheat IDs alias the exact shareware sounds in both memory modes");
	}
	GameArg.SysLowMem = saved_lowmem;
	std::puts("PASS: all 82 active shareware sound declarations, 70 samples and three engine aliases resolve in both memory modes");
}

static void test_d1_shareware_sources(const char *directory, const char *registered_directory)
{
	const std::string hog_path = std::string(directory) + "/DESCENT.HOG";
	const std::string registered_hog = std::string(registered_directory) + "/DESCENT.HOG";
	const std::string scratch = std::string(PHYSFS_getWriteDir()) + "/shareware-source-fixtures";
	require(PHYSFS_mount(directory, nullptr, 0) && PHYSFS_mount(hog_path.c_str(), nullptr, 0), "mount authentic PC shareware source");
	GameArg.SndNoSound = GameArg.SndNoMusic = GameArg.SysInputDemoNoRender = 1;
	GameArg.SndDigiSampleRate = SAMPLE_RATE_22K;
#ifdef USE_SDLMIXER
	GameArg.SndDisableSdlMixer = 1;
#endif
	digi_select_system(SDLAUDIO_SYSTEM);
	Current_mission = nullptr;
	require(d1_in_d2_init_base_resources(1), "select the real shareware baseline");
	load_text();
	gamedata_init();
	d1_in_d2_init_startup_bitmaps();
	const char *error = nullptr;
	auto prepare = [&]() { return d1_in_d2_read_assets("descent.pig", "palette.256", &error); };
	auto publish = [&](d1_asset_generation *assets) {
		require(assets != nullptr, error ? error : "prepare source generation");
		require(d1_in_d2_publish_assets(assets, &error), error ? error : "publish source generation");
	};
	publish(prepare());
	require(N_polygon_models == 56 && Num_sound_files == 70, "authentic shareware owns its model and sound banks");
	check_shareware_sound_mappings();
	for (int weapon = 0; weapon < N_weapon_types; ++weapon) {
		require(Weapon_info[weapon].speedvar == 128 && Weapon_info[weapon].multi_damage_scale == F1_0,
		        "shareware projectiles retain native speed and damage without D2-only variance");
		require(Weapon_info[weapon].children == (weapon == SMART_ID ? PLAYER_SMART_HOMING_ID : -1),
		        "only the native smart missile emits child projectiles");
	}
	init_objects();
	require(load_level("level01.sdl") == 0, "load the authentic shareware level with its own definitions");
	test_loaded_d1_weapon_firing(true);
	ubyte identity[64];
	const int identity_size = d1_in_d2_capture_asset_identity(identity);
	require(identity_size == 32, "shareware identity needs no registered D2 assets");
	PHYSFS_file *saved = PHYSFS_openWrite("shareware-identity.bin");
	require(saved && d1_in_d2_write_saved_asset_identity(saved) && PHYSFS_close(saved), "write the shareware save identity through the production writer");
	auto restore_identity = [&]() {
		PHYSFS_file *file = PHYSFS_openRead("shareware-identity.bin");
		require(file != nullptr, "open saved shareware identity");
		const bool result = d1_in_d2_read_saved_asset_identity(file, 0) != 0;
		require(PHYSFS_close(file), "close saved shareware identity");
		return result;
	};
	require(restore_identity(), "original source accepts its saved identity");
	PHYSFS_file *source = PHYSFSX_openReadBuffered("descent.hog");
	require(source != nullptr, "read the authentic source archive");
	bytes hog(static_cast<size_t>(PHYSFS_fileLength(source)));
	require(PHYSFS_readBytes(source, hog.data(), hog.size()) == static_cast<PHYSFS_sint64>(hog.size()) && PHYSFS_close(source), "copy source bytes without changing the original package");
	auto member = [&](const char *name) {
		for (size_t offset = 3; offset + 17 <= hog.size();) {
			if (!d_stricmp(reinterpret_cast<const char *>(hog.data() + offset), name)) return offset;
			const size_t size = hog[offset + 13] | (hog[offset + 14] << 8) | (hog[offset + 15] << 16) | (hog[offset + 16] << 24);
			offset += 17 + size;
		}
		require(false, "required member exists in the authentic shareware archive");
		return size_t(0);
	};
	require(PHYSFS_mkdir("shareware-source-fixtures") && PHYSFS_mount(scratch.c_str(), nullptr, 0), "mount isolated malformed-source overrides");
	const auto live_model = Polygon_models[0].model_data;
	const auto live_bitmap = GameBitmaps[1].bm_data;
	const auto live_sound = GameSounds[0].data;
	for (const char *name : { "bitmaps.bin", "robot01.pof", "reactor.pof", "pship1.pof" }) {
		bytes missing = hog;
		missing[member(name)] = '!';
		write_fixture("shareware-source-fixtures/descent.hog", missing);
		for (int repeat = 0; repeat < 2; ++repeat) {
			require(prepare() == nullptr && error && std::strstr(error, "Missing D1 HOG member"), "missing shareware dependency rejects even when the mounted original HOG still contains that member");
			require(Polygon_models[0].model_data == live_model && GameBitmaps[1].bm_data == live_bitmap && GameSounds[0].data == live_sound &&
			            N_polygon_models == 56 && Num_sound_files == 70 && !d1_in_d2_check_asset_identity(identity, identity_size) && restore_identity(),
			        "repeated failed preparation preserves published models, bitmaps, sounds and save identity");
		}
	}
	write_fixture("shareware-source-fixtures/descent.hog", { 'D', 'H', 'F', 0 });
	require(!prepare() && Polygon_models[0].model_data == live_model && restore_identity(), "truncated HOG rejection preserves the active generation");
	bytes changed = hog;
	changed.back() ^= 1;
	write_fixture("shareware-source-fixtures/descent.hog", changed);
	publish(prepare());
	require(!restore_identity(), "changed source archive rejects a save from the previous shareware generation");
	require(PHYSFS_unmount(scratch.c_str()), "remove the changed source override");
	publish(prepare());
	require(restore_identity(), "restoring authentic source bytes recovers the saved identity");
	for (int repeat = 0; repeat < 2; ++repeat) {
		require(PHYSFS_mount(registered_directory, nullptr, 0) && PHYSFS_mount(registered_hog.c_str(), nullptr, 0), "select registered D1 over the shareware source");
		publish(prepare());
		require(N_polygon_models == 78 && Num_sound_files == 98 && !restore_identity(), "registered D1 replaces the shareware bank and rejects its saved identity");
		require(load_level("level01.rdl") == 0, "load registered D1 after shareware retirement");
		test_loaded_d1_weapon_firing(true);
		require(PHYSFS_unmount(registered_hog.c_str()) && PHYSFS_unmount(registered_directory), "return to the selected shareware source");
		publish(prepare());
		require(N_polygon_models == 56 && Num_sound_files == 70 && restore_identity(), "shareware replaces registered D1 without stale models, sounds or source identity");
		check_shareware_sound_mappings();
		require(load_level("level01.sdl") == 0, "load shareware again after registered D1 retirement");
		test_loaded_d1_weapon_firing(true);
	}
	free_polygon_models();
	piggy_reset_asset_registry();
	free_text();
	require(PHYSFS_unmount(hog_path.c_str()) && PHYSFS_unmount(directory), "release authentic source mounts");
	std::puts("PASS: authentic shareware failed preparation, save identity and registered-source switching");
}

static void test_d1_registered_bitmaps(const char *directory, const char *d2_directory, bool graphics)
{
	const std::string hog = std::string(directory) + "/DESCENT.HOG";
	const std::string d2_hog = d2_directory ? std::string(d2_directory) + "/DESCENT2.HOG" : "";
	require(PHYSFS_mount(directory, "native-d1", 0) && PHYSFS_mount(hog.c_str(), "native-d1", 0), "mount original D1 sources for the independent bitmap reader");
	d1_bitmap_generation *generation = d1_in_d2_read_bitmaps("native-d1/DESCENT.PIG", "native-d1/palette.256");
	require(generation && generation->bitmap_count > 1000, "prepare a complete registered D1 bitmap collection");
	std::vector<int> original_bitmap_flags(MAX_BITMAP_FILES, -1);
	int large_images = 0;
	for (int i = 1; i <= generation->bitmap_count; ++i) {
		require(generation->bitmaps[i].bm_data && generation->names[i][0], "every registered D1 image has source pixels and a name");
		original_bitmap_flags[i] = generation->bitmaps[i].bm_flags;
		if (generation->bitmaps[i].bm_w > 255) ++large_images;
	}
	require(large_images > 0, "registered D1 includes original wide cockpit images");
	std::fprintf(stderr, "Prepared %d original D1 bitmaps, including %d wide images\n", generation->bitmap_count, large_images);
	d1_in_d2_free_bitmaps(generation);
	auto check_bitmap_flags = [&]() {
		std::vector<int> flags(MAX_BITMAP_FILES, 99);
		require(piggy_read_level_bitmap_flags("level01.rdl", flags.data(), MAX_BITMAP_FILES) && flags == original_bitmap_flags,
		        "registered D1 metadata retains every source bitmap flag across publication and profile changes");
	};
	const char *error = nullptr;
	d1_asset_generation *assets = d1_in_d2_read_assets("native-d1/DESCENT.PIG", "native-d1/palette.256", &error);
	require(assets != nullptr, error ? error : "prepare registered D1 definitions independently");
	require(assets->num_textures == 584 && assets->num_effects == 55 && assets->num_polygon_models == 78, "registered D1 retains original table counts");
	require(assets->effects[10].changing_wall_texture == 333 && assets->effects[10].vc.num_frames == 4, "original D1 lava uses its source texture and all frames");
	require(assets->effects[24].vc.num_frames == 9 && assets->effects[27].vc.num_frames == 10 && assets->effects[29].vc.num_frames == 8, "D1 animations are not clamped to D2 target clips");
	require(assets->control_center.model_num == 39 && assets->dead_models[39] == 40, "original D1 live reactor and wreck references remain intact");
	require(assets->num_cockpits == 3 && assets->num_gauges == 80 && assets->exit_model == 41 && assets->destroyed_exit_model == 42, "original cockpit, gauge and exit definitions are prepared");
	require(assets->sound_bank.count > 0 && assets->sound_bank.bytes > 0, "registered D1 sound samples are owned by the generation");
	std::fprintf(stderr, "Prepared original D1 definitions: %d textures, %d models, %d sounds\n", assets->num_textures, assets->num_polygon_models, assets->sound_bank.count);
	d1_guidebot_asset_stats optional = {};
	if (d2_directory) optional = test_registered_guidebot_source(d2_directory);
	Mission mission = {};
	mission.descent_version = 1;
	Current_mission = &mission;
	Game_mode = 0;
	GameArg.SndNoSound = 1;
	GameArg.SysInputDemoNoRender = 1;
	require(d1_in_d2_publish_assets(assets, &error), error ? error : "publish registered D1 generation");
	if (d2_directory) test_registered_guidebot_source(d2_directory);
	for (int texture = 0; texture < NumTextures; ++texture)
		for (int orientation = 0; orientation < 4; ++orientation) {
			short primary = static_cast<short>(texture);
			short overlay = static_cast<short>(texture | (orientation << 14));
			const short saved_overlay = overlay;
			require(d1_in_d2_decode_level_textures(&primary, &overlay, 1) && primary == texture && overlay == saved_overlay,
			        "every original D1 texture and packed overlay orientation survives the level adapter");
		}
	for (int invalid : { -1 }) {
		short primary = static_cast<short>(invalid), overlay = 0x4001;
		require(!d1_in_d2_decode_level_textures(&primary, &overlay, 1) && primary == invalid && overlay == 0x4001,
		        "invalid source primary leaves both references unchanged");
	}
	for (int orientation = 0; orientation < 4; ++orientation) {
		short primary = 333, overlay = static_cast<short>(NumTextures | (orientation << 14));
		require(d1_in_d2_decode_level_textures(&primary, &overlay, 1) && primary == 333 &&
		            overlay == static_cast<short>(orientation << 14),
		        "native D1 wraps excess overlay indices while preserving orientation");
	}
	for (int excess : { NumTextures, 1056, MAX_TEXTURES }) {
		short primary = static_cast<short>(excess), overlay = 0;
		require(d1_in_d2_decode_level_textures(&primary, &overlay, 1) && primary == excess % NumTextures,
		        "native D1 convert_tmap wraps authored excess primary indices");
	}
	// The retained legacy adapter always returns D2 slots, even while D1 is
	// published. Its source layout and PIG availability are explicit inputs
	for (int orientation = 0; orientation < 4; ++orientation)
		for (int have_pig = 0; have_pig < 2; ++have_pig)
			for (int registered = 0; registered < 2; ++registered) {
				const int bits = orientation << 14;
				require(static_cast<ushort>(d1_in_d2_legacy_texture(static_cast<short>(bits | 333), have_pig, registered)) == (bits | 409),
				        "legacy lava conversion is explicit and retains overlay rotation");
				require(static_cast<ushort>(d1_in_d2_legacy_texture(static_cast<short>(bits | 583), have_pig, registered)) == (bits | (registered ? 647 : 730)),
				        "legacy door conversion uses the supplied registered/shareware layout");
				require(static_cast<ushort>(d1_in_d2_legacy_texture(static_cast<short>(bits | 2), have_pig, registered)) == (bits | (have_pig ? 137 : 43)),
				        "legacy duplicate rock slots use the supplied PIG availability");
			}
	init_objects();
	require(load_level("native-d1/level01.rdl") == 0, "load First Strike against original D1 definitions");
	int reactors = 0, robots = 0;
	for (int i = 0; i <= Highest_object_index; ++i) {
		const object &obj = Objects[i];
		if (obj.type == OBJ_CNTRLCEN) {
			++reactors;
			require(obj.rtype.pobj_info.model_num == 39, "First Strike reactor is verified against its original model");
		}
		if (obj.type == OBJ_ROBOT) {
			++robots;
			require(obj.id < N_robot_types && obj.rtype.pobj_info.model_num == Robot_info[obj.id].model_num, "First Strike robots reference published D1 models");
		}
	}
	require(reactors == 1 && robots > 0, "First Strike loads real reactor and robot objects");
	std::fprintf(stderr, "Loaded First Strike with %d segments, %d robots and its original reactor\n", Num_segments, robots);
	require(PHYSFS_unmount(hog.c_str()) && PHYSFS_unmount(directory) && PHYSFS_unmount("."), "remove fixture and prefixed search paths for the D1-only level-load test");
	require(PHYSFS_mount(directory, nullptr, 0) && PHYSFS_mount(hog.c_str(), nullptr, 0), "mount only original D1 resources at the normal engine search path");
	require(!PHYSFS_exists("descent2.ham") && !PHYSFS_exists("groupa.pig") && !PHYSFS_exists("descent2.hog"), "normal level-load test cannot borrow D2 base assets");
	Current_mission = nullptr;
	require(d1_in_d2_init_base_resources(0) && d1_in_d2_use_d1_gameplay(), "startup automatically selects D1 when only D1 resources are available");
	load_text();
	require(std::strcmp(TXT_NEW_GAME, "New game") == 0 && std::strstr(TXT_SECRET_EXIT, "Alternate exit"), "startup decodes the original encrypted D1 text with correct symbolic mapping");
	char *d1_secret_text = TXT_SECRET_EXIT;
	if (graphics) {
		require(SDL_Init(SDL_INIT_VIDEO) == 0, "initialize SDL for original profile fonts");
		GameArg.SysWindow = GameCfg.WindowMode = 1;
		GameCfg.AspectX = 4;
		GameCfg.AspectY = 3;
		GameArg.GfxHiresFNTAvailable = 1;
		require(gr_init(SM(640, 480)) == 0, "initialize profile presentation renderer");
		gamefont_init();
		check_profile_fonts(true);
	}
	gamedata_init();
	d1_in_d2_init_startup_bitmaps();
	require(d1_in_d2_has_native_assets() && NumTextures == 584, "normal game-data initialization publishes D1 without a HAM or D2 PIG");
	check_profile_resources(true);
	require(!d1_in_d2_init_base_resources(2) && d1_in_d2_use_d1_gameplay(), "unavailable D2 startup request leaves committed D1 content and its startup preference intact");
	for (int reset = 0; reset < 2; ++reset) {
		free_polygon_models();
		piggy_reset_asset_registry();
		d1_in_d2_restore_base_resources();
		require(Current_mission == nullptr && d1_in_d2_use_d1_gameplay(), "base reset retains startup content without a mission descriptor");
		require(d1_in_d2_has_native_assets() && NumTextures == 584 && N_polygon_models == 78 && Num_sound_files == 98,
		        "repeated baseline restoration rebuilds original D1 definitions and samples with D2 absent");
		require(!std::strcmp(last_palette_loaded, D1_DEFAULT_PALETTE) && !std::strcmp(last_palette_loaded_pig, D1_DEFAULT_PALETTE),
		        "baseline palette restoration selects D1 content rather than the D2 executable's PIG");
		check_profile_resources(true);
		if (graphics) check_profile_fonts(true);
	}
	char base_mission[] = "descent";
	require(load_mission_by_name(base_mission) && Current_mission->descent_version == 1, "D1-only mission enumeration does not require the Counterstrike mission");
	free_mission();
	Current_mission = &mission;
	d_fname levels[2] = { "level01.rdl", "level02.rdl" };
	mission.path = mission.filename = const_cast<char *>("descent");
	mission.level_names = levels;
	mission.last_level = 2;
	GameArg.SndNoMusic = 1;
	for (int level : { 1, 2, 1 }) {
		LoadLevel(level, 0);
		require(d1_in_d2_has_native_assets() && NumTextures == 584 && N_polygon_models == 78 && Reactors[0].model_num == 39, "normal level lifecycle retains the complete original D1 tables");
		check_bitmap_flags();
		require(load_exit_models() && N_polygon_models == 78, "D1 exit models remain part of the base generation");
		require(GameSounds[0].data != nullptr && GameSounds[0].freq == 11025 && Effects[27].vc.num_frames == 10, "normal level finalization does not overwrite D1 sounds or animations");
	}
	std::fprintf(stderr, "Normal D1 level loading passed 1 -> 2 -> 1 with D2 archives absent\n");
	if (graphics) check_profile_cockpit(true);
	test_loaded_d1_weapon_firing(true);
	if (d2_directory) {
		require(PHYSFS_mount(d2_directory, nullptr, 0) && PHYSFS_mount(d2_hog.c_str(), nullptr, 0), "mount D2 sources for profile switching");
		for (int entry = 0; entry < 2; ++entry) {
			mission.descent_version = 2;
			require(d1_in_d2_use_d1_gameplay(), "requesting D2 does not change policy while D1 definitions remain active");
			check_bitmap_flags();
			check_profile_resources(true);
			mission.path = mission.filename = const_cast<char *>("d2");
			std::strcpy(levels[0], "d2leva-1.rl2");
			if (!entry) {
				Current_mission = nullptr; // the synthetic mission is stack-owned
				char d2_mission[] = "d2";
				require(load_mission_by_name(d2_mission) != 0, "normal mission selection transitions from D1 to D2 definitions");
				require(!d1_in_d2_has_native_assets() && N_robot_types == 66, "mission selection publishes D2 definitions before level loading");
			}
			LoadLevel(1, 0);
			require(!d1_in_d2_has_native_assets() && NumTextures > 584 && N_robot_types == 66 && N_polygon_models >= 166, "D2 level loading restores D2 tables and retires D1 ownership");
			require(std::strstr(TXT_SECRET_EXIT, "Secret Teleporter") && std::strstr(d1_secret_text, "Alternate exit"), "D2 restores its text while existing D1 menu text references remain valid");
			char *d2_secret_text = TXT_SECRET_EXIT;
			check_profile_resources(false);
			if (graphics) check_profile_fonts(false);
			if (graphics) check_profile_cockpit(false);
			test_loaded_d1_weapon_firing(false);
			if (!entry) {
				free_mission();
				require(!d1_in_d2_use_d1_gameplay(), "freeing a D2 descriptor does not select startup D1 while D2 tables remain installed");
				check_profile_resources(false);
			}
			Current_mission = &mission;
			mission.descent_version = 1;
			require(!d1_in_d2_use_d1_gameplay(), "requesting D1 leaves D2 policy active until D1 publication");
			d1_in_d2_load_mission_assets();
			require(!d1_in_d2_use_d1_gameplay() && !d1_in_d2_has_native_assets(), "deferred D1 mission preparation does not relabel D2 tables");
			int d2_flags[MAX_BITMAP_FILES];
			require(piggy_read_level_bitmap_flags("d2leva-1.rl2", d2_flags, MAX_BITMAP_FILES) &&
			            d2_flags[1] == piggy_bitmap_get_file_flags(1),
			        "D2 bitmap metadata remains available while a D1 mission is selected but not published");
			check_profile_resources(false);
			if (!entry) {
				d1_in_d2_prepare_intro_assets();
				require(d1_in_d2_use_d1_gameplay() && d1_in_d2_has_native_assets() && N_robot_types == 24 + optional.robots,
				        "actual intro entry commits D1 definitions for briefing robot rendering before level decode");
				check_profile_resources(true);
				if (graphics) check_profile_fonts(true);
				const auto intro_model = Polygon_models[0].model_data;
				d1_in_d2_prepare_intro_assets();
				require(Polygon_models[0].model_data == intro_model, "same-profile briefing entry does not reload its base generation");
			}
			mission.path = mission.filename = const_cast<char *>("descent");
			std::strcpy(levels[0], "level01.rdl");
			LoadLevel(1, 0);
			require(d1_in_d2_has_native_assets() && N_polygon_models == 78 + optional.models && NumTextures == 584 && Effects[27].vc.num_frames == 10, "returning to D1 restores original definitions and independently sourced optional models after D2 loading");
			check_bitmap_flags();
			require(TXT_SECRET_EXIT == d1_secret_text && std::strstr(d2_secret_text, "Secret Teleporter"), "returning to D1 restores its text bank without invalidating D2 references");
			check_profile_resources(true);
			if (graphics) check_profile_fonts(true);
			if (graphics) check_profile_cockpit(true);
			test_loaded_d1_weapon_firing(true);
			std::fprintf(stderr, "D1 -> D2 -> D1 profile switching passed through %s preparation\n", entry ? "level" : "mission");
		}
		Current_mission = nullptr;
		for (int profile : { 2, 1 }) {
			std::fprintf(stderr, "Testing explicit D%d baseline restoration\n", profile);
			free_polygon_models();
			piggy_reset_asset_registry();
			require(d1_in_d2_init_base_resources(profile), "select an explicit baseline with both installations present");
			d1_in_d2_restore_base_resources();
			require(d1_in_d2_has_native_assets() == (profile == 1) && N_robot_types == (profile == 1 ? 24 + optional.robots : 66),
			        "baseline restoration follows explicit content selection with both installations present");
			check_profile_resources(profile == 1);
			if (graphics) check_profile_fonts(profile == 1);
		}
	}
	free_polygon_models();
	piggy_reset_asset_registry();
	Current_mission = nullptr;
	if (graphics) {
		gamefont_close();
		newmenu_free_background();
		gr_close();
		SDL_Quit();
	}
	free_text();
	if (d2_directory)
		require(PHYSFS_unmount(d2_hog.c_str()) && PHYSFS_unmount(d2_directory), "presentation shutdown releases its D2 archive handle before source unmount");
	require(PHYSFS_unmount(hog.c_str()) && PHYSFS_unmount(directory), "unmount original D1 bitmap sources");
	require(PHYSFS_mount(".", nullptr, 1) != 0, "restore the fixture search path");
}

static bytes robot_record(int model, fix mass, fix drag)
{
	bytes record(480);
	set_int(record, 0, model);
	set_int(record, 136, mass);
	set_int(record, 140, drag);
	set_int(record, 476, 0xabcd);
	return record;
}

#ifdef DXX_BUILD_DESCENT_II
static void test_delta_light_compatibility()
{
	char warning[128];
	Num_segments = 2;
	Highest_segment_index = 1;
	Num_static_lights = 2;
	std::memset(Segments, 0, 2 * sizeof(Segments[0]));
	for (int segnum = 0; segnum < Num_segments; ++segnum)
		for (int sidenum = 0; sidenum < MAX_SIDES_PER_SEGMENT; ++sidenum) {
			Segments[segnum].children[sidenum] = -1;
			Segments[segnum].sides[sidenum].wall_num = -1;
		}
	Dl_indices[0].segnum = Num_segments;
	Dl_indices[0].sidenum = 0;
	Dl_indices[0].index = 0;
	Dl_indices[0].count = 2;
	Dl_indices[1].segnum = 0;
	Dl_indices[1].sidenum = 0;
	Dl_indices[1].index = 0;
	Dl_indices[1].count = 2;
	std::memset(Delta_lights, 0, 2 * sizeof(Delta_lights[0]));
	Delta_lights[0].segnum = 1;
	Delta_lights[0].sidenum = 0;
	Delta_lights[0].vert_light[0] = 1;
	Delta_lights[1].segnum = Num_segments;
	Delta_lights[1].sidenum = 0;
	Segments[1].sides[0].uvls[0].l = F1_0;
	Light_subtracted[0] = 0;
	require(gamesave_validate_delta_lights(2), "legacy invalid delta-light references remain loadable");
	require(gamesave_level_data_warning_count() == 2, "delta-light repairs publish both compact warnings");
	require(gamesave_level_data_warning_text(0, warning, sizeof(warning)) &&
	            std::strcmp(warning, "Ignored 1 unusable dynamic-light source") == 0,
	        "orphan delta-light source warning is stable");
	require(gamesave_level_data_warning_text(1, warning, sizeof(warning)) &&
	            std::strcmp(warning, "Skipped 1 invalid dynamic-light target reference") == 0,
	        "invalid delta-light target warning is stable");
	require(subtract_light(0, 0) && Segments[1].sides[0].uvls[0].l == F1_0 - DL_SCALE,
	        "valid targets in a mixed legacy light group remain active");

	Dl_indices[1].index = 1;
	Dl_indices[1].count = 2;
	require(gamesave_validate_delta_lights(2) && Dl_indices[1].count == 1,
	        "partially available delta-light ranges retain every serialized target");
	require(gamesave_level_data_warning_count() == 3,
	        "bounded delta-light ranges publish a compact compatibility warning");
	require(gamesave_level_data_warning_text(2, warning, sizeof(warning)) &&
	            std::strcmp(warning, "Bounded 1 dynamic-light range; ignored 1 missing target") == 0,
	        "bounded delta-light range warning is stable");
	Dl_indices[1].index = -1;
	Dl_indices[1].count = 1;
	require(gamesave_validate_delta_lights(2) && Dl_indices[1].count == 0,
	        "wholly unavailable delta-light ranges become inert without an invalid access");
	Num_static_lights = 0;
	require(gamesave_validate_delta_lights(0) && !gamesave_level_data_warning_count(),
	        "ordinary levels clear prior delta-light warnings");
	Num_segments = 0;
	Highest_segment_index = -1;
}
#endif

#ifdef DXX_BUILD_DESCENT_II
static void test_classic_switch_approach()
{
	Mission mission = {};
	mission.descent_version = 2;
	Current_mission = &mission;
	Game_mode = 0;
	init_test_corridor();
	Num_walls = 1;
	Walls[0] = {};
	Walls[0].segnum = 1;
	Walls[0].sidenum = 4;
	Walls[0].type = WALL_OVERLAY;
	auto &face = Segments[1].sides[4];
	face.wall_num = 0;
	face.tmap_num2 = 1;
	TmapInfo[1].eclip_num = -1;
	TmapInfo[1].destroyed = 2;
	Textures[1].index = 1;
	unsigned char pixels[4] = { 255, 254, 1, 1 };
	gr_init_bitmap(&GameBitmaps[1], BM_LINEAR, 0, 0, 2, 2, 2, pixels);
	require(!collide_effect_pixel_opaque(1, 0, 0) && collide_effect_pixel_opaque(0x4001, 0, 0),
	        "classic effects rotate the sampled texel and accept palette index 254");
	const auto view = *level_metadata_route_view_current(0);
	const int origin[3] = {};
	unsigned char observed[LEVEL_METADATA_MAX_WALLS] = {};
	require(view.live_switch_center_hit && view.live_switch_entry_pose &&
	            view.live_switch_center_hit(view.user, 0, origin, 0, observed) && observed[0],
	        "a classic switch is visible from the adjacent corridor");
	std::memset(pixels, TRANSPARENCY_COLOR, sizeof(pixels));
	require(!view.live_switch_center_hit(view.user, 0, origin, 0, observed),
	        "a transparent target cannot operate the switch");
	std::memset(pixels, 1, sizeof(pixels));
	Game_mode = GM_MULTI;
	require(!view.live_switch_center_hit(view.user, 0, origin, 0, observed) &&
	            !level_metadata_route_view_current(0)->live_switch_center_hit,
	        "multiplayer disables both pending and new switch probes");
	Game_mode = 0;
	GameBitmaps[1].bm_data = nullptr;
	Num_walls = 0;
	Current_mission = nullptr;
}
#endif

static void test_d1_indestructible_lights()
{
	Mission mission = {};
	Current_mission = &mission;
	Game_mode = 0;
	GameArg.SndNoSound = 1;
	Highest_segment_index = 0;
	Num_static_lights = 0;
	std::memset(&Segments[0], 0, sizeof(Segments[0]));
	for (int side = 0; side < MAX_SIDES_PER_SEGMENT; ++side) {
		Segments[0].children[side] = -1;
		Segments[0].sides[side].wall_num = -1;
		Segments[0].sides[side].type = SIDE_IS_QUAD;
	}
	init_objects();
	unsigned char pixels[4] = { 1, 1, 1, 1 };
	gr_init_bitmap(&GameBitmaps[1], BM_LINEAR, 0, 0, 2, 2, 2, pixels);
	Textures[1].index = 1;
	std::memset(&TmapInfo[0], 0, 3 * sizeof(TmapInfo[0]));
	Vclip[3].play_time = F1_0;
	Vclip[3].sound_num = -1;
	object weapon = {};
	weapon.ctype.laser_info.parent_type = OBJ_PLAYER;
	vms_vector hit = {};
	const int overlay = 0x4000 | 1;
	for (int version : { 1, 2, 1 }) {
		mission.descent_version = version;
		TmapInfo[1].eclip_num = -1;
		TmapInfo[1].destroyed = version == 1 ? -1 : 2;
		Segments[0].sides[0].tmap_num2 = overlay;
		Light_subtracted[0] = 0;
		require(check_effect_blowup(&Segments[0], 0, &hit, &weapon, 1) == (version == 2), "original D1 light metadata stays untagged while tagged D2 lights remain destructible");
		require(Segments[0].sides[0].tmap_num2 == (version == 2 ? (0x4000 | 2) : overlay) && Light_subtracted[0] == (version == 2 ? 1 : 0), "D1 light hits preserve both the texture and illumination");
		if (version == 1) {
			require(!check_effect_blowup(&Segments[0], 0, &hit, &weapon, 0), "ordinary D1 weapon hits cannot destroy lights");
			blast_nearby_glass(&weapon, F1_0);
			require(Segments[0].sides[0].tmap_num2 == overlay && Light_subtracted[0] == 0, "nearby explosions preserve untagged D1 lights through the normal wall path");
		}
		TmapInfo[1].destroyed = -1;
		Segments[0].sides[0].tmap_num2 = overlay;
		require(!check_effect_blowup(&Segments[0], 0, &hit, &weapon, 1), "untagged lights stay indestructible in both games");
		TmapInfo[1].eclip_num = 0;
		Effects[0].flags = 0;
		Effects[0].dest_bm_num = 2;
		Effects[0].dest_eclip = -1;
		Effects[0].dest_vclip = 3;
		Effects[0].sound_num = -1;
		require(check_effect_blowup(&Segments[0], 0, &hit, &weapon, 1) && Segments[0].sides[0].tmap_num2 == (0x4000 | 2), "shootable monitors remain destructible in D1 and D2");
	}
	GameBitmaps[1].bm_data = nullptr;
	Current_mission = nullptr;
}

static void test_d1_simulation_dispatch()
{
	Mission mission = {};
	const fix old_frame_time = FrameTime;
	const int old_difficulty = Difficulty_level;
	Current_mission = &mission;
	FrameTime = F1_0 / 64;
	Difficulty_level = 2;
	Game_mode = 0;
	for (int version : { 1, 2, 1 }) {
		mission.descent_version = version;
		object &robot = Objects[0];
		std::memset(&robot, 0, sizeof(robot));
		robot.type = OBJ_ROBOT;
		robot.movement_type = MT_PHYSICS;
		robot.orient = vmd_identity_matrix;
		robot.mtype.phys_info.mass = F1_0;
		robot.mtype.phys_info.drag = F1_0 / 8;
		robot.mtype.phys_info.rotvel.x = F1_0 / 2;
		robot.mtype.phys_info.flags = PF_FREE_SPINNING;
		std::memset(&Robot_info[0], 0, sizeof(Robot_info[0]));
		do_physics_sim_rot(&robot);
		require(robot.mtype.phys_info.rotvel.x == (version == 1 ? 22528 : F1_0 / 2), "rotation dispatch preserves D1 damping and D2 free spinning across mission switches");

		robot_info &info = Robot_info[0];
		std::memset(&info, 0, sizeof(info));
		info.thief = 1;
		robot.ctype.ai_info.SKIP_AI_COUNT = 7;
		vms_vector force = { 16 * F1_0, 0, 0 };
		phys_apply_rot(&robot, &force);
		require(robot.ctype.ai_info.SKIP_AI_COUNT == (version == 1 ? 2 : 7), "rotational hits preserve D1 scheduling and D2 thief exemption");

		info.weapon_type2 = 1;
		info.rapidfire_count[Difficulty_level] = 3;
		info.firing_wait[Difficulty_level] = F1_0;
		info.firing_wait2[Difficulty_level] = 2 * F1_0;
		ai_local local = {};
		set_next_fire_time(&robot, &local, &info, 0);
		require(local.next_fire == (version == 1 ? F1_0 / 8 : 0) && local.next_fire2 == (version == 1 ? 0 : 2 * F1_0), "D1 firing uses its burst clock while D2 retains its secondary gun clock");
		if (version == 1) {
			set_next_fire_time(&robot, &local, &info, 0);
			set_next_fire_time(&robot, &local, &info, 0);
			require(local.rapidfire_count == 0 && local.next_fire == F1_0, "D1 burst completion restores the source firing interval");
		}
		info.companion = 1;
		local = {};
		const auto companion_rng = d_rand_get_call_count();
		set_next_fire_time(&robot, &local, &info, 0);
		require(local.next_fire == 0 && local.next_fire2 == 2 * F1_0 && !local.rapidfire_count && companion_rng == d_rand_get_call_count(),
		        "companion firing keeps its D2 secondary clock without extra RNG in both content profiles");
	}
	Current_mission = nullptr;
	FrameTime = old_frame_time;
	Difficulty_level = old_difficulty;
}

static void test_d1_weapon_creation()
{
	Mission mission = {};
	Current_mission = &mission;
	GameArg.SndNoSound = 1;
	init_test_corridor();
	Player_num = 0;
	Difficulty_level = 2;
	N_weapon_types = 30;
	std::memset(Weapon_info, 0, sizeof(Weapon_info));
	for (int i = 0; i < N_weapon_types; ++i) {
		weapon_info &info = Weapon_info[i];
		info.render_type = WEAPON_RENDER_NONE;
		info.flash_sound = info.flash_vclip = -1;
		info.mass = F1_0;
		info.speedvar = 128;
		info.lifetime = 10 * F1_0;
		info.strength[Difficulty_level] = 10 * F1_0;
		info.speed[Difficulty_level] = 40 * F1_0;
		info.children = -1;
	}
	Weapon_info[SMART_ID].children = PLAYER_SMART_HOMING_ID;
	for (int version : { 1, 2, 1 }) {
		mission.descent_version = version;
		Game_mode = 0;
		init_objects();
		ConsoleObject = Viewer = &Objects[0];
		ConsoleObject->orient = vmd_identity_matrix;
		Players[0].objnum = 0;
		Players[0].flags = PLAYER_FLAGS_QUAD_LASERS;
		for (int laser = LASER_ID_L1; laser <= LASER_ID_L4; ++laser) {
			const int shot = Laser_create_new(&ConsoleObject->orient.fvec, &ConsoleObject->pos, 0, 0, laser, 0);
			require(shot >= 0, "create quad laser bolt");
			require(Objects[shot].ctype.laser_info.multiplier == (version == 1 ? F1_0 : 3 * F1_0 / 4), "D1 quad lasers keep full damage and D2 retains its multiplier");
			obj_delete(shot);
		}
		for (int mode : { 0, GM_MULTI }) {
			Game_mode = mode;
			for (fix charge : { 0, 2 * F1_0, 3 * F1_0 }) {
				Fusion_charge = charge;
				const int shot = Laser_create_new(&ConsoleObject->orient.fvec, &ConsoleObject->pos, 0, 0, FUSION_ID, 0);
				require(shot >= 0, "create charged fusion bolt");
				const fix expected = version == 1 && mode ? (charge == 0 ? F1_0 / 2 : F1_0) : F1_0 + charge / 2;
				require(Objects[shot].ctype.laser_info.multiplier == expected, "fusion initialization preserves original D1 single/multiplayer charge rules and D2 defaults");
				obj_delete(shot);
			}
		}
		Game_mode = 0;
		Fusion_charge = 0;
		const fix old_radius = Polygon_models[0].rad;
		Polygon_models[0].rad = F1_0;
		Weapon_info[CONCUSSION_ID].render_type = WEAPON_RENDER_POLYMODEL;
		Weapon_info[CONCUSSION_ID].model_num = 0;
		Weapon_info[CONCUSSION_ID].po_len_to_width_ratio = F1_0;
		for (int owner : { OBJ_PLAYER, OBJ_ROBOT }) {
			ConsoleObject->type = owner;
			vms_vector origin = { 0, 0, 19 * F1_0 / 2 };
			const int shot = Laser_create_new(&ConsoleObject->orient.fvec, &origin, 0, 0, CONCUSSION_ID, 0);
			require(shot >= 0, "create model projectile at a segment boundary");
			const bool offset = version == 1 || owner == OBJ_PLAYER;
			require(Objects[shot].segnum == (offset ? 1 : 0) && Objects[shot].pos.z == origin.z + (offset ? F1_0 : 0), "D1 offsets player and robot shots, with shared segment relinking; D2 offsets only player shots");
			obj_delete(shot);
			origin.z = 59 * F1_0 / 2;
			const int edge_shot = Laser_create_new(&ConsoleObject->orient.fvec, &origin, 1, 0, CONCUSSION_ID, 0);
			require(edge_shot >= 0 && Objects[edge_shot].segnum == 1 && Objects[edge_shot].pos.z == origin.z, "gun-tip offset cannot place a projectile outside the mine");
			obj_delete(edge_shot);
		}
		Polygon_models[0].rad = old_radius;
		Weapon_info[CONCUSSION_ID].render_type = WEAPON_RENDER_NONE;
		for (int owner : { OBJ_PLAYER, OBJ_ROBOT }) {
			ConsoleObject->type = owner;
			const int smart = Laser_create_new(&ConsoleObject->orient.fvec, &ConsoleObject->pos, 0, 0, SMART_ID, 0);
			require(smart >= 0, "create smart missile");
			create_smart_children(&Objects[smart], 3);
			int children = 0;
			for (int i = Highest_object_index; i > 0; --i) {
				if (Objects[i].type != OBJ_WEAPON || i == smart) continue;
				++children;
				require(Objects[i].id == (version == 1 && owner == OBJ_ROBOT ? ROBOT_SMART_HOMING_ID : PLAYER_SMART_HOMING_ID), "D1 smart missiles select robot children from ownership while D2 uses its declared child");
				require(Objects[i].ctype.laser_info.parent_type == owner, "smart children retain the original shooter type");
				obj_delete(i);
			}
			require(children == 3, "smart missile creates the requested children");
			obj_delete(smart);
		}
	}
	Current_mission = nullptr;
	Game_mode = 0;
}

static void test_d1_custom_definitions()
{
	const bytes custom = d1_custom_definition_fixture();
	bytes pg1 = d1_custom_dpog_fixture(), dtx = d1_custom_dtx_fixture();
	pg1[26] = BM_FLAG_TRANSPARENT;
	dtx[19] = BM_FLAG_SUPER_TRANSPARENT;
	const char *error = nullptr;
	const int previous_rate = GameArg.SndDigiSampleRate;
	GameArg.SndDigiSampleRate = SAMPLE_RATE_22K;
#ifdef USE_SDLMIXER
	const int previous_mixer = GameArg.SndDisableSdlMixer;
#endif
	write_fixture("palette.256", bytes(9472, 17));
	Mission *saved_mission = Current_mission;
	Mission mission = {};
	mission.descent_version = 1;
	Current_mission = &mission;
	char level[] = "native.rdl", stock[] = "stock.rdl";
	for (int pass = 0; pass < 3; ++pass) {
#ifdef USE_SDLMIXER
		GameArg.SndDisableSdlMixer = pass != 2;
#endif
		write_fixture("native.pg1", pg1);
		write_fixture("native.dtx", dtx);
		write_fixture("native.hx1", custom);
		require(d1_in_d2_prepare_level_assets(level), "prepare custom D1 definitions through the level lifecycle");
		require(GameBitmaps[1].bm_data[0] == 21 && GameBitmaps[1].bm_data[3] == 24 && GameBitmaps[1].avg_color == 7,
		        "DTX takes precedence over PG1 while preserving source palette indices");
		int bitmap_flags[MAX_BITMAP_FILES];
		require(piggy_read_level_bitmap_flags(level, bitmap_flags, MAX_BITMAP_FILES) &&
		            bitmap_flags[0] == -1 && bitmap_flags[1] == BM_FLAG_SUPER_TRANSPARENT && bitmap_flags[2] == -1,
		        "published D1 custom bitmap flags are available to the secret-area scanner");
		const ubyte live_flags = GameBitmaps[1].bm_flags;
		GameBitmaps[1].bm_flags = BM_FLAG_PAGED_OUT | BM_FLAG_TRANSPARENT;
		mission.descent_version = 2;
		require(piggy_read_level_bitmap_flags(level, bitmap_flags, MAX_BITMAP_FILES) && bitmap_flags[1] == BM_FLAG_SUPER_TRANSPARENT,
		        "renderer state and a pending D2 descriptor cannot change published D1 texture facts");
		GameBitmaps[1].bm_flags = live_flags;
		mission.descent_version = 1;
		int undersized = 99;
		require(!d1_in_d2_read_level_bitmap_flags(&undersized, 1) && undersized == 99,
		        "bitmap metadata rejects insufficient capacity without writing it");
		int output_rate = SAMPLE_RATE_22K, output_length = 6;
#ifdef USE_SDLMIXER
		if (!GameArg.SndDisableSdlMixer) {
			output_rate = SAMPLE_RATE_11K;
			output_length = 3;
		}
#endif
		require(GameSounds[0].length == output_length && GameSounds[0].freq == output_rate && GameSounds[0].data[0] == 31 &&
		            GameSounds[0].data[output_length / 3] == 32 && GameSounds[0].data[output_length - 1] == 33,
		        "custom samples preserve pitch and duration with exactly one output conversion");
		d1_custom_texture_stats stats = {};
		d1_custom_get_stats(&stats);
		require(stats.files_found == 2 && stats.bitmap_entries == 2 && stats.bitmap_applied == 2 && stats.sound_entries == 1 && stats.sound_applied == 1,
		        "custom diagnostics describe the published generation");
		const robot_info &robot = Robot_info[0];
		require(robot.mass == 7 * F1_0 && robot.drag == F1_0 / 4 && robot.weapon_type == 0 && robot.n_guns == 1 && robot.anim_states[0][0].n_joints == 1,
		        "HX1 preserves native robot fields and invalid-weapon fallback");
		require(robot.weapon_type2 == -1 && !robot.kamikaze && !robot.badass && !robot.energy_drain && !robot.firing_wait2[0] &&
		            !robot.taunt_sound && !robot.companion && !robot.smart_blobs && !robot.energy_blobs && !robot.thief && !robot.pursuit &&
		            !robot.death_roll && !robot.flags && !robot.deathroll_sound && !robot.glow && robot.lightcast == 1 && robot.behavior == AIB_NORMAL && robot.aim == 255,
		        "HX1 does not enable D2-only robot abilities from fields ignored by native D1");
		require(Polygon_models[0].rad == 7 * F1_0 && Dying_modelnums[0] == 1 && Dead_modelnums[0] == 2 && ObjBitmaps[0].index == 1 &&
		            Robot_joints[0].angles.p == 100 && Robot_joints[0].angles.b == 200 && Robot_joints[0].angles.h == 300,
		        "HX1 models, wrecks, joints and bitmap references publish together");
		object instance = {};
		instance.type = OBJ_ROBOT;
		instance.render_type = RT_POLYOBJ;
		instance.movement_type = MT_PHYSICS;
		verify_robot_object(&instance);
		require(instance.size == 7 * F1_0 && instance.mtype.phys_info.mass == 7 * F1_0 && instance.mtype.phys_info.drag == F1_0 / 4,
		        "initial object verification consumes HX1 definitions without a post-load repair");
		if (!pass) {
			const auto active_model = Polygon_models[0].model_data;
			const auto active_pixels = GameBitmaps[1].bm_data;
			const auto active_samples = GameSounds[0].data;
			const robot_info active_robot = robot;
			const d1_custom_texture_stats active_stats = stats;
			std::vector<bytes> invalid;
			for (size_t end : { 0u, 7u, 11u, 15u, 495u, 499u, 511u, 515u, 519u, 1253u, 1255u, 1259u, 1263u, 1267u, 1271u, 1273u })
				invalid.emplace_back(custom.begin(), custom.begin() + end);
			for (auto mutation : { std::pair<size_t, int>{ 4, 2 }, { 8, -1 }, { 8, INT_MAX }, { 12, 1 }, { 16, 3 }, { 500, 1 }, { 516, 3 }, { 520, 11 }, { 524, INT_MAX }, { 532, 2 }, { 1256, 3 }, { 1268, 210 } }) {
				invalid.push_back(custom);
				set_int(invalid.back(), mutation.first, mutation.second);
			}
			for (auto mutation : { std::pair<size_t, short>{ 16 + 298, 2 }, { 504, 1 }, { 1254, 99 }, { 1272, 2 } }) {
				invalid.push_back(custom);
				set_short(invalid.back(), mutation.first, mutation.second);
			}
			for (const bytes &damaged : invalid) {
				write_fixture("native.hx1", damaged);
				d1_asset_generation *staged = d1_in_d2_read_assets("descent.pig", "palette.256", &error);
				require(staged != nullptr, "prepare stock generation for invalid HX1");
				require(!d1_custom_read_assets(staged, level, &error) && error, "reject incomplete or inconsistent HX1 before publication");
				d1_in_d2_free_assets(staged);
				require(Polygon_models[0].model_data == active_model && GameBitmaps[1].bm_data == active_pixels && GameSounds[0].data == active_samples &&
				            std::memcmp(&Robot_info[0], &active_robot, sizeof(active_robot)) == 0 && d1_in_d2_has_native_assets(),
				        "failed custom staging and cleanup leave all active assets intact");
				require(piggy_read_level_bitmap_flags(level, bitmap_flags, MAX_BITMAP_FILES) && bitmap_flags[1] == BM_FLAG_SUPER_TRANSPARENT,
				        "rejected custom staging preserves the published bitmap metadata");
			}
			write_fixture("native.hx1", custom);
			for (const char *file : { "native.pg1", "native.dtx" }) {
				const bytes &source = std::strcmp(file, "native.pg1") == 0 ? pg1 : dtx;
				std::vector<bytes> broken;
				for (size_t end = 0; end < source.size(); ++end)
					broken.emplace_back(source.begin(), source.begin() + end);
				broken.push_back(source);
				if (source == pg1) {
					set_short(broken.back(), 12, 2); // explicit index outside source bank
					broken.push_back(source);
					set_int(broken.back(), 28, INT_MAX);
					broken.push_back(source);
					broken.back()[26] = BM_FLAG_RLE;
					set_int(broken.back(), 32, 4); // no row table or pixel stream
				} else {
					set_int(broken.back(), 33, INT_MAX); // sample extends past file
					broken.push_back(source);
					set_int(broken.back(), 21, -1); // image points into headers
				}
				for (const bytes &damaged : broken) {
					write_fixture(file, damaged);
					d1_asset_generation *staged = d1_in_d2_read_assets("descent.pig", "palette.256", &error);
					require(staged && !d1_custom_read_assets(staged, level, &error) && error, "reject incomplete custom images/samples before publication");
					d1_in_d2_free_assets(staged);
					d1_custom_get_stats(&stats);
					require(Polygon_models[0].model_data == active_model && GameBitmaps[1].bm_data == active_pixels && GameSounds[0].data == active_samples &&
					            std::memcmp(&stats, &active_stats, sizeof(stats)) == 0 && GameBitmaps[1].bm_data[0] == 21 && GameSounds[0].data[0] == 31,
					        "failed PG1/DTX preparation cannot alter active buffers or published diagnostics");
					require(piggy_read_level_bitmap_flags(level, bitmap_flags, MAX_BITMAP_FILES) && bitmap_flags[1] == BM_FLAG_SUPER_TRANSPARENT,
					        "malformed replacement files do not replace published texture facts");
				}
				write_fixture(file, source);
			}
			// Names exist only in the unpublished bank, never in live hash tables
			bytes named = dtx;
			std::memcpy(named.data() + 8, "ONLYNEW", 8);
			std::memcpy(named.data() + 25, "ONLYSND", 8);
			write_fixture("lookup.dtx", named);
			d1_asset_generation *staged = d1_in_d2_read_assets("descent.pig", "palette.256", &error);
			require(staged != nullptr, "prepare independent custom namespace");
			std::strcpy(staged->bitmap_data->names[1], "onlynew");
			std::strcpy(staged->sound_bank.names[0], "onlysnd");
			require(d1_custom_read_assets(staged, "lookup.rdl", &error) && staged->bitmap_data->bitmaps[1].bm_data[0] == 21 &&
			            staged->sound_bank.samples[0].length == 3 && staged->sound_bank.samples[0].freq == SAMPLE_RATE_11K && staged->sound_bank.samples[0].data[2] == 33,
			        "custom resolution and preparation use source names and original samples without live-registry or device-rate dependencies");
			d1_in_d2_free_assets(staged);
			require(PHYSFS_delete("lookup.dtx"), "remove independent namespace fixture");
			for (int format = 0; format < 6; ++format) {
				bytes variant = format < 2 ? pg1 : dtx;
				if (format == 0) {
					set_int(variant, 0, 0x47495050); // PPIG resolves names, not explicit IDs
					set_int(variant, 4, 2);
					variant.erase(variant.begin() + 12, variant.begin() + 14);
					std::memcpy(variant.data() + 12, "source\0\0", 8);
				} else if (format == 1) {
					variant[26] = BM_FLAG_RLE;
					variant.resize(32);
					append(variant, { 12, 0, 0, 0, 3, 3, 21, 22, 0xe0, 23, 24, 0xe0 });
				} else if (format == 2) {
					variant = bytes(5000);
					set_int(variant, 0, 5000); // registered-style PIG directory offset
					append(variant, dtx);
				} else if (format == 3) {
					std::memcpy(variant.data() + 8, "unknown", 8);
					std::memcpy(variant.data() + 25, "unknown", 8);
				} else if (format == 4) {
					variant[16] = 128; // source large-width flag
					variant[17] = 44;
					set_int(variant, 41, 600);
					variant.resize(45);
					append(variant, bytes(600, 21));
					append(variant, { 31, 32, 33 });
				} else {
					set_int(variant, 4, 2);
					bytes second(dtx.begin() + 25, dtx.begin() + 45);
					set_int(second, 16, 7);
					variant.insert(variant.begin() + 45, second.begin(), second.end());
					append(variant, { 41, 42, 43 });
				}
				write_fixture("formats.pg1", variant);
				staged = d1_in_d2_read_assets("descent.pig", "palette.256", &error);
				require(staged && d1_custom_read_assets(staged, "formats.rdl", &error), "prepare supported custom image/sample layouts");
				const grs_bitmap &image = staged->bitmap_data->bitmaps[1];
				if (format == 1)
					require((image.bm_flags & BM_FLAG_RLE) && image.bm_data[0] == 12 && image.bm_data[6] == 21, "custom RLE retains validated source bytes");
				else
					require(image.bm_data[0] == (format == 0 ? 9 : format == 3 ? 1
					                                                           : 21) &&
					            image.bm_w == (format == 4 ? 300 : 2),
					        "custom layout retains source pixels and wide-image geometry");
				require(staged->sound_bank.samples[0].data[0] == (format < 2 || format == 3 ? 5 : format == 5 ? 41
				                                                                                              : 31),
				        "named custom samples and duplicate-entry precedence are preserved");
				if (format == 3)
					require(staged->custom_stats.bitmap_unresolved == 1 && staged->custom_stats.sound_unresolved == 1, "unresolved source names are counted without inventing destination assets");
				d1_in_d2_free_assets(staged);
			}
			require(PHYSFS_delete("formats.pg1"), "remove alternate custom format fixtures");
		}
		require(d1_in_d2_prepare_level_assets(stock), "prepare a stock level after custom definitions");
		require(piggy_read_level_bitmap_flags(stock, bitmap_flags, MAX_BITMAP_FILES) && bitmap_flags[1] == 0,
		        "stock publication retires the previous custom bitmap flags");
		require(Robot_info[0].mass == 0 && !Robot_info[0].n_guns && Polygon_models[0].rad == F1_0 && Dying_modelnums[0] == -1 && Dead_modelnums[0] == -1 &&
		            ObjBitmaps[0].index == 0 && Robot_joints[0].angles.p == 0,
		        "custom-to-stock transition removes all prior HX1 replacements");
		d1_custom_get_stats(&stats);
		require(!stats.files_found && !stats.bitmap_applied && !stats.sound_applied && GameBitmaps[1].bm_data[0] == 1 && GameSounds[0].data[0] == 5,
		        "stock publication removes custom images, samples and diagnostics together");
	}
	require(PHYSFS_delete("native.hx1") && PHYSFS_delete("native.pg1") && PHYSFS_delete("native.dtx") && PHYSFS_delete("palette.256"), "remove staged custom-definition fixtures");
	GameArg.SndDigiSampleRate = previous_rate;
#ifdef USE_SDLMIXER
	GameArg.SndDisableSdlMixer = previous_mixer;
#endif
	Current_mission = saved_mission;
}

static void test_d1_generation_effects(const bytes &base_pig, size_t directory)
{
	// Keep the complete source tables; add a second bitmap and a native effect
	bytes pig(base_pig.begin(), base_pig.begin() + directory);
	set_int(pig, 4, 2);
	set_short(pig, 10, 2);
	const size_t effects = 8 + 800 * 28 + 500 + 4 + 70 * 82;
	set_int(pig, effects, 1);
	const size_t effect = effects + 4;
	set_int(pig, effect, F1_0 / 2);
	set_int(pig, effect + 4, 2);
	set_int(pig, effect + 8, F1_0 / 4);
	set_short(pig, effect + 18, 1);
	set_short(pig, effect + 20, 2);
	set_short(pig, effect + 90, 0);
	set_short(pig, effect + 92, -1);
	set_int(pig, effect + 98, -1);
	set_int(pig, effect + 102, 1);
	append_int(pig, 2);
	append_int(pig, 1);
	bytes image(base_pig.begin() + directory + 8, base_pig.begin() + directory + 25);
	append(pig, image);
	std::memcpy(image.data(), "second", 6);
	set_int(image, 13, 4);
	append(pig, image);
	bytes sound(base_pig.begin() + directory + 25, base_pig.begin() + directory + 45);
	set_int(sound, 16, 8);
	append(pig, sound);
	append(pig, bytes{ 21, 21, 21, 21, 22, 22, 22, 22, 5, 6, 7, 8 });
	write_fixture("descent.pig", pig);
	const char *error = nullptr;
	d1_asset_generation *prepared = d1_in_d2_read_assets("descent.pig", "source.256", &error);
	require(prepared && d1_in_d2_publish_assets(prepared, &error), error ? error : "publish native effect definitions and images together");
	require(Num_effects == 1 && Effects[0].changing_wall_texture == 0 && Effects[0].dest_bm_num == 1 &&
	            Effects[0].vc.num_frames == 2 && Effects[0].vc.frames[1].index == 2,
	        "native effects retain their full source animation and texture namespace");
	const fix saved_frame_time = FrameTime;
	const short saved_overlay = Segments[0].sides[0].tmap_num2;
	init_special_effects();
	FrameTime = F1_0 / 4 + 1;
	do_special_effects();
	require(Textures[0].index == 2 && GameBitmaps[Textures[0].index].bm_data[0] == 22, "published effect advances to the second original frame");
	Effects[0].flags = EF_ONE_SHOT;
	Effects[0].segnum = Effects[0].sidenum = 0;
	Segments[0].sides[0].tmap_num2 = 0x4000;
	do_special_effects();
	require(Segments[0].sides[0].tmap_num2 == (0x4000 | 1) && !(Effects[0].flags & EF_ONE_SHOT) &&
	            GameBitmaps[Textures[1].index].bm_data[0] == 22,
	        "native one-shot completion retains overlay orientation and selects the source destroyed image");
	FrameTime = saved_frame_time;
	Segments[0].sides[0].tmap_num2 = saved_overlay;
	const eclip active_effect = Effects[0];
	const auto active_pixels = GameBitmaps[2].bm_data;
	set_short(pig, effect + 90, 2);
	write_fixture("descent.pig", pig);
	require(!d1_in_d2_read_assets("descent.pig", "source.256", &error) &&
	            std::memcmp(&Effects[0], &active_effect, sizeof(active_effect)) == 0 && GameBitmaps[2].bm_data == active_pixels,
	        "rejected effect texture reference leaves active animation and images untouched");
	write_fixture("descent.pig", base_pig);
	prepared = d1_in_d2_read_assets("descent.pig", "source.256", &error);
	require(prepared && d1_in_d2_publish_assets(prepared, &error), "publish the next source generation without effects");
	require(!Num_effects && !Effects[0].vc.num_frames && NumTextures == 1 && Num_bitmap_files == 2 && GameBitmaps[1].bm_data[0] == 1,
	        "next generation retires animation definitions and prior images without overlay backups");
}

static void test_d1_reactor()
{
	const std::string original_write_dir = PHYSFS_getWriteDir();
	const std::string fixture_dir = original_write_dir + "/d1-reactor-fixtures";
	require(PHYSFS_mkdir("d1-reactor-fixtures") && PHYSFS_mount(fixture_dir.c_str(), nullptr, 0) && PHYSFS_setWriteDir(fixture_dir.c_str()), "isolate D1 reactor assets from exit fixtures");
	// A failed prior fixture must not supply overlays to the next base-only case
	for (const char *name : { "native.pg1", "native.dtx", "native.hx1", "lookup.dtx", "formats.pg1", "palette.256" })
		if (PHYSFS_exists(name)) require(PHYSFS_delete(name), "retire previous custom fixture files");
	// Minimal registered D1 PIG with a live reactor and a separate wreck model
	bytes pig(8 + 800 * 28 + 500);
	set_int(pig, 4, 1); // one source texture
	set_short(pig, 8, 1);
	const size_t texture_info = 8 + 800 * 2;
	pig[texture_info + 13] = TMI_VOLATILE | TMI_WATER | TMI_FORCE_FIELD;
	set_int(pig, texture_info + 14, F1_0 / 2);
	set_int(pig, texture_info + 18, 4 * F1_0);
	set_int(pig, texture_info + 22, -1);
	append_int(pig, 1);
	const size_t clip = pig.size();
	append(pig, bytes(70 * 82));
	set_int(pig, clip, F1_0);
	set_int(pig, clip + 4, 1);
	set_int(pig, clip + 8, F1_0);
	set_short(pig, clip + 18, 1);
	append_int(pig, 0);
	append(pig, bytes(60 * 130));
	append_int(pig, 1);
	const size_t wall_clip = pig.size();
	append(pig, bytes(30 * 66));
	set_int(pig, wall_clip, F1_0);
	set_short(pig, wall_clip + 4, 1);
	append_int(pig, 1);
	append(pig, bytes(30 * 486));
	append_int(pig, 1);
	append(pig, bytes(600 * 8));
	append_int(pig, 1);
	append(pig, bytes(30 * 115));
	append_int(pig, 0);
	append(pig, bytes(29 * 16));
	append_int(pig, 3);
	for (int i = 0; i < 3; ++i) append(pig, model_record((i + 1) * F1_0));
	append(pig, bytes(3 * 2));
	const size_t gauges = pig.size();
	append(pig, bytes(80 * 2));
	set_short(pig, gauges, 1);
	for (int i = 0; i < 85; ++i) append_int(pig, -1);
	for (int i = 0; i < 85; ++i) append_int(pig, i == 1 ? 2 : -1);
	append(pig, bytes(210 * 4 + 132)); // object bitmaps, pointers, player ship
	append_int(pig, 1);
	const size_t cockpit = pig.size();
	append(pig, bytes(4 * 2 + 500));
	set_short(pig, cockpit, 1);
	append_int(pig, 1);
	const size_t object_types = pig.size();
	append(pig, bytes(100 * 6));
	pig[object_types] = 4; // OL_CONTROL_CENTER
	pig[object_types + 100] = 1;
	append_int(pig, 0); // first multiplayer bitmap
	append_int(pig, 1); // reactor gun count
	const size_t guns = pig.size();
	append(pig, bytes(4 * 12 * 2));
	set_int(pig, guns, 3 * F1_0);
	set_int(pig, guns + 4 * 12 + 8, F1_0);
	append_int(pig, 1); // exit model
	append_int(pig, 2); // destroyed exit model
	set_int(pig, 0, static_cast<int>(pig.size()));
	append_int(pig, 1); // bitmap count
	append_int(pig, 1); // sound count
	bytes bitmap_header(17);
	std::memcpy(bitmap_header.data(), "source", 6);
	bitmap_header[9] = bitmap_header[10] = 2;
	append(pig, bitmap_header);
	bytes sound_header(20);
	std::memcpy(sound_header.data(), "sound", 5);
	set_int(sound_header, 8, 4);
	set_int(sound_header, 12, 4);
	set_int(sound_header, 16, 4);
	append(pig, sound_header);
	append(pig, bytes{ 1, 2, 3, 4, 5, 6, 7, 8 });
	write_fixture("descent.pig", pig);
	write_fixture("source.256", bytes(9472, 17));
	const int previous_bitmap_count = Num_bitmap_files, previous_model_count = N_polygon_models;
	const int previous_sound_count = Num_sound_files;
	Num_bitmap_files = N_polygon_models = Num_sound_files = 0;
	const tmap_info previous_texture = TmapInfo[0];
	const ubyte previous_palette_color = gr_palette[0];
	const char *error = nullptr;
	d1_asset_generation *prepared = d1_in_d2_read_assets("descent.pig", "source.256", &error);
	require(prepared != nullptr, error ? error : "prepare full synthetic D1 assets");
	require(prepared->textures[0].index == 1 && prepared->texture_info[0].destroyed == -1 && prepared->texture_info[0].eclip_num == -1, "D1 texture identity and non-blowable static light metadata are explicit");
	require(prepared->texture_info[0].flags == TMI_VOLATILE && prepared->texture_info[0].damage == 4 * F1_0 && prepared->texture_info[0].lighting == F1_0 / 2, "D1 texture properties survive preparation without interpreting reserved source bits as D2 water/force fields");
	require(prepared->wall_anims[0].frames[0] == 0 && prepared->wall_anims[0].num_frames == 1 && prepared->wall_anims[0].play_time == F1_0, "D1 wall animations retain source texture references and timing");
	require(prepared->gauges[0].index == 1 && prepared->cockpits[0].index == 1 && prepared->exit_model == 1 && prepared->destroyed_exit_model == 2, "presentation and exit references are owned");
	require(prepared->sound_bank.count == 1 && prepared->sound_bank.samples[0].length == 4 && prepared->sound_bank.samples[0].data[0] == 5, "sound preparation preserves original samples");
	require(prepared->bitmap_data->bitmaps[1].bm_data[0] == 1 && prepared->bitmap_data->palette[0] == 17, "source pixels and palette stay together");
	prepared->unavailable_robots[prepared->object_ids[OBJ_ROBOT]] = 1;
	require(!d1_in_d2_validate_asset_references(prepared, &error) && std::strcmp(error, "robot references") == 0,
	        "the default robot drop cannot reference an excluded shareware robot");
	prepared->unavailable_robots[prepared->object_ids[OBJ_ROBOT]] = 0;
	const robot_info saved_robot = prepared->robots[0];
	prepared->robots[0].contains_type = OBJ_ROBOT;
	prepared->robots[0].contains_count = prepared->robots[0].contains_prob = 1;
	prepared->robots[0].contains_id = prepared->num_robot_types;
	require(!d1_in_d2_validate_asset_references(prepared, &error) && std::strcmp(error, "robot references") == 0,
	        "robot drops cannot reference a missing robot definition");
	prepared->robots[0] = saved_robot;
	require(d1_in_d2_validate_asset_references(prepared, &error), "valid generation survives rejected robot references");
	set_short(pig, 8, 2);
	write_fixture("descent.pig", pig);
	require(!d1_in_d2_read_assets("descent.pig", "source.256", &error) && std::strcmp(error, "texture bitmap references") == 0, "reject references outside the prepared bitmap collection");
	set_short(pig, 8, 1);
	const int directory = static_cast<int>(pig.size() - 8 - 17 - 20 - 8);
	set_int(pig, 0, directory - 4);
	write_fixture("descent.pig", pig);
	require(!d1_in_d2_read_assets("descent.pig", "source.256", &error) && std::strcmp(error, "exit model references") == 0, "property reads cannot spill into the bitmap directory");
	set_int(pig, 0, directory);
	set_int(pig, directory + 8 + 17 + 16, static_cast<int>(pig.size()));
	write_fixture("descent.pig", pig);
	require(!d1_in_d2_read_assets("descent.pig", "source.256", &error) && std::strcmp(error, "sample spans") == 0, "failed sample validation releases the staged bitmap and model collection");
	set_int(pig, directory + 8 + 17 + 16, 4);
	require(prepared->textures[0].index == 1 && prepared->sound_bank.samples[0].data[0] == 5, "failed preparation leaves an earlier generation intact");
	require(Num_bitmap_files == 0 && N_polygon_models == 0 && Num_sound_files == 0 && std::memcmp(&TmapInfo[0], &previous_texture, sizeof(previous_texture)) == 0 && gr_palette[0] == previous_palette_color, "preparation works with empty live registries and never publishes data");
	Num_bitmap_files = previous_bitmap_count;
	N_polygon_models = previous_model_count;
	Num_sound_files = previous_sound_count;
	write_fixture("descent.pig", pig);
	const int previous_sample_rate = GameArg.SndDigiSampleRate;
	GameArg.SndDigiSampleRate = SAMPLE_RATE_22K;
#ifdef USE_SDLMIXER
	const int previous_mixer_disabled = GameArg.SndDisableSdlMixer;
	GameArg.SndDisableSdlMixer = 1;
#endif
	for (int pass = 0; pass < 2; ++pass) {
		if (pass)
			prepared = d1_in_d2_read_assets("descent.pig", "source.256", &error);
		require(prepared && d1_in_d2_publish_assets(prepared, &error), error ? error : "publish original D1 generation");
		for (const auto &texture : TmapInfo)
			require(!(texture.flags & (TMI_WATER | TMI_FORCE_FIELD)), "native publication clears D2 surface flags across the complete table");
		require(d1_in_d2_use_d1_gameplay(), "publication commits D1 gameplay independently of the mission descriptor");
		require(d1_in_d2_has_native_assets() && NumTextures == 1 && Num_bitmap_files == 2 && N_polygon_models == 3 && Num_sound_files == 1, "publication replaces live table counts instead of overlaying D2 capacities");
		require(TmapInfo[0].destroyed == -1 && TmapInfo[0].damage == 4 * F1_0 && TmapInfo[0].lighting == F1_0 / 2 && WallAnims[0].frames[0] == 0, "engine tables consume original D1 texture and door definitions");
		char bitmap_name[] = "source", sound_name[] = "sound";
		require(piggy_find_bitmap(bitmap_name).index == 1 && piggy_find_sound(sound_name) == 0, "published resources resolve by their original names");
		require(GameBitmaps[1].bm_data[0] == 1 && GameSounds[0].data[0] == 5 && gr_palette[0] == 17 && gr_fade_table[255] == 255, "engine owns usable source pixels, samples and palette with transparent light levels");
		require(GameSounds[0].freq == SAMPLE_RATE_22K && GameSounds[0].length == 8 && GameSounds[0].data[1] == 5 && GameSounds[0].data[2] == 6, "plain SDL output retains the duration of D1 11 kHz samples at a 22 kHz device rate");
		piggy_bitmap_page_out_all();
		require(GameBitmaps[1].bm_data[0] == 1 && !(GameBitmaps[1].bm_flags & BM_FLAG_PAGED_OUT), "resident D1 images survive the normal engine paging flush");
		short primary = 0, overlay = static_cast<short>(0x4000);
		require(d1_in_d2_decode_level_textures(&primary, &overlay, 1) && primary == 0 && overlay == 0x4000,
		        "native D1 level decoding preserves source texture identity and orientation");
		primary = 1;
		require(d1_in_d2_decode_level_textures(&primary, &overlay, 1) && primary == 0 && overlay == 0x4000,
		        "native excess indices wrap in the original D1 table, not the larger D2 capacity");
		const int previous_version = Gamesave_current_version;
		Gamesave_current_version = 1;
		object reactor_object = {};
		reactor_object.type = OBJ_CNTRLCEN;
		verify_object(&reactor_object);
		require(reactor_object.rtype.pobj_info.model_num == 1, "initial object verification already sees the D1 reactor definition");
		Gamesave_current_version = previous_version;
		if (!pass) {
			bytes custom;
			append_int(custom, 0x474f5044); // DPOG
			append_int(custom, 1);
			append_int(custom, 1);
			append(custom, bytes{ 1, 0 });
			bytes header(18);
			std::memcpy(header.data(), "ignored", 7);
			header[9] = header[10] = 2;
			append(custom, header);
			append(custom, bytes{ 9, 10, 11, 12 });
			write_fixture("native.pg1", custom);
			char level_name[] = "native.rdl";
			d1_asset_generation *custom_assets = d1_in_d2_read_assets("descent.pig", "source.256", &error);
			require(custom_assets && d1_custom_read_assets(custom_assets, level_name, &error) && d1_in_d2_publish_assets(custom_assets, &error),
			        "publish original D1 data and custom pixels together");
			require(GameBitmaps[1].bm_data[0] == 9, "native DPOG uses its explicit source bitmap index even when its name differs");
			const auto active_pixels = GameBitmaps[1].bm_data;
			const auto active_model = Polygon_models[1].model_data;
			const auto active_samples = GameSounds[0].data;
			const char descriptor[] = "name = Keep D1\nnum_levels = 1\nnative.rdl\n";
			require(PHYSFS_mkdir("missions") != 0, "create D1 mission discovery fixture directory");
			write_fixture("missions/keepd1.msn", bytes(descriptor, descriptor + sizeof(descriptor) - 1));
			Mission *saved_mission = Current_mission;
			Current_mission = nullptr;
			char mission_name[] = "keepd1";
			require(load_mission_by_name(mission_name) != 0, "select a custom D1 mission while original assets are active");
			require(d1_in_d2_has_native_assets() && Polygon_models[1].model_data == active_model && active_model != nullptr && GameBitmaps[1].bm_data == active_pixels && GameSounds[0].data == active_samples, "deferred D1 mission preparation preserves the active model, custom pixels and samples");
			const char rejected_descriptor[] = "name = Invalid D2\nnum_levels = 0\n";
			write_fixture("missions/rejectd2.mn2", bytes(rejected_descriptor, rejected_descriptor + sizeof(rejected_descriptor) - 1));
			char rejected_name[] = "rejectd2";
#ifdef DXX_XL_RUNTIME
			Mission *retained_mission = Current_mission;
			require(!load_mission_by_name(rejected_name) && Current_mission == retained_mission &&
			            !std::strcmp(Current_mission_filename, "keepd1"),
			        "descriptor preflight rejects invalid D2 selection without replacing the active D1 mission");
#else
			require(!load_mission_by_name(rejected_name) && !Current_mission,
			        "failed D2 selection frees the old and rejected descriptors through the normal mission loader");
#endif
			require(d1_in_d2_use_d1_gameplay() && Polygon_models[1].model_data == active_model && GameBitmaps[1].bm_data == active_pixels && GameSounds[0].data == active_samples,
			        "failed cross-profile selection retains committed D1 identity, models, custom images and sound storage");
#ifdef DXX_XL_RUNTIME
			free_mission();
#endif
			Current_mission = saved_mission;
			require(PHYSFS_delete("missions/rejectd2.mn2") != 0, "remove rejected D2 mission fixture");
			require(PHYSFS_delete("missions/keepd1.msn") != 0, "remove D1 mission selection fixture");

			d1_asset_generation *invalid = d1_in_d2_read_assets("descent.pig", "source.256", &error);
			require(invalid != nullptr, "prepare a replacement for rejected-publication coverage");
			invalid->textures[0].index = MAX_BITMAP_FILES;
			require(!d1_in_d2_publish_assets(invalid, &error), "invalid destination references reject publication");
			require(d1_in_d2_use_d1_gameplay(), "rejected publication leaves committed content identity unchanged");
			d1_in_d2_free_assets(invalid);
			require(d1_in_d2_has_native_assets() && NumTextures == 1 && N_polygon_models == 3 && Num_sound_files == 1 && Polygon_models[1].model_data == active_model && GameBitmaps[1].bm_data == active_pixels && GameBitmaps[1].bm_data[0] == 9 && GameSounds[0].data == active_samples, "rejected publication preserves live tables, models, custom replacements and sounds");
			require(PHYSFS_delete("native.pg1") != 0, "remove native custom bitmap fixture");
		}
	}
	GameArg.SndDigiSampleRate = previous_sample_rate;
#ifdef USE_SDLMIXER
	GameArg.SndDisableSdlMixer = previous_mixer_disabled;
#endif
	test_guidebot_source();
	const d1_guidebot_source guidebot_source = { "feature.ham", "feature.pig", "feature.256", "feature.s22", SAMPLE_RATE_22K };
	test_guidebot_publication("descent.pig", "source.256", guidebot_source);
	test_d1_custom_definitions();
	test_d1_generation_effects(pig, directory);
	free_polygon_models();
	piggy_reset_asset_registry();
	require(!d1_in_d2_has_native_assets() && Num_bitmap_files == 1 && Num_sound_files == 0 && GameBitmaps[1].bm_data == nullptr, "registry cleanup retires the D1 generation without reloading D2 files");
	int retired_flags[MAX_BITMAP_FILES];
	require(!d1_in_d2_read_level_bitmap_flags(retired_flags, MAX_BITMAP_FILES) &&
	            std::all_of(std::begin(retired_flags), std::end(retired_flags), [](int flag) { return flag == -1; }),
	        "retirement leaves no stale D1 bitmap metadata");
	d1_in_d2_asset_stats retired_stats = {}, empty_stats = {};
	d1_in_d2_get_stats(&retired_stats);
	require(std::memcmp(&retired_stats, &empty_stats, sizeof(retired_stats)) == 0,
	        "normal registry retirement clears presentation and asset diagnostics without a second reset hook");
	Highest_object_index = 0;
	std::memset(&Objects[0], 0, sizeof(Objects[0]));
	Objects[0].type = OBJ_CNTRLCEN;
	Objects[0].render_type = RT_POLYOBJ;
	Objects[0].rtype.pobj_info.model_num = 90;
	Reactors[0].model_num = 90;
	N_robot_types = 0;
	prepared = d1_in_d2_read_assets("descent.pig", "source.256", &error);
	require(prepared && d1_in_d2_publish_assets(prepared, &error), "publish reactor through the complete D1 generation loader");
	d1_in_d2_fixup_level_object(&Objects[0], 1);
	require(Reactors[0].model_num == 1 && Objects[0].id == 0 && Objects[0].rtype.pobj_info.model_num == 1, "D1 level adapter selects the published reactor model");
	require(Reactors[0].n_guns == 1 && Reactors[0].gun_points[0].x == 3 * F1_0 && Reactors[0].gun_dirs[0].z == F1_0, "D1 reactor gun geometry matches its model");
	maybe_delete_object(&Objects[0]);
	require(Objects[0].rtype.pobj_info.model_num == 2 && (Objects[0].flags & OF_DESTROYED) && !(Objects[0].flags & OF_SHOULD_BE_DEAD), "destroyed D1 reactor keeps its wreck instead of being deleted");
	const object wreck = Objects[0];
	prepared = d1_in_d2_read_assets("descent.pig", "source.256", &error);
	require(prepared && d1_in_d2_publish_assets(prepared, &error), "republish a complete D1 generation with a reactor wreck present");
	require(std::memcmp(&Objects[0], &wreck, sizeof(wreck)) == 0 && Dead_modelnums[1] == 2, "asset publication preserves the existing wreck and its model definition");
	const auto active_reactor_model = Polygon_models[1].model_data;
	const auto active_pixels = GameBitmaps[1].bm_data;
	const reactor active_reactor = Reactors[0];
	auto reject_reactor = [&](const char *message) {
		require(!d1_in_d2_read_assets("descent.pig", "source.256", &error), message);
		require(error && *error && d1_in_d2_has_native_assets() &&
		            std::memcmp(&Reactors[0], &active_reactor, sizeof(active_reactor)) == 0 &&
		            std::memcmp(&Objects[0], &wreck, sizeof(wreck)) == 0 &&
		            Polygon_models[1].model_data == active_reactor_model && GameBitmaps[1].bm_data == active_pixels,
		        "rejected reactor preparation preserves active definitions, buffers and wreck state");
	};
	pig[object_types + 100] = 3;
	write_fixture("descent.pig", pig);
	reject_reactor("out-of-range D1 reactor model is rejected");
	pig[object_types + 100] = 1;
	set_int(pig, guns - 4, 5);
	write_fixture("descent.pig", pig);
	reject_reactor("D1 reactor gun count cannot exceed the source table");
	pig.resize(guns + 1);
	write_fixture("descent.pig", pig);
	reject_reactor("truncated D1 reactor gun geometry is rejected");
	free_polygon_models();
	piggy_reset_asset_registry();
	require(!d1_in_d2_has_native_assets() && read_hamfile(), "retire D1 assets and load ordinary D2 definitions from their HAM");
	require(Reactors[0].model_num == 90 && N_polygon_models == 166, "ordinary D2 loading restores its own reactor and models without overlay backups");
	free_polygon_models();
	require(PHYSFS_delete("descent.pig") != 0, "remove D1 reactor fixture");
	require(PHYSFS_delete("source.256") != 0, "remove D1 generation palette fixture");
	require(PHYSFS_setWriteDir(original_write_dir.c_str()) && PHYSFS_unmount(fixture_dir.c_str()), "restore reactor fixture search path");
}

static void test_d2_embedded_sound_reload()
{
	const std::string original_write_dir = PHYSFS_getWriteDir();
	const std::string fixture_dir = original_write_dir + "/embedded-sound-fixtures";
	require(PHYSFS_mkdir("embedded-sound-fixtures") && PHYSFS_mount(fixture_dir.c_str(), nullptr, 0) && PHYSFS_setWriteDir(fixture_dir.c_str()), "isolate embedded HAM sound fixtures");
	bytes ham;
	append_int(ham, 0x214d4148);
	append_int(ham, 2);
	append_int(ham, 0);                              // sound directory offset, filled after the definitions
	for (int i = 0; i < 12; ++i) append_int(ham, 0); // tables through gauges and object bitmaps
	append(ham, bytes(132));                         // player ship
	for (int i = 0; i < 4; ++i) append_int(ham, 0);  // cockpits, multiplayer bitmap, reactors, marker
	append_int(ham, -1);                             // exit models in the older HAM layout
	append_int(ham, -1);
	append(ham, bytes(MAX_BITMAP_FILES * 2));
	set_int(ham, 8, static_cast<int>(ham.size()));
	append_int(ham, 1);
	append(ham, { 'd', 'e', 'm', 'o', 0, 0, 0, 0 });
	append_int(ham, 4);
	append_int(ham, 4);
	append_int(ham, 0);
	append(ham, { 11, 22, 33, 44 });
	// The registered filename keeps this fixture independent of device reopen;
	// the original embedded-sample reader opens the demo HAM for its payload
	write_fixture("descent2.ham", ham);
	write_fixture("d2demo.ham", ham);
	Mission *saved_mission = Current_mission;
	Mission mission = {};
	mission.descent_version = 2;
	Current_mission = &mission;
	free_polygon_models();
	piggy_reset_asset_registry();
	for (int pass = 0; pass < 2; ++pass) {
		d1_in_d2_load_mission_assets();
		char name[] = "demo";
		require(Num_sound_files == 1 && piggy_find_sound(name) == 0, "fresh registries reload embedded HAM sound headers");
		require(GameSounds[0].data == SoundBits && SoundBits != nullptr, "mission loading resolves embedded sound offsets to owned sample memory");
		require(GameSounds[0].length == 4 && GameSounds[0].data[0] == 11 && GameSounds[0].data[3] == 44, "embedded HAM sound payload survives registry replacement");
		require(GameSounds[0].bits == 8 && GameSounds[0].freq == SAMPLE_RATE_11K, "embedded HAM sounds retain their original 11 kHz rate");
		require(piggy_sound_duration(0) == fixdiv(4, SAMPLE_RATE_11K), "embedded public-demo timing needs no retail sound bank");
		free_polygon_models();
		piggy_reset_asset_registry();
	}
	Current_mission = saved_mission;
	require(PHYSFS_delete("descent2.ham") && PHYSFS_delete("d2demo.ham"), "remove embedded sound fixture sources");
	const int saved_rate = GameArg.SndDigiSampleRate;
	const int saved_no_sound = GameArg.SndNoSound;
	GameArg.SndNoSound = 1;
	Piggy_hamfile_version = 3;
	bytes sound_bank;
	append_int(sound_bank, 0x444e5344);
	append_int(sound_bank, 1);
	append_int(sound_bank, 1);
	append(sound_bank, { 'r', 'a', 't', 'e', 0, 0, 0, 0 });
	append_int(sound_bank, 4);
	append_int(sound_bank, 4);
	append_int(sound_bank, 0);
	append(sound_bank, { 51, 62, 73, 84 });
	for (int available_rate : { SAMPLE_RATE_11K, SAMPLE_RATE_22K }) {
		const char *name = available_rate == SAMPLE_RATE_11K ? "descent2.s11" : "descent2.s22";
		write_fixture(name, sound_bank);
		for (int requested_rate : { SAMPLE_RATE_11K, SAMPLE_RATE_22K }) {
			GameArg.SndDigiSampleRate = requested_rate;
			require(read_sndfile(), "read selected or fallback ordinary D2 sound bank");
			piggy_read_sounds();
			require(Num_sound_files == 1 && GameSounds[0].bits == 8 && GameSounds[0].freq == available_rate &&
			            GameSounds[0].length == 4 && GameSounds[0].data[0] == 51 && GameSounds[0].data[3] == 84,
			        "ordinary D2 sound banks publish their actual source rate and original payload");
			piggy_reset_asset_registry();
		}
		require(PHYSFS_delete(name), "remove ordinary D2 sound rate fixture");
	}
	GameArg.SndDigiSampleRate = saved_rate;
	GameArg.SndNoSound = saved_no_sound;
	require(PHYSFS_setWriteDir(original_write_dir.c_str()) && PHYSFS_unmount(fixture_dir.c_str()), "restore embedded sound fixture search path");
}

static void test_death_sound_timing()
{
	digi_select_system(SDLAUDIO_SYSTEM);
	Mission mission = {};
	mission.descent_version = 2;
	Mission *saved_mission = Current_mission;
	Current_mission = &mission;
	const std::string original = PHYSFS_getWriteDir();
	const std::string directory = original + "/death-sound-timing";
	require(PHYSFS_mkdir("death-sound-timing") && PHYSFS_mount(directory.c_str(), nullptr, 0) && PHYSFS_setWriteDir(directory.c_str()), "isolate death sound banks");
	auto bank = [](int length) {
		bytes data;
		append_int(data, 0x444e5344);
		append_int(data, 1);
		append_int(data, 1);
		append(data, { 'd', 'e', 'a', 't', 'h', 0, 0, 0 });
		append_int(data, length);
		append_int(data, length);
		append_int(data, 0);
		append(data, bytes(length, 128));
		return data;
	};
	bytes ham;
	append_int(ham, 0x214d4148);
	append_int(ham, 3);
	for (int i = 0; i < 12; ++i) append_int(ham, 0);
	append(ham, bytes(132));
	for (int i = 0; i < 4; ++i) append_int(ham, 0);
	append(ham, bytes(MAX_BITMAP_FILES * 2));
	write_fixture("descent2.ham", ham);
	bytes mission_bank = { 'D', 'H', 'F' };
	bytes mission_name(13);
	std::memcpy(mission_name.data(), "descent2.s22", 12);
	append(mission_bank, mission_name);
	const bytes mission_pcm = bank(44100);
	append_int(mission_bank, static_cast<int>(mission_pcm.size()));
	append(mission_bank, mission_pcm);
	write_fixture("mission.hog", mission_bank);
	write_fixture("descent2.s22", bank(22051));
	write_fixture("descent2.s11", bank(33075));
	const auto arguments = GameArg;
	const ubyte logical = Sounds[52], alternate = AltSounds[52];
	GameArg.SndNoSound = 1;
	for (int rate : { 11025, 22050 })
		for (int lowmem : { 0, 1 }) {
			piggy_reset_asset_registry();
			Piggy_hamfile_version = 3;
			GameArg.SndDigiSampleRate = rate;
			GameArg.SysLowMem = lowmem;
			require(read_sndfile(), "read playback bank with no audio device");
			require(piggy_sound_duration(0) == fixdiv(22051, 22050), "canonical original high-memory timing ignores playback bank and lowmem");
			if (rate == 11025 && !lowmem) {
				const std::string mission = directory + "/mission.hog";
				const std::string playback_origin = PHYSFS_getRealDir("descent2.s11");
				require(PHYSFS_mount(mission.c_str(), nullptr, 0), "mount mission with only canonical22k bank");
				piggy_load_mission_data();
				require(playback_origin == PHYSFS_getRealDir("descent2.s11") && piggy_sound_duration(0) == 2 * F1_0, "normal mission load refreshes canonical timing despite unchanged playback origin");
				require(PHYSFS_unmount(mission.c_str()), "leave mission sound source");
				piggy_load_mission_data();
				require(piggy_sound_duration(0) == fixdiv(22051, 22050), "normal return restores canonical stock timing");
			}
			Sounds[52] = 0;
			AltSounds[52] = 255;
			init_test_corridor();
			GameTime64 = 10 * F1_0 + F1_0 / 2;
			FrameTime = 0;
			sbyte playing = 0;
			d_srand(1234);
			d_srand_fx(5678);
			do_robot_dying_frame(&Objects[0], 10 * F1_0, 2 * F1_0, &playing, 52, F1_0 / 4, F1_0);
			require(!playing, "death-roll cadence uses canonical identity even when lowmem omits playback");
			piggy_sound_duration_override(0, 44101, 22050);
			require(piggy_sound_duration(0) == fixdiv(44101, 22050), "authored odd-length overlay preserves original fixed-point rounding");
			piggy_sound_duration_override(0, -1, 0);
			require(piggy_sound_duration(0) == fixdiv(22051, 22050), "overlay reset restores canonical bank timing");
			piggy_sound_duration_override(0, 0, 22050);
			require(piggy_sound_duration(0) == 0 && piggy_sound_duration(-1) == F1_0 && piggy_sound_duration(Num_sound_files) == F1_0, "zero duration differs from missing metadata fallback");
		}
	auto ordered_bank = [](bool reversed, bool shorter) {
		bytes data;
		append_int(data, 0x444e5344);
		append_int(data, 1);
		append_int(data, shorter ? 1 : 2);
		int offset = 0;
		for (int slot = 0; slot < (shorter ? 1 : 2); ++slot) {
			const int identity = reversed ? 1 - slot : slot;
			bytes name(8);
			std::memcpy(name.data(), identity ? "deathB" : "deathA", 6);
			append(data, name);
			const int length = identity ? 22050 : 11025;
			append_int(data, length);
			append_int(data, length);
			append_int(data, offset);
			offset += length;
		}
		append(data, bytes(offset, 128));
		return data;
	};
	write_fixture("descent2.s22", ordered_bank(false, false));
	for (bool shorter : { false, true }) {
		write_fixture("descent2.s11", ordered_bank(true, shorter));
		for (int rate : { 11025, 22050 }) {
			GameArg.SndDigiSampleRate = rate;
			require(read_sndfile(), "load reordered or shorter playback bank");
			require(piggy_sound_duration(0) == F1_0 / 2 && piggy_sound_duration(1) == F1_0 &&
			            std::strcmp(piggy_sound_duration_name(0), "deathA") == 0 && std::strcmp(piggy_sound_duration_name(1), "deathB") == 0,
			        "canonical numeric HAM identity and count ignore playback order and missing slots");
		}
	}
	write_fixture("descent2.s11", bank(33075));
	for (int malformed : { 0, 1, 2 }) {
		bytes invalid = bank(1);
		set_int(invalid, malformed == 2 ? 28 : 20, malformed == 0 ? INT_MAX : malformed == 1 ? 22051
		                                                                                     : -1);
		write_fixture("descent2.s22", invalid);
		GameArg.SndDigiSampleRate = 11025;
		require(read_sndfile() && piggy_sound_duration(0) == F1_0, "invalid canonical metadata cannot overflow or read outside payload");
	}
	piggy_sound_duration_override(0, INT_MAX, 22050);
	require(piggy_sound_duration(0) == F1_0, "unrepresentable authored override keeps missing-duration fallback");
	piggy_reset_asset_registry();
	require(PHYSFS_delete("descent2.s22"), "remove unavailable retail22k bank");
	Piggy_hamfile_version = 3;
	GameArg.SndDigiSampleRate = 22050;
	require(read_sndfile() && piggy_sound_duration(0) == 3 * F1_0, "11k-only installations have deterministic header fallback");
	piggy_reset_asset_registry();
	require(piggy_sound_duration(0) == F1_0, "registry reset cannot retain old override timing");
	Sounds[52] = logical;
	AltSounds[52] = alternate;
	GameArg = arguments;
	Current_mission = saved_mission;
	require(PHYSFS_delete("descent2.s11") && PHYSFS_delete("descent2.ham") && PHYSFS_delete("mission.hog") && PHYSFS_setWriteDir(original.c_str()) && PHYSFS_unmount(directory.c_str()), "restore death sound fixture filesystem");
}

static void write_exit_bitmap(const char *name, int height)
{
	bytes pixels(64 * height);
	unsigned char palette[768] = {};
	grs_bitmap bitmap = {};
	gr_init_bitmap(&bitmap, BM_LINEAR, 0, 0, 64, height, 64, pixels.data());
	require(iff_write_bitmap(const_cast<char *>(name), &bitmap, palette) == IFF_NO_ERROR, "write exit bitmap");
}

static void make_robot_fixtures()
{
	bytes ham;
	append_int(ham, 0x214d4148); // HAM!
	append_int(ham, 3);
	for (int i = 0; i < 5; ++i) append_int(ham, 0); // textures, sounds, clips, effects, walls
	append_int(ham, 66);
	for (int i = 0; i < 66; ++i) append(ham, robot_record(0, F1_0, F1_0 / 16));
	for (int i = 0; i < 3; ++i) append_int(ham, 0); // joints, weapons, powerups
	append_int(ham, 166);
	for (int i = 0; i < 166; ++i) append(ham, model_record(F1_0));
	append(ham, bytes(166 * 2));
	for (int i = 0; i < 166 * 2; ++i) append_int(ham, -1);
	append_int(ham, 0);   // gauges
	append_int(ham, 422); // base object bitmaps and their pointers
	append(ham, bytes(422 * 4));
	append(ham, bytes(132));                        // player ship
	for (int i = 0; i < 2; ++i) append_int(ham, 0); // cockpits, multiplayer bitmap
	append_int(ham, 1);
	bytes reactor_record(200);
	set_int(reactor_record, 0, 90);
	append(ham, reactor_record);
	append_int(ham, 0);    // marker
	append(ham, bytes(2)); // bitmap translation
	write_fixture("descent2.ham", ham);

	bytes vham;
	append_int(vham, 0x5848414d); // MAKE_SIG('X', 'H', 'A', 'M') stored little-endian
	append_int(vham, 1);
	append_int(vham, 0); // weapons
	append_int(vham, 1);
	append(vham, robot_record(166, 2 * F1_0, F1_0 / 8));
	append_int(vham, 0); // joints
	append_int(vham, 1);
	append(vham, model_record(2 * F1_0));
	append(vham, bytes(2));
	append_int(vham, -1);
	append_int(vham, -1);
	append_int(vham, 0); // bitmaps
	append_int(vham, 0); // bitmap pointers
	write_fixture("testv.ham", vham);

	bytes hxm = hxm_header();
	append_int(hxm, 1);
	append_int(hxm, 66);
	append(hxm, robot_record(166, 7 * F1_0, F1_0 / 4));
	set_short(hxm, 16 + 298, -1); // unused joint-list offset from legacy editors
	append_int(hxm, 0);           // joints
	append_int(hxm, 1);
	append_int(hxm, 166);
	append(hxm, model_record(4 * F1_0));
	append(hxm, bytes(2));
	append_int(hxm, -1);
	append_int(hxm, -1);
	append_int(hxm, 0);
	append_int(hxm, 0);
	write_fixture("custom.HXM", hxm);

	bytes exit;
	append(exit, model_record(80 * F1_0));
	append(exit, model_record(90 * F1_0));
	append(exit, bytes(4));
	write_fixture("exit.ham", exit);
	for (const char *name : { "steel1.bbm", "rbot061.bbm", "rbot062.bbm", "rbot063.bbm" })
		write_exit_bitmap(name, 64);
}

static void test_robot_reload()
{
	make_robot_fixtures();
	const bytes main_ham = read_fixture("descent2.ham");
	const bytes extra_ham = read_fixture("testv.ham");
	const bytes replacement_hxm = read_fixture("custom.HXM");
	Mission mission = {};
	mission.filename = const_cast<char *>("testv");
	mission.enhanced = 2;
	mission.descent_version = 2;
	Current_mission = &mission;
	Num_bitmap_files = 1;
	require(d1_in_d2_load_mission_assets() != 0, "load synthetic mission HAM/V-HAM through the lifecycle facade");
	require(N_polygon_models == 167 && N_robot_types == 67, "extra mission tables loaded");
	std::memset(Objects, 0, sizeof(object) * 3);
	Highest_object_index = 2;
	Objects[0].type = OBJ_PLAYER;
	Objects[0].id = 3;
	Objects[1].type = OBJ_POWERUP;
	Objects[1].id = POW_ENERGY;
	Objects[2].type = OBJ_ROBOT;
	Objects[2].id = 66;
	Objects[2].render_type = RT_POLYOBJ;
	Objects[2].movement_type = MT_PHYSICS;
	Objects[2].lifeleft = 123;
	Objects[2].shields = 45 * F1_0;
	Gamesave_num_org_robots = 1;
	Gamesave_num_players = 4;
	Game_mode = GM_MULTI | GM_NETWORK | GM_MULTI_COOP;
	PowerupsInMine[POW_ENERGY] = 5;
	MaxPowerupsAllowed[POW_ENERGY] = 8;
	const object player_before = Objects[0], powerup_before = Objects[1];

	for (int pass = 0; pass < 3; ++pass) {
		load_level_robots_file("plain.rl2");
		require(Objects[2].size == 2 * F1_0 && Objects[2].rtype.pobj_info.model_num == 166, "base mission robot properties restored");
		require(Objects[2].mtype.phys_info.mass == 2 * F1_0, "base robot mass restored");
		load_level_robots_file("custom.rl2");
		require(Objects[2].size == 4 * F1_0 && Objects[2].mtype.phys_info.mass == 7 * F1_0 && Objects[2].mtype.phys_info.drag == F1_0 / 4, "HXM changes applied to existing objects");
		const jointpos *joint_list = &Robot_joints[0];
		require(Robot_info[66].anim_states[0][0].n_joints == 0 &&
		            Robot_info[66].anim_states[0][0].offset == 0 &&
		            robot_get_anim_state(&joint_list, 66, 0, 0) == 0 && joint_list == nullptr,
		        "empty HXM joint lists normalize unused offsets before runtime pointer formation");
		if (!pass) {
			const auto active_model = Polygon_models[166].model_data;
			const robot_info active_robot = Robot_info[66];
			const int active_models = N_polygon_models, active_robots = N_robot_types;
			const auto require_active = [&]() {
				require(N_polygon_models == active_models && N_robot_types == active_robots &&
				            Polygon_models[166].model_data == active_model &&
				            std::memcmp(&Robot_info[66], &active_robot, sizeof(active_robot)) == 0 &&
				            Robot_replacements_loaded,
				        "malformed D2 HAM/HXM data cannot alter active robot definitions");
			};
			std::vector<bytes> bad_hxm;
			bad_hxm.emplace_back(replacement_hxm.begin(), replacement_hxm.begin() + 7);
			for (auto mutation : { std::pair<size_t, int>{ 0, 0 }, { 8, -1 }, { 12, MAX_ROBOT_TYPES }, { 512, INT_MAX } }) {
				bad_hxm.push_back(replacement_hxm);
				set_int(bad_hxm.back(), mutation.first, mutation.second);
			}
			bad_hxm.push_back(replacement_hxm);
			set_short(bad_hxm.back(), 1242, 99);
			bad_hxm.push_back(replacement_hxm);
			set_short(bad_hxm.back(), 16 + 296, 1);
			for (const bytes &damaged : bad_hxm) {
				write_fixture("custom.HXM", damaged);
				char custom_level[] = "custom.rl2";
				load_robot_replacements(custom_level);
				require_active();
			}
			write_fixture("custom.HXM", replacement_hxm);
			std::vector<bytes> bad_extra;
			bad_extra.emplace_back(extra_ham.begin(), extra_ham.begin() + 7);
			for (auto mutation : { std::pair<size_t, int>{ 8, -1 }, { 508, INT_MAX } }) {
				bad_extra.push_back(extra_ham);
				set_int(bad_extra.back(), mutation.first, mutation.second);
			}
			bad_extra.push_back(extra_ham);
			set_short(bad_extra.back(), 1238, 99);
			for (const bytes &damaged : bad_extra) {
				write_fixture("testv.ham", damaged);
				bm_read_extra_robots("testv.ham", 2);
				require_active();
			}
			write_fixture("testv.ham", extra_ham);
			std::vector<bytes> bad_main;
			bad_main.emplace_back(main_ham.begin(), main_ham.begin() + 7);
			bad_main.push_back(main_ham);
			set_int(bad_main.back(), 8, INT_MAX);
			for (const bytes &damaged : bad_main) {
				write_fixture("descent2.ham", damaged);
				require(!read_hamfile(), "reject malformed main HAM recoverably");
				require_active();
			}
			write_fixture("descent2.ham", main_ham);
		}
		load_level_robots_file("plain.rl2");
		require(Objects[2].size == 2 * F1_0, "next level removes previous HXM");
		require(load_exit_models() == 1, "load actual exit assets");
		require(Polygon_models[166].rad == 80 * F1_0 && Robot_replacements_loaded, "exit replaced robot model and marked tables dirty");
		if (pass == 1)
			require(d1_in_d2_load_mission_assets() != 0, "reselect mission while the exit textures are still active");
		else
			reset_level_robots_file();
		require(N_polygon_models == 167 && Polygon_models[166].rad == 2 * F1_0, "HAM/V-HAM restored before initial verification");
		require(N_ObjBitmaps == 422, "exit bitmap cleanup preserves mission bitmap count");
	}
	exit_modelnum = -1; // Older HAM files can omit the exit model
	require(PHYSFS_delete("rbot063.bbm") != 0, "omit the last exit texture after five successful loads");
	require(load_exit_models() == 0 && Robot_replacements_loaded, "failed exit still marks discarded assets dirty");
	require(N_polygon_models == 166, "a missing exit model index preserves the base model registry");
	require(N_ObjBitmaps == 422 && !GameBitmaps[Num_bitmap_files].bm_data,
	        "a partial exit load releases its extra bitmaps and preserves the mission count");
	write_exit_bitmap("rbot063.bbm", 32);
	require(!load_exit_models(), "skip the optional exit sequence if an image has the wrong size");
	require(N_ObjBitmaps == 422 && !GameBitmaps[Num_bitmap_files + 5].bm_data,
	        "release the rejected exit image as well as the preceding textures");
	load_level_robots_file("plain.rl2");
	require(Objects[2].size == 2 * F1_0 && Polygon_models[166].model_data, "recover after failed exit load");
	require(Gamesave_num_org_robots == 1 && Gamesave_num_players == 4, "refresh preserves counts");
	require(std::memcmp(&player_before, &Objects[0], sizeof(object)) == 0 && std::memcmp(&powerup_before, &Objects[1], sizeof(object)) == 0, "refresh preserves players and powerups");
	require(PowerupsInMine[POW_ENERGY] == 5 && MaxPowerupsAllowed[POW_ENERGY] == 8, "refresh preserves network accounting");
	require(Objects[2].lifeleft == 123 && Objects[2].shields == 45 * F1_0, "refresh preserves robot runtime state");
	Current_mission = nullptr;
	free_polygon_models();
	require(N_polygon_models == 0, "releasing polygon models empties the registry before the next asset load");
	bm_free_extra_objbitmaps();
}
#else
static void test_hx1()
{
	const auto original_model_data = Polygon_models[0].model_data;
	const bytes definitions = d1_custom_definition_fixture();
	bytes data = hxm_header();
	append_int(data, 0); // robots
	append_int(data, 0); // joints
	append_int(data, 1);
	append_int(data, 0);
	append(data, model_record(7 * F1_0));
	append(data, bytes(2));
	append_int(data, 12);
	append_int(data, 13);
	append_int(data, 1); // trailing bitmap proves the reader stayed aligned
	append_int(data, 0);
	append(data, { 17, 0 });
	write_fixture("custom.hx1", data);
	char name[] = "custom.hx1";
	load_hxm(name);
	require(Polygon_models[0].rad == 7 * F1_0 && Polygon_models[0].model_data_size == 2, "HX1 disk model decoded independent of host ABI");
	require(Dying_modelnums[0] == 12 && Dead_modelnums[0] == 13 && ObjBitmaps[0].index == 17, "HX1 trailing records aligned");
	write_fixture("custom.hx1", definitions);
	load_hxm(name);
	require(Robot_info[0].mass == 7 * F1_0 && Robot_info[0].drag == F1_0 / 4 && Robot_info[0].weapon_type == 0 && Robot_info[0].n_guns == 1 &&
	            Robot_info[0].anim_states[0][0].n_joints == 1 && Robot_joints[0].angles.p == 100 && Robot_joints[0].angles.b == 200 && Robot_joints[0].angles.h == 300,
	        "native D1 agrees with the imported HX1 robot/joint fixture");
	require(Polygon_models[0].rad == 7 * F1_0 && Dying_modelnums[0] == 1 && Dead_modelnums[0] == 2 && ObjBitmaps[0].index == 1,
	        "native D1 agrees with imported HX1 model/wreck/bitmap definitions");
	const hashtable previous_bitmaps = AllBitmapsNames, previous_sounds = AllDigiSndNames;
	const grs_bitmap previous_bitmap = GameBitmaps[1];
	const digi_sound previous_sound = GameSounds[0];
	const int previous_offset = GameBitmapOffset[1];
	hashtable_init(&AllBitmapsNames, 8);
	hashtable_init(&AllDigiSndNames, 8);
	char bitmap_name[] = "source", sound_name[] = "sound";
	hashtable_insert(&AllBitmapsNames, bitmap_name, 1);
	hashtable_insert(&AllDigiSndNames, sound_name, 0);
	ubyte pixels[] = { 1, 2, 3, 4 }, samples[] = { 5, 6, 7, 8 };
	gr_init_bitmap(&GameBitmaps[1], BM_LINEAR, 0, 0, 2, 2, 2, pixels);
	GameBitmapOffset[1] = 0;
	GameSounds[0].data = samples;
	GameSounds[0].length = 4;
	const bytes pg1 = d1_custom_dpog_fixture(), dtx = d1_custom_dtx_fixture();
	write_fixture("custom.pg1", pg1);
	write_fixture("custom.dtx", dtx);
	char level[] = "custom.rdl";
	load_custom_data(level);
	require(GameBitmaps[1].bm_data[0] == 21 && GameBitmaps[1].bm_data[3] == 24 && GameSounds[0].length == 3 &&
	            GameSounds[0].data[0] == 31 && GameSounds[0].data[2] == 33,
	        "native D1 agrees on DTX-over-PG1 precedence, original pixels and source samples");
	const auto active_pixels = GameBitmaps[1].bm_data;
	const auto active_samples = GameSounds[0].data;
	const auto active_model = Polygon_models[0].model_data;
	const robot_info active_robot = Robot_info[0];
	const jointpos active_joint = Robot_joints[0];
	const bitmap_index active_object_bitmap = ObjBitmaps[0];
	const auto require_active = [&]() {
		require(GameBitmaps[1].bm_data == active_pixels && GameSounds[0].data == active_samples &&
		            Polygon_models[0].model_data == active_model &&
		            std::memcmp(&Robot_info[0], &active_robot, sizeof(active_robot)) == 0 &&
		            std::memcmp(&Robot_joints[0], &active_joint, sizeof(active_joint)) == 0 &&
		            ObjBitmaps[0].index == active_object_bitmap.index,
		        "malformed native D1 custom data cannot alter active replacements");
	};
	std::vector<bytes> bad_hx1;
	for (size_t end : { 7u, 15u, 499u, 1259u })
		bad_hx1.emplace_back(definitions.begin(), definitions.begin() + end);
	for (auto mutation : { std::pair<size_t, int>{ 4, 2 }, { 8, INT_MAX }, { 12, MAX_ROBOT_TYPES }, { 524, INT_MAX }, { 1268, MAX_OBJ_BITMAPS } }) {
		bad_hx1.push_back(definitions);
		set_int(bad_hx1.back(), mutation.first, mutation.second);
	}
	bad_hx1.push_back(definitions);
	set_short(bad_hx1.back(), 1254, 99);
	bad_hx1.push_back(definitions);
	bad_hx1.back().push_back(0);
	for (const bytes &damaged : bad_hx1) {
		write_fixture("custom.hx1", damaged);
		load_custom_data(level);
		require_active();
	}
	write_fixture("custom.hx1", definitions);
	for (const char *file : { "custom.pg1", "custom.dtx" }) {
		const bytes &source = std::strcmp(file, "custom.pg1") == 0 ? pg1 : dtx;
		std::vector<bytes> damaged_files;
		damaged_files.emplace_back(source.begin(), source.begin() + 7);
		damaged_files.emplace_back(source.begin(), source.end() - 1);
		damaged_files.push_back(source);
		if (source == pg1) {
			set_int(damaged_files.back(), 8, INT_MAX);
			damaged_files.push_back(source);
			set_short(damaged_files.back(), 12, MAX_BITMAP_FILES);
			damaged_files.push_back(source);
			set_int(damaged_files.back(), 28, -1);
			damaged_files.push_back(source);
			damaged_files.back()[26] = BM_FLAG_RLE;
			set_int(damaged_files.back(), 32, 4);
		} else {
			set_int(damaged_files.back(), 33, INT_MAX);
			damaged_files.push_back(source);
			set_int(damaged_files.back(), 21, -1);
		}
		for (const bytes &damaged : damaged_files) {
			write_fixture(file, damaged);
			load_custom_data(level);
			require_active();
		}
		write_fixture(file, source);
	}
	custom_remove();
	require(GameBitmaps[1].bm_data == pixels && GameSounds[0].data == samples, "native custom cleanup restores original resources");
	GameBitmaps[1] = previous_bitmap;
	GameSounds[0] = previous_sound;
	GameBitmapOffset[1] = previous_offset;
	hashtable_free(&AllBitmapsNames);
	hashtable_free(&AllDigiSndNames);
	AllBitmapsNames = previous_bitmaps;
	AllDigiSndNames = previous_sounds;
	require(PHYSFS_delete("custom.pg1") && PHYSFS_delete("custom.dtx") && PHYSFS_delete("custom.hx1"),
	        "remove native custom fixtures");
	require(Polygon_models[0].model_data == original_model_data, "native custom cleanup restores the original model");
}
#endif

#ifndef DXX_BUILD_DESCENT_II
// Serialize a real source robot/model into the supported HX1 disk layout
// Only the native process writes these files; the imported process uses them
static void write_checkpoint_custom_assets(int robot_id, int bitmap_id, const std::string &stem)
{
	const robot_info &robot = Robot_info[robot_id];
	const polymodel &model = Polygon_models[robot.model_num];
	const auto vector = [](bytes &data, size_t at, const vms_vector &v) {
		set_int(data, at, v.x);
		set_int(data, at + 4, v.y);
		set_int(data, at + 8, v.z);
	};
	bytes record(480);
	set_int(record, 0, robot.model_num);
	for (int gun = 0; gun < MAX_GUNS; ++gun) {
		vector(record, 4 + gun * 12, robot.gun_points[gun]);
		record[100 + gun] = robot.gun_submodels[gun];
	}
	set_short(record, 108, robot.exp1_vclip_num);
	set_short(record, 110, robot.exp1_sound_num);
	set_short(record, 112, robot.exp2_vclip_num);
	set_short(record, 114, robot.exp2_sound_num);
	record[116] = static_cast<ubyte>(robot.weapon_type);
	record[118] = static_cast<ubyte>(robot.n_guns);
	record[119] = robot.contains_id;
	record[120] = robot.contains_count;
	record[121] = robot.contains_prob;
	record[122] = robot.contains_type;
	set_short(record, 124, robot.score_value);
	set_int(record, 128, robot.lighting);
	set_int(record, 132, 83 * F1_0);
	set_int(record, 136, 7 * F1_0);
	set_int(record, 140, F1_0 / 4);
	for (int difficulty = 0; difficulty < NDL; ++difficulty) {
		set_int(record, 144 + difficulty * 4, robot.field_of_view[difficulty]);
		set_int(record, 164 + difficulty * 4, robot.firing_wait[difficulty]);
		set_int(record, 204 + difficulty * 4, robot.turn_time[difficulty]);
		set_int(record, 224 + difficulty * 4, robot.max_speed[difficulty]);
		set_int(record, 244 + difficulty * 4, robot.circle_distance[difficulty]);
		record[264 + difficulty] = robot.rapidfire_count[difficulty];
		record[269 + difficulty] = robot.evade_speed[difficulty];
	}
	record[274] = robot.cloak_type;
	record[275] = robot.attack_type;
	record[276] = robot.see_sound;
	record[277] = robot.attack_sound;
	record[278] = robot.claw_sound;
	record[280] = robot.boss_flag;
	for (int gun = 0; gun <= MAX_GUNS; ++gun)
		for (int state = 0; state < N_ANIM_STATES; ++state) {
			const size_t at = 296 + (gun * N_ANIM_STATES + state) * 4;
			set_short(record, at, robot.anim_states[gun][state].n_joints);
			set_short(record, at + 2, robot.anim_states[gun][state].offset);
		}
	set_int(record, 476, 0xabcd);
	bytes data = hxm_header();
	append_int(data, 1);
	append_int(data, robot_id);
	append(data, record);
	append_int(data, 1);
	append_int(data, 0);
	bytes joint(8);
	set_short(joint, 0, Robot_joints[0].jointnum);
	set_short(joint, 2, 123);
	set_short(joint, 4, 234);
	set_short(joint, 6, 345);
	append(data, joint);
	append_int(data, 1);
	append_int(data, robot.model_num);
	record = bytes(734);
	set_int(record, 0, model.n_models);
	set_int(record, 4, model.model_data_size);
	for (int sub = 0; sub < MAX_SUBMODELS; ++sub) {
		set_int(record, 12 + sub * 4, model.submodel_ptrs[sub]);
		vector(record, 52 + sub * 12, model.submodel_offsets[sub]);
		vector(record, 172 + sub * 12, model.submodel_norms[sub]);
		vector(record, 292 + sub * 12, model.submodel_pnts[sub]);
		set_int(record, 412 + sub * 4, model.submodel_rads[sub]);
		record[452 + sub] = model.submodel_parents[sub];
		vector(record, 462 + sub * 12, model.submodel_mins[sub]);
		vector(record, 582 + sub * 12, model.submodel_maxs[sub]);
	}
	vector(record, 702, model.mins);
	vector(record, 714, model.maxs);
	set_int(record, 726, model.rad + F1_0);
	record[730] = model.n_textures;
	set_short(record, 731, model.first_texture);
	record[733] = model.simpler_model;
	append(data, record);
	append(data, bytes(model.model_data, model.model_data + model.model_data_size));
	append_int(data, Dying_modelnums[robot.model_num]);
	append_int(data, Dead_modelnums[robot.model_num]);
	append_int(data, 1);
	append_int(data, 0);
	append(data, { static_cast<ubyte>(bitmap_id), static_cast<ubyte>(bitmap_id >> 8) });
	write_fixture((stem + ".hx1").c_str(), data);
	data = d1_custom_dpog_fixture();
	set_short(data, 12, bitmap_id);
	const int width = GameBitmaps[bitmap_id].bm_w, height = GameBitmaps[bitmap_id].bm_h;
	data[23] = static_cast<ubyte>(width);
	data[24] = static_cast<ubyte>(height);
	data[25] = static_cast<ubyte>((width >> 8) | ((height >> 8) << 4));
	data.resize(32 + width * height);
	for (size_t i = 32; i < data.size(); ++i) data[i] = static_cast<ubyte>(9 + (i - 32) % 4);
	write_fixture((stem + ".pg1").c_str(), data);
	data.clear();
	append_int(data, 0);
	append_int(data, 1);
	record = bytes(20);
	bool found = false;
	for (int i = 0; i < AllDigiSndNames.size; ++i)
		if (AllDigiSndNames.key[i] && AllDigiSndNames.value[i] == 0) {
			std::memcpy(record.data(), AllDigiSndNames.key[i], std::min<size_t>(8, std::strlen(AllDigiSndNames.key[i])));
			found = true;
			break;
		}
	require(found, "resolve the original checkpoint sample name");
	set_int(record, 8, 3);
	set_int(record, 12, 3);
	append(data, record);
	append(data, { 31, 32, 33 });
	write_fixture((stem + ".dtx").c_str(), data);
}
#endif

// Use real native save/restore and the public import adapter, including a second
// checkpoint taken during the route. The runner provides an isolated write dir
static nlohmann::json checkpoint_dynamic_state()
{
	using nlohmann::json;
	const auto vector = [](const vms_vector &v) { return json::array({ v.x, v.y, v.z }); };
	json result = { { "reactor_death_silence", controlcen_death_silence }, { "stuck_count", Num_stuck_objects }, { "stuck", json::array() }, { "effects", json::array() }, { "morphs", json::array() } };
	result["boss_hit"] = boss_hit_state();
	result["boss_dying_sound_playing"] = Boss_dying_sound_playing;
	// Ordinary saves restore at zero; compare each deadline relative to its epoch
	result["cadence_clock_deltas"] = { game_get_fusion_next_sound_time() - GameTime64,
		                               fuelcen_get_last_sound_time() - GameTime64,
		                               collide_get_collision_delay_last_play_time() - GameTime64 };
	result["triggers"] = snapshot_native_triggers();
	result["ai_saved_storage"] = json::array();
	result["ai_path_indices"] = json::array();
	for (int i = 0; i < classic_object_capacity; ++i) {
		const auto &obj = Objects[i];
#ifdef DXX_BUILD_DESCENT_II
		const auto &local = Ai_local_info[i].d1_saved;
		const auto &state = obj.ctype.ai_info.d1_saved;
#else
		const auto &local = Ai_local_info[i];
		const auto &state = obj.ctype.ai_info;
#endif
		json row = { { "last_see_time", local.last_see_time }, { "last_attack_time", local.last_attack_time }, { "wait_time", local.wait_time } };
		if (obj.type != OBJ_NONE && (obj.control_type == CT_AI || obj.control_type == CT_MORPH)) {
			result["ai_path_indices"].push_back({ i, static_cast<int>(obj.ctype.ai_info.cur_path_index) });
			row["follow_path_start_seg"] = static_cast<int>(state.follow_path_start_seg);
			row["follow_path_end_seg"] = static_cast<int>(state.follow_path_end_seg);
		}
		result["ai_saved_storage"].push_back(std::move(row));
	}
	result["automap_visited"] = std::vector<ubyte>(Automap_visited, Automap_visited + Highest_segment_index + 1);
	const auto *secrets = secret_area_get_state();
	result["secrets"] = json::array();
	for (int i = 0; i < secret_area_total(secrets); ++i)
		result["secrets"].push_back({ secrets->secrets[i].identity, secrets->found[i] });
	for (int i = 0; i < MAX_STUCK_OBJECTS; ++i) {
		const auto &stuck = Stuck_objects[i];
		if (stuck.wallnum != -1) result["stuck"].push_back({ i, stuck.objnum, stuck.wallnum, stuck.signature });
	}
	for (int i = 0; i < Num_effects; ++i) {
		const auto &effect = Effects[i];
		result["effects"].push_back({ i, effect.time_left, effect.frame_count, effect.flags & (EF_ONE_SHOT | EF_STOPPED),
		                              effect.segnum, effect.sidenum, effect.dest_bm_num,
		                              effect.changing_wall_texture >= 0 ? Textures[effect.changing_wall_texture].index : -1,
		                              effect.changing_object_texture >= 0 ? ObjBitmaps[effect.changing_object_texture].index : -1 });
	}
	for (int i = 0; i < MAX_MORPH_OBJECTS; ++i) {
		const auto &morph = morph_objects[i];
		if (!morph.obj || morph.obj->signature != morph.Morph_sig || morph.obj->type == OBJ_NONE) continue;
		const auto &physics = morph.morph_save_phys_info;
		json saved = { { "object", morph.obj - Objects }, { "signature", morph.Morph_sig }, { "active", std::vector<int>(morph.submodel_active, morph.submodel_active + MAX_SUBMODELS) }, { "counts", std::vector<int>(morph.n_morphing_points, morph.n_morphing_points + MAX_SUBMODELS) }, { "starts", std::vector<int>(morph.submodel_startpoints, morph.submodel_startpoints + MAX_SUBMODELS) }, { "submodels", morph.n_submodels_active }, { "control", morph.morph_save_control_type }, { "movement", morph.morph_save_movement_type }, { "physics", { vector(physics.velocity), vector(physics.thrust), vector(physics.rotvel), vector(physics.rotthrust), physics.mass, physics.drag, physics.brakes, physics.turnroll, physics.flags } }, { "behavior", morph.obj->ctype.ai_info.behavior }, { "ai_flags", std::vector<sbyte>(morph.obj->ctype.ai_info.flags, morph.obj->ctype.ai_info.flags + MAX_AI_FLAGS) }, { "points", json::array() } };
		for (int point = 0; point < MAX_VECS; ++point)
			saved["points"].push_back({ vector(morph.morph_vecs[point]), vector(morph.morph_deltas[point]), morph.morph_times[point] });
		result["morphs"].push_back(std::move(saved));
	}
	return result;
}

#include "save_endian_fixture.hpp"

static bytes read_save_fixture(const std::string &filename)
{
	PHYSFS_file *file = PHYSFS_openRead(filename.c_str());
	require(file && PHYSFS_fileLength(file) > 0, "open complete save fixture");
	bytes data(static_cast<size_t>(PHYSFS_fileLength(file)));
	require(PHYSFS_readBytes(file, data.data(), data.size()) == static_cast<PHYSFS_sint64>(data.size()) && PHYSFS_close(file),
	        "read complete save fixture");
	return data;
}

static nlohmann::json saved_world_snapshot(const std::string &stem)
{
	using nlohmann::json;
	const std::string path = stem + ".jsonl";
	char error[256] = {};
	require(input_demo_state_trace_start(path.c_str(), "replay", "endian-fixture", "descent", Current_level_num, 0,
	                                     "save_checkpoint", 5, error, sizeof(error)),
	        "open complete restored-world observation");
	require(input_demo_world_trace_write(0, "restored", error, sizeof(error)), "observe the complete restored world");
	input_demo_state_trace_stop();
	const auto data = read_save_fixture(path);
	std::istringstream stream(std::string(data.begin(), data.end()));
	std::string line;
	json world;
	while (std::getline(stream, line)) {
		const json row = json::parse(line);
		if (row["type"] == "world_boundary") world = row["state"];
	}
	require(!world.empty() && Endlevel_sequence == 0, "save observation contains the complete playable world");
	// Save admission excludes flyout animation; its cosmetic history is irrelevant
	world.erase("endlevel");
	world["objects"] = json::array();
	for (int i = 0; i <= Highest_object_index; ++i)
		world["objects"].push_back(json(input_demo_object_trace_snapshot(Objects[i], i)));
	unsigned seed;
	require(d_rand_get_state(&seed), "observe restored simulation RNG state");
	world["simulation_seed"] = seed;
	return world;
}

static void test_complete_save_endian(char *filename, const std::string &stem)
{
	const bytes original = read_save_fixture(filename);
	const bytes opposite = save_endian_fixture(original).convert();
	require(save_endian_fixture(opposite).convert() == original, "independent endian layout converts every save byte reversibly");
	std::string converted = stem + ".sav";
	write_fixture((stem + "-source.sav").c_str(), original);
	write_fixture(converted.c_str(), opposite);
	const auto expected = saved_world_snapshot(stem + "-native");
#ifdef DXX_BUILD_DESCENT_II
	require(state_restore_all_sub(&converted[0], 0), "restore complete opposite-endian save through the ordinary D2 reader");
#else
	require(state_restore_all_sub(&converted[0]), "restore complete opposite-endian save through the ordinary D1 reader");
#endif
	const auto actual = saved_world_snapshot(stem + "-opposite");
	const auto differences = nlohmann::json::diff(expected, actual);
	const std::string report = differences.dump(2) + "\n";
	write_fixture((stem + "-differences.json").c_str(), bytes(report.begin(), report.end()));
	if (!differences.empty()) std::fprintf(stderr, "Complete endian restore %s: %s\n", stem.c_str(), differences.front().dump().c_str());
	require(differences.empty(), "complete opposite-endian restore retains the observed world, objects and SIM seed");
	std::printf("Complete opposite-endian save passed: %s\n", stem.c_str());
}

#ifdef DXX_BUILD_DESCENT_II
static void test_native_ai_object_encoding()
{
	static_assert(sizeof(ai_static_rw) == 30 && sizeof(d1_ai_static_rw) == 30 && sizeof(object_rw) == 264,
	              "AI encoding does not enlarge saved or network object records");
	Mission mission = {};
	Mission *previous_mission = Current_mission;
	Current_mission = &mission;
	const int previous_count = N_robot_types;
	const auto previous_robot = Robot_info[0];
	N_robot_types = 1;
	for (const int profile : { 2, 1, 3, 2 }) {
		mission.descent_version = profile == 2 ? 2 : 1;
		Robot_info[0].companion = profile == 3;
		const bool native = profile == 1;
		for (const int control : { CT_AI, CT_MORPH }) {
			for (const int index : { SHRT_MIN, -129, -128, -1, 0, 127, 128, 255, 256, SHRT_MAX }) {
				object source = {};
				source.type = OBJ_ROBOT;
				source.control_type = static_cast<ubyte>(control);
				auto &ai = source.ctype.ai_info;
				ai.behavior = AIB_STATION;
				for (int i = 0; i < MAX_AI_FLAGS; ++i) ai.flags[i] = static_cast<sbyte>(i - 5);
				ai.hide_segment = -123;
				ai.hide_index = 345;
				ai.path_length = 400;
				ai.cur_path_index = static_cast<short>(native ? index : static_cast<sbyte>(index));
				ai.d1_saved.follow_path_start_seg = -1234;
				ai.d1_saved.follow_path_end_seg = 2345;
				ai.danger_laser_signature = 0x12345678;
				ai.danger_laser_num = -234;
				ai.dying_sound_playing = native ? 0 : 1;
				ai.dying_start_time = native ? 0 : GameTime64 - F1_0;
				for (const bool savegame : { false, true }) {
					object_rw encoded = {};
					if (savegame) state_object_to_object_rw(&source, &encoded);
					else multi_object_to_object_rw(&source, &encoded);
					bytes expected;
					expected.push_back(ai.behavior);
					for (int i = 0; i < MAX_AI_FLAGS; ++i)
						expected.push_back(static_cast<ubyte>(savegame && i == 8 ? -1 : savegame && i == 9 ? 0
						                                                                                   : ai.flags[i]));
					for (const short value : { ai.hide_segment, ai.hide_index, ai.path_length }) {
						expected.push_back(static_cast<ubyte>(value));
						expected.push_back(static_cast<ubyte>(value >> 8));
					}
					if (native) {
						for (const short value : { ai.cur_path_index, ai.d1_saved.follow_path_start_seg, ai.d1_saved.follow_path_end_seg }) {
							expected.push_back(static_cast<ubyte>(value));
							expected.push_back(static_cast<ubyte>(value >> 8));
						}
						append_int(expected, ai.danger_laser_signature);
						expected.push_back(static_cast<ubyte>(ai.danger_laser_num));
						expected.push_back(static_cast<ubyte>(ai.danger_laser_num >> 8));
					} else {
						expected.push_back(static_cast<ubyte>(ai.cur_path_index));
						expected.push_back(ai.dying_sound_playing);
						expected.push_back(static_cast<ubyte>(ai.danger_laser_num));
						expected.push_back(static_cast<ubyte>(ai.danger_laser_num >> 8));
						append_int(expected, ai.danger_laser_signature);
						append_int(expected, -F1_0);
					}
					require(expected.size() == 30 && !std::memcmp(&encoded.ctype, expected.data(), 30),
					        "actual save/network conversion uses the exact declared native or D2 byte layout");
					const object_rw original = encoded;
					object_rw_swap(&encoded, 1, 1);
					if (native) {
						for (int offset : { 12, 14, 16, 18, 20, 22, 28 }) std::reverse(expected.begin() + offset, expected.begin() + offset + 2);
						std::reverse(expected.begin() + 24, expected.begin() + 28);
						require(!std::memcmp(&encoded.ctype, expected.data(), 30), "opposite-endian native AI bytes follow the original short/int boundaries");
					}
					object_rw_swap(&encoded, 1, 1);
					require(!std::memcmp(&original, &encoded, sizeof(encoded)), "object endian conversion reverses without losing any bytes");
					object restored = {};
					if (savegame) state_object_rw_to_object(&encoded, &restored, 1);
					else multi_object_rw_to_object(&encoded, &restored);
					const auto &actual = restored.ctype.ai_info;
					require(actual.cur_path_index == ai.cur_path_index && actual.danger_laser_num == ai.danger_laser_num &&
					            actual.danger_laser_signature == ai.danger_laser_signature &&
					            actual.dying_sound_playing == ai.dying_sound_playing,
					        "AI save/network decoding preserves index, danger references and engine-only sound state");
					if (native) require(actual.d1_saved.follow_path_start_seg == -1234 && actual.d1_saved.follow_path_end_seg == 2345 && actual.dying_start_time == 0,
						                "native object transfer retains both original follow fields without D2 death state");
					if (savegame) {
						const auto candidate_robot = Robot_info[0];
						const d2_object_decode_context context{ GameTime64, mission.descent_version == 1, 0, &candidate_robot, 1, Reactors, MAX_REACTORS };
						const auto epoch = GameTime64;
						const int live_profile = mission.descent_version;
						mission.descent_version = live_profile == 1 ? 2 : 1;
						Robot_info[0].companion = !candidate_robot.companion;
						GameTime64 += 1234;
						const auto sim = d_rand_get_call_count(), fx = d_rand_get_stream_call_count(D_RNG_FX);
						object_rw staged_wire = original;
						object staged = {};
						require(object_rw_swap_for_context(&staged_wire, 1, 1, &context) &&
						            object_rw_swap_for_context(&staged_wire, 1, 1, &context) &&
						            !std::memcmp(&staged_wire, &original, sizeof(original)) &&
						            state_decode_object(&staged_wire, &staged, 1, &context) &&
						            !std::memcmp(&staged, &restored, sizeof(staged)),
						        "candidate AI save decoding and endian layout use bound definitions and epoch rather than the live mission");
						require(GameTime64 == epoch + 1234 && mission.descent_version != live_profile &&
						            Robot_info[0].companion != candidate_robot.companion &&
						            d_rand_get_call_count() == sim && d_rand_get_stream_call_count(D_RNG_FX) == fx,
						        "candidate decoding leaves the different live profile, clock, definitions and RNG untouched");
						for (const int byte_order : { 0, 1 }) {
							object_rw file_wire = original;
							require(object_rw_swap_for_context(&file_wire, byte_order, 1, &context), "prepare native candidate file bytes");
							const auto *data = reinterpret_cast<const ubyte *>(&file_wire);
							write_fixture("candidate-object.bin", bytes(data, data + sizeof(file_wire)));
							PHYSFS_file *handle = PHYSFSX_openReadBuffered("candidate-object.bin");
							REWIND_PHYSFS_FILE(reader, handle);
							object read = {};
							require(handle && state_read_object(reader, byte_order, 1, &context, &read) &&
							            PHYSFS_tell(handle) == sizeof(file_wire) && PHYSFS_close(handle) &&
							            !std::memcmp(&read, &restored, sizeof(read)),
							        "the native file owner decodes either byte order using retained candidate bindings");
							if (native && control == CT_AI && index == 0) {
								for (const size_t cut : { size_t(0), size_t(1), offsetof(object_rw, ctype) + 1, sizeof(file_wire) - 1 }) {
									write_fixture("candidate-object-short.bin", bytes(data, data + cut));
									handle = PHYSFSX_openReadBuffered("candidate-object-short.bin");
									REWIND_PHYSFS_FILE(short_reader, handle);
									const auto before = read;
									require(handle && !state_read_object(short_reader, byte_order, 1, &context, &read) &&
									            PHYSFS_tell(handle) == 0 && PHYSFS_close(handle) &&
									            !std::memcmp(&read, &before, sizeof(read)),
									        "short native objects reject before decoding and preserve output and cursor");
								}
							}
						}
						GameTime64 = epoch;
						mission.descent_version = live_profile;
						Robot_info[0] = candidate_robot;
					}
				}
			}
		}
	}
	Robot_info[0] = previous_robot;
	N_robot_types = previous_count;
	Current_mission = previous_mission;
}

static void test_candidate_object_player_decoding()
{
	const auto live_time = GameTime64;
	const auto sim = d_rand_get_call_count(), fx = d_rand_get_stream_call_count(D_RNG_FX);
	const fix64 candidate_epoch = live_time == 3 * F1_0 + 1234 ? 3 * F1_0 + 1235 : 3 * F1_0 + 1234;
	d2_object_decode_context context{ candidate_epoch, 0, 0, nullptr, 0, nullptr, 0 };
	for (const int delta : { INT_MIN, -F1_0, -int(context.epoch), 0, 1234, INT_MAX }) {
		for (const int control : { CT_WEAPON, CT_POWERUP, CT_AI }) {
			for (const int xl : { 0, 1 }) {
				context.xl = xl;
				object_rw saved = {};
				saved.type = control == CT_WEAPON ? OBJ_WEAPON : control == CT_POWERUP ? OBJ_POWERUP
				                                                                       : OBJ_ROBOT;
				saved.control_type = static_cast<ubyte>(control);
				if (control == CT_WEAPON) {
					saved.ctype.laser_info.creation_time = delta;
					saved.ctype.laser_info.last_hitobj = 17;
				} else if (control == CT_POWERUP) saved.ctype.powerup_info.creation_time = delta;
				else saved.ctype.ai_info.dying_start_time = delta;
				const auto original = saved;
				object decoded = {};
				require(state_decode_object(&saved, &decoded, 0, &context) && !std::memcmp(&saved, &original, sizeof(saved)),
				        "pure native object codec preserves its input bytes");
				const fix64 time = context.epoch + delta;
				if (control == CT_WEAPON) require(decoded.ctype.laser_info.creation_time == time &&
					                                  decoded.ctype.laser_info.hitobj_list[17] == (xl ? 0 : 1),
					                              "candidate weapon birth and classic hit history use the explicit clock/XL profile");
				else if (control == CT_POWERUP) require(decoded.ctype.powerup_info.creation_time == time,
					                                    "candidate pickup birth uses its epoch");
				else require(decoded.ctype.ai_info.dying_start_time == (delta ? time ? time : -1 : 0),
					         "candidate AI death clock preserves inactive and rebased-zero sentinels");
			}
		}
		player_rw saved = {};
		saved.cloak_time = delta;
		saved.invulnerable_time = INT_MAX;
		saved.energy = i2f(91);
		saved.shields = i2f(73);
		const auto original = saved;
		player decoded;
		require(state_decode_player(&saved, &decoded, context.epoch) && decoded.cloak_time == context.epoch + delta &&
		            decoded.invulnerable_time == context.epoch + INT_MAX && decoded.energy == saved.energy &&
		            decoded.shields == saved.shields && !std::memcmp(&saved, &original, sizeof(saved)),
		        "candidate player decoding retains resources and binds both signed32 offsets to its epoch");
		const auto before = decoded;
		for (const auto bad_epoch : { INT64_MIN, INT64_MAX })
			require(!state_decode_player(&saved, &decoded, bad_epoch) && !std::memcmp(&decoded, &before, sizeof(decoded)),
			        "invalid player epoch rejects before touching the candidate output");
		for (const int byte_order : { 0, 1 }) {
			player_rw wire = saved;
			player_rw_swap(&wire, byte_order);
			const auto *data = reinterpret_cast<const ubyte *>(&wire);
			write_fixture("candidate-player.bin", bytes(data, data + sizeof(wire)));
			PHYSFS_file *handle = PHYSFSX_openReadBuffered("candidate-player.bin");
			REWIND_PHYSFS_FILE(reader, handle);
			player read;
			require(handle && state_read_player(reader, byte_order, candidate_epoch, &read) &&
			            PHYSFS_tell(handle) == sizeof(wire) && PHYSFS_close(handle) &&
			            !std::memcmp(&read, &decoded, sizeof(read)),
			        "the native player file owner uses the same explicit epoch in either byte order");
			for (const size_t cut : { size_t(0), size_t(1), sizeof(wire) - 1 }) {
				bytes truncated(7, 0xa5);
				truncated.insert(truncated.end(), data, data + cut);
				write_fixture("candidate-player-short.bin", truncated);
				handle = PHYSFSX_openReadBuffered("candidate-player-short.bin");
				REWIND_PHYSFS_FILE(short_reader, handle);
				const auto before_read = read;
				require(handle && PHYSFS_seek(handle, 7) &&
				            !state_read_player(short_reader, byte_order, candidate_epoch, &read) && PHYSFS_tell(handle) == 7 &&
				            PHYSFS_close(handle) && !std::memcmp(&read, &before_read, sizeof(read)),
				        "short player records restore their nonzero starting cursor without changing output");
			}
		}
	}
	reactor definitions[2] = {};
	definitions[0].n_guns = 1;
	definitions[0].gun_points[0] = { F1_0, 2 * F1_0, 3 * F1_0 };
	definitions[0].gun_dirs[0] = { F1_0, 0, 0 };
	definitions[1].n_guns = 2;
	definitions[1].gun_points[0] = { -F1_0, -2 * F1_0, -3 * F1_0 };
	definitions[1].gun_dirs[0] = { 0, F1_0, 0 };
	definitions[1].gun_points[1] = { 4 * F1_0, 5 * F1_0, 6 * F1_0 };
	definitions[1].gun_dirs[1] = { 0, 0, F1_0 };
	context.reactors = definitions;
	context.reactor_capacity = 2;
	const auto live_reactors = std::vector<reactor>(Reactors, Reactors + MAX_REACTORS);
	for (const int id : { 0, 1, 200 }) {
		object_rw saved = {};
		saved.type = OBJ_CNTRLCEN;
		saved.control_type = CT_CNTRLCEN;
		saved.render_type = RT_POLYOBJ;
		saved.id = id;
		saved.pos = { 7 * F1_0, 8 * F1_0, 9 * F1_0 };
		saved.orient = vmd_identity_matrix;
		object decoded = {}, expected = {};
		expected.type = OBJ_CNTRLCEN;
		expected.render_type = RT_POLYOBJ;
		expected.pos = saved.pos;
		expected.orient = saved.orient;
		const auto &definition = definitions[id < 2 ? id : 0];
		for (int gun = 0; gun < definition.n_guns; ++gun) calc_controlcen_gun_point(&definition, &expected, gun);
		require(state_decode_object(&saved, &decoded, 0, &context) &&
		            !std::memcmp(&decoded.ctype.reactor_info, &expected.ctype.reactor_info, sizeof(decoded.ctype.reactor_info)),
		        "candidate reactor gun transforms use bound definitions, including the native out-of-range ID fallback");
		const auto before = decoded;
		definitions[0].n_guns = MAX_CONTROLCEN_GUNS + 1;
		saved.id = 0;
		require(!state_decode_object(&saved, &decoded, 0, &context) && !std::memcmp(&decoded, &before, sizeof(decoded)),
		        "invalid reactor gun count rejects before candidate publication");
		definitions[0].n_guns = 1;
		context.epoch = INT64_MAX;
		const auto wire = saved;
		require(!state_decode_object(&saved, &decoded, 0, &context) &&
		            !object_rw_swap_for_context(&saved, 1, 1, &context) &&
		            !std::memcmp(&saved, &wire, sizeof(saved)) && !std::memcmp(&decoded, &before, sizeof(decoded)),
		        "invalid object epoch leaves native wire and candidate output unchanged");
		context.epoch = candidate_epoch;
	}
	require(GameTime64 == live_time && !std::memcmp(Reactors, live_reactors.data(), sizeof(Reactors)) &&
	            d_rand_get_call_count() == sim && d_rand_get_stream_call_count(D_RNG_FX) == fx,
	        "candidate object/player decoding leaves live clocks, reactor definitions and both RNG streams untouched");
	std::puts("Native candidate object/player clocks, AI bindings, reactor transforms and rejection controls passed");
}

static void test_d1_ai_storage_scope()
{
	Mission mission = {};
	mission.descent_version = 2;
	Mission *saved_mission = Current_mission;
	Current_mission = &mission;
	require(!d1_in_d2_use_d1_gameplay(), "AI storage control starts in ordinary D2 before asset publication");
	PHYSFS_file *file = PHYSFS_openWrite("d2-ai-storage.bin");
	require(file != nullptr, "open ordinary D2 storage control");
	d1_in_d2_ai_write_saved_storage(file);
	require(PHYSFS_close(file), "finish ordinary D2 storage control");
	file = PHYSFS_openRead("d2-ai-storage.bin");
	require(file && PHYSFS_fileLength(file) == 4 && d1_in_d2_ai_read_saved_storage(file, 0, 0) && PHYSFS_close(file),
	        "ordinary D2 saves declare no native D1 AI payload");
	bytes foreign;
	append_int(foreign, classic_object_capacity);
	write_fixture("d1-ai-storage-foreign.bin", foreign);
	const auto previous = Ai_local_info[0].d1_saved;
	file = PHYSFS_openRead("d1-ai-storage-foreign.bin");
	require(file && !d1_in_d2_ai_read_saved_storage(file, 0, 1) && PHYSFS_close(file),
	        "ordinary D2 rejects a native-content AI payload");
	require(std::memcmp(&previous, &Ai_local_info[0].d1_saved, sizeof(previous)) == 0,
	        "foreign AI extension leaves local state untouched");
	file = PHYSFS_openWrite("d2-boss-damage.bin");
	require(file != nullptr, "open ordinary D2 boss-damage control");
	d1_in_d2_ai_write_boss_saved_state(file);
	require(PHYSFS_close(file), "finish ordinary D2 boss-damage control");
	file = PHYSFS_openRead("d2-boss-damage.bin");
	require(file && PHYSFS_fileLength(file) == 8 && d1_in_d2_ai_read_boss_saved_state(file, 0, 1) && PHYSFS_close(file),
	        "ordinary D2 saves have an empty native boss-damage marker");
	for (int field = 0; field < 2; ++field) {
		bytes foreign_boss(8);
		set_int(foreign_boss, field * 4, 1);
		write_fixture("d1-boss-state-foreign.bin", foreign_boss);
		file = PHYSFS_openRead("d1-boss-state-foreign.bin");
		require(file && !d1_in_d2_ai_read_boss_saved_state(file, 0, 1) && PHYSFS_close(file) && boss_hit_state() == nlohmann::json::array({ 0, 0 }),
		        "ordinary D2 rejects either populated native boss field without mutation");
	}
	file = PHYSFS_openWrite("d2-trigger-storage.bin");
	require(file != nullptr, "open ordinary D2 trigger extension");
	d1_in_d2_write_trigger_storage(file);
	require(PHYSFS_close(file), "finish ordinary D2 trigger extension");
	file = PHYSFS_openRead("d2-trigger-storage.bin");
	require(file && PHYSFS_fileLength(file) == 4 && d1_in_d2_read_trigger_storage(file, 0, 1) && PHYSFS_close(file),
	        "ordinary D2 emits no original trigger records");
	bytes foreign_trigger(6);
	set_int(foreign_trigger, 0, 1);
	write_fixture("d1-trigger-storage-foreign.bin", foreign_trigger);
	file = PHYSFS_openRead("d1-trigger-storage-foreign.bin");
	require(file && !d1_in_d2_read_trigger_storage(file, 0, 1) && PHYSFS_close(file), "ordinary D2 rejects a native trigger extension");
	Current_mission = saved_mission;
}
#endif

#ifdef DXX_BUILD_DESCENT_II
static void remove_saved_asset_identity(bytes &save)
{
	// Imported single-player saves bind definitions immediately before objects
	const size_t offset = 8 + 20 + 100 * 50 * 3 + 4 + 9 + 12 + sizeof(player_rw) + 2 + 16 + 4;
	int length;
	require(save.size() >= offset + 4, "locate saved asset identity for a legacy fixture");
	std::memcpy(&length, save.data() + offset, sizeof(length));
	require((length == 32 || length == 64) && save.size() >= offset + 4 + length, "legacy fixture contains a complete asset identity");
	save.erase(save.begin() + offset, save.begin() + offset + 4 + length);
}

static void test_guidebot_save_assets(const char *directory, const char *d2_directory, const char *legacy_directory = nullptr)
{
	using nlohmann::json;
	const std::string hog = std::string(directory) + "/DESCENT.HOG";
	const std::string d2_hog = std::string(d2_directory) + "/DESCENT2.HOG";
	require(PHYSFS_mount(directory, nullptr, 1) && PHYSFS_mount(hog.c_str(), nullptr, 1) &&
	            PHYSFS_mount(d2_directory, nullptr, 1) && PHYSFS_mount(d2_hog.c_str(), nullptr, 1),
	        "mount original packages for companion persistence");
	Game_mode = 0;
	GameArg.SndNoSound = GameArg.SndNoMusic = 1;
	GameArg.SndDigiSampleRate = SAMPLE_RATE_11K;
	GameArg.SysInputDemoNoRender = 1;
	GameArg.SysWindow = GameCfg.WindowMode = 1;
	GameCfg.AspectX = 4;
	GameCfg.AspectY = 3;
	Game_screen_mode = SM(640, 480);
	digi_select_system(SDLAUDIO_SYSTEM);
	require(d1_in_d2_init_base_resources(1), "select D1 for companion persistence");
	load_text();
	require(SDL_Init(SDL_INIT_VIDEO) == 0 && gr_init(Game_screen_mode) == 0, "initialize save restore window services");
	gr_use_palette_table("palette.256");
	gamefont_init();
	gamedata_init();
	d1_in_d2_init_startup_bitmaps();
	texmerge_init(10);
	init_game();
	char mission[] = "descent";
	require(load_mission_by_name(mission), "select First Strike for companion persistence");
	Player_num = 0;
	N_players = 1;
	std::strcpy(Players[0].callsign, "gbassets");
	init_player_stats_game(0);
	Difficulty_level = 2;
	input_demo_set_skip_level_intro(1);
	GameArg.SysInputDemoNoRender = 0;
	StartNewGame(1);
	GameArg.SysInputDemoNoRender = 1; // Keep the real window, but save blank thumbnails
	require(Game_wind && window_is_visible(Game_wind), "companion persistence uses the real game window");
	const int buddy = create_buddy_bot_at_player(0);
	require(buddy > 0 && Objects[buddy].type == OBJ_ROBOT && Robot_info[Objects[buddy].id].companion,
	        "deploy the registered companion through the actual actor factory");
	const int robot_id = Objects[buddy].id;
	const fix original_mass = Robot_info[robot_id].mass;
	const fix saved_shields = Objects[buddy].shields = 73 * F1_0 + 123;
	const auto saved_actor_present = [&] {
		return buddy <= Highest_object_index && Objects[buddy].type == OBJ_ROBOT &&
		       Objects[buddy].id == robot_id && Objects[buddy].shields == saved_shields;
	};
	char filename[] = "companion.sav", description[21] = "Companion assets";
	require(state_save_all_sub(filename, description), "save an actual imported game with its companion");
	if (legacy_directory) {
		require(PHYSFS_mount(legacy_directory, "legacy-reference", 1), "mount the archived pre-identity save read-only");
		PHYSFS_file *file = PHYSFS_openRead("legacy-reference/companion.sav");
		require(file != nullptr, "open the actual version-38 companion save");
		bytes legacy(static_cast<size_t>(PHYSFS_fileLength(file)));
		require(PHYSFS_readBytes(file, legacy.data(), legacy.size()) == static_cast<PHYSFS_sint64>(legacy.size()) && PHYSFS_close(file),
		        "copy the archived save into the isolated write directory");
		int version;
		require(legacy.size() >= 8, "archived save contains its format header");
		std::memcpy(&version, legacy.data() + 4, sizeof(version));
		require(version == 38 && PHYSFS_unmount(legacy_directory), "legacy evidence uses the original version-38 record");
		write_fixture(filename, legacy);
	}
	json report = json::array();
	bool rejected_incompatible = true;
	for (const char *scenario : { "same", "changed", "missing" }) {
		std::fprintf(stderr, "Companion restore scenario: %s\n", scenario);
		if (!std::strcmp(scenario, "changed")) {
			PHYSFS_file *file = PHYSFSX_openReadBuffered("descent2.ham");
			require(file && PHYSFS_fileLength(file) > 8, "read original optional HAM for a changed-definition control");
			bytes data(static_cast<size_t>(PHYSFS_fileLength(file)));
			require(PHYSFS_readBytes(file, data.data(), data.size()) == static_cast<PHYSFS_sint64>(data.size()) && PHYSFS_seek(file, 8),
			        "copy original optional definitions without changing installed assets");
			// Registered v3 tables preceding robots: textures, sound maps, clips, effects, walls
			for (int width : { 22, 2, 82, 130, 126 }) {
				const int count = PHYSFSX_readInt(file);
				require(count >= 0 && PHYSFS_seek(file, PHYSFS_tell(file) + static_cast<PHYSFS_sint64>(count) * width), "locate the source robot table");
			}
			require(PHYSFSX_readInt(file) > 33, "registered source contains companion robot 33");
			const size_t mass_offset = static_cast<size_t>(PHYSFS_tell(file)) + 33 * 480 + 136;
			require(mass_offset + 4 <= data.size() && PHYSFS_close(file), "locate the companion mass in the unchanged disk format");
			set_int(data, mass_offset, original_mass + F1_0);
			write_fixture("descent2.ham", data);
		}
		if (!std::strcmp(scenario, "missing")) {
			require(PHYSFS_delete("descent2.ham"), "remove only the isolated changed source");
			require(PHYSFS_unmount(d2_hog.c_str()) && PHYSFS_unmount(d2_directory), "remove optional source package before restore");
			require(!PHYSFSX_exists("descent2.ham", 1), "missing-source control has no optional HAM");
		}
		// A new level retires the old generation before the actual save loader runs
		input_demo_set_skip_level_intro(1);
		StartNewGame(1);
		const int prepared_robots = N_robot_types;
		const fix prepared_mass = robot_id < N_robot_types ? Robot_info[robot_id].mass : -1;
		const int prepared_highest = Highest_object_index;
		const fix64 prepared_time = GameTime64;
		unsigned prepared_rng = 0;
		require(d_rand_get_state(&prepared_rng), "observe SIM RNG before save admission");
		const unsigned prepared_rng_calls = d_rand_get_call_count();
		const int restored = state_restore_all_sub(filename, 0);
		const bool actor_valid = restored && buddy <= Highest_object_index && Objects[buddy].type == OBJ_ROBOT &&
		                         Objects[buddy].id < N_robot_types && Robot_info[Objects[buddy].id].companion;
		report.push_back({ { "scenario", scenario }, { "prepared_robots", prepared_robots }, { "prepared_mass", prepared_mass }, { "restored", restored }, { "saved_robot_id", robot_id }, { "saved_mass", original_mass }, { "restored_robots", N_robot_types }, { "actor_valid", actor_valid }, { "saved_actor_present", saved_actor_present() }, { "restored_mass", actor_valid ? Robot_info[Objects[buddy].id].mass : -1 } });
		const std::string output = report.dump(2) + "\n";
		write_fixture("companion-save-assets.json", bytes(output.begin(), output.end()));
		if (legacy_directory) {
			rejected_incompatible = rejected_incompatible && !restored;
			if (!restored) {
				unsigned restored_rng = 0;
				require(Highest_object_index == prepared_highest && GameTime64 == prepared_time &&
				            d_rand_get_state(&restored_rng) && restored_rng == prepared_rng && d_rand_get_call_count() == prepared_rng_calls,
				        "legacy rejection leaves the loaded world's objects, clock and SIM RNG intact");
				require(Game_wind && window_is_visible(Game_wind) && state_restore_take_menu_request(),
				        "legacy namespace rejection requests menu recovery before entering another world");
			}
			continue;
		}
		if (!std::strcmp(scenario, "same"))
			require(actor_valid && Robot_info[Objects[buddy].id].mass == original_mass, "same-source restore retains the actual companion definition");
		else {
			require(!std::strcmp(scenario, "changed") ? prepared_mass == original_mass + F1_0 : prepared_robots == 24,
			        "cold preparation observes the requested changed or missing source");
			rejected_incompatible = rejected_incompatible && !restored;
			if (!restored) {
				require(!saved_actor_present(), "incompatible source is rejected before saved actors replace the fresh level");
				require(Game_wind && window_is_visible(Game_wind) && state_restore_take_menu_request(),
				        "failed identity restore requests the menu instead of leaving a hidden or partial game running");
			}
		}
	}
	if (legacy_directory) {
		require(rejected_incompatible, "legacy companion saves cannot prove optional definition identity");
		GameArg.SysInputDemoNoRender = 0;
		input_demo_set_skip_level_intro(1);
		StartNewGame(1);
		require(state_save_all_sub(filename, description) && state_restore_all_sub(filename, 0),
		        "a current D1-only save still works after legacy rejection");
		std::puts("Legacy companion save admission tests passed");
		return;
	}
	require(rejected_incompatible, "companion saves reject missing or changed optional definitions");
	char native_save[] = "without-companion.sav";
	input_demo_set_skip_level_intro(1);
	StartNewGame(1);
	require(N_robot_types == 24 && state_save_all_sub(native_save, description), "D1 without optional content remains playable and saveable");
	require(PHYSFS_mount(d2_directory, nullptr, 1) && PHYSFS_mount(d2_hog.c_str(), nullptr, 1), "restore the original optional package");
	require(state_restore_all_sub(filename, 0) && Objects[buddy].id == robot_id && Robot_info[robot_id].mass == original_mass,
	        "restoring the original source makes the companion save usable again");
	require(state_restore_all_sub(native_save, 0) && N_robot_types == 25 && !saved_actor_present(),
	        "a native-only save can restore with an optional package newly available");
	PHYSFS_file *file = PHYSFS_openRead(filename);
	require(file != nullptr, "read the real companion save for malformed identity cases");
	bytes save(static_cast<size_t>(PHYSFS_fileLength(file)));
	require(PHYSFS_readBytes(file, save.data(), save.size()) == static_cast<PHYSFS_sint64>(save.size()) && PHYSFS_close(file),
	        "copy the complete companion save");
	// Current saves include the full-width epoch after the legacy clock
	const size_t identity_offset = 8 + 20 + 100 * 50 * 3 + 4 + 9 + 12 + sizeof(fix64) + sizeof(player_rw) + 2 + 16 + 4;
	bytes identity(save.begin() + identity_offset, save.begin() + identity_offset + 68);
	std::reverse(identity.begin(), identity.begin() + 4);
	write_fixture("asset-identity-swapped.bin", identity);
	file = PHYSFS_openRead("asset-identity-swapped.bin");
	require(file && d1_in_d2_read_saved_asset_identity(file, 1) && PHYSFS_close(file),
	        "opposite-endian identity length accepts the same source digest");
	for (int invalid = 0; invalid < 6; ++invalid) {
		bytes damaged = save;
		if (invalid < 4) set_int(damaged, identity_offset, invalid == 0 ? -1 : invalid == 1 ? 0
			                                                               : invalid == 2   ? 1
			                                                                                : 33);
		else if (invalid == 4) damaged[identity_offset + 4] ^= 1;
		else damaged.resize(identity_offset + 67);
		char damaged_name[] = "asset-identity-invalid.sav";
		write_fixture(damaged_name, damaged);
		require(!state_restore_all_sub(damaged_name, 0) && !saved_actor_present(), "invalid or truncated identity is rejected before saved actors are installed");
		require(Game_wind && window_is_visible(Game_wind) && state_restore_take_menu_request(), "malformed identity also returns through the menu recovery path");
	}
	require(state_restore_all_sub(filename, 0) && saved_actor_present(), "valid restore still works after malformed identity rejection");
	char rejected[] = "asset-identity-invalid.sav";
	require(!state_restore_all_sub(rejected, 0) && Game_wind && window_is_visible(Game_wind),
	        "rejected save leaves a visible window to deliver menu recovery");
	if (!setjmp(LeaveEvents)) {
		d_event idle = { EVENT_IDLE };
		window_send_event(Game_wind, &idle);
		require(false, "failed restore must leave the game through its normal event handler");
	}
	require(!Game_wind && !state_restore_take_menu_request(), "actual event processing closes the failed world and consumes recovery");
	GameArg.SysInputDemoNoRender = 0;
	require(state_restore_all_sub(filename, 0) && Game_wind && window_is_visible(Game_wind) && saved_actor_present(),
	        "the valid save restores after actual return-to-menu recovery");
	guidebot_routing_set_mode(GUIDEBOT_ROUTING_ENHANCED);
	Last_fired_upon_player_pos = { F1_0 / 4, -F1_0 / 2, 3 * F1_0 };
	require(state_save_all_sub(filename, description) && state_restore_all_sub(filename, 0), "prepare a companion save with populated routing state");
	test_complete_save_endian(filename, "companion-endian");
	char d2_mission[] = "d2";
	require(load_mission_by_name(d2_mission), "select ordinary D2 for persistence controls");
	input_demo_set_skip_level_intro(1);
	StartNewGame(1);
	GameArg.SysInputDemoNoRender = 1;
	char d2_save[] = "ordinary-d2.sav";
	guidebot_routing_set_default(GUIDEBOT_ROUTING_ORIGINAL);
	guidebot_routing_set_mode(GUIDEBOT_ROUTING_ENHANCED);
	require(state_save_all_sub(d2_save, description), "save an actual ordinary D2 world");
	const int d2_objects = Highest_object_index;
	// A current save contains an epoch and newer runtime records; relabeling it
	// as version 36-38 does not produce a historical compatibility fixture
	const int d2_restored = state_restore_all_sub(d2_save, 0);
	require(d2_restored && !d1_in_d2_use_d1_gameplay() && Highest_object_index == d2_objects &&
	            guidebot_routing_mode() == GUIDEBOT_ROUTING_ORIGINAL,
	        "ordinary D2 retains its current save framing and resumes with the current routing preference");
	guidebot_routing_set_mode(GUIDEBOT_ROUTING_ENHANCED);
	Last_fired_upon_player_pos = { -F1_0 / 4, F1_0 / 2, -3 * F1_0 };
	require(state_save_all_sub(d2_save, description) && state_restore_all_sub(d2_save, 0), "prepare an ordinary D2 endian control");
	test_complete_save_endian(d2_save, "ordinary-d2-endian");
	input_demo_set_skip_level_intro(1);
	StartNewGame(8);
	int boss_slot = -1;
	for (int slot = 0; slot <= Highest_object_index; ++slot)
		if (Objects[slot].type == OBJ_ROBOT && Robot_info[Objects[slot].id].boss_flag)
			boss_slot = slot;
	require(boss_slot >= 0 && !d1_in_d2_use_d1_gameplay(), "ordinary D2 restore control contains an actual Counterstrike boss");
	nlohmann::json boss_controls = nlohmann::json::array();
	for (int difficulty = 0; difficulty < NDL; ++difficulty) {
		const fix strength = Robot_info[Objects[boss_slot].id].strength;
		const fix maximum = strength / 8 * (difficulty + 4) / (difficulty == 0 ? 2 : 1);
		for (fix health : { maximum * 2, maximum, maximum / 2, 1, 0, -F1_0 }) {
			Difficulty_level = difficulty;
			Objects[boss_slot].shields = health;
			require(state_save_all_sub(d2_save, description), "save actual ordinary D2 boss health");
			Objects[boss_slot].shields ^= 0x5a5a;
			require(state_restore_all_sub(d2_save, 0), "restore actual ordinary D2 boss health");
			const fix expected = health > 0 && health <= maximum ? health : maximum / 2;
			require(Objects[boss_slot].shields == expected && Difficulty_level == difficulty && !d1_in_d2_use_d1_gameplay(),
			        "ordinary D2 retains its original boss health repair at every difficulty");
			boss_controls.push_back({ difficulty, health, maximum, +Objects[boss_slot].shields });
		}
	}
	const std::string boss_output = boss_controls.dump(2) + "\n";
	write_fixture("ordinary-d2-boss-health.json", bytes(boss_output.begin(), boss_output.end()));
	std::puts("Companion save asset identity and ordinary D2 boss restore tests passed");
}
#endif

#ifdef DXX_BUILD_DESCENT_II
static void test_custom_save_identity(const std::string &stem, int robot_slot)
{
	using nlohmann::json;
	const std::array<std::string, 5> paths = { stem + ".hx1", stem + ".pg1", stem + ".dtx", "descent.pig", "palette.256" };
	std::array<bytes, 5> originals;
	for (size_t i = 0; i < paths.size(); ++i) {
		PHYSFS_file *file = PHYSFSX_openReadBuffered(paths[i].c_str());
		require(file && PHYSFS_fileLength(file) > 0, "read the original definition source for save identity");
		originals[i].resize(static_cast<size_t>(PHYSFS_fileLength(file)));
		require(PHYSFS_readBytes(file, originals[i].data(), originals[i].size()) == static_cast<PHYSFS_sint64>(originals[i].size()) && PHYSFS_close(file),
		        "copy the complete source without changing installed data or the native reference");
	}
	require(originals[0].size() > 152, "custom HX1 contains the serialized robot mass");
	const int robot_id = Objects[robot_slot].id;
	const fix saved_mass = Robot_info[robot_id].mass;
	const fix saved_shields = Objects[robot_slot].shields = 111 * F1_0 + 321;
	char filename[] = "custom-identity.sav", description[21] = "Custom definitions";
	require(state_save_all_sub(filename, description), "save the actual imported custom world");
	json report = json::array();
	bool rejected = true;
	const struct {
		const char *name;
		int source;
		bool missing, unchanged;
	} scenarios[] = { { "same", -1, false, true }, { "changed-hx1", 0, false, false }, { "missing-hx1", 0, true, false }, { "changed-pg1", 1, false, false }, { "changed-dtx", 2, false, false }, { "changed-pig", 3, false, false }, { "changed-palette", 4, false, false }, { "relocated-pig", 3, false, true }, { "relocated-palette", 4, false, true } };
	for (const auto &scenario : scenarios) {
		if (scenario.source >= 0) {
			bytes source = originals[scenario.source];
			if (!scenario.unchanged) {
				if (scenario.source == 0) set_int(source, 16 + 136, saved_mass + F1_0);
				else source.back() ^= 1; // Valid pixel/sample/fade data, preserving the source format
			}
			write_fixture(paths[scenario.source].c_str(), source);
			if (scenario.missing) require(PHYSFS_delete(paths[scenario.source].c_str()), "remove only the isolated custom source");
		}
		input_demo_set_skip_level_intro(1);
		StartNewGame(1);
		const fix prepared_mass = Robot_info[robot_id].mass;
		const int restored = state_restore_all_sub(filename, 0);
		const bool saved_actor = robot_slot <= Highest_object_index && Objects[robot_slot].type == OBJ_ROBOT &&
		                         Objects[robot_slot].id == robot_id && Objects[robot_slot].shields == saved_shields;
		report.push_back({ { "scenario", scenario.name }, { "saved_mass", saved_mass }, { "prepared_mass", prepared_mass }, { "restored", restored }, { "restored_mass", +Robot_info[robot_id].mass }, { "saved_actor_present", saved_actor } });
		const std::string result = report.dump(2) + "\n";
		write_fixture("custom-save-identity.json", bytes(result.begin(), result.end()));
		if (scenario.unchanged)
			require(restored && saved_actor && Robot_info[robot_id].mass == saved_mass, "unchanged source bytes restore across loose/archive placement");
		else {
			if (scenario.source == 0) require(prepared_mass != saved_mass, "cold preparation observes changed or absent HX1 definitions");
			rejected = rejected && !restored;
			if (!restored) require(!saved_actor && state_restore_take_menu_request(), "custom identity rejection precedes saved actors and requests recovery");
		}
		if (scenario.source >= 0) {
			if (scenario.source < 3) write_fixture(paths[scenario.source].c_str(), originals[scenario.source]);
			else require(PHYSFS_delete(paths[scenario.source].c_str()), "remove only the isolated base-source shadow");
		}
	}
	require(state_restore_all_sub(filename, 0) && Robot_info[robot_id].mass == saved_mass, "restoring the custom source recovers the saved world");
	require(rejected, "saved native actor IDs require their original custom definitions");
}
#endif

// Current single-player saves place a fixed64 epoch after the legacy zero clock.
// Prior versions begin the player record at this offset.
static void remove_checkpoint_epoch(bytes &save)
{
	const size_t offset = 8 + 20 + 100 * 50 * 3 + 4 + 9 + 12;
	require(save.size() >= offset + sizeof(fix64), "locate native epoch in the current checkpoint");
	save.erase(save.begin() + offset, save.begin() + offset + sizeof(fix64));
}

static void write_checkpoint_frame_trace(const char *directory, const char *checkpoints, bool custom, int level, bool dynamic = false)
{
	using nlohmann::json;
	const auto save_checkpoint = [](char *name, char *description) {
		// The native save subroutine resumes its caller's paused clock
		stop_time();
		return state_save_all_sub(name, description);
	};
	require((level == 1 || level == 7 || level == 27) && (!custom || level == 1), "select a supported checkpoint fixture level");
	const std::string hog = std::string(directory) + "/DESCENT.HOG";
	require(PHYSFS_mount(directory, nullptr, 1) && PHYSFS_mount(hog.c_str(), nullptr, 1), "mount original resources for restored robot frames");
	Game_mode = 0;
	GameArg.SndNoSound = GameArg.SndNoMusic = 1;
#ifdef DXX_BUILD_DESCENT_II
	GameArg.SndDigiSampleRate = SAMPLE_RATE_11K;
#endif
	GameArg.SysInputDemoNoRender = 1;
	GameArg.SysWindow = GameCfg.WindowMode = 1;
	GameCfg.AspectX = 4;
	GameCfg.AspectY = 3;
	GameCfg.TexFilt = 0;
	Game_screen_mode = SM(640, 480);
	digi_select_system(SDLAUDIO_SYSTEM);
#ifdef DXX_BUILD_DESCENT_II
	require(PHYSFS_mount(checkpoints, "checkpoints", 1), "mount native checkpoints for import");
	require(d1_in_d2_init_base_resources(1), "select original D1 resources for checkpoint import");
#else
	(void) checkpoints;
#endif
	load_text();
	require(SDL_Init(SDL_INIT_VIDEO) == 0 && gr_init(Game_screen_mode) == 0, "initialize native save thumbnail renderer");
	gr_use_palette_table("palette.256");
	gamefont_init();
	gamedata_init();
#ifdef DXX_BUILD_DESCENT_II
	d1_in_d2_init_startup_bitmaps();
	char mission[] = "descent";
#else
	char mission[] = "";
#endif
	texmerge_init(10);
	init_game();
	require(load_mission_by_name(mission), "select First Strike for checkpoint frames");
	const std::string level_name = Level_names[level - 1];
	const std::string source_stem = level_name.substr(0, level_name.find_last_of('.'));
	const std::string stem = custom ? "chklevel" : source_stem;
	// These overlay names belong only to the runner's isolated write directory
	for (const std::string &prefix : { source_stem, stem })
		for (const char *extension : { ".pg1", ".dtx", ".hx1" }) PHYSFS_delete((prefix + extension).c_str());
	Player_num = 0;
	N_players = 1;
	std::strcpy(Players[0].callsign, "aistate");
	init_player_stats_game(0);
	Difficulty_level = 2;
#ifdef DXX_BUILD_DESCENT_II
	input_demo_set_skip_level_intro(1);
	StartNewGame(level);
#else
	StartNewLevelSub(level, 0, 0);
	char baseline[] = "baseline.sav";
	char description[21] = "AI checkpoint"; // native DESC_LENGTH is 20
#endif
	int robot_index = -1;
	for (int i = 1; i <= Highest_object_index; ++i)
		if (Objects[i].type == OBJ_ROBOT && !Robot_info[Objects[i].id].boss_flag) {
			robot_index = i;
			break;
		}
	require(robot_index >= 0, "First Strike contains a native robot for checkpoint scenarios");
	const int custom_bitmap = Textures[0].index;
	const int original_bitmap_width = GameBitmaps[custom_bitmap].bm_w, original_bitmap_height = GameBitmaps[custom_bitmap].bm_h;
#ifdef DXX_BUILD_DESCENT_II
	const int robot_id = Objects[robot_index].id;
	const fix original_mass = Robot_info[robot_id].mass;
#endif
	const fix original_radius = Polygon_models[Robot_info[Objects[robot_index].id].model_num].rad;
	if (custom) {
#ifdef DXX_BUILD_DESCENT_II
		for (const char *extension : { ".pg1", ".dtx", ".hx1" }) {
			const std::string name = stem + extension;
			PHYSFS_file *file = PHYSFS_openRead(("checkpoints/" + name).c_str());
			require(file != nullptr, "open the exact custom assets used by native checkpoint recording");
			const auto size = PHYSFS_fileLength(file);
			require(size > 0, "native checkpoint custom asset is nonempty");
			bytes payload(static_cast<size_t>(size));
			require(PHYSFS_readBytes(file, payload.data(), payload.size()) == size && PHYSFS_close(file), "read complete native custom asset");
			write_fixture(name.c_str(), payload);
		}
#else
		write_checkpoint_custom_assets(Objects[robot_index].id, custom_bitmap, stem);
#endif
		require(PHYSFS_mkdir("missions"), "create isolated custom checkpoint mission directory");
		PHYSFS_file *source_level = PHYSFS_openRead(level_name.c_str());
		require(source_level != nullptr && PHYSFS_fileLength(source_level) > 0, "open source mine for isolated custom mission");
		bytes mine(static_cast<size_t>(PHYSFS_fileLength(source_level)));
		require(PHYSFS_readBytes(source_level, mine.data(), mine.size()) == static_cast<PHYSFS_sint64>(mine.size()) && PHYSFS_close(source_level), "read the complete source mine");
		write_fixture((stem + ".rdl").c_str(), mine);
		const std::string descriptor = "name = Checkpoint assets\nnum_levels = 1\n" + stem + ".rdl\n";
		write_fixture("missions/chkasset.msn", bytes(descriptor.begin(), descriptor.end()));
		char custom_mission[] = "chkasset";
		require(load_mission_by_name(custom_mission), "select the custom D1 mission before checkpoint recording/import");
#ifdef DXX_BUILD_DESCENT_II
		input_demo_set_skip_level_intro(1);
		StartNewGame(1);
#else
		StartNewLevelSub(1, 0, 0);
#endif
	}
	const auto asset_snapshot = [&]() -> json {
		if (!custom) return nullptr;
		const robot_info &info = Robot_info[Objects[robot_index].id];
		const polymodel &model = Polygon_models[info.model_num];
		const grs_bitmap &bitmap = GameBitmaps[custom_bitmap];
		const digi_sound &sample = GameSounds[0];
		require(info.mass == 7 * F1_0 && info.drag == F1_0 / 4 && info.strength == 83 * F1_0 && model.rad == original_radius + F1_0,
		        "checkpoint level preparation installs the custom robot and model definitions");
		require(bitmap.bm_w == original_bitmap_width && bitmap.bm_h == original_bitmap_height && bitmap.bm_data[0] == 9 && bitmap.bm_data[3] == 12 &&
		            sample.length == 3 && sample.data[0] == 31 && sample.data[2] == 33,
		        "checkpoint level preparation installs the original custom pixels and samples");
		require(ObjBitmaps[0].index == custom_bitmap && Robot_joints[0].angles.p == 123 && Robot_joints[0].angles.b == 234 && Robot_joints[0].angles.h == 345,
		        "checkpoint level preparation installs custom joint and object texture references");
		return { { "robot", +Objects[robot_index].id }, { "model", info.model_num }, { "mass", info.mass }, { "drag", info.drag }, { "strength", info.strength }, { "model_radius", model.rad }, { "submodels", model.n_models }, { "model_bytes", model.model_data_size }, { "bitmap", custom_bitmap }, { "pixels", bytes(bitmap.bm_data, bitmap.bm_data + bitmap.bm_w * bitmap.bm_h) }, { "samples", bytes(sample.data, sample.data + sample.length) }, { "joint", { +Robot_joints[0].jointnum, +Robot_joints[0].angles.p, +Robot_joints[0].angles.b, +Robot_joints[0].angles.h } } };
	};
	const json fresh_assets = asset_snapshot();
#ifndef DXX_BUILD_DESCENT_II
	require(save_checkpoint(baseline, description), "write actual native baseline checkpoint");
#endif
	const auto texture_references = [] {
		json result = json::array();
		for (int segment = 0; segment <= Highest_segment_index; ++segment)
			for (int side = 0; side < MAX_SIDES_PER_SEGMENT; ++side)
				result.push_back({ Segments[segment].sides[side].tmap_num, Segments[segment].sides[side].tmap_num2 });
		return result;
	};
	const json fresh_textures = texture_references();
	const json fresh_triggers = snapshot_native_triggers();
	const auto reactor_guns = [] {
		json guns = json::array();
		for (int slot = 0; slot <= Highest_object_index; ++slot) {
			const auto &obj = Objects[slot];
			if (obj.type != OBJ_CNTRLCEN || obj.control_type != CT_CNTRLCEN || obj.render_type != RT_POLYOBJ)
				continue;
			const reactor *definition = get_reactor_definition(obj.id);
			for (int gun = 0; gun < definition->n_guns; ++gun) {
				const auto &position = obj.ctype.reactor_info.gun_pos[gun];
				const auto &direction = obj.ctype.reactor_info.gun_dir[gun];
				guns.push_back({ slot, gun, position.x, position.y, position.z, direction.x, direction.y, direction.z });
			}
		}
		return guns;
	};
	const json fresh_reactor_guns = reactor_guns();
	const auto hidden_reactors = [] {
		json result = json::array();
		for (int slot = 0; slot <= Highest_object_index; ++slot) {
			const auto &obj = Objects[slot];
			if (obj.type == OBJ_GHOST && obj.control_type == CT_CNTRLCEN) {
				require(obj.render_type == RT_NONE && !Control_center_present, "boss reactor placeholder is hidden and inactive");
				result.push_back({ slot, obj.type, obj.control_type, obj.render_type, obj.movement_type, obj.segnum,
				                   obj.pos.x, obj.pos.y, obj.pos.z, obj.shields, obj.rtype.pobj_info.model_num });
			}
		}
		return result;
	};
	const json fresh_hidden_reactors = hidden_reactors();
#ifdef DXX_BUILD_DESCENT_II
	for (int segment = 0; segment <= Highest_segment_index; ++segment)
		require(!(Segment2s[segment].s2_flags & (S2F_AMBIENT_LAVA | S2F_AMBIENT_WATER)),
		        "loading an original D1 mine does not add D2's random water/lava sounds");
#endif
	for (int slot = 0; slot <= Highest_object_index; ++slot) {
		const object &boss = Objects[slot];
		if (boss.type != OBJ_ROBOT || !Robot_info[boss.id].boss_flag)
			continue;
		const fix strength = Robot_info[boss.id].strength;
		require(boss.shields == strength, "fresh D1 bosses use their original full strength");
		for (int difficulty = 0; difficulty < NDL; ++difficulty)
			require(boss_health_maximum_for_difficulty(strength, difficulty) == strength,
			        "native boss health maximum is independent of difficulty");
		for (int difficulty = 0; difficulty < NDL; ++difficulty) {
			difficulty_health_rescale_live_robots(Difficulty_level, difficulty);
			require(Objects[slot].shields == strength, "live difficulty changes retain native boss health");
		}
	}
	require(level == 1 ? !fresh_reactor_guns.empty() && fresh_hidden_reactors.empty()
	                   : fresh_reactor_guns.empty() && fresh_hidden_reactors.size() == 1,
	        "checkpoint mine contains the expected live or hidden reactor");
	const auto restore = [&](char *filename) {
#ifdef DXX_BUILD_DESCENT_II
		if (custom && std::strcmp(filename, "route-0.sav") == 0) {
			char stock_mission[] = "descent";
			require(load_mission_by_name(stock_mission), "leave the custom mission before checkpoint import");
			input_demo_set_skip_level_intro(1);
			StartNewGame(1);
			d1_custom_texture_stats stats = {};
			d1_custom_get_stats(&stats);
			require(!stats.files_found && Robot_info[robot_id].mass == original_mass && Polygon_models[Robot_info[robot_id].model_num].rad == original_radius,
			        "checkpoint import starts from stock assets, with no retained custom definitions");
		}
		const std::string path = std::string("checkpoints/") + filename;
		PHYSFS_file *file = PHYSFS_openRead(path.c_str());
		require(file != nullptr, "open the actual native checkpoint");
		std::vector<uint8_t> data(static_cast<size_t>(PHYSFS_fileLength(file)));
		require(PHYSFS_readBytes(file, data.data(), data.size()) == static_cast<PHYSFS_sint64>(data.size()), "read complete native checkpoint");
		PHYSFS_close(file);
		d1_save_translate_checkpoint_start start = {};
		require(d1_save_translate_read_checkpoint_start(data.data(), data.size(), &start), "decode actual native checkpoint start");
		char base_mission[] = "descent";
		require(load_mission_by_name(start.mission_name[0] ? start.mission_name : base_mission),
		        "reselect the actual checkpoint mission through the production mission loader");
		// Match input_demo_start_loaded_replay_common: the normal level lifecycle
		// prepares all assets before the adapter applies checkpoint world state
		input_demo_set_skip_level_intro(1);
		StartNewGame(start.current_level);
		// Match the native single-player clock before applying relative AI records
		GameTime64 = start.has_saved_epoch ? start.saved_epoch : start.game_time;
		Difficulty_level = start.difficulty;
		if (std::strcmp(filename, "route-0.sav") == 0) {
			const std::vector<object> previous_objects(Objects, Objects + Highest_object_index + 1);
			const int previous_primary = delayed_primary_autoselect_weapon_index;
			for (int invalid = 0; invalid < 7; ++invalid) {
				auto damaged = data;
				if (!invalid)
					damaged.pop_back();
				else if (invalid < 4) {
					// Current native save appends cadence, wall, phase and Fusion state after autoselect
					const size_t offset = damaged.size() - 8 - EXPLODING_WALL_RUNTIME_DISK_BYTES - CADENCE_RUNTIME_DISK_BYTES - (invalid == 1 ? 16 : invalid == 2 ? 8
					                                                                                                                                              : 4);
					set_int(damaged, offset, invalid == 1 ? 2 : 5);
				} else {
					// Native object_rw starts with signature, type/id, links, then
					// control/movement/render bytes; change the first player to an
					// invalid ghost without changing the serialized record size
					const size_t offset = start.object_stream_offset;
					require(damaged.at(offset + 4) == OBJ_PLAYER, "invalid ghost fixture starts from the actual saved player");
					damaged.at(offset + 4) = OBJ_GHOST;
					damaged.at(offset + 5) = MAX_PLAYERS;
					damaged.at(offset + 10) = invalid == 4 ? CT_NONE : CT_CNTRLCEN;
					damaged.at(offset + 11) = invalid == 6 ? MT_PHYSICS : MT_NONE;
					damaged.at(offset + 12) = invalid == 5 ? RT_POLYOBJ : RT_NONE;
				}
				require(!d1_save_translate_apply_checkpoint_objects(damaged.data(), damaged.size(), &start), "reject truncated checkpoints, invalid pending selection and invalid player/reactor ghosts");
				require(std::memcmp(Objects, previous_objects.data(), previous_objects.size() * sizeof(object)) == 0 &&
				            delayed_primary_autoselect_weapon_index == previous_primary,
				        "rejected checkpoint leaves the current objects and pending selection intact");
			}
		}
		require(d1_save_translate_apply_checkpoint_objects(data.data(), data.size(), &start), "restore actual native checkpoint objects, world and AI");
		d1_save_translate_apply_checkpoint_player(&start, "aistate");
		if (dynamic && std::strcmp(filename, "route-0.sav") == 0) {
			const json current = checkpoint_dynamic_state();
			auto legacy = data;
			remove_checkpoint_epoch(legacy);
			legacy.resize(legacy.size() - 8 - EXPLODING_WALL_RUNTIME_DISK_BYTES - CADENCE_RUNTIME_DISK_BYTES);
			set_int(legacy, 4, CADENCE_D1_SAVE_VERSION - 1);
			d1_save_translate_checkpoint_start legacy_start = {};
			require(d1_save_translate_read_checkpoint_start(legacy.data(), legacy.size(), &legacy_start) &&
			            d1_save_translate_apply_checkpoint_objects(legacy.data(), legacy.size(), &legacy_start),
			        "import the prior native format without cadence clocks");
			json legacy_expected = current;
			// Legacy cadence records reset each absolute clock to zero
			legacy_expected["cadence_clock_deltas"] = { -GameTime64, -GameTime64, -GameTime64 };
			require(checkpoint_dynamic_state() == legacy_expected, "legacy native import resets missing cadence state without inheriting a prior session");
			require(d1_save_translate_apply_checkpoint_objects(data.data(), data.size(), &start) && checkpoint_dynamic_state() == current,
			        "current native import restores populated cadence state after a legacy save");
			const json previous_dynamic = checkpoint_dynamic_state();
			const std::vector<object> previous_objects(Objects, Objects + Highest_object_index + 1);
			const auto locate_record = [&](const bytes &needle) {
				const auto found = std::search(data.begin(), data.end(), needle.begin(), needle.end());
				require(found != data.end() && std::search(found + 1, data.end(), needle.begin(), needle.end()) == data.end(),
				        "find one unambiguous serialized runtime record in the actual native save");
				return static_cast<size_t>(found - data.begin());
			};
			const morph_data &morph = morph_objects[0];
			require(morph.obj != nullptr, "malformed runtime fixtures start with a restored morph");
			bytes morph_header(24);
			set_int(morph_header, 0, 1);
			set_int(morph_header, 4, static_cast<int>(morph.obj - Objects));
			set_int(morph_header, 8, morph.Morph_sig);
			set_int(morph_header, 12, morph.morph_vecs[0].x);
			set_int(morph_header, 16, morph.morph_vecs[0].y);
			set_int(morph_header, 20, morph.morph_vecs[0].z);
			const size_t morph_offset = locate_record(morph_header);
			const size_t active_offset = morph_offset + 12 + MAX_VECS * 28;
			const int unused_part = Polygon_models[morph.obj->rtype.pobj_info.model_num].n_models;
			require(unused_part < MAX_SUBMODELS, "morph checkpoint has an unused submodel slot");
			auto reused_slot = data;
			set_int(reused_slot, active_offset + 4 * (MAX_SUBMODELS + unused_part), 3);
			set_int(reused_slot, active_offset + 4 * (2 * MAX_SUBMODELS + unused_part), 46);
			require(d1_save_translate_apply_checkpoint_objects(reused_slot.data(), reused_slot.size(), &start) &&
			            morph_objects[0].n_morphing_points[unused_part] == 0 && morph_objects[0].submodel_startpoints[unused_part] == 0,
			        "D1 import discards bounded unused counters left by a previous morph");

			// The native disk record has four physics vectors, three fix values
			// and two shorts; the stuck registry follows the one active morph
			const size_t stuck_offset = active_offset + MAX_SUBMODELS * 12 + 4 + 2 + 64;
			bytes effect_record(28);
			bool found_effect = false;
			for (int i = 0; i < Num_effects; ++i) {
				const eclip &effect = Effects[i];
				if (!(effect.flags & EF_ONE_SHOT)) continue;
				const int values[] = { i, effect.time_left, effect.frame_count, effect.flags & (EF_ONE_SHOT | EF_STOPPED), effect.segnum, effect.sidenum, effect.dest_bm_num };
				for (int field = 0; field < 7; ++field) set_int(effect_record, field * 4, values[field]);
				found_effect = true;
				break;
			}
			require(found_effect, "malformed effect fixtures start with a one-shot effect");
			const size_t effect_offset = locate_record(effect_record);
			const size_t secret_offset = data.size() - 8 - EXPLODING_WALL_RUNTIME_DISK_BYTES - CADENCE_RUNTIME_DISK_BYTES - 16 - SECRET_AREA_IDENTITY_SAVE_SIZE;
			const std::pair<size_t, int> corruptions[] = {
				{ morph_offset + 8, -1 }, { active_offset, 3 }, { active_offset + 4 * unused_part, 1 }, { active_offset + 4 * (MAX_SUBMODELS + unused_part), MAX_VECS + 1 }, { stuck_offset + 8, -1 }, { effect_offset, Num_effects }, { effect_offset + 8, 9999 }, { effect_offset + 20, MAX_SIDES_PER_SEGMENT }, { secret_offset, 0 }, { secret_offset + 8, SECRET_AREA_MAX_GENERATED + 1 }
			};
			for (const auto &corruption : corruptions) {
				auto damaged = data;
				set_int(damaged, corruption.first, corruption.second);
				require(!d1_save_translate_apply_checkpoint_objects(damaged.data(), damaged.size(), &start),
				        "reject invalid morph, stuck-object and effect records");
				require(std::memcmp(Objects, previous_objects.data(), previous_objects.size() * sizeof(object)) == 0 && checkpoint_dynamic_state() == previous_dynamic,
				        "invalid runtime records leave the active world unchanged");
			}
		}
#else
		require(state_restore_all_sub(filename), "restore actual checkpoint through the native D1 loader");
#endif
		ConsoleObject = Viewer = &Objects[Players[Player_num].objnum];
		FrameTime = F1_0 / 64;
		const auto restored_reactor_guns = reactor_guns();
		if (restored_reactor_guns != fresh_reactor_guns)
			std::fprintf(stderr, "Reactor gun restore: fresh=%s restored=%s\n", fresh_reactor_guns.dump().c_str(), restored_reactor_guns.dump().c_str());
		require(restored_reactor_guns == fresh_reactor_guns, "checkpoint rebuilds reactor gun positions and directions before simulation");
		require(hidden_reactors() == fresh_hidden_reactors, "checkpoint preserves the hidden reactor instead of treating it as a player");
	};
	const auto vector = [](const vms_vector &v) { return json::array({ v.x, v.y, v.z }); };
	json cases = json::array();
	for (int scenario = 0; scenario < 7; ++scenario) {
		char filename[32], resume[32];
		std::snprintf(filename, sizeof(filename), "route-%d.sav", scenario);
		std::snprintf(resume, sizeof(resume), "resume-%d.sav", scenario);
#ifndef DXX_BUILD_DESCENT_II
		restore(baseline);
		GameTime64 = 20 * F1_0;
		object &source = Objects[robot_index];
		init_ai_object(robot_index, scenario < 2 ? 0x82 : 0x84, source.segnum);
		d_srand(12345);
		create_n_segment_path(&source, scenario == 3 || scenario == 4 ? 12 : 4, -1);
		ai_static &source_ai = source.ctype.ai_info;
		require(source_ai.path_length >= 2, "create a real multi-segment checkpoint route");
		source_ai.flags[4] = scenario == 0 || scenario == 5;
		source_ai.PATH_DIR = scenario == 4 ? -1 : 1;
		source_ai.cur_path_index = scenario == 3 ? source_ai.path_length - 1 : 0;
		source_ai.SKIP_AI_COUNT = scenario == 5 ? 1 : 0;
		source_ai.CURRENT_STATE = source_ai.GOAL_STATE = AIS_REST;
		if (dynamic && scenario == 6) {
			// A valid saved path may use more than the normal path-builder depth
			// Repeat real mine waypoints to exercise an active index above 127
			const int start = static_cast<int>(Point_segs_free_ptr - Point_segs);
			require(start + 260 <= MAX_POINT_SEGS, "allocate a native checkpoint path beyond the byte index range");
			for (int point = 0; point < 260; ++point)
				Point_segs[start + point] = Point_segs[source_ai.hide_index + point % source_ai.path_length];
			source_ai.hide_index = static_cast<short>(start);
			source_ai.path_length = 260;
			source_ai.cur_path_index = 256;
			Point_segs_free_ptr += 260;
		}
		const point_seg &point = Point_segs[source_ai.hide_index + source_ai.cur_path_index];
		source.pos = point.point;
		obj_relink(robot_index, point.segnum);
		source.mtype.phys_info.velocity = {};
		ai_local &local = Ai_local_info[robot_index];
		local.mode = scenario < 2 ? 5 : AIM_FOLLOW_PATH;
		local.next_fire = F1_0 / 2;
		local.time_since_processed = 10 * F1_0;
		local.player_awareness_type = PA_NEARBY_ROBOT_FIRED;
		local.player_awareness_time = 10 * F1_0;
		local.time_player_seen = GameTime64 - F1_0;
		// These saved fields no longer drive AI, but must survive import and
		// ordinary re-save, including local storage outside the live object range
		if (dynamic) {
			Boss_been_hit = scenario == 1 ? 0 : scenario == 2 ? 1
			                                                  : -12345 - scenario;
			Boss_hit_this_frame = scenario == 1 ? 0 : scenario == 2 ? 1
			                                                        : 23456 + scenario;
			const int sound_states[] = { 256, 0, 1, -129, 127, INT_MAX, INT_MIN };
			Boss_dying_sound_playing = sound_states[scenario];
			for (int trigger = 0; trigger < Num_triggers; ++trigger) {
				Triggers[trigger].type = static_cast<sbyte>(-120 + scenario + trigger);
				Triggers[trigger].link_num = static_cast<sbyte>(100 - scenario - trigger);
			}
			source_ai.follow_path_start_seg = static_cast<short>(100 + scenario);
			source_ai.follow_path_end_seg = static_cast<short>(200 + scenario);
			for (int slot : { robot_index, classic_object_capacity - 1 }) {
				Ai_local_info[slot].last_see_time = F1_0 + slot + scenario;
				Ai_local_info[slot].last_attack_time = -2 * F1_0 - slot - scenario;
				Ai_local_info[slot].wait_time = 3 * F1_0 + slot + scenario;
			}
		}
		if (scenario == 6) {
			// A visible target and ready gun exercise firing clocks and RNG after
			// restore, using the original robot and weapon definitions
			ConsoleObject->pos = source.pos;
			vm_vec_scale_add2(&ConsoleObject->pos, &source.orient.fvec, 8 * F1_0);
			const int player_segment = find_point_seg(&ConsoleObject->pos, source.segnum);
			require(player_segment >= 0, "place the checkpoint target inside the real mine");
			obj_relink(Players[0].objnum, player_segment);
			source_ai.CURRENT_STATE = source_ai.GOAL_STATE = AIS_FIRE;
			local.next_fire = 0;
			local.previous_visibility = 2;
			for (int gun = 0; gun < MAX_GUNS; ++gun)
				local.goal_state[gun] = local.achieved_state[gun] = AIS_FIRE;
		}
		PrimaryWeaponPickedUp = scenario % 2;
		SecondaryWeaponPickedUp = (scenario / 2) % 2;
		delayed_primary_autoselect_weapon_index = scenario == 6 ? 16 : scenario - 1;
		delayed_secondary_autoselect_weapon_index = scenario % 6 - 1;
		Believed_player_pos = ConsoleObject->pos;
		// Native checkpoints carry compound actions and source ON independently
		// of one-shot state; importing must not reduce these to one D2 type
		require(Num_triggers > 0, "checkpoint mine has a trigger record");
		Triggers[0].flags = TRIGGER_SHIELD_DAMAGE | TRIGGER_ENERGY_DRAIN |
		                    ((scenario & 1) ? TRIGGER_ON : 0) |
		                    ((scenario & 2) ? TRIGGER_ONE_SHOT : 0);
		// Save live Spreadfire, persistent Fusion and homing shots with history
		// beyond last_hitobj, using the actual native serializer
		std::vector<int> checkpoint_weapons = { 20, FUSION_ID, HOMING_ID };
		if (dynamic) checkpoint_weapons.push_back(FLARE_ID);
		for (const int weapon : checkpoint_weapons) {
			const int slot = Laser_create_new(&ConsoleObject->orient.fvec, &ConsoleObject->pos,
			                                  ConsoleObject->segnum, Players[0].objnum, weapon, 0);
			require(slot >= 0, "create native checkpoint projectile");
			auto &laser = Objects[slot].ctype.laser_info;
			laser.creation_framecount = 713 + scenario + weapon;
			laser.last_hitobj = static_cast<short>(Players[0].objnum);
			laser.hitobj_list[Players[0].objnum] = 1;
			laser.hitobj_list[robot_index] = 1;
			if (dynamic && weapon == FLARE_ID) {
				for (auto &stuck : Stuck_objects) stuck.wallnum = -1;
				Num_stuck_objects = 0;
				int door = -1;
				for (int wall = 1; wall < Num_walls; ++wall)
					if (Walls[wall].type == WALL_DOOR) {
						door = wall;
						break;
					}
				require(door >= 0, "runtime checkpoint mine has an ordinary door");
				add_stuck_object(&Objects[slot], Walls[door].segnum, Walls[door].sidenum);
				require(Num_stuck_objects == 1, "actual door retains the saved flare association");
			}
		}
		if (dynamic) {
			int morph_slot = -1;
			for (int slot = 1; slot <= Highest_object_index; ++slot)
				if (slot != robot_index && Objects[slot].type == OBJ_ROBOT && !Robot_info[Objects[slot].id].boss_flag) {
					morph_slot = slot;
					break;
				}
			require(morph_slot >= 0, "runtime checkpoint has a second robot for an active morph");
			init_ai_object(morph_slot, AIB_STATION, Objects[morph_slot].segnum);
			const short saved_indices[] = { 128, -129, 256, SHRT_MAX, SHRT_MIN, 0, 127 };
			Objects[morph_slot].ctype.ai_info.cur_path_index = saved_indices[scenario];
			morph_start(&Objects[morph_slot]);
			do_morph_frame(&Objects[morph_slot]);
			require(find_morph_data(&Objects[morph_slot]) != nullptr, "save a partially advanced real morph");
			controlcen_death_silence = F1_0 + scenario;
			for (int segment = 0; segment <= Highest_segment_index; ++segment)
				Automap_visited[segment] = (segment + scenario) % 3 == 0;
			Automap_visited[ConsoleObject->segnum] = 1;
			const auto *secrets = secret_area_get_state();
			require(secret_area_total(secrets) > 0, "runtime checkpoint mine has discovered-secret regions");
			for (int i = 0; i < secret_area_total(secrets); ++i)
				if ((i + scenario) % 2 == 0)
					secret_area_note_segment_entered(secrets->segments[secrets->secrets[i].segment_offset]);
			reset_special_effects_to_time(GameTime64);
			int effect_index = -1;
			for (int effect = 0; effect < Num_effects; ++effect)
				if (Effects[effect].changing_wall_texture > 0 && Effects[effect].vc.num_frames > 1 && !(Effects[effect].flags & EF_CRITICAL)) {
					effect_index = effect;
					break;
				}
			require(effect_index >= 0, "runtime checkpoint has an animated wall effect");
			auto &effect = Effects[effect_index];
			effect.frame_count = effect.vc.num_frames - 1;
			effect.time_left = 1;
			effect.flags |= (scenario & 1) ? EF_STOPPED : EF_ONE_SHOT;
			effect.segnum = (scenario & 1) ? -1 : 0;
			effect.sidenum = 0;
			effect.dest_bm_num = 1;
			Segments[0].sides[0].tmap_num2 = effect.changing_wall_texture;
			effect_apply_bitmap_state(effect_index);
			const fix64 wide = (1LL << 40) + scenario;
			game_set_fusion_next_sound_time(GameTime64 + (scenario & 1 ? -wide : F1_0 / 8));
			fuelcen_set_last_sound_time(GameTime64 + (scenario & 1 ? wide : -F1_0 / 4));
			collide_set_collision_delay_last_play_time(GameTime64 - wide);
			Believed_player_pos = ConsoleObject->pos;
			Believed_player_pos.x += F1_0;
			Believed_player_pos.y -= F1_0 / 2;
			Believed_player_pos.z += F1_0 / 4;
			Num_awareness_events = 1;
			Awareness_events[0].segnum = ConsoleObject->segnum;
			Awareness_events[0].type = PA_WEAPON_ROBOT_COLLISION;
			Awareness_events[0].pos = Believed_player_pos;
			for (int slot = 0; slot < MAX_MORPH_OBJECTS; ++slot) {
				auto &morph = morph_objects[slot];
				if (morph.obj && morph.obj->signature == morph.Morph_sig && morph.obj->type != OBJ_NONE) {
					morph.morph_save_phys_info.velocity = { F1_0, -2 * F1_0, 3 * F1_0 };
					morph.morph_save_phys_info.thrust = { -F1_0, 2 * F1_0, -3 * F1_0 };
					morph.morph_save_phys_info.rotvel = { F1_0 / 4, -F1_0 / 8, F1_0 / 16 };
					morph.morph_save_phys_info.rotthrust = { -F1_0 / 4, F1_0 / 8, -F1_0 / 16 };
				}
			}
		}
		require(save_checkpoint(filename, description), "write native hide/follow checkpoint");
		if (dynamic) {
			// The real save thumbnail marks visible automap segments before writing
			// Compare the state actually serialized by native D1, before any restore
			const std::string expected = checkpoint_dynamic_state().dump(2) + "\n";
			write_fixture((std::string(filename) + ".runtime.json").c_str(), bytes(expected.begin(), expected.end()));
		}
#endif
		if (dynamic) {
			game_set_fusion_next_sound_time(123);
			fuelcen_set_last_sound_time(456);
			collide_set_collision_delay_last_play_time(789);
		}
		restore(filename);
		if (dynamic) {
#ifdef DXX_BUILD_DESCENT_II
			const std::string expected_path = "checkpoints/" + std::string(filename) + ".runtime.json";
#else
			const std::string expected_path = std::string(filename) + ".runtime.json";
#endif
			PHYSFS_file *expected_file = PHYSFS_openRead(expected_path.c_str());
			require(expected_file != nullptr, "open pre-save dynamic state evidence");
			std::string expected(static_cast<size_t>(PHYSFS_fileLength(expected_file)), '\0');
			require(!expected.empty() && PHYSFS_readBytes(expected_file, &expected[0], expected.size()) == static_cast<PHYSFS_sint64>(expected.size()) && PHYSFS_close(expected_file), "read complete pre-save dynamic state");
			const json actual = checkpoint_dynamic_state();
			const std::string evidence = actual.dump(2) + "\n";
			write_fixture((std::string(filename) + ".restored.json").c_str(), bytes(evidence.begin(), evidence.end()));
			require(actual == json::parse(expected), "checkpoint preserves pre-save morph, stuck flare, effect, reactor and cadence state");
			char roundtrip[] = "dynamic-roundtrip.sav", roundtrip_description[] = "Dynamic runtime";
			require(save_checkpoint(roundtrip, roundtrip_description), "save imported runtime state through the ordinary game serializer");
			if (scenario == 0) {
				auto &morph = morph_objects[0];
				require(morph.obj, "native checkpoint contains an active morph");
				const int unused_part = Polygon_models[morph.obj->rtype.pobj_info.model_num].n_models;
				require(unused_part < MAX_SUBMODELS && !morph.submodel_active[unused_part], "native morph checkpoint has an unused part");
				morph.n_morphing_points[unused_part] = 3;
				morph.submodel_startpoints[unused_part] = 46;
				char reused[] = "reused-morph.sav";
				require(save_checkpoint(reused, roundtrip_description), "write an older-style reused morph slot");
#ifdef DXX_BUILD_DESCENT_II
				require(state_restore_all_sub(reused, 0), "restore a native D2 save with bounded stale morph counters");
#else
				require(state_restore_all_sub(reused), "restore a native D1 save with bounded stale morph counters");
#endif
				require(morph_objects[0].n_morphing_points[unused_part] == 0 && morph_objects[0].submodel_startpoints[unused_part] == 0 &&
				            checkpoint_dynamic_state() == actual,
				        "native restore canonicalizes only unused morph data");
				PHYSFS_file *file = PHYSFS_openRead(roundtrip);
				require(file != nullptr, "open current save for cadence legacy control");
				bytes legacy(static_cast<size_t>(PHYSFS_fileLength(file)));
				require(PHYSFS_readBytes(file, legacy.data(), legacy.size()) == static_cast<PHYSFS_sint64>(legacy.size()) && PHYSFS_close(file), "read complete cadence legacy control");
				remove_checkpoint_epoch(legacy);
#ifdef DXX_BUILD_DESCENT_II
				remove_saved_asset_identity(legacy);
				legacy.resize(legacy.size() - CADENCE_RUNTIME_DISK_BYTES - 4); // Guidebot mode follows cadence
				set_int(legacy, 4, CADENCE_D2_SAVE_VERSION - 1);
#else
				legacy.resize(legacy.size() - 8 - EXPLODING_WALL_RUNTIME_DISK_BYTES - CADENCE_RUNTIME_DISK_BYTES);
				set_int(legacy, 4, CADENCE_D1_SAVE_VERSION - 1);
#endif
				char legacy_name[] = "cadence-prior-format.sav";
				write_fixture(legacy_name, legacy);
#ifdef DXX_BUILD_DESCENT_II
				require(!state_restore_all_sub(legacy_name, 0) && checkpoint_dynamic_state() == actual,
				        "pre-identity imported format is rejected before replacing native runtime state");
				state_restore_take_menu_request();
#else
				require(state_restore_all_sub(legacy_name), "restore prior D1 format without cadence clocks");
				json expected_legacy = actual;
				expected_legacy["cadence_clock_deltas"] = { 0, 0, 0 };
				require(checkpoint_dynamic_state() == expected_legacy, "legacy restore resets only unavailable cadence state");
#endif
#ifdef DXX_BUILD_DESCENT_II
				require(state_restore_all_sub(roundtrip, 0), "restore current D2 cadence record after a legacy load");
#else
				require(state_restore_all_sub(roundtrip), "restore current D1 cadence record after a legacy load");
#endif
				require(checkpoint_dynamic_state() == actual, "current save restores complete cadence state after a legacy load");
			}
#ifdef DXX_BUILD_DESCENT_II
			if (scenario == 0) {
				PHYSFS_file *file = PHYSFS_openWrite("d1-ai-storage.bin");
				require(file != nullptr, "open original AI storage fixture");
				d1_in_d2_ai_write_saved_storage(file);
				require(PHYSFS_close(file), "finish original AI storage fixture");
				file = PHYSFS_openRead("d1-ai-storage.bin");
				require(file != nullptr, "read original AI storage fixture");
				bytes storage(static_cast<size_t>(PHYSFS_fileLength(file)));
				require(storage.size() == 4 + classic_object_capacity * 16 &&
				            PHYSFS_readBytes(file, storage.data(), storage.size()) == static_cast<PHYSFS_sint64>(storage.size()) && PHYSFS_close(file),
				        "original AI extension contains every local slot");
				for (int malformed = 0; malformed < 3; ++malformed) {
					auto damaged = storage;
					if (malformed == 0) damaged.pop_back();
					else if (malformed == 1) set_int(damaged, 0, classic_object_capacity - 1);
					else set_short(damaged, 4 + Players[Player_num].objnum * 16, 1);
					write_fixture("d1-ai-storage-invalid.bin", damaged);
					file = PHYSFS_openRead("d1-ai-storage-invalid.bin");
					require(file && !d1_in_d2_ai_read_saved_storage(file, 0, 1) && PHYSFS_close(file),
					        "reject truncated storage, wrong capacity and AI data on a non-AI object");
					require(checkpoint_dynamic_state() == actual, "invalid AI extension does not partially apply");
				}
				auto swapped = storage;
				std::reverse(swapped.begin(), swapped.begin() + 4);
				for (size_t offset = 4; offset < swapped.size(); offset += 16) {
					std::reverse(swapped.begin() + offset, swapped.begin() + offset + 2);
					std::reverse(swapped.begin() + offset + 2, swapped.begin() + offset + 4);
					for (int field = 4; field < 16; field += 4)
						std::reverse(swapped.begin() + offset + field, swapped.begin() + offset + field + 4);
				}
				write_fixture("d1-ai-storage-swapped.bin", swapped);
				d1_in_d2_ai_reset_saved_storage();
				file = PHYSFS_openRead("d1-ai-storage-swapped.bin");
				require(file && d1_in_d2_ai_read_saved_storage(file, 1, 1) && PHYSFS_close(file) && checkpoint_dynamic_state() == actual,
				        "opposite-endian extension restores all original AI storage");
				file = PHYSFS_openWrite("d1-boss-damage.bin");
				require(file != nullptr, "open boss-damage extension fixture");
				d1_in_d2_ai_write_boss_saved_state(file);
				require(PHYSFS_close(file), "finish boss-damage extension fixture");
				file = PHYSFS_openRead("d1-boss-damage.bin");
				bytes boss_storage(8);
				require(file && PHYSFS_fileLength(file) == 8 && PHYSFS_readBytes(file, boss_storage.data(), 8) == 8 && PHYSFS_close(file),
				        "read the complete boss-damage extension");
				write_fixture("d1-boss-damage-invalid.bin", bytes(boss_storage.begin(), boss_storage.end() - 1));
				file = PHYSFS_openRead("d1-boss-damage-invalid.bin");
				require(file && !d1_in_d2_ai_read_boss_saved_state(file, 0, 1) && PHYSFS_close(file) && checkpoint_dynamic_state() == actual,
				        "truncated boss-damage extension cannot partially apply");
				std::reverse(boss_storage.begin(), boss_storage.begin() + 4);
				std::reverse(boss_storage.begin() + 4, boss_storage.end());
				write_fixture("d1-boss-damage-swapped.bin", boss_storage);
				d1_in_d2_ai_reset_boss_state();
				file = PHYSFS_openRead("d1-boss-damage-swapped.bin");
				require(file && d1_in_d2_ai_read_boss_saved_state(file, 1, 0) && PHYSFS_close(file) && boss_hit_state() == json::array({ 0, 0 }),
				        "boss-damage preflight reads opposite-endian data without applying it");
				file = PHYSFS_openRead("d1-boss-damage-swapped.bin");
				require(file && d1_in_d2_ai_read_boss_saved_state(file, 1, 1) && PHYSFS_close(file) && checkpoint_dynamic_state() == actual,
				        "opposite-endian boss-damage extension preserves the exact native integer");
				file = PHYSFS_openWrite("d1-trigger-storage.bin");
				require(file != nullptr, "open original trigger storage fixture");
				d1_in_d2_write_trigger_storage(file);
				require(PHYSFS_close(file), "finish original trigger storage fixture");
				file = PHYSFS_openRead("d1-trigger-storage.bin");
				bytes trigger_storage(4 + 2 * Num_triggers);
				require(file && PHYSFS_fileLength(file) == static_cast<PHYSFS_sint64>(trigger_storage.size()) &&
				            PHYSFS_readBytes(file, trigger_storage.data(), trigger_storage.size()) == static_cast<PHYSFS_sint64>(trigger_storage.size()) && PHYSFS_close(file),
				        "read complete source bytes for every active trigger");
				for (int invalid = 0; invalid < 3; ++invalid) {
					auto damaged = trigger_storage;
					if (invalid == 0) damaged.pop_back();
					else if (invalid == 1) set_int(damaged, 0, Num_triggers + 1);
					else Triggers[0].flags &= ~128;
					write_fixture("d1-trigger-storage-invalid.bin", damaged);
					file = PHYSFS_openRead("d1-trigger-storage-invalid.bin");
					require(file && !d1_in_d2_read_trigger_storage(file, 0, 1) && PHYSFS_close(file), "reject truncated, mismatched-count and foreign-core trigger extensions");
					if (invalid == 2) Triggers[0].flags |= 128;
					require(checkpoint_dynamic_state() == actual, "invalid trigger extension never partially applies");
				}
				std::reverse(trigger_storage.begin(), trigger_storage.begin() + 4);
				write_fixture("d1-trigger-storage-swapped.bin", trigger_storage);
				for (int trigger = 0; trigger < Num_triggers; ++trigger) Triggers[trigger].d1_saved = {};
				file = PHYSFS_openRead("d1-trigger-storage-swapped.bin");
				require(file && d1_in_d2_read_trigger_storage(file, 1, 0) && PHYSFS_close(file) && Triggers[0].d1_saved.type == 0,
				        "trigger preflight validates endian count without applying source bytes");
				file = PHYSFS_openRead("d1-trigger-storage-swapped.bin");
				require(file && d1_in_d2_read_trigger_storage(file, 1, 1) && PHYSFS_close(file) && checkpoint_dynamic_state() == actual,
				        "opposite-endian trigger extension restores the original signed bytes");
				file = PHYSFS_openRead(roundtrip);
				require(file != nullptr, "open current save for the prior-format control");
				bytes previous_format(static_cast<size_t>(PHYSFS_fileLength(file)));
				require(PHYSFS_readBytes(file, previous_format.data(), previous_format.size()) == static_cast<PHYSFS_sint64>(previous_format.size()) && PHYSFS_close(file),
				        "read the complete current save");
				// Version 38 uses the current object layout but has no asset identity
				remove_checkpoint_epoch(previous_format);
				remove_saved_asset_identity(previous_format);
				set_int(previous_format, 4, 38);
				char prior_path[] = "pre-identity-imported.sav";
				write_fixture(prior_path, previous_format);
				require(!state_restore_all_sub(prior_path, 0) && checkpoint_dynamic_state() == actual,
				        "legacy imported saves cannot replace state using unidentified runtime references");
				state_restore_take_menu_request();
			}
			d1_in_d2_ai_reset_saved_storage();
			d1_in_d2_ai_init_boss_for_ship();
			require(checkpoint_dynamic_state() != actual, "clearing original AI storage changes the saved-state comparison");
			require(state_restore_all_sub(roundtrip, 0), "reload runtime state through the ordinary D2 save path");
#else
			require(state_restore_all_sub(roundtrip), "reload runtime state through the ordinary D1 save path");
#endif
			require(checkpoint_dynamic_state() == actual, "ordinary save/reload retains the imported dynamic records");
			test_complete_save_endian(roundtrip, "dynamic-endian-" + std::to_string(scenario));
#ifdef DXX_BUILD_DESCENT_II
			const std::string endian_stem = "dynamic-endian-" + std::to_string(scenario);
			std::string native_source = endian_stem + "-source.sav", native_opposite = endian_stem + ".sav";
			restore(&native_source[0]);
			const auto native_expected = saved_world_snapshot(endian_stem + "-adapter-native");
			restore(&native_opposite[0]);
			const auto native_actual = saved_world_snapshot(endian_stem + "-adapter-opposite");
			const auto differences = json::diff(native_expected, native_actual);
			const std::string report = differences.dump(2) + "\n";
			write_fixture((endian_stem + "-adapter-differences.json").c_str(), bytes(report.begin(), report.end()));
			if (!differences.empty()) std::fprintf(stderr, "Native checkpoint endian import: %s\n", differences.front().dump().c_str());
			require(differences.empty(), "native checkpoint adapter preserves the complete opposite-endian world and SIM seed");
			require(state_restore_all_sub(roundtrip, 0), "resume the imported ordinary-save world after native endian controls");
#endif
			ConsoleObject = Viewer = &Objects[Players[Player_num].objnum];
			FrameTime = F1_0 / 64;
		}
#ifdef DXX_BUILD_DESCENT_II
		if (scenario == 0) {
			char supported_path[] = "supported-identity-imported.sav", supported_description[] = "Save identity versions";
			require(save_checkpoint(supported_path, supported_description), "write imported identity version fixture");
			const auto expected_state = checkpoint_dynamic_state();
			PHYSFS_file *file = PHYSFS_openRead(supported_path);
			require(file != nullptr, "open imported identity version fixture");
			bytes supported_format(static_cast<size_t>(PHYSFS_fileLength(file)));
			require(PHYSFS_readBytes(file, supported_format.data(), supported_format.size()) == static_cast<PHYSFS_sint64>(supported_format.size()) && PHYSFS_close(file),
			        "read complete imported identity version fixture");
			// Desktop saves from version 46 carry a supported asset identity
			for (const int incompatible_version : { 38, D1_IN_D2_SAVE_VERSION + 2 }) {
				require(!d1_in_d2_save_version_supported(incompatible_version), "fixture uses an unsupported imported save version");
				set_int(supported_format, 4, incompatible_version);
				write_fixture(supported_path, supported_format);
				require(!state_restore_all_sub(supported_path, 0) && checkpoint_dynamic_state() == expected_state,
				        "incompatible imported save versions are rejected without replacing the world");
				state_restore_take_menu_request();
			}
			set_int(supported_format, 4, D1_IN_D2_SAVE_VERSION);
			write_fixture(supported_path, supported_format);
			require(state_restore_all_sub(supported_path, 0), "current imported save version remains loadable");
			restore(filename);
		}
#endif
		json restored_weapons = json::array();
		for (int slot = 0; slot <= Highest_object_index; ++slot) {
			const object &shot = Objects[slot];
			if (shot.type != OBJ_WEAPON) continue;
			const auto &laser = shot.ctype.laser_info;
			require(laser.creation_framecount == 713 + scenario + shot.id &&
			            laser.hitobj_list[Players[0].objnum] == 1 && laser.hitobj_list[robot_index] == 1,
			        "native checkpoint preserves projectile creation frame and every prior hit");
			restored_weapons.push_back({ { "slot", slot }, { "id", shot.id }, { "creation_frame", laser.creation_framecount }, { "hits", std::vector<ubyte>(laser.hitobj_list, laser.hitobj_list + classic_object_capacity) }, { "position", vector(shot.pos) }, { "velocity", vector(shot.mtype.phys_info.velocity) }, { "size", shot.size }, { "life", shot.lifeleft } });
			if (shot.id == FUSION_ID) {
				require(shot.mtype.phys_info.flags & PF_PERSISTENT, "native Fusion is a persistent projectile");
				const fix shields = Objects[robot_index].shields;
				collide_robot_and_weapon(&Objects[robot_index], &Objects[slot], &Objects[robot_index].pos);
				require(Objects[robot_index].shields == shields, "restored persistent projectile cannot damage a previously hit robot again");
			}
		}
		require(restored_weapons.size() == (dynamic ? 4 : 3), "restore every native checkpoint projectile kind");
		const json restored_assets = asset_snapshot();
		require(restored_assets == fresh_assets, "checkpoint restore retains the complete level asset generation");
		const json restored_textures = texture_references();
		const json restored_triggers = snapshot_native_triggers();
		require(native_trigger_flags(0) == (TRIGGER_SHIELD_DAMAGE | TRIGGER_ENERGY_DRAIN |
		                                    ((scenario & 1) ? TRIGGER_ON : 0) |
		                                    ((scenario & 2) ? TRIGGER_ONE_SHOT : 0)),
		        "actual native checkpoint retains compound actions and independent source state");
		object &robot = Objects[robot_index];
		require(robot.ctype.ai_info.flags[4] == (scenario == 0 || scenario == 5), "checkpoint preserves native hide submode before any robot frame");
		require(PrimaryWeaponPickedUp == scenario % 2 && SecondaryWeaponPickedUp == (scenario / 2) % 2 &&
		            delayed_secondary_autoselect_weapon_index == scenario % 6 - 1,
		        "checkpoint preserves pending pickup and secondary selection state");
		require(delayed_primary_autoselect_weapon_index == (scenario == 6 ? 16 : scenario - 1),
		        "checkpoint preserves the pending primary selection, including native quad lasers");
		d_tick_count = 100;
		d_srand(0x1234);
		d_srand_fx(0x5678);
		const auto sim = d_rand_get_call_count(), fx = d_rand_get_stream_call_count(D_RNG_FX);
		json frames = json::array();
		for (int frame = 0; frame < 4; ++frame) {
			if (frame == 2) {
#ifndef DXX_BUILD_DESCENT_II
				require(save_checkpoint(resume, description), "write a native checkpoint during restored route execution");
#endif
				restore(resume);
				require(asset_snapshot() == fresh_assets, "mid-route checkpoint reload uses the same custom assets");
				require(snapshot_native_triggers() == restored_triggers, "mid-route checkpoint retains native action flags and links");
			}
			if (dynamic) {
				for (int slot = 0; slot <= Highest_object_index; ++slot)
					if (Objects[slot].control_type == CT_MORPH) {
						do_morph_frame(&Objects[slot]);
						require(!(Objects[slot].flags & OF_SHOULD_BE_DEAD), "restored morph progresses without deleting its robot");
					}
				do_special_effects();
			}
			do_ai_frame(&robot);
			const ai_static &aip = robot.ctype.ai_info;
			const ai_local &local = Ai_local_info[robot_index];
			// This endpoint reversal is specific to the authored level-1 route
			if (level == 1 && frame == 0 && (scenario == 3 || scenario == 4))
				require(aip.PATH_DIR == (scenario == 3 ? -1 : 1), "restored follow route reverses at a blocked endpoint");
			if (scenario == 0) {
				const vms_vector zero = {};
				require(aip.flags[4] == 1 && std::memcmp(&robot.mtype.phys_info.velocity, &zero, sizeof(zero)) == 0,
				        "restored hiding robot stays hidden across both checkpoint loads");
			}
			json path = json::array();
			for (int i = 0; i < aip.path_length; ++i) {
				require(aip.hide_index >= 0 && aip.hide_index + i < Point_segs_free_ptr - Point_segs, "restored frame route remains in shared path storage");
				const point_seg &point = Point_segs[aip.hide_index + i];
				path.push_back({ { "segment", point.segnum }, { "point", vector(point.point) } });
			}
			frames.push_back({ { "mode", local.mode }, { "behavior", aip.behavior }, { "submode", aip.flags[4] }, { "skip", aip.SKIP_AI_COUNT }, { "state", aip.CURRENT_STATE }, { "goal", aip.GOAL_STATE }, { "position", vector(robot.pos) }, { "velocity", vector(robot.mtype.phys_info.velocity) }, { "forward", vector(robot.orient.fvec) }, { "right", vector(robot.orient.rvec) }, { "up", vector(robot.orient.uvec) }, { "next_fire", local.next_fire }, { "last_seen", local.time_player_seen }, { "path_index", aip.cur_path_index }, { "path_direction", aip.PATH_DIR }, { "path", path }, { "sim_draws", d_rand_get_call_count() - sim }, { "fx_draws", d_rand_get_stream_call_count(D_RNG_FX) - fx } });
			frames.back()["object_physics"] = { +robot.size, +robot.mtype.phys_info.mass, +robot.mtype.phys_info.drag, +robot.shields, +robot.rtype.pobj_info.model_num };
			const auto diagnostics = capture_ai_diagnostics();
			frames.back()["ai_diagnostics"] = {
				{ "static_hash", diagnostics.robot_ai_static_state_hash }, { "local_hash", diagnostics.robot_ai_local_state_hash }, { "static_buckets", diagnostics.robot_ai_static_bucket_hashes }, { "local_buckets", diagnostics.robot_ai_local_bucket_hashes }, { "trace_hashes", diagnostics.robot_ai_static_trace_hashes }, { "follow_starts", diagnostics.robot_ai_static_trace_follow_starts }, { "follow_ends", diagnostics.robot_ai_static_trace_follow_ends }
			};
			if (dynamic) frames.back()["dynamic"] = checkpoint_dynamic_state();
			GameTime64 += FrameTime;
			++d_tick_count;
		}
		cases.push_back({ { "scenario", scenario }, { "textures", restored_textures }, { "triggers", restored_triggers }, { "assets", restored_assets }, { "weapons", restored_weapons }, { "frames", frames } });
		if (dynamic) {
			int morph_slot = -1;
			for (int slot = 0; slot <= Highest_object_index; ++slot)
				if (Objects[slot].control_type == CT_MORPH) morph_slot = slot;
			require(morph_slot >= 0, "resumed checkpoint still contains the active morph");
			object &morphing = Objects[morph_slot];
			int completion_frame = 0;
			while (morphing.control_type == CT_MORPH && completion_frame < 1024) {
				do_morph_frame(&morphing);
				++completion_frame;
				GameTime64 += FrameTime;
			}
			require(morphing.control_type == CT_AI && morphing.render_type == RT_POLYOBJ &&
			            !(morphing.flags & OF_SHOULD_BE_DEAD) && find_morph_data(&morphing) == nullptr,
			        "restored morph completes and returns the living robot to normal AI");
			int stuck_wall = -1, stuck_slot = -1;
			for (const auto &stuck : Stuck_objects)
				if (stuck.wallnum >= 0) {
					stuck_wall = stuck.wallnum;
					stuck_slot = stuck.objnum;
				}
			require(stuck_wall >= 0 && Num_stuck_objects == 1, "saved flare remains associated with its door");
			wall_open_door(&Segments[Walls[stuck_wall].segnum], Walls[stuck_wall].sidenum);
			wall_frame_process();
			require(Num_stuck_objects == 0 && Objects[stuck_slot].lifeleft == F1_0 / 4,
			        "opening the restored door retires its saved stuck flare");
			const physics_info &physics = morphing.mtype.phys_info;
			cases.back()["completed_runtime"] = {
				{ "morph_frame", completion_frame }, { "slot", morph_slot }, { "robot", { morphing.control_type, morphing.movement_type, morphing.render_type, morphing.ctype.ai_info.behavior } }, { "physics", { vector(physics.velocity), vector(physics.thrust), physics.mass, physics.drag, physics.brakes, vector(physics.rotvel), vector(physics.rotthrust), physics.turnroll, physics.flags } }, { "flare", { stuck_slot, +Objects[stuck_slot].lifeleft, Num_stuck_objects } }, { "dynamic", checkpoint_dynamic_state() }
			};
		}
	}
	json boss_checkpoints = json::array();
	if (level != 1) {
		for (int difficulty = 0; difficulty < NDL; ++difficulty) {
			for (int variant = 0; variant < 6; ++variant) {
				char base[] = "baseline.sav", filename[32];
				restore(base);
				int boss_slot = -1;
				for (int slot = 0; slot <= Highest_object_index; ++slot)
					if (Objects[slot].type == OBJ_ROBOT && Robot_info[Objects[slot].id].boss_flag)
						boss_slot = slot;
				require(boss_slot >= 0, "checkpoint fixture contains a native boss");
				const object original = Objects[boss_slot];
				const fix strength = Robot_info[original.id].strength;
				const fix health[] = { strength * 2, strength, strength / 2, 1, 0, -F1_0 };
				std::snprintf(filename, sizeof(filename), "boss-%d-%d.sav", difficulty, variant);
#ifndef DXX_BUILD_DESCENT_II
				Difficulty_level = difficulty;
				Objects[boss_slot].shields = health[variant];
				if (variant % 2 == 0) {
					Objects[boss_slot].shields += F1_0;
					require(!apply_damage_to_robot(&Objects[boss_slot], F1_0, Players[Player_num].objnum),
					        "apply actual nonlethal boss damage before native checkpoint save");
				}
				Objects[boss_slot].mtype.phys_info.mass += F1_0;
				Objects[boss_slot].mtype.phys_info.drag += 1;
				require(save_checkpoint(filename, description), "write native boss health and physics checkpoint");
#endif
				restore(filename);
				const object &boss = Objects[boss_slot];
				require(Difficulty_level == difficulty && boss.shields == health[variant],
				        "native checkpoint retains exact boss health at every difficulty, including over-default and dying values");
				require(boss.mtype.phys_info.mass == original.mtype.phys_info.mass + F1_0 &&
				            boss.mtype.phys_info.drag == original.mtype.phys_info.drag + 1 && boss.size == original.size,
				        "native checkpoint retains boss physics instead of copying definition defaults");
				require(boss_hit_state()[1] == (variant % 2 == 0 ? 1 : 0), "checkpoint retains actual boss damage history");
				const auto boss_state = [&]() {
					const object &saved = Objects[boss_slot];
					return json::array({ Difficulty_level, saved.type, saved.id, saved.shields,
					                     saved.mtype.phys_info.mass, saved.mtype.phys_info.drag, saved.size, boss_hit_state() });
				};
				const json expected_boss = boss_state();
				char roundtrip[] = "boss-roundtrip.sav", roundtrip_description[21] = "Boss re-save";
				require(save_checkpoint(roundtrip, roundtrip_description), "re-save native boss state through the ordinary game serializer");
				Objects[boss_slot].shields ^= 0x5a5a;
#ifdef DXX_BUILD_DESCENT_II
				require(state_restore_all_sub(roundtrip, 0), "reload native boss state through the ordinary D2 save path");
#else
				require(state_restore_all_sub(roundtrip), "reload native boss state through the ordinary D1 save path");
#endif
				const json restored_boss = boss_state();
				if (restored_boss != expected_boss)
					std::fprintf(stderr, "Boss re-save level=%d difficulty=%d variant=%d: expected=%s actual=%s\n",
					             level, difficulty, variant, expected_boss.dump().c_str(), restored_boss.dump().c_str());
				require(restored_boss == expected_boss, "ordinary re-save retains native boss health, physics and damage history exactly");
				boss_checkpoints.push_back({ difficulty, variant, boss_slot, boss.id, boss.shields,
				                             boss.mtype.phys_info.mass, boss.mtype.phys_info.drag, boss.size, boss_hit_state() });
			}
		}
	}
	FILE *output = std::fopen("frames.json", "wb");
	require(output != nullptr, "open restored frame trace");
	const std::string result = json({ { "fresh_textures", fresh_textures }, { "fresh_triggers", fresh_triggers }, { "fresh_assets", fresh_assets }, { "reactor_guns", fresh_reactor_guns }, { "hidden_reactors", fresh_hidden_reactors }, { "boss_checkpoints", boss_checkpoints }, { "cases", cases } }).dump(2) + "\n";
	require(std::fwrite(result.data(), 1, result.size(), output) == result.size(), "write complete restored frame trace");
	std::fclose(output);
#ifdef DXX_BUILD_DESCENT_II
	if (custom) test_custom_save_identity(stem, robot_index);
#endif
	std::puts("Restored robot frame trace passed");
}

// Exercise actual world transitions and each engine's ordinary save path.
// Timer-generated Return keys dismiss presentation; no production transition is mocked.
static void finish_campaign_game(int death)
{
	// Game-window close returns to the executable's event loop with longjmp
	// Keep its fixture landing frame free of C++ objects needing destruction
	if (!setjmp(LeaveEvents)) {
		if (death) DoPlayerDead();
		else PlayerFinishedLevel(0);
	}
}

static void test_campaign_menu_resume()
{
	const int no_render = GameArg.SysInputDemoNoRender;
	GameArg.SysInputDemoNoRender = 0;
	// Start from the menu each time, including the startup case with no menu
	// Keep the longjmp landing frame free of C++ objects needing destruction
	for (int iteration = 0; iteration != 2; ++iteration) {
		input_demo_set_skip_level_intro(1);
		StartNewGame(1);
		require(Game_wind && window_is_visible(Game_wind) && !game_is_time_paused(),
		        "ordinary game creation and return from menu resume simulation");
		if (!setjmp(LeaveEvents)) {
			window_close(Game_wind);
			require(false, "game-window closure returns to the event loop");
		}
		require(!Game_wind && window_get_front(), "game closure restores a menu after unlinking its window");
	}
	GameArg.SysInputDemoNoRender = no_render;
}

static void test_incomplete_endlevel_data()
{
	input_demo_set_skip_level_intro(1);
	StartNewGame(1);
	const auto presentation = flyout_metadata::presentation(Level_names[0], 1);
	const std::string source = presentation["file"];
	PHYSFS_file *file = PHYSFSX_openReadBuffered(source.c_str());
	endlevel_description data;
	require(file && endlevel_read_description(file, source.substr(source.size() - 3) == "txb", &data), "read real exterior fixture");
	PHYSFS_close(file);
	const std::string filename = flyout_metadata::with_extension(Level_names[0], "end");
	const auto text = [&] {
		return std::string(data.terrain) + "\n" + data.heightmap + "\n" + std::to_string(data.exit_x) + "," + std::to_string(data.exit_y) +
		       "\n" + std::to_string(data.heading) + "\n" + data.satellite + "\n" + std::to_string(data.satellite_heading) + "," +
		       std::to_string(data.satellite_pitch) + "\n" + std::to_string(data.satellite_size) + "\n" + std::to_string(data.station_heading) + "," + std::to_string(data.station_pitch) + "\n";
	};
	// A valid final mask row must be consumed before the next IFF chunk is parsed
	bytes masked = { 'F', 'O', 'R', 'M', 0, 0, 1, 40, 'P', 'B', 'M', ' ',
		             'B', 'M', 'H', 'D', 0, 0, 0, 20, 0, 64, 0, 64, 0, 0, 0, 0,
		             8, 1, 1, 0, 0, 0, 1, 1, 0, 64, 0, 64, 'B', 'O', 'D', 'Y', 0, 0, 1, 0 };
	for (int row = 0; row < 64; ++row) masked.insert(masked.end(), { 193, 3, 193, 255 });
	write_fixture("masked.bbm", masked);
	const auto original = data;
	std::strcpy(data.heightmap, "masked.bbm");
	const auto masked_text = text();
	write_fixture(filename.c_str(), bytes(masked_text.begin(), masked_text.end()));
	load_endlevel_data(1);
	require(input_demo_endlevel_trace_snapshot()["data_loaded"] == 1, "valid masked height map retains its fly-out");
	require(PHYSFS_delete(filename.c_str()) && PHYSFS_delete("masked.bbm"), "remove masked height fixture");
	data = original;
	const std::string valid = text();
	std::vector<std::pair<std::string, std::string>> cases = {
		{ "empty", "" }, { "truncated", "moon01.bbm\n" }, { "extra_field", valid + "extra\n" }, { "invalid_number", std::string(data.terrain) + "\n" + data.heightmap + "\n1,nope\n0\nsky.bbm\n0,0\n200\n0,0\n" }, { "overflow", std::string(data.terrain) + "\n" + data.heightmap + "\n1,1\n9999999999999999999999999999\nsky.bbm\n0,0\n200\n0,0\n" }
	};
	const auto saved = data;
	for (char *asset : { data.terrain, data.heightmap, data.satellite }) {
		std::strcpy(asset, "absent.bbm");
		cases.emplace_back("missing_asset", text());
		data = saved;
	}
	const auto height_bytes = read_save_fixture(saved.heightmap);
	write_fixture("trunc.bbm", bytes(height_bytes.begin(), height_bytes.begin() + height_bytes.size() / 2));
	std::strcpy(data.heightmap, "trunc.bbm");
	cases.emplace_back("truncated_iff", text());
	auto bad_run = height_bytes;
	bool mutated = false;
	for (size_t offset = 12; offset + 8 < bad_run.size();) {
		const auto size = endlevel_be32(bad_run.data() + offset + 4);
		if (!std::memcmp(bad_run.data() + offset, "BMHD", 4)) bad_run[offset + 18] = 1;
		if (!std::memcmp(bad_run.data() + offset, "BODY", 4) && size >= 2) {
			bad_run[offset + 8] = 129; // A 128-pixel repeat cannot fit in any supported terrain row
			mutated = true;
		}
		offset += 8 + size + (size & 1);
	}
	require(mutated, "corrupt a real height-map compression run");
	write_fixture("bad-run.bbm", bad_run);
	std::strcpy(data.heightmap, "bad-run.bbm");
	cases.emplace_back("invalid_bitmap_run", text());
	std::strcpy(data.heightmap, "broken.bbm");
	write_fixture("broken.bbm", { 'b', 'a', 'd' });
	cases.emplace_back("corrupt_heightmap", text());
	std::strcpy(data.heightmap, "shape.bbm");
	for (const auto shape : { std::make_pair(65, 65), std::make_pair(16, 32), std::make_pair(1, 1), std::make_pair(2, 2) }) {
		grs_bitmap bitmap = {};
		std::vector<ubyte> pixels(shape.first * shape.second, 3);
		gr_init_bitmap(&bitmap, BM_LINEAR, 0, 0, shape.first, shape.second, shape.first, pixels.data());
		char name[] = "shape.bbm";
		require(iff_write_bitmap(name, &bitmap, gr_palette) == IFF_NO_ERROR, "write height-map shape fixture");
		const auto fixture = text();
		write_fixture(filename.c_str(), bytes(fixture.begin(), fixture.end()));
		load_endlevel_data(1);
		require(input_demo_endlevel_trace_snapshot()["data_loaded"] == 0, "unsupported terrain shape/coordinates skip flyout");
	}
	for (const auto &entry : cases) {
		write_fixture(filename.c_str(), bytes(entry.second.begin(), entry.second.end()));
		load_endlevel_data(1);
		require(input_demo_endlevel_trace_snapshot()["data_loaded"] == 0, "incomplete optional exterior skips flyout");
		std::fprintf(stderr, "PASS exterior: %s\n", entry.first.c_str());
	}
	require(PHYSFS_delete(filename.c_str()) && PHYSFS_delete("shape.bbm") && PHYSFS_delete("broken.bbm") && PHYSFS_delete("trunc.bbm") && PHYSFS_delete("bad-run.bbm"), "remove malformed exterior fixtures");
	load_endlevel_data(1);
	require(input_demo_endlevel_trace_snapshot()["data_loaded"] == 1, "valid scenery recovers after malformed files");
	for (const char *kind : { "solid", "out_of_range", "disconnected", "cycle" }) {
		input_demo_set_skip_level_intro(1);
		StartNewGame(1);
		for (int segment = 0; segment < 3; ++segment)
			for (auto &child : Segments[segment].children) child = -1;
		if (std::strcmp(kind, "solid")) Segments[0].children[0] = 1;
		if (!std::strcmp(kind, "out_of_range")) Segments[0].children[0] = Highest_segment_index + 1;
		if (!std::strcmp(kind, "cycle")) {
			for (int segment = 0; segment < 3; ++segment) {
				Segments[segment].children[0] = (segment + 1) % 3;
				Segments[segment].children[Side_opposite[0]] = (segment + 2) % 3;
			}
		}
		obj_relink(ConsoleObject - Objects, 0);
		compute_segment_center(&ConsoleObject->pos, &Segments[0]);
		vms_vector destination, heading;
		compute_center_point_on_side(&destination, &Segments[0], 0);
		vm_vec_normalized_dir(&heading, &destination, &ConsoleObject->pos);
		vm_vec_sub(&ConsoleObject->last_pos, &ConsoleObject->pos, &heading);
		endlevel_route route;
		require(endlevel_validate_route(0, 0, &route) != nullptr, "malformed tunnel is rejected");
		Control_center_destroyed = 1;
		input_demo_set_skip_level_intro(1);
		start_endlevel_sequence();
		require(!Endlevel_sequence && Current_level_num == 2, "invalid tunnel still completes the actual level");
		std::fprintf(stderr, "PASS tunnel completion: %s\n", kind);
	}
}

#ifdef OGL
static void test_endlevel_resource_lifetime()
{
	// This isolated draw precedes the level's normal palette activation
	gr_palette_load(gr_palette);
	const auto render_stars = [] {
		gr_set_current_canvas(nullptr);
		glClearColor(0, 0, 0, 1);
		glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
		g3_start_frame();
		vms_vector eye = {};
		vms_matrix orientation = vmd_identity_matrix;
		g3_set_view_matrix(&eye, &orientation, F1_0);
		draw_stars();
		g3_end_frame();
		bytes pixels(SWIDTH * SHEIGHT * 3);
		glPixelStorei(GL_PACK_ALIGNMENT, 1);
		GLint draw_buffer = 0, read_buffer = 0;
		glGetIntegerv(GL_DRAW_BUFFER, &draw_buffer);
		glGetIntegerv(GL_READ_BUFFER, &read_buffer);
		glReadBuffer(draw_buffer);
		glReadPixels(0, 0, SWIDTH, SHEIGHT, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());
		glReadBuffer(read_buffer);
		const auto error = glGetError();
		const auto visible = std::count_if(pixels.begin(), pixels.end(), [](ubyte value) { return value != 0; });
		std::fprintf(stderr, "Starfield render: GL error=%u nonzero channels=%zu\n", unsigned(error), size_t(visible));
		require(error == GL_NO_ERROR, "native endlevel starfield rendering has no GL errors");
		require(visible != 0, "native endlevel starfield produces visible pixels");
		return pixels;
	};
	const auto original = render_stars();
	const auto sim_count = d_rand_get_call_count();
	unsigned int sim_state = 0;
	require(d_rand_get_state(&sim_state), "observe starfield SIM state");
	nlohmann::json receipt = nlohmann::json::array();
	for (int session = 0; session < 2; ++session) {
		const auto pixels = render_stars();
		const auto fx_count = d_rand_get_stream_call_count(D_RNG_FX);
		unsigned int fx_state = 0;
		require(d_rand_get_stream_state(D_RNG_FX, &fx_state), "observe starfield FX state");
		for (int reload = 0; reload < 3; ++reload) {
			// The resource teardown/reload used by gamedata_close/gamedata_init
			free_endlevel_data();
			init_endlevel();
			unsigned int current_sim = 0, current_fx = 0;
			require(d_rand_get_state(&current_sim) && current_sim == sim_state && d_rand_get_call_count() == sim_count,
			        "endlevel resource reload preserves SIM state and draw count");
			require(d_rand_get_stream_state(D_RNG_FX, &current_fx) && current_fx == fx_state &&
			            d_rand_get_stream_call_count(D_RNG_FX) == fx_count,
			        "endlevel resource reload does not regenerate the session starfield");
			require(render_stars() == pixels, "endlevel resource reload preserves every rendered starfield pixel");
			receipt.push_back({ { "session", session }, { "reload", reload }, { "sim_draws", 0 }, { "fx_draws", 0 }, { "pixels_equal", true } });
		}
		if (!session) {
			close_game();
			free_endlevel_data();
			init_endlevel();
			require(d_rand_get_stream_call_count(D_RNG_FX) - fx_count == 1500,
			        "engine teardown and reentry generate exactly one new 500-star field");
			init_game();
			require(render_stars() != original, "new engine session owns freshly generated star positions");
		}
	}
	const std::string output = receipt.dump(2) + "\n";
	write_fixture("starfield-lifetime.json", bytes(output.begin(), output.end()));
}
#endif

static void write_endlevel_lifetime_trace()
{
	using nlohmann::json;
	json trace = json::array();
	test_incomplete_endlevel_data();
	int run_number = 0;
	for (const int level : { 1, 2, 1 }) {
		input_demo_set_skip_level_intro(1);
		StartNewGame(level);
		require(Game_wind != nullptr, "rendered flyout has an actual game window");
		const auto loaded = input_demo_endlevel_trace_snapshot();
		require(loaded["data_loaded"] == 1, "actual campaign mine has rendered endlevel data");
		const int exit = loaded["exit_segment"];
		int approach = -1;
		for (const auto child : Segments[exit].children)
			if (child >= 0) approach = child;
		require(approach >= 0, "actual mine exit has an approach cell");
		if (run_number == 2) {
			Segments[0].children[0] = -2;
			load_endlevel_data(level);
			require(input_demo_endlevel_trace_snapshot()["exit_segment"] == 0, "multiple-opening fixture selects the decoy while loading");
		}
		object &ship = *ConsoleObject;
		obj_relink(&ship - Objects, approach);
		compute_segment_center(&ship.pos, &Segments[approach]);
		vms_vector destination, heading;
		compute_segment_center(&destination, &Segments[exit]);
		vm_vec_normalized_dir(&heading, &destination, &ship.pos);
		vm_vector_2_matrix(&ship.orient, &heading, nullptr, nullptr);
		vm_vec_sub(&ship.last_pos, &ship.pos, &heading);
		ship.mtype.phys_info.velocity = {};
		ship.mtype.phys_info.thrust = {};
		Players[0].homing_object_dist = -F1_0;
		Control_center_destroyed = 1;
		d_srand(9341);
		// Vary cosmetic randomness and rendering load; SIM must stay untouched
		d_srand_stream(D_RNG_FX, 9342 + run_number);
		const auto sim = d_rand_get_call_count(), fx = d_rand_get_stream_call_count(D_RNG_FX);
		unsigned int sim_state = 0, observed_sim_state = 0;
		require(d_rand_get_state(&sim_state), "flyout SIM isolation check requires observable RNG state");
		json run = { { "level", level }, { "before", input_demo_endlevel_trace_snapshot() }, { "frames", json::array() } };
		run["render_passes_per_frame"] = run_number;
		run["fx_seed"] = 9342 + run_number;
		run["sim_state"] = sim_state;
		input_demo_set_skip_level_intro(1);
		std::fprintf(stderr, "Start rendered exit: level=%d approach=%d exit=%d\n", level, approach, exit);
		start_endlevel_sequence();
		std::fprintf(stderr, "Rendered exit entered phase %d\n", Endlevel_sequence);
		require(Endlevel_sequence == 1, "actual exit enters the rendered flythrough");
		require(input_demo_endlevel_trace_snapshot()["exit_segment"] == exit, "flyout uses its own reachable exterior");
		require(d_rand_get_state(&observed_sim_state) && observed_sim_state == sim_state && d_rand_get_call_count() == sim, "starting the exit animation leaves SIM RNG untouched");
		char active[] = "active-flyout.sav", description[21] = "Active flyout";
		const auto pause_before_save = game_is_time_paused();
		stop_time(); // The native save subroutine balances its caller's pause on every exit
		require(!state_save_all_sub(active, description), "active flyouts cannot create incomplete gameplay checkpoints");
		require(game_is_time_paused() == pause_before_save, "rejected flyout save balances only its caller's pause");
		unsigned phases = 0;
		bool explosion_seen = false;
		bool off_grid_rendered = false;
		for (int frame = 0; frame < 900 && Endlevel_sequence; ++frame) {
			FrameTime = F1_0 / 60;
			GameTime64 += FrameTime;
			phases |= 1u << Endlevel_sequence;
			const int previous_phase = Endlevel_sequence;
			do_endlevel_frame();
#ifdef OGL
			if (!off_grid_rendered && Endlevel_sequence == 3) {
				const auto position = Viewer->pos;
				const auto height = height_array, light = light_array;
				const int width = grid_w, depth = grid_h;
				for (const int right : { -1, 1 })
					for (const int forward : { -1, 1 }) {
						Viewer->pos = mine_ground_exit_point;
						vm_vec_scale_add2(&Viewer->pos, &surface_orient.rvec, right * 5120 * F1_0);
						vm_vec_scale_add2(&Viewer->pos, &surface_orient.fvec, forward * 5120 * F1_0);
						game_render_frame();
						require(height_array == height && light_array == light && grid_w == width && grid_h == depth,
						        "off-grid exterior rendering preserves terrain resource owners and dimensions");
						require(mine_tiles_drawn == -1, "every off-grid quadrant traverses all four mine tiles");
					}
				Viewer->pos = position;
				off_grid_rendered = true;
			}
#endif
			for (int pass = 0; pass < run_number && Endlevel_sequence; ++pass)
				game_render_frame();
			require(d_rand_get_state(&observed_sim_state) && observed_sim_state == sim_state && d_rand_get_call_count() == sim,
			        "flyout effects and rendering must not consume or reseed SIM RNG");
			if (Endlevel_sequence != previous_phase)
				std::fprintf(stderr, "Rendered exit frame %d: phase %d -> %d\n", frame, previous_phase, Endlevel_sequence);
			const auto state = input_demo_endlevel_trace_snapshot();
			explosion_seen |= state["explosion_playing"] != 0;
			json row = { { "state", state }, { "game_time", GameTime64 }, { "sim_draws", d_rand_get_call_count() - sim }, { "fx_draws", d_rand_get_stream_call_count(D_RNG_FX) - fx } };
			for (const auto entry : { std::make_pair("player", ConsoleObject), std::make_pair("viewer", Viewer) }) {
				const object &o = *entry.second;
				row[entry.first] = { { "slot", entry.second - Objects }, { "segment", o.segnum }, { "position", { o.pos.x, o.pos.y, o.pos.z } }, { "orientation", { o.orient.rvec.x, o.orient.rvec.y, o.orient.rvec.z, o.orient.uvec.x, o.orient.uvec.y, o.orient.uvec.z, o.orient.fvec.x, o.orient.fvec.y, o.orient.fvec.z } } };
			}
			run["frames"].push_back(std::move(row));
		}
		require(!Endlevel_sequence && Current_level_num == level + 1, "rendered flyout finishes through actual campaign travel");
		require(phases == 30 && explosion_seen, "flyout observes tunnel, lookback, outside, stopped and external explosion");
		run["next_level"] = Current_level_num;
		run["off_grid_quadrants"] = off_grid_rendered ? 4 : 0;
		std::fprintf(stderr, "Endlevel %d: %zu frames, all phases and external explosion\n", level, run["frames"].size());
		trace.push_back(std::move(run));
		++run_number;
	}
	const std::string output = trace.dump(2) + "\n";
	write_fixture("endlevel.json", bytes(output.begin(), output.end()));
}

static void write_death_sequence_trace(const char *filename = "death.json")
{
	using nlohmann::json;
	json trace = json::array();
	input_demo_set_skip_level_intro(1);
	StartNewGame(1);
	Players[0].lives = 5;
	const fix saved_frame = FrameTime;
	const std::string world_path = std::string(filename) + ".world.jsonl";
	char error[256] = {};
	bool native_content = true;
#ifdef DXX_BUILD_DESCENT_II
	native_content = d1_in_d2_use_d1_gameplay();
#endif
	require(input_demo_state_trace_start(world_path.c_str(), "fixture", native_content ? "d1" : "d2", Current_mission->filename, Current_level_num, Difficulty_level, "level_start", 12, error, sizeof(error)), "open death gameplay observation");
	const auto powerups = [] {
		int count = 0;
		for (int slot = 0; slot <= Highest_object_index; ++slot)
			if (Objects[slot].type == OBJ_POWERUP) ++count;
		return count;
	};
	const auto snapshot = [&](const char *phase, fix elapsed) {
		const auto sim = d_rand_get_call_count(), fx = d_rand_get_stream_call_count(D_RNG_FX);
		player_death_runtime_state state = {};
		player_death_get_runtime_state(&state);
		require(state.elapsed == elapsed && state.active == Player_is_dead && state.exploded == Player_exploded &&
		            state.eggs_dropped == Player_eggs_dropped && state.aborted == (Player_is_dead ? Death_sequence_aborted : 0),
		        "death observation follows the actual explosion clock and gameplay flags");
		if (!Player_is_dead)
			require(!state.saved_flags && !state.saved_control, "idle death observation excludes overwritten sequence history");
		require(input_demo_world_trace_write(static_cast<uint32_t>(trace.size()), nullptr, error, sizeof(error)), "observe actual death lifecycle in world stream");
		require(sim == d_rand_get_call_count() && fx == d_rand_get_stream_call_count(D_RNG_FX), "death observation never consumes RNG");
		trace.push_back({ { "phase", phase }, { "dead", Player_is_dead }, { "exploded", Player_exploded }, { "dropped", Player_eggs_dropped }, { "lives", Players[0].lives }, { "hostages", Players[0].hostages_on_board }, { "powerups", powerups() } });
		trace.back()["runtime"] = { { "active", state.active }, { "exploded", state.exploded }, { "eggs_dropped", state.eggs_dropped }, { "aborted", state.aborted }, { "elapsed", state.elapsed }, { "saved_flags", state.saved_flags }, { "saved_control", state.saved_control } };
	};
	const auto advance = [](fix dt) {
		FrameTime = dt;
		GameTime64 += dt;
		dead_player_frame();
	};
	// Two real deaths with no intervening alive frame: respawn can occur inside
	// dead_player_frame, then the same simulation step can kill the new ship
	for (int death = 0; death < 2; ++death) {
		Players[0].hostages_on_board = 2;
		Players[0].primary_weapon_flags |= 1 << PLASMA_INDEX;
		Players[0].secondary_ammo[HOMING_INDEX] = 7;
		Players[0].secondary_weapon_flags |= 1 << HOMING_INDEX;
		Players[0].shields = -F1_0;
		const int saved_flags = ConsoleObject->flags, saved_control = ConsoleObject->control_type;
		start_player_death_sequence(ConsoleObject);
		require(Player_is_dead && Dead_player_camera != nullptr, "actual death starts its camera phase");
		snapshot("started", 0);
		require(trace.back()["runtime"]["saved_flags"] == saved_flags && trace.back()["runtime"]["saved_control"] == saved_control,
		        "death observation retains gameplay flags and control restored on respawn");
		char checkpoint[] = "active-death.sav", description[21] = "Active death";
		require(!state_save_all_sub(checkpoint, description), "active death cannot create an incomplete gameplay checkpoint");
		const int before = powerups();
		advance(3 * F1_0 / 2);
		require(!Player_exploded && !Player_eggs_dropped && Players[0].hostages_on_board == 2 && powerups() == before,
		        "each new death retains gear and hostages before its own explosion deadline");
		snapshot("before_explosion", 3 * F1_0 / 2);
		advance(F1_0 / 2);
		require(!Player_exploded && !Player_eggs_dropped, "death explosion waits through exact two-second boundary");
		snapshot("exact_deadline", 2 * F1_0);
		advance(1);
		require(Player_exploded && Player_eggs_dropped && Players[0].hostages_on_board == 0 && powerups() > before,
		        "death explosion drops real carried gear and clears hostages after two seconds");
		snapshot("exploded", 2 * F1_0 + 1);
		const int dropped = powerups();
		advance(F1_0 / 4);
		require(powerups() == dropped, "continued death phase does not duplicate gear drops");
		const int lives = Players[0].lives;
		// Respawn retains native D1 robot knowledge of the previous ship
		// Ordinary D2 deliberately refreshes that knowledge at new-ship entry
		for (int i = 0; i < MAX_AI_CLOAK_INFO; ++i) {
			Ai_cloak_info[i].last_time = -F1_0 - i;
			Ai_cloak_info[i].last_position = { i * F1_0, -F1_0, 3 * F1_0 };
		}
		const vms_vector death_position = ConsoleObject->pos;
		const fix64 respawn_time = GameTime64 + 1;
		Death_sequence_aborted = 1;
		advance(1);
		for (int i = 0; i < MAX_AI_CLOAK_INFO; ++i) {
			bool refresh = false;
#ifdef DXX_BUILD_DESCENT_II
			refresh = !d1_in_d2_use_d1_gameplay();
#endif
			const vms_vector expected = refresh ? death_position : vms_vector{ i * F1_0, -F1_0, 3 * F1_0 };
			require(Ai_cloak_info[i].last_time == (refresh ? respawn_time : -F1_0 - i) &&
			            !std::memcmp(&Ai_cloak_info[i].last_position, &expected, sizeof(expected)),
			        "actual respawn preserves native D1 cloak memory and refreshes ordinary D2");
		}
		require(!Player_is_dead && !Player_exploded && !Player_eggs_dropped && Players[0].lives == lives - 1,
		        "actual death dismissal respawns a live ship exactly once");
		require(powerups() == dropped, "death dismissal does not duplicate completed drops");
		snapshot("respawned", 0);
	}
	// Early dismissal must drop carried gear once even before the blast
	Players[0].primary_weapon_flags |= 1 << PLASMA_INDEX;
	Players[0].shields = -F1_0;
	start_player_death_sequence(ConsoleObject);
	const int before_abort = powerups(), lives_before_abort = Players[0].lives;
	Death_sequence_aborted = 1;
	snapshot("abort_pending", 0);
	advance(F1_0 / 4);
	require(!Player_is_dead && Players[0].lives == lives_before_abort - 1 && powerups() > before_abort,
	        "early death dismissal drops gear and respawns exactly once");
	snapshot("early_respawn", 0);
	const int after_abort = powerups();
	advance(F1_0 / 4);
	require(powerups() == after_abort && Players[0].lives == lives_before_abort - 1,
	        "alive frame after early dismissal does not repeat drops or death");
	FrameTime = saved_frame;
	input_demo_state_trace_stop();
	PHYSFS_file *world_file = PHYSFS_openRead(world_path.c_str());
	require(world_file != nullptr, "read actual death world trace");
	std::string world_text(static_cast<size_t>(PHYSFS_fileLength(world_file)), '\0');
	require(PHYSFS_readBytes(world_file, &world_text[0], world_text.size()) == static_cast<PHYSFS_sint64>(world_text.size()) && PHYSFS_close(world_file), "read complete death world records");
	std::istringstream world_lines(world_text);
	std::string world_line;
	json death_state;
	size_t observed = 0;
	while (std::getline(world_lines, world_line)) {
		const auto row = json::parse(world_line);
		if (row["type"] != "world_state") continue;
		if (row["state"].contains("death")) death_state = row["state"]["death"];
		require(observed < trace.size() && death_state == trace[observed]["runtime"], "complete world observation retains each actual death phase without camera history");
		++observed;
	}
	require(observed == trace.size(), "all actual death phases appear in the world trace");
	const std::string output = trace.dump(2) + "\n";
	write_fixture(filename, bytes(output.begin(), output.end()));
}

#ifdef DXX_BUILD_DESCENT_II
extern "C" void EnterSecretLevel(void);
static void advance_secret_flyout_frame()
{
	// Campaign completion closes the game through its ordinary event-loop jump
	if (!setjmp(LeaveEvents)) do_endlevel_frame();
}

static void write_fan_flyout_trace(const char *d2_directory, const char *mission_directory)
{
	const std::string hog = std::string(d2_directory) + "/descent2.hog";
	const std::string dxa = std::string(mission_directory) + "/ewithin.dxa";
	require(PHYSFS_mount(d2_directory, nullptr, 0) && PHYSFS_mount(hog.c_str(), nullptr, 0) &&
	            PHYSFS_mount(mission_directory, nullptr, 0) && PHYSFS_mount(dxa.c_str(), nullptr, 0),
	        "mount actual fan campaign and custom assets");
	char mission[] = "ewithin";
	require(load_mission_by_name(mission) && !EMULATING_D1 && Last_level == 26 && Last_secret_level == -6, "load anniversary Enemy Within");
	nlohmann::json results = nlohmann::json::array();
	for (const bool final_exit : { false, true }) {
		input_demo_set_skip_level_intro(1);
		StartNewGame(26);
		Control_center_destroyed = final_exit;
		EnterSecretLevel();
		require(Current_level_num == -6, "normal final-level secret travel enters The Grand Finale");
		int wall = -1;
		for (int i = 0; i < Num_walls; ++i)
			if (Walls[i].trigger < Num_triggers && Triggers[Walls[i].trigger].type == TT_EXIT) {
				wall = i;
				break;
			}
		require(wall >= 0, "Grand Finale has a normal exit trigger");
		const auto exit = Walls[wall];
		obj_relink(ConsoleObject - Objects, exit.segnum);
		compute_segment_center(&ConsoleObject->pos, &Segments[exit.segnum]);
		vms_vector target, heading;
		compute_center_point_on_side(&target, &Segments[exit.segnum], exit.sidenum);
		vm_vec_normalized_dir(&heading, &target, &ConsoleObject->pos);
		vm_vector_2_matrix(&ConsoleObject->orient, &heading, nullptr, nullptr);
		vm_vec_sub(&ConsoleObject->last_pos, &ConsoleObject->pos, &heading);
		Control_center_destroyed = final_exit;
		check_trigger_sub(exit.trigger, Player_num, 0);
		require(Endlevel_sequence == 1 && Current_level_num == -6, "actual secret exit trigger starts a rendered fly-out");
		const auto checkpoint = final_exit ? bytes{} : read_save_fixture(SECRETC_FILENAME);
		unsigned phases = 0;
		for (int frame = 0; frame < 2400 && Endlevel_sequence; ++frame) {
			FrameTime = F1_0 / 60;
			GameTime64 += FrameTime;
			phases |= 1u << Endlevel_sequence;
			advance_secret_flyout_frame();
			if (Endlevel_sequence) game_render_frame();
		}
		require(!Endlevel_sequence && phases == 30, "Grand Finale plays every fly-out phase and finishes");
		if (final_exit) require(!Game_wind, "destroyed final parent leads to the campaign ending after fly-out");
		else {
			require(Current_level_num == 26 && Game_wind && ConsoleObject->control_type == CT_FLYING && ConsoleObject->movement_type == MT_PHYSICS,
			        "fly-out returns to surviving parent with gameplay controls restored");
			require(checkpoint == read_save_fixture(SECRETC_FILENAME), "cinematic movement never overwrites revisitable secret checkpoint");
		}
		results.push_back({ { "case", final_exit ? "campaign_ending" : "secret_return" }, { "phases", phases }, { "level", Current_level_num }, { "game_window", Game_wind != nullptr } });
		std::fprintf(stderr, "PASS Grand Finale: %s\n", final_exit ? "campaign ending" : "secret return and checkpoint");
	}
	const std::string output = results.dump(2) + "\n";
	write_fixture("fan-flyouts.json", bytes(output.begin(), output.end()));
}
#endif

static void write_campaign_trace(const char *directory, const char *d2_directory, bool endlevel_only = false, bool death_only = false, const char *fan_mission = nullptr)
{
	using nlohmann::json;
	const std::string hog = std::string(directory) + "/DESCENT.HOG";
	require(PHYSFS_mount(directory, nullptr, 1) && PHYSFS_mount(hog.c_str(), nullptr, 1), "mount campaign resources");
	Game_mode = 0;
	GameArg.SndNoSound = GameArg.SndNoMusic = 1;
	GameArg.SysInputDemoNoRender = endlevel_only ? 0 : 1;
	GameArg.SysWindow = GameCfg.WindowMode = 1;
	GameCfg.AspectX = 4;
	GameCfg.AspectY = 3;
	GameCfg.TexFilt = 0;
	Game_screen_mode = SM(640, 480);
	digi_select_system(SDLAUDIO_SYSTEM);
#ifdef DXX_BUILD_DESCENT_II
	require(d1_in_d2_init_base_resources(1), "select native campaign resources");
#endif
	load_text();
	require(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) == 0 && gr_init(Game_screen_mode) == 0, "initialize campaign renderer");
	key_init();
	mouse_init();
	gr_use_palette_table("palette.256");
	gamefont_init();
	const auto startup_fx_count = d_rand_get_stream_call_count(D_RNG_FX);
	gamedata_init();
	if (endlevel_only)
		require(d_rand_get_stream_call_count(D_RNG_FX) - startup_fx_count == 1500,
		        "first resource initialization generates exactly one 500-star field");
#ifdef DXX_BUILD_DESCENT_II
	d1_in_d2_init_startup_bitmaps();
	char mission[] = "descent";
#else
	char mission[] = "";
#endif
	texmerge_init(10);
	init_game();
#ifdef OGL
	if (endlevel_only) test_endlevel_resource_lifetime();
#endif
	require(load_mission_by_name(mission), "select native campaign");
	Player_num = 0;
	N_players = 1;
	std::strcpy(Players[0].callsign, "campaign");
	Difficulty_level = 2;
	const SDL_TimerID timer = SDL_AddTimer(100, [](Uint32 interval, void *) -> Uint32 {
		static bool down = false;
		down = !down;
		SDL_Event event = {};
		event.type = down ? SDL_KEYDOWN : SDL_KEYUP;
		event.key.state = down ? SDL_PRESSED : SDL_RELEASED;
		event.key.keysym.sym = SDLK_RETURN;
		SDL_PushEvent(&event);
		return interval; }, nullptr);
	require(timer != 0, "start presentation dismissal timer");
	if (endlevel_only || death_only) {
		if (death_only) write_death_sequence_trace();
		else {
#ifdef DXX_BUILD_DESCENT_II
			if (fan_mission) write_fan_flyout_trace(d2_directory, fan_mission);
			else
#else
			(void) fan_mission;
#endif
				write_endlevel_lifetime_trace();
		}
		SDL_RemoveTimer(timer);
		return;
	}
	test_campaign_menu_resume();
	json trace = json::array();
	const auto clocks = [] {
		return json::array({ game_get_fusion_next_sound_time(), fuelcen_get_last_sound_time(), collide_get_collision_delay_last_play_time() });
	};
	const auto seed_clocks = [&] {
		GameTime64 = 20 * F1_0;
		game_set_fusion_next_sound_time(GameTime64 + F1_0 / 8);
		fuelcen_set_last_sound_time(GameTime64 - F1_0 / 4);
		collide_set_collision_delay_last_play_time(GameTime64 - 300);
		return clocks();
	};
	const auto snapshot = [&](const char *phase) {
		const player &p = Players[0];
		trace.push_back({ { "phase", phase }, { "level", Current_level_num }, { "score", p.score }, { "last_score", p.last_score }, { "lives", p.lives }, { "shields", p.shields }, { "energy", p.energy }, { "hostages", p.hostages_on_board }, { "rescued", p.hostages_rescued_total }, { "primary", p.primary_weapon_flags }, { "secondary", p.secondary_weapon_flags }, { "homing", p.secondary_ammo[HOMING_INDEX] }, { "triggers", snapshot_native_triggers() } });
		trace.back()["cadence_clocks"] = clocks();
		trace.back()["game_time"] = GameTime64;
		trace.back()["pending_awareness"] = Num_awareness_events;
		std::fprintf(stderr, "Campaign phase %s: level %d score %d lives %d\n", phase, Current_level_num, p.score, p.lives);
		std::fflush(stderr);
	};
	const auto first_use = [&](bool expired) {
		// Keep the campaign inventory intact while exercising the real consumers
		const player saved_player = Players[0];
		const auto saved_controls = Controls;
		const fix saved_frame = FrameTime, saved_charge = Fusion_charge;
		const fix64 saved_auto_fire = Auto_fire_fusion_cannon_time;
		const int saved_firing = Global_laser_firing_count;
		const json before = clocks();
		FrameTime = F1_0 / 64;
		Players[0].primary_weapon = FUSION_INDEX;
		Players[0].energy = 100 * F1_0;
		Fusion_charge = 0;
		Auto_fire_fusion_cannon_time = 0;
		Controls = {};
		Controls.fire_primary_state = 1;
		Num_awareness_events = 0;
		d_srand(12345);
		d_srand_stream(D_RNG_FX, 12346);
		const auto sim = d_rand_get_call_count(), fx = d_rand_get_stream_call_count(D_RNG_FX);
		FireLaser();
		require(Num_awareness_events == (expired ? 1 : 0), "transition retains native Fusion first-use awareness cadence");
		int station = -1;
		for (int segment = 0; segment <= Highest_segment_index; ++segment) {
#ifdef DXX_BUILD_DESCENT_II
			if (Segment2s[segment].special == SEGMENT_IS_FUELCEN) station = segment;
#else
			if (Segments[segment].special == SEGMENT_IS_FUELCEN) station = segment;
#endif
		}
		require(station >= 0, "campaign mine has a real refueling center");
		require(fuelcen_give_fuel(&Segments[station], F1_0) == fixmul(FrameTime, 25 * F1_0), "transition retains actual refueling energy rate");
		require(check_collision_delayfunc_exec() == (expired ? 1 : 0), "transition retains native collision first-use spawning gate");
		// Warmup awareness, its next gameplay deadline and the collision gate
		// each draw from SIM; the warmup deadline also gates overcharge damage
		const auto sim_draws = d_rand_get_call_count() - sim, fx_draws = d_rand_get_stream_call_count(D_RNG_FX) - fx;
		if (sim_draws != (expired ? 3u : 0u) || fx_draws != 0)
			std::fprintf(stderr, "First-use RNG: phase=%s expired=%d SIM=%u FX=%u clock=%lld\n", trace.back()["phase"].get<std::string>().c_str(), expired, sim_draws, fx_draws, static_cast<long long>(GameTime64));
		require(sim_draws == (expired ? 3u : 0u) && fx_draws == 0, "transition first-use cadence consumes exactly the native RNG draws");
		require(expired ? fuelcen_get_last_sound_time() == GameTime64 : clocks() == before, "transition either restarts expired cadence or preserves unexpired deadlines");
		trace.back()["first_use"] = { { "clocks", clocks() }, { "awareness", Num_awareness_events }, { "sim_draws", sim_draws }, { "fx_draws", fx_draws } };
		Players[0] = saved_player;
		Controls = saved_controls;
		FrameTime = saved_frame;
		Fusion_charge = saved_charge;
		Auto_fire_fusion_cannon_time = saved_auto_fire;
		Global_laser_firing_count = saved_firing;
	};
	json seeded = seed_clocks();
	input_demo_set_skip_level_intro(1);
	StartNewGame(1);
	require(GameTime64 == 0 && clocks() == seeded, "new game retains native cadence storage while rebasing level time");
	snapshot("normal_start");
	first_use(true);
	seeded = seed_clocks();
	input_demo_set_skip_level_intro(1);
	PlayerFinishedLevel(0);
	require(Current_level_num == 2 && GameTime64 == 0 && clocks() == seeded, "normal travel retains native cadence storage while rebasing level time");
	require(Num_awareness_events == 0, "normal travel retires pending awareness from the previous mine");
	snapshot("normal_exit");
	first_use(true);
	for (int secret = 0; secret < -Last_secret_level; ++secret) {
		const int origin = Secret_level_table[secret];
		input_demo_set_skip_level_intro(1);
		StartNewGame(origin);
		Players[0].score = 10234;
		Players[0].last_score = 1000;
		Players[0].shields = 125 * F1_0;
		Players[0].energy = 77 * F1_0;
		Players[0].hostages_on_board = 2;
		Players[0].lives = 3;
		Players[0].primary_weapon_flags = 1 | (1 << PLASMA_INDEX);
		Players[0].secondary_weapon_flags = 1 | (1 << HOMING_INDEX);
		Players[0].secondary_ammo[HOMING_INDEX] = 7;
		int trigger_index = -1;
		for (int i = 0; i < Num_triggers; ++i)
			if (native_trigger_flags(i) & TRIGGER_SECRET_EXIT) trigger_index = i;
		require(trigger_index >= 0, "campaign origin contains native secret trigger");
		seeded = seed_clocks();
		input_demo_set_skip_level_intro(1);
		check_trigger_sub(trigger_index, 0, 0);
		require(Current_level_num == -secret - 1, "native secret trigger reaches its exact destination");
		require(GameTime64 == 0 && clocks() == seeded, "secret entry retains native clocks across the new level epoch");
		snapshot("secret_entry");
		first_use(true);
		seed_clocks();
		char checkpoint[] = "campaign.sav", description[21] = "Native travel";
		require(state_save_all_sub(checkpoint, description), "save actual secret world");
		const json triggers_before = snapshot_native_triggers();
		Players[0].energy = 0;
#ifdef DXX_BUILD_DESCENT_II
		require(state_restore_all_sub(checkpoint, 0), "restore imported secret world through ordinary save path");
#else
		require(state_restore_all_sub(checkpoint), "restore native secret world through ordinary save path");
#endif
		require(snapshot_native_triggers() == triggers_before, "ordinary save restores complete native triggers");
		snapshot("secret_restore");
		first_use(false);
		seeded = seed_clocks();
		Control_center_destroyed = 0;
		DoPlayerDead();
		require(Current_level_num == -secret - 1 && Players[0].lives == 2, "intact secret death respawns in that secret");
		require(GameTime64 == 20 * F1_0 && clocks() == seeded, "intact death retains both native cadence clocks and the level epoch");
		snapshot("secret_respawn");
		first_use(false);
		seeded = seed_clocks();
		Control_center_destroyed = 1;
		input_demo_set_skip_level_intro(1);
		DoPlayerDead();
		require(Current_level_num == origin + 1 && Players[0].lives == 1, "destroyed secret death advances to next normal level");
		require(GameTime64 == 0 && clocks() == seeded, "destroyed-mine death retains native clocks across the next level epoch");
		snapshot("secret_destroyed_death");
		first_use(true);
		input_demo_set_skip_level_intro(1);
		StartNewGame(-secret - 1);
		seeded = seed_clocks();
		input_demo_set_skip_level_intro(1);
		PlayerFinishedLevel(0);
		require(Current_level_num == origin + 1, "ordinary secret exit advances using mission table without entry history");
		require(GameTime64 == 0 && clocks() == seeded, "secret exit retains native clocks across the normal level epoch");
		snapshot("secret_exit");
		first_use(true);
		input_demo_set_skip_level_intro(1);
		StartNewGame(-secret - 1);
		Players[0].lives = 1;
		finish_campaign_game(1);
		require(!Game_wind && Players[0].lives == 0, "last life in a secret closes the game");
		snapshot("last_life");
	}
	input_demo_set_skip_level_intro(1);
	StartNewGame(Last_level);
	Players[0].score = Players[0].last_score = 0;
	Players[0].shields = Players[0].energy = 0;
	Players[0].hostages_on_board = 0;
	Players[0].lives = 1;
	finish_campaign_game(0);
	require(!Game_wind, "native campaign completion closes the game");
	snapshot("campaign_end");
	SDL_RemoveTimer(timer);
	const std::string output = trace.dump(2) + "\n";
	write_fixture("campaign.json", bytes(output.begin(), output.end()));
#ifdef DXX_BUILD_DESCENT_II
	if (d2_directory) {
		const std::string d2_hog = std::string(d2_directory) + "/descent2.hog";
		require(PHYSFS_mount(d2_directory, nullptr, 0) && PHYSFS_mount(d2_hog.c_str(), nullptr, 0), "mount ordinary D2 persistence resources");
		char d2_mission[] = "d2";
		require(load_mission_by_name(d2_mission) && !d1_in_d2_use_d1_gameplay(), "select actual Counterstrike persistence control");
		input_demo_set_skip_level_intro(1);
		StartNewGame(1);
		require(Current_level_num == 1 && Highest_object_index > 10 && !d1_in_d2_use_d1_gameplay(), "ordinary D2 persistence has a real populated mine");
		json control = json::array();
		const auto ai_control = input_demo_ai_trace_snapshot();
		const json awareness_control = { { "highest_segment", Highest_segment_index },
			                             { "count", ai_control["Num_awareness_events"] },
			                             { "events", ai_control["awareness"] },
			                             { "believed_segment", ai_control["Believed_player_seg"] } };
		const std::string awareness_output = awareness_control.dump(2) + "\n";
		write_fixture("cadence-d2-awareness.json", bytes(awareness_output.begin(), awareness_output.end()));
		require(Num_awareness_events == 0, "D1 to D2 session switch retires pending awareness from the previous mine");
		for (int scenario = 0; scenario < 3; ++scenario) {
			GameTime64 = 20 * F1_0 + scenario;
			const fix64 saved_epoch = GameTime64;
			const fix64 wide = (1LL << 40) + scenario;
			const cadence_runtime_state saved = { GameTime64 + (scenario ? -wide : F1_0 / 8),
				                                  GameTime64 + (scenario ? wide : -F1_0 / 4), GameTime64 - wide };
			cadence_runtime_apply(&saved);
			const json expected = { saved.fusion - GameTime64, saved.refuel - GameTime64, saved.collision - GameTime64 };
			char name[] = "cadence-counterstrike.sav", description[21] = "D2 cadence control";
			require(state_save_all_sub(name, description), "save populated ordinary D2 cadence clocks");
			const cadence_runtime_state contaminated = { 123, 456, 789 };
			cadence_runtime_apply(&contaminated);
			GameTime64 = 80 * F1_0;
			require(state_restore_all_sub(name, 0) && GameTime64 == saved_epoch && !d1_in_d2_use_d1_gameplay(), "restore actual ordinary D2 save at its persisted epoch");
			const json restored = { game_get_fusion_next_sound_time() - GameTime64,
				                    fuelcen_get_last_sound_time() - GameTime64, collide_get_collision_delay_last_play_time() - GameTime64 };
			require(restored == expected, "ordinary D2 restores all three full-width cadence deadlines");
			control.push_back({ { "scenario", scenario }, { "level", Current_level_num }, { "objects", Highest_object_index + 1 }, { "clock_deltas", restored } });
		}
		const std::string result = control.dump(2) + "\n";
		write_fixture("cadence-d2.json", bytes(result.begin(), result.end()));
		write_death_sequence_trace("death-d2.json");
	}
#else
	(void) d2_directory;
#endif
	std::puts("Native campaign transition trace passed");
}

// Drive the real private briefing session through ordinary window events. No
// interpreter fields or production test callbacks are exposed by either engine.
static struct {
	std::string name;
	int pages;
	bool complete;
	bool visited;
	bool text_geometry = false;
	int expected_x = 0, expected_y = 0, expected_width = 640, expected_height = 480;
	nlohmann::json frames = nlohmann::json::array();
} Briefing_trace;

static int briefing_trace_event(d_event *event)
{
	if (event->type != EVENT_IDLE || Briefing_trace.visited)
		return 0;
	Briefing_trace.visited = true;
	window *wind = window_get_front();
	require(wind != nullptr, "briefing creates its real window");
	const auto &canvas = window_get_canvas(wind)->cv_bitmap;
	require(canvas.bm_x == Briefing_trace.expected_x && canvas.bm_y == Briefing_trace.expected_y &&
	            canvas.bm_w == Briefing_trace.expected_width && canvas.bm_h == Briefing_trace.expected_height,
	        "briefing fits its authored 4:3 display using the renderer pixel aspect");
	struct {
		event_type type;
		int keycode;
	} key = { EVENT_KEY_COMMAND, KEY_ENTER };
	d_event draw = { EVENT_WINDOW_DRAW };
	for (int page = 0; page < Briefing_trace.pages; ++page) {
		require(window_exists(wind), "briefing retains its window until the expected page");
		window_send_event(wind, reinterpret_cast<d_event *>(&key));
		for (int frame = 0; frame < 3; ++frame) {
			glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
			const float saved_font_x = FNTScaleX, saved_font_y = FNTScaleY;
			window_send_event(wind, &draw);
			require(FNTScaleX == saved_font_x && FNTScaleY == saved_font_y, "briefing restores menu and HUD font scaling after drawing");
			require(window_exists(wind), "valid briefing remains open while drawing");
			bytes pixels(SWIDTH * SHEIGHT * 3);
			glPixelStorei(GL_PACK_ALIGNMENT, 1);
			glReadBuffer(GL_BACK);
			glReadPixels(0, 0, SWIDTH, SHEIGHT, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());
			require(glGetError() == GL_NO_ERROR, "briefing draws with valid graphics resources");
			if (Briefing_trace.text_geometry) {
				int min_x = SWIDTH, max_x = -1;
				std::vector<int> row_starts;
				bool previous_row = false;
				for (int y = 0; y < SHEIGHT; ++y) {
					bool row = false;
					for (int x = 0; x < SWIDTH; ++x) {
						const auto offset = ((SHEIGHT - 1 - y) * SWIDTH + x) * 3;
						if (!(pixels[offset] || pixels[offset + 1] || pixels[offset + 2])) continue;
						row = true;
						min_x = (std::min) (min_x, x);
						max_x = (std::max) (max_x, x);
					}
					if (row && !previous_row) row_starts.push_back(y);
					previous_row = row;
				}
				// Ten M glyphs on each of two lines, over a solid black backdrop
				const int glyph_width = GAME_FONT->ft_widths['M' - GAME_FONT->ft_minchar];
				const float scale_x = canvas.bm_w / (320.0f * (GAME_FONT->ft_w / 7));
				const auto *glyph = GAME_FONT->ft_chars['M' - GAME_FONT->ft_minchar];
				int ink_left = glyph_width, ink_right = -1;
				for (int y = 0; y < GAME_FONT->ft_h; ++y)
					for (int x = 0; x < glyph_width; ++x)
						if (glyph[y * ((glyph_width + 7) / 8) + x / 8] & (0x80 >> (x % 8))) {
							ink_left = (std::min) (ink_left, x);
							ink_right = (std::max) (ink_right, x);
						}
				const int expected_width = 9 * static_cast<int>(glyph_width * scale_x) + static_cast<int>((ink_right - ink_left + 1) * scale_x);
				require(std::abs(max_x - min_x + 1 - expected_width) <= 2, "briefing glyphs follow canvas width, including fractional and non-square pixels");
				require(row_starts.size() == 2 && std::abs(row_starts[1] - row_starts[0] - canvas.bm_h / 30) <= 1,
				        "briefing line spacing follows canvas height");
			}
			for (int y = 0; y < SHEIGHT; ++y)
				for (int x = 0; x < SWIDTH; ++x) {
					const int top_y = SHEIGHT - 1 - y;
					if (x >= canvas.bm_x && x < canvas.bm_x + canvas.bm_w &&
					    top_y >= canvas.bm_y && top_y < canvas.bm_y + canvas.bm_h)
						continue;
					const auto offset = (y * SWIDTH + x) * 3;
					require(pixels[offset] == 0 && pixels[offset + 1] == 0 && pixels[offset + 2] == 0,
					        "briefing letterbox and pillarbox margins stay black");
				}
			const std::string stem = Briefing_trace.name + "-" + std::to_string(page) + "-" + std::to_string(frame);
			write_fixture((stem + ".rgb").c_str(), pixels);
#ifdef HAVE_LIBPNG
			png_image image = {};
			image.version = PNG_IMAGE_VERSION;
			image.width = SWIDTH;
			image.height = SHEIGHT;
			image.format = PNG_FORMAT_RGB;
			require(png_image_write_to_file(&image, (stem + ".png").c_str(), 0, pixels.data(), -SWIDTH * 3, nullptr) != 0,
			        "write briefing visual review artifact");
#endif
			Briefing_trace.frames.push_back(stem + ".rgb");
		}
		if (page + 1 == Briefing_trace.pages && !Briefing_trace.complete)
			key.keycode = KEY_ESC;
		window_send_event(wind, reinterpret_cast<d_event *>(&key));
	}
	require(!window_exists(wind), "briefing closes on completion or explicit interruption");
	return 1;
}

#ifdef DXX_BUILD_DESCENT_II
static bool Briefing_failure_closes, Briefing_failure_visited;

static int briefing_failure_event(d_event *event)
{
	if (event->type != EVENT_IDLE) return 0;
	require(!Briefing_failure_visited, "malformed briefing finishes in one driven event");
	Briefing_failure_visited = true;
	window *wind = window_get_front();
	struct {
		event_type type;
		int keycode;
	} key = { EVENT_KEY_COMMAND, KEY_ENTER };
	d_event draw = { EVENT_WINDOW_DRAW };
	window_send_event(wind, reinterpret_cast<d_event *>(&key));
	window_send_event(wind, &draw);
	if (Briefing_failure_closes)
		require(!window_exists(wind), "failed briefing resource closes the owned session");
	else {
		require(window_exists(wind), "bounded malformed command can still be dismissed");
		window_close(wind);
	}
	return 1;
}

static void test_briefing_failures()
{
	set_default_handler(briefing_failure_event);
	auto run = [](const char *filename, bool visited, bool closes) {
		Briefing_failure_visited = false;
		Briefing_failure_closes = closes;
		char name[PATH_MAX];
		std::snprintf(name, sizeof(name), "%s", filename);
		event_flush();
		do_briefing_screens(name, 2);
		require(Briefing_failure_visited == visited && !window_get_front(), "failed or malformed D1 briefing releases its window without D2 fallback");
	};
	run("missing.tex", false, false);
	write_fixture("broken.tex", { '$' });
	run("broken.tex", false, false);
	write_fixture("moon01.pcx", { 1, 2, 3 });
	run("owned.tex", false, false);
	require(PHYSFS_delete("moon01.pcx"), "remove malformed briefing background");
	const std::string portrait = "$S6\n$Bmissing\n$S99\n";
	write_fixture("broken.tex", bytes(portrait.begin(), portrait.end()));
	run("broken.tex", true, true);
	for (const std::string &command : { std::string("$"), std::string("$P"), std::string("$F"), std::string(";comment without newline"),
	                                    std::string("$R999999999999999999999999\nrobot"), std::string("$C999999999999999999999999\ncolor"),
	                                    "$N" + std::string(200, 'a') + "\n", std::string(3000, 'x') }) {
		const std::string script = "$S6\n" + command;
		write_fixture("broken.tex", bytes(script.begin(), script.end()));
		run("broken.tex", true, false);
	}
	set_default_handler(nullptr);
}
#endif

static void write_briefing_trace(const char *directory, const char *d2_directory)
{
	const std::string hog = std::string(directory) + "/DESCENT.HOG";
	require(PHYSFS_mount(directory, nullptr, 1) && PHYSFS_mount(hog.c_str(), nullptr, 1), "mount native briefing assets");
	if (d2_directory)
		require(PHYSFS_mount(d2_directory, nullptr, 1), "mount optional D2 installation");
	GameArg.SndNoSound = GameArg.SndNoMusic = 1;
	GameArg.SysWindow = GameCfg.WindowMode = 1;
	GameArg.DbgBpp = 32;
	GameCfg.AspectX = 3;
	GameCfg.AspectY = 4;
	GameCfg.TexFilt = 0;
	Game_screen_mode = SM(640, 480);
	digi_select_system(SDLAUDIO_SYSTEM);
#ifdef DXX_BUILD_DESCENT_II
	require(d1_in_d2_init_base_resources(1), "select D1 briefing content before initialization");
#endif
	load_text();
	require(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) == 0 && gr_init(Game_screen_mode) == 0, "initialize briefing renderer");
	key_init();
	mouse_init();
	event_init();
	gr_use_palette_table("palette.256");
	gamefont_init();
	gamedata_init();
#ifdef DXX_BUILD_DESCENT_II
	d1_in_d2_init_startup_bitmaps();
	char mission[] = "descent";
#else
	char mission[] = "";
#endif
	require(load_mission_by_name(mission), "select First Strike briefing metadata");
	set_default_handler(briefing_trace_event);
	auto run = [](const char *name, const char *filename, int level, int pages, bool complete, bool ending = false) {
		require(window_get_front() == nullptr, "prior briefing releases its window");
		Briefing_trace.name = name;
		Briefing_trace.pages = pages;
		Briefing_trace.complete = complete;
		Briefing_trace.visited = false;
		char file[PATH_MAX];
		std::snprintf(file, sizeof(file), "%s", filename);
		event_flush();
		if (ending) do_end_briefing_screens(file);
		else do_briefing_screens(file, level);
		require(Briefing_trace.visited && !window_get_front(), "owned briefing session enters and releases its window");
		std::fprintf(stderr, "Briefing case %s passed\n", name);
	};
	// Authored text exercises native source decoding as well as screen selection.
	run("registered-later", "briefing.txb", 2, 1, false);
	run("registered-secret", "briefing.txb", -1, 1, false);
	std::string script;
	for (int message = 1; message <= 40; ++message) {
		script += "$S" + std::to_string(message) + "\n";
		if (message == 6)
			script += "$R3\nSpider name must remain visible\n$P\n$Bendguy\nPortrait\n$P\n$Ndoor13\nDoor\n$P\n$Odoor13\nLooping bitmap\n$P\n";
		script += "$C2\nScreen " + std::to_string(message) + "\n$T40\nTab\tstop\n;hidden comment\n$$ dollar $; semicolon\n$F\n$F\n";
	}
	script += "$S99\n";
	write_fixture("owned.tex", bytes(script.begin(), script.end()));
	run("first", "owned.tex", 1, 5, true);
	run("commands", "owned.tex", 2, 5, true);
	run("later", "owned.tex", 6, 2, true);
	run("secret", "owned.tex", -2, 1, true);
	run("ending", "owned.tex", 0, 3, true, true);
	run("interrupted", "owned.tex", 2, 2, false);
	run("reopened", "owned.tex", 2, 5, true);
	// A loose mission-art override must beat the base archive, even with D2 present.
	grs_bitmap background = {};
	ubyte palette[768];
	require(pcx_read_bitmap("moon01.pcx", &background, BM_LINEAR, palette) == PCX_ERROR_NONE, "read source briefing art for mission override");
	for (int y = 0; y < background.bm_h; ++y)
		for (int x = 0; x < background.bm_w; ++x)
			background.bm_data[y * background.bm_rowsize + x] = static_cast<ubyte>((x / 8 + y / 8) % 128);
	require(pcx_write_bitmap("moon01.pcx", &background, palette) == PCX_ERROR_NONE, "write mission briefing art override");
	gr_free_bitmap_data(&background);
	run("override", "owned.tex", 2, 1, false);
	require(PHYSFS_delete("moon01.pcx"), "remove mission override before reopening baseline");
	run("after-override", "owned.tex", 2, 1, false);
#ifdef DXX_BUILD_DESCENT_II
	test_briefing_failures();
	set_default_handler(briefing_trace_event);
#endif
	run("after-failures", "owned.tex", 2, 1, false);
	const std::string wrap_script = "$S15\n$C2\n" + std::string(160, 'M') + "\n$S99\n";
	write_fixture("wrap.tex", bytes(wrap_script.begin(), wrap_script.end()));
	run("overflow", "wrap.tex", 9, 1, true);
	// Text geometry is checked independently of native/imported pixel parity
	const std::string metrics_script = "$S6\n$C2\nMMMMMMMMMM\nMMMMMMMMMM\n$S99\n";
	write_fixture("metrics.tex", bytes(metrics_script.begin(), metrics_script.end()));
	require(pcx_read_bitmap("moon01.pcx", &background, BM_LINEAR, palette) == PCX_ERROR_NONE, "read backdrop for text geometry");
	int black = -1;
	for (int i = 0; i < 256; ++i)
		if (!(palette[i * 3] || palette[i * 3 + 1] || palette[i * 3 + 2])) {
			black = i;
			break;
		}
	require(black >= 0, "briefing palette contains black");
	std::memset(background.bm_data, black, background.bm_rowsize * background.bm_h);
	require(pcx_write_bitmap("moon01.pcx", &background, palette) == PCX_ERROR_NONE, "write black text geometry backdrop");
	Briefing_trace.text_geometry = true;
	run("text-standard", "metrics.tex", 2, 1, true);
	// Exercise the actual backdrop, text and polygon robot on different displays
	struct aspect_case {
		const char *name;
		int width, height, aspect_x, aspect_y, x, y, canvas_width, canvas_height;
	};
	for (const auto &test : {
	         aspect_case{ "stretched-buffer", 640, 480, 9, 16, 80, 0, 480, 480 },
	         aspect_case{ "phone-buffer", 640, 480, 9, 20, 128, 0, 384, 480 },
	         aspect_case{ "full-hd", 1920, 1080, 9, 16, 240, 0, 1440, 1080 },
	         aspect_case{ "wide", 1280, 720, 9, 16, 160, 0, 960, 720 },
	         aspect_case{ "tall", 720, 1280, 16, 9, 0, 370, 720, 540 },
	         aspect_case{ "non-square-pixels", 1280, 720, 3, 4, 0, 0, 1280, 720 } }) {
		GameCfg.AspectX = test.aspect_x;
		GameCfg.AspectY = test.aspect_y;
		Game_screen_mode = SM(test.width, test.height);
		require(gr_set_mode(Game_screen_mode) == 0, "resize briefing display");
		Briefing_trace.expected_x = test.x;
		Briefing_trace.expected_y = test.y;
		Briefing_trace.expected_width = test.canvas_width;
		Briefing_trace.expected_height = test.canvas_height;
		Briefing_trace.text_geometry = false;
		require(PHYSFS_delete("moon01.pcx"), "restore authored backdrop for aspect coverage");
		run(test.name, "owned.tex", 2, 2, false);
		Briefing_trace.text_geometry = true;
		require(pcx_write_bitmap("moon01.pcx", &background, palette) == PCX_ERROR_NONE, "restore black text geometry backdrop");
		const std::string text_name = std::string("text-") + test.name;
		run(text_name.c_str(), "metrics.tex", 2, 1, true);
	}
	const std::string result = Briefing_trace.frames.dump(2) + "\n";
	write_fixture("briefing.json", bytes(result.begin(), result.end()));
#ifdef DXX_BUILD_DESCENT_II
	if (d2_directory) {
		const std::string d2_hog = std::string(d2_directory) + "/descent2.hog";
		require(PHYSFS_mount(d2_hog.c_str(), nullptr, 0), "mount ordinary D2 briefing resources");
		GameArg.GfxHiresFNTAvailable = 1;
		char d2_mission[] = "d2";
		require(load_mission_by_name(d2_mission) && !d1_in_d2_use_d1_gameplay(), "select ordinary D2 briefing control");
		require(GAME_FONT->ft_h == 10, "D2 briefing control uses high-resolution font");
		const std::string d2_script = "$S2\n$D0 moon01.pcx 2 2 10 10 300 170\n$Zmoon01.pcx\n$C2\nMMMMMMMMMM\nMMMMMMMMMM\n$S99\n";
		write_fixture("metrics-d2.tex", bytes(d2_script.begin(), d2_script.end()));
		for (const auto &test : {
		         aspect_case{ "d2-text-standard", 640, 480, 3, 4, 0, 0, 640, 480 },
		         aspect_case{ "d2-text-phone-buffer", 640, 480, 9, 20, 128, 0, 384, 480 },
		         aspect_case{ "d2-text-full-hd", 1920, 1080, 9, 16, 240, 0, 1440, 1080 } }) {
			GameCfg.AspectX = test.aspect_x;
			GameCfg.AspectY = test.aspect_y;
			Game_screen_mode = SM(test.width, test.height);
			require(gr_set_mode(Game_screen_mode) == 0, "resize ordinary D2 briefing display");
			Briefing_trace.expected_x = test.x;
			Briefing_trace.expected_y = test.y;
			Briefing_trace.expected_width = test.canvas_width;
			Briefing_trace.expected_height = test.canvas_height;
			run(test.name, "metrics-d2.tex", 2, 1, true);
		}
	}
#endif
	Briefing_trace.text_geometry = false;
	require(PHYSFS_delete("moon01.pcx"), "remove text geometry backdrop");
	gr_free_bitmap_data(&background);
	set_default_handler(nullptr);
	std::puts("Native briefing render/window trace passed");
}

static nlohmann::json exercise_robot_pairs(bool native, int first_id = 0, int second_id = 1)
{
	auto result = nlohmann::json::array();
	const robot_info saved[] = { Robot_info[first_id], Robot_info[second_id] };
	for (const int first_attack : { 0, 1 })
		for (const int second_attack : { 0, 1 })
			for (const int direction : { -1, 1 })
				for (const int offset : { 0, 3 }) {
					init_test_corridor();
					ConsoleObject->pos = { 8 * F1_0, 8 * F1_0, 0 };
					ConsoleObject->size = F1_0 / 4;
					Robot_info[first_id].attack_type = first_attack;
					Robot_info[second_id].attack_type = second_attack;
					vms_vector start = { 0, 0, -6 * direction * F1_0 }, end = { 0, 0, 8 * direction * F1_0 };
					vms_vector point = { offset * F1_0, 0, 5 * direction * F1_0 };
					const int first = obj_create(OBJ_ROBOT, first_id, 0, &start, &vmd_identity_matrix, F1_0, CT_AI, MT_NONE, RT_NONE);
					const int second = obj_create(OBJ_ROBOT, second_id, 0, &point, &vmd_identity_matrix, F1_0, CT_AI, MT_NONE, RT_NONE);
					require(first > 0 && second > 0, "create actual robot-pair intersection actors");
					fvi_query query = {};
					query.p0 = &start;
					query.p1 = &end;
					query.rad = F1_0;
					query.thisobjnum = first;
					query.flags = FQ_CHECK_OBJS;
					fvi_info hit = {};
					const auto sim = d_rand_get_call_count();
					const int fate = find_vector_intersection(&query, &hit);
					require(fate == (native && first_attack && second_attack && !offset ? HIT_OBJECT : HIT_NONE), "only two native melee robots collide; engine robots remain passable");
					result.push_back({ first_attack, second_attack, direction, offset, fate, +hit.hit_pnt.x, +hit.hit_pnt.y, +hit.hit_pnt.z,
					                   fate == HIT_OBJECT ? hit.hit_object : -1, d_rand_get_call_count() - sim });
#ifdef DXX_BUILD_DESCENT_II
					if (native) {
						Robot_info[second_id].companion = 1;
						require(find_vector_intersection(&query, &hit) == HIT_NONE, "an optional companion keeps D2 robot-pair eligibility");
						Robot_info[second_id].companion = 0;
					}
#endif
				}
	Robot_info[first_id] = saved[0];
	Robot_info[second_id] = saved[1];
	return result;
}

static nlohmann::json exercise_resource_drops(bool native, int robot_id = 0)
{
	auto result = nlohmann::json::array();
	Game_mode = 0;
	Player_num = 0;
	for (const auto type : { OBJ_PLAYER, OBJ_ROBOT })
		for (const int id : { POW_ENERGY, POW_SHIELD_BOOST })
			for (const int inventory : { 50, 100, 150 })
				for (const unsigned seed : { 1u, 7u, 1000u }) {
					init_test_corridor();
					Players[0].objnum = 0;
					Players[0].energy = Players[0].shields = inventory * F1_0;
					vms_vector point = {};
					const int source = type == OBJ_PLAYER ? 0 : obj_create(type, robot_id, 0, &point, &vmd_identity_matrix, F1_0, CT_NONE, MT_PHYSICS, RT_NONE);
					require(source >= 0, "create real resource-drop source");
					object &container = Objects[source];
					container.contains_type = OBJ_POWERUP;
					container.contains_id = id;
					container.contains_count = 2;
					container.mtype.phys_info.velocity = { F1_0, 2 * F1_0, 3 * F1_0 };
					d_srand(seed);
					const bool suppress = !native && type != OBJ_PLAYER && inventory >= 100 && d_rand() > 16384;
					d_srand(seed);
					d_rand_reset_call_count();
					const int created = object_create_egg(&container);
					require((created == -1) == suppress, "native resource eggs always spawn while ordinary D2 retains its inventory roll");
					auto objects = nlohmann::json::array();
					for (int i = 1; i <= Highest_object_index; ++i)
						if (Objects[i].type == OBJ_POWERUP) {
							const object &o = Objects[i];
							objects.push_back({ o.id, o.size, o.lifeleft, o.pos.x, o.pos.y, o.pos.z,
							                    o.mtype.phys_info.velocity.x, o.mtype.phys_info.velocity.y, o.mtype.phys_info.velocity.z,
							                    o.mtype.phys_info.mass, o.mtype.phys_info.drag, o.mtype.phys_info.flags });
						}
					require(objects.size() == (suppress ? 0 : 2), "resource operation creates the entire source count");
					result.push_back({ { "source", type }, { "id", id }, { "inventory", inventory }, { "seed", seed }, { "objects", objects }, { "rng", d_rand_get_call_count() } });
				}
	return result;
}

static nlohmann::json exercise_weapon_drops(bool native, int robot_id = 0, bool public_assets = false)
{
	auto result = nlohmann::json::array();
	std::vector<int> ids = { POW_VULCAN_WEAPON };
#ifdef DXX_BUILD_DESCENT_II
	if (!native) {
		ids.push_back(POW_GAUSS_WEAPON);
		if (!public_assets) ids.push_back(POW_OMEGA_WEAPON);
	}
#endif
	(void) public_assets;
	Game_mode = 0;
	Player_num = 0;
	for (const auto type : { OBJ_PLAYER, OBJ_ROBOT })
		for (const int id : ids)
			for (const int count : { 1, 2 }) {
				init_test_corridor();
				vms_vector point = {};
				const int source = type == OBJ_PLAYER ? 0 : obj_create(type, robot_id, 0, &point, &vmd_identity_matrix, F1_0, CT_NONE, MT_PHYSICS, RT_NONE);
				require(source >= 0, "create weapon-drop source");
				object &container = Objects[source];
				container.contains_type = OBJ_POWERUP;
				container.contains_id = id;
				container.contains_count = count;
				d_srand(123);
				d_srand_stream(D_RNG_FX, 456);
				d_rand_reset_call_count();
				d_rand_reset_stream_call_count(D_RNG_FX);
				const int last = object_create_egg(&container);
				require(last > 0, "real weapon egg creates a pickup");
				auto objects = nlohmann::json::array();
				for (int i = 1; i <= Highest_object_index; ++i) {
					object &pickup = Objects[i];
					if (pickup.type != OBJ_POWERUP) continue;
					int expected = !native && type == OBJ_ROBOT && i == last ? VULCAN_WEAPON_AMMO_AMOUNT : 1;
#ifdef DXX_BUILD_DESCENT_II
					if (id == POW_OMEGA_WEAPON && type == OBJ_ROBOT && i == last) expected = MAX_OMEGA_CHARGE;
#endif
					require(pickup.ctype.powerup_info.count == expected, "D1 eggs keep their original count; ordinary D2 retains weapon-specific contents");
					if (id == POW_VULCAN_WEAPON) {
						Players[0].objnum = 0;
						Players[0].primary_weapon_flags = 1;
						Players[0].primary_weapon = 0;
						Players[0].primary_ammo[VULCAN_INDEX] = 100;
						const int used = do_powerup(&pickup);
						const int gain = native ? VULCAN_WEAPON_AMMO_AMOUNT : expected;
						require(used && Players[0].primary_ammo[VULCAN_INDEX] == 100 + gain, "collect actual dropped Vulcan with original first-acquisition minimum");
						require(pickup.ctype.powerup_info.count == expected - gain, "retain exact collected pickup contents until retirement");
					}
					objects.push_back({ +pickup.id, expected, +pickup.ctype.powerup_info.count });
				}
				require(objects.size() == static_cast<size_t>(count), "weapon egg preserves the full drop count");
				result.push_back({ type, id, count, objects, d_rand_get_call_count(), d_rand_get_stream_call_count(D_RNG_FX) });
			}
	return result;
}

static nlohmann::json exercise_robot_drops(bool native, const std::vector<int> &ids = { 0, 14, 20 })
{
	auto result = nlohmann::json::array();
	Game_mode = 0;
	Player_num = 0;
	for (const int id : ids)
		for (const int count : { 0, 1, 3 })
			for (const int seed : { 1, 123, 456 }) {
				init_test_corridor();
				Players[0].num_robots_level = Players[0].num_robots_total = 0;
				vms_vector point = { F1_0, 0, 0 }, velocity = { 3 * F1_0, -2 * F1_0, F1_0 };
				d_srand(seed);
				d_srand_stream(D_RNG_FX, 789);
				d_rand_reset_call_count();
				d_rand_reset_stream_call_count(D_RNG_FX);
				const int last = drop_powerup(OBJ_ROBOT, id, count, &velocity, &point, 0);
				require(count ? last > 0 : last == (native ? 0 : -1), "robot egg return value preserves each engine's empty-drop contract");
				auto objects = nlohmann::json::array();
				int powerups = 0;
				for (int i = 1; i <= Highest_object_index; ++i) {
					const object &obj = Objects[i];
					if (obj.type == OBJ_POWERUP) {
						++powerups;
						continue;
					}
					if (obj.type != OBJ_ROBOT) continue;
#ifdef DXX_BUILD_DESCENT_II
					if (!native) require(obj.size == Polygon_models[Robot_info[id].model_num].rad, "ordinary D2 robot egg uses its own model radius");
#else
					require(obj.size == Polygon_models[Robot_info[ObjId[OBJ_ROBOT]].model_num].rad, "native robot egg uses the original object-table radius");
#endif
					objects.push_back({ obj.id, obj.signature, obj.size, obj.shields, obj.rtype.pobj_info.model_num,
					                    obj.pos.x, obj.pos.y, obj.pos.z, obj.mtype.phys_info.velocity.x,
					                    obj.mtype.phys_info.velocity.y, obj.mtype.phys_info.velocity.z,
					                    obj.mtype.phys_info.mass, obj.mtype.phys_info.drag, obj.mtype.phys_info.flags,
					                    obj.ctype.ai_info.behavior, obj.ctype.ai_info.CURRENT_STATE,
					                    obj.ctype.ai_info.GOAL_STATE, obj.ctype.ai_info.REMOTE_OWNER,
					                    Ai_local_info[i].player_awareness_type, Ai_local_info[i].player_awareness_time });
				}
				require(objects.size() == static_cast<size_t>(count), "robot egg count is exact");
				require(Players[0].num_robots_level == count && Players[0].num_robots_total == count, "robot eggs update both player counts");
				require(d_rand_get_stream_call_count(D_RNG_FX) == 0, "robot eggs do not consume cosmetic RNG");
				if (native) {
					require(powerups == 0, "native robot eggs never add a bonus shield");
					require(d_rand_get_call_count() == static_cast<unsigned>(3 * count), "native robot eggs consume only trajectory draws");
				} else {
					require(powerups <= 1 && d_rand_get_call_count() == static_cast<unsigned>(3 * count + 1 + 4 * powerups), "ordinary D2 keeps its shield chance, trajectory and lifetime draws");
				}
				result.push_back({ id, count, seed, last, objects, powerups, d_rand_get_call_count() });
			}
	return result;
}

static nlohmann::json exercise_secondary_explosions(bool native, const std::vector<int> &ids = {})
{
	auto result = nlohmann::json::array();
	Game_mode = 0;
	Player_num = 0;
	Difficulty_level = 2;
	for (size_t slot = 0; slot < (ids.empty() ? static_cast<size_t>(N_robot_types) : ids.size()); ++slot) {
		const int id = ids.empty() ? static_cast<int>(slot) : ids[slot];
#ifdef DXX_BUILD_DESCENT_II
		if (native) require(Robot_info[id].badass == 0, "published native robots have no D2 death-blast metadata");
		if (Robot_info[id].companion || Robot_info[id].thief) continue;
		const int blast = Robot_info[id].badass;
#else
		const int blast = 0;
		(void) native;
#endif
		init_test_corridor();
		Players[0].objnum = 0;
		Players[0].flags = 0;
		Players[0].shields = ConsoleObject->shields = 100 * F1_0;
		ConsoleObject->pos = { 0, 0, 2 * F1_0 };
		vms_vector point = {};
		const int index = obj_create(OBJ_ROBOT, id, 0, &point, &vmd_identity_matrix, F1_0, CT_AI, MT_PHYSICS, RT_NONE);
		require(index > 0, "create actual dying source robot");
		Objects[index].mtype.phys_info.mass = F1_0;
		const int contains = Robot_info[id].contains_count;
		Robot_info[id].contains_count = 0; // Drops have their own complete operation comparison
		d_srand(23);
		d_rand_reset_call_count();
		explode_object(&Objects[index], F1_0 / 4);
		const int placeholder = Highest_object_index;
		require(Objects[placeholder].control_type == CT_EXPLOSION && Objects[placeholder].ctype.expl_info.delete_objnum == index, "delayed death creates the real explosion controller");
		Objects[placeholder].lifeleft = 0;
		do_explosion_sequence(&Objects[placeholder]);
		Robot_info[id].contains_count = contains;
		const fix expected_damage = blast ? blast * F1_0 - F1_0 / 2 : 0;
		require(Players[0].shields == 100 * F1_0 - expected_damage, "native secondary explosions are visual; D2 explosive robots retain radial damage");
		const object &explosion = Objects[Highest_object_index];
		require(explosion.type == OBJ_FIREBALL && explosion.ctype.expl_info.delete_objnum == index, "secondary explosion retains the source deletion lifecycle");
		result.push_back({ id, +Players[0].shields, +Objects[index].flags, explosion.id, explosion.size, explosion.lifeleft,
		                   explosion.ctype.expl_info.delete_time, d_rand_get_call_count() });
	}
	return result;
}

static nlohmann::json exercise_robot_blasts(bool native, const std::vector<int> &ids = {})
{
	auto result = nlohmann::json::array();
	Game_mode = 0;
	Player_num = 0;
	Current_level_num = 1;
	Difficulty_level = 2;
	FrameTime = F1_0 / 8;
#ifdef DXX_BUILD_DESCENT_II
	const int old_flash = Weapon_info[0].flash;
	Weapon_info[0].flash = 1; // Exercise native rejection even with an optional flash source
#endif
	for (size_t slot = 0; slot < (ids.empty() ? static_cast<size_t>(N_robot_types) : ids.size()); ++slot)
		for (const int distance : { 2, 8 })
			for (const int flash : { 0, 1 }) {
				const int id = ids.empty() ? static_cast<int>(slot) : ids[slot];
				init_test_corridor();
				Players[0].objnum = 0;
				Players[0].flags = PLAYER_FLAGS_INVULNERABLE;
				Players[0].shields = ConsoleObject->shields = 100 * F1_0;
				ConsoleObject->pos = { 8 * F1_0, 0, 0 };
				vms_vector point = { 0, 0, distance * F1_0 };
				const int index = obj_create(OBJ_ROBOT, id, 0, &point, &vmd_identity_matrix, F1_0, CT_AI, MT_PHYSICS, RT_NONE);
				require(index > 0, "create real source-defined blast target");
				object &robot = Objects[index];
				robot.shields = 100 * F1_0;
				robot.mtype.phys_info.mass = F1_0;
				Ai_local_info[index] = {};
				point = {};
				const int source = obj_create(OBJ_WEAPON, 0, 0, &point, &vmd_identity_matrix, F1_0 / 4, CT_WEAPON, MT_NONE, RT_NONE);
				require(source > 0, "create actual optional flash source");
				Objects[source].ctype.laser_info.parent_type = OBJ_PLAYER;
				Objects[source].ctype.laser_info.parent_num = 0;
				d_srand(17);
				d_srand_stream(D_RNG_FX, 18);
				d_rand_reset_call_count();
				d_rand_reset_stream_call_count(D_RNG_FX);
				require(object_create_badass_explosion(flash ? &Objects[source] : nullptr, 0, &point, F1_0, VCLIP_SMALL_EXPLOSION,
				                                       20 * F1_0, 10 * F1_0, 0, 0) != nullptr,
				        "execute real robot blast operation");
				const int boss = Robot_info[id].boss_flag;
				const bool resistant = !native && (boss == 25 || boss == 26 || boss == 27);
				const fix expected = (20 - 2 * distance) * F1_0 / (resistant ? 4 : 1);
				require(100 * F1_0 - robot.shields == expected, "D1 bosses take native blast damage; D2 matter-resistant bosses keep quarter damage");
				require(robot.ctype.ai_info.SKIP_AI_COUNT == (!native && flash && !boss ? 2 : 0), "native robots reject flash stun while D2 enemies and companions retain it");
				result.push_back({ id, distance, flash, +robot.shields, +robot.ctype.ai_info.SKIP_AI_COUNT,
				                   +robot.mtype.phys_info.rotthrust.x, +robot.mtype.phys_info.rotthrust.y, +robot.mtype.phys_info.rotthrust.z,
				                   d_rand_get_call_count(), d_rand_get_stream_call_count(D_RNG_FX) });
			}
#ifdef DXX_BUILD_DESCENT_II
	Weapon_info[0].flash = old_flash;
#endif
	return result;
}

static nlohmann::json exercise_contact_motion(bool native, int robot_id = 0)
{
	using nlohmann::json;
	json motion = json::array(), contacts = json::array();
	Game_mode = 0;
	Player_num = 0;
	N_players = 1;
	Player_is_dead = Player_exploded = 0;
	Difficulty_level = 2;
	FrameTime = F1_0 / 8;
	collide_init();
	const tmap_info original_texture = TmapInfo[1];
	TmapInfo[1].flags = 0;
	TmapInfo[1].damage = 0;
	for (const auto type : { OBJ_PLAYER, OBJ_ROBOT, OBJ_WEAPON, OBJ_DEBRIS })
		for (const int bounce : { 0, 1 })
			for (const int direction : { -1, 1 })
				for (const int speed : { 32, 128 }) {
					init_test_corridor(4);
					std::memset(&cheats, 0, sizeof(cheats));
					Players[0].objnum = 0;
					Players[0].shields = 100 * F1_0;
					Players[0].flags = PLAYER_FLAGS_INVULNERABLE;
					vms_vector point = { direction * 8 * F1_0, 0, 20 * F1_0 };
					const int id = type == OBJ_WEAPON ? FLARE_ID : type == OBJ_ROBOT ? robot_id
					                                                                 : 0;
					const int index = type == OBJ_PLAYER ? 0 : obj_create(type, id, 1, &point, &vmd_identity_matrix, F1_0, type == OBJ_WEAPON ? CT_WEAPON : CT_NONE, MT_PHYSICS, RT_NONE);
					require(index >= 0, "create a real motion actor");
					object &actor = Objects[index];
					actor.pos = actor.last_pos = point;
					obj_relink(index, 1);
					actor.orient = vmd_identity_matrix;
					actor.movement_type = MT_PHYSICS;
					actor.size = F1_0;
					actor.shields = 100 * F1_0;
					actor.mtype.phys_info = {};
					actor.mtype.phys_info.mass = F1_0;
					actor.mtype.phys_info.velocity = { direction * speed * F1_0, 4 * F1_0, 0 };
					actor.mtype.phys_info.flags = bounce ? PF_BOUNCE : 0;
					if (type == OBJ_WEAPON) {
						actor.ctype.laser_info.parent_type = OBJ_PLAYER;
						actor.ctype.laser_info.parent_num = 0;
						actor.ctype.laser_info.parent_signature = ConsoleObject->signature;
					}
					d_srand(123);
					d_srand_stream(D_RNG_FX, 456);
					d_rand_reset_call_count();
					d_rand_reset_stream_call_count(D_RNG_FX);
					json frames = json::array();
					for (int frame = 0; frame < 12; ++frame) {
						GameTime64 = (20 + frame) * F1_0;
						actor.last_pos = actor.pos;
						do_physics_sim(&actor);
						const auto &v = actor.mtype.phys_info.velocity;
						const auto &o = actor.orient;
						frames.push_back({ { "pos", { +actor.pos.x, +actor.pos.y, +actor.pos.z } }, { "velocity", { v.x, v.y, v.z } }, { "orientation", { o.rvec.x, o.rvec.y, o.rvec.z, o.uvec.x, o.uvec.y, o.uvec.z, o.fvec.x, o.fvec.y, o.fvec.z } }, { "segment", +actor.segnum }, { "flags", +actor.flags }, { "physics_flags", +actor.mtype.phys_info.flags }, { "sim", d_rand_get_call_count() }, { "fx", d_rand_get_stream_call_count(D_RNG_FX) } });
						if (actor.flags & OF_SHOULD_BE_DEAD) break;
					}
					if (type == OBJ_WEAPON && bounce) {
						const bool unchanged = !std::memcmp(&actor.orient, &vmd_identity_matrix, sizeof(actor.orient));
						require(unchanged == native, "actual projectile bounce retains native orientation and reorients D2");
					}
					motion.push_back({ { "type", type }, { "bounce", bounce }, { "direction", direction }, { "speed", speed }, { "frames", frames } });
				}
	for (const int exploding : { 0, 1 })
		for (const int invulnerable : { 0, 1 })
			for (const int speed : { 4, 32 }) {
				init_test_corridor();
				Players[0].objnum = 0;
				Players[0].flags = invulnerable ? PLAYER_FLAGS_INVULNERABLE : 0;
				Players[0].shields = ConsoleObject->shields = 100 * F1_0;
				ConsoleObject->size = F1_0;
				ConsoleObject->mtype.phys_info = {};
				ConsoleObject->mtype.phys_info.mass = F1_0;
				ConsoleObject->mtype.phys_info.velocity.z = speed * F1_0;
				vms_vector point = { 0, 0, 2 * F1_0 };
				const int index = obj_create(OBJ_ROBOT, robot_id, 0, &point, &vmd_identity_matrix, F1_0, CT_AI, MT_PHYSICS, RT_NONE);
				require(index > 0, "create actual contact robot");
				object &robot = Objects[index];
				robot.flags = exploding ? OF_EXPLODING : 0;
				robot.shields = 100 * F1_0;
				robot.mtype.phys_info.mass = F1_0;
				robot.ctype.ai_info.behavior = AIB_NORMAL;
				Ai_local_info[index] = {};
				Num_awareness_events = 0;
				GameTime64 += F1_0;
				d_srand(123);
				d_srand_stream(D_RNG_FX, 456);
				d_rand_reset_call_count();
				d_rand_reset_stream_call_count(D_RNG_FX);
				point.z = F1_0;
				collide_robot_and_player(&robot, ConsoleObject, &point);
				const bool allowed = native || !exploding;
				require(Num_awareness_events == (allowed ? 1 : 0), "real native contact admits exploding robots while D2 rejects them");
				contacts.push_back({ exploding, invulnerable, speed, +Players[0].shields, +robot.shields, +ConsoleObject->mtype.phys_info.velocity.z,
				                     +robot.mtype.phys_info.velocity.z, Num_awareness_events, d_rand_get_call_count(), d_rand_get_stream_call_count(D_RNG_FX) });
			}
	TmapInfo[1] = original_texture;
	return { { "motion", motion }, { "contacts", contacts } };
}

// Compare complete shared-engine operations, including wall state and RNG, in
// registered native/imported content. D2 also exercises its own installed bank.
static nlohmann::json exercise_volatile_impacts(bool native, int robot_id = 0, bool public_assets = false)
{
	auto result = nlohmann::json::array();
	const tmap_info original = TmapInfo[1];
	TmapInfo[1].flags = TMI_VOLATILE;
	TmapInfo[1].eclip_num = -1;
	Game_mode = 0;
	Player_num = 0;
	collide_init();
	for (const int id : { LASER_ID_L1, CONCUSSION_ID, public_assets ? HOMING_ID : MEGA_ID })
		for (int difficulty = 0; difficulty < NDL; ++difficulty)
			for (const int exploding : { 0, 1 }) {
				init_test_corridor();
				Difficulty_level = difficulty;
				Players[0].objnum = 0;
				Players[0].flags = PLAYER_FLAGS_INVULNERABLE;
				Players[0].shields = ConsoleObject->shields = 100 * F1_0;
				ConsoleObject->mtype.phys_info.mass = F1_0;
				vms_vector point = { 0, 0, -5 * F1_0 };
				const int target = obj_create(OBJ_ROBOT, robot_id, 0, &point, &vmd_identity_matrix, F1_0, CT_NONE, MT_PHYSICS, RT_NONE);
				require(target > 0, "create lava blast target");
				object &robot = Objects[target];
				robot.flags = exploding ? OF_EXPLODING : 0;
				robot.shields = exploding ? -F1_0 : 1000 * F1_0;
				robot.mtype.phys_info.mass = F1_0;
				point.z = -9 * F1_0;
				const int source = obj_create(OBJ_WEAPON, id, 0, &point, &vmd_identity_matrix, F1_0 / 4, CT_WEAPON, MT_NONE, RT_NONE);
				require(source > 0, "create lava impact weapon");
				object &weapon = Objects[source];
				weapon.ctype.laser_info.parent_type = OBJ_PLAYER;
				weapon.ctype.laser_info.parent_num = 0;
				weapon.ctype.laser_info.parent_signature = ConsoleObject->signature;
				weapon.ctype.laser_info.multiplier = F1_0;
				weapon.shields = Weapon_info[id].strength[difficulty];
				weapon.mtype.phys_info.velocity.z = -30 * F1_0;
				d_srand(123);
				d_srand_stream(D_RNG_FX, 456);
				d_rand_reset_call_count();
				d_rand_reset_stream_call_count(D_RNG_FX);
				point.z = -10 * F1_0;
				collide_object_with_wall(&weapon, F1_0, 0, 5, &point);
				const object &explosion = Objects[source + 1];
				require(explosion.type == OBJ_FIREBALL && (weapon.flags & OF_SHOULD_BE_DEAD), "real lava collision creates an explosion and retires the weapon");
				const bool boosted = native || Weapon_info[id].damage_radius < 15 * F1_0;
				require(explosion.size == Weapon_info[id].impact_size + (boosted ? 3 * F1_0 : 0), "native lava keeps its original impact size even for powerful weapons");
				result.push_back({ id, difficulty, exploding, explosion.id, explosion.size, explosion.lifeleft,
				                   explosion.pos.x, explosion.pos.y, explosion.pos.z, +robot.shields,
				                   +robot.mtype.phys_info.velocity.x, +robot.mtype.phys_info.velocity.y, +robot.mtype.phys_info.velocity.z,
				                   +robot.mtype.phys_info.rotvel.x, +robot.mtype.phys_info.rotvel.y, +robot.mtype.phys_info.rotvel.z,
				                   d_rand_get_call_count(), d_rand_get_stream_call_count(D_RNG_FX) });
			}
	TmapInfo[1] = original;
	return result;
}

static nlohmann::json exercise_exploding_walls(bool native)
{
	auto result = nlohmann::json::array();
	const wclip original_clip = WallAnims[0];
	Game_mode = 0;
	Player_num = 0;
	for (const int seed : { 1, 23, 456 }) {
		init_test_corridor(2);
		init_exploding_walls();
		Num_walls = 2;
		std::memset(Walls, 0, 2 * sizeof(Walls[0]));
		Segments[0].sides[4].wall_num = 0;
		Segments[1].sides[5].wall_num = 1;
		for (int wall = 0; wall < 2; ++wall) {
			Walls[wall].segnum = wall;
			Walls[wall].sidenum = wall ? 5 : 4;
			Walls[wall].type = WALL_BLASTABLE;
			Walls[wall].clip_num = 0;
		}
		WallAnims[0].num_frames = 8;
		WallAnims[0].flags = WCF_TMAP1;
		for (int frame = 0; frame < 8; ++frame) WallAnims[0].frames[frame] = frame + 1;
		Players[0].objnum = 0;
		Players[0].flags = PLAYER_FLAGS_INVULNERABLE;
		Players[0].shields = ConsoleObject->shields = 100 * F1_0;
		ConsoleObject->mtype.phys_info.mass = F1_0;
		FrameTime = F1_0 / 32;
		d_srand(seed);
		d_srand_fx(seed + 7);
		d_rand_reset_call_count();
		d_rand_reset_stream_call_count(D_RNG_FX);
		explode_wall(0, 4);
		auto flashes = nlohmann::json::array();
		for (int frame = 0; frame < 32; ++frame) {
			const int first = Highest_object_index + 1;
			do_exploding_wall_frame();
			for (int slot = first; slot <= Highest_object_index; ++slot) {
				const object &flash = Objects[slot];
				const int base_size = native ? 0x48000 : 0x48000 * 6 / 10;
				require(flash.type == OBJ_FIREBALL && flash.size == base_size + 2 * base_size * static_cast<int>(flashes.size()) / 32,
				        "exploding wall emits each fireball with its original source size");
				flashes.push_back({ frame, flash.id, flash.size, flash.lifeleft, flash.pos.x, flash.pos.y, flash.pos.z });
			}
		}
		require(flashes.size() == 32 && (Walls[0].flags & WALL_BLASTED) && (Walls[1].flags & WALL_BLASTED),
		        "actual blastable wall completes all fireballs and opens both sides");
		result.push_back({ { "seed", seed }, { "flashes", flashes }, { "textures", { Segments[0].sides[4].tmap_num, Segments[1].sides[5].tmap_num } }, { "player_motion", { +ConsoleObject->mtype.phys_info.velocity.x, +ConsoleObject->mtype.phys_info.velocity.y, +ConsoleObject->mtype.phys_info.velocity.z, +ConsoleObject->mtype.phys_info.rotvel.x, +ConsoleObject->mtype.phys_info.rotvel.y, +ConsoleObject->mtype.phys_info.rotvel.z } }, { "sim_calls", d_rand_get_call_count() }, { "fx_calls", d_rand_get_stream_call_count(D_RNG_FX) } });
	}
	WallAnims[0] = original_clip;
	return result;
}

static nlohmann::json exercise_reactor_impacts(bool native)
{
	auto result = nlohmann::json::array();
	Game_mode = 0;
	Player_num = 0;
	collide_init();
	for (const int size : { 6 * F1_0 + 7, 18 * F1_0, 20 * F1_0 + 11 })
		for (const int parent_type : { OBJ_PLAYER, OBJ_ROBOT })
			for (const int physical : { 0, 1 }) {
				init_test_corridor(6);
				for (int vertex = 0; vertex < Num_vertices; ++vertex) vm_vec_scale(&Vertices[vertex], 4 * F1_0);
				validate_segment_all();
				Players[0].objnum = 0;
				ConsoleObject->pos = { 0, 0, 80 * F1_0 };
				obj_relink(0, find_point_seg(&ConsoleObject->pos, 0));
				vms_vector center = {};
				const int target = obj_create(OBJ_CNTRLCEN, 0, 0, &center, &vmd_identity_matrix, size, CT_CNTRLCEN, MT_NONE, RT_POLYOBJ);
				require(target > 0, "create reactor impact target");
				Objects[target].shields = 1000 * F1_0;
				Control_center_destroyed = 0;
				Control_center_been_hit = 0;
				vms_vector shot_pos = { F1_0, 0, -30 * F1_0 };
				const int source = obj_create(OBJ_WEAPON, LASER_ID_L1, 0, &shot_pos, &vmd_identity_matrix, F1_0 / 4, CT_WEAPON, MT_PHYSICS, RT_LASER);
				require(source > 0, "create actual reactor impact projectile");
				object &weapon = Objects[source];
				weapon.ctype.laser_info.parent_type = parent_type;
				weapon.ctype.laser_info.parent_num = 0;
				weapon.ctype.laser_info.parent_signature = ConsoleObject->signature;
				weapon.ctype.laser_info.multiplier = F1_0;
				weapon.mtype.phys_info.velocity.z = 120 * F1_0;
				weapon.mtype.phys_info.mass = F1_0;
				weapon.shields = F1_0;
				FrameTime = F1_0 / 4;
				vms_vector contact = { F1_0, 0, -size };
				if (physical) do_physics_sim(&weapon);
				else collide_two_objects(&weapon, &Objects[target], &contact);
				const object &effect = Objects[source + 1];
				require(effect.type == OBJ_FIREBALL && effect.id == VCLIP_SMALL_EXPLOSION && (weapon.flags & OF_SHOULD_BE_DEAD),
				        "real reactor hit creates a small explosion and retires the projectile");
				require(effect.size == (native ? ((size / 3) * 3) / 4 : size * 3 / 20), "reactor impact uses its original rounded effect radius");
				result.push_back({ size, parent_type, physical, effect.size, effect.lifeleft, effect.pos.x, effect.pos.y, effect.pos.z,
				                   +Objects[target].shields, Control_center_been_hit });
			}
	return result;
}

static nlohmann::json exercise_reactor_frames(bool native)
{
	using nlohmann::json;
	json result = json::array();
	Game_mode = 0;
	Player_num = 0;
	Game_suspended = 0;
	cheats.robotfiringsuspended = 0;
	for (const int level : { 1, 14, -1 })
		for (int difficulty = 0; difficulty < NDL; ++difficulty)
			for (const int seed : { 1, 7, 23, 97, 123, 456, 789, 12345 })
				for (int scenario = 0; scenario < 10; ++scenario) {
					init_test_corridor(6);
					for (int vertex = 0; vertex < Num_vertices; ++vertex)
						vm_vec_scale(&Vertices[vertex], 4 * F1_0);
					validate_segment_all();
					Players[0].objnum = 0;
					Players[0].flags = scenario == 1 ? PLAYER_FLAGS_CLOAKED : 0;
					ConsoleObject = Viewer = &Objects[0];
					ConsoleObject->pos = { 0, 0, (scenario == 2 ? 340 : 80) * F1_0 };
					const int player_segment = find_point_seg(&ConsoleObject->pos, 0);
					require(player_segment >= 0, "place reactor target in the test mine");
					obj_relink(0, player_segment);
					vms_vector center = {};
					const int slot = obj_create(OBJ_CNTRLCEN, 0, 0, &center, &vmd_identity_matrix, F1_0, CT_CNTRLCEN, MT_NONE, RT_POLYOBJ);
					require(slot > 0, "create reactor using loaded game definitions");
					object &reactor_object = Objects[slot];
					Current_level_num = level;
					Difficulty_level = difficulty;
#ifdef DXX_BUILD_DESCENT_II
					Reactor_strength = -1;
#endif
					init_controlcen_for_level();
					require(reactor_object.shields == 200 * F1_0 + level * F1_0 * (level >= 0 ? 50 : native ? -100
					                                                                                        : -150),
					        "reactor initialization retains original normal and secret-level health");
					if (scenario == 8) {
						Segments[0].children[4] = -1;
						Segments[1].children[5] = -1;
					}
					if (scenario == 9) {
						for (auto &child : Segments[0].children) child = -1;
						Segments[0].children[4] = -2; // Original D1 treats an exit as a non-isolated side
					}
					FrameTime = F1_0 / 64;
					GameTime64 = 10 * F1_0;
					d_tick_count = scenario == 4 ? 1 : 8;
					Control_center_present = scenario != 7;
					Control_center_been_hit = scenario < 3 || scenario == 5 || scenario == 6 || scenario == 8;
					Control_center_player_been_seen = 0;
					Control_center_next_fire_time = scenario == 5 ? 0 : -1;
					Player_is_dead = scenario == 6;
					controlcen_death_silence = scenario == 6 ? 2 * F1_0 : 0;
					Believed_player_pos = scenario == 1 ? vms_vector{ F1_0, 0, 40 * F1_0 } : ConsoleObject->pos;
#ifdef DXX_BUILD_DESCENT_II
					Last_time_cc_vis_check = 0;
#endif
					d_srand(seed);
					d_srand_stream(D_RNG_FX, seed + 1);
					d_rand_reset_call_count();
					d_rand_reset_stream_call_count(D_RNG_FX);
					do_controlcen_frame(&reactor_object);
					json shots = json::array();
					for (int i = 1; i <= Highest_object_index; ++i) {
						const object &shot = Objects[i];
						if (shot.type != OBJ_WEAPON) continue;
						require(shot.id == CONTROLCEN_WEAPON_NUM && shot.ctype.laser_info.parent_num == slot, "reactor creates actual owned projectiles");
						shots.push_back({ shot.id, shot.segnum, shot.pos.x, shot.pos.y, shot.pos.z,
						                  shot.orient.fvec.x, shot.orient.fvec.y, shot.orient.fvec.z,
						                  shot.mtype.phys_info.velocity.x, shot.mtype.phys_info.velocity.y, shot.mtype.phys_info.velocity.z,
						                  shot.lifeleft, shot.shields, shot.ctype.laser_info.parent_type });
					}
					if (scenario < 2 || scenario == 8) {
						require(!shots.empty(), "ready reactor fires at the visible or believed target");
						require(shots.size() <= static_cast<size_t>(native ? 2 : 5), "reactor respects each game's burst limit");
						require(Control_center_next_fire_time == (NDL - difficulty) * F1_0 / 4 + (!native && difficulty == 0 ? F1_0 / 2 : 0), "reactor uses its original difficulty fire delay");
					} else
						require(shots.empty(), "reactor acquisition, distance, cooldown and inactive phases do not fire early");
					if (scenario == 8)
						require(Control_center_been_hit == static_cast<int>(native), "only D2 periodically clears an active reactor's unseen target");
					unsigned sim_state = 0, fx_state = 0;
					const int sim_available = d_rand_get_stream_state(D_RNG_SIM, &sim_state);
					const int fx_available = d_rand_get_stream_state(D_RNG_FX, &fx_state);
					result.push_back({ { "level", level }, { "difficulty", difficulty }, { "seed", seed }, { "scenario", scenario }, { "shots", shots }, { "hit", Control_center_been_hit }, { "seen", Control_center_player_been_seen }, { "shields", +reactor_object.shields }, { "sim_state", { sim_available, sim_state } }, { "fx_state", { fx_available, fx_state } }, { "next_fire", Control_center_next_fire_time }, { "death_silence", controlcen_death_silence }, { "sim_draws", d_rand_get_call_count() }, { "fx_draws", d_rand_get_stream_call_count(D_RNG_FX) } });
				}
	Player_is_dead = 0;
	return result;
}

#include "gameplay_rule_matrix_fixture.hpp"

static nlohmann::json exercise_gameplay_rules(bool native)
{
	using nlohmann::json;
	InitWeaponOrdering();
	Game_mode = 0;
	Player_num = 0;
	Player_is_dead = 0;
	json doors = json::array(), pickups = json::array(), damage = json::array(), drops = json::array();
	json vulcan = json::array();
	json object_orientations = json::array();
	json powerup_animation = json::array();
	init_test_corridor();
	for (int index = 0; index < 4; ++index) {
		vms_vector point = {};
		const int slot = obj_create(OBJ_POWERUP, POW_ENERGY, 0, &point, nullptr, F1_0, CT_POWERUP, MT_NONE, RT_POWERUP);
		require(slot > 0, "create animated pickup");
		auto &animation = Objects[slot].rtype.vclip_info;
		animation.vclip_num = Powerup_info[POW_ENERGY].vclip_num;
		const auto &clip = Vclip[animation.vclip_num];
		require(clip.num_frames > 1 && clip.frame_time > 0, "pickup has original animation frames");
		animation.frametime = clip.frame_time;
		animation.framenum = static_cast<sbyte>(clip.num_frames - 1);
		const auto sim_calls = d_rand_get_call_count(), fx_calls = d_rand_get_stream_call_count(D_RNG_FX);
		int step = 0;
		for (const fix elapsed : { 0, clip.frame_time, 1, clip.frame_time * 3 + 1 }) {
			FrameTime = elapsed;
			do_powerup_frame(&Objects[slot]);
			if (step == 2)
				require(animation.framenum == (native || !(slot & 1) ? 0 : clip.num_frames - 2), "native pickups advance forward while ordinary D2 keeps alternating direction");
			powerup_animation.push_back({ slot, step++, elapsed, +animation.frametime, +animation.framenum });
		}
		require(sim_calls == d_rand_get_call_count() && fx_calls == d_rand_get_stream_call_count(D_RNG_FX), "pickup animation consumes neither RNG stream");
	}
	for (const auto type : { OBJ_WEAPON, OBJ_FIREBALL, OBJ_POWERUP, OBJ_ROBOT }) {
		for (const bool supplied : { false, true }) {
			init_test_corridor();
			vms_vector point = {};
			vms_angvec angles = { 1000, 2000, 3000 };
			vms_matrix orientation;
			vm_angles_2_matrix(&orientation, &angles);
			const int index = obj_create(type, type == OBJ_WEAPON ? VULCAN_ID : 0, 0, &point,
			                             supplied ? &orientation : nullptr, F1_0, CT_NONE, MT_NONE, RT_NONE);
			require(index > 0, "create object with optional orientation");
			const vms_matrix zero = {};
			const vms_matrix &expected = supplied ? orientation : native ? zero
			                                                             : vmd_identity_matrix;
			const auto &actual = Objects[index].orient;
			require(!std::memcmp(&actual, &expected, sizeof(actual)), "object initialization preserves the source orientation default");
			object_orientations.push_back({ type, supplied, actual.rvec.x, actual.rvec.y, actual.rvec.z,
			                                actual.uvec.x, actual.uvec.y, actual.uvec.z, actual.fvec.x, actual.fvec.y, actual.fvec.z });
		}
	}
	json small_fireballs = json::array();
	json reactor_fireballs = json::array();
	for (const unsigned seed : { 1u, 456u }) {
		init_test_corridor();
		FrameTime = F1_0;
		Control_center_destroyed = 0;
		Countdown_seconds_left = 10;
		vms_vector point = {};
		Dead_controlcen_object_num = obj_create(OBJ_CNTRLCEN, 0, 0, &point, &vmd_identity_matrix, F1_0, CT_NONE, MT_NONE, RT_NONE);
		require(Dead_controlcen_object_num > 0, "create burnt reactor");
		d_srand(seed);
		d_srand_stream(D_RNG_FX, seed);
		d_rand_reset_stream_call_count(D_RNG_FX);
		const auto sim_calls = d_rand_get_call_count();
		do_controlcen_dead_frame();
		const int index = Objects[Dead_controlcen_object_num].attached_obj;
		require(index > 0 && Objects[index].type == OBJ_FIREBALL, "dead reactor phase creates an attached burn effect");
		const auto &fireball = Objects[index];
		require(fireball.size >= (native ? 3 * F1_0 : F1_0 / 2) && fireball.size < (native ? 9 * F1_0 : 3 * F1_0 / 2),
		        "reactor burn retains native source scale or ordinary D2 scale");
		require(d_rand_get_call_count() == sim_calls + 5, "reactor cadence and four geometry draws use SIM in original order");
		reactor_fireballs.push_back({ seed, fireball.size, fireball.lifeleft, fireball.pos.x, fireball.pos.y, fireball.pos.z,
		                              d_rand_get_stream_call_count(D_RNG_FX) });
	}
	Dead_controlcen_object_num = -1;
	for (const auto type : { OBJ_PLAYER, OBJ_ROBOT, OBJ_CNTRLCEN })
		for (const fix scale : { F1_0 / 2, F1_0, F1_0 * 3 })
			for (const unsigned seed : { 1u, 456u }) {
				init_test_corridor();
				ConsoleObject->type = type;
				ConsoleObject->id = 0;
				ConsoleObject->size = F1_0;
				d_srand(seed);
				d_srand_stream(D_RNG_FX, seed);
				d_rand_reset_stream_call_count(D_RNG_FX);
				const auto sim_calls = d_rand_get_call_count();
				create_small_fireball_on_object(ConsoleObject, scale, 0);
				const int index = ConsoleObject->attached_obj;
				require(index > 0 && Objects[index].type == OBJ_FIREBALL, "small fireball is created and attached to its source");
				const auto &fireball = Objects[index];
				require(d_rand_get_call_count() == sim_calls + 4, "attached fireball geometry uses four SIM draws");
				require(fireball.size >= (native ? scale : scale / 2) && fireball.size < (native ? scale * 3 : scale * 3 / 2),
				        "native fireball size range retains D1 presentation while ordinary D2 stays smaller");
				small_fireballs.push_back({ type, scale, seed, fireball.size, fireball.lifeleft, fireball.flags,
				                            fireball.pos.x, fireball.pos.y, fireball.pos.z, fireball.rtype.vclip_info.vclip_num,
				                            d_rand_get_stream_call_count(D_RNG_FX) });
			}
	for (const bool owned : { false, true })
		for (const int contents : { 0, VULCAN_AMMO_AMOUNT, VULCAN_WEAPON_AMMO_AMOUNT }) {
			init_test_corridor();
			Players[0].objnum = 0;
			Players[0].flags = 0;
			Players[0].primary_weapon_flags = 1 | (owned ? 1 << VULCAN_INDEX : 0);
			Players[0].primary_weapon = 0;
			Players[0].primary_ammo[VULCAN_INDEX] = 100;
			Players[0].score = 0;
			Players[0].shields = 100 * F1_0;
			object pickup = {};
			pickup.type = OBJ_POWERUP;
			pickup.id = POW_VULCAN_WEAPON;
			pickup.ctype.powerup_info.count = contents;
			const int used = do_powerup(&pickup);
			const int gain = native ? (owned ? VULCAN_AMMO_AMOUNT : VULCAN_WEAPON_AMMO_AMOUNT) : contents;
			require(Players[0].primary_ammo[VULCAN_INDEX] == 100 + gain, "native Vulcan pickup grants its first-weapon minimum or one duplicate ammo box");
			vulcan.push_back({ owned, contents, used, +Players[0].primary_ammo[VULCAN_INDEX], +pickup.ctype.powerup_info.count, +Players[0].score });
		}
	json surfaces = json::array();
	for (int i = 0; i < NumTextures; ++i) {
		const auto &texture = TmapInfo[i];
		if (native) require(!(texture.flags & ~TMI_VOLATILE), "published original surfaces have no D2-only flags");
		surfaces.push_back({ texture.flags, texture.damage, texture.lighting, texture.eclip_num });
	}
	const auto contact_motion = exercise_contact_motion(native);
	const auto robot_blasts = exercise_robot_blasts(native);
	const auto robot_pairs = exercise_robot_pairs(native);
	const auto resource_drops = exercise_resource_drops(native);
	const auto weapon_drops = exercise_weapon_drops(native);
	const auto robot_drops = exercise_robot_drops(native);
	const auto reactor_frames = exercise_reactor_frames(native);
	const auto secondary_explosions = exercise_secondary_explosions(native);
	const auto volatile_impacts = exercise_volatile_impacts(native);
	const auto reactor_impacts = exercise_reactor_impacts(native);
	const auto exploding_walls = exercise_exploding_walls(native);
	const auto opening_doors = exercise_door_open_completion(native);
	Game_mode = 0;
	Player_num = 0;
	N_players = 1;
	Player_is_dead = 0;
	Newdemo_state = ND_STATE_NORMAL;
	std::memset(&cheats, 0, sizeof(cheats));
	FrameTime = F1_0 / 16;
	GameTime64 = 10 * F1_0;
	for (const int parts : { 1, 2 })
		for (const int block_part : { 0, 1 })
			for (const int back : { 0, 1 })
				for (const auto type : { OBJ_PLAYER, OBJ_ROBOT, OBJ_WEAPON, OBJ_FIREBALL })
					for (const fix radius : { 0, F1_0 }) {
						init_test_corridor(4);
						Num_walls = 4;
						std::memset(Walls, 0, 4 * sizeof(*Walls));
						std::memset(ActiveDoors, 0, 2 * sizeof(*ActiveDoors));
						WallAnims[0].num_frames = 8;
						WallAnims[0].play_time = F1_0;
						WallAnims[0].flags = WCF_TMAP1;
						WallAnims[0].open_sound = WallAnims[0].close_sound = -1;
						for (int i = 0; i < 8; ++i) WallAnims[0].frames[i] = i + 1;
						for (int i = 0; i < 4; ++i) {
							Walls[i].segnum = i;
							Walls[i].sidenum = i % 2 ? 5 : 4;
							Walls[i].linked_wall = parts == 2 ? (i + 2) % 4 : -1;
							Walls[i].type = WALL_DOOR;
							Walls[i].flags = WALL_DOOR_AUTO | WALL_DOOR_OPENED;
							Walls[i].state = WALL_DOOR_WAITING;
							Segments[i].sides[Walls[i].sidenum].wall_num = i;
						}
						Num_open_doors = 1;
						ActiveDoors[0].n_parts = parts;
						for (int i = 0; i < parts; ++i) {
							ActiveDoors[0].front_wallnum[i] = i * 2;
							ActiveDoors[0].back_wallnum[i] = i * 2 + 1;
						}
						ActiveDoors[0].time = DOOR_WAIT_TIME - FrameTime;
						vms_vector point = { 0, 0, (block_part * 40 + 10) * F1_0 };
						const int blocker = obj_create(type, 0, block_part * 2 + back, &point, &vmd_identity_matrix, radius, CT_NONE, MT_NONE, RT_NONE);
						require(blocker > 0, "create a real linked-door blocker");
						const bool blocked = radius && block_part == 0 && (native || (type != OBJ_WEAPON && type != OBJ_FIREBALL));
						wall_frame_process();
						require(Walls[0].state == WALL_DOOR_WAITING, "door waits through the exact timeout boundary");
						wall_frame_process();
						require(Walls[0].state == ((!native && blocked) ? WALL_DOOR_WAITING : WALL_DOOR_CLOSING), "native wait ends before obstruction testing; D2 waits for clearance");
						const int wait_state = Walls[0].state;
						for (int i = 0; i < 4; ++i) Walls[i].state = WALL_DOOR_CLOSING;
						ActiveDoors[0].time = 0;
						do_door_close(0);
						require(Walls[0].state == ((!native && blocked) ? WALL_DOOR_OPENING : WALL_DOOR_CLOSING), "obstructed native door pauses while D2 reopens");
						require(!native || !blocked || ActiveDoors[0].time == 0, "native obstruction does not advance animation time");
						json frame = { { "parts", parts }, { "block_part", block_part }, { "back", back }, { "type", type }, { "radius", radius }, { "wait", wait_state }, { "close", +Walls[0].state }, { "time", +ActiveDoors[0].time } };
						frame["walls"] = json::array();
						for (int i = 0; i < parts * 2; ++i)
							frame["walls"].push_back({ Walls[i].state, Walls[i].flags, Segments[i].sides[Walls[i].sidenum].tmap_num });
						Objects[blocker].size = 0;
						for (int i = 0; i < 4; ++i) Walls[i].state = WALL_DOOR_CLOSING;
						ActiveDoors[0].time = 0;
						for (int frame_num = 0; frame_num < 32 && Num_open_doors; ++frame_num) wall_frame_process();
						require(Num_open_doors == 0 && Walls[0].state == WALL_DOOR_CLOSED, "door finishes closing after its blocker leaves");
						for (int i = 0; i < parts * 2; ++i)
							require(Walls[i].state == WALL_DOOR_CLOSED && !(Walls[i].flags & WALL_DOOR_OPENED), "all linked front/back walls finish closed");
						doors.push_back(frame);
					}
	const auto resources = exercise_player_resource_damage(native);
	pickups = resources["pickups"];
	damage = resources["damage"];
	drops = exercise_replacement_drops(native);
	Game_mode = 0;
	return { { "opening_doors", opening_doors }, { "exploding_walls", exploding_walls }, { "reactor_impacts", reactor_impacts }, { "doors", doors }, { "pickups", pickups }, { "vulcan", vulcan }, { "powerup_animation", powerup_animation }, { "object_orientations", object_orientations }, { "small_fireballs", small_fireballs }, { "reactor_fireballs", reactor_fireballs }, { "volatile_impacts", volatile_impacts }, { "damage", damage }, { "drops", drops }, { "surfaces", surfaces }, { "contact_motion", contact_motion }, { "robot_blasts", robot_blasts }, { "robot_pairs", robot_pairs }, { "resource_drops", resource_drops }, { "weapon_drops", weapon_drops }, { "robot_drops", robot_drops }, { "reactor_frames", reactor_frames }, { "secondary_explosions", secondary_explosions } };
}

#include "public_combat_fixture.hpp"
#include "pickup_autoselect_fixture.hpp"
#include "coop_pickup_reward_fixture.hpp"
#include "config_policy_fixture.hpp"
#include "config_roundtrip_fixture.hpp"
#include "keyboard_rebind_fixture.hpp"
#include "secret_origins_fixture.hpp"
#include "d1_text_loader_fixture.hpp"
extern "C" {
#include "matcen_mode.h"
#include "multi.h"
#include "multi_gameplay_options.h"
#include "state_android_shared.h"
#include "game.h"
}
#include "matcen_stations_fixture.hpp"
#include "weapon_order_profile_fixture.hpp"
#include "classic_trigger_demo_fixture.hpp"
#include "classic_asset_demo_fixture.hpp"
#include "network_asset_fixture.hpp"
#include "wall_blast_save_fixture.hpp"

static void write_gameplay_rules_trace(const char *directory, const char *d2_directory, int weapon_trace = 0, const char *native_demo = nullptr, bool shareware = false)
{
	const std::string hog = std::string(directory) + (shareware ? "/descent.hog" : "/DESCENT.HOG");
	require(PHYSFS_mount(directory, nullptr, 1) && PHYSFS_mount(hog.c_str(), nullptr, 1), "mount native gameplay resources");
	GameArg.SndNoSound = GameArg.SndNoMusic = 1;
	GameArg.SysWindow = GameCfg.WindowMode = 1;
	GameCfg.AspectX = 4;
	GameCfg.AspectY = 3;
	Game_screen_mode = SM(640, 480);
	digi_select_system(SDLAUDIO_SYSTEM);
#ifdef DXX_BUILD_DESCENT_II
	require(d1_in_d2_init_base_resources(1), "select native rules before asset initialization");
#endif
	load_text();
	require(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) == 0 && gr_init(Game_screen_mode) == 0, "initialize rule fixture renderer");
	gr_use_palette_table("palette.256");
	gamefont_init();
	gamedata_init();
#ifdef DXX_BUILD_DESCENT_II
	d1_in_d2_init_startup_bitmaps();
	char mission[] = "descent";
#else
	char mission[] = "";
	(void) d2_directory;
#endif
	require(load_mission_by_name(mission), "select native gameplay mission");
	if (weapon_trace == 8) {
		write_wall_blast_save_trace(d2_directory, native_demo, shareware);
		return;
	}
#ifdef DXX_BUILD_DESCENT_II
	if (weapon_trace == 7) {
		exercise_network_asset_missions(d2_directory);
		return;
	}
	if (weapon_trace == 6) {
		exercise_classic_asset_missions(d2_directory);
		return;
	}
	if (weapon_trace == 5) {
		const auto report = exercise_classic_trigger_missions(d2_directory).dump(2) + "\n";
		write_fixture("classic-mission-report.json", bytes(report.begin(), report.end()));
		return;
	}
#endif
	if (shareware && (weapon_trace == 1 || weapon_trace == 9)) {
		key_init();
		mouse_init();
		texmerge_init(10);
		init_game();
		Game_mode = 0;
		GameArg.SysInputDemoNoRender = 1;
		Player_num = 0;
		N_players = 1;
		std::strcpy(Players[0].callsign, "picktest");
		Difficulty_level = 2;
		input_demo_set_skip_level_intro(1);
		StartNewGame(1);
	}
	if (weapon_trace == 1) write_pickup_asset_profile(shareware, false);
	const auto native = weapon_trace == 9 ? exercise_public_combat_rules(true) : weapon_trace == 4 ? exercise_weapon_order_profile(native_demo, d2_directory)
	                                                                         : weapon_trace == 3   ? exercise_classic_cutoff()
	                                                                         : weapon_trace == 2   ? exercise_weapon_selection(true)
	                                                                         : weapon_trace == 1   ? exercise_pickup_autoselect(true)
	                                                                                               : exercise_gameplay_rules(true);
	const std::string result = native.dump(2) + "\n";
	write_fixture("rules.json", bytes(result.begin(), result.end()));
	if (weapon_trace == 4) return;
#ifdef DXX_BUILD_DESCENT_II
	if (d2_directory) {
		const std::string d2_hog = std::string(d2_directory) + (shareware ? "/d2demo.hog" : "/descent2.hog");
		require(PHYSFS_mount(d2_directory, nullptr, 0) && PHYSFS_mount(d2_hog.c_str(), nullptr, 0), "mount D2 for ordinary-rule regression");
		char retail_mission[] = "d2", public_mission[] = "d2demo";
		char *d2_mission = shareware ? public_mission : retail_mission;
		require(load_mission_by_name(d2_mission), "select ordinary D2 mission");
		// Built-in demo mission selection defers bank preparation to normal level loading
		if (shareware) {
			input_demo_set_skip_level_intro(1);
			StartNewGame(1);
		}
		require(!d1_in_d2_use_d1_gameplay(), "ordinary D2 rules use an actual installed D2 bank");
		const std::vector<segment2> previous_segments(Segment2s, Segment2s + Highest_segment_index + 1);
		require(!d1_in_d2_initialize_level_ambience() &&
		            std::memcmp(Segment2s, previous_segments.data(), previous_segments.size() * sizeof(segment2)) == 0,
		        "D1 ambience preparation leaves ordinary D2 segment data intact");
		const fix boss_health[] = { 500 * F1_0, 1250 * F1_0, 1500 * F1_0, 1750 * F1_0, 2000 * F1_0 };
		for (int difficulty = 0; difficulty < NDL; ++difficulty)
			require(boss_health_maximum_for_difficulty(2000 * F1_0, difficulty) == boss_health[difficulty],
			        "ordinary D2 retains difficulty-scaled boss health");
		if (weapon_trace == 1) write_pickup_asset_profile(shareware, true);
		const auto d2 = weapon_trace == 9 ? exercise_public_combat_rules(false) : weapon_trace == 2 ? exercise_weapon_selection(false)
		                                                                      : weapon_trace == 1   ? exercise_pickup_autoselect(false)
		                                                                                            : exercise_gameplay_rules(false);
		for (size_t i = 0; (!weapon_trace || weapon_trace == 9) && i < native["damage"].size(); ++i) {
			const auto &entry = native["damage"][i];
			const int divisor = entry[0] == 0 ? (entry[2] == 2 ? 4 : 2) : 1;
			require(d2["damage"][i][3] == entry[3].get<int>() / divisor, "ordinary D2 retains its contact and explosion trainee reductions");
		}
		const std::string d2_result = d2.dump(2) + "\n";
		write_fixture("rules-d2.json", bytes(d2_result.begin(), d2_result.end()));
	}
#endif
	std::puts("Gameplay rules trace passed");
}

// Exercise real firing and blob rendering with original and level-local artwork
static void write_weapon_art_trace(const char *directory, const char *d2_directory)
{
	using nlohmann::json;
	const std::string hog = std::string(directory) + "/DESCENT.HOG";
	require(PHYSFS_mount(directory, nullptr, 1) && PHYSFS_mount(hog.c_str(), nullptr, 1), "mount original weapon resources");
	if (d2_directory) {
		const std::string d2_hog = std::string(d2_directory) + "/descent2.hog";
		require(PHYSFS_mount(d2_directory, nullptr, 1) && PHYSFS_mount(d2_hog.c_str(), nullptr, 1), "mount optional D2 weapon fixture resources");
	}
	Game_mode = 0;
	GameArg.SndNoSound = GameArg.SndNoMusic = 1;
	GameArg.SysWindow = GameCfg.WindowMode = 1;
	GameCfg.AspectX = 4;
	GameCfg.AspectY = 3;
	GameCfg.TexFilt = 0;
	Game_screen_mode = SM(640, 480);
	digi_select_system(SDLAUDIO_SYSTEM);
#ifdef DXX_BUILD_DESCENT_II
	require(d1_in_d2_init_base_resources(1), "select original weapon resources before initialization");
#endif
	load_text();
	require(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) == 0 && gr_init(Game_screen_mode) == 0, "initialize weapon art renderer");
	gr_use_palette_table("palette.256");
	gamefont_init();
	gamedata_init();
#ifdef DXX_BUILD_DESCENT_II
	d1_in_d2_init_startup_bitmaps();
	char mission[] = "descent";
#else
	char mission[] = "";
#endif
	texmerge_init(10);
	init_game();
	require(load_mission_by_name(mission), "select First Strike for weapon rendering");
	const std::string level_name = Level_names[0];
	const std::string custom_name = level_name.substr(0, level_name.find_last_of('.')) + ".dtx";
	PHYSFS_delete(custom_name.c_str());
	Player_num = 0;
	N_players = 1;
	std::strcpy(Players[0].callsign, "weapnart");
	Difficulty_level = 2;
	init_player_stats_game(0);
	json trace = json::array();
	bytes original_pixels;
	for (const char *phase : { "base", "reload", "custom", "retired", "after-d2" }) {
#ifdef DXX_BUILD_DESCENT_II
		if (d2_directory && !std::strcmp(phase, "after-d2")) {
			char d2_mission[] = "d2";
			require(load_mission_by_name(d2_mission), "switch to ordinary D2 before returning to original weapon art");
			input_demo_set_skip_level_intro(1);
			StartNewGame(1);
			test_loaded_d1_weapon_firing(false);
			require(load_mission_by_name(mission), "return to First Strike after ordinary D2 weapon firing");
		}
#endif
		if (!std::strcmp(phase, "custom")) {
			// Named old-PIG replacement with non-square transparent artwork
			bytes data;
			append_int(data, 1);
			append_int(data, 0);
			bytes header(17);
			std::memcpy(header.data(), "sprdblob", 8);
			header[9] = 16;
			header[10] = 8;
			header[11] = BM_FLAG_TRANSPARENT;
			append(data, header);
			for (int y = 0; y < 8; ++y)
				for (int x = 0; x < 16; ++x)
					data.push_back(x == 0 || y == 0 || x == 15 || y == 7 ? TRANSPARENCY_COLOR : static_cast<ubyte>(20 + x + y));
			write_fixture(custom_name.c_str(), data);
		} else if (!std::strcmp(phase, "retired"))
			require(PHYSFS_delete(custom_name.c_str()), "remove custom projectile art before base reload");
#ifdef DXX_BUILD_DESCENT_II
		input_demo_set_skip_level_intro(1);
		StartNewGame(1);
#else
		StartNewLevelSub(1, 0, 0);
#endif
		// The resource lifecycle above is real; the empty corridor isolates firing
		// and rendering from moving enemies, level lighting and occluding walls
		init_test_corridor(3);
		Viewer = ConsoleObject = &Objects[0];
		Players[0].objnum = 0;
		Viewer->type = OBJ_PLAYER;
		Viewer->id = 0;
		Viewer->orient = vmd_identity_matrix;
		Viewer->pos = vmd_zero_vector;
		Players[0].primary_weapon = SPREADFIRE_INDEX;
		Players[0].primary_weapon_flags = HAS_SPREADFIRE_FLAG;
		Players[0].energy = 100 * F1_0;
		Player_is_dead = 0;
		FrameTime = F1_0 / 64;
		GameTime64 = 10 * F1_0;
		laser_runtime_state runtime = {};
		laser_set_runtime_state(&runtime);
		const int accounting = Primary_weapon_to_weapon_info[SPREADFIRE_INDEX];
		require(accounting == 12, "original Spreadfire accounting identity");
		for (int volley = 0; volley < 2; ++volley) {
			Next_laser_fire_time = GameTime64;
			const fix energy_before = Players[0].energy;
			const int first_slot = Highest_object_index + 1;
			do_laser_firing_player();
			json shots = json::array();
			std::vector<object> emitted;
			for (int i = first_slot; i <= Highest_object_index; ++i) {
				const object &shot = Objects[i];
				if (shot.type != OBJ_WEAPON || shot.ctype.laser_info.parent_num != 0) continue;
				require(shot.id == 20 && Weapon_info[shot.id].render_type == WEAPON_RENDER_BLOB, "actual D1 Spreadfire emits original blob projectile 20");
				emitted.push_back(shot);
				shots.push_back({ { "id", shot.id }, { "size", shot.size }, { "damage", shot.shields }, { "life", shot.lifeleft }, { "position", { shot.pos.x, shot.pos.y, shot.pos.z } }, { "velocity", { shot.mtype.phys_info.velocity.x, shot.mtype.phys_info.velocity.y, shot.mtype.phys_info.velocity.z } } });
			}
			require(emitted.size() == 3, "each real Spreadfire volley emits three pellets");
			const bitmap_index bitmap = Weapon_info[20].bitmap;
			PIGGY_PAGE_IN(bitmap);
			grs_bitmap *source = &GameBitmaps[bitmap.index];
			require(std::strcmp(piggy_game_bitmap_name(source), "sprdblob") == 0, "projectile resolves to original sprdblob");
			grs_bitmap *decoded = (source->bm_flags & BM_FLAG_RLE) ? rle_expand_texture(source) : source;
			bytes pixels;
			for (int y = 0; y < decoded->bm_h; ++y)
				pixels.insert(pixels.end(), decoded->bm_data + y * decoded->bm_rowsize, decoded->bm_data + y * decoded->bm_rowsize + decoded->bm_w);
			if (!std::strcmp(phase, "base")) original_pixels = pixels;
			else require((pixels == original_pixels) == (std::strcmp(phase, "custom") != 0), "custom projectile pixels replace and retire correctly");
			if (!std::strcmp(phase, "custom")) require(source->bm_w == 16 && source->bm_h == 8, "custom projectile dimensions survive normal loading");
			const std::string stem = std::string(phase) + "-" + std::to_string(volley);
			write_fixture((stem + ".indexed").c_str(), pixels);
			write_fixture((stem + ".palette").c_str(), bytes(gr_palette, gr_palette + 768));
			gr_set_current_canvas(nullptr);
			glClearColor(0, 0, 0, 1);
			glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
			g3_start_frame();
			vms_vector eye = { 0, 0, -8 * F1_0 };
			g3_set_view_matrix(&eye, &Viewer->orient, F1_0);
			for (object shot : emitted) {
				// Sample the emitted trajectory at a fixed age without world updates
				vm_vec_scale_add2(&shot.pos, &shot.mtype.phys_info.velocity, F1_0 / 8);
				Laser_render(&shot);
			}
			g3_end_frame();
			bytes rgb(SWIDTH * SHEIGHT * 3);
			glPixelStorei(GL_PACK_ALIGNMENT, 1);
			glReadBuffer(GL_BACK);
			glReadPixels(0, 0, SWIDTH, SHEIGHT, GL_RGB, GL_UNSIGNED_BYTE, rgb.data());
			require(glGetError() == GL_NO_ERROR && std::any_of(rgb.begin(), rgb.end(), [](ubyte value) { return value != 0; }), "actual projectile renderer produces visible pixels without GL errors");
			write_fixture((stem + ".rgb").c_str(), rgb);
#ifdef HAVE_LIBPNG
			png_image image = {};
			image.version = PNG_IMAGE_VERSION;
			image.width = SWIDTH;
			image.height = SHEIGHT;
			image.format = PNG_FORMAT_RGB;
			require(png_image_write_to_file(&image, (stem + ".png").c_str(), 0, rgb.data(), -SWIDTH * 3, nullptr) != 0, "write rendered projectile review artifact");
#endif
			trace.push_back({ { "frame", stem }, { "accounting", accounting }, { "energy_used", energy_before - Players[0].energy }, { "cooldown", Next_laser_fire_time - GameTime64 }, { "shots", shots }, { "bitmap", bitmap.index }, { "name", piggy_game_bitmap_name(source) }, { "width", source->bm_w }, { "height", source->bm_h }, { "transparent", !!(source->bm_flags & BM_FLAG_TRANSPARENT) } });
			GameTime64 = Next_laser_fire_time;
		}
	}
	const std::string result = trace.dump(2) + "\n";
	write_fixture("weapon-art.json", bytes(result.begin(), result.end()));
	std::puts("Weapon art trace passed");
}

#include "fixed_gameplay_view_fixture.hpp"

// Compare CPU collection against the actual draw, then export native/imported lists
static void write_render_candidates_trace(const char *directory, bool public_assets = false, bool native_d2 = false)
{
	using nlohmann::json;
#ifndef DXX_BUILD_DESCENT_II
	require(!native_d2, "native D2 renderer fixture requires the D2 engine");
#endif
	const std::string hog = std::string(directory) + (native_d2 ? "/d2demo.hog" : public_assets ? "/descent.hog"
	                                                                                            : "/DESCENT.HOG");
	require(PHYSFS_mount(directory, nullptr, 1) && PHYSFS_mount(hog.c_str(), nullptr, 1), "mount original candidate-test resources");
	GameArg.SndNoSound = GameArg.SndNoMusic = 1;
	GameArg.SysWindow = GameCfg.WindowMode = 1;
	GameCfg.AspectX = native_d2 ? 3 : 4;
	GameCfg.AspectY = native_d2 ? 4 : 3;
	GameCfg.TexFilt = 0;
	Game_screen_mode = SM(640, 480);
	digi_select_system(SDLAUDIO_SYSTEM);
#ifdef DXX_BUILD_DESCENT_II
	if (!native_d2) require(d1_in_d2_init_base_resources(1), "select D1 candidate-test resources");
#endif
	load_text();
	require(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) == 0 && gr_init(Game_screen_mode) == 0, "initialize candidate-test renderer");
	char palette[] = "palette.256";
	gr_use_palette_table(palette);
	gamefont_init();
	gamedata_init();
#ifdef DXX_BUILD_DESCENT_II
	d1_in_d2_init_startup_bitmaps();
	char mission[8] = "descent";
	if (native_d2) std::strcpy(mission, "d2demo");
#else
	char mission[] = "";
#endif
	texmerge_init(10);
	init_game();
	require(load_mission_by_name(mission), "load candidate-test mission");
	Player_num = 0;
	N_players = 1;
	std::strcpy(Players[0].callsign, "viewtest");
	Difficulty_level = 2;
	init_player_stats_game(0);
	json trace = json::array();
	auto check_view = [&](int scene, int pose, int width, int height, int rear, int classic, fix offset) {
		std::fprintf(stderr, "Candidate draw scene=%d pose=%d viewport=%dx%d rear=%d classic=%d offset=%d\n", scene, pose, width, height, rear, classic, offset);
		grs_canvas canvas;
		gr_init_sub_canvas(&canvas, &grd_curscreen->sc_canvas, 0, 0, width, height);
		gr_set_current_canvas(&canvas);
		Rear_view = rear;
		GameCfg.ClassicDepth = classic;
		Endlevel_sequence = 0;
		Player_fired_laser_this_frame = -1;
		std::memset(Automap_visited, 0, sizeof(Automap_visited));
#ifdef DXX_BUILD_DESCENT_II
		update_rendered_data(0, Viewer, rear, 0);
		render_frame(offset, 0);
		const std::vector<short> drawn(Window_rendered_data[0].rendered_objects,
		                               Window_rendered_data[0].rendered_objects + Window_rendered_data[0].num_objects);
#else
		render_frame(offset);
		const std::vector<short> drawn(Ordered_rendered_object_list, Ordered_rendered_object_list + Num_rendered_objects);
#endif
		const std::vector<ubyte> actual_map(Automap_visited, Automap_visited + MAX_SEGMENTS);
		const std::vector<object> before(Objects, Objects + Highest_object_index + 1);
		const auto sim_calls = d_rand_get_call_count(), fx_calls = d_rand_get_stream_call_count(D_RNG_FX);
		unsigned sim_state = 0, fx_state = 0;
		const int has_sim = d_rand_get_state(&sim_state), has_fx = d_rand_get_stream_state(D_RNG_FX, &fx_state);
		short candidates[MAX_RENDERED_OBJECTS];
		const int count = render_collect_view_objects(offset, candidates);
		require(count >= 0 && std::vector<short>(candidates, candidates + count) == drawn, "CPU candidate list equals the actual renderer, including order");
		require(!std::memcmp(before.data(), Objects, before.size() * sizeof(object)), "CPU candidate preparation does not mutate live objects");
		unsigned after_sim = 0, after_fx = 0;
		require(d_rand_get_state(&after_sim) == has_sim && d_rand_get_stream_state(D_RNG_FX, &after_fx) == has_fx &&
		            after_sim == sim_state && after_fx == fx_state && sim_calls == d_rand_get_call_count() && fx_calls == d_rand_get_stream_call_count(D_RNG_FX),
		        "CPU candidate preparation preserves both RNG states and counts");
		short gameplay[MAX_RENDERED_OBJECTS];
		require(render_collect_gameplay_objects(gameplay) >= 0 && std::equal(actual_map.begin(), actual_map.end(), Automap_visited),
		        "fixed gameplay collection preserves map discovery produced by the actual camera render");
		trace.push_back({ { "scene", scene }, { "pose", pose }, { "width", width }, { "height", height }, { "rear", rear }, { "classic", classic }, { "offset", offset }, { "candidates", drawn }, { "segments", std::vector<short>(Render_list, Render_list + N_render_segs) } });
		gr_set_current_canvas(nullptr);
	};
	for (const int level : native_d2 ? std::vector<int>{ 1, 2, 3 } : public_assets ? std::vector<int>{ 1, 4, 7 }
	                                                                               : std::vector<int>{ 1, 14, 27 }) {
		std::fprintf(stderr, "Candidate level load %d\n", level);
#ifdef DXX_BUILD_DESCENT_II
		input_demo_set_skip_level_intro(1);
		StartNewGame(level);
#else
		StartNewLevelSub(level, 0, 0);
#endif
		Viewer = ConsoleObject = &Objects[Players[Player_num].objnum];
		for (int pose = 0; pose < 8; ++pose) {
			const int segment = pose * Highest_segment_index / 8;
			compute_segment_center(&Viewer->pos, &Segments[segment]);
			obj_relink(static_cast<int>(Viewer - Objects), segment);
			vms_angvec angles = { static_cast<fixang>(pose * 1777), static_cast<fixang>(pose * 991), static_cast<fixang>(pose * 8191) };
			vm_angles_2_matrix(&Viewer->orient, &angles);
			for (const int classic : { 0, 1 })
				for (const int rear : { 0, 1 })
					for (const int viewport : { 0, 1, 2 })
						check_view(level, pose, viewport == 0 ? 640 : 320, viewport == 2 ? 200 : 320, rear, classic, pose & 1 ? F1_0 / 4 : 0);
		}
	}
	// Dense mixed rows hit D1's 49-object sort limit and linked-row migration
	for (const int density : { 8, 48, 64, 96 }) {
		init_test_corridor(3);
		Viewer = ConsoleObject = &Objects[0];
		Players[0].objnum = 0;
		Viewer->type = OBJ_PLAYER;
		Viewer->orient = vmd_identity_matrix;
		for (int i = 0; i < density; ++i) {
			const int segment = density >= 64 ? 0 : i % 3;
			vms_vector position;
			compute_segment_center(&position, &Segments[segment]);
			position.x += (i % 5 - 2) * F1_0 / 4;
			position.z += (i % 7 - 3) * F1_0;
			const auto type = i % 4 == 0 ? OBJ_ROBOT : i % 4 == 1 ? OBJ_FIREBALL
			                                                      : OBJ_WEAPON;
			require(obj_create(type, 0, segment, &position, &vmd_identity_matrix, (i % 3 + 1) * 4 * F1_0,
			                   type == OBJ_WEAPON ? CT_WEAPON : CT_NONE, MT_NONE, RT_NONE) > 0,
			        "create dense candidate scene");
		}
		for (const int classic : { 0, 1 })
			for (const int rear : { 0, 1 })
				check_view(-density, 0, 640, 480, rear, classic, 0);
	}
	// Actual forward and rear draws must continue to discover their own mine.
	init_test_corridor(5);
	Viewer = ConsoleObject = &Objects[0];
	ConsoleObject->type = OBJ_PLAYER;
	ConsoleObject->orient = vmd_identity_matrix;
	compute_segment_center(&ConsoleObject->pos, &Segments[2]);
	obj_relink(0, 2);
	Players[0].objnum = 0;
	check_view(-200, 0, 640, 480, 0, 0, 0);
	require(Automap_visited[4] && !Automap_visited[0], "actual forward camera discovers its forward corridor");
	check_view(-200, 0, 640, 480, 1, 0, 0);
	require(Automap_visited[0] && !Automap_visited[4], "actual rear camera still discovers the rear corridor under fixed-forward gameplay policy");
	short untouched[MAX_RENDERED_OBJECTS];
	std::fill(std::begin(untouched), std::end(untouched), static_cast<short>(123));
	Endlevel_sequence = 1;
	require(render_collect_view_objects(0, untouched) == -1 && untouched[0] == 123, "endlevel retains the prior candidate list");
	Endlevel_sequence = 0;
	const std::string output = trace.dump(2) + "\n";
	write_fixture("candidates.json", bytes(output.begin(), output.end()));
	std::fprintf(stderr, "PASS: %zu CPU/renderer candidate lists match\n", trace.size());
}

void test_autoselect();

#ifdef USE_SDLMIXER
#include "music_pcm_fixture.hpp"
// Exercise the real mixer with simultaneous D1 and optional D2 sample rates
static void test_mixed_rate_sound_conversion()
{
	static char dummy_driver[] = "SDL_AUDIODRIVER=dummy";
	// sdl12-compat defaults to SDL2 resampling; this control requires SDL1 sample-and-hold
	static char legacy_conversion[] = "SDL12COMPAT_COMPATIBILITY_AUDIOCVT=1";
	require(SDL_putenv(legacy_conversion) == 0, "select legacy SDL conversion control");
	require(SDL_putenv(dummy_driver) == 0 && SDL_InitSubSystem(SDL_INIT_AUDIO) == 0,
	        "initialize isolated mixer audio device");
#ifdef DXX_BUILD_DESCENT_II
	const int saved_rate = GameArg.SndDigiSampleRate;
#endif
	digi_sound saved_samples[2] = { GameSounds[0], GameSounds[1] };
	for (int output_rate : { 44100, 48000 }) {
		require(Mix_OpenAudio(output_rate, AUDIO_S16SYS, 2, 512) == 0, "open mixer conversion fixture");
		int actual_rate, channels;
		Uint16 format;
		require(Mix_QuerySpec(&actual_rate, &format, &channels) && actual_rate == output_rate && channels == 2 && format == AUDIO_S16SYS,
		        "mixer fixture has the requested output format");
		for (int selected_rate : { SAMPLE_RATE_11K, SAMPLE_RATE_22K }) {
#ifdef DXX_BUILD_DESCENT_II
			GameArg.SndDigiSampleRate = selected_rate;
#endif
			std::vector<bytes> samples;
			for (int source_rate : { SAMPLE_RATE_11K, SAMPLE_RATE_22K }) {
				samples.emplace_back(source_rate);
				for (int i = 0; i < source_rate; ++i)
					samples.back()[i] = (i * 440 / source_rate) % 2 ? 192 : 64;
				const int slot = static_cast<int>(samples.size()) - 1;
				GameSounds[slot].bits = 8;
				GameSounds[slot].freq = source_rate;
				GameSounds[slot].length = source_rate;
				GameSounds[slot].data = samples.back().data();
				mixdigi_convert_sound(slot);
				std::fprintf(stderr, "Mixer source=%d selected=%d output=%d bytes=%u expected=%d\n",
				             source_rate, selected_rate, actual_rate, SoundChunks[slot].alen, actual_rate * channels * 2);
				require(SoundChunks[slot].abuf && SoundChunks[slot].alen == static_cast<Uint32>(actual_rate * channels * 2),
				        "each one-second source retains its duration regardless of the selected bank rate");
				int transitions = 0;
				Sint16 previous = 0;
				for (int frame = 0; frame < actual_rate; ++frame) {
					Sint16 left, right;
					std::memcpy(&left, SoundChunks[slot].abuf + frame * 4, 2);
					std::memcpy(&right, SoundChunks[slot].abuf + frame * 4 + 2, 2);
					require(left == right && (left == -16384 || left == 16384), "conversion preserves mono amplitude in both output channels");
					if (frame && left != previous) ++transitions;
					previous = left;
				}
				require(transitions == 439, "one-second conversion retains the source waveform frequency");
				if (actual_rate == 44100) {
					SDL_AudioCVT legacy;
					require(SDL_BuildAudioCVT(&legacy, AUDIO_U8, 1, source_rate, format, channels, actual_rate) >= 0,
					        "prepare original integer-ratio conversion control");
					bytes buffer(samples.back().size() * legacy.len_mult);
					std::memcpy(buffer.data(), samples.back().data(), samples.back().size());
					legacy.buf = buffer.data();
					legacy.len = source_rate;
					require(SDL_ConvertAudio(&legacy) == 0 && legacy.len_cvt == static_cast<int>(SoundChunks[slot].alen) &&
					            std::memcmp(buffer.data(), SoundChunks[slot].abuf, legacy.len_cvt) == 0,
					        "44.1 kHz output retains the original converted PCM byte for byte");
				}
				ubyte *cached = SoundChunks[slot].abuf;
				mixdigi_convert_sound(slot);
				require(SoundChunks[slot].abuf == cached, "repeated conversion reuses the live sample cache");
			}
#ifdef DXX_BUILD_DESCENT_II
			digi_mixer_free_cached_sounds();
#else
			// Native host D1 has no public cache-retirement operation
			for (int slot = 0; slot < 2; ++slot) {
				std::free(SoundChunks[slot].abuf);
				std::memset(&SoundChunks[slot], 0, sizeof(SoundChunks[slot]));
			}
#endif
			require(!SoundChunks[0].abuf && !SoundChunks[1].abuf, "bank retirement clears both converted rates");
		}
		Mix_CloseAudio();
	}
	GameSounds[0] = saved_samples[0];
	GameSounds[1] = saved_samples[1];
#ifdef DXX_BUILD_DESCENT_II
	GameArg.SndDigiSampleRate = saved_rate;
#endif
	SDL_QuitSubSystem(SDL_INIT_AUDIO);
}
#endif

static void test_mission_movie_scan(const char *vertigo_directory)
{
#ifdef DXX_BUILD_DESCENT_II
	Mission mission = {};
	Current_mission = &mission;
	mission.descent_version = 2;
	mission.enhanced = 2;
	char stem[] = "fixture";
	mission.filename = stem;
	std::strcpy(mission.briefing_text_filename, "brief.tex");
	const std::string script = ";$Rx\n$S1\n$R3\n$R9\n$P\n$R3\n$$Rx\n";
	write_fixture("brief.tex", bytes(script.begin(), script.end()));
	using json = nlohmann::ordered_json;
	auto scan = mission_movie_scan::collect<json>();
	require(scan["missing"] == json::array({ "rb3.mve", "rb9.mve" }), "scan real briefing selectors, excluding comments and escaped commands");
	require(scan["required"].size() == 2, "deduplicate movie dependencies");
	bytes library = { 'D', 'M', 'V', 'L' };
	append_int(library, 2);
	for (const char *name : { "RB3.MVE", "RB9.mve" }) {
		bytes entry(13);
		std::memcpy(entry.data(), name, std::strlen(name));
		append(library, entry);
		append_int(library, 1);
	}
	append(library, { 1, 2 });
	write_fixture("fixture-l.mvl", library);
	scan = mission_movie_scan::collect<json>();
	require(scan["missing"].empty(), "low-resolution library satisfies authored movie references with mixed case");
	require(!PHYSFS_exists("RB3.MVE"), "movie scan releases its temporary library mounts");
	require(PHYSFS_delete("fixture-l.mvl"), "remove low-resolution movie fixture");
	write_fixture("fixture-h.mvl", library);
	require(mission_movie_scan::collect<json>()["missing"].empty(), "high-resolution library satisfies movie references");
	require(PHYSFS_delete("fixture-h.mvl"), "remove high-resolution movie fixture");
	require(mission_movie_scan::collect<json>()["missing"].size() == 2, "fresh scan sees removed movie media");
	write_fixture("rb3.mve", { 1 });
	require(mission_movie_scan::collect<json>()["missing"] == json::array({ "rb9.mve" }), "loose movies satisfy individual references");
	require(PHYSFS_delete("rb3.mve") && PHYSFS_delete("brief.tex"), "release movie fixtures");
	mission.builtin_hogsize = FULL_MISSION_HOGSIZE;
	mission.last_level = 24;
	scan = mission_movie_scan::collect<json>();
	for (const char *name : { "pla.mve", "plg.mve", "esa.mve", "end.mve" })
		require(std::find(scan["required"].begin(), scan["required"].end(), name) != scan["required"].end(), "scan campaign intro, fly-out and ending movies from engine selection");
	mission.builtin_hogsize = 0;
	mission.descent_version = 1;
	require(mission_movie_scan::collect<json>()["status"] == "not_applicable", "D1 robot model selectors are not movie dependencies");
	if (vertigo_directory) {
		mission.descent_version = 2;
		char vertigo[] = "d2x";
		mission.filename = vertigo;
		std::strcpy(mission.briefing_text_filename, "d2x.txb");
		const std::string hog = std::string(vertigo_directory) + "/MISSIONS/D2X.HOG";
		require(PHYSFS_mount(hog.c_str(), nullptr, 0), "mount original Vertigo HOG");
		scan = mission_movie_scan::collect<json>();
		require(scan["required"].size() == 10 && scan["missing"].size() == 10, "original TXB references ten unavailable robot movies");
		require(PHYSFS_mount(vertigo_directory, nullptr, 0), "mount original Vertigo movie installation");
		scan = mission_movie_scan::collect<json>();
		require(scan["required"].size() == 10 && scan["missing"].empty(), "all original Vertigo movies resolve after importing media");
		require(!PHYSFS_exists("RB3.MVE"), "original movie archive released after scanning");
		require(PHYSFS_unmount(vertigo_directory) && PHYSFS_unmount(hog.c_str()), "release original Vertigo assets");
	}
	Current_mission = nullptr;
#else
	require(mission_movie_scan::collect<nlohmann::ordered_json>()["status"] == "not_applicable", "D1 does not require MVE movie files");
	(void) vertigo_directory;
#endif
	std::puts("PASS: mission movie dependency scan");
}

#include "gameplay_view_lifecycle_fixture.hpp"
#include "recording_asset_fingerprint_fixture.hpp"
#include "public_level_replay_fixture.hpp"
#include "public_save_continuation_fixture.hpp"
#include "authored_matcen_save_fixture.hpp"
#include "active_save_runtime_fixture.hpp"
#include "timer_save_runtime_fixture.hpp"
#include "wiggle_save_runtime_fixture.hpp"
#include "save_epoch_runtime_fixture.hpp"
#include "fusion_save_runtime_fixture.hpp"
#include "guided_save_runtime_fixture.hpp"
#include "d1_save_translation_runtime_fixture.hpp"
#include "../app/src/main/cpp/headless/headless_runtime.hpp"

static void init_matcen_fixture(const char *directory, const char *archive, char *mission, const char *extra = nullptr)
{
	const std::string hog = std::string(directory) + archive;
	require(PHYSFS_mount(directory, nullptr, 1) && PHYSFS_mount(hog.c_str(), nullptr, 1), "mount station resources");
	if (extra)
		require(PHYSFS_mount(extra, nullptr, 0), "mount authored extra mission stage");
	char error[256] = "";
	require(input_demo_configure_startup_fp_environment(error, sizeof(error)), error);
#ifndef NDEBUG
	GameArg.DbgShowMemInfo = 1;
#endif
	Game_mode = GM_NORMAL;
	GameArg.SndNoSound = GameArg.SndNoMusic = 1;
	GameArg.SysInputDemoNoRender = 1;
	GameCfg.AspectX = 4;
	GameCfg.AspectY = 3;
	Game_screen_mode = SM(640, 480);
	load_headless_text();
	require(init_headless_audio(), "initialize station fixture without video");
	char palette[] = "palette.256";
	gr_use_palette_table(palette);
	init_headless_game_data();
	texmerge_init(10);
#ifdef DXX_BUILD_DESCENT_II
	d1_in_d2_init_startup_bitmaps();
#endif
	require(init_headless_screen(error, sizeof(error)), error);
	grd_curscreen->sc_aspect = F1_0; // Keep the reference fixture's square pixels
	init_headless_game();
	new_player_config();
	require(load_mission_by_name(mission), "load station mission");
	Player_num = 0;
	N_players = 1;
	std::strcpy(Players[0].callsign, "stations");
}

#include "public_matcen_stations_fixture.hpp"
#include "authored_matcen_fixture.hpp"
#ifdef DXX_BUILD_DESCENT_II
#include "fcd_audio_cache_fixture.hpp"
#endif

extern "C" int game_handler(window *, d_event *, void *);

static void test_game_window_close()
{
	// Exercise the production non-local return without starting a level or renderer
	grs_canvas canvas{};
	unsigned char pixel = 0;
	gr_init_canvas(&canvas, &pixel, BM_LINEAR, 1, 1);
	auto *menu = window_create(&canvas, 0, 0, 1, 1, [](window *, d_event *, void *) { return 0; }, nullptr);
	require(menu != nullptr, "create a menu to restore");
	for (int i = 0; i < 3; ++i) {
		require(hide_menus(), "hide the previous menu before entering a game");
		auto *game_window = window_create(&canvas, 0, 0, 1, 1, [](window *wind, d_event *event, void *data) { return event->type == EVENT_WINDOW_CLOSED ? game_handler(wind, event, data) : 0; }, nullptr);
		require(game_window != nullptr, "create a game window");
		if (!setjmp(LeaveEvents)) {
			window_close(game_window);
			require(false, "game close must return to the event loop");
		}
		require(window_get_front() == menu, "restore the menu on each game close");
	}
	require(window_close(menu) && !window_get_first(), "release the last window");
}

static void verify_headless_audio_closed()
{
	if (SDL_WasInit(SDL_INIT_AUDIO)) {
		std::fputs("Headless audio is still initialized at process teardown\n", stderr);
		std::abort();
	}
#ifdef USE_SDLMIXER
	int frequency, channels;
	Uint16 format;
	if (Mix_QuerySpec(&frequency, &format, &channels)) {
		std::fputs("Headless mixer is still open at process teardown\n", stderr);
		std::abort();
	}
#endif
	std::puts("Headless audio is closed at process teardown");
}

static void test_player_status_updates()
{
	require(!First_status, "start with an empty observatory status list");
	game_status streak = { GST_KILL_STREAK, "two", nullptr };
	game_status run = { GST_RUN, "run", nullptr };
	add_player_status(1, streak);
	add_player_status(1, run);
	add_player_status(2, run);
	std::strcpy(streak.text, "three");
	add_player_status(1, streak);
	const auto *first = First_status->statuses;
	require(first && std::strcmp(first->text, "three") == 0 && first->next && first->next->type == GST_RUN,
	        "refreshing a kill streak keeps the player's run visible");
	remove_player_status(1, GST_KILL_STREAK);
	require(First_status->pnum == 1 && First_status->statuses->type == GST_RUN,
	        "removing one status leaves the other in place");
	remove_player_status(1, GST_RUN);
	require(First_status && First_status->pnum == 2, "removing the final status preserves other players");
	remove_player_status(2, GST_RUN);
	require(!First_status, "removing every status releases the player list");
}

static void test_udp_team_and_observer_slots()
{
	netgame_info game = {};
	player players[MAX_PLAYERS] = {};
	int added = 0;
	const auto select_slot = [&](int existing) {
		return android_net_udp_select_welcome_player_slot(existing, MAX_PLAYERS, MAX_PLAYERS,
		                                                  MAX_PLAYERS, 0, F1_0, players, &game, &added);
	};
	for (int i = 0; i < MAX_PLAYERS; ++i)
		players[i].connected = game.players[i].connected = CONNECT_PLAYING;
	game.team_vector = 1;
	const int full = select_slot(-1);
	require(full == ANDROID_NET_UDP_WELCOME_SLOT_FULL && !added &&
	            !android_net_udp_assign_team(&game, full, 2) && game.team_vector == 1,
	        "a full lobby cannot assign a team to a rejected player");
	require(select_slot(MAX_PLAYERS) == ANDROID_NET_UDP_WELCOME_SLOT_FULL &&
	            !android_net_udp_assign_team(&game, MAX_PLAYERS, 1),
	        "an unknown player cannot occupy a team slot");
	const int last = MAX_PLAYERS - 1;
	players[last].connected = game.players[last].connected = CONNECT_DISCONNECTED;
	const int slot = select_slot(-1);
	require(added && slot == last && android_net_udp_assign_team(&game, slot, 2) &&
	            game.team_vector == (1 | (1 << last)),
	        "team two uses the actual replacement slot");
	require(!android_net_udp_assign_team(&game, slot, 0) && game.team_vector == (1 | (1 << last)),
	        "a welcome without a team choice preserves the roster");
	require(android_net_udp_assign_team(&game, slot, 1) && game.team_vector == 1,
	        "switching to team one clears only the requested bit");

	UDP_sequence_packet observer = {};
	int observer_slot = -1, sending = 0, next_object = 7;
	const auto join = [&]() {
		return android_net_udp_prepare_observer_join(&observer, &observer_slot, &sending, &next_object,
		                                             F1_0, &game);
	};
	game.max_numobservers = MAX_OBSERVERS;
	game.numobservers = MAX_OBSERVERS - 1;
	for (auto &entry : game.observers) entry.connected = 1;
	require(!join() && observer_slot == -1 && !sending && next_object == 7 &&
	            game.numobservers == MAX_OBSERVERS - 1,
	        "an inconsistent observer count cannot allocate past the last slot");
	game.observers[MAX_OBSERVERS - 1].connected = 0;
	require(join() && observer_slot == MAX_OBSERVERS - 1 && sending && next_object == -1 &&
	            game.numobservers == MAX_OBSERVERS && observer.player.connected == OBSERVER_PLAYER_ID,
	        "the last free observer slot starts a transfer");
	require(!join() && game.numobservers == MAX_OBSERVERS, "the observer limit applies during transfer");
}

static void test_udp_welcome_sync()
{
	for (int player = 0; player < MAX_PLAYERS; ++player) {
		last_pdata_received[player] = 23;
		last_pdata_received_at[player] = F1_0;
	}
	net_udp_reset_connection_statuses();
	for (int player = 0; player < MAX_PLAYERS; ++player)
		require(!last_pdata_received[player] && !last_pdata_received_at[player],
		        "fresh connections forget the previous packet and timestamp for every player");

	UDP_sequence_packet joining = {};
	joining.token = 42;
	uint tokens[MAX_PLAYERS] = {};
	int sending = 0, next_object = 7;
	fix64 last_packet = 123;
	const auto begin = [&](UDP_sequence_packet *player, int slot) {
		android_net_udp_begin_welcome_sync(player, slot, tokens, &sending, &next_object, 456, &last_packet);
	};
	begin(nullptr, 1);
	begin(&joining, -1);
	begin(&joining, MAX_PLAYERS);
	require(!sending && next_object == 7 && last_packet == 123 && !tokens[1] && !joining.player.connected,
	        "an incomplete welcome leaves sync state unchanged");
	begin(&joining, 1);
	require(sending && next_object == -1 && last_packet == 456 && tokens[1] == joining.token && joining.player.connected == 1,
	        "a valid welcome starts object transfer for the assigned slot");
	require(!android_net_udp_objnum_is_past(2, 1, 1, 0, 0, 3) &&
	            android_net_udp_objnum_is_past(2, 1, 1, 1, 0, 3) &&
	            !android_net_udp_objnum_is_past(3, 1, -1, 1, 0, 3) &&
	            !android_net_udp_objnum_is_past(2, 1, 0, 1, 0, 3) &&
	            android_net_udp_objnum_is_past(5, 1, -1, 1, 1, 3),
	        "object transfer progress follows ownership phase, then object index");
}

static void test_udp_security_validation()
{
	const int saved_players = N_players;
	const int saved_master = Multi_master_playernum;
	const int saved_player_num = Player_num;
	const int saved_retro_protocol = Netgame.RetroProtocol;
	const struct _sockaddr saved_host_addr = Netgame.players[0].protocol.udp.addr;
	const struct _sockaddr saved_peer_addr = Netgame.players[1].protocol.udp.addr;
	ubyte quit[] = { MULTI_QUIT, 1 };
	ubyte batch[] = { MULTI_QUIT, 1, MULTI_QUIT, 1 };
	ubyte unknown[] = { 255 };
	ubyte robot_claim[] = { MULTI_ROBOT_CLAIM, 1, 0, 0, 1 };
	ubyte kill_host[] = { MULTI_KILL_HOST, 1, 0, 0, 0, 0, 0 };
	ubyte message[37];
	ubyte observer_message[47] = {};
	ubyte observer_update[4 + 8 * MAX_OBSERVERS];
	ubyte powcap[MAX_POWERUP_TYPES + 1] = {};
	ubyte remove_object[] = { MULTI_REMOVE_OBJECT, 1, 0, (ubyte) -1, 0 };
	ubyte sequence[UPID_SEQUENCE_SIZE] = {};
	UDP_sequence_packet decoded_sequence = {};
	ubyte outer[UPID_MAX_SIZE] = {};
	struct _sockaddr sender = {};
	struct _sockaddr host_sender = {};
	struct _sockaddr peer_sender = {};
	const unsigned sequence_connected_offset = 5 + CALLSIGN_LEN + 1;

	N_players = 2;
	Multi_master_playernum = 0;
	require(multi_validate_bigdata_from_player(quit, sizeof(quit), 1),
	        "accept authenticated command identity");
	require(!multi_validate_bigdata_from_player(quit, sizeof(quit), 0),
	        "reject spoofed command identity");
	require(multi_validate_bigdata_from_player(batch, sizeof(batch), 1),
	        "accept complete multi-command batch");
	require(!multi_validate_bigdata_from_player(batch, sizeof(batch) - 1, 1),
	        "reject truncated multi-command batch");
	require(!multi_validate_bigdata_from_player(unknown, sizeof(unknown), 1),
	        "reject unknown multiplayer opcode");
	require(!multi_validate_bigdata_from_player(robot_claim, sizeof(robot_claim), 0),
	        "reject spoofed robot owner command");
	require(multi_validate_bigdata_from_player(robot_claim, sizeof(robot_claim), 1),
	        "accept obsolete authenticated robot command for safe handler drop");
	require(multi_validate_bigdata_from_player(kill_host, sizeof(kill_host), 0),
	        "accept host-authored kill result");
	require(!multi_validate_bigdata_from_player(kill_host, sizeof(kill_host), 1),
	        "reject peer-forged host kill result");
	powcap[0] = MULTI_POWCAP_UPDATE;
	require(multi_validate_bigdata_from_player(powcap, sizeof(powcap), 1),
	        "accept authenticated peer powerup cap update");
	require(!multi_validate_bigdata_from_player(powcap, sizeof(powcap), OBSERVER_PLAYER_ID),
	        "reject observer powerup cap update");
	require(multi_validate_bigdata_from_player(remove_object, sizeof(remove_object), 1),
	        "accept state-independent reliable remove-object framing");
	remove_object[1] = 0;
	require(!multi_validate_bigdata_from_player(remove_object, sizeof(remove_object), 1),
	        "reject invalid remove-object network index");

	std::memset(message, 'A', sizeof(message));
	message[0] = MULTI_MESSAGE;
	message[1] = 1;
	require(!multi_validate_bigdata_from_player(message, sizeof(message), 1),
	        "reject unterminated multiplayer chat");
	message[sizeof(message) - 1] = '\0';
	require(multi_validate_bigdata_from_player(message, sizeof(message), 1),
	        "accept terminated multiplayer chat");
	require(!multi_validate_bigdata_from_player(quit, sizeof(quit), OBSERVER_PLAYER_ID),
	        "reject observer gameplay command");
	observer_message[0] = MULTI_OBS_MESSAGE;
	observer_message[1] = OBSERVER_PLAYER_ID;
	require(multi_validate_bigdata_from_player(observer_message, sizeof(observer_message), OBSERVER_PLAYER_ID),
	        "accept authenticated observer chat");
	const int saved_chat_mode = Game_mode;
	Game_mode = GM_NETWORK | GM_MULTI_COOP;
	auto &show_chat = PlayerCfg.ObsChat[get_observer_game_mode()];
	const auto saved_chat = show_chat;
	std::memcpy(observer_message + 2, "hello", 6);
	for (const int enabled : { 0, 1 }) {
		show_chat = enabled;
		HUD_clear_messages();
		HUD_init_message_literal(HM_MULTI, "previous message");
		multi_do_obs_message(observer_message);
		// The HUD suppresses a repeat only if the original is still the most recent message
		require(HUD_init_message_literal(HM_MULTI, "previous message") == enabled,
		        "observer messages follow the chat setting for the active mode");
	}
	HUD_clear_messages();
	show_chat = saved_chat;
	Game_mode = saved_chat_mode;

	std::memset(observer_update, 0, sizeof(observer_update));
	observer_update[0] = MULTI_OBS_UPDATE;
	observer_update[3] = MAX_OBSERVERS + 1;
	require(!multi_validate_bigdata_from_player(observer_update, sizeof(observer_update), 0),
	        "reject oversized observer count");
	observer_update[3] = MAX_OBSERVERS;
	require(multi_validate_bigdata_from_player(observer_update, sizeof(observer_update), 0),
	        "accept bounded host observer update");
	require(!multi_validate_bigdata_from_player(observer_update, sizeof(observer_update), 1),
	        "reject non-host observer update");

	sequence[0] = UPID_REQUEST;
	sequence[5] = 'P';
	sequence[sequence_connected_offset + 2] = 255;
	sequence[sequence_connected_offset + 3] = 8;
	require(net_udp_receive_sequence_packet(sequence, &decoded_sequence, sender),
	        "accept legacy automatic sequence colors");
	require(decoded_sequence.player.color == 255 && decoded_sequence.player.missilecolor == 8,
	        "preserve automatic colors for slot assignment normalization");

	host_sender.sin_addr.s_addr = htonl(0x7f000001u);
	host_sender.sin_port = htons(42430);
	peer_sender.sin_addr.s_addr = htonl(0x7f000002u);
	peer_sender.sin_port = htons(42431);
	Netgame.players[0].protocol.udp.addr = host_sender;
	Netgame.players[1].protocol.udp.addr = peer_sender;
	Player_num = 2;
	N_players = 3;
	Netgame.RetroProtocol = 1;
	require(net_udp_mdata_source_is_authorized(1, peer_sender, 0),
	        "accept direct RetroProtocol normal traffic from its claimed peer");
	require(!net_udp_mdata_source_is_authorized(1, host_sender, 0),
	        "reject direct RetroProtocol peer spoofing through another route");
	require(net_udp_mdata_source_is_authorized(1, host_sender, 1),
	        "accept reliable traffic relayed by the host");
	require(!net_udp_mdata_source_is_authorized(1, peer_sender, 1),
	        "reject direct reliable traffic that bypasses the host");
	Netgame.RetroProtocol = 0;
	require(net_udp_mdata_source_is_authorized(1, host_sender, 0),
	        "accept non-Retro normal traffic relayed by the host");
	N_players = 2;

	outer[0] = 255;
	require(!valid_size(outer, 1, sender), "reject unknown outer packet type");
	outer[0] = UPID_PONG;
	require(!valid_size(outer, UPID_PONG_SIZE - 1, sender), "reject truncated PONG");
	require(valid_size(outer, UPID_PONG_SIZE, sender), "accept exact PONG framing");
	outer[0] = UPID_PROXY;
	require(!valid_size(outer, UPID_PROXY_HEADER_SIZE, sender), "reject empty proxy envelope");
	require(valid_size(outer, UPID_PROXY_HEADER_SIZE + 1, sender), "accept nonempty proxy framing");
	outer[0] = UPID_MDATA_ACK;
	require(!valid_size(outer, UPID_MDATA_ACK_SIZE - 1, sender), "reject truncated MDATA ACK");
	require(valid_size(outer, UPID_MDATA_ACK_SIZE, sender), "accept exact MDATA ACK framing");
	outer[0] = UPID_ADDPLAYER;
	require(!valid_size(outer, UPID_SEQUENCE_SIZE - 1, sender), "reject truncated ADDPLAYER");
	require(valid_size(outer, UPID_SEQUENCE_SIZE, sender), "accept exact ADDPLAYER framing");
	outer[0] = UPID_OBJECT_DATA;
	require(!valid_size(outer, UPID_OBJECT_HEADER_SIZE - 1, sender), "reject truncated object data");
	require(valid_size(outer, UPID_OBJECT_HEADER_SIZE, sender), "accept object header framing");

#ifdef DXX_BUILD_DESCENT_II
	{
		ubyte marker[55] = {};
		marker[0] = MULTI_MARKER;
		marker[1] = 1;
		marker[2] = 2;
		require(!multi_validate_bigdata_from_player(marker, sizeof(marker), 1),
		        "reject invalid marker slot");
		marker[2] = 1;
		marker[15] = 'x';
		marker[16] = '\0';
		require(multi_validate_bigdata_from_player(marker, sizeof(marker), 1),
		        "accept bounded marker payload");
		require(multi_validate_bigdata_from_player(marker, sizeof(marker), 0),
		        "accept host marker catch-up for another player");
		N_players = 3;
		require(!multi_validate_bigdata_from_player(marker, sizeof(marker), 2),
		        "reject peer marker impersonation");
		N_players = 2;

		ubyte flags[6] = { MULTI_FLAGS, 1, 0, 0, 0, 0 };
		require(multi_validate_bigdata_from_player(flags, sizeof(flags), 0),
		        "accept host flag catch-up for another player");
		require(multi_validate_bigdata_from_player(flags, sizeof(flags), 1),
		        "accept authenticated player flag update");
	}
#endif

#ifndef DXX_BUILD_DESCENT_II
	// Retail D1 loads a fixed clip table even when its serialized count is zero
	init_test_corridor(1);
	const int saved_clips = Num_vclips, saved_powerups = N_powerup_types;
	const vclip saved_clip = Vclip[19];
	Num_vclips = 0;
	N_powerup_types = MAX_POWERUP_TYPES;
	Vclip[19].num_frames = 1;
	Vclip[19].play_time = Vclip[19].frame_time = F1_0;
	object powerup = {};
	powerup.type = OBJ_POWERUP;
	powerup.id = POW_ENERGY;
	powerup.control_type = CT_POWERUP;
	powerup.render_type = RT_POWERUP;
	powerup.segnum = 0;
	powerup.attached_obj = powerup.next = powerup.prev = -1;
	bytes objects(27 + sizeof(object_rw), 0);
	objects[0] = UPID_OBJECT_DATA;
	set_int(objects, 5, 2);
	set_int(objects, 9, -1);
	set_int(objects, 18, 1);
	objects[22] = 255;
	set_int(objects, 23, 1);
	const std::vector<object> before(Objects, Objects + MAX_OBJECTS);
	for (const int frames : { 0, VCLIP_MAX_FRAMES + 1, 1 }) {
		Vclip[19].num_frames = frames;
		for (const int clip : { -1, VCLIP_MAXNUM, 19 }) {
			powerup.rtype.vclip_info.vclip_num = clip;
			multi_object_to_object_rw(&powerup, reinterpret_cast<object_rw *>(objects.data() + 27));
			multi_received_objects = 0;
			net_udp_read_object_packet(objects.data(), static_cast<int>(objects.size()));
			if (clip == 19 && frames == 1) {
				require(multi_received_objects && Objects[1].type == OBJ_POWERUP &&
				            Objects[1].id == POW_ENERGY && Objects[1].rtype.vclip_info.vclip_num == 19,
				        "D1 rejoin admits a populated retail clip when Num_vclips is zero");
			} else {
				require(!multi_received_objects && std::memcmp(before.data(), Objects, MAX_OBJECTS * sizeof(object)) == 0,
				        "invalid D1 clip rejects the whole batch before its clear marker");
			}
		}
	}
	Num_vclips = saved_clips;
	N_powerup_types = saved_powerups;
	Vclip[19] = saved_clip;
#endif

	// Rejoin can allocate an owned drop in a slot freed by an excluded old drop
	init_test_corridor(1);
	reset_network_objects();
	Player_num = 0;
	N_players = 2;
	const int saved_mode = Game_mode;
	Game_mode = GM_NETWORK | GM_MULTI_COOP;
	require(obj_allocate() == 1, "allocate reused local powerup slot");
	Objects[1].type = OBJ_POWERUP;
	Objects[1].id = POW_ENERGY;
	Objects[1].flags = 0;
	map_objnum_local_to_remote(1, 86, 1);
	ubyte stale_remove[] = { MULTI_REMOVE_OBJECT, 1, 0, 255, 41 };
	multi_do_remobj(stale_remove, 1);
	require(!(Objects[1].flags & OF_SHOULD_BE_DEAD),
	        "old unowned removal cannot delete a rejoined drop in a reused local slot");
	ubyte current_remove[] = { MULTI_REMOVE_OBJECT, 86, 0, 1, 42 };
	multi_do_remobj(current_remove, 1);
	require(Objects[1].flags & OF_SHOULD_BE_DEAD, "current network identity still removes the owned drop");
	Game_mode = saved_mode;

	N_players = saved_players;
	Multi_master_playernum = saved_master;
	Player_num = saved_player_num;
	Netgame.RetroProtocol = saved_retro_protocol;
	Netgame.players[0].protocol.udp.addr = saved_host_addr;
	Netgame.players[1].protocol.udp.addr = saved_peer_addr;
	std::puts("PASS: UDP multiplayer command validation");
}

static void test_songlist_mount_priority()
{
	const auto saved_cfg = GameCfg;
	GameCfg.MusicType = MUSIC_TYPE_NONE;
	auto archive = [](const char *path, const char *member, const char *track, bool exact_tie) {
		bytes hog = { 'D', 'H', 'F' };
		auto entry = [&](const char *name, const char *song) {
			char field[13] = {};
			std::snprintf(field, sizeof(field), "%s", name);
			hog.insert(hog.end(), field, field + sizeof(field));
			const std::string content = std::string(song) + "\n";
			append_int(hog, content.size());
			hog.insert(hog.end(), content.begin(), content.end());
		};
		entry(member, track);
		if (exact_tie) entry("descent.sng", "exact.hmp");
		entry("unrelated.sng", "neighbor.hmp");
		write_fixture(path, hog);
	};
	auto check = [](const char *mount, const char *member, const char *track, const char *request = "descent.sng") {
		char path[PATH_MAX];
		songlist_path(request, path, sizeof(path));
		const char *source = PHYSFS_getRealDir(path);
		const std::string resolution = std::string("song list resolves the expected logical member: expected ") + member +
		                               " from " + mount + ", got " + path + " from " + (source ? source : "<none>");
		require(!d_stricmp(path, member), resolution.c_str());
		require(source && !std::strcmp(source, mount), "song list resolves the highest priority mount");
		const auto data = read_fixture(path);
		const std::string expected = std::string(track) + "\n";
		require(std::string(data.begin(), data.end()) == expected, "resolved song-list bytes match the selected archive");
		songs_init();
		require(Num_bim_songs == 1 && !std::strcmp(BIMSongs[0].filename, track), "production songs_init consumes the selected song list");
	};
	char path[PATH_MAX];
	for (const char *unchanged : { "absent.sng", "d1-original/descent.sng", "../descent.sng", "d1-original\\descent.sng" }) {
		songlist_path(unchanged, path, sizeof(path));
		require(!std::strcmp(path, unchanged), "absent or non-root song list is unchanged");
	}
	archive("descent2.hog", "descent.sng", "stock.hmp", false);
	archive("song-mission.hog", "Descent.sng", "mission.hmp", false);
	archive("song-tie.hog", "DESCENT.SNG", "upper.hmp", true);
	require(PHYSFS_mount("descent2.hog", nullptr, 0), "mount stock soundtrack");
	for (int repeat = 0; repeat < 2; ++repeat) {
		require(PHYSFS_mount("song-mission.hog", nullptr, 0), "activate mixed-case mission soundtrack");
		check("song-mission.hog", "Descent.sng", "mission.hmp");
		require(PHYSFS_unmount("song-mission.hog"), "retire mission soundtrack");
		check("descent2.hog", "descent.sng", "stock.hmp");
	}
	require(PHYSFS_mount("song-mission.hog", nullptr, 1), "mount mission behind stock");
	check("descent2.hog", "descent.sng", "stock.hmp");
	require(PHYSFS_unmount("song-mission.hog"), "release lower-priority mission");
	archive("song-enhanced.hog", "DXX-R.SNG", "enhanced.hmp", false);
	require(PHYSFS_mount("song-enhanced.hog", nullptr, 0), "mount mixed-case enhanced song list");
	check("song-enhanced.hog", "DXX-R.SNG", "enhanced.hmp", "dxx-r.sng");
	require(PHYSFS_unmount("song-enhanced.hog"), "release enhanced song list");
	require(PHYSFS_mount("song-tie.hog", nullptr, 0), "activate same-mount case variants");
	check("song-tie.hog", "descent.sng", "exact.hmp");
	require(PHYSFS_unmount("song-tie.hog") && PHYSFS_unmount("descent2.hog"), "release song-list fixture mounts");
	songs_uninit();
#ifdef DXX_BUILD_DESCENT_II
	require(PHYSFS_unmount("__dxx_d2_presentation__.hog"), "release isolated presentation song list");
#endif
	for (const char *path : { "descent2.hog", "song-mission.hog", "song-tie.hog", "song-enhanced.hog" })
		require(PHYSFS_delete(path), "remove song-list fixture");
	GameCfg = saved_cfg;
	std::puts("PASS: song-list mount priority and mission-stock-mission switching");
}

static void test_long_mission_highest_level_key()
{
	const auto saved_cfg = PlayerCfg;
	Mission *const saved_mission = Current_mission;
	Mission mission = {};
	char long_name[] = "fpinterrupt";
	mission.filename = long_name;
	Current_mission = &mission;
	PlayerCfg.NHighestLevels = 0;
	const int first = find_hli_entry();
	require(first == 0 && PlayerCfg.NHighestLevels == 1 &&
	            !std::strcmp(PlayerCfg.HighestLevels[first].Shortname, "fpinterr"),
	        "long mission names use their legacy eight-character highest-level key");
	require(find_hli_entry() == first && PlayerCfg.NHighestLevels == 1,
	        "reopening a long mission reuses its highest-level entry");
	char colliding_name[] = "fpinterruption-two";
	mission.filename = colliding_name;
	require(find_hli_entry() == first && PlayerCfg.NHighestLevels == 1,
	        "legacy highest-level keys retain their historical eight-character collision behavior");
	char distinct_name[] = "different-long-name";
	mission.filename = distinct_name;
	const int second = find_hli_entry();
	require(second == 1 && PlayerCfg.NHighestLevels == 2 &&
	            !std::strcmp(PlayerCfg.HighestLevels[second].Shortname, "differen"),
	        "distinct long mission names create bounded highest-level entries");
	PlayerCfg = saved_cfg;
	Current_mission = saved_mission;
	std::puts("PASS: long mission highest-level keys remain bounded and legacy-compatible");
}

int main(int argc, char **argv)
{
#ifndef DXX_MATCEN_CAPTURE_ONLY_MAIN
	if (argc == 2 && std::strcmp(argv[1], "--capture-build-revision") == 0) {
		std::printf("%s\n", DXX_INPUT_DEMO_GIT_VERSION);
		return 0;
	}
#endif
	mem_init();
	error_init([](const char *message) { std::fprintf(stderr, "%s\n", message); });
	require(PHYSFS_init(argv[0]) != 0, "initialize PhysFS");
#ifdef DXX_MATCEN_CAPTURE_ONLY_MAIN
	// Historical reference adapters use only the station fixtures
	require(PHYSFS_setWriteDir(".") && PHYSFS_mount(".", nullptr, 1), "mount isolated fixture directory");
#else
	const bool isolate_generated_fixtures = argc == 1 || (argc == 2 && std::strcmp(argv[1], "--graphics") == 0);
	if (isolate_generated_fixtures) {
		char original_directory[32768];
#ifdef _WIN32
		require(_getcwd(original_directory, sizeof(original_directory)) != nullptr, "resolve fixture parent directory");
#else
		require(getcwd(original_directory, sizeof(original_directory)) != nullptr, "resolve fixture parent directory");
#endif
		require(PHYSFS_setWriteDir(original_directory) != 0, "select fixture parent directory");
		(void) PHYSFS_mkdir("temp");
		std::ostringstream scratch_name;
		scratch_name << "temp/upstream-compat-"
#ifdef DXX_BUILD_DESCENT_II
		             << "d2-"
#else
		             << "d1-"
#endif
		             << std::chrono::steady_clock::now().time_since_epoch().count();
		const std::string scratch_relative = scratch_name.str();
		const std::string scratch = std::string(original_directory) + "/" + scratch_relative;
		require(PHYSFS_mkdir(scratch_relative.c_str()) != 0, "create repo-local temporary fixture directory");
#ifdef _WIN32
		require(_chdir(scratch.c_str()) == 0, "enter repo-local temporary fixture directory");
#else
		require(chdir(scratch.c_str()) == 0, "enter repo-local temporary fixture directory");
#endif
		require(PHYSFS_setWriteDir(scratch.c_str()) != 0 && PHYSFS_mount(scratch.c_str(), nullptr, 0) != 0 &&
		            PHYSFS_mount(original_directory, nullptr, 1) != 0,
		        "mount repo-local temporary fixture directory");
	} else
		require(PHYSFS_setWriteDir(".") != 0 && PHYSFS_mount(".", nullptr, 1) != 0,
		        "mount caller-selected fixture directory");
#endif
	if ((argc == 4 || argc == 5) && !std::strcmp(argv[1], "--public-matcen-stations")) {
		require(argc == 4 || !std::strcmp(argv[4], "--without-activation"), "recognized matcen fixture control");
		test_public_matcen_stations(argv[2], argv[3], argc == 4);
		return 0;
	}
	if ((argc == 7 || argc == 8) && !std::strcmp(argv[1], "--authored-matcen-stations")) {
		require(argc == 7 || !std::strcmp(argv[7], "--no-dispatch"), "recognized authored matcen control");
		test_authored_matcen(argv[2], argv[3], argv[4], std::atoi(argv[5]), argv[6], argc == 7);
		return 0;
	}
	if ((argc == 8 || argc == 9) && !std::strcmp(argv[1], "--authored-matcen-lifecycle")) {
		require(argc == 8 || !std::strcmp(argv[8], "--no-dispatch"), "recognized authored lifecycle control");
		require(std::strlen(argv[7]) == 1 && argv[7][0] >= '0' && argv[7][0] <= '4', "authored lifecycle requires difficulty zero through four");
		test_authored_matcen(argv[2], argv[3], argv[4], std::atoi(argv[5]), argv[6], argc == 8, argv[7][0] - '0');
		return 0;
	}
#ifdef DXX_MATCEN_CAPTURE_ONLY_MAIN
	require(false, "capture-only binary requires an explicit matcen fixture");
	return 1;
#else
	if (argc == 1) {
		test_songlist_mount_priority();
		test_long_mission_highest_level_key();
	}
	if (argc == 2 && std::strcmp(argv[1], "--songlist-mount-priority") == 0) {
		test_songlist_mount_priority();
		PHYSFS_deinit();
		return 0;
	}
	if (argc == 2 && std::strcmp(argv[1], "--long-mission-highest-level-key") == 0) {
		test_long_mission_highest_level_key();
		PHYSFS_deinit();
		return 0;
	}
	if (argc == 2 && std::strcmp(argv[1], "--udp-security-validation") == 0) {
		test_player_status_updates();
		test_udp_team_and_observer_slots();
		test_udp_welcome_sync();
		test_udp_security_validation();
		return 0;
	}
	if (argc == 2 && std::strcmp(argv[1], "--missile-camera-ownership") == 0) {
		test_missile_camera_ownership();
		return 0;
	}
#ifdef DXX_BUILD_DESCENT_II
	if (argc == 2 && std::strcmp(argv[1], "--death-sound-timing") == 0) {
		digi_select_system(SDLAUDIO_SYSTEM);
		test_d2_embedded_sound_reload();
		test_death_sound_timing();
		return 0;
	}
	if (argc == 2 && std::strcmp(argv[1], "--fcd-audio-cache") == 0) {
		test_fcd_audio_cache();
		return 0;
	}
	if (argc == 2 && std::strcmp(argv[1], "--fcd-gameplay-cache-sequence") == 0) {
		std::puts(fcd_gameplay_cache_sequence().dump(2).c_str());
		return 0;
	}
#endif
	if ((argc == 2 || argc == 3) && std::strcmp(argv[1], "--fx-gameplay-isolation") == 0) {
		const int scenario = argc == 3 ? std::atoi(argv[2]) : -1;
		require(scenario >= -1 && scenario < 6, "known bounded FX isolation scenario");
		if (scenario < 0) test_fireball_original_geometry();
		test_fx_gameplay_isolation(scenario);
		std::puts("PASS: effects seeds/counters do not change covered gameplay");
		return 0;
	}
	if (argc == 2 && std::strcmp(argv[1], "--fireball-original-behavior") == 0) {
		test_fireball_original_geometry(false);
		std::puts("PASS: original fireball geometry and admission are preserved");
		return 0;
	}
	if (argc == 2 && std::strcmp(argv[1], "--fireball-door-isolation") == 0) {
		test_fireball_door_isolation();
		std::puts("PASS: original D1/D2 fireball door behavior is preserved");
		return 0;
	}
	if (argc == 2 && std::strcmp(argv[1], "--public-d1-comparison-profile") == 0) {
		write_public_d1_comparison_profile();
		PHYSFS_deinit();
		return 0;
	}
	if (argc == 2 && std::strcmp(argv[1], "--game-window-close") == 0) {
		test_game_window_close();
		return 0;
	}
	if (argc == 3 && std::strcmp(argv[1], "--headless-audio-lifecycle") == 0) {
		// This observer runs after the production cleanup and before mem cleanup
		require(std::atexit(verify_headless_audio_closed) == 0, "register audio teardown observer");
		require(init_headless_audio(), "initialize the production headless audio runtime");
		require(SDL_WasInit(SDL_INIT_AUDIO) != 0, "headless audio was actually initialized");
		return std::atoi(argv[2]);
	}
	if (argc == 4 && std::strcmp(argv[1], "--save-epoch-runtime") == 0) {
		capture_public_level_replay(argv[2], "flight");
		exercise_save_epoch_runtime(argv[3]);
		return 0;
	}
	if ((argc == 4 || argc == 5) && std::strcmp(argv[1], "--timer-save-runtime") == 0) {
		const bool imported = argc == 5;
		require(!imported || std::strcmp(argv[4], "--imported-d1") == 0, "known timer fixture content selection");
		capture_public_level_replay(argv[2], imported ? "effect-phase" : "flight", imported);
		exercise_timer_save_runtime(argv[3]);
		return 0;
	}
	if (argc == 4 && std::strcmp(argv[1], "--active-save-runtime") == 0) {
		capture_public_level_replay(argv[2], "flight");
		exercise_active_save_runtime(argv[3]);
		return 0;
	}
	if (argc == 4 && std::strcmp(argv[1], "--d1-save-translation-runtime") == 0) {
		exercise_d1_save_translation_runtime(argv[2], argv[3]);
		return 0;
	}
	if (argc == 4 && std::strcmp(argv[1], "--guided-save-runtime") == 0) {
		capture_public_level_replay(argv[2], "flight");
		exercise_guided_save_runtime(argv[3]);
		return 0;
	}
	if (argc == 4 && std::strcmp(argv[1], "--fusion-save-runtime") == 0) {
		capture_public_level_replay(argv[2], "flight");
		exercise_fusion_save_runtime(argv[3]);
		return 0;
	}
	if (argc == 4 && std::strcmp(argv[1], "--wiggle-save-runtime") == 0) {
#ifdef DXX_BUILD_DESCENT_II
		capture_public_level_replay(argv[2], "flight");
#else
		capture_public_level_replay(argv[2], "door");
#endif
		exercise_wiggle_save_runtime(argv[3]);
		return 0;
	}
	if (argc == 8 && std::strcmp(argv[1], "--authored-matcen-save") == 0) {
		capture_public_level_replay(argv[2], "authored-save", false, argv[3], argv[4], std::atoi(argv[5]));
		exercise_authored_matcen_save(argv[4], std::atoi(argv[5]), std::atoi(argv[6]), argv[7]);
		return 0;
	}
	if (argc == 4 && std::strcmp(argv[1], "--public-save-continuation") == 0) {
		capture_public_level_replay(argv[2], argv[3]);
		exercise_public_save_continuation(argv[3]);
		return 0;
	}
	if ((argc == 3 || argc == 4) && std::strcmp(argv[1], "--gameplay-view-lifecycle") == 0) {
		require(argc == 3 || std::strcmp(argv[3], "--imported-d1") == 0, "recognized gameplay-view lifecycle profile");
		capture_public_level_replay(argv[2], "gameplay-view-lifecycle", argc == 4);
		return 0;
	}
	if ((argc == 3 || argc == 4) && std::strcmp(argv[1], "--public-fan-observe") == 0) {
		require(argc == 3 || std::strcmp(argv[3], "--imported-d1") == 0, "recognized fan observation profile");
		capture_public_level_replay(argv[2], "fan-observe", argc == 4);
		return 0;
	}
	if ((argc == 3 || argc == 4) && std::strcmp(argv[1], "--public-effect-phase") == 0) {
		require(argc == 3 || std::strcmp(argv[3], "--imported-d1") == 0, "recognized effect-phase diagnostic profile");
		capture_public_level_replay(argv[2], "effect-phase", argc == 4);
		return 0;
	}
	if ((argc == 3 || argc == 4) && std::strcmp(argv[1], "--public-all-weapons") == 0) {
		require(argc == 3 || std::strcmp(argv[3], "--imported-d1") == 0, "recognized all-weapons profile");
		capture_public_level_replay(argv[2], "all-weapons", argc == 4);
		return 0;
	}
	if ((argc == 3 || argc == 4) && std::strcmp(argv[1], "--recording-asset-fingerprints") == 0) {
		require(argc == 3 || std::strcmp(argv[3], "--imported-d1") == 0, "recognized recording asset test profile");
		capture_public_level_replay(argv[2], "asset-fingerprints", argc == 4);
		return 0;
	}
	if (argc == 4 && std::strcmp(argv[1], "--public-level-replay") == 0) {
		capture_public_level_replay(argv[2], argv[3]);
		return 0;
	}
	if ((argc == 2 || argc == 3) && std::strcmp(argv[1], "--mission-movies") == 0) {
		test_mission_movie_scan(argc == 3 ? argv[2] : nullptr);
		PHYSFS_deinit();
		return 0;
	}
#ifndef DXX_BUILD_DESCENT_II
	if (argc == 3 && std::strcmp(argv[1], "--d1-text-loader") == 0) {
		test_d1_text_loader(argv[2]);
		PHYSFS_deinit();
		return 0;
	}
#endif
	if (argc == 3 && std::strcmp(argv[1], "--secret-origins") == 0) {
		test_secret_origins(argv[2]);
		PHYSFS_deinit();
		return 0;
	}
	if (argc == 3 && std::strcmp(argv[1], "--coop-pickup-rewards") == 0) {
		test_coop_pickup_rewards(argv[2]);
		PHYSFS_deinit();
		return 0;
	}
	if (argc == 3 && std::strcmp(argv[1], "--matcen-stations") == 0) {
		test_matcen_stations(argv[2]);
		PHYSFS_deinit();
		return 0;
	}
	if (argc == 4 && std::strcmp(argv[1], "--config-roundtrip") == 0) {
		test_config_roundtrip(argv[2], argv[3]);
		PHYSFS_deinit();
		return 0;
	}
	if (argc == 3 && std::strcmp(argv[1], "--keyboard-rebind") == 0) {
		keyboard_rebind_fixture::run(argv[2]);
		PHYSFS_deinit();
		return 0;
	}
	if (argc == 3 && std::strcmp(argv[1], "--config-policy") == 0) {
		test_config_policy(argv[2]);
		PHYSFS_deinit();
		return 0;
	}
#ifdef DXX_BUILD_DESCENT_II
	if (argc == 4 && std::strcmp(argv[1], "--shareware-sources") == 0) {
		test_d1_shareware_sources(argv[2], argv[3]);
		PHYSFS_deinit();
		return 0;
	}
	if (argc == 2 && std::strcmp(argv[1], "--d1-bitmap-replacements") == 0) {
		GameArg.SndNoSound = GameArg.SndNoMusic = 1;
		digi_select_system(SDLAUDIO_SYSTEM);
		test_robot_reload();
		test_d1_monitors();
		PHYSFS_deinit();
		std::puts("D1 bitmap replacement and exit asset tests passed");
		return 0;
	}
	if (argc == 2 && std::strcmp(argv[1], "--classic-trigger-demo") == 0) {
		test_classic_trigger_demo();
		return 0;
	}
	if (argc == 4 && std::strcmp(argv[1], "--classic-trigger-missions") == 0) {
		write_gameplay_rules_trace(argv[2], argv[3], 5);
		return 0;
	}
	if (argc == 4 && std::strcmp(argv[1], "--classic-asset-missions") == 0) {
		write_gameplay_rules_trace(argv[2], argv[3], 6);
		return 0;
	}
	if (argc == 4 && std::strcmp(argv[1], "--network-asset-missions") == 0) {
		write_gameplay_rules_trace(argv[2], argv[3], 7);
		return 0;
	}
	if (argc == 4 && std::strcmp(argv[1], "--guidebot-save-assets") == 0) {
		test_guidebot_save_assets(argv[2], argv[3]);
		return 0;
	}
	if (argc == 4 && std::strcmp(argv[1], "--guidebot-source-assets") == 0) {
		GameArg.SndNoSound = GameArg.SndNoMusic = 1;
		GameArg.SysInputDemoNoRender = 1;
		digi_select_system(SDLAUDIO_SYSTEM);
		const std::string hog = std::string(argv[2]) + "/DESCENT.HOG";
		require(PHYSFS_mount(argv[2], "native-d1", 0) && PHYSFS_mount(hog.c_str(), "native-d1", 0),
		        "mount original D1 assets for optional companion publication");
		test_mac_d1_resources();
		test_registered_guidebot_source(argv[3]);
		PHYSFS_deinit();
		return 0;
	}
	if (argc == 5 && std::strcmp(argv[1], "--legacy-guidebot-save-assets") == 0) {
		test_guidebot_save_assets(argv[2], argv[3], argv[4]);
		return 0;
	}
#endif
#ifdef USE_SDLMIXER
	if (argc == 2 && std::strcmp(argv[1], "--music-pcm") == 0) {
		music_pcm_fixture::run();
		PHYSFS_deinit();
		return 0;
	}
	if (argc == 2 && std::strcmp(argv[1], "--sound-mixer-test") == 0) {
		test_mixed_rate_sound_conversion();
		return 0;
	}
#endif
	if ((argc == 3 || argc == 4) && std::strcmp(argv[1], "--weapon-art-trace") == 0) {
		write_weapon_art_trace(argv[2], argc == 4 ? argv[3] : nullptr);
		return 0;
	}
	if (argc == 2 && std::strcmp(argv[1], "--fixed-gameplay-view") == 0) {
		test_fixed_gameplay_view();
		return 0;
	}
	if ((argc >= 3 && argc <= 5) && std::strcmp(argv[1], "--render-candidates-trace") == 0) {
		require(argc == 3 || std::strcmp(argv[3], "--public-assets") == 0, "recognized renderer-equivalence resource selection");
		require(argc < 5 || std::strcmp(argv[4], "--native-d2") == 0, "recognized native D2 renderer profile");
		write_render_candidates_trace(argv[2], argc >= 4, argc == 5);
		return 0;
	}
	if (argc == 4 && std::strcmp(argv[1], "--public-combat-rules-trace") == 0) {
		write_gameplay_rules_trace(argv[2], argv[3], 9, nullptr, true);
		return 0;
	}
	if ((argc == 3 || argc == 4) && std::strcmp(argv[1], "--gameplay-rules-trace") == 0) {
		write_gameplay_rules_trace(argv[2], argc == 4 ? argv[3] : nullptr);
		return 0;
	}
	if ((argc == 4 || argc == 5) && (std::strcmp(argv[1], "--wall-blast-save-trace") == 0 || std::strcmp(argv[1], "--wall-blast-save-shareware-trace") == 0)) {
		write_gameplay_rules_trace(argv[2], argv[3], 8, argc == 5 ? argv[4] : nullptr, std::strcmp(argv[1], "--wall-blast-save-shareware-trace") == 0);
		return 0;
	}
	if ((argc == 3 || argc == 4) && (std::strcmp(argv[1], "--pickup-autoselect-trace") == 0 || std::strcmp(argv[1], "--pickup-autoselect-shareware-trace") == 0)) {
		write_gameplay_rules_trace(argv[2], argc == 4 ? argv[3] : nullptr, 1, nullptr, std::strcmp(argv[1], "--pickup-autoselect-shareware-trace") == 0);
		return 0;
	}
	if ((argc == 3 || argc == 4) && std::strcmp(argv[1], "--selection-autoselect-trace") == 0) {
		write_gameplay_rules_trace(argv[2], argc == 4 ? argv[3] : nullptr, 2);
		return 0;
	}
	if (argc == 3 && std::strcmp(argv[1], "--selection-cutoff-autoselect-trace") == 0) {
		write_gameplay_rules_trace(argv[2], nullptr, 3);
		return 0;
	}
	if ((argc == 4 || argc == 5) && std::strcmp(argv[1], "--profile-autoselect-trace") == 0) {
		write_gameplay_rules_trace(argv[2], argv[3], 4, argc == 5 ? argv[4] : nullptr);
		return 0;
	}
	if ((argc == 3 || argc == 4) && std::strcmp(argv[1], "--briefing-trace") == 0) {
		write_briefing_trace(argv[2], argc == 4 ? argv[3] : nullptr);
		return 0;
	}
	if ((argc == 4 || argc == 5) && (std::strcmp(argv[1], "--checkpoint-frame-trace") == 0 || std::strcmp(argv[1], "--custom-checkpoint-frame-trace") == 0 || std::strcmp(argv[1], "--runtime-checkpoint-frame-trace") == 0)) {
		write_checkpoint_frame_trace(argv[2], argv[3], std::strcmp(argv[1], "--custom-checkpoint-frame-trace") == 0, argc == 5 ? std::atoi(argv[4]) : 1, std::strcmp(argv[1], "--runtime-checkpoint-frame-trace") == 0);
		return 0;
	}
	if ((argc == 3 || argc == 4) && std::strcmp(argv[1], "--campaign-trace") == 0) {
		write_campaign_trace(argv[2], argc == 4 ? argv[3] : nullptr);
		return 0;
	}
	if (argc == 3 && std::strcmp(argv[1], "--death-trace") == 0) {
		write_campaign_trace(argv[2], nullptr, false, true);
		return 0;
	}
#ifdef DXX_BUILD_DESCENT_II
	if (argc == 5 && std::strcmp(argv[1], "--fan-flyout-trace") == 0) {
		write_campaign_trace(argv[2], argv[3], true, false, argv[4]);
		return 0;
	}
#endif
	if (argc == 3 && std::strcmp(argv[1], "--endlevel-trace") == 0) {
		write_campaign_trace(argv[2], nullptr, true);
		return 0;
	}
	if (argc == 3 && std::strcmp(argv[1], "--robot-frame-trace") == 0) {
		write_robot_frame_trace(argv[2]);
		PHYSFS_deinit();
		return 0;
	}
	if (argc == 2 && std::strcmp(argv[1], "--headless-connectivity") == 0) {
#if defined(NDEBUG) || defined(COMPACT_SEGS)
		std::puts("SKIP: connectivity diagnostics are not compiled in this profile");
		return 77;
#else
		test_headless_connectivity_warning();
		return 0;
#endif
	}
	test_headless_connectivity_warning();
#ifdef DXX_BUILD_DESCENT_II
	test_sorted_submodel_morph_points();
#endif
	std::fprintf(stderr, "Testing model texture seek\n");
	test_seek();
	test_pcx_short_header();
	test_pcx_bounds();
	test_iff_roundtrip();
#ifdef HAVE_LIBPNG
	std::fprintf(stderr, "Testing indexed PNG replacement decoding\n");
	test_png_decode();
#ifdef OGL
	if (argc > 1 && std::strcmp(argv[1], "--graphics") == 0) {
		std::fprintf(stderr, "Testing PNG menu rendering and cache reload\n");
		test_menu_png();
	}
#endif
#endif
	std::fprintf(stderr, "Testing life limits\n");
	test_object_endian_angles();
	test_object_state_trace();
	test_robot_watch_slot_reuse();
	test_world_state_trace();
	test_cadence_saved_record();
	test_fusion_cadence_state();
	test_refueling_sound_cadence();
	test_reactor_diagnostic_identity();
	test_ai_diagnostic_profiles();
#ifdef DXX_BUILD_DESCENT_II
	test_native_ai_object_encoding();
	test_candidate_object_player_decoding();
	for (const int size : { D1_10_BIG_PIGSIZE, D1_10_PIGSIZE, D1_MAC_SHARE_PIGSIZE })
		require(d1_in_d2_source_edition_error(size) != nullptr, "unsupported native source layouts have explicit imported admission errors");
	for (const int size : { D1_SHARE_BIG_PIGSIZE, D1_SHARE_10_PIGSIZE, D1_SHARE_PIGSIZE,
	                        D1_PIGSIZE, D1_OEM_PIGSIZE, D1_MAC_PIGSIZE, 123456 })
		require(d1_in_d2_source_edition_error(size) == nullptr, "PC shareware, registered and unknown layouts continue through full source validation");
#endif
#ifdef DXX_BUILD_DESCENT_II
	test_d1_ai_storage_scope();
#endif
	test_secret_area_powerup_names();
	test_lives();
	std::fprintf(stderr, "Testing wall crossing, door pixels and rotated RLE overlays\n");
	test_endlevel_flythrough();
#if defined(DXX_BUILD_DESCENT_II) && defined(NETWORK)
	test_afterburner_sound_message();
#endif
	test_multiplayer_endlevel_tracks();
	test_death_camera_sim_isolation();
	test_console_lines();
	test_custom_display_modes();
	test_multiplayer_bump_cadence();
	test_wall_crossing();
	test_door_open_completion();
	test_fireball_door_isolation();
	std::fprintf(stderr, "Testing native compound triggers and paired crossing state\n");
	test_trigger_exit_queries();
	test_native_triggers();
#ifdef DXX_BUILD_DESCENT_II
	test_native_trigger_serialization();
#endif
	std::fprintf(stderr, "Testing native robot behavior initialization\n");
	test_robot_initialization();
	test_d1_follow_path_frame();
	std::fprintf(stderr, "Testing native robot perception and cloak state\n");
	test_robot_perception();
	test_cloak_world_frame();
	std::fprintf(stderr, "Testing native robot frame scheduling\n");
	test_robot_scheduling();
	std::fprintf(stderr, "Testing native robot entry and awareness phases\n");
	test_robot_frame_entry();
	test_robot_awareness_frame();
	test_world_awareness();
	test_awareness_event_creation();
	test_robot_hit_response();
	test_world_camera_completion();
	test_missile_camera_awareness();
	test_missile_camera_ownership();
	test_companion_physics();
	test_robot_navigation_preparation();
	test_robot_path_creation();
	test_robot_path_following();
	test_hide_and_brain_frame();
	test_robot_chase_timeout();
	test_fleeing_robot_path_state();
	test_robot_firing();
	test_robot_relative_movement();
	test_boss_preparation_and_gating();
	test_boss_frame_updates();
	test_fireball_original_geometry();
	test_fx_gameplay_isolation();
#ifdef DXX_BUILD_DESCENT_II
	test_boss_sound_storage();
#endif
	std::fprintf(stderr, "Testing fixed forward gameplay view\n");
	test_fixed_gameplay_view();
	std::fprintf(stderr, "Testing native homing acquisition and retention\n");
	test_homing_targets();
	test_force_kill_credit();
	test_projectile_collision_relationships();
	test_stuck_projectiles();
	test_autoselect();
#ifdef DXX_BUILD_DESCENT_II
	std::fprintf(stderr, "Testing mission robot reload\n");
	test_delta_light_compatibility();
	digi_select_system(SDLAUDIO_SYSTEM);
	test_robot_reload();
	std::fprintf(stderr, "Testing D1 monitor replacement and animation\n");
	test_d1_monitors();
	std::fprintf(stderr, "Testing D1 reactor assets and wreck\n");
	test_d1_reactor();
	std::fprintf(stderr, "Testing embedded D2 sounds after registry replacement\n");
	test_d2_embedded_sound_reload();
	test_death_sound_timing();
	std::fprintf(stderr, "Testing classic Guide-Bot switch positions\n");
	test_classic_switch_approach();
	std::fprintf(stderr, "Testing D1 light destruction policy\n");
	test_d1_indestructible_lights();
	std::fprintf(stderr, "Testing D1 simulation operation dispatch\n");
	test_d1_simulation_dispatch();
	std::fprintf(stderr, "Testing D1 weapon creation and smart children\n");
	test_d1_weapon_creation();
	std::fprintf(stderr, "Testing independent original D1 bitmap preparation\n");
	test_d1_native_bitmaps();
	std::fprintf(stderr, "Testing original D1 text resources\n");
	test_d1_text_resources();
	const char *d2_directory = nullptr;
	bool presentation_graphics = false;
	for (int i = 1; i + 1 < argc; ++i)
		if (std::strcmp(argv[i], "--cockpit-dump-prefix") == 0)
			Cockpit_dump_prefix = argv[++i];
	for (int i = 1; i < argc; ++i)
		if (std::strcmp(argv[i], "--presentation-graphics") == 0)
			presentation_graphics = true;
	for (int i = 1; i + 1 < argc; ++i)
		if (std::strcmp(argv[i], "--d2-assets") == 0)
			d2_directory = argv[++i];
	for (int i = 1; i + 1 < argc; ++i)
		if (std::strcmp(argv[i], "--d1-assets") == 0)
			test_d1_registered_bitmaps(argv[++i], d2_directory, presentation_graphics);
	piggy_close();
#else
	std::fprintf(stderr, "Testing HX1 model loading\n");
	test_hx1();
#endif
	PHYSFS_deinit();
	std::puts("Upstream compatibility integration tests passed");
	return 0;
#endif
}
