/**************************************************************************/
/*  hero_bot_legs.cpp                                                     */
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

#include "hero_bot_legs.h"

#include "hero_body_core.h"
#include "hero_bot_aim.h"

#include "core/object/class_db.h"
#include "core/variant/variant_utility.h"
#include "scene/3d/physics/character_body_3d.h"
#include "scene/main/scene_tree.h"
#include "scene/resources/3d/world_3d.h"
#include "servers/navigation_3d/navigation_server_3d.h"
#include "servers/physics_3d/physics_server_3d.h"

// Each routine below is the routine of the same name in bot_legs.gd, line for line. The math goes
// through VariantUtilityFunctions (the functions behind the GDScript utilities), GDScript `float`
// values are doubles, vectors hold real_t, and each vector-scalar product is its own step. Vector2
// constants of the script hold floats, so F() narrows those the same way.
using VU = VariantUtilityFunctions;

static constexpr double F(double p_value) {
	return (double)(float)p_value;
}

static const Vector3 UP(0, 1, 0);
static const Vector3 DOWN(0, -1, 0);
static const Vector3 VECTOR3_INF(Math::INF, Math::INF, Math::INF);

static const StringName &_crouch_action() {
	static const StringName name = "fly_down";
	return name;
}

static const StringName &_jump_action() {
	static const StringName name = "jump";
	return name;
}

HeroBotLegs::HeroBotLegs() {
	probe.instantiate();
	probe_result.instantiate();
	query.instantiate();
	result.instantiate();
	check.instantiate();
	check_result.instantiate();
}

#pragma region Game side

void HeroBotLegs::setup(Object *p_pilot, const Dictionary &p_classes) {
	ERR_FAIL_NULL(p_pilot);
	pilot_id = p_pilot->get_instance_id();
	level_nav = p_classes.get("LevelNav", Variant());
	nav_jump = p_classes.get("NavJump", Variant());
	capture_point = p_classes.get("CapturePoint", Variant());
	bot_doors = p_classes.get("BotDoors", Variant());
	serpent_crawl = p_classes.get("SerpentCrawlSkill", Variant());
	bot_pilot = p_classes.get("BotPilot", Variant());
	keep_room_script = p_classes.get("BotKeepRoom", Variant());
	kind_drop = p_classes.get("KIND_DROP", 0);
	kind_jump = p_classes.get("KIND_JUMP", 1);
	kind_climb = p_classes.get("KIND_CLIMB", 2);
	kind_pad = p_classes.get("KIND_PAD", 3);
	kind_portal = p_classes.get("KIND_PORTAL", 4);
	kind_door = p_classes.get("KIND_DOOR", 5);
	rise_gravity = p_classes.get("RISE_GRAVITY", 18.0);
	fall_gravity = p_classes.get("FALL_GRAVITY", 25.2);
	easy_speed = p_classes.get("EASY_SPEED", 5.0);
	edge_inset = p_classes.get("EDGE_INSET", 1.2);
	layer_walk = p_classes.get("LAYER_WALK", 1);
	layer_hard = p_classes.get("LAYER_HARD", 2);
	layer_leap = p_classes.get("LAYER_LEAP", 32);

	// _init() of bot_legs.gd, in its order.
	strafe_side = VU::randf() < 0.5 ? -1.0 : 1.0;
	// Links tell their kind through the RID, and big maps need a search with no polygon cap.
	query->set_metadata_flags(NavigationPathQueryParameters3D::PATH_METADATA_INCLUDE_TYPES | NavigationPathQueryParameters3D::PATH_METADATA_INCLUDE_RIDS);
	query->set_path_search_max_polygons(0);
	probe->set_path_search_max_polygons(0);
	check->set_path_search_max_polygons(0);
}

Object *HeroBotLegs::_pilot() const {
	return ObjectDB::get_instance(pilot_id);
}

CharacterBody3D *HeroBotLegs::_body() const {
	Object *pilot = _pilot();
	return pilot ? Object::cast_to<CharacterBody3D>(pilot->get(SNAME("body")).get_validated_object()) : nullptr;
}

Object *HeroBotLegs::_pilot_part(const StringName &p_name) const {
	Object *pilot = _pilot();
	return pilot ? pilot->get(p_name).get_validated_object() : nullptr;
}

double HeroBotLegs::_clock() const {
	return bot_pilot.is_valid() ? (double)bot_pilot->get(SNAME("clock")) : 0.0;
}

bool HeroBotLegs::_forward_only() const {
	Object *plan = _pilot_part(SNAME("plan"));
	return plan && (bool)plan->get(SNAME("forward_only"));
}

// aim.forward(): BotAim.forward() hands off to its native core when the aim runs on one.
Vector3 HeroBotLegs::_aim_forward() const {
	Object *aim = _pilot_part(SNAME("aim"));
	if (!aim) {
		return Vector3();
	}
	HeroBotAim *core = Object::cast_to<HeroBotAim>(f_aim_core.read_object(aim));
	if (core) {
		return core->forward();
	}
	return aim->call(SNAME("forward"));
}

// Character.upright_move_speed: the getter hands off to the body core when the body has one.
double HeroBotLegs::_upright_move_speed(CharacterBody3D *p_body) const {
	HeroBodyCore *core = Object::cast_to<HeroBodyCore>(f_body_core.read_object(p_body));
	if (core) {
		return core->upright_move_speed();
	}
	return p_body->get(SNAME("upright_move_speed"));
}

// Character.is_flyer: `body.is_flyer if body else false`, and Hero.is_flyer is `data.is_flyer if data
// else false`. Read straight on a Character that has its body core (as HeroBodyCore reads it), else
// through the getters.
bool HeroBotLegs::_is_flyer(CharacterBody3D *p_body) const {
	if (Object::cast_to<HeroBodyCore>(f_body_core.read_object(p_body))) {
		Object *hero = f_hero.read_object(p_body);
		Object *data = hero ? f_hero_data.read_object(hero) : nullptr;
		return data ? (bool)f_data_is_flyer.read(data) : false;
	}
	return p_body->get(SNAME("is_flyer"));
}

void HeroBotLegs::_input_hold(const StringName &p_action, bool p_held) const {
	Object *input = _pilot_part(SNAME("input"));
	if (input) {
		input->call(SNAME("hold"), p_action, p_held);
	}
}

void HeroBotLegs::_input_tap(const StringName &p_action) const {
	Object *input = _pilot_part(SNAME("input"));
	if (input) {
		input->call(SNAME("tap"), p_action);
	}
}

void HeroBotLegs::_input_move(const Vector2 &p_move) const {
	Object *input = _pilot_part(SNAME("input"));
	if (input) {
		input->set(SNAME("move"), p_move);
	}
}

// PhysicsRayQueryParameters3D.create(from, to) with the world mask, as bot_legs.gd builds its rays.
bool HeroBotLegs::_ray_hits(CharacterBody3D *p_body, const Vector3 &p_from, const Vector3 &p_to, Vector3 *r_position) const {
	Ref<World3D> world = p_body->get_world_3d();
	PhysicsDirectSpaceState3D *space = world.is_valid() ? world->get_direct_space_state() : nullptr;
	ERR_FAIL_NULL_V(space, false);
	PhysicsDirectSpaceState3D::RayParameters params;
	params.from = p_from;
	params.to = p_to;
	params.collision_mask = WORLD_MASK;
	PhysicsDirectSpaceState3D::RayResult ray_result;
	if (!space->intersect_ray(params, ray_result)) {
		return false;
	}
	if (r_position) {
		*r_position = ray_result.position;
	}
	return true;
}

Vector3 HeroBotLegs::_flat(const Vector3 &p_vector) {
	return Vector3(p_vector.x, 0.0, p_vector.z);
}

int HeroBotLegs::_int_kind(int p_index) const {
	const int *kind = link_kinds.getptr(p_index);
	return kind ? *kind : -1;
}

#pragma endregion

#pragma region Public routines

