/**************************************************************************/
/*  hero_bot_drive.cpp                                                    */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/

#include "hero_bot_drive.h"

#include "hero_body_core.h"
#include "hero_bot_aim.h"
#include "hero_bot_hands.h"
#include "hero_bot_legs.h"
#include "hero_bot_tactics.h"

#include "core/config/engine.h"
#include "core/object/class_db.h"
#include "core/os/time.h"
#include "core/variant/variant_utility.h"
#include "scene/3d/node_3d.h"
#include "scene/3d/physics/character_body_3d.h"
#include "scene/main/scene_tree.h"
#include "scene/resources/3d/world_3d.h"
#include "servers/navigation_3d/navigation_server_3d.h"
#include "servers/physics_3d/physics_server_3d.h"

// Each routine below is the routine of the same name in bot_pilot.gd (or the BotSquad, BotObjective,
// BotSkillPlan, BotContact, BotTransit, HeroInput or LevelNav method it names), line for line. The math
// goes through VariantUtilityFunctions (the functions behind the GDScript utilities, so randf() and
// randf_range() draw from the same global generator), GDScript `float` values are doubles, vectors hold
// real_t, and each vector-scalar product is its own step. Random draws inside one GDScript expression run
// left to right, so they get their own statements here. Variables of the pilot are written when the script
// writes them, so a call back into the game always sees the same state.
using VU = VariantUtilityFunctions;

static const Vector3 UP(0, 1, 0);
static const Vector3 FORWARD(0, 0, -1);
static const Vector3 VECTOR3_INF(Math::INF, Math::INF, Math::INF);

// is_instance_valid() of GDScript.
static bool _valid(const Variant &p_value) {
	return p_value.get_type() == Variant::OBJECT && p_value.get_validated_object() != nullptr;
}

static Node3D *_node3d(const Variant &p_value) {
	return Object::cast_to<Node3D>(p_value.get_validated_object());
}

// An object as GDScript holds it: null is a plain null.
static Variant _held(Object *p_object) {
	return p_object ? Variant(p_object) : Variant();
}

// True when p_object runs exactly p_script, not a script extending it.
static bool _runs_exactly(const Object *p_object, const Ref<Script> &p_script) {
	if (!p_object || p_script.is_null()) {
		return false;
	}
	ScriptInstance *instance = p_object->get_script_instance();
	return instance && instance->get_script() == p_script.ptr();
}

// Vector2(a - b, c - d) of GDScript: the differences are doubles, the vector holds real_t.
static Vector2 _flat(double p_x, double p_z) {
	return Vector2((real_t)p_x, (real_t)p_z);
}

#pragma region Setup

void HeroBotDrive::setup(Object *p_pilot, const Dictionary &p_classes) {
	ERR_FAIL_NULL(p_pilot);
	pilot_id = p_pilot->get_instance_id();
	bot_pilot = p_classes.get("BotPilot", Variant());
	doors_script = p_classes.get("BotDoors", Variant());
	fog_script = p_classes.get("ReturnSigilFog", Variant());
	tuning_script = p_classes.get("BotTuning", Variant());
	tick_rate_script = p_classes.get("BotTickRate", Variant());
	character_script = p_classes.get("Character", Variant());
	hero_input_script = p_classes.get("HeroInput", Variant());
	character_gd = hero_gdscript(character_script);
	is_character.set_type(character_script);
	character.set_script(character_script);
	heal_best.set_script(p_classes.get("BotHeal", Variant()));
	doors_planted.set_script(doors_script);
	doors_shelters.set_script(doors_script);
	flow_is_setup.set_script(p_classes.get("MatchFlow", Variant()));
	tuning_current.set_script(tuning_script);
	tick_rate_stock.set_script(tick_rate_script);
	deployables_aim_point.set_script(p_classes.get("BotDeployables", Variant()));
	ERR_FAIL_COND_MSG(bot_pilot.is_null(), "HeroBotDrive needs the BotPilot script.");

	// Enums by name, so a reordered enum still reaches the core.
	auto enum_value = [](const Ref<Script> &p_script, const char *p_enum, const char *p_key, int64_t &r_value) {
		if (p_script.is_null()) {
			return;
		}
		bool valid = false;
		const Variant values = p_script->get(StringName(p_enum), &valid);
		if (!valid || values.get_type() != Variant::DICTIONARY) {
			return;
		}
		const Variant value = Dictionary(values).get(StringName(p_key), Variant());
		if (value.get_type() == Variant::INT) {
			r_value = value;
		}
	};
	enum_value(bot_pilot, "Intent", "FIGHT", intent_fight);
	enum_value(bot_pilot, "Intent", "RETREAT", intent_retreat);
	enum_value(bot_pilot, "Intent", "CHASE", intent_chase);
	enum_value(bot_pilot, "Intent", "SEARCH", intent_search);
	enum_value(bot_pilot, "Intent", "SUPPORT", intent_support);
	enum_value(bot_pilot, "Gaze", "AHEAD", gaze_ahead);
	enum_value(bot_pilot, "Gaze", "THREAT", gaze_threat);
	enum_value(bot_pilot, "Gaze", "POINT", gaze_point);
	const Ref<Script> tactics_script = p_classes.get("BotTactics", Variant());
	enum_value(tactics_script, "Mode", "FIGHT", mode_fight);
	enum_value(tactics_script, "Mode", "RETREAT", mode_retreat);
	enum_value(tactics_script, "Mode", "SUPPORT", mode_support);
	enum_value(tactics_script, "Mode", "HOLD", mode_hold);
	const Ref<Script> personality_script = p_classes.get("BotPersonality", Variant());
	enum_value(personality_script, "CoverStyle", "GOOD", cover_good);
	enum_value(personality_script, "CoverStyle", "NONE", cover_none);
	enum_value(p_classes.get("BotRetreat", Variant()), "Mind", "LAST_STAND", mind_last_stand);
	const Ref<Script> push_script = p_classes.get("BotPush", Variant());
	enum_value(push_script, "Post", "SEAL", post_seal);
	enum_value(p_classes.get("PayloadSeal", Variant()), "SealState", "OPEN", seal_open);
	const Ref<Script> hands_script = p_classes.get("BotHands", Variant());
	enum_value(hands_script, "Phase", "IDLE", phase_idle);
	enum_value(hands_script, "Phase", "SECOND", phase_second);
	enum_value(hands_script, "Phase", "ROUTINE", phase_routine);
	const Ref<Script> skill_script = p_classes.get("Skill", Variant());
	enum_value(skill_script, "Slot", "PRIMARY", slot_primary);
	enum_value(skill_script, "Slot", "MELEE", slot_melee);
	enum_value(skill_script, "Slot", "ULTIMATE", slot_ultimate);
	action_names.clear();
	if (skill_script.is_valid()) {
		const Array names = skill_script->get(SNAME("ACTION_NAMES"));
		for (int i = 0; i < names.size(); i++) {
			action_names.push_back(names[i]);
		}
	}

	// The typed lists of BotPilot._uses(), made by the script itself.
	uses_fight = p_pilot->call(SNAME("_uses"), intent_fight);
	uses_retreat = p_pilot->call(SNAME("_uses"), intent_retreat);
	uses_chase = p_pilot->call(SNAME("_uses"), intent_chase);
	uses_search = p_pilot->call(SNAME("_uses"), intent_search);
	uses_support = p_pilot->call(SNAME("_uses"), intent_support);

	// The constants of the scripts, so a tuned constant reaches the core too.
	auto constant = [](const Ref<Script> &p_script, const char *p_name) -> Variant {
		if (p_script.is_null()) {
			return Variant();
		}
		bool valid = false;
		const Variant value = p_script->get(StringName(p_name), &valid);
		return valid ? value : Variant();
	};
	auto real = [&](const Ref<Script> &p_script, const char *p_name, double &r_value) {
		const Variant value = constant(p_script, p_name);
		if (value.get_type() == Variant::FLOAT || value.get_type() == Variant::INT) {
			r_value = value;
		}
	};
	auto integer = [&](const Ref<Script> &p_script, const char *p_name, int64_t &r_value) {
		const Variant value = constant(p_script, p_name);
		if (value.get_type() == Variant::INT) {
			r_value = value;
		}
	};
	auto vector2 = [&](const Ref<Script> &p_script, const char *p_name, Vector2 &r_value) {
		const Variant value = constant(p_script, p_name);
		if (value.get_type() == Variant::VECTOR2) {
			r_value = value;
		}
	};
	auto name = [&](const Ref<Script> &p_script, const char *p_name, StringName &r_value) {
		const Variant value = constant(p_script, p_name);
		if (value.get_type() == Variant::STRING_NAME || value.get_type() == Variant::STRING) {
			r_value = value;
		}
	};
	real(bot_pilot, "SPOT_MARGIN", k.spot_margin);
	real(bot_pilot, "LANE_PERIOD", k.lane_period);
	real(bot_pilot, "LANE_WIDTH", k.lane_width);
	real(bot_pilot, "GOAL_FIRST", k.goal_first);
	vector2(bot_pilot, "GOAL_STAY", k.goal_stay);
	integer(bot_pilot, "GOAL_TRIES", k.goal_tries);
	real(bot_pilot, "RING_SPACING", k.ring_spacing);
	real(bot_pilot, "RING_SNAP", k.ring_snap);
	real(bot_pilot, "RING_PACE", k.ring_pace);
	real(bot_pilot, "RING_NEAR", k.ring_near);
	real(bot_pilot, "RING_HOP_DEGREES", k.ring_hop_degrees);
	real(bot_pilot, "RING_SHIFT_DEGREES", k.ring_shift_degrees);
	real(bot_pilot, "HOLD_MOVE", k.hold_move);
	real(bot_pilot, "HOLD_NEAR", k.hold_near);
	real(bot_pilot, "SENSE_TO_WAIT", k.sense_to_wait);
	real(bot_pilot, "UNDER_FIRE_TIME", k.under_fire_time);
	real(bot_pilot, "SUPPORT_HEALTH", k.support_health);
	real(bot_pilot, "SUPPORT_REACH", k.support_reach);
	real(bot_pilot, "ALLY_CACHE_TIME", k.ally_cache_time);
	real(tactics_script, "READY_TIME", k.tactics_ready_time);
	real(tactics_script, "RESTART_GAP", k.tactics_restart_gap);
	real(bot_pilot, "WANDER_RADIUS", k.wander_radius);
	real(bot_pilot, "ALLY_HELP_REACH", k.ally_help_reach);
	vector2(bot_pilot, "WANDER_STAY", k.wander_stay);
	real(bot_pilot, "HUNT_LEASH", k.hunt_leash);
	real(bot_pilot, "HUNT_WAIT", k.hunt_wait);
	real(bot_pilot, "HUNT_WALK", k.hunt_walk);
	real(bot_pilot, "RETRY_THINK", k.retry_think);
	vector2(bot_pilot, "GAZE_HOLD", k.gaze_hold);
	real(bot_pilot, "GAZE_THREAT_ON_MOVE", k.gaze_threat_on_move);
	real(bot_pilot, "GAZE_SIDE", k.gaze_side);
	vector2(bot_pilot, "GAZE_SIDE_ANGLE", k.gaze_side_angle);
	real(bot_pilot, "GAZE_JITTER", k.gaze_jitter);
	real(bot_pilot, "GAZE_MOVING", k.gaze_moving);
	vector2(bot_pilot, "PEEK_TIME", k.peek_time);
	vector2(bot_pilot, "PEEK_CHECK", k.peek_check);
	real(bot_pilot, "SPOT_REACH", k.spot_reach);
	real(bot_pilot, "CHEST_Y", k.chest_y);
	real(bot_pilot, "HEAD_Y", k.head_y);
	real(bot_pilot, "LOOK_REACH", k.look_reach);
	{
		int64_t mask = k.world_mask;
		integer(bot_pilot, "WORLD_MASK", mask);
		k.world_mask = (uint32_t)mask;
	}
	real(bot_pilot, "HEAL_SEEK", k.heal_seek);
	real(bot_pilot, "HEAL_URGENT", k.heal_urgent);
	real(bot_pilot, "HEAL_REACH", k.heal_reach);
	real(bot_pilot, "HEAL_PERIOD", k.heal_period);
	real(bot_pilot, "PACK_HEALTH", k.pack_health);
	real(bot_pilot, "PACK_NEAR", k.pack_near);
	real(bot_pilot, "SMOKE_BRAVE", k.smoke_brave);
	name(bot_pilot, "INTERACT_ACTION", k.interact_action);
	real(bot_pilot, "GUN_PERIOD", k.gun_period);
	real(bot_pilot, "GUN_SLACK", k.gun_slack);
	real(bot_pilot, "GUN_SUPPORT_REACH", k.gun_support_reach);
	real(bot_pilot, "SEAL_STRAIGHT", k.seal_straight);
	real(bot_pilot, "SEAL_STRIKE", k.seal_strike);
	real(bot_pilot, "SEAL_AIM", k.seal_aim);
	real(bot_pilot, "SEAL_TAP_PERIOD", k.seal_tap_period);
	real(bot_pilot, "FORWARD_REACH_SCALE", k.forward_reach_scale);
	real(bot_pilot, "FORWARD_REACH_BAND", k.forward_reach_band);
	integer(bot_pilot, "DRIVE_EVERY", k.drive_every);
	integer(bot_pilot, "DRIVE_EVERY_IDLE", k.drive_every_idle);
	real(bot_pilot, "NOTICE_AIM_SHARE", k.notice_aim_share);
	real(bot_pilot, "HOME_AHEAD", k.home_ahead);
	real(bot_pilot, "NEAR_COUNT_AGE", k.near_count_age);
	real(bot_pilot, "NEAR_COUNT_GUESS", k.near_count_guess);
	real(bot_pilot, "CALLOUT_GUESS_TIME", k.callout_guess_time);
	real(bot_pilot, "CHASE_REACH", k.chase_reach);
	real(bot_pilot, "RETREAT_STRAFE_SCALE", k.retreat_strafe_scale);
	real(bot_pilot, "IDLE_STRAFE_SCALE", k.idle_strafe_scale);
	real(bot_pilot, "FIGHT_STAND_SCALE", k.fight_stand_scale);
	real(bot_pilot, "STAND_REACH_SCALE", k.stand_reach_scale);
	vector2(bot_pilot, "THINK_JITTER", k.think_jitter);
	real(bot_pilot, "LANE_MUZZLE", k.lane_muzzle);
	real(bot_pilot, "COVER_PEEK_SCALE", k.cover_peek_scale);
	real(bot_pilot, "COVER_HEALTH", k.cover_health);
	real(bot_pilot, "GOAL_REACH_SHARE", k.goal_reach_share);
	real(bot_pilot, "SEAL_WALK_SCALE", k.seal_walk_scale);
	real(bot_pilot, "SEAL_STRAIGHT_SCALE", k.seal_straight_scale);
	real(bot_pilot, "PING_ARRIVE_SCALE", k.ping_arrive_scale);
	real(bot_pilot, "HUNT_LEASH_COHESION", k.hunt_leash_cohesion);
	real(bot_pilot, "HUNT_AHEAD_SHARE", k.hunt_ahead_share);
	real(bot_pilot, "WANDER_ANCHOR_SCALE", k.wander_anchor_scale);
	real(bot_pilot, "WANDER_ROAM_SCALE", k.wander_roam_scale);
	integer(bot_pilot, "WANDER_TRIES", k.wander_tries);
	real(bot_pilot, "HUNT_SPREAD_SHARE", k.hunt_spread_share);
	integer(bot_pilot, "HUNT_SPREAD_TRIES", k.hunt_spread_tries);
	real(bot_pilot, "REGROUP_QUIET", k.regroup_quiet);
	real(p_classes.get("BotAim", Variant()), "RESPONSE", k.aim_response);
	real(character_script, "CAM_STAND_Y", k.cam_stand_y);
	const Ref<Script> squad_script = p_classes.get("BotSquad", Variant());
	real(squad_script, "CALLOUT_DELAY", k.callout_delay);
	real(squad_script, "CALLOUT_LIFE", k.callout_life);
	real(squad_script, "FLANK_SPREAD", k.flank_spread);
	vector2(squad_script, "TIGHT_SPREAD", k.tight_spread);
	real(push_script, "SEAL_REACH", k.seal_reach);
	real(p_classes.get("PayloadSealLook", Variant()), "CRYSTAL_MIDDLE", k.crystal_middle);
	name(p_classes.get("BotHeal", Variant()), "PACK_GROUP", k.pack_group);
}

