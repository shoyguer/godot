/**************************************************************************/
/*  hero_bot_pilot.h                                                      */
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

#include "hero_bot_character.h"
#include "hero_bot_fields.h"

#include "core/object/ref_counted.h"
#include "core/variant/callable.h"
#include "core/variant/variant.h"

class HeroBotAim;
class Node3D;
class PhysicsDirectSpaceState3D;
class SceneTree;

// Native core of the per tick loop of the game's BotPilot (components/bot/bot_pilot.gd, tick()) with
// the shared machinery it runs: the senses (bot_senses.gd: sight, glints, reveals, felt hits, heard shots
// and steps, squad callouts, forgetting), the target pick (bot_targeting.gd), the read of the fight
// around the bot (bot_situation.gd), and the squad bookkeeping the senses use (bot_squad.gd: update,
// post, track, heard, allies, focus). The state stays in the game's objects: the core keeps nothing
// between calls (only the view snapshot of BotPilot._on_view, per physics frame), and reads and writes
// the script variables of the pilot, its parts and each BotContact, so every other script sees what it
// saw before. What belongs to hero kits and other systems (is_ally_of, health_fraction, the play area,
// statuses, skills, pings, the objective, tactics, transit, the legs) is asked through the game's
// scripts, at the same points and in the same order. Random rolls come from the global generator in the
// same order, and the math keeps the float/double steps of the scripts.
class HeroBotPilot : public RefCounted {
	GDCLASS(HeroBotPilot, RefCounted);

public:
	// Constants of bot_pilot.gd.
	static constexpr double GOAL_PERIOD = 0.5;
	static constexpr double UNDER_FIRE_TIME = 2.0;
	static constexpr double FIGHT_MEMORY = 2.0;
	static constexpr double DETAIL_NEAR = 30.0;
	static constexpr double DETAIL_VIEW_RADIUS = 2.0;
	static constexpr double CHEST_Y = 1.1;
	static constexpr double HEAD_Y = 1.62;
	static constexpr double TRANSIT_STALL = 15.0;
	static constexpr uint32_t WORLD_MASK = 1;
	static constexpr int INTENT_RETREAT = 1;
	static constexpr int INTENT_SEARCH = 3;
	static constexpr int INTENT_SUPPORT = 4;
	// Constants of bot_senses.gd.
	static constexpr double SENSES_PERIOD = 0.15;
	static constexpr double MEMORY = 6.0;
	static constexpr double CLOSE_RANGE = 4.0;
	static constexpr double HIT_NOTICE = 1.5;
	static constexpr double LOST_AFTER = 1.0;
	static constexpr double FELT_SPREAD = 2.0;
	static constexpr double SWITCH_REACTION = 0.5;
	static constexpr double ALERT_REACTION = 0.7;
	static constexpr double SOUND_REACTION = 0.9;
	static constexpr double HEARD_SPREAD = 2.5;
	static constexpr double STEP_SPREAD = 5.0;
	static constexpr double STEP_AIR_SPEED = 1.5;
	static constexpr int EAR_LIMIT = 64;
	static constexpr double SURPRISE_ANGLE = 90.0;
	// Constants of bot_targeting.gd.
	static constexpr double TARGET_MEMORY = 2.5;
	static constexpr double SWITCH_MARGIN = 0.35;
	static constexpr double SEEN_BONUS = 1.0;
	static constexpr double UNSEEN_LOSS = 0.5;
	static constexpr double TURN_LOSS = 0.4;
	static constexpr int INTEREST_LIMIT = 64;
	static constexpr double PEEL_TIME = 2.0;
	static constexpr double PEEL_CAP = 3.0;
	// Constants of bot_situation.gd.
	static constexpr double SITUATION_PERIOD = 0.3;
	static constexpr double SEEN_TIME = 2.5;
	static constexpr double GUESS_AHEAD = 0.5;
	// Constants of bot_squad.gd.
	static constexpr double CALLOUT_DELAY = 0.6;
	static constexpr double CALLOUT_LIFE = 4.0;
	static constexpr double HUMAN_PERIOD = 0.25;
	static constexpr double FOCUS_AGE = 3.0;
	// BotDeployables.Weight.
	static constexpr int WEIGHT_MINOR = 0;
	static constexpr int WEIGHT_PROBLEM = 1;
	static constexpr int WEIGHT_MAIN = 2;

private:
	// What one tick reads once: the pilot, its parts, and the facts no step of the tick changes.
	struct Tick {
		Object *pilot = nullptr;
		Node3D *body = nullptr;
		SceneTree *tree = nullptr;
		Object *senses = nullptr;
		Object *squad = nullptr;
		Object *difficulty = nullptr;
		Object *aim = nullptr;
		HeroBotAim *aim_core = nullptr;
		Object *tuning = nullptr;
		Vector3 at;
		double now = 0.0;
		bool skirmish = false;
		double engage_range = 0.0;
		Callable area;
		// Read on first use in the tick.
		bool eye_ready = false;
		Vector3 eye;
		bool doors_ready = false;
		Array doors;
		int64_t fog_users = 0;
		// The body's world does not change within a tick, like its eye.
		bool space_ready = false;
		PhysicsDirectSpaceState3D *space = nullptr;
	};

