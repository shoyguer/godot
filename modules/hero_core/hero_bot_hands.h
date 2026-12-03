/**************************************************************************/
/*  hero_bot_hands.h                                                      */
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

#pragma once

#include "hero_body_parts.h"
#include "hero_bot_fields.h"
#include "hero_skill_core.h"

#include "core/object/ref_counted.h"
#include "core/templates/hash_map.h"
#include "core/variant/variant.h"

class HeroBotAim;
class HeroBotLegs;
class HeroSkillLoadoutCore;
class Node3D;

// Native core of the game's BotHands (components/bot/bot_hands.gd), one per pilot: the skill pick over
// the plan (try_cast, pick with every generic fitness test, readiness, rests, hesitation and chance
// rolls), the cast state machine (start, tick_cast with the aim of each Aim kind, the presses, confirm,
// second press, steer and recover), the primary burst rhythm (fire) and the reload press. The state
// stays in the BotHands variables (entry, _phase, _rest_until, _ready_at, ...), read and written in the
// order the script does, so every other script and the debug lines see what they saw before.
//
// Hero logic stays GDScript and is called back at the same points: the routines (BotRoutine subclasses:
// fits, begin, tick, own_skill, starts_in_use), BotHands._routine_of (makes a routine by name) and
// _short_of_blood (Hematophagy), skill methods a skill class overrides, the pilot queries that belong to
// other systems (track_target, hurt_ally, allies_down, threat_point, away_from_threat, sees) and the aim
// and legs when they run in GDScript. The skill queries go through the native skill cores when the
// loadout runs them (SkillLoadout.use_native and its _core), else through the scripts. Random draws come
// from the global generator in the same order; math keeps the float/double steps of the script.
class HeroBotHands : public RefCounted {
	GDCLASS(HeroBotHands, RefCounted);

	// What one call reads once: the hands, the pilot, the body and its loadout, the skill cores and the
	// clock. Nothing in a call replaces these objects.
	struct Call {
		Object *hands = nullptr;
		Object *pilot = nullptr;
		Node3D *body = nullptr;
		Object *loadout = nullptr;
		HeroSkillLoadoutCore *loadout_core = nullptr;
		HeroSkillCore *skill_core = nullptr;
		double now = 0.0;
		bool skirmish = false;
	};

	// Flags of a skill class: methods some script below Skill declares.
	enum SkillFlag : uint32_t {
		DECLARES_IS_IN_USE = 1 << 0,
		DECLARES_IS_RELOADABLE = 1 << 1,
		DECLARES_RELOAD_HUD_ACTIVE = 1 << 2,
		DECLARES_RELOAD_PROGRESS = 1 << 3,
	};

	ObjectID hands_id;

	// Game scripts, handed over by bot_hands.gd.
	Ref<Script> hands_script;
	Ref<Script> bot_pilot;
	Ref<Script> loadout_script;
	Ref<Script> hero_input_script;
	Ref<Script> character_script;
	const GDScript *character_gd = nullptr;
	HeroBotKind is_character;
	HeroStaticCall deployables_aim_point{ "aim_point" };

	// BotHands.Phase.
	int64_t phase_idle = 0;
	int64_t phase_aim = 1;
	int64_t phase_hold = 2;
	int64_t phase_confirm = 3;
	int64_t phase_second = 4;
	int64_t phase_place = 5;
	int64_t phase_recover = 6;
	int64_t phase_routine = 7;
	int64_t phase_steer = 8;
	// BotSkillUse.Press.
	int64_t press_tap = 0;
	int64_t press_hold = 1;
	int64_t press_confirm = 2;
	int64_t press_twice = 3;
	int64_t press_confirm_secondary = 4;
	// BotSkillUse.Aim.
	int64_t aim_target = 0;
	int64_t aim_target_feet = 1;
	int64_t aim_self = 2;
	int64_t aim_away = 3;
	int64_t aim_side = 4;
	int64_t aim_ally = 5;
	int64_t aim_path = 6;
	int64_t aim_ally_feet = 7;
	int64_t aim_self_feet = 8;
	int64_t aim_threat_floor = 9;
	// BotSkillUse.Use.
	int64_t use_attack = 0;
	int64_t use_escape = 1;
	int64_t use_support = 2;
	int64_t use_mobility = 3;
	// Skill.Slot and Skill.ACTION_NAMES.
	int64_t slot_primary = 0;
	int64_t slot_secondary = 1;
	Vector<StringName> action_names;

