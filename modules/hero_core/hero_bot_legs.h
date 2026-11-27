/**************************************************************************/
/*  hero_bot_legs.h                                                       */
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

#include "hero_fields.h"

#include "core/object/ref_counted.h"
#include "core/object/script_language.h"
#include "core/templates/hash_map.h"
#include "core/variant/variant.h"
#include "servers/navigation_3d/navigation_path_query_parameters_3d.h"
#include "servers/navigation_3d/navigation_path_query_result_3d.h"

class CharacterBody3D;

// Native core of the game's BotLegs (components/bot/bot_legs.gd): walks navmesh paths, jumps where the
// path climbs or the body sticks, strafes and hops in fights without stepping off ledges, and keeps a
// little room from allies. Holds all the leg state and runs every leg routine; what belongs to other
// game systems (the pilot, its input pad, plan, personality, aim, squad and situation, LevelNav,
// NavJump.air_time, CapturePoint, BotDoors and its keep rooms, SerpentCrawlSkill) is asked through the
// game's own scripts, in the same order as the GDScript class asks. Random rolls come from the global
// generator in the same order, and the math keeps the float/double steps of the script.
class HeroBotLegs : public RefCounted {
	GDCLASS(HeroBotLegs, RefCounted);

public:
	// Constants of bot_legs.gd.
	static constexpr double PATH_PERIOD = 0.4;
	static constexpr double UNREACHED_PERIOD = 1.2;
	static constexpr double REPLAN_MIN = 0.15;
	static constexpr double GOAL_JUMP = 6.0;
	static constexpr double GOAL_MOVED = 1.0;
	static constexpr double ARRIVE_RADIUS = 0.8;
	static constexpr double SEARCH_SCALE = 1.5;
	static constexpr double SEARCH_SLACK = 40.0;
	static constexpr double UNREACHED = 6.0;
	static constexpr double DEAD_END = 20.0;
	static constexpr double EXIT_REACH = 1.5;
	static constexpr double EXIT_RISE = 1.2;
	static constexpr double REOPEN_WAIT = 0.1;
	static constexpr double FLY_HOVER = 0.3;
	static constexpr double FLY_BAND = 0.4;
	static constexpr double FLY_STEEP = 1.5;
	static constexpr double FLY_NEAR = 3.0;
	static constexpr double FLY_RISE_SHARE = 0.25;
	static constexpr int FLY_LOOK_AHEAD = 6;
	static constexpr double FLY_SIGHT_LOW = 0.3;
	static constexpr double FLY_SIGHT_HIGH = 1.7;
	static constexpr double CORNER_RADIUS = 0.6;
	static constexpr double CORNER_REACH_SCALE = 2.0;
	static constexpr double KEEP_DETOUR = 1.4;
	static constexpr double KEEP_MARGIN = 1.15;
	static constexpr double PERCH_HEIGHT = 0.8;
	static constexpr double PERCH_RADIUS = 2.5;
	static constexpr double STEP_UP = 0.45;
	static constexpr double JUMP_REACH = 2.2;
	static constexpr double LEDGE_STEEPNESS = 1.2;
	static constexpr double LEAP_REACH = 0.9;
	static constexpr double LEAP_GAP = 1.6;
	static constexpr double RUN_UP = 3.0;
	static constexpr double LINK_CARE = 1.5;
	static constexpr double LEAP_PAST = 1.4;
	static constexpr double LEAP_EARLY = 0.5;
	static constexpr double EDGE_OFFSET = 0.55;
	static constexpr double LAND_MARGIN = 0.4;
	static constexpr double RUN_SLOWEST = 0.3;
	static constexpr double LEAP_SIDE = 0.8;
	static constexpr double LINE_BACK = 0.6;
	static constexpr double BRAKE_OVER = 1.15;
	static constexpr double LOOK_UP = 6.0;
	static constexpr double AIR_SLOP = 0.3;
	static constexpr double OVERSPEED_SLACK = 0.5;
	static constexpr double BRAKE_RATE = 30.0;
	static constexpr double BRAKE_SLACK = 0.5;
	static constexpr double RUN_ALIGN = 0.9;
	static constexpr double DROP_SLOW = 1.0;
	static constexpr double EDGE_AHEAD = 0.45;
	static constexpr double EDGE_DEPTH = 1.0;
	static constexpr double ATTEMPT_MISS = 2.5;
	static constexpr double ATTEMPT_DROP = 1.0;
	static constexpr double SETTLE_TIME = 1.2;
	static constexpr double STUCK_SPEED = 0.6;
	static constexpr double STUCK_TIME = 0.45;
	static constexpr double GIVE_UP_TIME = 2.0;
	static constexpr double WIGGLE_TIME = 0.5;
	static constexpr double WIGGLE_LOOK = 5.0;
	static constexpr int ESCAPE_GIVE_UPS = 2;
	static constexpr double ESCAPE_SPOT = 2.5;
	static constexpr double ESCAPE_WINDOW = 8.0;
	static constexpr double ESCAPE_REACH_MIN = 5.0;
	static constexpr double ESCAPE_REACH_MAX = 10.0;
	static constexpr double ESCAPE_TIME = 3.0;
	static constexpr int ESCAPE_TRIES = 8;
	static constexpr double ESCAPE_MIN_SHARE = 0.5;
	static constexpr double ESCAPE_SPREAD_BASE = 0.6;
	static constexpr double ESCAPE_SPREAD_STEP = 0.2;
	static constexpr double ESCAPE_PROBE_SCALE = 3.0;
	static constexpr double AVOID_TIME = 12.0;
	static constexpr double AVOID_RADIUS = 3.0;
	static constexpr double STALL_TIME = 4.0;
	static constexpr double PROGRESS_STEP = 1.5;
	static constexpr double PROGRESS_ROOM = 3.0;
	static constexpr double ESCAPE_HOPS = 1.5;
	static constexpr double FAR_GOAL = 12.0;
	static constexpr double STALL_SPOT = 3.0;
	static constexpr double STALL_WINDOW = 20.0;
	static constexpr double STALL_LINK_REACH = 3.0;
	static constexpr int STALL_MISSES = 6;
	static constexpr double SCRAMBLE_TIME = 1.4;
	static constexpr double BACKWARD_DOT = -0.3;
	static constexpr double TOWARD_DOT = 0.5;
	static constexpr double JUMP_REST = 0.6;
	static constexpr double SEPARATION = 4.0;
	static constexpr double SEPARATION_PUSH = 0.8;
	static constexpr double STRAFE_TIME_MIN = 0.25;
	static constexpr double STRAFE_TIME_MAX = 0.9;
	static constexpr double STRAFE_PAUSE_MIN = 0.05;
	static constexpr double STRAFE_PAUSE_MAX = 0.45;
	static constexpr double STRAFE_LEASH = 2.0;
	static constexpr double STRAFE_PAUSE_LEASH = 0.5;
	static constexpr double STRAFE_LEASH_PULL = 1.5;
	static constexpr double STRAFE_BUSY = 0.5;
	static constexpr double SAME_SIDE_CHANCE = 0.3;
	static constexpr double PROBE_AHEAD = 1.0;
	static constexpr double DROP_LIMIT = 1.6;
	static constexpr double HOP_CHANCE = 0.35;
	static constexpr double CROUCH_CHANCE = 0.2;
	static constexpr double CROUCH_TIME_MIN = 0.25;
	static constexpr double CROUCH_TIME_MAX = 0.6;
	static constexpr double TRAVEL_HOP_RATE = 0.25;
	static constexpr double LONG_LEG = 6.0;
	static constexpr uint32_t WORLD_MASK = 1;
	static constexpr double FLOOR_RAY_UP = 0.5;
	static constexpr double FLOOR_SEARCH_DEPTH = 3.0;
	static constexpr double EDGE_RAY_UP = 0.4;
	static constexpr double CHEST_HEIGHT = 1.0;
	static constexpr double BRAKE_CHECK_SHARE = 0.5;
	static constexpr double SAFE_REUSE_DOT = 0.9;
	static constexpr double STUCK_RECOVERY = 2.0;
	static constexpr double SAFE_PERIOD = 0.1;
	static constexpr double FORWARD_CONE = 0.6;
	static constexpr double FORWARD_LEAP_CONE = 0.97;
	static constexpr double SPRING_DRIFT = 0.78;
	static constexpr double SPRING_LEAD_MIN = 1.0;
	static constexpr double SPRING_LEAD_MAX = 5.0;
	static constexpr double SPRING_RISE_EXTRA = 0.35;
	static constexpr double SPRING_AIM = 4.0;
	static constexpr double SPRING_WAIT = 0.8;
	static constexpr double SPRING_NO_COIL = 0.2;
	static constexpr double SPRING_SLACK = 0.08;
	static constexpr double FORWARD_CLOSE = 3.0;

private:
	// The game side, handed over by the GDScript class.
	ObjectID pilot_id;
	Ref<Script> level_nav;
	Ref<Script> nav_jump;
	Ref<Script> capture_point;
	Ref<Script> bot_doors;
	Ref<Script> serpent_crawl;
	Ref<Script> bot_pilot;
	Ref<Script> keep_room_script;
	// Reads of the body and the aim that skip a script call: Character getters that hand off to the body
	// core or read the hero's data, and BotAim.forward(), which hands off to the aim core.
	mutable HeroField f_body_core{ "_body_core" };
	mutable HeroField f_hero{ "body" };
	mutable HeroField f_hero_data{ "data" };
	mutable HeroField f_data_is_flyer{ "is_flyer" };
	mutable HeroField f_aim_core{ "_core" };
	int kind_drop = 0;
	int kind_jump = 1;
	int kind_climb = 2;
	int kind_pad = 3;
	int kind_portal = 4;
	int kind_door = 5;
	double rise_gravity = 18.0;
	double fall_gravity = 25.2;
	double easy_speed = 5.0;
	double edge_inset = 1.2;
	int layer_walk = 1;
	int layer_hard = 2;
	int layer_leap = 32;

