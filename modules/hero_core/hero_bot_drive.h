/**************************************************************************/
/*  hero_bot_drive.h                                                      */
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
#include "hero_bot_character.h"
#include "hero_bot_fields.h"
#include "hero_skill_core.h"

#include "core/object/ref_counted.h"
#include "core/variant/variant.h"

class CharacterBody3D;
class HeroBotAim;
class HeroBotHands;
class HeroBotLegs;
class Node3D;

// Native core of the intent driver of the game's BotPilot (components/bot/bot_pilot.gd): drive() with
// _drive_due() and _run_intent(), and every intent it runs (_fight, _retreat, _chase, _search, _support)
// with their shared helpers (the reload check, the heal and pack timer, the gun pick, the seal break, the
// rethink, the peek and cover, the stand, the walk, the hands with the shot lane, the look around, the
// objective stand with the ring around the ark and the held post, the hunt, the ping walk, the wander,
// the wait for the squad, track_target and the target queries). The state stays in the BotPilot variables,
// read and written in the order the script does; the core keeps nothing between calls.
//
// The parts run on their native cores when the scripts made them (BotHands, BotLegs, BotAim each keep a
// _core); else their GDScript runs. What belongs to other systems or to hero kits is asked of the game's
// scripts at the same points and in the same order: BotTactics.choose(), BotTransit.claim() (past its
// no-leg fast path), the squad's anchor(), hunt_spot(), callers(), allies() and others(), the pilot's
// hurt_ally(), walk_blocked(), roam_point(), sees() and in_enemy_smoke(), BotHeal.best(), the health pack
// methods, the routines (holds_legs) and the skill methods. Random draws come from the global generator
// in the same order; math keeps the float/double steps of the script.
class HeroBotDrive : public RefCounted {
	GDCLASS(HeroBotDrive, RefCounted);

	// What one drive reads once: the pilot, its parts and the clock. Nothing in a drive replaces these
	// objects (the pilot only swaps its parts in begin(), dispose() and the checks).
	struct Run {
		Object *pilot = nullptr;
		Node3D *body = nullptr;
		CharacterBody3D *mover = nullptr;
		Object *input = nullptr;
		Object *hands = nullptr;
		HeroBotHands *hands_core = nullptr;
		Object *legs = nullptr;
		HeroBotLegs *legs_core = nullptr;
		Object *aim = nullptr;
		HeroBotAim *aim_core = nullptr;
		Object *tactics = nullptr;
		Object *transit = nullptr;
		Object *goal = nullptr;
		Object *squad = nullptr;
		Object *senses = nullptr;
		Object *situation = nullptr;
		Object *retreat = nullptr;
		Object *pain = nullptr;
		Object *difficulty = nullptr;
		Object *personality = nullptr;
		Object *plan = nullptr;
		double now = 0.0;
		bool skirmish = false;
	};