// Counts down the jump rest and works the crouch key. The pilot calls this every frame.
void HeroBotLegs::tick(double p_delta) {
	jump_rest = VU::maxf(jump_rest - p_delta, 0.0);
	crouch_left = VU::maxf(crouch_left - p_delta, 0.0);
	if (spring_held >= 0.0) {
		_tick_spring(p_delta);
	}

	CharacterBody3D *body = _body();
	ERR_FAIL_NULL(body);
	// The next gap link waits for its own take-off once the bot stands again after the jump.
	if (jump_rest <= 0.0 && body->is_on_floor()) {
		launched = false;
		_judge_attempt();
	}

	if (settle_left > 0.0) {
		_tick_settle(p_delta);
	}

	_input_hold(_crouch_action(), crouch_left > 0.0 || fly_climb < 0.0);
	// A flyer climbs on the held jump key. The key lets go once the climb ends, so taps stay free.
	const bool climbs = fly_climb > 0.0;
	if (climbs || fly_held) {
		_input_hold(_jump_action(), climbs);
	}

	fly_held = climbs;
	fly_climb = 0.0;
}

bool HeroBotLegs::go_to(const Vector3 &p_point, double p_delta, double p_arrive) {
	CharacterBody3D *body = _body();
	ERR_FAIL_NULL_V(body, false);
	Vector3 point = p_point;
	const bool is_escaping = escape_left > 0.0;
	if (is_escaping) {
		escape_left -= p_delta;
		point = escape;
		if ((double)_flat(point - body->get_global_position()).length() <= CORNER_RADIUS * CORNER_REACH_SCALE) {
			escape_left = 0.0;
		}
	}

	const Vector3 flat = _flat(point - body->get_global_position());
	if (!is_escaping && (double)flat.length() <= p_arrive) {
		stop();
		stuck_time = 0.0;
		return true;
	}

	_tick_progress(p_delta, point, flat.length());
	// A bot walking away from a stuck goal jumps now and then, like a player trying to get loose.
	if (is_escaping && body->is_on_floor() && jump_rest <= 0.0 && VU::randf() < ESCAPE_HOPS * p_delta) {
		hop();
	}

	if (wiggle_left > 0.0) {
		wiggle_left -= p_delta;
		_write(wiggle);
		if (body->is_on_floor() && jump_rest <= 0.0) {
			hop();
		}

		return false;
	}

	const Vector3 corner = _around_keep_out(_corner(point, p_delta));
	Vector3 toward = _flat(corner - body->get_global_position());
	if ((double)toward.length_squared() < 0.0001) {
		toward = flat;
	}

	if (_is_flyer(body)) {
		_fly_toward(corner, toward);
		_check_stuck(p_delta);
		return false;
	}

	// The run to a gap jump keeps on the line of the link, so squad room never bends the run.
	const Vector3 run = _run_through(corner);
	const Vector3 brake = _edge_brake(run);
	const Vector3 flight = _flight_exit();
	if (flight != VECTOR3_INF) {
		_write(_air_steer(flight));
	} else if (brake != Vector3()) {
		_write(brake);
	} else if (run != Vector3()) {
		_write(run);
	} else {
		// The script evaluates the separation before the drop share; C++ leaves the operand order open.
		const Vector3 separated = _separate(toward.normalized());
		_write(separated * (real_t)_drop_share(corner));
	}

	if (!_leap(corner)) {
		_climb(corner);
	}

	_check_stuck(p_delta);
	if (travel_hops && (double)toward.length() > LONG_LEG && body->is_on_floor()) {
		Object *personality = _pilot_part(SNAME("personality"));
		const double rate = TRAVEL_HOP_RATE * (personality ? (double)personality->get(SNAME("jumpiness")) : 0.0);
		if (VU::randf() < rate * p_delta) {
			hop();
		}
	}

	return false;
}

bool HeroBotLegs::go_straight(const Vector3 &p_point, double p_delta, double p_arrive) {
	CharacterBody3D *body = _body();
	ERR_FAIL_NULL_V(body, false);
	const Vector3 flat = _flat(p_point - body->get_global_position());
	if ((double)flat.length() <= p_arrive) {
		stop();
		stuck_time = 0.0;
		return true;
	}

	_write(_separate(flat.normalized()));
	_check_stuck(p_delta);
	return false;
}

void HeroBotLegs::strafe(double p_delta, const Vector3 &p_spot, const Vector3 &p_threat, double p_amount) {
	CharacterBody3D *body = _body();
	ERR_FAIL_NULL(body);
	if (_forward_only()) {
		const Vector3 toward = _flat(p_threat - body->get_global_position());
		if ((double)toward.length() > FORWARD_CLOSE) {
			_write(toward.normalized());
			// A wall on the straight line counts as a stall, so the hero turns and walks around.
			_tick_progress(p_delta, p_threat, toward.length());
		} else {
			stop();
		}

		return;
	}

	strafe_left -= p_delta;
	if (strafe_left <= 0.0) {
		_next_strafe_leg(p_amount);
	}

	const Vector3 offset = _flat(body->get_global_position() - p_spot);
	if (strafe_paused || p_amount <= 0.0) {
		if ((double)offset.length() > STRAFE_LEASH * STRAFE_PAUSE_LEASH) {
			_write(-offset.normalized());
		} else {
			stop();
		}

		return;
	}

	Vector3 away = _flat(body->get_global_position() - p_threat);
	if ((double)away.length_squared() < 0.0001) {
		away = body->get_global_basis().get_column(2);
	}

	const Vector3 right = UP.cross(away.normalized());
	Vector3 move = right * (real_t)strafe_side;
	if ((double)offset.length() > STRAFE_LEASH) {
		move = (move - offset.normalized() * (real_t)STRAFE_LEASH_PULL).normalized();
	}

	if (!_safe_cached(p_delta, move)) {
		strafe_side = -strafe_side;
		move = -move;
		safe_left = 0.0;
		if (!_safe_cached(p_delta, move)) {
			move = Vector3();
		}
	}

	_write(move != Vector3() ? _separate(move) : move);
}

Vector3 HeroBotLegs::point_closer(const Vector3 &p_goal, double p_gain, double p_most) {
	CharacterBody3D *body = _body();
	ERR_FAIL_NULL_V(body, VECTOR3_INF);
	const RID map = body->get_world_3d()->get_navigation_map();
	NavigationServer3D *nav = NavigationServer3D::get_singleton();
	if (nav->map_get_iteration_id(map) == 0) {
		return VECTOR3_INF;
	}

	const Vector<Vector3> walk = nav->map_get_path(map, body->get_global_position(), p_goal, true, layers());
	if (walk.size() < 2) {
		return VECTOR3_INF;
	}

	const double wanted = (double)body->get_global_position().distance_to(p_goal) - p_gain;
	double walked = 0.0;
	for (int index = 1; index < walk.size(); index++) {
		walked += walk[index - 1].distance_to(walk[index]);
		if ((double)walk[index].distance_to(p_goal) <= wanted || walked >= p_most) {
			return _floor_under(walk[index]);
		}
	}

	return _floor_under(walk[walk.size() - 1]);
}

// Floor under p_point, which may float over the floor on the navmesh, or p_point with no floor.
Vector3 HeroBotLegs::_floor_under(const Vector3 &p_point) const {
	CharacterBody3D *body = _body();
	ERR_FAIL_NULL_V(body, p_point);
	Vector3 position;
	if (_ray_hits(body, p_point + UP * (real_t)FLOOR_RAY_UP, p_point + DOWN * (real_t)FLOOR_SEARCH_DEPTH, &position)) {
		return position;
	}
	return p_point;
}

void HeroBotLegs::hop() {
	// A forward only hero has no tap jump. The jump key coils the tail, and a tap coils for nothing and slows her.
	if (jump_rest > 0.0 || _forward_only()) {
		return;
	}

	jump_rest = JUMP_REST;
	_input_tap(_jump_action());
}

void HeroBotLegs::crouch(double p_seconds) {
	crouch_left = VU::maxf(crouch_left, p_seconds);
}

void HeroBotLegs::stop() {
	_input_move(Vector2());
}