bool HeroBotDrive::_begin(Run &r_run) {
	Run &r = r_run;
	r.pilot = ObjectDB::get_instance(pilot_id);
	if (!r.pilot) {
		return false;
	}
	// A pilot always has its body and parts until dispose(); the script would stop on a missing one.
	r.body = _node3d(pilot_body.read(r.pilot));
	r.hands = pilot_hands.object(r.pilot);
	r.legs = pilot_legs.object(r.pilot);
	r.aim = pilot_aim.object(r.pilot);
	r.tactics = pilot_tactics.object(r.pilot);
	r.goal = pilot_goal.object(r.pilot);
	ERR_FAIL_COND_V(!r.body || !r.hands || !r.legs || !r.aim || !r.tactics || !r.goal, false);
	r.mover = Object::cast_to<CharacterBody3D>(r.body);
	r.input = pilot_input.object(r.pilot);
	r.hands_core = Object::cast_to<HeroBotHands>(hands_core_field.object(r.hands));
	r.legs_core = Object::cast_to<HeroBotLegs>(legs_core_field.object(r.legs));
	r.aim_core = Object::cast_to<HeroBotAim>(aim_core_field.object(r.aim));
	r.transit = pilot_transit.object(r.pilot);
	r.squad = pilot_squad.object(r.pilot);
	r.senses = pilot_senses.object(r.pilot);
	r.situation = pilot_situation.object(r.pilot);
	r.retreat = pilot_retreat.object(r.pilot);
	r.pain = pilot_pain.object(r.pilot);
	r.difficulty = pilot_difficulty.object(r.pilot);
	r.personality = pilot_personality.object(r.pilot);
	r.plan = pilot_plan.object(r.pilot);
	r.now = HeroSkillCore::script_static(bot_pilot, SNAME("clock"));
	r.skirmish = pilot_skirmish.boolean(r.pilot);
	return true;
}

// BotTuning.current(): the loaded tuning, the same object every call once loaded.
Object *HeroBotDrive::_tuning() {
	Object *current = HeroSkillCore::script_static(tuning_script, SNAME("_current")).get_validated_object();
	if (current) {
		return current;
	}
	return tuning_current.call().get_validated_object();
}

const Array &HeroBotDrive::_uses(int64_t p_intent) const {
	if (p_intent == intent_retreat) {
		return uses_retreat;
	}
	if (p_intent == intent_chase) {
		return uses_chase;
	}
	if (p_intent == intent_search) {
		return uses_search;
	}
	if (p_intent == intent_support) {
		return uses_support;
	}
	return uses_fight;
}

const StringName &HeroBotDrive::_action_for(int64_t p_slot) const {
	static const StringName empty;
	return (p_slot >= 0 && p_slot < action_names.size()) ? action_names[p_slot] : empty;
}

// BotPilot._flat_length(): the length of a Vector2 of the offset, in real_t.
double HeroBotDrive::_flat_length(const Vector3 &p_offset) {
	return Vector2(p_offset.x, p_offset.z).length();
}

#pragma endregion

#pragma region Parts

void HeroBotDrive::_hands_maybe_reload(Run &r, bool p_engaged) {
	if (r.hands_core) {
		r.hands_core->maybe_reload(p_engaged);
	} else {
		hands_maybe_reload.call(r.hands, p_engaged);
	}
}

bool HeroBotDrive::_hands_tick_cast(Run &r, double p_delta) {
	if (r.hands_core) {
		return r.hands_core->tick_cast(p_delta);
	}
	return hands_tick_cast.call(r.hands, p_delta).booleanize();
}

void HeroBotDrive::_hands_fire(Run &r, double p_delta, bool p_on_target) {
	if (r.hands_core) {
		r.hands_core->fire(p_delta, p_on_target);
	} else {
		hands_fire.call(r.hands, p_delta, p_on_target);
	}
}

bool HeroBotDrive::_hands_try_cast(Run &r, const Array &p_uses, double p_delta) {
	if (r.hands_core) {
		return r.hands_core->try_cast(p_uses, p_delta);
	}
	return hands_try_cast.call(r.hands, p_uses, p_delta).booleanize();
}

// BotHands.lets_fire().
bool HeroBotDrive::_hands_lets_fire(Run &r) {
	if (hands_phase.integer(r.hands) != phase_second) {
		return false;
	}
	Object *entry = hands_entry.object(r.hands);
	return entry && entry_fights_while_open.boolean(entry);
}

// BotHands.holds_legs(): the running routine judges.
bool HeroBotDrive::_hands_holds_legs(Run &r) {
	if (hands_phase.integer(r.hands) != phase_routine) {
		return false;
	}
	Object *routine = hands_routine.object(r.hands);
	return routine && routine_holds_legs.call(routine).booleanize();
}

bool HeroBotDrive::_legs_go_to(Run &r, const Vector3 &p_point, double p_delta, double p_arrive) {
	if (r.legs_core) {
		return r.legs_core->go_to(p_point, p_delta, p_arrive);
	}
	return legs_go_to.call(r.legs, p_point, p_delta, p_arrive).booleanize();
}

bool HeroBotDrive::_legs_go_straight(Run &r, const Vector3 &p_point, double p_delta, double p_arrive) {
	if (r.legs_core) {
		return r.legs_core->go_straight(p_point, p_delta, p_arrive);
	}
	return legs_go_straight.call(r.legs, p_point, p_delta, p_arrive).booleanize();
}

void HeroBotDrive::_legs_strafe(Run &r, double p_delta, const Vector3 &p_spot, const Vector3 &p_threat, double p_amount) {
	if (r.legs_core) {
		r.legs_core->strafe(p_delta, p_spot, p_threat, p_amount);
	} else {
		legs_strafe.call(r.legs, p_delta, p_spot, p_threat, p_amount);
	}
}

void HeroBotDrive::_legs_stop(Run &r) {
	if (r.legs_core) {
		r.legs_core->stop();
	} else {
		legs_stop.call(r.legs);
	}
}

bool HeroBotDrive::_legs_avoids(Run &r, const Vector3 &p_point) {
	if (r.legs_core) {
		return r.legs_core->avoids(p_point);
	}
	return legs_avoids.call(r.legs, p_point).booleanize();
}

Vector3 HeroBotDrive::_legs_leap_way(Run &r) {
	if (r.legs_core) {
		return r.legs_core->leap_way();
	}
	return legs_leap_way.call(r.legs);
}

bool HeroBotDrive::_legs_needs_every_frame(Run &r) {
	if (r.legs_core) {
		return r.legs_core->needs_every_frame();
	}
	return legs_needs_every_frame.call(r.legs).booleanize();
}

Vector3 HeroBotDrive::_legs_heading(Run &r, const Vector3 &p_goal) {
	if (r.legs_core) {
		return r.legs_core->heading(p_goal);
	}
	return legs_heading.call(r.legs, p_goal);
}

bool HeroBotDrive::_legs_escaping(Run &r) {
	if (r.legs_core) {
		return r.legs_core->escaping();
	}
	return legs_escaping.call(r.legs).booleanize();
}

bool HeroBotDrive::_legs_wiggling(Run &r) {
	if (r.legs_core) {
		return r.legs_core->wiggling();
	}
	return legs_wiggling.call(r.legs).booleanize();
}

// legs.given_up: the getter answers from the core when the legs have one.
bool HeroBotDrive::_legs_given_up(Run &r) {
	if (r.legs_core) {
		return r.legs_core->get_given_up();
	}
	return legs_given_up.boolean(r.legs);
}

// legs.given_up = value, through the setter, which also sets the core.
void HeroBotDrive::_legs_set_given_up(Run &r, bool p_value) {
	legs_given_up.write(r.legs, p_value);
}

// aim.look(point, delta, BotAim.RESPONSE).
double HeroBotDrive::_aim_look(Run &r, const Vector3 &p_point, double p_delta) {
	if (r.aim_core) {
		return r.aim_core->look(p_point, p_delta, k.aim_response);
	}
	return aim_look.call(r.aim, p_point, p_delta, k.aim_response);
}

Vector3 HeroBotDrive::_aim_forward(Run &r) {
	if (r.aim_core) {
		return r.aim_core->forward();
	}
	return aim_forward.call(r.aim);
}

bool HeroBotDrive::_aim_on_wanted(Run &r, double p_slop) {
	if (r.aim_core) {
		return r.aim_core->on_wanted(p_slop);
	}
	return aim_on_wanted.call(r.aim, p_slop).booleanize();
}

// input.hold(action, down): HeroInput.hold() on its dictionaries; any other pad runs its own.
void HeroBotDrive::_input_hold(Run &r, const StringName &p_action, bool p_down) {
	Object *input = r.input;
	if (!input) {
		return;
	}
	if (!_runs_exactly(input, hero_input_script)) {
		input_hold_call.call(input, p_action, p_down);
		return;
	}
	Dictionary held = input_held.read(input);
	held.set(p_action, p_down);
	if (!p_down) {
		Dictionary taps = input_taps.read(input);
		taps.erase(p_action);
	}
}

// input.tap(action): HeroInput.tap().
void HeroBotDrive::_input_tap(Run &r, const StringName &p_action) {
	Object *input = r.input;
	if (!input) {
		return;
	}
	if (!_runs_exactly(input, hero_input_script)) {
		input_tap_call.call(input, p_action);
		return;
	}
	Dictionary held = input_held.read(input);
	held.set(p_action, true);
	Dictionary taps = input_taps.read(input);
	taps.set(p_action, true);
}

#pragma endregion

#pragma region Queries

// BotPilot.eye(). Read each time: a turn of the aim may move the eye.
Vector3 HeroBotDrive::_eye(Run &r) {
	const Callable source = pilot_eye_source.read(r.pilot);
	if (source.is_valid()) {
		return source.call();
	}
	return r.body->get_global_position() + UP * _scaled(r.body, k.cam_stand_y);
}