	ObjectID pilot_id;

	// Game scripts and constants, handed over by bot_pilot.gd.
	Ref<Script> bot_pilot;
	Ref<Script> contact_script;
	Ref<Script> deployables;
	Ref<Script> doors;
	Ref<Script> fog;
	Ref<Script> ears;
	Ref<Script> tuning_script;
	Ref<Script> level_nav;
	HeroBotKind is_character;
	HeroBotKind is_clone;
	HeroBotKind is_sniper;
	HeroBotKind is_payload_rules;
	// Character methods that hand off to the body's native cores.
	HeroBotCharacter character;
	PackedStringArray target_groups;
	double cam_stand_y = 1.5;

	// BotPilot.
	HeroBotField pilot_body{ "body" };
	HeroBotField pilot_difficulty{ "difficulty" };
	HeroBotField pilot_personality{ "personality" };
	HeroBotField pilot_senses{ "senses" };
	HeroBotField pilot_targeting{ "targeting" };
	HeroBotField pilot_situation{ "situation" };
	HeroBotField pilot_squad{ "squad" };
	HeroBotField pilot_calls{ "calls" };
	HeroBotField pilot_goal{ "goal" };
	HeroBotField pilot_tactics{ "tactics" };
	HeroBotField pilot_legs{ "legs" };
	HeroBotField pilot_aim{ "aim" };
	HeroBotField pilot_pain{ "pain" };
	HeroBotField pilot_hands{ "hands" };
	HeroBotField pilot_transit{ "transit" };
	HeroBotField pilot_skirmish{ "skirmish" };
	HeroBotField pilot_intent{ "intent" };
	HeroBotField pilot_target{ "target" };
	HeroBotField pilot_host_target{ "host_target" };
	HeroBotField pilot_engage_range{ "engage_range" };
	HeroBotField pilot_area{ "area" };
	HeroBotField pilot_eye_source{ "eye_source" };
	HeroBotField pilot_goal_left{ "_goal_left" };
	HeroBotField pilot_fought_at{ "_fought_at" };
	HeroBotField pilot_full_detail{ "full_detail" };
	HeroBotField pilot_help{ "_help" };
	HeroBotField pilot_help_until{ "_help_until" };
	HeroBotField pilot_help_left{ "_help_left" };
	HeroBotField pilot_transit_best{ "_transit_best" };
	HeroBotField pilot_transit_left{ "_transit_left" };
	HeroBotField pilot_transit_skips{ "_transit_skips" };
	// Character, and its status container.
	HeroBotField hero_is_dead{ "is_dead" };
	HeroBotField hero_invulnerable{ "invulnerable" };
	HeroBotField hero_body{ "body" };
	HeroBotField hero_status{ "status_container" };
	HeroBotField hero_scale{ "_body_scale" };
	HeroBotField status_revealed{ "_revealed" };
	HeroBotField status_marked{ "_marked" };
	// BotContact.
	HeroBotField contact_node{ "node" };
	HeroBotField contact_position{ "position" };
	HeroBotField contact_velocity{ "velocity" };
	HeroBotField contact_seen_at{ "seen_at" };
	HeroBotField contact_noticed_at{ "noticed_at" };
	HeroBotField contact_react_at{ "react_at" };
	HeroBotField contact_hurt_at{ "hurt_at" };
	HeroBotField contact_health{ "health" };
	HeroBotField contact_visible{ "visible" };
	HeroBotField contact_heard{ "heard" };
	HeroBotField contact_sound{ "sound" };
	HeroBotField contact_deployable{ "deployable" };
	// BotSenses.
	HeroBotField senses_contacts{ "contacts" };
	HeroBotField senses_deployables{ "deployables" };
	HeroBotField senses_left{ "_left" };
	HeroBotField senses_hit_seen{ "_hit_seen" };
	HeroBotField senses_heard_since{ "_heard_since" };
	HeroBotField senses_ears{ "_ears" };
	// BotTargeting.
	HeroBotField targeting_interest{ "_interest" };
	HeroBotField targeting_peel{ "_peel" };
	// BotSituation.
	HeroBotField situation_left{ "_left" };
	HeroBotField situation_allies_near{ "allies_near" };
	HeroBotField situation_enemies_near{ "enemies_near" };
	HeroBotField situation_pressure{ "pressure" };
	HeroBotField situation_alone{ "alone" };
	HeroBotField situation_caution{ "caution" };
	// BotSquad.
	HeroBotField squad_calls{ "_calls" };
	HeroBotField squad_tracks{ "_tracks" };
	HeroBotField squad_asks{ "_asks" };
	HeroBotField squad_last_call{ "_last_call" };
	HeroBotField squad_frame{ "_frame" };
	HeroBotField squad_humans_at{ "_humans_at" };
	HeroBotField squad_humans{ "_humans" };
	HeroBotField squad_members{ "members" };
	HeroBotField squad_sniper{ "_sniper" };
	HeroBotField squad_sniper_hunter{ "_sniper_hunter" };
	HeroBotField squad_sniper_until{ "_sniper_until" };
	// BotDifficulty and BotPersonality.
	HeroBotField difficulty_view_angle{ "view_angle" };
	HeroBotField difficulty_surprise{ "surprise_reaction" };
	HeroBotField difficulty_hearing{ "hearing" };
	HeroBotField difficulty_tactics_sense{ "tactics_sense" };
	HeroBotField difficulty_focus_low{ "focus_low" };
	HeroBotField difficulty_deployable_focus{ "deployable_focus" };
	HeroBotField personality_aggression{ "aggression" };
	// Other parts.
	HeroBotField hands_phase{ "_phase" };
	HeroBotField aim_core{ "_core" };
	HeroBotField legs_core{ "_core" };
	HeroBotField calls_left{ "_left" };
	HeroBotField tactics_job{ "_job" };
	HeroBotField goal_corridor{ "corridor" };
	HeroBotField goal_spot{ "spot" };
	HeroBotField goal_ark_way{ "ark_way" };
	HeroBotField transit_leg{ "_leg" };
	// BotTuning.
	HeroBotField tuning_ally_near_range{ "ally_near_range" };
	HeroBotField tuning_enemy_near_range{ "enemy_near_range" };
	HeroBotField tuning_caution_per_enemy{ "caution_per_enemy" };
	HeroBotField tuning_caution_alone{ "caution_alone" };
	HeroBotField tuning_shot_hear_range{ "shot_hear_range" };
	HeroBotField tuning_step_hear_range{ "step_hear_range" };
	HeroBotField tuning_step_speed{ "step_speed" };
	HeroBotField tuning_step_hearing{ "step_hearing" };
	HeroBotField tuning_hearing_busy{ "hearing_busy" };
	HeroBotField tuning_ear_hold{ "ear_hold" };
	HeroBotField tuning_target_near{ "target_near" };
	HeroBotField tuning_target_close{ "target_close" };
	HeroBotField tuning_target_hurting{ "target_hurting" };
	HeroBotField tuning_target_hurting_close{ "target_hurting_close" };
	HeroBotField tuning_target_pain{ "target_pain" };
	HeroBotField tuning_target_peel{ "target_peel" };
	HeroBotField tuning_target_sniper{ "target_sniper" };
	HeroBotField tuning_target_low{ "target_low" };
	HeroBotField tuning_target_focus{ "target_focus" };
	HeroBotField tuning_target_out_of_reach{ "target_out_of_reach" };
	HeroBotField tuning_target_heard{ "target_heard" };
	HeroBotField tuning_target_keep{ "target_keep" };
	HeroBotField tuning_call_reach{ "call_reach" };
	HeroBotField tuning_peel_range{ "peel_range" };
	HeroBotField tuning_critical_peel{ "critical_peel" };
	HeroBotField tuning_deploy_interest_time{ "deploy_interest_time" };
	HeroBotField tuning_target_main_deployable{ "target_main_deployable" };
	HeroBotField tuning_target_problem_deployable{ "target_problem_deployable" };
	HeroBotField tuning_target_minor_deployable{ "target_minor_deployable" };
	HeroBotField tuning_ark_keep_out{ "ark_keep_out" };