	// Constants of bot_pilot.gd (read from the script in setup(), so a tuned constant reaches the core).
	// Vector2 constants hold floats, so their parts are read as the script reads them.
	struct Constants {
		double spot_margin = 1.0;
		double lane_period = 0.15;
		double lane_width = 0.6;
		double goal_first = 0.6;
		Vector2 goal_stay = Vector2(2.0, 4.0);
		int64_t goal_tries = 6;
		double ring_spacing = 3.0;
		double ring_snap = 1.5;
		double ring_pace = 3.0;
		double ring_near = 2.0;
		double ring_hop_degrees = 50.0;
		double ring_shift_degrees = 70.0;
		double hold_move = 3.0;
		double hold_near = 2.0;
		double sense_to_wait = 0.5;
		double under_fire_time = 2.0;
		double support_health = 0.75;
		double support_reach = 25.0;
		double ally_cache_time = 0.25;
		double tactics_ready_time = 0.5;
		double tactics_restart_gap = 4.0;
		double wander_radius = 5.0;
		double ally_help_reach = 4.0;
		Vector2 wander_stay = Vector2(2.0, 5.0);
		double hunt_leash = 6.0;
		double hunt_wait = 3.0;
		double hunt_walk = 4.0;
		double retry_think = 0.05;
		Vector2 gaze_hold = Vector2(0.9, 2.5);
		double gaze_threat_on_move = 0.3;
		double gaze_side = 0.25;
		Vector2 gaze_side_angle = Vector2(45.0, 110.0);
		double gaze_jitter = 18.0;
		double gaze_moving = 1.5;
		Vector2 peek_time = Vector2(1.2, 2.8);
		Vector2 peek_check = Vector2(0.8, 1.6);
		double spot_reach = 1.0;
		double chest_y = 1.1;
		double head_y = 1.62;
		double look_reach = 10.0;
		uint32_t world_mask = 1;
		double heal_seek = 0.6;
		double heal_urgent = 0.35;
		double heal_reach = 30.0;
		double heal_period = 0.5;
		double pack_health = 0.85;
		double pack_near = 6.0;
		double smoke_brave = 0.7;
		StringName interact_action = StringName("interact");
		double gun_period = 0.6;
		double gun_slack = 2.0;
		double gun_support_reach = 25.0;
		double seal_straight = 3.0;
		double seal_strike = 1.4;
		double seal_aim = 12.0;
		double seal_tap_period = 0.3;
		double forward_reach_scale = 2.0;
		double forward_reach_band = 4.0;
		int64_t drive_every = 2;
		int64_t drive_every_idle = 3;
		double notice_aim_share = 0.4;
		double home_ahead = 15.0;
		double near_count_age = 1.0;
		double near_count_guess = 0.5;
		double callout_guess_time = 1.5;
		double chase_reach = 1.5;
		double retreat_strafe_scale = 0.5;
		double idle_strafe_scale = 0.25;
		double fight_stand_scale = 0.5;
		double stand_reach_scale = 0.6;
		Vector2 think_jitter = Vector2(0.8, 1.2);
		double lane_muzzle = 0.5;
		double cover_peek_scale = 0.5;
		double cover_health = 0.4;
		double goal_reach_share = 0.8;
		double seal_walk_scale = 0.5;
		double seal_straight_scale = 0.8;
		double ping_arrive_scale = 2.0;
		double hunt_leash_cohesion = 1.5;
		double hunt_ahead_share = 0.5;
		double wander_anchor_scale = 1.5;
		double wander_roam_scale = 3.0;
		int64_t wander_tries = 4;
		double hunt_spread_share = 0.8;
		int64_t hunt_spread_tries = 3;
		double regroup_quiet = 4.0;
		// Other scripts: BotAim.RESPONSE, Character.CAM_STAND_Y, BotSquad, BotPush, PayloadSealLook.
		double aim_response = 14.0;
		double cam_stand_y = 1.5;
		double callout_delay = 0.6;
		double callout_life = 4.0;
		double flank_spread = 16.0;
		Vector2 tight_spread = Vector2(6.0, 13.0);
		double seal_reach = 1.5;
		double crystal_middle = 1.455;
		StringName pack_group = StringName("health_packs");
	};

	ObjectID pilot_id;
	Constants k;

	// Game scripts, handed over by bot_pilot.gd (drive_classes()).
	Ref<Script> bot_pilot;
	Ref<Script> doors_script;
	Ref<Script> fog_script;
	Ref<Script> tuning_script;
	Ref<Script> tick_rate_script;
	Ref<Script> character_script;
	Ref<Script> hero_input_script;
	const GDScript *character_gd = nullptr;
	HeroBotKind is_character;
	HeroStaticCall heal_best{ "best" };
	HeroStaticCall doors_planted{ "planted" };
	HeroStaticCall doors_shelters{ "shelters" };
	HeroStaticCall flow_is_setup{ "is_setup" };
	HeroStaticCall tuning_current{ "current" };
	HeroStaticCall tick_rate_stock{ "stock_rate" };
	HeroStaticCall deployables_aim_point{ "aim_point" };

