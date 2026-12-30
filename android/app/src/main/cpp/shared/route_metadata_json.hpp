#ifndef DXX_ROUTE_METADATA_JSON_HPP
#define DXX_ROUTE_METADATA_JSON_HPP

#include <algorithm>
#include <cstring>
#include <string>
#include <utility>
#include <nlohmann/json.hpp>
#include "level_metadata_scan.h"

namespace route_metadata
{
using json = nlohmann::ordered_json;

// The older secret-area dump uses key_carrier_objnum for reactors, bosses
// and other object targets too. Its regression format predates weapon hints
enum class Format { Worker,
	                SecretAreaDump };

inline const char *key_name(int index)
{
	static const char *const names[] = { "blue", "red", "gold" };
	return index >= 0 && index < 3 ? names[index] : "";
}

inline json position(const int pos[3])
{
	return {
		{ "x", pos[0] / LEVEL_METADATA_FIX_SCALE },
		{ "y", pos[1] / LEVEL_METADATA_FIX_SCALE },
		{ "z", pos[2] / LEVEL_METADATA_FIX_SCALE }
	};
}

inline void add_object(json &item, const level_metadata_route_step &step, Format format)
{
	const int objnum = step.key_carrier_objnum;
	if (objnum < 0)
		return;
	if (step.kind == LEVEL_METADATA_ROUTE_POWERUP)
		item["pickup_objnum"] = objnum;
	else if (format == Format::SecretAreaDump || step.kind == LEVEL_METADATA_ROUTE_KEY)
		item["key_carrier_objnum"] = objnum;
	else if (step.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_CHECK_ROBOT_FIRING_LANE ||
	         (step.trigger_num >= 0 &&
	          (step.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_GATE_ROBOT ||
	           step.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_RESCUE_GATE_HOSTAGE)))
		item["object"] = objnum;
}

inline json linked_sides(const level_metadata_route_step &step)
{
	json links = json::array();
	const int count = std::clamp(step.opened_link_count, 0, LEVEL_METADATA_MAX_ROUTE_LINKS);
	for (int i = 0; i < count; ++i) {
		json link;
		if (step.opened_link_seg[i] >= 0)
			link["seg"] = step.opened_link_seg[i];
		if (step.opened_link_side[i] >= 0)
			link["side"] = step.opened_link_side[i];
		if (step.opened_link_wall[i] >= 0)
			link["wall"] = step.opened_link_wall[i];
		links.push_back(std::move(link));
	}
	return links;
}

inline json steps(const level_metadata_state *metadata, Format format)
{
	json result = json::array();
	if (!metadata)
		return result;
	const int count = std::clamp(metadata->route_step_count, 0, LEVEL_METADATA_MAX_ROUTE_STEPS);
	const int departures = std::clamp(metadata->landing_departure_count, 0, LEVEL_METADATA_MAX_ROUTE_STEPS);
	for (int index = 0; index < count; ++index) {
		const level_metadata_route_step &step = metadata->route_steps[index];
		json item;
		item["index"] = index;
		item["kind"] = level_metadata_route_step_kind_name(step.kind);
		item["activation_kind"] = level_metadata_route_activation_kind_name(step.activation_kind);
		if (format == Format::Worker) {
			if (step.requires_vulcan)
				item["required_weapon"] = "vulcan";
			else if (step.requires_guided_missile)
				item["required_weapon"] = "guided_missile";
			else if (step.requires_phoenix)
				item["required_weapon"] = "phoenix";
		}
		if (step.switch_shot_quality != LEVEL_METADATA_SWITCH_SHOT_NONE &&
		    step.switch_shot_quality != LEVEL_METADATA_SWITCH_SHOT_CONFIRMED) {
			item["switch_shot_quality"] =
			    level_metadata_switch_shot_quality_name(
			        step.switch_shot_quality);
			item["switch_shot_incidence_cosine"] =
			    static_cast<double>(step.switch_shot_incidence_cosine) /
			    LEVEL_METADATA_SHOT_COSINE_ONE;
		}
		if (step.activation_kind ==
		    LEVEL_METADATA_ROUTE_ACTIVATION_UNRESOLVED_TRIGGER)
			item["calculated"] = false;
		if (step.label[0])
			item["label"] = step.label;
		if (step.seg >= 0)
			item["seg"] = step.seg;
		if (step.side >= 0)
			item["side"] = step.side;
		if (step.wall_num >= 0)
			item["wall"] = step.wall_num;
		if (step.label_pos_valid)
			item["label_pos"] = position(step.label_pos);
		if (step.distance_from_previous > 0.0)
			item["distance"] = step.distance_from_previous;
		if (step.kind == LEVEL_METADATA_ROUTE_KEY && step.key_index >= 0)
			item["key"] = key_name(step.key_index);
		for (int i = 0; i < departures; ++i) {
			if (metadata->landing_departure_step[i] != index)
				continue;
			const auto &branch = metadata->landing_departures[i];
			item["landing_departures"].push_back({ { "landing", branch.landing }, { "contact_side", branch.contact_side }, { "trigger", branch.trigger }, { "peer", branch.peer }, { "exit_side", branch.exit_side }, { "outside", branch.outside } });
		}
		if (step.can_be_bypassed)
			item["can_be_bypassed"] = true;
		add_object(item, step, format);
		if (step.trigger_num >= 0)
			item["trigger"] = step.trigger_num;
		if (step.trigger_type >= 0)
			item["trigger_type_id"] = step.trigger_type;
		if (step.trigger_type_name[0])
			item["trigger_type"] = step.trigger_type_name;
		if (step.opened_link_count > 0) {
			const bool closes = std::strcmp(step.trigger_type_name, "close_wall") == 0 ||
			                    std::strcmp(step.trigger_type_name, "close_door") == 0;
			item[closes ? "closes" : "opens"] = linked_sides(step);
		}
		result.push_back(std::move(item));
	}
	return result;
}

inline json notes(const level_metadata_state *metadata, json result = json::array())
{
	if (!metadata)
		return result;
	if (metadata->route_note[0])
		result.push_back(metadata->route_note);
	for (int key = 0; key < 3; ++key)
		if (metadata->unnecessary_key_mask & (1 << key))
			result.push_back(std::string(key_name(key)) + " key not necessary");
	if (metadata->guidebot_placement_note[0] &&
	    std::strcmp(metadata->guidebot_placement_note, metadata->route_note))
		result.push_back(metadata->guidebot_placement_note);
	if (metadata->guidebot_note[0] && std::strcmp(metadata->guidebot_note, metadata->route_note) &&
	    std::strcmp(metadata->guidebot_note, metadata->guidebot_placement_note))
		result.push_back(metadata->guidebot_note);
	return result;
}

} // namespace route_metadata

#endif