// BotPilot._scaled(): hero_scale() returns _body_scale.
double HeroBotDrive::_scaled(const Object *p_node, double p_height) {
	if (!is_character.test(p_node)) {
		return p_height;
	}
	return p_height * hero_body_scale.real(p_node);
}

Vector3 HeroBotDrive::_chest_of(Node3D *p_node) {
	return p_node->get_global_position() + UP * _scaled(p_node, k.chest_y);
}

bool HeroBotDrive::_allows(Run &r, const Vector3 &p_point, double p_margin) {
	const Callable area = pilot_area.read(r.pilot);
	if (!area.is_valid()) {
		return true;
	}
	return area.call(p_point, p_margin).booleanize();
}

// BotDoors.planted(tree): read once per physics frame; once read this frame, the list it returns is _doors.
Array HeroBotDrive::_planted_doors(Run &r) {
	if (doors_script.is_null()) {
		return Array();
	}
	const int64_t frame = (int64_t)Engine::get_singleton()->get_physics_frames();
	if ((int64_t)HeroSkillCore::script_static(doors_script, SNAME("_frame")) == frame) {
		return HeroSkillCore::script_static(doors_script, SNAME("_doors"));
	}
	return doors_planted.call(r.body->get_tree());
}

// BotPilot.clear_line(). ReturnSigilFog.conceals_view() answers false at once while no cloud lives.
bool HeroBotDrive::_clear_line(Run &r, const Vector3 &p_from, const Vector3 &p_to) {
	if (fog_script.is_valid() && (int64_t)HeroSkillCore::script_static(fog_script, SNAME("_fog_users")) > 0) {
		if (fog_script->call(SNAME("conceals_view"), r.body, p_from, p_to).booleanize()) {
			return false;
		}
	}
	// BotDoors.hides(tree, from, to) with no door to skip.
	const Array doors = _planted_doors(r);
	for (int i = 0; i < doors.size(); i++) {
		Object *door = doors[i].get_validated_object();
		if (door && door_blocks_line.call(door, p_from, p_to).booleanize()) {
			return false;
		}
	}
	Ref<World3D> world = r.body->get_world_3d();
	PhysicsDirectSpaceState3D *space = world.is_valid() ? world->get_direct_space_state() : nullptr;
	ERR_FAIL_NULL_V(space, true);
	PhysicsServer3DTypes::RayParameters params;
	params.from = p_from;
	params.to = p_to;
	params.collision_mask = k.world_mask;
	PhysicsServer3DTypes::RayResult result;
	return !space->intersect_ray(params, result);
}

bool HeroBotDrive::_has_target(Run &r) {
	if (r.skirmish) {
		Object *target = pilot_target.object(r.pilot);
		return target && _valid(contact_node.read(target));
	}
	return _valid(pilot_host_target.read(r.pilot));
}

Node3D *HeroBotDrive::_target_node(Run &r) {
	if (r.skirmish) {
		return _has_target(r) ? _node3d(contact_node.read(pilot_target.object(r.pilot))) : nullptr;
	}
	return _node3d(pilot_host_target.read(r.pilot));
}

// BotPilot.target_visible(). A bot outside Skirmish asks its own sight test.
bool HeroBotDrive::_target_visible(Run &r) {
	if (!_has_target(r)) {
		return false;
	}
	if (r.skirmish) {
		return contact_visible.boolean(pilot_target.object(r.pilot));
	}
	return pilot_sees.call(r.pilot, pilot_host_target.read(r.pilot)).booleanize();
}

bool HeroBotDrive::_can_fire(Run &r) {
	if (!r.skirmish) {
		return true;
	}
	if (!_has_target(r)) {
		return false;
	}
	Object *target = pilot_target.object(r.pilot);
	return contact_visible.boolean(target) && r.now >= contact_react_at.real(target);
}

// BotContact.guess().
Vector3 HeroBotDrive::_guess(Object *p_contact, double p_now, double p_reach) {
	const double ahead = VU::clampf(p_now - contact_seen_at.real(p_contact), 0.0, p_reach);
	const Vector3 velocity = contact_velocity.vector3(p_contact);
	return contact_position.vector3(p_contact) + Vector3(velocity.x, 0.0, velocity.z) * ahead;
}

Vector3 HeroBotDrive::_target_feet(Run &r) {
	if (!_has_target(r)) {
		return r.body->get_global_position();
	}
	if (r.skirmish) {
		Object *target = pilot_target.object(r.pilot);
		if (!contact_visible.boolean(target)) {
			return _guess(target, r.now, 1.0);
		}
	}
	return _target_node(r)->get_global_position();
}

double HeroBotDrive::_target_distance(Run &r) {
	if (!_has_target(r)) {
		return Math::INF;
	}
	return r.body->get_global_position().distance_to(_target_feet(r));
}

Vector3 HeroBotDrive::_target_point(Run &r, bool p_head) {
	Node3D *node = _target_node(r);
	if (!node) {
		const Vector3 eye = _eye(r);
		return eye + _aim_forward(r) * k.look_reach;
	}
	if (r.skirmish && contact_deployable.boolean(pilot_target.object(r.pilot))) {
		return deployables_aim_point.call(Variant(node));
	}
	const Vector3 feet = _target_feet(r);
	const double height = _scaled(node, p_head ? k.head_y : k.chest_y);
	return feet + UP * height;
}

// BotPilot.track_target().
double HeroBotDrive::_track_target(Run &r, double p_delta, double p_lead_speed, bool p_use_head) {
	Node3D *node = _target_node(r);
	if (!node) {
		return 180.0;
	}
	if (r.skirmish) {
		Object *target = pilot_target.object(r.pilot);
		if (!contact_visible.boolean(target)) {
			return _aim_look(r, _target_point(r, false), p_delta);
		}
		if (r.now < VU::lerpf(contact_noticed_at.real(target), contact_react_at.real(target), k.notice_aim_share)) {
			return 180.0;
		}
	}

	Vector3 point = _target_point(r, p_use_head);
	bool head = p_use_head;
	if (p_use_head && !_clear_line(r, _eye(r), point)) {
		point = _target_point(r, false);
		head = false;
	}
	aim_on_head.write(r.aim, head);

	Vector3 velocity;
	CharacterBody3D *mover = Object::cast_to<CharacterBody3D>(node);
	if (mover) {
		velocity = mover->get_velocity();
	}

	double miss = 0.0;
	if (r.aim_core) {
		// BotAim.track() hands its own on_head and error_override to the core.
		miss = r.aim_core->track((int64_t)node->get_instance_id(), point, velocity, p_lead_speed, p_delta, r.now,
				aim_on_head.boolean(r.aim), aim_error_override.real(r.aim));
	} else {
		miss = aim_track.call(r.aim, Variant(node), point, velocity, p_lead_speed, p_delta);
	}
	return VU::rad_to_deg(VU::atan2(miss, VU::maxf(_eye(r).distance_to(point), 0.5)));
}

// BotSquad.enemy_center().
Vector3 HeroBotDrive::_enemy_center(Object *p_squad) {
	Vector3 sum;
	int64_t count = 0;
	const Array values = Dictionary(squad_calls.read(p_squad)).values();
	for (int i = 0; i < values.size(); i++) {
		sum += contact_position.vector3(values[i].get_validated_object());
		count += 1;
	}
	if (count == 0) {
		return VECTOR3_INF;
	}
	return sum / (double)count;
}

// BotSquad.heard().
Array HeroBotDrive::_squad_heard(Run &r) {
	Array found;
	const Array values = Dictionary(squad_calls.read(r.squad)).values();
	for (int i = 0; i < values.size(); i++) {
		Object *callout = values[i].get_validated_object();
		const double age = r.now - contact_seen_at.real(callout);
		if (age >= k.callout_delay && age <= k.callout_life) {
			found.push_back(values[i]);
		}
	}
	return found;
}

// BotSquad.spread_for(self).
double HeroBotDrive::_spread_for(Run &r) {
	if (squad_flanker.object(r.squad) == r.pilot) {
		return k.flank_spread;
	}
	const Dictionary spread = squad_spread.read(r.squad);
	return (double)spread.get(Variant(r.pilot), (double)k.tight_spread.y);
}

Vector3 HeroBotDrive::_squad_anchor(Run &r) {
	return squad_anchor.call(r.squad, Variant(r.pilot));
}

// BotPilot.threat_point().
Vector3 HeroBotDrive::_threat_point(Run &r) {
	if (_has_target(r)) {
		return _target_feet(r);
	}
	if (r.squad) {
		const Vector3 center = _enemy_center(r.squad);
		if (center != VECTOR3_INF) {
			return center;
		}
		const Vector3 hunt = pilot_roams.boolean(r.pilot) ? (Vector3)squad_hunt_spot.call(r.squad, Variant(r.pilot)) : VECTOR3_INF;
		if (hunt != VECTOR3_INF) {
			return hunt;
		}
	}
	const double home_yaw = pilot_home_yaw.real(r.pilot);
	const Vector3 forward(-Math::sin(home_yaw), 0.0, -Math::cos(home_yaw));
	return pilot_home.vector3(r.pilot) + forward * k.home_ahead;
}

// BotPilot.enemies_near(): the contacts of BotSenses.recent(NEAR_COUNT_AGE), guessed ahead.
int64_t HeroBotDrive::_enemies_near(Run &r, const Vector3 &p_point, double p_radius) {
	ERR_FAIL_NULL_V(r.senses, 0);
	int64_t count = 0;
	const Array values = Dictionary(senses_contacts.read(r.senses)).values();
	for (int i = 0; i < values.size(); i++) {
		Object *contact = values[i].get_validated_object();
		if (!contact_visible.boolean(contact) && !(r.now - contact_seen_at.real(contact) <= k.near_count_age)) {
			continue;
		}
		if ((double)_guess(contact, r.now, k.near_count_guess).distance_to(p_point) <= p_radius) {
			count += 1;
		}
	}
	return count;
}

// BotSenses.recent(seconds).is_empty().
bool HeroBotDrive::_recent_empty(Run &r, double p_seconds) {
	ERR_FAIL_NULL_V(r.senses, true);
	const Array values = Dictionary(senses_contacts.read(r.senses)).values();
	for (int i = 0; i < values.size(); i++) {
		Object *contact = values[i].get_validated_object();
		if (contact_visible.boolean(contact) || r.now - contact_seen_at.real(contact) <= p_seconds) {
			return false;
		}
	}
	return true;
}

// BotPilot.under_fire(): not body.recent_hits(window).is_empty(), read off Character._recent_hits.
bool HeroBotDrive::_under_fire(Run &r) {
	const int64_t window = (int64_t)(k.under_fire_time * 1000.0);
	if (!o_recent_hits.is_base(r.body, character_gd)) {
		return !Dictionary(hero_recent_hits_call.call(r.body, window)).is_empty();
	}
	const int64_t now = (int64_t)Time::get_singleton()->get_ticks_msec();
	const Dictionary hits = hero_recent_hits.read(r.body);
	const Array stamps = hits.values();
	for (int i = 0; i < stamps.size(); i++) {
		const int64_t stamp = stamps[i];
		if (now - stamp <= window) {
			return true;
		}
	}
	return false;
}

// Character.health_fraction(): the body core's answer when the class keeps Character's own.
double HeroBotDrive::_health_fraction(Object *p_character) {
	if (o_health_fraction.is_base(p_character, character_gd)) {
		HeroBodyCore *core = Object::cast_to<HeroBodyCore>(hero_body_core.object(p_character));
		if (core) {
			return core->health_fraction();
		}
	}
	return hero_health_fraction.call(p_character);
}

bool HeroBotDrive::_walk_blocked(Run &r, const Vector3 &p_point) {
	return pilot_walk_blocked.call(r.pilot, p_point).booleanize();
}

// BotObjective.holds().
bool HeroBotDrive::_goal_holds(Run &r, const Vector3 &p_point) {
	const Vector3 spot = goal_spot.vector3(r.goal);
	if (spot == VECTOR3_INF) {
		return false;
	}
	return (double)_flat((double)p_point.x - (double)spot.x, (double)p_point.z - (double)spot.z).length() <= goal_reach.real(r.goal);
}

bool HeroBotDrive::_is_setup() {
	return flow_is_setup.call().booleanize();
}

// LevelNav.nearest(world, point).
Vector3 HeroBotDrive::_nearest(Run &r, const Vector3 &p_point) {
	Ref<World3D> world = r.body->get_world_3d();
	ERR_FAIL_COND_V(world.is_null(), Vector3());
	return NavigationServer3D::get_singleton()->map_get_closest_point(world->get_navigation_map(), p_point);
}

Object *HeroBotDrive::_skill_at(Run &r, int64_t p_slot) {
	Object *loadout = hero_skill_loadout.object(r.body);
	if (!loadout) {
		return nullptr;
	}
	const Array skills = loadout_skills.read(loadout);
	if (p_slot < 0 || p_slot >= skills.size()) {
		return nullptr;
	}
	return skills[p_slot].get_validated_object();
}

// BotPilot._ult_running().
bool HeroBotDrive::_ult_running(Run &r) {
	if (!hero_skill_loadout.object(r.body)) {
		return false;
	}
	Object *ult = _skill_at(r, slot_ultimate);
	if (!ult) {
		return false;
	}
	// The hands answer the skill queries natively while the loadout runs on its core.
	if (r.hands_core) {
		return r.hands_core->skill_in_use(r.body, ult);
	}
	return skill_is_in_use.call(ult).booleanize();
}