	// Constants of bot_hands.gd.
	double aim_timeout = 0.45;
	double aim_cone = 6.0;
	double confirm_delay = 0.15;
	double place_wait = 0.35;
	double self_feet_reach = 1.0;
	double recover_time = 0.3;
	double check_period = 0.2;
	double hesitation_reset = 1.0;
	double look_reach = 10.0;
	double threat_floor_reach = 4.0;
	double steer_grace = 0.3;
	double unfit_close = 1.0;
	StringName reload_action{ "reload" };
	double trigger_grace = 0.2;
	double failed_roll_rest = 0.5;
	// Constants of bot_pilot.gd, character.gd and bot_aim.gd.
	double chest_y = 1.1;
	double under_fire_time = 2.0;
	double near_count_age = 1.0;
	double near_count_guess = 0.5;
	double cam_stand_y = 1.5;
	double aim_response = 14.0;

	// Methods of the skill classes the flags above stand for, per skill script.
	HashMap<const Script *, uint32_t> skill_flags;
	uint32_t skill_flags_epoch = 0;

	// BotHands.
	HeroBotField hands_pilot{ "pilot" };
	HeroBotField hands_entry{ "entry" };
	HeroBotField hands_phase{ "_phase" };
	HeroBotField hands_left{ "_left" };
	HeroBotField hands_side{ "_side" };
	HeroBotField hands_ally{ "_ally" };
	HeroBotField hands_burst_left{ "_burst_left" };
	HeroBotField hands_charged_burst{ "_charged_burst" };
	HeroBotField hands_pause_left{ "_pause_left" };
	HeroBotField hands_aim_head{ "_aim_head" };
	HeroBotField hands_check_left{ "_check_left" };
	HeroBotField hands_rest_until{ "_rest_until" };
	HeroBotField hands_ready_at{ "_ready_at" };
	HeroBotField hands_unfit_at{ "_unfit_at" };
	HeroBotField hands_routines{ "_routines" };
	HeroBotField hands_routine{ "_routine" };
	HeroBotField hands_steer_age{ "_steer_age" };
	HeroBotField hands_unfit_for{ "_unfit_for" };
	HeroBotField hands_off_target_for{ "_off_target_for" };
	HeroCall hands_routine_of{ "_routine_of" };
	HeroCall hands_short_of_blood{ "_short_of_blood" };
	// BotPilot.
	HeroBotField pilot_body{ "body" };
	HeroBotField pilot_input{ "input" };
	HeroBotField pilot_difficulty{ "difficulty" };
	HeroBotField pilot_plan{ "plan" };
	HeroBotField pilot_aim{ "aim" };
	HeroBotField pilot_legs{ "legs" };
	HeroBotField pilot_senses{ "senses" };
	HeroBotField pilot_skirmish{ "skirmish" };
	HeroBotField pilot_target{ "target" };
	HeroBotField pilot_host_target{ "host_target" };
	HeroBotField pilot_travel_goal{ "travel_goal" };
	HeroBotField pilot_eye_source{ "eye_source" };
	HeroCall pilot_track_target{ "track_target" };
	HeroCall pilot_hurt_ally{ "hurt_ally" };
	HeroCall pilot_allies_down{ "allies_down" };
	HeroCall pilot_threat_point{ "threat_point" };
	HeroCall pilot_away_from_threat{ "away_from_threat" };
	HeroCall pilot_sees{ "sees" };
	// BotContact and BotSenses.
	HeroBotField contact_node{ "node" };
	HeroBotField contact_position{ "position" };
	HeroBotField contact_velocity{ "velocity" };
	HeroBotField contact_seen_at{ "seen_at" };
	HeroBotField contact_react_at{ "react_at" };
	HeroBotField contact_visible{ "visible" };
	HeroBotField contact_deployable{ "deployable" };
	HeroBotField senses_contacts{ "contacts" };
	// BotSkillPlan and BotDifficulty.
	HeroBotField plan_skills{ "skills" };
	HeroBotField plan_primary_burst{ "primary_burst" };
	HeroBotField plan_primary_pause{ "primary_pause" };
	HeroBotField plan_reload_below{ "reload_below" };
	HeroBotField difficulty_pause_scale{ "pause_scale" };
	HeroBotField difficulty_skill_rest_scale{ "skill_rest_scale" };
	HeroBotField difficulty_head_chance{ "head_chance" };
	HeroBotField difficulty_skill_hesitation{ "skill_hesitation" };
	// BotSkillUse.
	HeroBotField use_slot{ "slot" };
	HeroBotField use_press{ "press" };
	HeroBotField use_aim{ "aim" };
	HeroBotField use_use{ "use" };
	HeroBotField use_hold_time{ "hold_time" };
	HeroBotField use_min_range{ "min_range" };
	HeroBotField use_max_range{ "max_range" };
	HeroBotField use_lead_speed{ "lead_speed" };
	HeroBotField use_below_health{ "below_health" };
	HeroBotField use_rest{ "rest" };
	HeroBotField use_strafe_on_press{ "strafe_on_press" };
	HeroBotField use_skill_class{ "skill_class" };
	HeroBotField use_min_enemies{ "min_enemies" };
	HeroBotField use_crowd_radius{ "crowd_radius" };
	HeroBotField use_target_below_health{ "target_below_health" };
	HeroBotField use_ally_below_health{ "ally_below_health" };
	HeroBotField use_needs_sight{ "needs_sight" };
	HeroBotField use_chance{ "chance" };
	HeroBotField use_skirmish_only{ "skirmish_only" };
	HeroBotField use_lift{ "lift" };
	HeroBotField use_hesitation{ "hesitation" };
	HeroBotField use_routine{ "routine" };
	HeroBotField use_steer_time{ "steer_time" };
	HeroBotField use_close_when_unfit{ "close_when_unfit" };
	HeroBotField use_min_allies_down{ "min_allies_down" };
	HeroBotField use_max_anemia{ "max_anemia" };
	// BotRoutine.
	HeroCall routine_fits{ "fits" };
	HeroCall routine_begin{ "begin" };
	HeroCall routine_tick{ "tick" };
	HeroCall routine_starts_in_use{ "starts_in_use" };
	HeroCall routine_own_skill{ "own_skill" };
	// Character.
	HeroBotField hero_skill_loadout{ "skill_loadout" };
	HeroBotField hero_body_core{ "_body_core" };
	HeroBotField hero_body_scale{ "_body_scale" };
	HeroBotField hero_recent_hits{ "_recent_hits" };
	HeroOverride o_health_fraction{ "health_fraction" };
	HeroOverride o_recent_hits{ "recent_hits" };
	HeroCall hero_health_fraction{ "health_fraction" };
	HeroCall hero_recent_hits_call{ "recent_hits" };
	// SkillLoadout.
	HeroBotField loadout_skills{ "skills" };
	HeroBotField loadout_gun{ "gun" };
	HeroBotField loadout_lenders{ "_lenders" };
	HeroBotField loadout_core{ "_core" };
	HeroCall loadout_hud_skill_for{ "hud_skill_for" };
	HeroCall loadout_is_action_locked{ "is_action_locked" };
	HeroCall loadout_disables{ "disables" };
	// Skill.
	HeroBotField skill_uses{ "uses" };
	HeroBotField skill_max_uses{ "max_uses" };
	HeroCall skill_can_start{ "can_start" };
	HeroCall skill_is_in_use{ "is_in_use" };
	HeroCall skill_awaiting_confirm{ "awaiting_primary_confirm" };
	HeroCall skill_cancel_look_aim{ "cancel_look_aim" };
	HeroCall skill_is_reloadable{ "is_reloadable" };
	HeroCall skill_reload_hud_active{ "reload_hud_active" };
	HeroCall skill_reload_progress{ "reload_progress" };
	StringName bot_hold_seconds{ "bot_hold_seconds" };
	// HeroInput, BotAim and BotLegs.
	HeroBotField input_held{ "_held" };
	HeroBotField input_taps{ "_taps" };
	HeroCall input_hold_call{ "hold" };
	HeroCall input_tap_call{ "tap" };
	HeroBotField aim_core{ "_core" };
	HeroBotField aim_burst_swing{ "burst_swing" };
	HeroCall aim_look_call{ "look" };
	HeroCall aim_forward_call{ "forward" };
	HeroCall aim_roll_call{ "roll" };
	HeroBotField legs_core{ "_core" };
	HeroCall legs_strafe_call{ "strafe" };
	HeroCall legs_heading_call{ "heading" };