	// Enums of the scripts, by name.
	int64_t intent_fight = 0;
	int64_t intent_retreat = 1;
	int64_t intent_chase = 2;
	int64_t intent_search = 3;
	int64_t intent_support = 4;
	int64_t gaze_ahead = 0;
	int64_t gaze_threat = 1;
	int64_t gaze_point = 2;
	int64_t mode_fight = 0;
	int64_t mode_retreat = 1;
	int64_t mode_support = 2;
	int64_t mode_hold = 3;
	int64_t cover_good = 0;
	int64_t cover_none = 1;
	int64_t mind_last_stand = 2;
	int64_t post_seal = -1;
	int64_t seal_open = 1;
	int64_t phase_idle = 0;
	int64_t phase_second = 4;
	int64_t phase_routine = 7;
	int64_t slot_primary = 0;
	int64_t slot_melee = 6;
	int64_t slot_ultimate = 5;
	Vector<StringName> action_names;
	// BotPilot._uses() of each intent, the typed lists the hands take.
	Array uses_fight;
	Array uses_retreat;
	Array uses_chase;
	Array uses_search;
	Array uses_support;
	StringName weapon_1{ "weapon_1" };
	StringName weapon_2{ "weapon_2" };

	// BotPilot.
	HeroBotField pilot_body{ "body" };
	HeroBotField pilot_input{ "input" };
	HeroBotField pilot_difficulty{ "difficulty" };
	HeroBotField pilot_personality{ "personality" };
	HeroBotField pilot_plan{ "plan" };
	HeroBotField pilot_senses{ "senses" };
	HeroBotField pilot_aim{ "aim" };
	HeroBotField pilot_legs{ "legs" };
	HeroBotField pilot_hands{ "hands" };
	HeroBotField pilot_transit{ "transit" };
	HeroBotField pilot_tactics{ "tactics" };
	HeroBotField pilot_retreat{ "retreat" };
	HeroBotField pilot_situation{ "situation" };
	HeroBotField pilot_pain{ "pain" };
	HeroBotField pilot_squad{ "squad" };
	HeroBotField pilot_skirmish{ "skirmish" };
	HeroBotField pilot_intent{ "intent" };
	HeroBotField pilot_target{ "target" };
	HeroBotField pilot_host_target{ "host_target" };
	HeroBotField pilot_travel_goal{ "travel_goal" };
	HeroBotField pilot_goal{ "goal" };
	HeroBotField pilot_roams{ "roams" };
	HeroBotField pilot_home{ "home" };
	HeroBotField pilot_home_yaw{ "home_yaw" };
	HeroBotField pilot_area{ "area" };
	HeroBotField pilot_eye_source{ "eye_source" };
	HeroBotField pilot_think_left{ "_think_left" };
	HeroBotField pilot_far_target{ "_far_target" };
	HeroBotField pilot_hiding{ "_hiding" };
	HeroBotField pilot_peek_left{ "_peek_left" };
	HeroBotField pilot_wander{ "_wander" };
	HeroBotField pilot_wander_left{ "_wander_left" };
	HeroBotField pilot_gaze{ "_gaze" };
	HeroBotField pilot_gaze_point{ "_gaze_point" };
	HeroBotField pilot_gaze_left{ "_gaze_left" };
	HeroBotField pilot_goal_stand{ "_goal_stand" };
	HeroBotField pilot_goal_stand_left{ "_goal_stand_left" };
	HeroBotField pilot_ring_angle{ "_ring_angle" };
	HeroBotField pilot_ring_radius{ "_ring_radius" };
	HeroBotField pilot_lane_left{ "_lane_left" };
	HeroBotField pilot_lane_open{ "_lane_open" };
	HeroBotField pilot_heal{ "_heal" };
	HeroBotField pilot_heal_left{ "_heal_left" };
	HeroBotField pilot_coin{ "_coin" };
	HeroBotField pilot_coin_left{ "_coin_left" };
	HeroBotField pilot_pack_hold{ "_pack_hold" };
	HeroBotField pilot_gun_left{ "_gun_left" };
	HeroBotField pilot_hunting{ "_hunting" };
	HeroBotField pilot_hunt_base{ "_hunt_base" };
	HeroBotField pilot_hunt_own{ "_hunt_own" };
	HeroBotField pilot_hunt_wait{ "_hunt_wait" };
	HeroBotField pilot_hunt_walk{ "_hunt_walk" };
	HeroBotField pilot_seal_tap_left{ "_seal_tap_left" };
	HeroBotField pilot_near_pack{ "_near_pack" };
	HeroBotField pilot_drive_phase{ "_drive_phase" };
	HeroBotField pilot_idle_phase{ "_idle_phase" };
	HeroBotField pilot_drive_owed{ "_drive_owed" };
	HeroBotField pilot_full_detail{ "full_detail" };
	HeroBotField pilot_hold_anchor{ "_hold_anchor" };
	HeroBotField pilot_hold_left{ "_hold_left" };
	HeroBotField pilot_regroup_until{ "_regroup_until" };
	HeroBotField pilot_rally{ "_rally" };
	HeroBotField pilot_join_spot{ "_join_spot" };
	HeroBotField pilot_glint_sniper{ "_glint_sniper" };
	HeroBotField pilot_glint_lens{ "_glint_lens" };
	HeroBotField pilot_glint_until{ "_glint_until" };
	HeroBotField pilot_glint_wary{ "_glint_wary" };
	HeroBotField pilot_help{ "_help" };
	HeroBotField pilot_help_until{ "_help_until" };
	HeroBotField pilot_ping_answered{ "_ping_answered" };
	HeroBotField pilot_ping_walk{ "_ping_walk" };
	HeroBotField pilot_ally_cache{ "_ally_cache" };
	HeroCall pilot_hurt_ally{ "hurt_ally" };
	HeroCall pilot_walk_blocked{ "walk_blocked" };
	HeroCall pilot_roam_point{ "roam_point" };
	HeroCall pilot_sees{ "sees" };
	HeroCall pilot_in_enemy_smoke{ "in_enemy_smoke" };
	HeroCall pilot_tick_coin{ "_tick_coin" };
	// TreasureCoin of an allied Aurin's Treasure Toss.
	HeroCall coin_is_takeable{ "is_takeable" };
	HeroCall coin_worth_detour{ "worth_detour" };
	HeroCall coin_spot{ "spot" };
	// BotHands and the running entry.
	HeroBotField hands_core_field{ "_core" };
	HeroBotField hands_phase{ "_phase" };
	HeroBotField hands_entry{ "entry" };
	HeroBotField hands_routine{ "_routine" };
	HeroBotField hands_aim_head{ "_aim_head" };
	HeroBotField entry_stand_still{ "stand_still" };
	HeroBotField entry_fights_while_open{ "fights_while_open" };
	HeroCall hands_maybe_reload{ "maybe_reload" };
	HeroCall hands_tick_cast{ "tick_cast" };
	HeroCall hands_fire{ "fire" };
	HeroCall hands_try_cast{ "try_cast" };
	HeroCall routine_holds_legs{ "holds_legs" };
	// BotLegs.
	HeroBotField legs_core_field{ "_core" };
	HeroBotField legs_given_up{ "given_up" };
	HeroCall legs_go_to{ "go_to" };
	HeroCall legs_go_straight{ "go_straight" };
	HeroCall legs_strafe{ "strafe" };
	HeroCall legs_stop{ "stop" };
	HeroCall legs_avoids{ "avoids" };
	HeroCall legs_leap_way{ "leap_way" };
	HeroCall legs_needs_every_frame{ "needs_every_frame" };
	HeroCall legs_heading{ "heading" };
	HeroCall legs_escaping{ "escaping" };
	HeroCall legs_wiggling{ "wiggling" };
	// BotAim.
	HeroBotField aim_core_field{ "_core" };
	HeroBotField aim_on_head{ "on_head" };
	HeroBotField aim_error_override{ "error_override" };
	HeroCall aim_look{ "look" };
	HeroCall aim_track{ "track" };
	HeroCall aim_on_wanted{ "on_wanted" };
	HeroCall aim_forward{ "forward" };
	// BotTactics and its Spot.
	HeroBotField tactics_spot{ "spot" };
	HeroBotField tactics_deferred{ "deferred" };
	HeroBotField tactics_waited{ "waited" };
	HeroBotField spot_position{ "position" };
	HeroBotField spot_cover{ "cover" };
	HeroCall tactics_choose{ "choose" };
	HeroBotField tactics_ready{ "_ready" };
	HeroBotField tactics_job{ "_job" };
	HeroBotField tactics_core_field{ "_core" };
	HeroCall tactics_begin{ "_begin" };
	HeroCall tactics_work{ "_work" };
	HeroBotField pick_mode{ "mode" };
	HeroBotField pick_threat{ "threat" };
	HeroBotField pick_ally{ "ally" };
	HeroBotField pick_picked{ "picked" };
	HeroBotField pick_started_at{ "started_at" };
	HeroBotField pick_finished_at{ "finished_at" };
	// BotTransit.
	HeroBotField transit_leg{ "_leg" };
	HeroBotField transit_refresh_left{ "_refresh_left" };
	HeroBotField transit_target{ "_target" };
	HeroBotField transit_plate_mode{ "_plate_mode" };
	HeroBotField transit_waiting_at{ "_waiting_at" };
	HeroBotField transit_list{ "_list" };
	HeroCall transit_claim{ "claim" };
	// BotObjective, BotPush and PayloadSeal.
	HeroBotField goal_spot{ "spot" };
	HeroBotField goal_reach{ "reach" };
	HeroBotField goal_urgency{ "urgency" };
	HeroBotField goal_paused{ "paused" };
	HeroBotField goal_direct{ "direct" };
	HeroBotField goal_hold{ "hold" };
	HeroBotField goal_watch{ "watch" };
	HeroBotField goal_clear{ "clear" };
	HeroBotField goal_way{ "way" };
	HeroBotField goal_critical{ "critical" };
	HeroBotField goal_push{ "push" };
	HeroBotField push_post{ "post" };
	HeroBotField push_seal{ "seal" };
	HeroBotField seal_state{ "state" };
	// BotSquad.
	HeroBotField squad_calls{ "_calls" };
	HeroBotField squad_flanker{ "flanker" };
	HeroBotField squad_spread{ "_spread" };
	HeroBotField squad_ping_spot{ "_ping_spot" };
	HeroBotField squad_ping_until{ "_ping_until" };
	HeroBotField squad_ping_serial{ "_ping_serial" };
	HeroCall squad_anchor{ "anchor" };
	HeroCall squad_hunt_spot{ "hunt_spot" };
	HeroCall squad_callers{ "callers" };
	HeroCall squad_allies{ "allies" };
	HeroCall squad_others{ "others" };
	// BotContact, BotSenses, BotSituation, BotRetreat and BotPain.
	HeroBotField contact_node{ "node" };
	HeroBotField contact_position{ "position" };
	HeroBotField contact_velocity{ "velocity" };
	HeroBotField contact_seen_at{ "seen_at" };
	HeroBotField contact_noticed_at{ "noticed_at" };
	HeroBotField contact_react_at{ "react_at" };
	HeroBotField contact_visible{ "visible" };
	HeroBotField contact_deployable{ "deployable" };
	HeroBotField senses_contacts{ "contacts" };
	HeroBotField situation_alone{ "alone" };
	HeroBotField retreat_mind{ "mind" };
	HeroCall pain_burst{ "burst" };
	// BotDifficulty, BotPersonality and BotSkillPlan.
	HeroBotField difficulty_think_period{ "think_period" };
	HeroBotField difficulty_strafe{ "strafe" };
	HeroBotField difficulty_trigger_slop{ "trigger_slop" };
	HeroBotField difficulty_cover_use{ "cover_use" };
	HeroBotField difficulty_tactics_sense{ "tactics_sense" };
	HeroBotField personality_cover_style{ "cover_style" };
	HeroBotField personality_patience{ "patience" };
	HeroBotField personality_aggression{ "aggression" };
	HeroBotField personality_cohesion{ "cohesion" };
	HeroBotField plan_forward_only{ "forward_only" };
	HeroBotField plan_preferred_range{ "preferred_range" };
	HeroBotField plan_alt_gun_range{ "alt_gun_range" };
	HeroBotField plan_alt_support_health{ "alt_support_health" };
	HeroBotField plan_ult_range{ "ult_range" };
	HeroBotField plan_ult_primary_range{ "ult_primary_range" };
	HeroBotField plan_alt_primary_range{ "alt_primary_range" };
	HeroBotField plan_primary_max_range{ "primary_max_range" };
	HeroBotField plan_alt_lead_speed{ "alt_lead_speed" };
	HeroBotField plan_primary_lead_speed{ "primary_lead_speed" };
	// Character, its loadout and skills.
	HeroBotField hero_is_dead{ "is_dead" };
	HeroBotField hero_skill_loadout{ "skill_loadout" };
	HeroBotField hero_body_core{ "_body_core" };
	HeroBotField hero_body_scale{ "_body_scale" };
	HeroBotField hero_recent_hits{ "_recent_hits" };
	HeroOverride o_health_fraction{ "health_fraction" };
	HeroOverride o_recent_hits{ "recent_hits" };
	HeroCall hero_health_fraction{ "health_fraction" };
	HeroCall hero_recent_hits_call{ "recent_hits" };
	// Character methods that hand off to the body's native cores.
	HeroBotCharacter character;
	HeroBotField loadout_skills{ "skills" };
	HeroBotField loadout_gun{ "gun" };
	HeroCall loadout_has_alt_gun{ "has_alt_gun" };
	HeroCall skill_is_in_use{ "is_in_use" };
	HeroCall skill_is_reloadable{ "is_reloadable" };
	HeroCall skill_reload_hud_active{ "reload_hud_active" };
	// Health packs, doors and the input pad.
	HeroCall pack_is_available{ "is_available" };
	HeroCall pack_can_use{ "can_use" };
	HeroCall pack_request_use{ "request_use" };
	StringName pack_hold_duration{ "hold_duration" };
	HeroCall door_blocks_line{ "blocks_line" };
	HeroBotField input_held{ "_held" };
	HeroBotField input_taps{ "_taps" };
	HeroCall input_hold_call{ "hold" };
	HeroCall input_tap_call{ "tap" };
	// BotTuning.
	HeroBotField tuning_pain_cover{ "pain_cover" };
	HeroBotField tuning_poor_hide{ "poor_hide" };
	HeroBotField tuning_spawn_heal_reach{ "spawn_heal_reach" };
	HeroBotField tuning_spawn_heal_health{ "spawn_heal_health" };
	HeroBotField tuning_ark_watch_fan{ "ark_watch_fan" };
	HeroBotField tuning_ark_stand_time{ "ark_stand_time" };
	HeroBotField tuning_ark_front_angle{ "ark_front_angle" };
	HeroBotField tuning_ark_back_angle{ "ark_back_angle" };
	HeroBotField tuning_ark_side_keep{ "ark_side_keep" };
	HeroBotField tuning_hold_repick{ "hold_repick" };
	HeroBotField tuning_hold_hide{ "hold_hide" };
	HeroBotField tuning_hold_peek{ "hold_peek" };
	HeroBotField tuning_seal_fight_health{ "seal_fight_health" };
	HeroBotField tuning_seal_fight_range{ "seal_fight_range" };
	HeroBotField tuning_join_gap{ "join_gap" };
	HeroBotField tuning_wait_scale{ "wait_scale" };
	HeroBotField tuning_ping_follow_reach{ "ping_follow_reach" };
	HeroBotField tuning_ping_follow{ "ping_follow" };
	HeroBotField tuning_support_call_reach{ "support_call_reach" };