// BotPilot.fight_range() with BotSkillPlan.fight_range().
Vector2 HeroBotDrive::_fight_range(Run &r) {
	const Vector2 ult_range = plan_ult_range.read(r.plan);
	if (ult_range.y > 0.0 && _ult_running(r)) {
		return ult_range;
	}
	const Vector2 preferred = plan_preferred_range.read(r.plan);
	if (preferred.y > 0.0) {
		return preferred;
	}
	const double reach = plan_primary_max_range.real(r.plan);
	return Vector2(reach * 0.35, reach * 0.8);
}

// BotPilot._alt_gun().
bool HeroBotDrive::_alt_gun(Run &r) {
	Object *loadout = hero_skill_loadout.object(r.body);
	return loadout && loadout_gun.integer(loadout) != 0;
}

double HeroBotDrive::_primary_reach(Run &r) {
	const double ult_primary = plan_ult_primary_range.real(r.plan);
	if (ult_primary > 0.0 && _ult_running(r)) {
		return ult_primary;
	}
	if (_alt_gun(r)) {
		const double alt = plan_alt_primary_range.real(r.plan);
		if (alt > 0.0) {
			return alt;
		}
	}
	return plan_primary_max_range.real(r.plan);
}

double HeroBotDrive::_primary_lead(Run &r) {
	return _alt_gun(r) ? plan_alt_lead_speed.real(r.plan) : plan_primary_lead_speed.real(r.plan);
}

// BotPilot.sniper_lane().
Vector3 HeroBotDrive::_sniper_lane(Run &r) {
	if (!pilot_glint_wary.boolean(r.pilot) || r.now >= pilot_glint_until.real(r.pilot)) {
		return VECTOR3_INF;
	}
	Object *sniper = pilot_glint_sniper.object(r.pilot);
	if (!sniper || hero_is_dead.boolean(sniper)) {
		return VECTOR3_INF;
	}
	return pilot_glint_lens.vector3(r.pilot);
}

// BotPilot.helping().
bool HeroBotDrive::_helping(Run &r) {
	Object *help = pilot_help.object(r.pilot);
	return help && !hero_is_dead.boolean(help) && r.now < pilot_help_until.real(r.pilot);
}

#pragma endregion

#pragma region Drive

void HeroBotDrive::drive(double p_delta) {
	Run r;
	if (!_begin(r)) {
		return;
	}
	const double owed = pilot_drive_owed.real(r.pilot) + p_delta;
	pilot_drive_owed.write(r.pilot, owed);
	if (!_drive_due(r)) {
		return;
	}
	_run_intent(r, owed);
	pilot_drive_owed.write(r.pilot, 0.0);
}

void HeroBotDrive::run_intent(double p_delta) {
	Run r;
	if (!_begin(r)) {
		return;
	}
	_run_intent(r, p_delta);
}

double HeroBotDrive::track_target(double p_delta, double p_lead_speed, bool p_use_head) {
	Run r;
	if (!_begin(r)) {
		return 180.0;
	}
	return _track_target(r, p_delta, p_lead_speed, p_use_head);
}

// BotPilot._drive_due().
bool HeroBotDrive::_drive_due(Run &r) {
	if (_legs_needs_every_frame(r)) {
		return true;
	}
	const int64_t rate = Engine::get_singleton()->get_physics_ticks_per_second();
	// BotTickRate.stock_rate() reads the project rate once.
	int64_t stock = HeroSkillCore::script_static(tick_rate_script, SNAME("_stock"));
	if (stock <= 0) {
		stock = tick_rate_stock.call();
	}
	const bool full = pilot_full_detail.boolean(r.pilot);
	const int64_t frame = (int64_t)Engine::get_singleton()->get_physics_frames() +
			(full ? pilot_drive_phase.integer(r.pilot) : pilot_idle_phase.integer(r.pilot));
	const int64_t span = (full ? k.drive_every : k.drive_every_idle) * rate;
	ERR_FAIL_COND_V(span == 0, true);
	return (frame * stock) / span != ((frame - 1) * stock) / span;
}

// BotPilot._run_intent().
void HeroBotDrive::_run_intent(Run &r, double p_delta) {
	pilot_think_left.write(r.pilot, pilot_think_left.real(r.pilot) - p_delta);
	_hands_maybe_reload(r, _target_visible(r));
	_tick_heal(r, p_delta);
	_tick_coin(r, p_delta);
	_tick_gun(r, p_delta);
	if (_break_seal(r, p_delta)) {
		return;
	}
	if (_transit_claim(r, p_delta)) {
		return;
	}

	const int64_t intent = pilot_intent.integer(r.pilot);
	if (intent == intent_fight) {
		_fight(r, p_delta);
	} else if (intent == intent_retreat) {
		_retreat(r, p_delta);
	} else if (intent == intent_chase) {
		_chase(r, p_delta);
	} else if (intent == intent_search) {
		_search(r, p_delta);
	} else if (intent == intent_support) {
		_support(r, p_delta);
	}
}

// BotTransit.claim(): the quiet case natively, anything else in the script.
bool HeroBotDrive::_transit_claim(Run &r, double p_delta) {
	Object *transit = r.transit;
	if (!transit) {
		// The script would stop here; a pilot has its transit until dispose().
		return false;
	}
	// BotTransit.claim() while no leg is due for a refresh and no piece is listed: it only counts the refresh
	// down. With a leg it then returns at `_list.is_empty()`; without one _forget() changes nothing when the
	// pieces it clears are clear already.
	const bool alive = !hero_is_dead.boolean(r.body);
	if (alive) {
		const double left = transit_refresh_left.real(transit) - p_delta;
		if (left > 0.0) {
			const Variant *list = transit_list.slot(transit);
			const bool listed = list ? !Array(*list).is_empty() : !Array(transit_list.read(transit)).is_empty();
			bool quiet = false;
			if (!listed) {
				// A freed leg is not null: the script's _forget() would then set it to null, so it runs.
				quiet = transit_leg.object(transit) != nullptr ||
						(transit_leg.read(transit).is_null() && transit_target.read(transit).is_null() &&
								!transit_plate_mode.boolean(transit) && transit_waiting_at.read(transit).is_null());
			}
			if (quiet) {
				transit_refresh_left.write(transit, left);
				return false;
			}
		}
	}
	return transit_claim.call(transit, p_delta).booleanize();
}

// BotPilot._fight().
void HeroBotDrive::_fight(Run &r, double p_delta) {
	if (_goal_over_fight(r)) {
		_go_objective(r, p_delta);
		return;
	}

	const Vector3 threat = _threat_point(r);
	_rethink(r, mode_fight, threat);
	_tick_peek(r, p_delta);
	Vector3 stand = _stand_spot(r);
	// A coin of an allied Aurin a step away is worth the step, fight or not.
	Object *coin = pilot_coin.object(r.pilot);
	if (coin && coin_worth_detour.call(coin, Variant(r.body), true).booleanize()) {
		stand = coin_spot.call(coin);
	}
	pilot_travel_goal.write(r.pilot, stand);
	_move(r, p_delta, stand, threat);
	_work_hands(r, p_delta, threat);
}

bool HeroBotDrive::_goal_over_fight(Run &r) {
	if (goal_spot.vector3(r.goal) == VECTOR3_INF || goal_paused.boolean(r.goal) || goal_urgency.real(r.goal) < k.goal_first) {
		return false;
	}
	if (_target_visible(r)) {
		return false;
	}
	if (_has_target(r) && _target_distance(r) <= (double)_fight_range(r).y) {
		return false;
	}
	return !_goal_holds(r, r.body->get_global_position());
}

// BotPilot._retreat().
void HeroBotDrive::_retreat(Run &r, double p_delta) {
	const Vector3 threat = _threat_point(r);
	_rethink(r, mode_retreat, threat);
	Object *spot = tactics_spot.object(r.tactics);
	Vector3 stand = spot ? spot_position.vector3(spot) : r.body->get_global_position();
	const Dictionary heal = pilot_heal.read(r.pilot);
	if (!heal.is_empty()) {
		stand = heal[String("position")];
	}
	pilot_travel_goal.write(r.pilot, stand);
	if (!_holds_still(r) && _legs_go_to(r, stand, p_delta, k.spot_reach)) {
		_legs_strafe(r, p_delta, stand, threat, difficulty_strafe.real(r.difficulty) * k.retreat_strafe_scale);
	}
	_work_hands(r, p_delta, threat);
}

// BotPilot._chase().
void HeroBotDrive::_chase(Run &r, double p_delta) {
	const Vector3 chase_spot = _target_feet(r);
	pilot_travel_goal.write(r.pilot, chase_spot);
	const bool close = _target_visible(r) && _target_distance(r) <= (double)_fight_range(r).x;
	// BotPilot.in_enemy_smoke() answers false at once while no cloud lives.
	bool wary = false;
	if (personality_aggression.real(r.personality) < k.smoke_brave) {
		const bool clouds = fog_script.is_valid() && (int64_t)HeroSkillCore::script_static(fog_script, SNAME("_fog_users")) > 0;
		wary = clouds && pilot_in_enemy_smoke.call(r.pilot, chase_spot).booleanize();
	}
	if (_holds_still(r) || wary) {
		_legs_stop(r);
	} else if (close) {
		_legs_strafe(r, p_delta, r.body->get_global_position(), chase_spot, difficulty_strafe.real(r.difficulty));
	} else {
		_legs_go_to(r, chase_spot, p_delta, k.chase_reach);
	}
	_work_hands(r, p_delta, chase_spot);
}

// BotPilot._search().
void HeroBotDrive::_search(Run &r, double p_delta) {
	pilot_hunting.write(r.pilot, false);
	if (_wants_heal(r)) {
		_go_heal(r, p_delta);
		return;
	}
	if (_wants_coin(r)) {
		_go_coin(r, p_delta);
		return;
	}
	if (_regroups(r)) {
		_hold_rally(r, p_delta);
		return;
	}
	if (_helping(r)) {
		_go_help(r, p_delta);
		return;
	}

	const Vector3 lead = _search_lead(r);
	const bool wants_goal = goal_urgency.real(r.goal) >= k.goal_first || lead == VECTOR3_INF || goal_paused.boolean(r.goal);
	if (goal_spot.vector3(r.goal) != VECTOR3_INF && wants_goal) {
		_go_objective(r, p_delta);
		return;
	}

	if (lead != VECTOR3_INF) {
		_rethink(r, mode_fight, lead);
		Object *spot = tactics_spot.object(r.tactics);
		const Vector3 stand = spot ? spot_position.vector3(spot) : lead;
		pilot_travel_goal.write(r.pilot, stand);
		if (_holds_still(r)) {
			_legs_stop(r);
		} else if (_waits_for_team(r, p_delta, lead)) {
			_hold_for_squad(r, p_delta);
		} else {
			_legs_go_to(r, stand, p_delta, k.spot_reach);
		}
		_work_hands(r, p_delta, lead);
		return;
	}

	const Vector3 pinged = _pinged_spot(r);
	if (pinged != VECTOR3_INF) {
		_go_hunt(r, p_delta, pinged);
		return;
	}

	const Vector3 hunt = _hunt_spot(r);
	if (hunt != VECTOR3_INF) {
		_go_hunt(r, p_delta, hunt);
		return;
	}

	const Vector3 wander_spot = _wander_goal(r, p_delta);
	pilot_travel_goal.write(r.pilot, wander_spot);
	if (!_holds_still(r)) {
		_legs_go_to(r, wander_spot, p_delta, k.spot_reach);
	}
	if (_hands_busy(r)) {
		_hands_tick_cast(r, p_delta);
		return;
	}
	_hands_fire(r, p_delta, false);
	_hands_try_cast(r, uses_search, p_delta);
	_look_around(r, p_delta, _threat_point(r));
}

// BotPilot._support().
void HeroBotDrive::_support(Run &r, double p_delta) {
	const Vector3 threat = _threat_point(r);
	Object *ally = _support_ally(r);
	if (pilot_think_left.real(r.pilot) <= 0.0 || !tactics_spot.object(r.tactics)) {
		const double period = difficulty_think_period.real(r.difficulty);
		pilot_think_left.write(r.pilot, period * VU::randf_range(k.think_jitter.x, k.think_jitter.y));
		_choose(r, mode_support, threat, ally);
		_set_think_after_choose(r);
	}

	Object *spot = tactics_spot.object(r.tactics);
	const Vector3 stand = spot ? spot_position.vector3(spot) : r.body->get_global_position();
	pilot_travel_goal.write(r.pilot, stand);
	_move(r, p_delta, stand, threat);
	_work_hands(r, p_delta, threat);
}

// BotPilot._support_ally().
Object *HeroBotDrive::_support_ally(Run &r) {
	if (r.squad) {
		Object *tuning = _tuning();
		const double reach = tuning_support_call_reach.real(tuning);
		Object *best = nullptr;
		double best_gap = reach;
		const Array callers = squad_callers.call(r.squad, Variant(r.pilot));
		for (int i = 0; i < callers.size(); i++) {
			Node3D *ally = _node3d(callers[i]);
			if (!ally) {
				continue;
			}
			if (_health_fraction(ally) >= k.support_health) {
				continue;
			}
			const double gap = r.body->get_global_position().distance_to(ally->get_global_position());
			if (gap < best_gap && _allows(r, ally->get_global_position(), 0.0)) {
				best_gap = gap;
				best = ally;
			}
		}
		if (best) {
			return best;
		}
	}
	return _hurt_ally(r, 0.0, k.support_reach, k.support_health, false).get_validated_object();
}