void HeroBotLegs::reset() {
	path = PackedVector3Array();
	path_types = PackedInt32Array();
	path_index = 0;
	path_goal = VECTOR3_INF;
	path_left = 0.0;
	path_age = Math::INF;
	path_unreached = false;
	launched = false;
	// A death in the middle of a jump counts as a miss, so a deadly jump closes for the bot.
	if (attempt_exit != VECTOR3_INF && level_nav.is_valid()) {
		level_nav->call(SNAME("report_link"), attempt_rid, false);
	}

	if (settle_left > 0.0 && level_nav.is_valid()) {
		level_nav->call(SNAME("report_link"), settle_rid, false);
	}

	attempt_exit = VECTOR3_INF;
	settle_left = 0.0;
	stuck_time = 0.0;
	given_up = false;
	crouch_left = 0.0;
	give_ups = 0;
	give_up_spot = VECTOR3_INF;
	escape_left = 0.0;
	avoid_until = -Math::INF;
	progress_goal = VECTOR3_INF;
	progress_time = 0.0;
}

bool HeroBotLegs::avoids(const Vector3 &p_point) const {
	if (_clock() >= avoid_until) {
		return false;
	}

	return (double)_flat(p_point - avoid).length() <= AVOID_RADIUS;
}

void HeroBotLegs::keep_out(const Vector3 &p_center, const Vector3 &p_way, const Vector2 &p_half) {
	if (p_center == VECTOR3_INF) {
		ark_room.unref();
		return;
	}

	if (ark_room.is_null() && keep_room_script.is_valid()) {
		ark_room = keep_room_script->call(SNAME("new"));
	}

	if (ark_room.is_valid()) {
		ark_room->call(SNAME("set_room"), p_center, p_way, p_half);
	}
}

PackedVector3Array HeroBotLegs::path_to(const Vector3 &p_point) {
	CharacterBody3D *body = _body();
	ERR_FAIL_NULL_V(body, PackedVector3Array());
	probe->set_map(body->get_world_3d()->get_navigation_map());
	probe->set_start_position(body->get_global_position());
	probe->set_target_position(p_point);
	probe->set_navigation_layers(layers());
	NavigationServer3D::get_singleton()->query_path(probe, probe_result);
	return probe_result->get_path();
}

PackedVector3Array HeroBotLegs::path_between(const Vector3 &p_from, const Vector3 &p_to) {
	CharacterBody3D *body = _body();
	ERR_FAIL_NULL_V(body, PackedVector3Array());
	probe->set_map(body->get_world_3d()->get_navigation_map());
	probe->set_start_position(p_from);
	probe->set_target_position(p_to);
	probe->set_navigation_layers(layers());
	NavigationServer3D::get_singleton()->query_path(probe, probe_result);
	return probe_result->get_path();
}

PackedVector3Array HeroBotLegs::probe_path(const Vector3 &p_point, double p_reach) {
	CharacterBody3D *body = _body();
	ERR_FAIL_NULL_V(body, PackedVector3Array());
	check->set_map(body->get_world_3d()->get_navigation_map());
	check->set_start_position(body->get_global_position());
	check->set_target_position(p_point);
	check->set_navigation_layers(layers());
	check->set_path_search_max_distance(p_reach);
	NavigationServer3D::get_singleton()->query_path(check, check_result);
	return check_result->get_path();
}

Vector3 HeroBotLegs::leap_way() const {
	CharacterBody3D *body = _body();
	ERR_FAIL_NULL_V(body, Vector3());
	if (_is_flyer(body)) {
		return Vector3();
	}

	const Vector3 flight = _flight_exit();
	if (flight != VECTOR3_INF) {
		const Vector3 to = _flat(flight - body->get_global_position());
		return (double)to.length_squared() > 0.01 ? to.normalized() : Vector3();
	}

	// The coil holds the look on the jump.
	if (spring_held >= 0.0) {
		return spring_way;
	}

	if (!_holds_link()) {
		return Vector3();
	}

	const Vector3 corner = path[path_index];
	const Vector3 way = _flat(path[path_index + 1] - corner).normalized();
	if ((double)_flat(body->get_global_position() - corner).dot(way) < -LOOK_UP) {
		return Vector3();
	}

	return way;
}

bool HeroBotLegs::needs_every_frame() const {
	if (_flight_exit() != VECTOR3_INF) {
		return true;
	}

	if (!_starts_link(path_index)) {
		return false;
	}

	CharacterBody3D *body = _body();
	ERR_FAIL_NULL_V(body, false);
	const Vector3 corner = path[path_index];
	return (double)_flat(corner - body->get_global_position()).length() <= RUN_UP + LINK_CARE;
}

Vector3 HeroBotLegs::heading(const Vector3 &p_goal) const {
	CharacterBody3D *body = _body();
	ERR_FAIL_NULL_V(body, p_goal);
	if (wiggling()) {
		return body->get_global_position() + wiggle * (real_t)WIGGLE_LOOK;
	}

	Vector3 goal = p_goal;
	if (escaping()) {
		goal = escape;
	}

	// The look follows the detour around the room kept out, so a forward only hero walks the detour too.
	if ((double)path_goal.distance_squared_to(goal) > GOAL_MOVED * GOAL_MOVED || path_index >= path.size()) {
		return _around_keep_out(goal);
	}

	return _around_keep_out(path[path_index]);
}

#pragma endregion

#pragma region Walk

void HeroBotLegs::_next_strafe_leg(double p_amount) {
	const bool stops = !strafe_paused && VU::randf() > p_amount;
	strafe_paused = stops;
	if (stops) {
		strafe_left = VU::randf_range(F(STRAFE_PAUSE_MIN), F(STRAFE_PAUSE_MAX));
		return;
	}

	if (VU::randf() > SAME_SIDE_CHANCE) {
		strafe_side = -strafe_side;
	}

	const double busy = VU::lerpf(1.0, STRAFE_BUSY, p_amount);
	strafe_left = VU::randf_range(F(STRAFE_TIME_MIN), F(STRAFE_TIME_MAX)) * busy;
	Object *personality = _pilot_part(SNAME("personality"));
	const double jumpiness = (personality ? (double)personality->get(SNAME("jumpiness")) : 0.0) * p_amount;
	if (VU::randf() < HOP_CHANCE * jumpiness) {
		hop();
	} else if (VU::randf() < CROUCH_CHANCE * jumpiness) {
		crouch(VU::randf_range(F(CROUCH_TIME_MIN), F(CROUCH_TIME_MAX)));
	}
}

// Sets the move keys from a flat world direction. A forward only hero walks forward while the look
// points near the direction, and waits for the turn otherwise. No bot backs into the enemy.
void HeroBotLegs::_write(Vector3 p_direction) {
	dbg_in = p_direction;
	dbg_back = _no_backing(p_direction);
	const Vector3 direction = _off_keep_out(dbg_back);
	dbg_keep = direction;
	if (_forward_only()) {
		const Vector3 facing = _flat(_aim_forward()).normalized();
		// A run at a gap jump needs the look on the line of the link, or the jump misses the far side.
		const double cone = leap_way() != Vector3() ? FORWARD_LEAP_CONE : FORWARD_CONE;
		const bool walks = (double)direction.length_squared() > 0.0001 && (double)facing.dot(direction.normalized()) >= cone;
		_input_move(walks ? Vector2(0.0, 1.0) : Vector2());
		return;
	}

	CharacterBody3D *body = _body();
	ERR_FAIL_NULL(body);
	const Basis basis = body->get_global_basis();
	const Vector3 forward = _flat(-basis.get_column(2)).normalized();
	const Vector3 right = _flat(basis.get_column(0)).normalized();
	_input_move(Vector2(direction.dot(right), direction.dot(forward)).limit_length(1.0));
}

