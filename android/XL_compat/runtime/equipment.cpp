#include "equipment.h"
#include "../producer_layout.h"
#include "../inventory.h"
#include "preview.h"
#include "slow_motion_runtime.h"
#include <array>
#include <cstdint>
#include <cstring>
#include <vector>
#include <nlohmann/json.hpp>
extern "C" {
#include "inferno.h"
#include "object.h"
#include "segment.h"
#include "gameseg.h"
#include "fuelcen.h"
#include "switch.h"
#include "hudmsg.h"
#include "game.h"
#include "player.h"
#include "powerup.h"
#include "vclip.h"
#include "effects.h"
#include "fireball.h"
#include "digi.h"
#include "bm.h"
#include "rng_shared.h"
#include "save_epoch_format.h"
}

#ifdef __ANDROID__
// Automation-only contact control; its temporary objects are real native allocations
extern "C" const char *xl_equipment_pickup_probe(int generated_id)
{
	static std::string failure;
	try {
		if (!xl_level_extensions_active() || !ConsoleObject || Game_mode != 0 || Player_is_dead)
			throw std::runtime_error("Equipment pickup probe requires a live single-player XL world");
		for (int id : { 7, 8, 9, 24, 26, 27, 46, 47 }) {
			if (generated_id >= 0 && id != generated_id) continue;
			int index = -1;
			if (generated_id >= 0) {
				xl_equipment_state state;
				if (!xl_equipment_state_get(0, &state)) throw std::runtime_error("Generated equipment owner missing");
				for (int i = Segments[state.segment].objects; i >= 0; i = Objects[i].next)
					if (Objects[i].type == OBJ_POWERUP && Objects[i].id == id && !(Objects[i].flags & OF_SHOULD_BE_DEAD)) {
						if (index >= 0) throw std::runtime_error("Duplicate generated inert item");
						index = i;
					}
			} else index = obj_create(OBJ_POWERUP, id, ConsoleObject->segnum, &ConsoleObject->pos, &vmd_identity_matrix,
				                      Powerup_info[id].size, CT_POWERUP, MT_PHYSICS, RT_POWERUP);
			if (index < 0) throw std::runtime_error("Equipment pickup probe allocation failed");
			struct Retire {
				int index;
				~Retire()
				{
					if (index >= 0) obj_delete(index);
				}
			} retire{ generated_id < 0 ? index : -1 };
			auto &item = Objects[index];
			if (generated_id < 0) {
				item.rtype.vclip_info.vclip_num = Powerup_info[id].vclip_num;
				item.lifeleft = IMMORTAL_TIME;
			}
			if (item.size != Powerup_info[id].size || item.rtype.vclip_info.vclip_num != Powerup_info[id].vclip_num ||
			    item.lifeleft != IMMORTAL_TIME || item.control_type != CT_POWERUP || item.render_type != RT_POWERUP || item.movement_type != MT_PHYSICS)
				throw std::runtime_error("Generated inert item changed its native definition");
			const auto before = Players[Player_num];
			const int first = do_powerup(&item), repeated = do_powerup(&item);
			if (first || repeated || (item.flags & OF_SHOULD_BE_DEAD) || std::memcmp(&before, &Players[Player_num], sizeof(before)))
				throw std::runtime_error("Inert Android equipment pickup rewarded the player: " + std::to_string(id));
		}
		return nullptr;
	} catch (const std::exception &error) {
		failure = error.what();
		return failure.c_str();
	}
}
#endif