// BotPilot.hurt_ally(): a fresh answer of _ally_cache here; on a miss the script runs whole (its cache read
// misses the same way, with no side effect) and searches and fills the cache.
Variant HeroBotDrive::_hurt_ally(Run &r, double p_min_reach, double p_max_reach, double p_below, bool p_sight) {
	const Dictionary cache = pilot_ally_cache.read(r.pilot);
	const Variant cached = cache.get(Vector4((real_t)p_min_reach, (real_t)p_max_reach, (real_t)p_below, p_sight ? 1.0f : 0.0f), Variant());
	if (cached.get_type() == Variant::ARRAY) {
		const Array row = cached;
		if (r.now - (double)row[0] < k.ally_cache_time) {
			const Variant held = row[1];
			if (held.get_type() == Variant::NIL) {
				return Variant();
			}
			Object *ally = held.get_validated_object();
			if (ally && !hero_is_dead.boolean(ally)) {
				return held;
			}
		}
	}
	return pilot_hurt_ally.call(r.pilot, p_min_reach, p_max_reach, p_below, p_sight);
}

// The think timer after tactics.choose(): a pick spread over frames counts its wait against the timer.
void HeroBotDrive::_set_think_after_choose(Run &r) {
	if (tactics_deferred.boolean(r.tactics)) {
		pilot_think_left.write(r.pilot, k.retry_think);
	} else {
		const double left = pilot_think_left.real(r.pilot) - tactics_waited.real(r.tactics);
		pilot_think_left.write(r.pilot, VU::maxf(left, k.retry_think));
	}
}

// BotPilot._rethink().
void HeroBotDrive::_rethink(Run &r, int64_t p_mode, const Vector3 &p_threat) {
	if (pilot_think_left.real(r.pilot) > 0.0 && tactics_spot.object(r.tactics) && !_legs_given_up(r)) {
		return;
	}
	const double period = difficulty_think_period.real(r.difficulty);
	pilot_think_left.write(r.pilot, period * VU::randf_range(k.think_jitter.x, k.think_jitter.y));
	_legs_set_given_up(r, false);
	_choose(r, p_mode, p_threat, nullptr);
	_set_think_after_choose(r);
}

// BotTactics.choose(): its own steps here, the pick start (_begin) in the script and the pick work on the
// tactics core (or its script). The pilot reads the answer off spot, deferred and waited.
void HeroBotDrive::_choose(Run &r, int64_t p_mode, const Vector3 &p_threat, Object *p_ally) {
	Object *tactics = r.tactics;
	Object *ready = tactics_ready.object(tactics);
	if (ready && (pick_mode.integer(ready) != p_mode || r.now - pick_finished_at.real(ready) > k.tactics_ready_time)) {
		tactics_ready.write(tactics, Variant());
		ready = nullptr;
	}

	if (!ready) {
		Object *job = tactics_job.object(tactics);
		// _fits(): same mode and ally, and the threat within RESTART_GAP of the job's.
		if (job && (pick_mode.integer(job) != p_mode || pick_ally.object(job) != p_ally ||
						   !((double)pick_threat.vector3(job).distance_to(p_threat) <= k.tactics_restart_gap))) {
			tactics_job.write(tactics, Variant());
			job = nullptr;
		}
		if (!job) {
			tactics_job.write(tactics, tactics_begin.call(tactics, p_mode, p_threat, _held(p_ally)));
		}
		HeroBotTactics *core = Object::cast_to<HeroBotTactics>(tactics_core_field.object(tactics));
		if (core) {
			core->work();
		} else {
			tactics_work.call(tactics);
		}
		ready = tactics_ready.object(tactics);
	}

	const bool deferred = ready == nullptr;
	tactics_deferred.write(tactics, deferred);
	if (deferred) {
		return;
	}
	tactics_waited.write(tactics, r.now - pick_started_at.real(ready));
	tactics_ready.write(tactics, Variant());
}

// BotPilot._move().
void HeroBotDrive::_move(Run &r, double p_delta, const Vector3 &p_stand, const Vector3 &p_threat) {
	if (_holds_still(r)) {
		_legs_stop(r);
		return;
	}
	const bool forward_only = plan_forward_only.boolean(r.plan);
	if (forward_only && !_looks_ahead(r)) {
		_legs_strafe(r, p_delta, p_stand, p_threat, difficulty_strafe.real(r.difficulty));
		return;
	}
	const Vector3 at = r.body->get_global_position();
	const double gap = _flat((double)p_stand.x - (double)at.x, (double)p_stand.z - (double)at.z).length();
	if (gap > k.spot_reach) {
		_legs_go_to(r, p_stand, p_delta, k.spot_reach * k.fight_stand_scale);
		return;
	}
	if (forward_only) {
		_legs_stop(r);
		return;
	}
	const double strafe = difficulty_strafe.real(r.difficulty);
	const double busy = _target_visible(r) ? strafe : strafe * k.idle_strafe_scale;
	_legs_strafe(r, p_delta, p_stand, p_threat, busy);
}

// BotPilot._work_hands().
void HeroBotDrive::_work_hands(Run &r, double p_delta, const Vector3 &p_threat) {
	const bool casting = _hands_busy(r);
	if (casting) {
		_hands_tick_cast(r, p_delta);
	}
	if (casting && !_hands_lets_fire(r)) {
		return;
	}
	if (!casting && _hands_try_cast(r, _uses(pilot_intent.integer(r.pilot)), p_delta)) {
		return;
	}
	if (!_has_target(r) || _looks_ahead(r)) {
		_hands_fire(r, p_delta, false);
		_look_around(r, p_delta, p_threat);
		return;
	}

	const double lead = _primary_lead(r);
	_track_target(r, p_delta, lead, hands_aim_head.boolean(r.hands));
	const bool in_reach = _target_distance(r) <= _primary_reach(r);
	bool on_target = _can_fire(r) && in_reach && _aim_on_wanted(r, difficulty_trigger_slop.real(r.difficulty));
	if (on_target) {
		on_target = _lane_clear(r, p_delta, _primary_lead(r) > 0.0);
	}
	_hands_fire(r, p_delta, on_target);
}

// BotPilot._lane_clear().
bool HeroBotDrive::_lane_clear(Run &r, double p_delta, bool p_bodies) {
	const double lane_left = pilot_lane_left.real(r.pilot) - p_delta;
	pilot_lane_left.write(r.pilot, lane_left);
	if (lane_left > 0.0) {
		return pilot_lane_open.boolean(r.pilot);
	}

	pilot_lane_left.write(r.pilot, k.lane_period);
	pilot_lane_open.write(r.pilot, true);
	const Vector3 from = _eye(r);
	const Vector3 to = _target_point(r, false);
	const Vector3 lane = to - from;
	const double length = lane.length();
	if (length < 0.5) {
		return true;
	}

	const Array doors = _planted_doors(r);
	for (int i = 0; i < doors.size(); i++) {
		Object *door = doors[i].get_validated_object();
		if (!doors_shelters.call(doors[i], Variant(r.body)).booleanize() || !door_blocks_line.call(door, from, to).booleanize()) {
			continue;
		}
		pilot_lane_open.write(r.pilot, false);
		return false;
	}

	if (!p_bodies) {
		return true;
	}

	const Vector3 along_unit = lane / length;
	const Vector<Node *> players = r.body->get_tree()->get_nodes_in_group(SNAME("match_players"));
	for (Node *node : players) {
		if (!is_character.test(node) || node == r.body) {
			continue;
		}
		Node3D *ally = Object::cast_to<Node3D>(node);
		if (!ally || hero_is_dead.boolean(ally) || !character.is_ally_of(r.body, Variant(ally))) {
			continue;
		}
		const Vector3 offset = _chest_of(ally) - from;
		const double along = offset.dot(along_unit);
		if (along <= k.lane_muzzle || along >= length) {
			continue;
		}
		if ((double)(offset - along_unit * along).length() < k.lane_width) {
			pilot_lane_open.write(r.pilot, false);
			break;
		}
	}
	return pilot_lane_open.boolean(r.pilot);
}

// BotPilot._tick_peek().
void HeroBotDrive::_tick_peek(Run &r, double p_delta) {
	const int64_t style = personality_cover_style.integer(r.personality);
	Object *spot = tactics_spot.object(r.tactics);
	if (style == cover_none || !spot || spot_cover.vector3(spot) == VECTOR3_INF) {
		pilot_hiding.write(r.pilot, false);
		return;
	}

	const bool good = style == cover_good;
	if (good && !pilot_hiding.boolean(r.pilot) && _needs_cover(r)) {
		pilot_hiding.write(r.pilot, true);
		pilot_peek_left.write(r.pilot, personality_patience.real(r.personality));
		return;
	}

	const double peek_left = pilot_peek_left.real(r.pilot) - p_delta;
	pilot_peek_left.write(r.pilot, peek_left);
	if (peek_left > 0.0) {
		return;
	}

	if (pilot_hiding.boolean(r.pilot)) {
		pilot_hiding.write(r.pilot, false);
		pilot_peek_left.write(r.pilot, VU::randf_range(k.peek_time.x, k.peek_time.y));
		return;
	}
	const double roll = VU::randf();
	const double chance = good ? difficulty_cover_use.real(r.difficulty) * k.cover_peek_scale : tuning_poor_hide.real(_tuning());
	if (roll < chance) {
		pilot_hiding.write(r.pilot, true);
		pilot_peek_left.write(r.pilot, personality_patience.real(r.personality));
	} else {
		pilot_peek_left.write(r.pilot, VU::randf_range(k.peek_check.x, k.peek_check.y));
	}
}

// BotPilot._needs_cover().
bool HeroBotDrive::_needs_cover(Run &r) {
	if (r.retreat && retreat_mind.integer(r.retreat) == mind_last_stand) {
		return false;
	}
	if (_sniper_lane(r) != VECTOR3_INF) {
		return true;
	}
	Object *gun = _skill_at(r, slot_primary);
	if (gun) {
		const bool reloading = r.hands_core
				? r.hands_core->skill_reloadable(r.body, gun) && r.hands_core->skill_reload_showing(r.body, gun)
				: skill_is_reloadable.call(gun).booleanize() && skill_reload_hud_active.call(gun).booleanize();
		if (reloading) {
			return true;
		}
	}
	if (pain_burst.call(r.pain).operator double() >= tuning_pain_cover.real(_tuning())) {
		return true;
	}
	return _health_fraction(r.body) < k.cover_health && _under_fire(r);
}

// BotPilot._stand_spot().
Vector3 HeroBotDrive::_stand_spot(Run &r) {
	Object *spot = tactics_spot.object(r.tactics);
	if (!spot) {
		return r.body->get_global_position();
	}
	if (pilot_hiding.boolean(r.pilot)) {
		const Vector3 cover = spot_cover.vector3(spot);
		if (cover != VECTOR3_INF) {
			return cover;
		}
	}
	return spot_position.vector3(spot);
}

// BotPilot._holds_still().
bool HeroBotDrive::_holds_still(Run &r) {
	if (!_hands_busy(r)) {
		return false;
	}
	if (_hands_holds_legs(r)) {
		return true;
	}
	Object *entry = hands_entry.object(r.hands);
	return entry && entry_stand_still.boolean(entry);
}

// BotPilot._tick_heal().
void HeroBotDrive::_tick_heal(Run &r, double p_delta) {
	const double health = _health_fraction(r.body);
	const double heal_left = pilot_heal_left.real(r.pilot) - p_delta;
	pilot_heal_left.write(r.pilot, heal_left);
	if (heal_left <= 0.0) {
		pilot_heal_left.write(r.pilot, k.heal_period);
		Object *tuning = _tuning();
		const double room_reach = health < tuning_spawn_heal_health.real(tuning) ? tuning_spawn_heal_reach.real(tuning) : 0.0;
		if (health < k.heal_seek) {
			pilot_heal.write(r.pilot, heal_best.call(Variant(r.body), k.heal_reach, room_reach));
		} else {
			pilot_heal.write(r.pilot, Dictionary());
		}
		pilot_near_pack.write(r.pilot, health < k.pack_health ? _held(_pack_near(r)) : Variant());
	}

	Object *pack = health < k.pack_health ? _pack_in_reach(r) : nullptr;
	if (!pack) {
		if (pilot_pack_hold.real(r.pilot) > 0.0) {
			_input_hold(r, k.interact_action, false);
		}
		pilot_pack_hold.write(r.pilot, 0.0);
		return;
	}

	_input_hold(r, k.interact_action, true);
	const double hold = pilot_pack_hold.real(r.pilot) + p_delta;
	pilot_pack_hold.write(r.pilot, hold);
	if (hold < (double)pack->get(pack_hold_duration)) {
		return;
	}
	pack_request_use.call(pack, Variant(r.body));
	_input_hold(r, k.interact_action, false);
	pilot_pack_hold.write(r.pilot, 0.0);
	pilot_heal_left.write(r.pilot, 0.0);
}