// Next path corner toward p_goal, rebuilt every PATH_PERIOD seconds. Falls back to the goal while no
// navigation mesh is baked.
Vector3 HeroBotLegs::_corner(const Vector3 &p_goal, double p_delta) {
	CharacterBody3D *body = _body();
	ERR_FAIL_NULL_V(body, p_goal);
	path_left -= p_delta;
	path_age += p_delta;
	// A path planned in the air over a gap turns the bot back, so the plan waits for the floor.
	// A flyer never stands, so the plan runs in the air.
	const bool due = path_left <= 0.0 && (body->is_on_floor() || _is_flyer(body));
	// A moving goal asks for a new path, at most every few frames, and slower while out of reach.
	// A goal that jumps far, such as a new spot, asks at once.
	const double shift = path_goal.distance_squared_to(p_goal);
	double wait = REPLAN_MIN;
	if (path_unreached && shift < GOAL_JUMP * GOAL_JUMP) {
		wait = UNREACHED_PERIOD;
	}

	const bool moved = shift > GOAL_MOVED * GOAL_MOVED && path_age >= wait;
	if (due || moved) {
		path_left = PATH_PERIOD;
		path_age = 0.0;
		path_goal = p_goal;
		query->set_map(body->get_world_3d()->get_navigation_map());
		query->set_start_position(body->get_global_position());
		query->set_target_position(p_goal);
		query->set_navigation_layers(layers());
		const double straight = body->get_global_position().distance_to(p_goal);
		query->set_path_search_max_distance(straight * SEARCH_SCALE + SEARCH_SLACK);
		NavigationServer3D::get_singleton()->query_path(query, result);
		path = result->get_path();
		path_types = result->get_path_types();
		path_index = 0;
		launched = false;
		link_kinds.clear();
		link_rids.clear();
		if (level_nav.is_valid()) {
			const Array steps = level_nav->call(SNAME("link_steps"), result);
			for (int i = 0; i < steps.size(); i++) {
				const Dictionary step = steps[i];
				const int index = step["index"];
				link_kinds[index] = (int)step["kind"];
				link_rids[index] = step["rid"];
			}
		}

		// The path starts on the navmesh under the body, so the gap to the feet stays known.
		if (!path.is_empty()) {
			nav_offset = (double)path[0].y - (double)body->get_global_position().y;
		}

		if (_is_flyer(body)) {
			_skip_passed();
		}

		// A dead end short of the goal opens the shut links again, such as for a bot down in a pit.
		const Vector3 end = !path.is_empty() ? path[path.size() - 1] : body->get_global_position();
		const bool stranded = (double)end.distance_to(body->get_global_position()) < DEAD_END;
		path_unreached = (double)_flat(end - p_goal).length() > UNREACHED;
		if (path_unreached) {
			path_left = UNREACHED_PERIOD;
		}

		if (stranded && path_unreached && level_nav.is_valid() && (bool)level_nav->call(SNAME("reopen_links"))) {
			path_left = REOPEN_WAIT;
		}
	}

	// A flyer hovers over the corners, so the climb measures from the hover height.
	const double base = _is_flyer(body) ? (double)body->get_global_position().y - FLY_HOVER : _nav_height();
	double radius = CORNER_RADIUS;
	if (!_is_flyer(body) && body->is_on_floor() && nav_offset < -PERCH_HEIGHT) {
		radius = PERCH_RADIUS;
	}

	while (path_index < path.size()) {
		const Vector3 corner = path[path_index];
		// A bot which jumped for the link, or one in the air at or past the start, already left the
		// start of the link, which now lies behind. Some jumps launch a few frames after the press.
		bool left = _jumped_for(path_index) || (!body->is_on_floor() && _past_start(path_index));
		// A body next to the far end, such as one a portal moved, crossed the link too.
		if (_starts_link(path_index) && _at_exit(path_index)) {
			left = true;
		}

		if (left && _starts_link(path_index)) {
			path_index += 1;
			continue;
		}

		const Vector3 flat = _flat(corner - body->get_global_position());
		const double rise = (double)corner.y - base;
		if ((double)flat.length() > radius || rise > STEP_UP) {
			return corner;
		}

		// The start of a gap link stays the corner until the bot jumps from the edge.
		if (_holds_link()) {
			return corner;
		}

		path_index += 1;
	}

	return p_goal;
}

double HeroBotLegs::_nav_height() const {
	CharacterBody3D *body = _body();
	ERR_FAIL_NULL_V(body, 0.0);
	return (double)body->get_global_position().y + nav_offset;
}

int HeroBotLegs::layers() const {
	CharacterBody3D *body = _body();
	ERR_FAIL_NULL_V(body, layer_walk);
	ERR_FAIL_COND_V(level_nav.is_null(), layer_walk);
	const int rooms = level_nav->call(SNAME("team_layer"), body->get(SNAME("team")));
	if (_is_flyer(body)) {
		return layer_walk | layer_leap | layer_hard | rooms;
	}

	// Inside a transit leg the walk keeps to the easy line, so no bot retries the hard jumps.
	if (capture_point.is_valid() && (bool)capture_point->call(SNAME("transit_active")) &&
			(bool)capture_point->call(SNAME("in_transit_leg"), body->get_global_position())) {
		return layer_walk | rooms;
	}

	// A forward only hero has no tap jump, so the walk keeps to floor that joins without a jump.
	if (_forward_only()) {
		return layer_walk | rooms;
	}

	return (int)level_nav->call(SNAME("layers_for"), _base_speed()) | rooms;
}

void HeroBotLegs::_fly_toward(const Vector3 &p_corner, const Vector3 &p_toward) {
	CharacterBody3D *body = _body();
	ERR_FAIL_NULL(body);
	const double rise = (double)p_corner.y + FLY_HOVER - (double)body->get_global_position().y;
	if (rise > FLY_BAND) {
		fly_climb = 1.0;
	} else if (rise < -FLY_BAND) {
		fly_climb = -1.0;
	}

	double share = 1.0;
	if (rise > FLY_STEEP && (double)p_toward.length() < FLY_NEAR) {
		share = FLY_RISE_SHARE;
	}

	_write(_separate(p_toward.normalized()) * (real_t)share);
}

double HeroBotLegs::_base_speed() const {
	CharacterBody3D *body = _body();
	ERR_FAIL_NULL_V(body, 0.0);
	Object *hero = body->get(SNAME("body")).get_validated_object();
	return hero ? (double)hero->get(SNAME("move_speed")) : _upright_move_speed(body);
}

void HeroBotLegs::_skip_passed() {
	const int count = path.size();
	if (count < 2) {
		return;
	}

	// Path length from each corner to the end, in floats as the script's PackedFloat32Array.
	PackedFloat32Array rest;
	rest.resize(count);
	rest.fill(0.0f);
	for (int i = count - 2; i > -1; i--) {
		rest.set(i, (float)((double)rest[i + 1] + (double)path[i].distance_to(path[i + 1])));
	}

	CharacterBody3D *body = _body();
	ERR_FAIL_NULL(body);
	double best = Math::INF;
	int best_index = path_index;
	for (int i = path_index; i < MIN(path_index + FLY_LOOK_AHEAD, count); i++) {
		const double cost = (double)body->get_global_position().distance_to(path[i]) + (double)rest[i];
		if (cost >= best) {
			continue;
		}

		if (i > path_index && !_fly_line_clear(path[i])) {
			continue;
		}

		best = cost;
		best_index = i;
	}

	path_index = best_index;
}

bool HeroBotLegs::_fly_line_clear(const Vector3 &p_corner) const {
	CharacterBody3D *body = _body();
	ERR_FAIL_NULL_V(body, false);
	const double heights[2] = { F(FLY_SIGHT_LOW), F(FLY_SIGHT_HIGH) };
	for (const double height : heights) {
		if (_ray_hits(body, body->get_global_position() + UP * (real_t)height, p_corner + UP * (real_t)height)) {
			return false;
		}
	}

	return true;
}

#pragma endregion

#pragma region Links and jumps

bool HeroBotLegs::_leap(const Vector3 &p_corner) {
	const int index = path_index;
	if (index + 1 >= path.size() || index + 1 >= path_types.size()) {
		return false;
	}

	// The start of a link carries the link type, and the next point is the far end.
	if (path_types[index] != NavigationPathQueryResult3D::PATH_SEGMENT_TYPE_LINK) {
		return false;
	}

	CharacterBody3D *body = _body();
	ERR_FAIL_NULL_V(body, true);
	if (!body->is_on_floor()) {
		return true;
	}

	// A pad launches the bot, a portal moves the bot and an open gate lets the bot through, so the
	// walk goes on into each.
	const int kind = _int_kind(index);
	if (kind == kind_pad || kind == kind_portal || kind == kind_door) {
		return true;
	}

	const Vector3 exit = path[index + 1];
	if (_is_gap(index)) {
		_take_off(p_corner, exit);
		return true;
	}

	if (kind == kind_drop) {
		return true;
	}

	if ((double)_flat(p_corner - body->get_global_position()).length() > LEAP_REACH) {
		return true;
	}

	const bool climbs = (double)exit.y - (double)p_corner.y > STEP_UP;
	if (kind == kind_climb || climbs || (double)_flat(exit - p_corner).length() > LEAP_GAP) {
		_note_attempt(index, exit);
		hop();
	}

	return true;
}