	bool _begin(Call &r_call);
	void _skill_cores(Call &r_call);
	void _write(Call &c, HeroBotField &p_field, const Variant &p_value) { p_field.write(c.hands, p_value); }
	const StringName &_action_for(int64_t p_slot) const;
	bool _claim_press();

	// Pilot parts and queries.
	HeroBotAim *_aim_core(Object *p_aim);
	double _aim_look(Call &c, const Vector3 &p_point, double p_delta);
	Vector3 _aim_forward(Call &c);
	void _input_hold(Call &c, const StringName &p_action, bool p_down);
	void _input_tap(Call &c, const StringName &p_action);
	Vector3 _eye(Call &c);
	double _scaled(const Object *p_node, double p_height);
	Vector3 _chest_of(Node3D *p_node);
	bool _has_target(Call &c);
	Node3D *_target_node(Call &c);
	bool _target_visible(Call &c);
	bool _can_fire(Call &c);
	Vector3 _target_feet(Call &c);
	double _target_distance(Call &c);
	double _target_health(Call &c);
	Vector3 _target_point(Call &c, bool p_head);
	int64_t _enemies_near(Call &c, const Vector3 &p_point, double p_radius);
	bool _under_fire(Call &c);
	double _health_fraction(Object *p_character);
	Vector3 _away_from_threat(Call &c);