	bool _begin(Run &r_run);
	Object *_tuning();
	const Array &_uses(int64_t p_intent) const;
	const StringName &_action_for(int64_t p_slot) const;
	static double _flat_length(const Vector3 &p_offset);

	// Parts: the native core when the part has one, else the part's script.
	bool _hands_busy(Run &r) { return r.hands && hands_phase.integer(r.hands) != phase_idle; }
	void _hands_maybe_reload(Run &r, bool p_engaged);
	bool _hands_tick_cast(Run &r, double p_delta);
	void _hands_fire(Run &r, double p_delta, bool p_on_target);
	bool _hands_try_cast(Run &r, const Array &p_uses, double p_delta);
	bool _hands_lets_fire(Run &r);
	bool _hands_holds_legs(Run &r);
	bool _legs_go_to(Run &r, const Vector3 &p_point, double p_delta, double p_arrive);
	bool _legs_go_straight(Run &r, const Vector3 &p_point, double p_delta, double p_arrive);
	void _legs_strafe(Run &r, double p_delta, const Vector3 &p_spot, const Vector3 &p_threat, double p_amount);
	void _legs_stop(Run &r);
	bool _legs_avoids(Run &r, const Vector3 &p_point);
	Vector3 _legs_leap_way(Run &r);
	bool _legs_needs_every_frame(Run &r);
	Vector3 _legs_heading(Run &r, const Vector3 &p_goal);
	bool _legs_escaping(Run &r);
	bool _legs_wiggling(Run &r);
	bool _legs_given_up(Run &r);
	void _legs_set_given_up(Run &r, bool p_value);
	double _aim_look(Run &r, const Vector3 &p_point, double p_delta);
	Vector3 _aim_forward(Run &r);
	bool _aim_on_wanted(Run &r, double p_slop);
	void _input_hold(Run &r, const StringName &p_action, bool p_down);
	void _input_tap(Run &r, const StringName &p_action);

