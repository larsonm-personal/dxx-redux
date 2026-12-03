#include "route_confirmation_result.h"

#include <cmath>
#include <cstdio>
#include <fstream>

#include <nlohmann/json.hpp>

#include "route_confirmation.h"
#include "route_confirmation_level_identity.h"
#include "level_texture_diagnostics.h"

extern "C" {
#include "game.h"
#include "gamesave.h"
#include "level_metadata_scan.h"
#include "maths.h"
#include "powerup.h"
}

namespace
{
nlohmann::ordered_json Start_member;
bool Score_advanced_by_enter;

nlohmann::ordered_json level_member()
{
	return { { "file", Gamesave_current_filename },
		     { "sha256", readiness_level_source_sha256(Gamesave_current_filename) } };
}

nlohmann::ordered_json flight_crossing(const route_confirmation_crossing &event)
{
	nlohmann::ordered_json result = { { "from_segment", event.from }, { "side", event.side }, { "to_segment", event.to }, { "frame", event.frame }, { "trigger", event.trigger }, { "boost_before", event.boost_before }, { "boost_after", event.boost_after }, { "boost_speed", event.boost_speed } };
	if (event.trigger >= 0) {
		result["authored_value"] = event.action_value;
		result["trigger_operated_before"] = event.trigger_operated_before != 0;
		result["trigger_operated_after"] = event.trigger_operated_after != 0;
	}
	if (event.target_segment >= 0)
		result["authored_target"] = { { "segment", event.target_segment }, { "side", event.target_side } };
	return result;
}

nlohmann::ordered_json flight_projectile_damage(const route_confirmation_projectile_damage &damage)
{
	nlohmann::ordered_json result = {
		{ "first_damage_frame", damage.first_damage_frame }, { "last_damage_frame", damage.last_damage_frame }, { "damage_hits", damage.damage_hits }, { "lethal_damage_frame", damage.lethal_damage_frame }
	};
	if (damage.damage_hits)
		result["first_projectile"] = {
			{ "launch_frame", damage.launch_frame }, { "object", damage.projectile_object }, { "signature", damage.projectile_signature }, { "weapon_id", damage.weapon_id }
		};
	const auto &largest = damage.largest_impact;
	if (largest.damage_frame)
		result["largest_impact"] = {
			{ "damage_frame", largest.damage_frame }, { "launch_frame", largest.launch_frame }, { "object", largest.projectile_object }, { "signature", largest.projectile_signature }, { "weapon_id", largest.weapon_id }, { "shields_before_fixed", largest.shields_before }, { "shields_after_fixed", largest.shields_after }
		};
	return result;
}

nlohmann::ordered_json flight_prerequisite(const route_confirmation_prerequisite &entry)
{
	const char *pickup_kind = entry.acquired_key_flag                                          ? "key_pickup"
	                          : entry.trigger < 0 && entry.pickup_powerup == POW_SHIELD_BOOST  ? "shield_pickup"
	                          : entry.trigger < 0 && entry.pickup_powerup == POW_ENERGY        ? "energy_pickup"
	                          : entry.trigger < 0 && entry.pickup_powerup == POW_CLOAK         ? "cloak_pickup"
	                          : entry.trigger < 0 && entry.pickup_powerup == POW_PLASMA_WEAPON ? "weapon_pickup"
	                          : entry.trigger < 0 && (entry.pickup_powerup == POW_HOMING_AMMO_1 || entry.pickup_powerup == POW_HOMING_AMMO_4 ||
	                                                  entry.pickup_powerup == POW_SMARTBOMB_WEAPON)
	                              ? "ammunition_pickup"
	                              : "pickup";
	auto result = nlohmann::ordered_json{ { "kind", entry.kind == 0   ? pickup_kind
		                                            : entry.kind == 1 ? "shoot_switch"
		                                            : entry.kind == 3 ? "shoot_door"
		                                            : entry.kind == 4 ? "key_carrier"
		                                            : entry.kind == 5 ? "wait_for_object_removal"
		                                                              : "fly_through_switch" },
		                                  { "trigger", entry.trigger },
		                                  { "source_segment", entry.source_segment },
		                                  { "source_side", entry.source_side },
		                                  { "target_segment", entry.target_segment },
		                                  { "target_side", entry.target_side },
		                                  { "unlock_only", entry.unlock_only != 0 },
		                                  { "object", entry.object },
		                                  { "object_signature", entry.signature },
		                                  { "activation_frame", entry.activation_frame },
		                                  { "effect_frame", entry.effect_frame } };
	if (entry.acquired_key_flag)
		result[entry.kind == 4 ? "expected_key_flag" : "acquired_key_flag"] = entry.acquired_key_flag;
	if ((entry.kind == 0 || entry.kind == 4) && entry.pickup_powerup >= 0)
		result["powerup_id"] = entry.pickup_powerup;
	if (entry.kind == 0 && entry.activation_frame)
		result["native_pickup"] = {
			{ "flags_before", entry.pickup_flags_before }, { "flags_after", entry.pickup_flags_after }, { "shields_before_fixed", entry.pickup_shields_before }, { "shields_after_fixed", entry.pickup_shields_after }
		};
	if (entry.pickup_ammo_after > entry.pickup_ammo_before) {
		auto &pickup = result["native_pickup"];
		pickup["secondary_weapon"] = entry.pickup_ammo_index;
		pickup["ammo_before"] = entry.pickup_ammo_before;
		pickup["ammo_after"] = entry.pickup_ammo_after;
	}
	if (entry.pickup_energy_after > entry.pickup_energy_before) {
		auto &pickup = result["native_pickup"];
		pickup["energy_before_fixed"] = entry.pickup_energy_before;
		pickup["energy_after_fixed"] = entry.pickup_energy_after;
	}
	if (entry.pickup_primary_flags_after != entry.pickup_primary_flags_before) {
		auto &pickup = result["native_pickup"];
		pickup["primary_weapon_flags_before"] = entry.pickup_primary_flags_before;
		pickup["primary_weapon_flags_after"] = entry.pickup_primary_flags_after;
	}
	const auto &carrier = entry.carried_key;
	if (carrier.drop_frame)
		result["carried_key"] = {
			{ "robot_object", carrier.robot_object }, { "robot_signature", carrier.robot_signature }, { "robot_segment", carrier.robot_segment }, { "key_object", carrier.key_object }, { "key_signature", carrier.key_signature }, { "key_segment", carrier.key_segment }, { "player_damage_hits", carrier.player_hits }, { "shields_before_fixed", carrier.first_shields }, { "shields_after_fixed", carrier.last_shields }, { "player_kill_frame", carrier.death_frame }, { "native_drop_frame", carrier.drop_frame }
		};
	if (entry.kind == 1 || entry.kind == 3 || entry.kind == 4)
		result["firing_segment"] = entry.firing_segment;
	if (entry.target_wall_flags_before >= 0)
		result["target_wall_flags"] = { { "before", entry.target_wall_flags_before }, { "after", entry.target_wall_flags_after } };
	if (entry.kind == 5 && entry.effect_frame)
		result["waiting_access"] = {
			{ "wall_type_before", entry.wait_wall_type_before }, { "wall_type_after", entry.wait_wall_type_after }, { "countdown_before", entry.wait_countdown_before }, { "countdown_after", entry.wait_countdown_after }
		};
	if (entry.shot_frame) {
		auto &shot = result["operating_shot"];
		shot = { { "frame", entry.shot_frame }, { "weapon", entry.shot_weapon } };
		if (entry.shot_during_approach)
			shot["during_approach"] = true;
		else
			shot["aim_fixed"] = entry.shot_aim;
		shot["impact_fixed"] = entry.shot_impact;
	}
	if (entry.guided_wall_count) {
		auto &walls = result["guided_wall_effects"] = nlohmann::ordered_json::array();
		for (int i = 0; i < entry.guided_wall_count; ++i) {
			const auto &wall = entry.guided_walls[i];
			walls.push_back({ { "segment", wall.segment }, { "side", wall.side }, { "unlock_only", wall.unlock_only != 0 } });
		}
	}
	if (entry.crossing_frame)
		result["native_crossing"] = { { "frame", entry.crossing_frame }, { "to_segment", entry.crossing_destination } };
	return result;
}

nlohmann::ordered_json flight_player_damage(const route_confirmation_player_damage &entry)
{
	return {
		{ "frame", entry.frame }, { "segment", entry.segment }, { "shields_before_fixed", entry.shields_before }, { "shields_after_fixed", entry.shields_after }, { "source_object", entry.source_object }, { "source_signature", entry.source_signature }, { "source_type", entry.source_type }, { "source_id", entry.source_id }, { "source_segment", entry.source_segment }
	};
}

double fixed_seconds(int64_t ticks)
{
	const double seconds =
	    static_cast<double>(ticks) / static_cast<double>(F1_0);
	return std::round(seconds * 1000000.0) / 1000000.0;
}

nlohmann::ordered_json serialize_result(const route_confirmation_summary &summary,
                                        const char *mission, int level)
{
	nlohmann::ordered_json result;
	nlohmann::ordered_json objectives = nlohmann::ordered_json::array();
	nlohmann::ordered_json objective_seconds = nlohmann::ordered_json::array();
	result["schema"] = "dxx-guidebot-route-confirmation-v1";
	result["mission"] = mission && *mission ? mission : "d2";
	result["level"] = level;
	result["status"] = route_confirmation_status_name(summary.status);
	if (summary.player_flight) {
		result["method"] = {
			{ "actor", "player" }, { "execution", "ordinary_input" }, { "discovery", summary.flight_destination != 0 || summary.flight_boost ? "live_route_search" : "live_portal_geometry" }, { "zero_thrust", summary.flight_zero_thrust != 0 }, { "level_intro", "runner_skip" }, { "assists", nlohmann::ordered_json::array() }
		};
		if (summary.flight_observe_combat) {
			const auto &combat = summary.flight_combat;
			result["combat"] = {
				{ "projectiles_launched", combat.launches }, { "projectiles_damaging_robots", combat.projectiles_damaging_robots }, { "robot_damage_fixed", combat.robot_damage_fixed }, { "robot_kills", combat.robot_kills }, { "first_robot_damage_frame", combat.first_hit_frame }
			};
		}
		if (summary.flight_respawn_limit)
			result["method"]["native_respawn_limit"] = summary.flight_respawn_limit;
		if (summary.flight_death_count) {
			result["deaths"] = nlohmann::ordered_json::array();
			for (int i = 0; i < summary.flight_death_count; ++i) {
				const auto &death = summary.flight_deaths[i];
				auto entry = nlohmann::ordered_json{
					{ "frame", death.frame }, { "segment", death.segment }, { "lives", death.lives }, { "key_flags", death.key_flags }
				};
				if (death.respawn_frame)
					entry["native_respawn"] = {
						{ "frame", death.respawn_frame }, { "segment", death.respawn_segment }, { "lives", death.respawn_lives }, { "key_flags", death.respawn_key_flags }
					};
				result["deaths"].push_back(std::move(entry));
			}
		}
		result["verification_goal"] = {
			{ "kind", "portal_crossing" }, { "from_segment", summary.flight_from_segment }, { "side", summary.flight_side }, { "to_segment", summary.flight_to_segment }
		};
		result["last_actor_state"] = {
			{ "object", summary.flight_actor_object }, { "signature", summary.flight_actor_signature }, { "segment", summary.actor_segment }, { "position_fixed", { summary.actor_position[0], summary.actor_position[1], summary.actor_position[2] } }, { "controllable", summary.flight_actor_controllable != 0 }, { "shields_fixed", summary.flight_actor_shields }, { "energy_fixed", summary.flight_actor_energy }, { "flags", summary.flight_actor_flags }, { "lives", summary.flight_actor_lives }, { "score", summary.flight_actor_score }, { "primary_weapon", summary.flight_primary_weapon }, { "secondary_weapon", summary.flight_secondary_weapon }, { "homing_ammo", summary.flight_homing_ammo }
		};
		result["start_member"] = Start_member;
		if (summary.flight_advice_count) {
			result["guidebot_advice"] = nlohmann::ordered_json::array();
			for (int i = 0; i < summary.flight_advice_count; ++i) {
				const auto &advice = summary.flight_advice[i];
				const char *status =
				    advice.status == ROUTE_ADVICE_READY ? "ready" : advice.status == ROUTE_ADVICE_PENDING   ? "pending"
				                                                : advice.status == ROUTE_ADVICE_UNAVAILABLE ? "unavailable"
				                                                                                            : "no_target";
				result["guidebot_advice"].push_back({ { "frame", advice.frame }, { "request", advice.progression ? "progression" : "exit" }, { "source", advice.companion_command ? "companion_command" : advice.companion ? "companion_exit_selector"
				                                                                                                                                                                                                           : "simulated_pilot_guidance" },
				                                      { "actor", advice.actor },
				                                      { "actor_segment", advice.actor_segment },
				                                      { "pilot_segment", advice.pilot_segment },
				                                      { "status", status },
				                                      { "repeated_after_effect", advice.repeated_after_effect != 0 },
				                                      { "step", { { "kind", advice.kind }, { "activation", advice.activation }, { "segment", advice.segment }, { "side", advice.side }, { "wall", advice.wall }, { "trigger", advice.trigger }, { "object", advice.object }, { "key_flag", advice.key_flag }, { "approach_segment", advice.approach } } },
				                                      { "executor", { { "planned", advice.executor_planned != 0 }, { "agrees", advice.executor_agrees != 0 }, { "selected_from_advice", advice.executor_followed_advice != 0 }, { "segment", advice.executor_segment }, { "side", advice.executor_side }, { "trigger", advice.executor_trigger }, { "object", advice.executor_object }, { "key_flag", advice.executor_key_flag } } } });
				if (advice.crossing_frame)
					result["guidebot_advice"].back()["planned_native_crossing"] = {
						{ "frame", advice.crossing_frame }, { "from_segment", advice.crossing_from }, { "side", advice.crossing_side }, { "to_segment", advice.crossing_to }
					};
			}
			result["guidebot_advice_omitted"] = summary.flight_advice_omitted;
		}

		if (summary.flight_destination != 0 || summary.flight_boost) {
			const char *goal_kind = summary.flight_boost_control ? "untriggered_face" : "speed_boost_and_release";
			if (summary.flight_destination != 0)
				goal_kind = summary.flight_terminal_goal ? "native_mission_completion" : "native_destination";
			result["verification_goal"] = {
				{ "kind", goal_kind },
				{ "source_segment", summary.flight_goal_segment },
				{ "source_side", summary.flight_goal_side },
				{ "source_trigger", summary.flight_goal_trigger }
			};
			if (summary.flight_destination != 0)
				result["verification_goal"]["requested_ordinal"] = summary.flight_destination;
			if (summary.flight_mission_completed_frame) {
				result["mission_completion"] = {
					{ "from_level", level }, { "terminal_ordinal", summary.flight_destination }, { "selected_side_contact_frame", summary.flight_goal_crossing_frame }, { "native_commit_frame", summary.flight_mission_completed_frame }, { "pilot_alive", true }
				};
				result["method"]["ending_presentation"] = "credits_skipped_after_native_commit";
			}
			result["last_planned_crossing"] = {
				{ "from_segment", summary.flight_from_segment }, { "side", summary.flight_side }, { "to_segment", summary.flight_to_segment }, { "planned_frame", summary.flight_step_started_frame }, { "frame", summary.flight_crossing_frame }
			};
			if (summary.flight_entry_blocked && summary.flight_side >= 0)
				result["last_planned_crossing"]["native_entry_blocked"] = true;
			if (summary.flight_timed_door_crossing_frame || summary.flight_timed_door_misses)
				result["timed_door"] = {
					{ "from_segment", summary.flight_timed_door_from }, { "side", summary.flight_timed_door_side }, { "crossing_frame", summary.flight_timed_door_crossing_frame }, { "missed_open_windows", summary.flight_timed_door_misses }
				};
			if (summary.flight_teleport_count)
				result["native_teleport"] = {
					{ "count", summary.flight_teleport_count }, { "frame", summary.flight_teleport_frame }, { "source_segment", summary.flight_teleport_from_segment }, { "source_side", summary.flight_teleport_from_side }, { "trigger", summary.flight_teleport_trigger }, { "arrival_segment", summary.flight_teleport_arrival_segment }, { "arrival_side", summary.flight_teleport_arrival_side }
				};
			result["last_controls"] = summary.flight_last_controls;
			result["last_steering"] = { { "target_fixed", summary.flight_last_steering_target }, { "staging", summary.flight_last_steering_staging } };
			if (summary.flight_player_damage_hits)
				result["incoming_damage"] = {
					{ "hits", summary.flight_player_damage_hits }, { "first", flight_player_damage(summary.flight_first_player_damage) }, { "last", flight_player_damage(summary.flight_last_player_damage) }
				};
			const auto &blastable = summary.flight_blastable_wall;
			if (blastable.player_hits)
				result["blastable_wall"] = {
					{ "wall", blastable.wall }, { "segment", blastable.segment }, { "side", blastable.side }, { "hitpoints_before_fixed", blastable.hitpoints_before }, { "hitpoints_after_fixed", blastable.hitpoints_after }, { "first_player_damage_frame", blastable.first_hit_frame }, { "player_damage_hits", blastable.player_hits }, { "first_passable_frame", blastable.passable_frame }, { "crossing_frame", blastable.crossing_frame }
				};
			if (summary.flight_secondary_shots)
				result["ordinary_secondary_ammo_spent"] = summary.flight_secondary_shots;
			if (summary.flight_afterburner_frames)
				result["ordinary_afterburner"] = {
					{ "frames", summary.flight_afterburner_frames }, { "charge_spent_fixed", summary.flight_afterburner_charge_spent }
				};
			if (summary.flight_wall_shot_contacts)
				result["switch_shot_contacts"] = {
					{ "wall_contacts", summary.flight_wall_shot_contacts }, { "selected_face_contacts", summary.flight_selected_wall_shot_contacts }, { "aim_revisions", summary.flight_switch_aim_samples }, { "last_segment", summary.flight_last_shot_segment }, { "last_side", summary.flight_last_shot_side }, { "last_weapon", summary.flight_last_shot_weapon }, { "last_operable", summary.flight_last_shot_operable != 0 }
				};
			if (summary.flight_transparent_switch_contacts || summary.flight_opaque_switch_contacts)
				result["switch_shot_contacts"]["inert_overlay_contacts"] = {
					{ "transparent", summary.flight_transparent_switch_contacts }, { "opaque", summary.flight_opaque_switch_contacts }
				};
			if (summary.flight_prerequisite_count) {
				result["prerequisites"] = nlohmann::ordered_json::array();
				for (int i = 0; i < summary.flight_prerequisite_count; ++i)
					result["prerequisites"].push_back(flight_prerequisite(summary.flight_prerequisites[i]));
			}
			if (summary.flight_pending_prerequisite.source_segment >= 0)
				result["pending_prerequisite"] = flight_prerequisite(summary.flight_pending_prerequisite);
			if (summary.flight_blocked_segment >= 0)
				result["search_obstruction"] = {
					{ "segment", summary.flight_blocked_segment }, { "side", summary.flight_blocked_side }, { "wall", summary.flight_blocked_wall }
				};
			if (summary.flight_contact_frame)
				result["last_collision"] = {
					{ "frame", summary.flight_contact_frame }, { "kind_id", summary.flight_contact_kind }, { "segment", summary.flight_contact_segment }, { "side", summary.flight_contact_side }, { "object", summary.flight_contact_object }, { "object_signature", summary.flight_contact_signature }, { "object_type", summary.flight_contact_object_type }
				};
			result["flight_crossings"] = nlohmann::ordered_json::array();
			for (int index = 0; index < summary.flight_crossing_count; ++index)
				result["flight_crossings"].push_back(flight_crossing(summary.flight_crossings[index]));
			result["flight_crossings_omitted"] = summary.flight_crossings_omitted;
			if (summary.flight_last_crossing.frame)
				result["last_native_crossing"] = flight_crossing(summary.flight_last_crossing);
			if (summary.flight_unplanned_replans)
				result["unplanned_crossings"] = {
					{ "first_frame", summary.flight_first_unplanned_crossing_frame },
					{ "replans", summary.flight_unplanned_replans }
				};
			if (summary.flight_deferred_shield_frame)
				result["deferred_shield_pickup"] = {
					{ "frame", summary.flight_deferred_shield_frame }, { "segment", summary.flight_deferred_shield_segment }, { "object", summary.flight_deferred_shield_object }, { "signature", summary.flight_deferred_shield_signature }
				};
			if (summary.flight_portal_stalls)
				result["last_replanned_portal_stall"] = {
					{ "count", summary.flight_portal_stalls }, { "frame", summary.flight_portal_stall_frame }, { "from_segment", summary.flight_stalled_segment }, { "side", summary.flight_stalled_side }, { "to_segment", summary.flight_stalled_destination }, { "contact_segment", summary.flight_stalled_wall_segment }, { "contact_side", summary.flight_stalled_wall_side }
				};
			if (summary.flight_portal_stalls && summary.flight_stalled_reactor_object >= 0)
				result["last_replanned_portal_stall"][summary.flight_stalled_reactor_alive ? "live_reactor_object" : "reactor_wreck_object"] = summary.flight_stalled_reactor_object;
			if (summary.flight_portal_stalls && summary.flight_stalled_return_segment >= 0)
				result["last_replanned_portal_stall"]["returned_to_segment"] = summary.flight_stalled_return_segment;
			if (summary.flight_activation.frame)
				result["boost_activation"] = flight_crossing(summary.flight_activation);
			if (summary.flight_release.frame)
				result["boost_release"] = flight_crossing(summary.flight_release);
			if (summary.flight_recovery_frame)
				result["ordinary_control_resumed_frame"] = summary.flight_recovery_frame;
			if (summary.flight_reactor_object >= 0)
				result["reactor_objective"] = {
					{ "object", summary.flight_reactor_object }, { "signature", summary.flight_reactor_signature }, { "first_observed_shields_fixed", summary.flight_reactor_shields }, { "first_player_damage_frame", summary.flight_reactor_first_damage_frame }, { "player_damage_hits", summary.flight_reactor_damage_hits }, { "last_damaged_shields_fixed", summary.flight_reactor_final_shields }, { "firing_segment", summary.flight_reactor_firing_segment }, { "destroyed_frame", summary.flight_reactor_destroyed_frame }
				};
			if (summary.flight_reactor_first_damage_frame)
				result["reactor_objective"]["pilot_shields_at_first_hit_fixed"] = summary.flight_pilot_shields_at_first_reactor_hit;
			if (summary.flight_reactor_object >= 0)
				result["reactor_objective"]["current_flight_projectile_damage"] = flight_projectile_damage(summary.flight_reactor_projectile_damage);
			if (summary.flight_reactor_lethal_damage_frame)
				result["reactor_objective"]["lethal_damage_frame"] = summary.flight_reactor_lethal_damage_frame;
			if (summary.flight_reactor_lateral_targets)
				result["reactor_objective"]["lateral_steering_targets"] = summary.flight_reactor_lateral_targets;
			if (summary.flight_reactor_transit_frames)
				result["reactor_objective"]["direct_approach_cruise_frames"] = summary.flight_reactor_transit_frames;
			if (summary.flight_reactor_is_boss)
				result["reactor_objective"]["kind"] = "level_ending_boss";
			if (summary.flight_prior_reactor_count) {
				auto &prior = result["prior_reactor_objectives"] = nlohmann::ordered_json::array();
				for (int i = 0; i < summary.flight_prior_reactor_count; ++i) {
					const auto &reactor = summary.flight_prior_reactors[i];
					prior.push_back({ { "object", reactor.object }, { "signature", reactor.signature }, { "remaining_objectives", reactor.remaining_objectives }, { "current_flight_projectile_damage", flight_projectile_damage(reactor.projectile_damage) } });
				}
			}
			if (summary.flight_prior_reactors_omitted)
				result["prior_reactor_objectives_omitted"] = summary.flight_prior_reactors_omitted;
			if (summary.reactor_countdown_observed)
				result["countdown"] = {
					{ "already_active_at_start", summary.flight_countdown_at_start > 0 },
					{ "remaining_when_observed_seconds", fixed_seconds(summary.reactor_countdown_ticks) },
					{ "first_observed_simulation_seconds", fixed_seconds(summary.reactor_destroyed_ticks) },
					{ "elapsed_after_observation_seconds", fixed_seconds(summary.elapsed_ticks - summary.reactor_destroyed_ticks) }
				};
			if (summary.flight_escape_sprint_frames)
				result["countdown"]["escape_sprint_frames"] = summary.flight_escape_sprint_frames;
		} else if (summary.flight_crossing_frame) {
			result["player_crossing"] = {
				{ "from_segment", summary.flight_from_segment }, { "side", summary.flight_side }, { "to_segment", summary.flight_to_segment }, { "frame", summary.flight_crossing_frame }
			};
		}
	}
	if (summary.requested_segment >= 0) {
		result["verification_goal"] = { { "kind", "segment" }, { "segment", summary.requested_segment } };
		result["last_actor_state"] = { { "segment", summary.actor_segment } };
	}
	if (summary.requested_key >= 0) {
		result["verification_goal"] = {
			{ "kind", "key_pickup" },
			{ "key", summary.requested_key == 0 ? "blue" : summary.requested_key == 1 ? "red"
			                                                                          : "gold" },
			{ "initial_key_flags", summary.start_key_flags }
		};
	}
	if (summary.requested_exit_trigger >= 0) {
		result["verification_goal"] = { { "kind", "exit_trigger" }, { "trigger", summary.requested_exit_trigger } };
		result["last_actor_state"] = {
			{ "segment", summary.actor_segment },
			{ "position_fixed", { summary.actor_position[0], summary.actor_position[1], summary.actor_position[2] } }
		};
	}
	if (summary.transitioned_level)
		result["native_transition"] = { { "from_level", level }, { "to_level", summary.transitioned_level }, { "key_flags", summary.transitioned_key_flags } };
	if (summary.player_flight && summary.transitioned_level) {
		result["native_transition"]["selected_side_contact_frame"] = summary.flight_goal_crossing_frame;
		result["native_transition"]["arrival_member"] = level_member();
		if (Score_advanced_by_enter)
			result["native_transition"]["score_screen"] = "ordinary_enter";
	}
	if (summary.starts_from_current_state || summary.player_flight) {
		const char *start_kind = summary.starts_from_current_state ? "saved_world" : level == 1 ? "native_new_game"
		                                                                                        : "direct_level_start";
		result["start_state"] = {
			{ "kind", start_kind },
			{ "segment", summary.start_segment },
			{ "key_flags", summary.start_key_flags },
			{ "position_fixed", { summary.start_position[0], summary.start_position[1], summary.start_position[2] } }
		};
		if (summary.player_flight) {
			result["start_state"]["weapons"] = {
				{ "primary_weapon", summary.flight_start_primary_weapon }, { "secondary_weapon", summary.flight_start_secondary_weapon }, { "homing_ammo", summary.flight_start_homing_ammo }
			};
			result["start_state"]["pilot"] = {
				{ "shields_fixed", summary.flight_start_shields }, { "energy_fixed", summary.flight_start_energy }, { "flags", summary.flight_start_flags }, { "lives", summary.flight_start_lives }, { "score", summary.flight_start_score }
			};
		}
	}
	const auto texture_notes = level_texture_diagnostic_notes();
	if (!texture_notes.empty())
		result["notes"] = texture_notes;
	result["seed"] = summary.seed;
	result["fixed_hz"] = summary.fixed_hz;
	if (!summary.player_flight && route_confirmation_speed_percent() != 160)
		result["test_speed_percent"] = route_confirmation_speed_percent();
	result["difficulty"] = Difficulty_level;
	result["frames"] = summary.frame_count;
	result["simulation_seconds"] = fixed_seconds(summary.elapsed_ticks);
	if (summary.status == ROUTE_CONFIRMATION_CONFIRMED && summary.reactor_countdown_observed) {
		result["reactor_escape"] = {
			{ "countdown_seconds", fixed_seconds(summary.reactor_countdown_ticks) },
			{ "simulated_seconds", fixed_seconds(summary.elapsed_ticks - summary.reactor_destroyed_ticks) },
			{ "difficulty", Difficulty_level }
		};
	}
	result["rng_start"] = {
		{ "simulation",
		  { { "state", summary.rng_start.simulation.state },
		    { "calls", summary.rng_start.simulation.call_count } } },
		{ "effects",
		  { { "state", summary.rng_start.effects.state },
		    { "calls", summary.rng_start.effects.call_count } } }
	};
	result["rng_end"] = {
		{ "simulation",
		  { { "state", summary.rng_end.simulation.state },
		    { "calls", summary.rng_end.simulation.call_count } } },
		{ "effects",
		  { { "state", summary.rng_end.effects.state },
		    { "calls", summary.rng_end.effects.call_count } } }
	};
	result["radius"] = {
		{ "player", summary.player_radius },
		{ "guidebot", summary.guidebot_radius },
		{ "effective", summary.effective_radius }
	};
	if (summary.problem[0])
		result["problem"] = summary.problem;
	for (int index = 0; index < summary.objective_count; ++index) {
		const route_confirmation_objective_result &objective =
		    summary.objectives[index];
		nlohmann::ordered_json item;
		item["route_step_index"] = objective.route_step_index;
		item["kind"] = level_metadata_route_step_kind_name(objective.kind);
		item["kind_id"] = objective.kind;
		item["activation_kind"] =
		    level_metadata_route_activation_kind_name(objective.activation_kind);
		item["activation_kind_id"] = objective.activation_kind;
		if (objective.is_switch_restorer == LEVEL_METADATA_ROUTE_RECOVERY_ACCESS)
			item["access_for_route_step"] = objective.route_step_index;
		else if (objective.is_switch_restorer)
			item["restores_switch_wall"] = objective.restored_wall_num;
		if (objective.kind == LEVEL_METADATA_ROUTE_TRIGGER)
			item["trigger"] = objective.trigger_num;
		item["label"] = objective.label;
		item["frame"] = objective.completed_frame;
		item["seconds"] = fixed_seconds(objective.completed_ticks);
		objectives.push_back(item);
		objective_seconds.push_back(fixed_seconds(objective.completed_ticks));
	}
	result["objectives"] = objectives;
	if (summary.status == ROUTE_CONFIRMATION_CONFIRMED && !summary.player_flight && !summary.starts_from_current_state && summary.requested_key < 0 && summary.requested_exit_trigger < 0 && summary.requested_segment < 0) {
		result["route_confirmation"] = {
			{ "status", "confirmed" },
			{ "generation", 1 },
			{ "seed", ROUTE_CONFIRMATION_CANONICAL_SEED },
			{ "fixed_hz", ROUTE_CONFIRMATION_FIXED_HZ },
			{ "objective_seconds", objective_seconds },
			{ "total_seconds", fixed_seconds(summary.elapsed_ticks) }
		};
	}
	return result;
}
} // namespace

extern "C" void route_confirmation_capture_start_member(void)
{
	Start_member = level_member();
	Score_advanced_by_enter = false;
}

extern "C" void route_confirmation_record_score_advance(void)
{
	Score_advanced_by_enter = true;
}

extern "C" int route_confirmation_write_json(const char *path,
                                             const char *mission, int level,
                                             char *error, size_t error_size)
{
	const route_confirmation_summary *summary =
	    route_confirmation_get_summary();
	std::ofstream stream(path ? path : "");
	if (!stream) {
		if (error && error_size)
			snprintf(error, error_size, "could not open output %s",
			         path ? path : "");
		return 0;
	}
	stream << serialize_result(*summary, mission, level).dump(2) << "\n";
	if (!stream) {
		if (error && error_size)
			snprintf(error, error_size, "could not write output %s",
			         path ? path : "");
		return 0;
	}
	return 1;
}