	// State of bot_legs.gd.
	bool given_up = false;
	bool travel_hops = false;
	bool unstick_hops = true;
	PackedVector3Array path;
	PackedInt32Array path_types;
	double nav_offset = 0.0;
	HashMap<int, int> link_kinds;
	HashMap<int, RID> link_rids;
	Vector3 wiggle;
	double wiggle_left = 0.0;
	Ref<NavigationPathQueryParameters3D> probe;
	Ref<NavigationPathQueryResult3D> probe_result;
	double safe_left = 0.0;
	Vector3 safe_move;
	bool safe_ok = true;
	Ref<NavigationPathQueryParameters3D> query;
	Ref<NavigationPathQueryResult3D> result;
	Ref<NavigationPathQueryParameters3D> check;
	Ref<NavigationPathQueryResult3D> check_result;
	int path_index = 0;
	Vector3 path_goal = Vector3(Math::INF, Math::INF, Math::INF);
	double path_left = 0.0;
	double path_age = Math::INF;
	bool path_unreached = false;
	bool launched = false;
	double spring_held = -1.0;
	Vector3 spring_way;
	Vector3 spring_exit;
	RID attempt_rid;
	Vector3 attempt_exit = Vector3(Math::INF, Math::INF, Math::INF);
	RID settle_rid;
	double settle_height = 0.0;
	double settle_left = 0.0;
	double fly_climb = 0.0;
	bool fly_held = false;
	double stuck_time = 0.0;
	int give_ups = 0;
	Vector3 give_up_spot = Vector3(Math::INF, Math::INF, Math::INF);
	double give_up_at = -Math::INF;
	Vector3 escape = Vector3(Math::INF, Math::INF, Math::INF);
	double escape_left = 0.0;
	Vector3 avoid = Vector3(Math::INF, Math::INF, Math::INF);
	double avoid_until = -Math::INF;
	Vector3 progress_goal = Vector3(Math::INF, Math::INF, Math::INF);
	double progress_best = Math::INF;
	Vector3 progress_spot = Vector3(Math::INF, Math::INF, Math::INF);
	double progress_time = 0.0;
	Vector3 stall_spot = Vector3(Math::INF, Math::INF, Math::INF);
	double stall_at = -Math::INF;
	Ref<RefCounted> ark_room;
	double jump_rest = 0.0;
	double strafe_side = 1.0;
	double strafe_left = 0.0;
	bool strafe_paused = false;
	double crouch_left = 0.0;
	// Steps of the last _write(), for the equivalence check.
	Vector3 dbg_in;
	Vector3 dbg_back;
	Vector3 dbg_keep;