	// Pilot queries.
	Vector3 _eye(Run &r);
	double _scaled(const Object *p_node, double p_height);
	Vector3 _chest_of(Node3D *p_node);
	bool _allows(Run &r, const Vector3 &p_point, double p_margin);
	bool _clear_line(Run &r, const Vector3 &p_from, const Vector3 &p_to);
	Array _planted_doors(Run &r);
	bool _has_target(Run &r);
	Node3D *_target_node(Run &r);
	bool _target_visible(Run &r);
	bool _can_fire(Run &r);
	double _target_distance(Run &r);
	Vector3 _target_feet(Run &r);
	Vector3 _target_point(Run &r, bool p_head);
	Vector3 _guess(Object *p_contact, double p_now, double p_reach);
	double _track_target(Run &r, double p_delta, double p_lead_speed, bool p_use_head);
	Vector3 _threat_point(Run &r);
	Vector3 _enemy_center(Object *p_squad);
	Array _squad_heard(Run &r);
	double _spread_for(Run &r);
	Vector3 _squad_anchor(Run &r);
	int64_t _enemies_near(Run &r, const Vector3 &p_point, double p_radius);
	bool _recent_empty(Run &r, double p_seconds);
	bool _under_fire(Run &r);
	double _health_fraction(Object *p_character);
	bool _walk_blocked(Run &r, const Vector3 &p_point);
	bool _goal_holds(Run &r, const Vector3 &p_point);
	bool _is_setup();
	Vector3 _nearest(Run &r, const Vector3 &p_point);
	Vector2 _fight_range(Run &r);
	double _primary_reach(Run &r);
	double _primary_lead(Run &r);
	bool _alt_gun(Run &r);
	bool _ult_running(Run &r);
	Object *_skill_at(Run &r, int64_t p_slot);
	Vector3 _sniper_lane(Run &r);
	bool _helping(Run &r);