namespace
{
#ifdef _MSC_VER
#pragma pack(push, 8)
#endif
struct Maker {
	xl_equipment_state state;
	std::array<std::uint32_t, 2> flags;
	int owner;
};
#ifdef _MSC_VER
#pragma pack(pop)
#endif
std::vector<Maker> makers;
std::vector<std::array<int, 2>> station_links;

bool has_target(const xl_compat::Inventory &level, int segment)
{
	const auto targets = [segment](const xl_compat::Trigger &trigger) {
		for (const auto &target : trigger.targets)
			if (target[0] == segment) return true;
		return false;
	};
	for (std::size_t i = 0; i < level.triggers.size(); ++i) {
		for (const auto &wall : level.walls) {
			if (wall.trigger != static_cast<int>(i)) continue;
			const int overlay = level.segments[wall.segment].sides[wall.side].overlay & 0x3fff;
			if (overlay > 0) {
				const auto &texture = TmapInfo[overlay];
				const int effect = texture.eclip_num;
				const bool destructible = effect < 0 ? texture.destroyed != -1 : !(Effects[effect].flags & EF_ONE_SHOT) && Effects[effect].dest_bm_num >= 0;
				if (destructible && targets(level.triggers[i])) return true;
			}
			break; // FindTriggerWall uses the first wall only
		}
	}
	for (const auto &entry : level.object_trigger_records)
		if (entry.object >= 0 && entry.object <= Highest_object_index && Objects[entry.object].type != OBJ_NONE && targets(entry.action)) return true;
	return false;
}

int select_type(const Maker &maker)
{
	int types[50], count = 0;
	// XL ignores bits above MAX_POWERUP_TYPES, including the unused third word
	for (int id = 0; id < 50; ++id)
		if (maker.flags[id / 32] & (std::uint32_t(1) << (id % 32))) types[count++] = id;
	return !count ? -1 : types[count == 1 ? 0 : (d_rand() * count) / 32768];
}
} // namespace

void xl_equipment_load(const xl_compat::Inventory &level)
{
	makers.clear();
	station_links.clear();
	if (level.equipment.empty()) return;
	for (int i = 0; i < Num_fuelcenters; ++i) station_links.push_back({ Station[i].Type, Station[i].segnum });
	const auto producers = xl_compat::producer_layout(level);
	for (std::size_t i = 0; i < producers.equipment.size(); ++i) {
		const int segment_index = producers.equipment[i];
		const auto &segment = level.segments[segment_index];
		const auto &row = level.equipment.at(i);
		// SetEquipmentMakerStates indexes the combined list by equipment row
		const int enabled = !has_target(level, producers.stations.at(i));
		makers.push_back({ { -1, segment_index, enabled, 0 }, { std::uint32_t(row[0]), std::uint32_t(row[1]) }, segment.owner });
	}
}
extern "C" void xl_equipment_clear(void)
{
	makers.clear();
	station_links.clear();
}
extern "C" int xl_equipment_count(void)
{
	return xl_level_extensions_active() ? static_cast<int>(makers.size()) : 0;
}
extern "C" int xl_equipment_state_get(int index, xl_equipment_state *state)
{
	if (!state || index < 0 || index >= xl_equipment_count()) return 0;
	*state = makers[index].state;
	return 1;
}

nlohmann::json xl_compat::equipment_snapshot()
{
	auto rows = nlohmann::json::array();
	for (const auto &maker : makers)
		rows.push_back({ { "timer", maker.state.timer }, { "segment", maker.state.segment }, { "enabled", maker.state.enabled }, { "pending", maker.state.pending }, { "flags", maker.flags }, { "owner", maker.owner } });
	return { { "makers", rows }, { "station_links", station_links } };
}
extern "C" int xl_equipment_restore(const xl_equipment_state *states, int count, int apply)
{
	if (count != xl_equipment_count() || (!states && count)) return 0;
	if (count) {
		if (Num_fuelcenters != static_cast<int>(station_links.size())) return 0;
		for (int i = 0; i < Num_fuelcenters; ++i)
			if (Station[i].Type != station_links[i][0] || Station[i].segnum != station_links[i][1]) return 0;
	}
	for (int i = 0; i < count; ++i)
		if (states[i].segment != makers[i].state.segment || states[i].timer < -1 || states[i].timer > SAVE_EPOCH_MAX ||
		    states[i].enabled < 0 || states[i].enabled > 1 || states[i].pending < 0 || states[i].pending > 1 || (states[i].pending && states[i].timer < 0)) return 0;
	if (apply)
		for (int i = 0; i < count; ++i) makers[i].state = states[i];
	return 1;
}
extern "C" int xl_equipment_trigger(int segment)
{
	if (!xl_level_extensions_active()) return 0;
	for (auto &maker : makers)
		if (maker.state.segment == segment) {
			maker.state.enabled = !maker.state.enabled;
			return maker.state.enabled ? 1 : 2;
		}
	return 0;
}