	// Loadout and skill queries.
	Object *_skill_at(Call &c, int64_t p_slot);
	Object *_hud_skill_for(Call &c, int64_t p_slot);
	bool _is_action_locked(Call &c);
	bool _disables(Call &c, Object *p_skill);
	bool _can_start(Call &c, Object *p_skill);
	bool _is_in_use(Call &c, Object *p_skill);
	bool _awaiting_confirm(Call &c, Object *p_skill);
	bool _is_reloadable(Call &c, Object *p_skill);
	bool _reload_hud_active(Call &c, Object *p_skill);
	uint32_t _skill_flags(Call &c, Object *p_skill);

	// BotHands.
	void _fire(Call &c, double p_delta, bool p_on_target);
	double _charge_hold(Call &c);
	void _roll_aim_spot(Call &c);
	void _hold_primary(Call &c, bool p_down);
	bool _try_cast(Call &c, const Array &p_uses, double p_delta);
	Variant _pick(Call &c, const Array &p_uses);
	void _start(Call &c, const Variant &p_picked);
	bool _tick_cast(Call &c, double p_delta);
	double _cast_aim(Call &c, double p_delta);
	void _maybe_reload(Call &c, bool p_engaged);
	bool _has_ready(Call &c, int64_t p_use, bool p_allies_only);
	bool _is_self_cast(Object *p_candidate);
	Vector3 _lifted(Call &c, const Vector3 &p_direction);
	void _close_open_aim(Call &c);
	bool _ready(Call &c, const Variant &p_candidate);
	bool _fits_entry(Call &c, const Variant &p_candidate);
	Variant _routine_of(Call &c, const Variant &p_candidate);
	bool _fits(Call &c, Object *p_candidate);
	bool _fits_attack(Call &c, Object *p_candidate);
	bool _waited(Call &c, const Variant &p_candidate, double p_now);
	void _press(Call &c);
	bool _awaits_confirm(Call &c);
	int64_t _confirm_slot(Object *p_entry);
	void _after_press(Call &c);
	bool _entry_skill_in_use(Call &c);
	Object *_entry_skill(Call &c, Object *p_entry);
	void _recover(Call &c);
	Object *_skill_for(Call &c, Object *p_candidate);
	bool _busy(Call &c) { return hands_phase.integer(c.hands) != phase_idle; }

protected:
	static void _bind_methods();

public:
	// p_hands is the BotHands; p_classes maps class names to the game scripts the core reads (see
	// bot_hands.gd native_classes()).
	void setup(Object *p_hands, const Dictionary &p_classes);

	// The BotHands methods of the same names.
	void fire(double p_delta, bool p_on_target);
	void roll_aim_spot();
	void hold_primary(bool p_down);
	bool try_cast(const Array &p_uses, double p_delta);
	Variant pick(const Array &p_uses);
	void start(const Variant &p_picked);
	bool tick_cast(double p_delta);
	double cast_aim(double p_delta);
	void maybe_reload(bool p_engaged);
	// BotHands._has_ready().
	bool has_ready(int64_t p_use, bool p_allies_only);
	Variant skill_for(const Variant &p_candidate);
	// Skill.is_in_use(), is_reloadable() and reload_hud_active() of a skill of p_body's loadout, answered
	// as the hands answer them (natively while the loadout runs on its core), for the drive.
	bool skill_in_use(Object *p_body, Object *p_skill);
	bool skill_reloadable(Object *p_body, Object *p_skill);
	bool skill_reload_showing(Object *p_body, Object *p_skill);
};