// BotPilot._pack_in_reach().
Object *HeroBotDrive::_pack_in_reach(Run &r) {
	Object *pack = pilot_near_pack.object(r.pilot);
	if (!pack) {
		return nullptr;
	}
	if (!pack_is_available.call(pack).booleanize()) {
		return nullptr;
	}
	return pack_can_use.call(pack, Variant(r.body)).booleanize() ? pack : nullptr;
}

// BotPilot._pack_near().
Object *HeroBotDrive::_pack_near(Run &r) {
	Object *best = nullptr;
	double best_distance = k.pack_near;
	const Vector<Node *> packs = r.body->get_tree()->get_nodes_in_group(k.pack_group);
	for (Node *node : packs) {
		Node3D *pack = Object::cast_to<Node3D>(node);
		if (!pack || !pack_is_available.call(pack).booleanize()) {
			continue;
		}
		const double distance = r.body->get_global_position().distance_to(pack->get_global_position());
		if (distance < best_distance) {
			best = pack;
			best_distance = distance;
		}
	}
	return best;
}

// BotPilot._tick_gun().
void HeroBotDrive::_tick_gun(Run &r, double p_delta) {
	const double gun_left = pilot_gun_left.real(r.pilot) - p_delta;
	pilot_gun_left.write(r.pilot, gun_left);
	if (gun_left > 0.0 || _hands_busy(r)) {
		return;
	}

	pilot_gun_left.write(r.pilot, k.gun_period);
	Object *loadout = hero_skill_loadout.object(r.body);
	if (!loadout || !loadout_has_alt_gun.call(loadout).booleanize()) {
		return;
	}
	const Vector2 band = plan_alt_gun_range.read(r.plan);
	if (band.y <= 0.0) {
		return;
	}

	const bool holds_alt = loadout_gun.integer(loadout) != 0;
	bool want_alt = holds_alt;
	if (_has_target(r)) {
		const double distance = _target_distance(r);
		const double slack = holds_alt ? k.gun_slack : 0.0;
		want_alt = distance >= (double)band.x - slack && distance <= (double)band.y + slack;
	}
	const double support_health = plan_alt_support_health.real(r.plan);
	if (support_health > 0.0) {
		const Variant hurt = _hurt_ally(r, 0.0, k.gun_support_reach, support_health, true);
		if (hurt.booleanize()) {
			want_alt = true;
		}
	}
	if (want_alt != holds_alt) {
		_input_tap(r, want_alt ? weapon_2 : weapon_1);
	}
}

// BotPilot._wants_heal().
bool HeroBotDrive::_wants_heal(Run &r) {
	if (Dictionary(pilot_heal.read(r.pilot)).is_empty() || goal_paused.boolean(r.goal)) {
		return false;
	}
	if (_health_fraction(r.body) < k.heal_urgent) {
		return true;
	}
	return goal_spot.vector3(r.goal) == VECTOR3_INF || goal_urgency.real(r.goal) < 1.0;
}

// BotPilot._go_heal().
void HeroBotDrive::_go_heal(Run &r, double p_delta) {
	const Dictionary heal = pilot_heal.read(r.pilot);
	const Vector3 stand = heal[String("position")];
	pilot_travel_goal.write(r.pilot, stand);
	if (!_holds_still(r)) {
		_legs_go_to(r, stand, p_delta, k.spot_reach * k.stand_reach_scale);
	}
	if (_hands_busy(r)) {
		_hands_tick_cast(r, p_delta);
		return;
	}
	_hands_fire(r, p_delta, false);
	_hands_try_cast(r, uses_search, p_delta);
	_look_around(r, p_delta, _threat_point(r));
}

// BotPilot._tick_coin(): the countdown natively, the coin search in the script.
void HeroBotDrive::_tick_coin(Run &r, double p_delta) {
	Object *coin = pilot_coin.object(r.pilot);
	if (coin && !coin_is_takeable.call(coin).booleanize()) {
		pilot_coin.write(r.pilot, Variant());
	}
	const double left = pilot_coin_left.real(r.pilot) - p_delta;
	if (left > 0.0) {
		pilot_coin_left.write(r.pilot, left);
		return;
	}
	// The search: the script runs it whole. Its first check finds the coin as left above.
	pilot_tick_coin.call(r.pilot, p_delta);
}

// BotPilot._wants_coin().
bool HeroBotDrive::_wants_coin(Run &r) {
	Object *coin = pilot_coin.object(r.pilot);
	if (!coin || !coin_worth_detour.call(coin, Variant(r.body), false).booleanize() || goal_paused.boolean(r.goal)) {
		return false;
	}
	return goal_spot.vector3(r.goal) == VECTOR3_INF || goal_urgency.real(r.goal) < k.goal_first;
}

// BotPilot._go_coin().
void HeroBotDrive::_go_coin(Run &r, double p_delta) {
	Object *coin = pilot_coin.object(r.pilot);
	const Vector3 stand = coin ? Vector3(coin_spot.call(coin)) : VECTOR3_INF;
	pilot_travel_goal.write(r.pilot, stand);
	if (!_holds_still(r)) {
		_legs_go_to(r, stand, p_delta, k.spot_reach * k.stand_reach_scale);
	}
	if (_hands_busy(r)) {
		_hands_tick_cast(r, p_delta);
		return;
	}
	_hands_fire(r, p_delta, false);
	_hands_try_cast(r, uses_search, p_delta);
	_look_around(r, p_delta, _threat_point(r));
}

// BotPilot._regroups().
bool HeroBotDrive::_regroups(Run &r) {
	if (!(r.now < pilot_regroup_until.real(r.pilot)) || goal_paused.boolean(r.goal) || goal_critical.boolean(r.goal)) {
		return false;
	}
	if (_is_setup()) {
		return false;
	}
	if (_quiet_goal_held(r)) {
		pilot_regroup_until.write(r.pilot, -Math::INF);
		return false;
	}
	return true;
}

// BotPilot._quiet_goal_held().
bool HeroBotDrive::_quiet_goal_held(Run &r) {
	if (goal_spot.vector3(r.goal) == VECTOR3_INF || !r.squad) {
		return false;
	}
	if (!_recent_empty(r, k.regroup_quiet) || !_squad_heard(r).is_empty()) {
		return false;
	}
	const Array allies = squad_allies.call(r.squad, Variant(r.pilot));
	for (int i = 0; i < allies.size(); i++) {
		Node3D *ally = _node3d(allies[i]);
		if (ally && _goal_holds(r, ally->get_global_position())) {
			return true;
		}
	}
	return false;
}

// BotPilot._hold_rally().
void HeroBotDrive::_hold_rally(Run &r, double p_delta) {
	const Vector3 rally = pilot_rally.vector3(r.pilot);
	pilot_travel_goal.write(r.pilot, rally);
	if (_holds_still(r)) {
		_legs_stop(r);
	} else {
		_legs_go_to(r, rally, p_delta, k.wander_radius);
	}
	if (_hands_busy(r)) {
		_hands_tick_cast(r, p_delta);
		return;
	}
	_hands_fire(r, p_delta, false);
	_hands_try_cast(r, uses_search, p_delta);
	_look_around(r, p_delta, _threat_point(r));
}

// BotPilot._search_lead().
Vector3 HeroBotDrive::_search_lead(Run &r) {
	Object *best = nullptr;
	double best_seen = 0.0;
	if (r.senses) {
		const Array values = Dictionary(senses_contacts.read(r.senses)).values();
		for (int i = 0; i < values.size(); i++) {
			Object *contact = values[i].get_validated_object();
			const double seen_at = contact_seen_at.real(contact);
			if (!best || seen_at > best_seen) {
				best = contact;
				best_seen = seen_at;
			}
		}
	}
	if (r.squad) {
		const Array heard = _squad_heard(r);
		for (int i = 0; i < heard.size(); i++) {
			Object *callout = heard[i].get_validated_object();
			const double seen_at = contact_seen_at.real(callout);
			if (!best || seen_at > best_seen) {
				best = callout;
				best_seen = seen_at;
			}
		}
	}
	if (!best) {
		return VECTOR3_INF;
	}
	const Vector3 lead = _guess(best, r.now, k.callout_guess_time);
	return _walk_blocked(r, lead) ? VECTOR3_INF : lead;
}

// BotPilot._go_objective().
void HeroBotDrive::_go_objective(Run &r, double p_delta) {
	if (goal_hold.boolean(r.goal) && !goal_paused.boolean(r.goal)) {
		_hold_post(r, p_delta);
		return;
	}

	pilot_goal_stand_left.write(r.pilot, pilot_goal_stand_left.real(r.pilot) - p_delta);
	// A goal off the ark drops the ring, so the next ring rolls its side again.
	if (goal_clear.real(r.goal) <= 0.0) {
		pilot_ring_radius.write(r.pilot, -1.0);
	}

	const Vector3 stand_now = pilot_goal_stand.vector3(r.pilot);
	const bool far = stand_now == VECTOR3_INF || !_goal_holds(r, stand_now);
	if (goal_paused.boolean(r.goal)) {
		pilot_goal_stand.write(r.pilot, goal_spot.vector3(r.goal));
	} else if (goal_clear.real(r.goal) > 0.0) {
		pilot_goal_stand.write(r.pilot, _ring_stand(r));
	} else if (far || pilot_goal_stand_left.real(r.pilot) <= 0.0 || _legs_avoids(r, stand_now)) {
		pilot_goal_stand_left.write(r.pilot, VU::randf_range(k.goal_stay.x, k.goal_stay.y));
		pilot_goal_stand.write(r.pilot, _goal_offset(r));
	}

	const Vector3 goal_stand = pilot_goal_stand.vector3(r.pilot);
	Vector3 walk_to = goal_stand;
	if (goal_clear.real(r.goal) > 0.0 && !goal_paused.boolean(r.goal)) {
		walk_to = _ring_walk(r, goal_stand);
	}

	pilot_travel_goal.write(r.pilot, walk_to);
	if (_holds_still(r)) {
		_legs_stop(r);
	} else if (_waits_for_team(r, p_delta, goal_spot.vector3(r.goal))) {
		_hold_for_squad(r, p_delta);
	} else if (goal_direct.boolean(r.goal)) {
		_legs_go_straight(r, walk_to, p_delta, k.spot_reach);
	} else {
		_legs_go_to(r, walk_to, p_delta, k.spot_reach);
	}

	if (_hands_busy(r)) {
		_hands_tick_cast(r, p_delta);
		return;
	}
	_hands_fire(r, p_delta, false);
	if (!goal_paused.boolean(r.goal)) {
		_hands_try_cast(r, uses_search, p_delta);
	}
	if (goal_paused.boolean(r.goal)) {
		_aim_look(r, _ahead_point(r), p_delta);
		return;
	}

	const bool pace = goal_clear.real(r.goal) > 0.0 &&
			_flat_length(pilot_goal_stand.vector3(r.pilot) - r.body->get_global_position()) <= k.ring_pace;
	_look_around(r, p_delta, _objective_watch(r), pace);
}

// BotPilot._objective_watch().
Vector3 HeroBotDrive::_objective_watch(Run &r) {
	if (_has_target(r)) {
		return _target_feet(r);
	}
	if (r.squad) {
		const Vector3 center = _enemy_center(r.squad);
		if (center != VECTOR3_INF) {
			return center;
		}
	}
	const Vector3 watch = goal_watch.vector3(r.goal);
	if (watch == VECTOR3_INF) {
		return _threat_point(r);
	}
	if (goal_clear.real(r.goal) <= 0.0) {
		return watch;
	}

	const Vector3 spot = goal_spot.vector3(r.goal);
	Vector3 way = watch - spot;
	way.y = 0.0;
	const double reach_out = way.length();
	if (reach_out < 0.1) {
		return watch;
	}
	way /= reach_out;
	Vector3 to_bot = r.body->get_global_position() - spot;
	to_bot.y = 0.0;
	const Vector3 lateral = to_bot - way * to_bot.dot(way);
	if (lateral.length_squared() < 0.01) {
		return watch;
	}
	const double fan = VU::deg_to_rad(tuning_ark_watch_fan.real(_tuning()));
	const Vector3 look = way * Math::cos(fan) + lateral.normalized() * Math::sin(fan);
	return spot + look * reach_out;
}

// BotPilot._ring_stand().
Vector3 HeroBotDrive::_ring_stand(Run &r) {
	Vector3 stand = _ring_point(r, pilot_ring_angle.real(r.pilot), pilot_ring_radius.real(r.pilot));
	if (pilot_ring_radius.real(r.pilot) < 0.0 || pilot_goal_stand_left.real(r.pilot) <= 0.0 || _legs_avoids(r, stand)) {
		const Vector2 span = tuning_ark_stand_time.read(_tuning());
		pilot_goal_stand_left.write(r.pilot, VU::randf_range(span.x, span.y));
		_roll_ring(r);
		stand = _ring_point(r, pilot_ring_angle.real(r.pilot), pilot_ring_radius.real(r.pilot));
	}
	return stand;
}