	// BotPilot intents and their helpers.
	bool _drive_due(Run &r);
	void _run_intent(Run &r, double p_delta);
	void _fight(Run &r, double p_delta);
	bool _goal_over_fight(Run &r);
	void _retreat(Run &r, double p_delta);
	void _chase(Run &r, double p_delta);
	void _search(Run &r, double p_delta);
	void _support(Run &r, double p_delta);
	Object *_support_ally(Run &r);
	Variant _hurt_ally(Run &r, double p_min_reach, double p_max_reach, double p_below, bool p_sight);
	void _rethink(Run &r, int64_t p_mode, const Vector3 &p_threat);
	void _choose(Run &r, int64_t p_mode, const Vector3 &p_threat, Object *p_ally);
	void _set_think_after_choose(Run &r);
	void _move(Run &r, double p_delta, const Vector3 &p_stand, const Vector3 &p_threat);
	void _work_hands(Run &r, double p_delta, const Vector3 &p_threat);
	bool _lane_clear(Run &r, double p_delta, bool p_bodies);
	void _tick_peek(Run &r, double p_delta);
	bool _needs_cover(Run &r);
	Vector3 _stand_spot(Run &r);
	bool _holds_still(Run &r);
	void _tick_heal(Run &r, double p_delta);
	Object *_pack_in_reach(Run &r);
	Object *_pack_near(Run &r);
	void _tick_gun(Run &r, double p_delta);
	bool _wants_heal(Run &r);
	void _go_heal(Run &r, double p_delta);
	void _tick_coin(Run &r, double p_delta);
	bool _wants_coin(Run &r);
	void _go_coin(Run &r, double p_delta);
	bool _regroups(Run &r);
	bool _quiet_goal_held(Run &r);
	void _hold_rally(Run &r, double p_delta);
	Vector3 _search_lead(Run &r);
	void _go_objective(Run &r, double p_delta);
	Vector3 _objective_watch(Run &r);
	Vector3 _ring_stand(Run &r);
	void _roll_ring(Run &r);
	bool _ring_crowded(Run &r, const Vector3 &p_point);
	Vector3 _ring_walk(Run &r, const Vector3 &p_stand);
	double _ring_angle_of(Run &r, const Vector3 &p_point);
	Vector3 _ring_point(Run &r, double p_angle, double p_radius);
	bool _waits_for_team(Run &r, double p_delta, const Vector3 &p_toward);
	void _hold_for_squad(Run &r, double p_delta);
	Vector3 _goal_offset(Run &r);
	void _hold_post(Run &r, double p_delta);
	void _tick_hold_peek(Run &r, double p_delta);
	bool _break_seal(Run &r, double p_delta);
	bool _transit_claim(Run &r, double p_delta);
	Vector3 _hunt_spot(Run &r);
	Vector3 _own_hunt(Run &r, const Vector3 &p_hunt);
	void _go_help(Run &r, double p_delta);
	Vector3 _pinged_spot(Run &r);
	void _go_hunt(Run &r, double p_delta, const Vector3 &p_hunt);
	bool _waits_for_squad(Run &r, double p_delta, const Vector3 &p_hunt);
	Vector3 _wander_goal(Run &r, double p_delta);
	bool _looks_ahead(Run &r);
	bool _forward_far(Run &r);
	void _look_around(Run &r, double p_delta, const Vector3 &p_threat, bool p_pace = false);
	bool _wants_walk(Run &r);
	void _roll_gaze(Run &r, const Vector3 &p_threat, bool p_moving);
	Vector3 _ahead_point(Run &r);

protected:
	static void _bind_methods();

public:
	// p_pilot is the BotPilot; p_classes maps class names to the game scripts the core reads (see
	// bot_pilot.gd drive_classes()).
	void setup(Object *p_pilot, const Dictionary &p_classes);

	// BotPilot.drive().
	void drive(double p_delta);
	// BotPilot._run_intent(), for the checks.
	void run_intent(double p_delta);
	// BotPilot.track_target().
	double track_target(double p_delta, double p_lead_speed, bool p_use_head);
};