void HeroBotLegs::_take_off(const Vector3 &p_corner, const Vector3 &p_exit) {
	CharacterBody3D *body = _body();
	ERR_FAIL_NULL(body);
	const Vector3 way = _flat(p_exit - p_corner).normalized();
	const Vector3 offset = _flat(body->get_global_position() - p_corner);
	const double along = offset.dot(way);
	if (_forward_only()) {
		_start_spring(p_corner, p_exit, way, offset, along);
		return;
	}

	if (along < -LEAP_EARLY || jump_rest > 0.0) {
		return;
	}

	// A bot beside the line, such as on the stair back from a fall, walks onto the line first.
	if ((double)(offset - way * (real_t)along).length() > LEAP_SIDE) {
		return;
	}

	if (along >= LEAP_PAST || _edge_ahead(way)) {
		launched = true;
		_note_attempt(path_index, p_exit);
		hop();
	}
}

void HeroBotLegs::_start_spring(const Vector3 &p_corner, const Vector3 &p_exit, const Vector3 &p_way, const Vector3 &p_offset, double p_along) {
	if (jump_rest > 0.0 || p_along < -F(SPRING_LEAD_MAX)) {
		return;
	}

	if ((double)(p_offset - p_way * (real_t)p_along).length() > LEAP_SIDE) {
		return;
	}

	CharacterBody3D *body = _body();
	ERR_FAIL_NULL(body);
	Object *skill = serpent_crawl.is_valid() ? serpent_crawl->call(SNAME("of"), body).get_validated_object() : nullptr;
	if (!skill) {
		return;
	}

	const double need = _spring_time(skill, p_exit, p_corner + p_way * (real_t)EDGE_OFFSET, p_corner.y);
	// The coil starts early enough to end at the edge, since the crawl keeps most of its speed while coiling.
	const double speed = _flat(body->get_velocity()).length();
	const double lead = VU::clampf(speed * need * SPRING_DRIFT + EDGE_OFFSET, F(SPRING_LEAD_MIN), F(SPRING_LEAD_MAX));
	if (p_along < -lead) {
		return;
	}

	spring_exit = p_exit;
	spring_way = p_way;
	spring_held = 0.0;
	launched = true;
	_note_attempt(path_index, p_exit);
	_input_hold(_jump_action(), true);
}

double HeroBotLegs::_spring_time(Object *p_skill, const Vector3 &p_exit, const Vector3 &p_from, double p_floor_y) const {
	const double reach = (double)_flat(p_exit - p_from).length() + LAND_MARGIN;
	return p_skill->call(SNAME("charge_for"), reach, (double)p_exit.y - p_floor_y, SPRING_RISE_EXTRA);
}

void HeroBotLegs::_tick_spring(double p_delta) {
	CharacterBody3D *body = _body();
	ERR_FAIL_NULL(body);
	// The judge of the jump waits for the landing.
	jump_rest = JUMP_REST;
	spring_held += p_delta;
	Object *skill = serpent_crawl.is_valid() ? serpent_crawl->call(SNAME("of"), body).get_validated_object() : nullptr;
	if (!skill || !body->is_on_floor()) {
		_end_spring();
		return;
	}

	const double coil = skill->call(SNAME("coil_time"));
	if (coil < 0.0) {
		if (spring_held >= SPRING_NO_COIL) {
			_end_spring();
		}

		return;
	}

	// The look follows the far end, so the heading turns onto the line from where she stands now.
	const Vector3 to_exit = _flat(spring_exit - body->get_global_position());
	if ((double)to_exit.length_squared() > 0.01) {
		spring_way = to_exit.normalized();
	}

	// The coil read from the skill is the coil the spring takes, and the hold fits the distance left.
	const double need = _spring_time(skill, spring_exit, body->get_global_position(), _nav_height());
	const Vector3 heading_way = skill->call(SNAME("heading_way"));
	const double off = VU::rad_to_deg(heading_way.angle_to(spring_way));
	const bool aligned = off <= SPRING_AIM;
	const bool charged = coil >= (double)skill->get(SNAME("charge_min"));
	const bool late = spring_held >= (double)skill->get(SNAME("charge_max")) + SPRING_WAIT;
	const bool fits = coil >= need && (aligned || coil >= need + SPRING_SLACK);
	if (fits || (charged && (_edge_ahead(skill->call(SNAME("heading_way"))) || late))) {
		_end_spring();
	}
}

void HeroBotLegs::_end_spring() {
	spring_held = -1.0;
	_input_hold(_jump_action(), false);
}

void HeroBotLegs::_note_attempt(int p_index, const Vector3 &p_exit) {
	if (jump_rest > 0.0 || !link_rids.has(p_index)) {
		return;
	}

	// The next jump leaves the landing of the last one on purpose, so the last one counts as made.
	if (settle_left > 0.0) {
		settle_left = 0.0;
		if (level_nav.is_valid()) {
			level_nav->call(SNAME("report_link"), settle_rid, true);
		}
	}

	attempt_rid = link_rids[p_index];
	attempt_exit = p_exit;
}

void HeroBotLegs::_judge_attempt() {
	if (attempt_exit == VECTOR3_INF) {
		return;
	}

	CharacterBody3D *body = _body();
	ERR_FAIL_NULL(body);
	const bool near = (double)_flat(attempt_exit - body->get_global_position()).length() <= ATTEMPT_MISS;
	const bool level = (double)body->get_global_position().y + nav_offset > (double)attempt_exit.y - ATTEMPT_DROP;
	const double exit_height = attempt_exit.y;
	attempt_exit = VECTOR3_INF;
	if (!near || !level) {
		if (level_nav.is_valid()) {
			level_nav->call(SNAME("report_link"), attempt_rid, false);
		}
		return;
	}

	settle_rid = attempt_rid;
	settle_height = exit_height;
	settle_left = SETTLE_TIME;
}

void HeroBotLegs::_tick_settle(double p_delta) {
	CharacterBody3D *body = _body();
	ERR_FAIL_NULL(body);
	const double height = (double)body->get_global_position().y + nav_offset;
	if (height < settle_height - ATTEMPT_DROP && _flight_exit() == VECTOR3_INF) {
		settle_left = 0.0;
		if (level_nav.is_valid()) {
			level_nav->call(SNAME("report_link"), settle_rid, false);
		}
		return;
	}

	settle_left -= p_delta;
	if (settle_left <= 0.0 && level_nav.is_valid()) {
		level_nav->call(SNAME("report_link"), settle_rid, true);
	}
}

bool HeroBotLegs::_edge_ahead(const Vector3 &p_way) const {
	CharacterBody3D *body = _body();
	ERR_FAIL_NULL_V(body, false);
	const Vector3 ahead = body->get_global_position() + p_way * (real_t)EDGE_AHEAD;
	return !_ray_hits(body, ahead + UP * (real_t)EDGE_RAY_UP, ahead + DOWN * (real_t)EDGE_DEPTH);
}

bool HeroBotLegs::_past_start(int p_index) const {
	if (p_index + 1 >= path.size()) {
		return true;
	}

	CharacterBody3D *body = _body();
	ERR_FAIL_NULL_V(body, true);
	const Vector3 corner = path[p_index];
	const Vector3 way = _flat(path[p_index + 1] - corner).normalized();
	return (double)_flat(body->get_global_position() - corner).dot(way) >= -CORNER_RADIUS;
}

bool HeroBotLegs::_at_exit(int p_index) const {
	CharacterBody3D *body_node = _body();
	ERR_FAIL_NULL_V(body_node, false);
	const Vector3 exit = path[p_index + 1];
	const Vector3 body = body_node->get_global_position();
	if (VU::absf((double)exit.y - ((double)body.y + nav_offset)) > EXIT_RISE) {
		return false;
	}

	return (double)_flat(exit - body).length() <= EXIT_REACH;
}

bool HeroBotLegs::_jumped_for(int p_index) const {
	if (attempt_exit == VECTOR3_INF || p_index + 1 >= path.size()) {
		return false;
	}

	return path[p_index + 1] == attempt_exit;
}