	// Game side lookups.
	Object *_pilot() const;
	CharacterBody3D *_body() const;
	Object *_pilot_part(const StringName &p_name) const;
	double _clock() const;
	bool _forward_only() const;
	Vector3 _aim_forward() const;
	double _upright_move_speed(CharacterBody3D *p_body) const;
	bool _is_flyer(CharacterBody3D *p_body) const;
	void _input_hold(const StringName &p_action, bool p_held) const;
	void _input_tap(const StringName &p_action) const;
	void _input_move(const Vector2 &p_move) const;
	bool _ray_hits(CharacterBody3D *p_body, const Vector3 &p_from, const Vector3 &p_to, Vector3 *r_position = nullptr) const;
	static Vector3 _flat(const Vector3 &p_vector);

	// Routines of bot_legs.gd.
	void _next_strafe_leg(double p_amount);
	void _write(Vector3 p_direction);
	Vector3 _corner(const Vector3 &p_goal, double p_delta);
	double _nav_height() const;
	bool _leap(const Vector3 &p_corner);
	void _take_off(const Vector3 &p_corner, const Vector3 &p_exit);
	void _start_spring(const Vector3 &p_corner, const Vector3 &p_exit, const Vector3 &p_way, const Vector3 &p_offset, double p_along);
	double _spring_time(Object *p_skill, const Vector3 &p_exit, const Vector3 &p_from, double p_floor_y) const;
	void _tick_spring(double p_delta);
	void _end_spring();
	void _note_attempt(int p_index, const Vector3 &p_exit);
	void _judge_attempt();
	void _tick_settle(double p_delta);
	bool _edge_ahead(const Vector3 &p_way) const;
	bool _past_start(int p_index) const;
	bool _at_exit(int p_index) const;
	bool _jumped_for(int p_index) const;
	bool _starts_link(int p_index) const;
	bool _holds_link() const;
	void _skip_passed();
	bool _fly_line_clear(const Vector3 &p_corner) const;
	void _fly_toward(const Vector3 &p_corner, const Vector3 &p_toward);
	double _base_speed() const;
	bool _is_gap(int p_index) const;
	double _need_speed(const Vector3 &p_corner, const Vector3 &p_exit) const;
	Vector3 _flight_exit() const;
	Vector3 _air_steer(const Vector3 &p_exit) const;
	Vector3 _edge_brake(const Vector3 &p_run) const;
	bool _floor_at(const Vector3 &p_offset) const;
	double _fall_time(double p_height, double p_rise) const;
	double _drop_share(const Vector3 &p_corner) const;
	Vector3 _run_through(const Vector3 &p_corner) const;
	void _climb(const Vector3 &p_corner);
	void _check_stuck(double p_delta);
	void _tick_progress(double p_delta, const Vector3 &p_point, double p_gap);
	void _report_stalled_link() const;
	Vector3 _around_keep_out(const Vector3 &p_corner) const;
	Vector3 _off_keep_out(Vector3 p_direction) const;
	Array _keep_rooms() const;
	void _scramble();
	Vector3 _no_backing(const Vector3 &p_direction) const;
	void _note_give_up();
	Vector3 _escape_spot();
	bool _safe_cached(double p_delta, const Vector3 &p_direction);
	bool _safe(const Vector3 &p_direction) const;
	Vector3 _separate(const Vector3 &p_direction) const;
	Vector3 _floor_under(const Vector3 &p_point) const;
	int _int_kind(int p_index) const;

public:
	// Leg state by the script's variable names (without the underscore), for the equivalence check.
	Dictionary debug_state() const;

protected:
	static void _bind_methods();

public:
	// p_pilot is the BotPilot; p_classes maps class names to the game scripts and constants the legs read
	// (see bot_legs.gd for the keys).
	void setup(Object *p_pilot, const Dictionary &p_classes);