	// Snapshot of BotPilot._on_view: the camera of the screen and its frustum, once per physics frame.
	static inline uint64_t view_frame = UINT64_MAX;
	static inline ObjectID view_camera;
	static inline Vector<Plane> view_planes;

	Object *_pilot() const;
	bool _begin(Tick &r_tick);
	Object *_tuning();
	double _clock() const;
	Variant _new_contact(const Variant &p_node);

	// BotPilot.
	void _advance(double p_delta);
	bool _has_target(Object *p_pilot);
	bool _wants_full_detail(Tick &t);
	static bool _on_view(Node3D *p_node);
	Vector3 _eye(Tick &t);
	double _scaled(const Object *p_node, double p_height);
	Vector3 _chest_of(Node3D *p_node);
	Vector3 _head_of(Node3D *p_node);
	bool _allows(Tick &t, const Vector3 &p_point, double p_margin);
	Vector3 _aim_forward(Tick &t);
	bool _in_view(Tick &t, const Vector3 &p_point);
	bool _is_deployable(Node3D *p_node);
	bool _sees(Tick &t, Node3D *p_node);
	bool _clear_line(Tick &t, const Vector3 &p_from, const Vector3 &p_to);
	bool _doors_hide(Tick &t, const Vector3 &p_from, const Vector3 &p_to);
	bool _is_valid_enemy(Tick &t, const Variant &p_other);
	Array _enemy_candidates(Tick &t);
	Array _deployable_candidates(Tick &t);
	bool _busy_for_sounds(Tick &t);
	void _tick_transit(Tick &t, double p_delta);
	void _keep_off_ark(Tick &t);