bool HeroBotLegs::_starts_link(int p_index) const {
	if (p_index + 1 >= path.size() || p_index + 1 >= path_types.size()) {
		return false;
	}

	return path_types[p_index] == NavigationPathQueryResult3D::PATH_SEGMENT_TYPE_LINK;
}

bool HeroBotLegs::_holds_link() const {
	if (launched) {
		return false;
	}

	CharacterBody3D *body = _body();
	ERR_FAIL_NULL_V(body, false);
	if (!body->is_on_floor()) {
		return false;
	}

	if (!_starts_link(path_index)) {
		return false;
	}

	return _is_gap(path_index);
}

bool HeroBotLegs::_is_gap(int p_index) const {
	const int kind = _int_kind(p_index);
	if (kind == kind_jump) {
		return true;
	}

	if (p_index + 1 >= path.size()) {
		return false;
	}

	const Vector3 corner = path[p_index];
	const Vector3 exit = path[p_index + 1];
	if (kind == kind_climb) {
		return (double)_flat(exit - corner).length() > LEAP_GAP;
	}

	if (kind != kind_drop) {
		return false;
	}

	const double time = VU::sqrt(2.0 * VU::maxf((double)corner.y - (double)exit.y, 0.0) / fall_gravity);
	const double run = (double)_flat(exit - corner).length() - edge_inset;
	return run > easy_speed * time;
}

double HeroBotLegs::_need_speed(const Vector3 &p_corner, const Vector3 &p_exit) const {
	CharacterBody3D *body = _body();
	ERR_FAIL_NULL_V(body, 0.0);
	const Vector3 way = _flat(p_exit - p_corner).normalized();
	const double distance = (double)_flat(p_exit - (p_corner + way * (real_t)EDGE_OFFSET)).length() + LAND_MARGIN;
	const double time = nav_jump.is_valid() ? (double)nav_jump->call(SNAME("air_time"), (double)p_exit.y - (double)p_corner.y, body->get(SNAME("jump_velocity"))) : 0.0;
	if (time <= 0.0) {
		return 0.0;
	}

	return distance / time;
}

Vector3 HeroBotLegs::_flight_exit() const {
	CharacterBody3D *body = _body();
	ERR_FAIL_NULL_V(body, VECTOR3_INF);
	if (body->is_on_floor()) {
		return VECTOR3_INF;
	}

	const int index = path_index;
	if (index <= 0 || index >= path.size() || index > path_types.size()) {
		return VECTOR3_INF;
	}

	if (path_types[index - 1] != NavigationPathQueryResult3D::PATH_SEGMENT_TYPE_LINK) {
		return VECTOR3_INF;
	}

	return path[index];
}

Vector3 HeroBotLegs::_air_steer(const Vector3 &p_exit) const {
	CharacterBody3D *body = _body();
	ERR_FAIL_NULL_V(body, Vector3());
	const double height = (double)body->get_global_position().y + nav_offset - (double)p_exit.y;
	const double time = _fall_time(height, body->get_velocity().y);
	const Vector3 landing = body->get_global_position() + _flat(body->get_velocity()) * (real_t)time;
	const Vector3 error = _flat(p_exit - landing);
	if ((double)error.length() < AIR_SLOP) {
		return _flat(p_exit - body->get_global_position()).normalized();
	}

	return error.normalized();
}

Vector3 HeroBotLegs::_edge_brake(const Vector3 &p_run) const {
	CharacterBody3D *body = _body();
	ERR_FAIL_NULL_V(body, Vector3());
	if (!body->is_on_floor()) {
		return Vector3();
	}

	const Vector3 flat = _flat(body->get_velocity());
	const double speed = flat.length();
	if (speed <= _upright_move_speed(body) + OVERSPEED_SLACK) {
		return Vector3();
	}

	const Vector3 way = flat / (real_t)speed;
	if (p_run != Vector3() && (double)way.dot(p_run.normalized()) >= RUN_ALIGN) {
		return Vector3();
	}

	const double stop_at = speed * speed / (2.0 * BRAKE_RATE) + BRAKE_SLACK;
	if (_floor_at(way * (real_t)stop_at) && _floor_at(way * (real_t)stop_at * (real_t)BRAKE_CHECK_SHARE)) {
		return Vector3();
	}

	return -way;
}

bool HeroBotLegs::_floor_at(const Vector3 &p_offset) const {
	CharacterBody3D *body = _body();
	ERR_FAIL_NULL_V(body, false);
	const Vector3 ahead = body->get_global_position() + p_offset;
	return _ray_hits(body, ahead + UP * (real_t)FLOOR_RAY_UP, ahead + DOWN * (real_t)DROP_LIMIT);
}

double HeroBotLegs::_fall_time(double p_height, double p_rise) const {
	double time = 0.0;
	double over = p_height;
	double down = -p_rise;
	if (p_rise > 0.0) {
		time = p_rise / rise_gravity;
		over += p_rise * p_rise / (2.0 * rise_gravity);
		down = 0.0;
	}

	if (over <= 0.0) {
		return time;
	}

	const double gravity = fall_gravity;
	return time + (VU::sqrt(down * down + 2.0 * gravity * over) - down) / gravity;
}

double HeroBotLegs::_drop_share(const Vector3 &p_corner) const {
	CharacterBody3D *body = _body();
	ERR_FAIL_NULL_V(body, 1.0);
	if (!_starts_link(path_index) || _upright_move_speed(body) <= 0.1) {
		return 1.0;
	}

	if (_int_kind(path_index) != kind_drop) {
		return 1.0;
	}

	if (_is_gap(path_index)) {
		return 1.0;
	}

	if ((double)_flat(p_corner - body->get_global_position()).length() > RUN_UP) {
		return 1.0;
	}

	const Vector3 exit = path[path_index + 1];
	const double fall = (double)p_corner.y - (double)exit.y;
	if (fall <= DROP_SLOW) {
		return 1.0;
	}

	const Vector3 way = _flat(exit - p_corner).normalized();
	const double distance = (double)_flat(exit - (p_corner + way * (real_t)EDGE_OFFSET)).length() + LAND_MARGIN;
	const double time = VU::sqrt(2.0 * fall / fall_gravity);
	return VU::clampf(distance / time / _upright_move_speed(body), RUN_SLOWEST, 1.0);
}

Vector3 HeroBotLegs::_run_through(const Vector3 &p_corner) const {
	if (!_holds_link()) {
		return Vector3();
	}

	CharacterBody3D *body = _body();
	ERR_FAIL_NULL_V(body, Vector3());
	const Vector3 exit = path[path_index + 1];
	const Vector3 way = _flat(exit - p_corner).normalized();
	const Vector3 offset = _flat(body->get_global_position() - p_corner);
	const double along = offset.dot(way);
	if (along < -RUN_UP) {
		return Vector3();
	}

	if ((double)(offset - way * (real_t)along).length() > LEAP_SIDE) {
		return _flat(p_corner - way * (real_t)LINE_BACK - body->get_global_position()).normalized();
	}

	const Vector3 run = _flat(p_corner + way * (real_t)RUN_UP - body->get_global_position()).normalized();
	const double walk = _upright_move_speed(body);
	const double need = _need_speed(p_corner, exit);
	if (need <= 0.0 || walk <= 0.1) {
		return run;
	}

	// Speed past the walk speed only fades by drag, so a run too fast for a short jump presses back.
	const double speed = _flat(body->get_velocity()).dot(way);
	if (speed > need * BRAKE_OVER && speed > walk) {
		return -way;
	}

	return run * (real_t)VU::clampf(need / walk, RUN_SLOWEST, 1.0);
}

void HeroBotLegs::_climb(const Vector3 &p_corner) {
	CharacterBody3D *body = _body();
	ERR_FAIL_NULL(body);
	if ((double)p_corner.y - (double)body->get_global_position().y <= STEP_UP || !body->is_on_floor()) {
		return;
	}

	const double rise = (double)p_corner.y - _nav_height();
	if (rise <= STEP_UP) {
		return;
	}

	const double flat = _flat(p_corner - body->get_global_position()).length();
	if (flat <= JUMP_REACH && rise / VU::maxf(flat, 0.1) >= LEDGE_STEEPNESS) {
		hop();
	}
}