	void tick(double p_delta);
	bool go_to(const Vector3 &p_point, double p_delta, double p_arrive);
	bool go_straight(const Vector3 &p_point, double p_delta, double p_arrive);
	void strafe(double p_delta, const Vector3 &p_spot, const Vector3 &p_threat, double p_amount);
	Vector3 point_closer(const Vector3 &p_goal, double p_gain, double p_most);
	void hop();
	void crouch(double p_seconds);
	void stop();
	void reset();
	bool avoids(const Vector3 &p_point) const;
	void keep_out(const Vector3 &p_center, const Vector3 &p_way, const Vector2 &p_half);
	bool escaping() const { return escape_left > 0.0; }
	bool wiggling() const { return wiggle_left > 0.0; }
	PackedVector3Array path_to(const Vector3 &p_point);
	PackedVector3Array path_between(const Vector3 &p_from, const Vector3 &p_to);
	PackedVector3Array probe_path(const Vector3 &p_point, double p_reach);
	Vector3 leap_way() const;
	bool needs_every_frame() const;
	Vector3 heading(const Vector3 &p_goal) const;
	int layers() const;

	void set_given_up(bool p_value) { given_up = p_value; }
	bool get_given_up() const { return given_up; }
	void set_travel_hops(bool p_value) { travel_hops = p_value; }
	bool get_travel_hops() const { return travel_hops; }
	void set_unstick_hops(bool p_value) { unstick_hops = p_value; }
	bool get_unstick_hops() const { return unstick_hops; }

	HeroBotLegs();
};