// BotPilot._roll_ring().
void HeroBotDrive::_roll_ring(Run &r) {
	Object *tuning = _tuning();
	const double clear = goal_clear.real(r.goal);
	const double outer = VU::maxf(goal_reach.real(r.goal) * k.goal_reach_share, clear);
	const double front = VU::deg_to_rad(tuning_ark_front_angle.real(tuning));
	const double back = VU::maxf(Math::PI - VU::deg_to_rad(tuning_ark_back_angle.real(tuning)), front);
	const double shift = VU::deg_to_rad(k.ring_shift_degrees);
	const double current = _ring_angle_of(r, r.body->get_global_position());
	const double side = current != 0.0 ? VU::signf(current) : 1.0;
	const double side_keep = tuning_ark_side_keep.real(tuning);
	for (int64_t attempt = 0; attempt < k.goal_tries; attempt++) {
		const bool keep = VU::randf() < side_keep;
		const double jitter = VU::randf_range(-shift, shift);
		const double near = VU::clampf(VU::absf(current) + jitter, front, back);
		const double angle = keep ? near * side : VU::randf_range(front, back) * -side;
		const double radius = VU::randf_range(clear, outer);
		const Vector3 point = _ring_point(r, angle, radius);
		if (_legs_avoids(r, point)) {
			continue;
		}
		// Late tries take a crowded stand over none.
		if (attempt < k.goal_tries - 1 && _ring_crowded(r, point)) {
			continue;
		}
		if ((double)_nearest(r, point).distance_to(point) > k.ring_snap) {
			continue;
		}
		pilot_ring_angle.write(r.pilot, angle);
		pilot_ring_radius.write(r.pilot, radius);
		return;
	}

	// With no clear spot found, the bot keeps to its flank at the ring.
	pilot_ring_angle.write(r.pilot, VU::clampf(VU::absf(current), front, back) * side);
	pilot_ring_radius.write(r.pilot, clear);
}

// BotPilot._ring_crowded().
bool HeroBotDrive::_ring_crowded(Run &r, const Vector3 &p_point) {
	if (!r.squad) {
		return false;
	}
	const Array others = squad_others.call(r.squad, Variant(r.pilot));
	for (int i = 0; i < others.size(); i++) {
		Object *other = others[i].get_validated_object();
		Node3D *other_body = other ? _node3d(pilot_body.read(other)) : nullptr;
		if (!other_body) {
			continue;
		}
		if (_flat_length(other_body->get_global_position() - p_point) < k.ring_spacing) {
			return true;
		}
		const Vector3 stand = pilot_goal_stand.vector3(other);
		if (stand != VECTOR3_INF && _flat_length(stand - p_point) < k.ring_spacing) {
			return true;
		}
	}
	return false;
}

// BotPilot._ring_walk().
Vector3 HeroBotDrive::_ring_walk(Run &r, const Vector3 &p_stand) {
	Vector3 to_bot = r.body->get_global_position() - goal_spot.vector3(r.goal);
	to_bot.y = 0.0;
	const double clear = goal_clear.real(r.goal);
	const double outer = VU::maxf(goal_reach.real(r.goal) * k.goal_reach_share, clear);
	if ((double)to_bot.length() > outer + k.ring_near) {
		return p_stand;
	}

	const double current = _ring_angle_of(r, r.body->get_global_position());
	const double ring_angle = pilot_ring_angle.real(r.pilot);
	double turn = VU::wrapf(ring_angle - current, -Math::PI, Math::PI);
	// Across the sides, the shorter turn runs through the way ahead, so the walk goes around the back.
	const bool crosses = VU::signf(current) != VU::signf(ring_angle);
	if (crosses && VU::absf(current) + VU::absf(ring_angle) < Math::PI) {
		turn = VU::signf(current) * (Math::TAU - VU::absf(current) - VU::absf(ring_angle));
	}

	const double hop = VU::deg_to_rad(k.ring_hop_degrees);
	if (VU::absf(turn) <= hop) {
		return p_stand;
	}
	const double radius = VU::clampf(to_bot.length(), clear, outer);
	return _ring_point(r, current + VU::signf(turn) * hop, radius);
}

// BotPilot._ring_angle_of().
double HeroBotDrive::_ring_angle_of(Run &r, const Vector3 &p_point) {
	const Vector3 ahead = goal_way.vector3(r.goal);
	const Vector3 way = ahead != Vector3() ? ahead : FORWARD;
	Vector3 flat = p_point - goal_spot.vector3(r.goal);
	flat.y = 0.0;
	if (flat.length_squared() < 0.01) {
		return Math::PI;
	}
	return way.signed_angle_to(flat, UP);
}

// BotPilot._ring_point().
Vector3 HeroBotDrive::_ring_point(Run &r, double p_angle, double p_radius) {
	const Vector3 ahead = goal_way.vector3(r.goal);
	const Vector3 way = ahead != Vector3() ? ahead : FORWARD;
	return goal_spot.vector3(r.goal) + way.rotated(UP, p_angle) * VU::maxf(p_radius, 0.0);
}

// BotPilot._waits_for_team().
bool HeroBotDrive::_waits_for_team(Run &r, double p_delta, const Vector3 &p_toward) {
	if (goal_paused.boolean(r.goal) || goal_critical.boolean(r.goal) || !r.squad) {
		return false;
	}
	if (difficulty_tactics_sense.real(r.difficulty) < k.sense_to_wait || !situation_alone.boolean(r.situation)) {
		return false;
	}
	return _waits_for_squad(r, p_delta, p_toward);
}

// BotPilot._hold_for_squad().
void HeroBotDrive::_hold_for_squad(Run &r, double p_delta) {
	const Vector3 join = pilot_join_spot.vector3(r.pilot);
	if (join == VECTOR3_INF) {
		_legs_stop(r);
		return;
	}
	_legs_go_to(r, join, p_delta, k.wander_radius);
}

// BotPilot._goal_offset().
Vector3 HeroBotDrive::_goal_offset(Run &r) {
	const Vector3 spot = goal_spot.vector3(r.goal);
	const double reach = goal_reach.real(r.goal) * k.goal_reach_share;
	Vector3 picked = spot;
	for (int64_t attempt = 0; attempt < k.goal_tries; attempt++) {
		const double angle = VU::randf() * Math::TAU;
		const Vector3 dir(Math::cos(angle), 0.0, Math::sin(angle));
		const Vector3 offset = dir * VU::randf_range(0.0, reach);
		picked = spot + offset;
		if (!_legs_avoids(r, picked)) {
			return picked;
		}
	}
	return picked;
}

// BotPilot._hold_post().
void HeroBotDrive::_hold_post(Run &r, double p_delta) {
	const Vector3 goal_watch_now = goal_watch.vector3(r.goal);
	const Vector3 watch = goal_watch_now != VECTOR3_INF ? goal_watch_now : goal_spot.vector3(r.goal);
	pilot_hold_left.write(r.pilot, pilot_hold_left.real(r.pilot) - p_delta);
	const Vector3 spot = goal_spot.vector3(r.goal);
	const bool far = _flat_length(spot - r.body->get_global_position()) > goal_reach.real(r.goal) * k.hold_near;
	const Vector3 anchor = pilot_hold_anchor.vector3(r.pilot);
	const bool moved = anchor == VECTOR3_INF || _flat_length(spot - anchor) > k.hold_move;
	if (far) {
		// The stand is picked on arrival, so the spots near the post weigh against each other only.
		pilot_hold_anchor.write(r.pilot, VECTOR3_INF);
		pilot_hiding.write(r.pilot, false);
	} else if (moved || pilot_hold_left.real(r.pilot) <= 0.0 || !tactics_spot.object(r.tactics) || _legs_given_up(r)) {
		const Vector2 repick = tuning_hold_repick.read(_tuning());
		pilot_hold_left.write(r.pilot, VU::randf_range(repick.x, repick.y));
		pilot_hold_anchor.write(r.pilot, spot);
		_legs_set_given_up(r, false);
		_choose(r, mode_hold, watch, nullptr);
		if (tactics_deferred.boolean(r.tactics)) {
			pilot_hold_left.write(r.pilot, k.retry_think);
			pilot_hold_anchor.write(r.pilot, VECTOR3_INF);
		} else {
			const double left = pilot_hold_left.real(r.pilot) - tactics_waited.real(r.tactics);
			pilot_hold_left.write(r.pilot, VU::maxf(left, k.retry_think));
		}
	}

	if (!far) {
		_tick_hold_peek(r, p_delta);
	}

	const Vector3 stand = far || !tactics_spot.object(r.tactics) ? goal_spot.vector3(r.goal) : _stand_spot(r);
	pilot_travel_goal.write(r.pilot, stand);
	if (_holds_still(r)) {
		_legs_stop(r);
	} else {
		_legs_go_to(r, stand, p_delta, k.spot_reach * k.stand_reach_scale);
	}
	if (_hands_busy(r)) {
		_hands_tick_cast(r, p_delta);
		return;
	}
	_hands_fire(r, p_delta, false);
	_hands_try_cast(r, uses_search, p_delta);
	_look_around(r, p_delta, watch);
}

// BotPilot._tick_hold_peek().
void HeroBotDrive::_tick_hold_peek(Run &r, double p_delta) {
	Object *spot = tactics_spot.object(r.tactics);
	const bool none = personality_cover_style.integer(r.personality) == cover_none;
	if (none || !spot || spot_cover.vector3(spot) == VECTOR3_INF) {
		pilot_hiding.write(r.pilot, false);
		return;
	}

	const double peek_left = pilot_peek_left.real(r.pilot) - p_delta;
	pilot_peek_left.write(r.pilot, peek_left);
	if (peek_left > 0.0) {
		return;
	}

	Object *tuning = _tuning();
	const bool hiding = !pilot_hiding.boolean(r.pilot);
	pilot_hiding.write(r.pilot, hiding);
	const Vector2 span = hiding ? tuning_hold_hide.read(tuning) : tuning_hold_peek.read(tuning);
	pilot_peek_left.write(r.pilot, VU::randf_range(span.x, span.y));
}

// BotPilot._break_seal().
bool HeroBotDrive::_break_seal(Run &r, double p_delta) {
	Object *push = goal_push.object(r.goal);
	if (!push || push_post.integer(push) != post_seal || pilot_intent.integer(r.pilot) == intent_retreat) {
		return false;
	}
	Node3D *seal = _node3d(push_seal.read(push));
	if (!seal || seal_state.integer(seal) != seal_open) {
		return false;
	}

	Object *tuning = _tuning();
	if (_under_fire(r) && _health_fraction(r.body) < tuning_seal_fight_health.real(tuning)) {
		return false;
	}
	if (_enemies_near(r, r.body->get_global_position(), tuning_seal_fight_range.real(tuning)) > 0) {
		return false;
	}

	pilot_travel_goal.write(r.pilot, goal_spot.vector3(r.goal));
	if (_hands_busy(r)) {
		_hands_tick_cast(r, p_delta);
		return true;
	}

	_hands_fire(r, p_delta, false);
	const Vector3 crystal = seal->get_global_position() + UP * k.crystal_middle;
	const double gap = _flat_length(crystal - r.body->get_global_position());
	if (gap > k.seal_straight) {
		_legs_go_to(r, goal_spot.vector3(r.goal), p_delta, k.seal_reach * k.seal_walk_scale);
		_aim_look(r, _ahead_point(r), p_delta);
		return true;
	}

	// The last meters run straight, since the navmesh keeps clear of the crystal.
	if (gap > k.seal_strike) {
		_legs_go_straight(r, crystal, p_delta, k.seal_strike * k.seal_straight_scale);
	} else {
		_legs_stop(r);
	}

	const double miss = _aim_look(r, crystal, p_delta);
	const double tap_left = pilot_seal_tap_left.real(r.pilot) - p_delta;
	pilot_seal_tap_left.write(r.pilot, tap_left);
	if (gap <= k.seal_strike && miss <= k.seal_aim && tap_left <= 0.0) {
		pilot_seal_tap_left.write(r.pilot, k.seal_tap_period);
		_input_tap(r, _action_for(slot_melee));
	}
	return true;
}

// BotPilot._hunt_spot().
Vector3 HeroBotDrive::_hunt_spot(Run &r) {
	if (!pilot_roams.boolean(r.pilot) || !r.squad || goal_paused.boolean(r.goal)) {
		return VECTOR3_INF;
	}
	if (_is_setup()) {
		return VECTOR3_INF;
	}
	return _own_hunt(r, squad_hunt_spot.call(r.squad, Variant(r.pilot)));
}

// BotPilot._own_hunt().
Vector3 HeroBotDrive::_own_hunt(Run &r, const Vector3 &p_hunt) {
	if (p_hunt == VECTOR3_INF) {
		pilot_hunt_base.write(r.pilot, VECTOR3_INF);
		return p_hunt;
	}
	if (p_hunt == pilot_hunt_base.vector3(r.pilot)) {
		return pilot_hunt_own.vector3(r.pilot);
	}

	pilot_hunt_base.write(r.pilot, p_hunt);
	pilot_hunt_own.write(r.pilot, p_hunt);
	const double spread = _spread_for(r) * k.hunt_spread_share;
	for (int64_t attempt = 0; attempt < k.hunt_spread_tries; attempt++) {
		const double angle = VU::randf() * Math::TAU;
		const Vector3 dir(Math::cos(angle), 0.0, Math::sin(angle));
		const Vector3 offset = dir * VU::randf_range(spread * 0.4, spread);
		const Vector3 point = _nearest(r, p_hunt + offset);
		if (point == VECTOR3_INF || !_allows(r, point, k.spot_margin) || _walk_blocked(r, point)) {
			continue;
		}
		pilot_hunt_own.write(r.pilot, point);
		break;
	}
	return pilot_hunt_own.vector3(r.pilot);
}