#pragma endregion

#pragma region Stuck, progress and escape

void HeroBotLegs::_check_stuck(double p_delta) {
	CharacterBody3D *body = _body();
	ERR_FAIL_NULL(body);
	// The real motion counts, since a body pressed into a wall keeps the velocity of the keys.
	const double speed = _flat(body->get_real_velocity()).length();
	if (speed >= STUCK_SPEED) {
		stuck_time = VU::maxf(stuck_time - p_delta * STUCK_RECOVERY, 0.0);
		given_up = false;
		return;
	}

	stuck_time += p_delta;
	if (stuck_time >= STUCK_TIME && body->is_on_floor()) {
		if (unstick_hops) {
			hop();
		}

		path_left = 0.0;
	}

	// The give up fires once per stuck stretch, so the spot pick runs once, not every frame.
	// The bot also shakes loose like a player: a short walk to a random side with a hop.
	if (stuck_time >= GIVE_UP_TIME) {
		given_up = true;
		stuck_time = 0.0;
		const double angle = VU::randf() * Math::TAU;
		wiggle = Vector3(VU::cos(angle), 0.0, VU::sin(angle));
		wiggle_left = WIGGLE_TIME;
		hop();
		_note_give_up();
	}
}

void HeroBotLegs::_tick_progress(double p_delta, const Vector3 &p_point, double p_gap) {
	CharacterBody3D *body = _body();
	ERR_FAIL_NULL(body);
	const Vector3 at = body->get_global_position();
	bool new_goal = progress_goal == VECTOR3_INF || (double)_flat(p_point - progress_goal).length() > GOAL_JUMP;
	const bool moved_on = progress_spot == VECTOR3_INF || (double)_flat(at - progress_spot).length() > PROGRESS_ROOM;
	if (new_goal && p_gap > FAR_GOAL && !moved_on) {
		progress_goal = p_point;
		progress_best = p_gap;
		new_goal = false;
	}

	if (new_goal || moved_on || p_gap < progress_best - PROGRESS_STEP) {
		progress_goal = p_point;
		progress_best = p_gap;
		progress_spot = at;
		progress_time = 0.0;
		return;
	}

	progress_time += p_delta;
	if (progress_time < STALL_TIME) {
		return;
	}

	progress_time = 0.0;
	const double now = _clock();
	bool again = stall_spot != VECTOR3_INF && (double)_flat(at - stall_spot).length() <= STALL_SPOT;
	again = again && now - stall_at <= STALL_WINDOW;
	stall_spot = at;
	stall_at = now;
	_report_stalled_link();
	hop();
	Object *pilot = _pilot();
	if (pilot) {
		pilot->call(SNAME("on_stuck"));
	}
	if (again) {
		_scramble();
		return;
	}

	give_ups = ESCAPE_GIVE_UPS - 1;
	give_up_spot = at;
	give_up_at = now;
	_note_give_up();
}

void HeroBotLegs::_report_stalled_link() const {
	CharacterBody3D *body = _body();
	ERR_FAIL_NULL(body);
	const Vector3 at = body->get_global_position();
	const int indices[2] = { path_index - 1, path_index };
	for (const int index : indices) {
		if (index < 0 || !_starts_link(index) || !link_rids.has(index)) {
			continue;
		}

		if ((double)_flat(path[index] - at).length() > STALL_LINK_REACH) {
			continue;
		}

		if (level_nav.is_valid()) {
			level_nav->call(SNAME("report_link"), link_rids[index], false, STALL_MISSES);
		}
		return;
	}
}

Vector3 HeroBotLegs::_around_keep_out(const Vector3 &p_corner) const {
	CharacterBody3D *body = _body();
	ERR_FAIL_NULL_V(body, p_corner);
	const Vector3 at = body->get_global_position();
	double first = Math::INF;
	Vector3 detour = p_corner;
	const Array rooms = _keep_rooms();
	for (int i = 0; i < rooms.size(); i++) {
		Object *room = rooms[i].get_validated_object();
		if (!room) {
			continue;
		}
		if ((double)at.y > (double)room->get(SNAME("top"))) {
			continue;
		}

		const double share = room->call(SNAME("crossing"), at, p_corner);
		if (share < 0.0 || share >= first) {
			continue;
		}

		first = share;
		detour = room->call(SNAME("detour"), at, p_corner, KEEP_DETOUR);
	}

	return detour;
}

Vector3 HeroBotLegs::_off_keep_out(Vector3 p_direction) const {
	CharacterBody3D *body = _body();
	ERR_FAIL_NULL_V(body, p_direction);
	const Vector3 at = body->get_global_position();
	const Array rooms = _keep_rooms();
	for (int i = 0; i < rooms.size(); i++) {
		Object *room = rooms[i].get_validated_object();
		if (room && (double)at.y <= (double)room->get(SNAME("top"))) {
			p_direction = room->call(SNAME("push_off"), at, p_direction, KEEP_MARGIN);
		}
	}

	return p_direction;
}

// The ark room, then the rooms of the planted doors.
Array HeroBotLegs::_keep_rooms() const {
	CharacterBody3D *body = _body();
	Array doors;
	if (body && bot_doors.is_valid()) {
		doors = bot_doors->call(SNAME("rooms"), body->get_tree());
	}
	if (ark_room.is_null()) {
		return doors;
	}

	Array all;
	all.push_back(ark_room);
	all.append_array(doors);
	return all;
}

void HeroBotLegs::_scramble() {
	const double angle = VU::randf() * Math::TAU;
	wiggle = Vector3(VU::cos(angle), 0.0, VU::sin(angle));
	wiggle_left = SCRAMBLE_TIME;
	escape_left = 0.0;
	path_left = 0.0;
}

Vector3 HeroBotLegs::_no_backing(const Vector3 &p_direction) const {
	if ((double)p_direction.length_squared() < 0.0001) {
		return p_direction;
	}
	Object *situation = _pilot_part(SNAME("situation"));
	if (!situation || (int)situation->get(SNAME("enemies_near")) == 0) {
		return p_direction;
	}

	const Vector3 walk = _flat(p_direction).normalized();
	const Vector3 facing = _flat(_aim_forward()).normalized();
	if ((double)facing.dot(walk) > BACKWARD_DOT) {
		return p_direction;
	}

	CharacterBody3D *body = _body();
	Object *pilot = _pilot();
	ERR_FAIL_COND_V(!body || !pilot, p_direction);
	const Vector3 to_threat = _flat((Vector3)pilot->call(SNAME("threat_point")) - body->get_global_position());
	if ((double)to_threat.length_squared() < 0.01) {
		return p_direction;
	}

	if ((double)walk.dot(to_threat.normalized()) < TOWARD_DOT) {
		return p_direction;
	}

	return Vector3();
}

void HeroBotLegs::_note_give_up() {
	CharacterBody3D *body = _body();
	ERR_FAIL_NULL(body);
	const Vector3 origin = body->get_global_position();
	const double now = _clock();
	const bool same = give_up_spot != VECTOR3_INF && (double)origin.distance_to(give_up_spot) <= ESCAPE_SPOT;
	if (same && now - give_up_at <= ESCAPE_WINDOW) {
		give_ups += 1;
	} else {
		give_ups = 1;
	}

	give_up_spot = origin;
	give_up_at = now;
	if (give_ups < ESCAPE_GIVE_UPS) {
		return;
	}

	give_ups = 0;
	avoid = path_goal;
	avoid_until = now + AVOID_TIME;
	escape = _escape_spot();
	escape_left = escape != VECTOR3_INF ? ESCAPE_TIME : 0.0;
	path_left = 0.0;
}