	// BotSenses.
	bool _senses_tick(Tick &t, double p_delta);
	void _look_at(Tick &t, Dictionary &p_contacts, Node3D *p_node);
	void _look_at_deployable(Tick &t, Dictionary &p_deployables, Node3D *p_node);
	void _feel_hits(Tick &t, Dictionary &p_contacts, const Array &p_candidates);
	void _hear_shots(Tick &t, Dictionary &p_contacts, const Array &p_candidates);
	void _hear_steps(Tick &t, Dictionary &p_contacts, const Array &p_candidates);
	void _hear(Tick &t, Dictionary &p_contacts, Node3D *p_node, const Vector3 &p_spot, double p_spread);
	bool _notices(Tick &t, Node3D *p_node, double p_share, bool p_once);
	double _surprise(Tick &t, Node3D *p_node);
	bool _revealed(Tick &t, Node3D *p_node);
	bool _check_glint(Tick &t, Node3D *p_node);
	void _know(Tick &t, Dictionary &p_contacts, Node3D *p_node);
	void _hear_squad(Tick &t, Dictionary &p_contacts);
	void _forget(Tick &t);
	void _refresh(Tick &t, Object *p_contact, Node3D *p_node);
	Array _recent(Tick &t, double p_seconds);
	static double _age(double p_now, double p_seen_at) { return p_now - p_seen_at; }
	Vector3 _guess(Object *p_contact, double p_now, double p_reach);

	// BotTargeting.
	void _choose(Tick &t);
	double _score_of(Tick &t, Object *p_contact, bool p_hurting, Object *p_focus, Object *p_sniper, double p_reach, const Dictionary &p_peel, Object *p_target);
	Dictionary _read_peel(Tick &t);
	bool _cares_about(Tick &t, Object *p_targeting, Node3D *p_node, int p_kind);
	double _deployable_bonus(Tick &t, int p_kind);

	// BotSituation.
	void _situation_tick(Tick &t, double p_delta);

	// BotSquad.
	void _squad_update(Tick &t, Object *p_squad);
	void _squad_post(Tick &t, Object *p_squad, Object *p_contact);
	void _squad_track(Tick &t, Object *p_squad, const Variant &p_node, const Vector3 &p_spot);
	Array _squad_heard(Tick &t, Object *p_squad);
	Array _squad_humans(Object *p_squad);
	Array _squad_allies(Tick &t, Object *p_squad);
	int64_t _squad_asks_of(Object *p_squad, Object *p_ally);
	Object *_squad_focus(Tick &t, Object *p_squad);
	Object *_squad_sniper_for(Tick &t, Object *p_squad);

protected:
	static void _bind_methods();

public:
	// p_pilot is the BotPilot; p_classes maps class names to the game scripts and constants the core
	// reads (see bot_pilot.gd for the keys).
	void setup(Object *p_pilot, const Dictionary &p_classes);

	// BotPilot.tick().
	void tick(double p_delta);
	// BotTargeting.choose().
	void choose_target();
};