// BotPilot._go_help().
void HeroBotDrive::_go_help(Run &r, double p_delta) {
	Node3D *ally = _helping(r) ? _node3d(pilot_help.read(r.pilot)) : nullptr;
	if (!ally) {
		return;
	}
	const Vector3 stand = ally->get_global_position();
	pilot_travel_goal.write(r.pilot, stand);
	if (_holds_still(r)) {
		_legs_stop(r);
	} else {
		_legs_go_to(r, stand, p_delta, k.ally_help_reach);
	}
	if (_hands_busy(r)) {
		_hands_tick_cast(r, p_delta);
		return;
	}
	_hands_fire(r, p_delta, false);
	_hands_try_cast(r, uses_support, p_delta);
	_look_around(r, p_delta, _threat_point(r));
}

// BotPilot._pinged_spot() with BotSquad.ping_spot() and ping_serial().
Vector3 HeroBotDrive::_pinged_spot(Run &r) {
	if (!r.squad || goal_paused.boolean(r.goal)) {
		return VECTOR3_INF;
	}
	const Vector3 spot = r.now < squad_ping_until.real(r.squad) ? squad_ping_spot.vector3(r.squad) : VECTOR3_INF;
	if (spot == VECTOR3_INF) {
		pilot_ping_walk.write(r.pilot, VECTOR3_INF);
		return spot;
	}

	const int64_t serial = squad_ping_serial.integer(r.squad);
	if (serial != pilot_ping_answered.integer(r.pilot)) {
		pilot_ping_answered.write(r.pilot, serial);
		Object *tuning = _tuning();
		const bool near = (double)r.body->get_global_position().distance_to(spot) <= tuning_ping_follow_reach.real(tuning);
		const bool follows = near && VU::randf() < tuning_ping_follow.real(tuning) && !_walk_blocked(r, spot);
		pilot_ping_walk.write(r.pilot, VECTOR3_INF);
		if (follows) {
			pilot_ping_walk.write(r.pilot, _nearest(r, spot));
		}
	}

	const Vector3 walk = pilot_ping_walk.vector3(r.pilot);
	if (walk == VECTOR3_INF) {
		return walk;
	}
	if (_flat_length(walk - r.body->get_global_position()) <= k.spot_reach * k.ping_arrive_scale) {
		pilot_ping_walk.write(r.pilot, VECTOR3_INF);
	}
	return pilot_ping_walk.vector3(r.pilot);
}

// BotPilot._go_hunt().
void HeroBotDrive::_go_hunt(Run &r, double p_delta, const Vector3 &p_hunt) {
	pilot_hunting.write(r.pilot, true);
	const bool waits = _waits_for_squad(r, p_delta, p_hunt);
	// A waiting bot has no walk, so no travel skill goes out.
	pilot_travel_goal.write(r.pilot, waits ? VECTOR3_INF : p_hunt);
	if (waits) {
		_hold_for_squad(r, p_delta);
	} else if (!_holds_still(r)) {
		_legs_go_to(r, p_hunt, p_delta, k.spot_reach);
	}
	if (_hands_busy(r)) {
		_hands_tick_cast(r, p_delta);
		return;
	}
	_hands_fire(r, p_delta, false);
	_hands_try_cast(r, uses_search, p_delta);
	_look_around(r, p_delta, p_hunt);
}

// BotPilot._waits_for_squad().
bool HeroBotDrive::_waits_for_squad(Run &r, double p_delta, const Vector3 &p_hunt) {
	pilot_join_spot.write(r.pilot, VECTOR3_INF);
	const double hunt_walk = pilot_hunt_walk.real(r.pilot);
	if (hunt_walk > 0.0) {
		pilot_hunt_walk.write(r.pilot, hunt_walk - p_delta);
		return false;
	}
	ERR_FAIL_NULL_V(r.squad, false);

	const Vector3 anchor = _squad_anchor(r);
	if (anchor == VECTOR3_INF) {
		return false;
	}

	Object *tuning = _tuning();
	const double leash = _spread_for(r) + k.hunt_leash * (k.hunt_leash_cohesion - personality_cohesion.real(r.personality));
	const Vector3 at = r.body->get_global_position();
	const double own_gap = _flat_length(p_hunt - at);
	const double squad_gap = _flat_length(p_hunt - anchor);
	const double team_gap = _flat_length(anchor - at);
	const bool ahead = own_gap < squad_gap - leash * k.hunt_ahead_share;
	if (!ahead || team_gap <= leash) {
		pilot_hunt_wait.write(r.pilot, 0.0);
		return false;
	}

	if (team_gap > tuning_join_gap.real(tuning)) {
		pilot_join_spot.write(r.pilot, anchor);
	}

	const double hunt_wait = pilot_hunt_wait.real(r.pilot) + p_delta;
	pilot_hunt_wait.write(r.pilot, hunt_wait);
	const Vector2 wait_scale = tuning_wait_scale.read(tuning);
	const double wait = k.hunt_wait * VU::lerpf(wait_scale.x, wait_scale.y, difficulty_tactics_sense.real(r.difficulty));
	if (hunt_wait < wait) {
		return true;
	}

	pilot_hunt_wait.write(r.pilot, 0.0);
	pilot_hunt_walk.write(r.pilot, k.hunt_walk);
	return false;
}

// BotPilot._wander_goal().
Vector3 HeroBotDrive::_wander_goal(Run &r, double p_delta) {
	const Vector3 anchor = r.squad ? _squad_anchor(r) : VECTOR3_INF;
	if (anchor != VECTOR3_INF) {
		const double spread = _spread_for(r);
		if ((double)r.body->get_global_position().distance_to(anchor) > spread * k.wander_anchor_scale) {
			return anchor;
		}
	}

	const double wander_left = pilot_wander_left.real(r.pilot) - p_delta;
	pilot_wander_left.write(r.pilot, wander_left);
	const Vector3 wander = pilot_wander.vector3(r.pilot);
	if (wander_left > 0.0 && wander != VECTOR3_INF) {
		return wander;
	}

	pilot_wander_left.write(r.pilot, VU::randf_range(k.wander_stay.x, k.wander_stay.y));
	if (pilot_roams.boolean(r.pilot) && !_is_setup()) {
		const Vector3 far = pilot_roam_point.call(r.pilot);
		if (far != VECTOR3_INF) {
			pilot_wander.write(r.pilot, far);
			pilot_wander_left.write(r.pilot, pilot_wander_left.real(r.pilot) * k.wander_roam_scale);
			return far;
		}
	}

	const Vector3 home = pilot_home.vector3(r.pilot);
	for (int64_t attempt = 0; attempt < k.wander_tries; attempt++) {
		const double angle = VU::randf() * Math::TAU;
		const Vector3 dir(Math::cos(angle), 0.0, Math::sin(angle));
		const Vector3 offset = dir * VU::randf_range(0.0, k.wander_radius);
		const Vector3 point = home + offset;
		if (_allows(r, point, k.spot_margin)) {
			pilot_wander.write(r.pilot, point);
			return point;
		}
	}

	pilot_wander.write(r.pilot, home);
	return home;
}

// BotPilot._looks_ahead().
bool HeroBotDrive::_looks_ahead(Run &r) {
	if (!plan_forward_only.boolean(r.plan)) {
		return false;
	}
	if (_legs_escaping(r) || _legs_wiggling(r)) {
		return true;
	}
	return !_target_visible(r) || pilot_intent.integer(r.pilot) == intent_retreat || _forward_far(r);
}

// BotPilot._forward_far().
bool HeroBotDrive::_forward_far(Run &r) {
	const Vector2 preferred = plan_preferred_range.read(r.plan);
	const double reach = VU::maxf((double)preferred.y * k.forward_reach_scale, _primary_reach(r));
	const double gap = _target_distance(r);
	const bool far = pilot_far_target.boolean(r.pilot) ? gap > reach : gap > reach + k.forward_reach_band;
	pilot_far_target.write(r.pilot, far);
	return far;
}

// BotPilot._look_around().
void HeroBotDrive::_look_around(Run &r, double p_delta, const Vector3 &p_threat, bool p_pace) {
	const Vector3 velocity = r.mover ? r.mover->get_velocity() : Vector3();
	const double flat_speed = Vector2(velocity.x, velocity.z).length();
	const bool moving = !p_pace && flat_speed > k.gaze_moving && pilot_travel_goal.vector3(r.pilot) != VECTOR3_INF;
	const bool forward_only = plan_forward_only.boolean(r.plan);
	pilot_gaze_left.write(r.pilot, pilot_gaze_left.real(r.pilot) - p_delta);
	// A bot who stops looks around at once, so the look never stays on the walk that ended.
	if (pilot_gaze.integer(r.pilot) == gaze_ahead && !moving && !forward_only) {
		pilot_gaze_left.write(r.pilot, 0.0);
	}

	if (pilot_gaze_left.real(r.pilot) <= 0.0) {
		pilot_gaze_left.write(r.pilot, VU::randf_range(k.gaze_hold.x, k.gaze_hold.y));
		_roll_gaze(r, p_threat, moving);
	}

	// A forward only hero walks where the look points, so the walk wins, also from a stop. A jump does too.
	if (forward_only && (moving || _wants_walk(r))) {
		pilot_gaze.write(r.pilot, gaze_ahead);
	}
	if (_legs_leap_way(r) != Vector3()) {
		pilot_gaze.write(r.pilot, gaze_ahead);
	}

	Vector3 point = pilot_gaze_point.vector3(r.pilot);
	const int64_t gaze = pilot_gaze.integer(r.pilot);
	if (gaze == gaze_ahead) {
		point = _ahead_point(r);
	} else if (gaze == gaze_threat) {
		point = p_threat + UP * k.chest_y;
	}
	_aim_look(r, point, p_delta);
}

// BotPilot._wants_walk().
bool HeroBotDrive::_wants_walk(Run &r) {
	const Vector3 travel_goal = pilot_travel_goal.vector3(r.pilot);
	if (travel_goal == VECTOR3_INF || _holds_still(r)) {
		return false;
	}
	return _flat_length(travel_goal - r.body->get_global_position()) > k.spot_reach;
}

// BotPilot._roll_gaze().
void HeroBotDrive::_roll_gaze(Run &r, const Vector3 &p_threat, bool p_moving) {
	if (p_moving) {
		pilot_gaze.write(r.pilot, VU::randf() < k.gaze_threat_on_move ? gaze_threat : gaze_ahead);
		return;
	}

	Vector3 to = p_threat - r.body->get_global_position();
	to.y = 0.0;
	if (to.length_squared() < 0.01) {
		const double home_yaw = pilot_home_yaw.real(r.pilot);
		to = Vector3(-Math::sin(home_yaw), 0.0, -Math::cos(home_yaw));
	}

	double turn = VU::deg_to_rad(VU::randf_range(-k.gaze_jitter, k.gaze_jitter));
	if (VU::randf() < k.gaze_side) {
		const double side = VU::randf() < 0.5 ? -1.0 : 1.0;
		turn = VU::deg_to_rad(VU::randf_range(k.gaze_side_angle.x, k.gaze_side_angle.y)) * side;
	}

	const Vector3 look_dir = to.normalized().rotated(UP, turn);
	pilot_gaze.write(r.pilot, gaze_point);
	pilot_gaze_point.write(r.pilot, _eye(r) + look_dir * k.look_reach);
}

// BotPilot._ahead_point().
Vector3 HeroBotDrive::_ahead_point(Run &r) {
	const Vector3 leap = _legs_leap_way(r);
	if (leap != Vector3()) {
		return _eye(r) + leap * k.look_reach;
	}

	const Vector3 travel_goal = pilot_travel_goal.vector3(r.pilot);
	if (travel_goal == VECTOR3_INF) {
		const Vector3 eye = _eye(r);
		return eye + _aim_forward(r) * k.look_reach;
	}

	const Vector3 corner = _legs_heading(r, travel_goal);
	const Vector3 at = r.body->get_global_position();
	const Vector3 ahead((real_t)((double)corner.x - (double)at.x), 0.0, (real_t)((double)corner.z - (double)at.z));
	if (ahead.length_squared() < 0.01) {
		const Vector3 eye = _eye(r);
		return eye + _aim_forward(r) * k.look_reach;
	}
	return _eye(r) + ahead.normalized() * k.look_reach;
}

#pragma endregion

void HeroBotDrive::_bind_methods() {
	ClassDB::bind_method(D_METHOD("setup", "pilot", "classes"), &HeroBotDrive::setup);
	ClassDB::bind_method(D_METHOD("drive", "delta"), &HeroBotDrive::drive);
	ClassDB::bind_method(D_METHOD("run_intent", "delta"), &HeroBotDrive::run_intent);
	ClassDB::bind_method(D_METHOD("track_target", "delta", "lead_speed", "use_head"), &HeroBotDrive::track_target);
}