Vector3 HeroBotLegs::_escape_spot() {
	CharacterBody3D *body = _body();
	Object *pilot = _pilot();
	ERR_FAIL_COND_V(!body || !pilot, VECTOR3_INF);
	Ref<World3D> world = body->get_world_3d();
	const Vector3 origin = body->get_global_position();
	const Vector3 away = path_goal != VECTOR3_INF ? _flat(origin - path_goal) : Vector3();
	const double base_angle = (double)away.length_squared() > 0.01 ? VU::atan2(away.z, away.x) : VU::randf() * Math::TAU;
	for (int attempt = 0; attempt < ESCAPE_TRIES; attempt++) {
		// Later tries turn wider off the way back.
		const double turn = (VU::randf() - 0.5) * Math::PI * (ESCAPE_SPREAD_BASE + (double)attempt * ESCAPE_SPREAD_STEP);
		const double reach = VU::randf_range(F(ESCAPE_REACH_MIN), F(ESCAPE_REACH_MAX));
		const Vector3 wish = origin + Vector3(VU::cos(base_angle + turn), 0.0, VU::sin(base_angle + turn)) * (real_t)reach;
		const Vector3 spot = level_nav.is_valid() ? (Vector3)level_nav->call(SNAME("nearest"), world, wish) : wish;
		if ((double)_flat(spot - origin).length() < F(ESCAPE_REACH_MIN) * ESCAPE_MIN_SHARE) {
			continue;
		}

		if (!(bool)pilot->call(SNAME("allows"), spot) || (bool)pilot->call(SNAME("walk_blocked"), spot)) {
			continue;
		}

		const PackedVector3Array walk = probe_path(spot, reach * ESCAPE_PROBE_SCALE);
		if (walk.size() < 2) {
			continue;
		}

		if ((double)_flat(walk[walk.size() - 1] - spot).length() > CORNER_RADIUS * CORNER_REACH_SCALE) {
			continue;
		}

		return spot;
	}

	return VECTOR3_INF;
}

bool HeroBotLegs::_safe_cached(double p_delta, const Vector3 &p_direction) {
	safe_left -= p_delta;
	if (safe_left > 0.0 && (double)p_direction.dot(safe_move) > SAFE_REUSE_DOT) {
		return safe_ok;
	}

	safe_left = SAFE_PERIOD;
	safe_move = p_direction;
	safe_ok = _safe(p_direction);
	return safe_ok;
}

bool HeroBotLegs::_safe(const Vector3 &p_direction) const {
	if ((double)p_direction.length_squared() < 0.0001) {
		return true;
	}

	CharacterBody3D *body = _body();
	ERR_FAIL_NULL_V(body, true);
	const Vector3 feet = body->get_global_position();
	const Vector3 chest = feet + UP * (real_t)CHEST_HEIGHT;
	if (_ray_hits(body, chest, chest + p_direction * (real_t)PROBE_AHEAD)) {
		return false;
	}

	const Vector3 ahead = feet + p_direction * (real_t)PROBE_AHEAD;
	return _ray_hits(body, ahead + UP * (real_t)FLOOR_RAY_UP, ahead + DOWN * (real_t)DROP_LIMIT);
}

Vector3 HeroBotLegs::_separate(const Vector3 &p_direction) const {
	Object *pilot = _pilot();
	Object *squad = _pilot_part(SNAME("squad"));
	if (!pilot || !squad) {
		return p_direction;
	}

	CharacterBody3D *body = _body();
	ERR_FAIL_NULL_V(body, p_direction);
	Vector3 push;
	const Array others = squad->call(SNAME("others"), pilot);
	for (int i = 0; i < others.size(); i++) {
		Object *other = others[i].get_validated_object();
		Node3D *other_body = other ? Object::cast_to<Node3D>(other->get(SNAME("body")).get_validated_object()) : nullptr;
		ERR_CONTINUE(!other_body);
		const Vector3 offset = _flat(body->get_global_position() - other_body->get_global_position());
		const double distance = offset.length();
		if (distance >= SEPARATION || distance < 0.001) {
			continue;
		}

		push += offset / (real_t)distance * (real_t)(1.0 - distance / SEPARATION);
	}

	if (push == Vector3()) {
		return p_direction;
	}

	return (p_direction + push * (real_t)SEPARATION_PUSH).normalized();
}

#pragma endregion

Dictionary HeroBotLegs::debug_state() const {
	Dictionary state;
	state["path_index"] = path_index;
	state["path_size"] = (int)path.size();
	state["safe_ok"] = safe_ok;
	state["safe_left"] = safe_left;
	state["safe_move"] = safe_move;
	state["strafe_side"] = strafe_side;
	state["strafe_left"] = strafe_left;
	state["strafe_paused"] = strafe_paused;
	state["stuck_time"] = stuck_time;
	state["wiggle_left"] = wiggle_left;
	state["wiggle"] = wiggle;
	state["escape_left"] = escape_left;
	state["progress_best"] = progress_best;
	state["progress_time"] = progress_time;
	state["path_left"] = path_left;
	state["path_age"] = path_age;
	state["jump_rest"] = jump_rest;
	state["give_ups"] = give_ups;
	state["crouch_left"] = crouch_left;
	state["path_goal"] = path_goal;
	state["dbg_in"] = dbg_in;
	state["dbg_back"] = dbg_back;
	state["dbg_keep"] = dbg_keep;
	return state;
}

void HeroBotLegs::_bind_methods() {
	ClassDB::bind_method(D_METHOD("debug_state"), &HeroBotLegs::debug_state);
	ClassDB::bind_method(D_METHOD("setup", "pilot", "classes"), &HeroBotLegs::setup);
	ClassDB::bind_method(D_METHOD("tick", "delta"), &HeroBotLegs::tick);
	ClassDB::bind_method(D_METHOD("go_to", "point", "delta", "arrive"), &HeroBotLegs::go_to);
	ClassDB::bind_method(D_METHOD("go_straight", "point", "delta", "arrive"), &HeroBotLegs::go_straight);
	ClassDB::bind_method(D_METHOD("strafe", "delta", "spot", "threat", "amount"), &HeroBotLegs::strafe);
	ClassDB::bind_method(D_METHOD("point_closer", "goal", "gain", "most"), &HeroBotLegs::point_closer);
	ClassDB::bind_method(D_METHOD("hop"), &HeroBotLegs::hop);
	ClassDB::bind_method(D_METHOD("crouch", "seconds"), &HeroBotLegs::crouch);
	ClassDB::bind_method(D_METHOD("stop"), &HeroBotLegs::stop);
	ClassDB::bind_method(D_METHOD("reset"), &HeroBotLegs::reset);
	ClassDB::bind_method(D_METHOD("avoids", "point"), &HeroBotLegs::avoids);
	ClassDB::bind_method(D_METHOD("keep_out", "center", "way", "half"), &HeroBotLegs::keep_out);
	ClassDB::bind_method(D_METHOD("escaping"), &HeroBotLegs::escaping);
	ClassDB::bind_method(D_METHOD("wiggling"), &HeroBotLegs::wiggling);
	ClassDB::bind_method(D_METHOD("path_to", "point"), &HeroBotLegs::path_to);
	ClassDB::bind_method(D_METHOD("path_between", "from", "to"), &HeroBotLegs::path_between);
	ClassDB::bind_method(D_METHOD("probe_path", "point", "reach"), &HeroBotLegs::probe_path);
	ClassDB::bind_method(D_METHOD("leap_way"), &HeroBotLegs::leap_way);
	ClassDB::bind_method(D_METHOD("needs_every_frame"), &HeroBotLegs::needs_every_frame);
	ClassDB::bind_method(D_METHOD("heading", "goal"), &HeroBotLegs::heading);
	ClassDB::bind_method(D_METHOD("layers"), &HeroBotLegs::layers);
	ClassDB::bind_method(D_METHOD("set_given_up", "value"), &HeroBotLegs::set_given_up);
	ClassDB::bind_method(D_METHOD("get_given_up"), &HeroBotLegs::get_given_up);
	ClassDB::bind_method(D_METHOD("set_travel_hops", "value"), &HeroBotLegs::set_travel_hops);
	ClassDB::bind_method(D_METHOD("get_travel_hops"), &HeroBotLegs::get_travel_hops);
	ClassDB::bind_method(D_METHOD("set_unstick_hops", "value"), &HeroBotLegs::set_unstick_hops);
	ClassDB::bind_method(D_METHOD("get_unstick_hops"), &HeroBotLegs::get_unstick_hops);

	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "given_up"), "set_given_up", "get_given_up");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "travel_hops"), "set_travel_hops", "get_travel_hops");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "unstick_hops"), "set_unstick_hops", "get_unstick_hops");
}