extern "C" void xl_trigger_producers(const trigger *action, int announce)
{
	int enabled = 0, disabled = 0;
	for (int i = 0; i < action->num_links; ++i) {
		const int segment = action->seg[i];
		switch (xl_equipment_trigger(segment)) {
			case 1: ++enabled; break;
			case 2: ++disabled; break;
			default: trigger_matcen(segment); break;
		}
	}
	// CTrigger::DoObjectProducer reports both totals for a local player,
	// including fly-through activations. Object events have no player.
	if (!announce) return;
	if (enabled) HUD_init_message_literal(HM_DEFAULT, enabled == 1 ? "equipment generator activated" : "equipment generators activated");
	if (disabled) HUD_init_message_literal(HM_DEFAULT, disabled == 1 ? "equipment generator deactivated" : "equipment generators deactivated");
}

extern "C" void xl_equipment_frame(int first_segment, int end_segment)
{
	// XL's SUSP_POWERUPS bit is separate from Redux's robot suspension
	if (!xl_level_extensions_active() || (Game_suspended & 4)) return;
	for (auto &maker : makers) {
		auto &state = maker.state;
		if (state.segment < first_segment || state.segment >= end_segment) continue;
		if (!state.enabled) continue;
		state.timer += FrameTime;
		if (!state.pending) {
			if (state.timer < i2f(3 * (Difficulty_level + 1))) continue;
			bool occupied = false;
			for (int index = Segments[state.segment].objects; index >= 0; index = Objects[index].next)
				// Retain the reference's ID comparison, not a player-type test
				if (Objects[index].type == OBJ_POWERUP || Objects[index].id == OBJ_PLAYER) {
					occupied = true;
					break;
				}
			if (occupied) {
				state.timer = 0;
				continue;
			}
			vms_vector center;
			compute_segment_center(&center, &Segments[state.segment]);
			auto *effect = object_create_explosion(state.segment, &center, i2f(10), VCLIP_MORPHING_ROBOT);
			if (effect) {
				extract_orient_from_segment(&effect->orient, &Segments[state.segment]);
				const int sound = Vclip[VCLIP_MORPHING_ROBOT].sound_num;
				if (sound >= 0) digi_link_sound_to_pos(sound, state.segment, 0, &center, 0, F1_0);
				state.pending = 1;
				state.timer = 0;
			}
		} else {
			if (state.timer < Vclip[VCLIP_MORPHING_ROBOT].play_time / 2) continue;
			state.pending = 0;
			state.timer = 0;
			const int type = select_type(maker);
			if (type < 0) continue;
			vms_vector center;
			compute_segment_center(&center, &Segments[state.segment]);
			const int index = obj_create(OBJ_POWERUP, type, state.segment, &center, &vmd_identity_matrix, Powerup_info[type].size, CT_POWERUP, MT_PHYSICS, RT_POWERUP);
			if (index < 0) continue;
			auto &object = Objects[index];
			if (type == POW_VULCAN_AMMO) object.ctype.powerup_info.count = VULCAN_AMMO_AMOUNT;
			if (!xl_time_equipment_initialize(&object, 1)) {
				object.rtype.vclip_info.vclip_num = Powerup_info[type].vclip_num;
				object.rtype.vclip_info.frametime = Vclip[object.rtype.vclip_info.vclip_num].frame_time;
				object.rtype.vclip_info.framenum = 0;
			}
			object.matcen_creator = maker.owner;
			object.lifeleft = IMMORTAL_TIME;
		}
	}
}
