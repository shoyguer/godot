/**************************************************************************/
/*  hero_body_core.cpp                                                    */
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

#include "hero_body_core.h"

#include "hero_step_mount.h"

#include "core/config/engine.h"
#include "core/object/class_db.h"
#include "core/variant/variant_utility.h"
#include "scene/3d/physics/character_body_3d.h"
#include "scene/3d/physics/kinematic_collision_3d.h"
#include "scene/main/scene_tree.h"

// GDScript `float` values are doubles and vectors hold real_t; each vector-scalar product is its own
// step, as in the scripts, and the scalar helpers are the ones the GDScript utilities call.
using VU = VariantUtilityFunctions;

void HeroBodyCore::setup(Object *p_character, const Dictionary &p_classes) {
	CharacterBody3D *character = Object::cast_to<CharacterBody3D>(p_character);
	ERR_FAIL_NULL_MSG(character, "HeroBodyCore needs the Character body.");
	character_id = character->get_instance_id();
	tar_exit = p_classes.get("TarExit", Variant());
	blizzard = p_classes.get("Blizzard", Variant());
	tar_group = p_classes.get("tar_group", StringName());
	blizzard_group = p_classes.get("blizzard_group", StringName());
	part_move = p_classes.get("part_move", 0);
	part_air = p_classes.get("part_air", 1);
	stance_stand = p_classes.get("stance_stand", 0);
	stance_slow = p_classes.get("stance_slow", 1);
	stance_crouch = p_classes.get("stance_crouch", 2);
	stance_slide = p_classes.get("stance_slide", 3);
	crouch_speed_scale = p_classes.get("crouch_speed_scale", 0.5);
	slow_walk_speed_scale = p_classes.get("slow_walk_speed_scale", 0.5);
	ground_snap_length = p_classes.get("ground_snap_length", 0.2);
	crouch_height_scale = p_classes.get("crouch_height_scale", 0.7);
	stand_height = p_classes.get("stand_height", 1.8);
	default_step_height = p_classes.get("step_height", HeroStepMount::STEP_HEIGHT);
	launch_idle = p_classes.get("launch_idle", 0);
	launch_rise = p_classes.get("launch_rise", 1);
	launch_fall = p_classes.get("launch_fall", 2);
	coyote_max_rise = p_classes.get("coyote_max_rise", 0.5);
	momentum_max = p_classes.get("momentum_max", 22.0);
	crouch_action = p_classes.get("crouch_action", StringName("fly_down"));
	slow_walk_action = p_classes.get("slow_walk_action", StringName("slow_walk"));
	character_script = p_classes.get("Character", Variant());
	soaks_shove_meta = p_classes.get("soaks_shove_meta", StringName());
	_read_slide_constants(p_classes.get("HeroSlide", Variant()));
}

CharacterBody3D *HeroBodyCore::_character() const {
	return Object::cast_to<CharacterBody3D>(ObjectDB::get_instance(character_id));
}

// TarExit.ground_slow(body), only called while a tar exit stands. Its first answer of a physics frame
// holds for the frame, as the script caches it; off the floor or out of the tree it answers 1 uncached.
double HeroBodyCore::_ground_slow(CharacterBody3D *p_body) {
	if (!p_body->is_inside_tree() || !p_body->is_on_floor()) {
		return 1.0;
	}

	const uint64_t frame = Engine::get_singleton()->get_physics_frames();
	if (frame == tar_frame) {
		return tar_value;
	}

	double share = 1.0;
	SceneTree *tree = p_body->get_tree();
	if (tar_exit.is_valid() && tree && tree->get_node_count_in_group(tar_group) > 0) {
		share = tar_exit->call(SNAME("ground_slow"), p_body);
	}
	tar_frame = frame;
	tar_value = share;
	return share;
}

// Blizzard.edge_drag(body), only called while a storm stands, with the script's per frame cache.
double HeroBodyCore::_edge_drag(CharacterBody3D *p_body) {
	if (!p_body->is_inside_tree()) {
		return 1.0;
	}

	const uint64_t frame = Engine::get_singleton()->get_physics_frames();
	if (frame == drag_frame) {
		return drag_value;
	}

	double share = 1.0;
	SceneTree *tree = p_body->get_tree();
	if (blizzard.is_valid() && tree && tree->get_node_count_in_group(blizzard_group) > 0) {
		share = blizzard->call(SNAME("edge_drag"), p_body);
	}
	drag_frame = frame;
	drag_value = share;
	return share;
}

// body.data, the CharacterData behind the Hero getters. Every Character getter falls back to the same
// value as the Hero getter (`body.x if body else d`, `data.x if data else d`), so a missing body and a
// missing data read the same.
Object *HeroBodyCore::_data(CharacterBody3D *p_character) {
	Object *hero = f_body.read_object(p_character);
	return hero ? f_data.read_object(hero) : nullptr;
}

// Character.is_flyer: body.is_flyer, data.is_flyer.
bool HeroBodyCore::_is_flyer(CharacterBody3D *p_character) {
	Object *data = _data(p_character);
	return data ? (bool)f_data_is_flyer.read(data) : false;
}

// Character.upright_move_speed, step by step as the getter multiplies.
double HeroBodyCore::_upright_move_speed(CharacterBody3D *p_character) {
	// (body.move_speed if body else 5.0) * speed_scale; Hero.move_speed is data.move_speed or 5.0.
	Object *data = _data(p_character);
	const double base = data ? (double)f_move_speed.read(data) : 5.0;
	double speed = base * (double)f_speed_scale.read(p_character);

	// skill_loadout.move_speed_multiplier(): the product of the skills that declare it, in order.
	Object *loadout = f_skill_loadout.read_object(p_character);
	if (loadout) {
		double scale = 1.0;
		const Array scalers = f_speed_scalers.read(loadout);
		for (int i = 0; i < scalers.size(); i++) {
			Object *skill = scalers[i].get_validated_object();
			ERR_CONTINUE(!skill);
			scale *= (double)skill->call(SNAME("move_speed_multiplier"));
		}
		speed *= scale;
	}

	Object *status = f_status_container.read_object(p_character);
	if (status) {
		speed *= (double)f_move_speed_mult.read(status);
	}

	speed *= _ground_slow(p_character);
	speed *= _edge_drag(p_character);
	if ((double)f_snare_left.read(p_character) > 0.0) {
		speed *= (double)f_snare_speed.read(p_character);
	}

	// ecstasy_move_speed().
	Object *ecstasy = f_ecstasy.read_object(p_character);
	speed *= ecstasy ? (double)ecstasy->call(SNAME("move_speed")) : 1.0;

	speed *= _time_scale(p_character, part_move);
	return speed;
}

double HeroBodyCore::upright_move_speed() {
	CharacterBody3D *character = _character();
	ERR_FAIL_NULL_V(character, 5.0);
	return _upright_move_speed(character);
}

// time_scale_of(part): _chrono.part_scale(part) if _chrono else 1.0.
double HeroBodyCore::_time_scale(CharacterBody3D *p_character, int p_part) {
	Object *chrono = f_chrono.read_object(p_character);
	if (!chrono) {
		return 1.0;
	}
	const PackedFloat32Array scales = f_scale.read(chrono);
	return p_part < scales.size() ? (double)scales[p_part] : 1.0;
}

// Character.jump_velocity: the hero jump, the status jump multiplier, the chrono AIR scale.
double HeroBodyCore::_jump_velocity(CharacterBody3D *p_character) {
	Object *data = _data(p_character);
	double jump = data ? (double)f_data_jump_force.read(data) : 15.0;
	Object *status = f_status_container.read_object(p_character);
	if (status) {
		jump *= (double)f_jump_mult.read(status);
	}

	jump *= _time_scale(p_character, part_air);
	return jump;
}

// Character.move_acceleration and move_friction: the hero value under the chrono MOVE scale.
double HeroBodyCore::_move_acceleration(CharacterBody3D *p_character) {
	Object *data = _data(p_character);
	return (data ? (double)f_data_acceleration.read(data) : 32.0) * _time_scale(p_character, part_move);
}

double HeroBodyCore::_move_friction(CharacterBody3D *p_character) {
	Object *data = _data(p_character);
	return (data ? (double)f_data_friction.read(data) : 32.0) * _time_scale(p_character, part_move);
}

// Character.air_control.
double HeroBodyCore::_air_control(CharacterBody3D *p_character) {
	Object *data = _data(p_character);
	return data ? (double)f_data_air_control.read(data) : 1.0;
}

// Character.step_height(): body.step_height, data.step_height, or StepMount.STEP_HEIGHT.
double HeroBodyCore::_step_height(CharacterBody3D *p_character) {
	Object *data = _data(p_character);
	return data ? (double)f_data_step_height.read(data) : default_step_height;
}

// KinematicCollision3D.get_normal() and get_collider() of a slide collision: its first contact.
static Vector3 _hit_normal(const PhysicsServer3DTypes::MotionResult &p_hit) {
	return p_hit.collision_count > 0 ? p_hit.collisions[0].normal : Vector3();
}

static Object *_hit_collider(const PhysicsServer3DTypes::MotionResult &p_hit) {
	if (p_hit.collision_count <= 0 || !p_hit.collisions[0].collider_id.is_valid()) {
		return nullptr;
	}
	return ObjectDB::get_instance(p_hit.collisions[0].collider_id);
}

// `object as Character`: the object runs the Character script or one that extends it.
bool HeroBodyCore::_is_character(const Object *p_object) const {
	if (!p_object || character_script.is_null()) {
		return false;
	}
	const Ref<Script> script = p_object->get_script();
	return script.is_valid() && script->inherits_script(character_script);
}

double HeroBodyCore::_move_speed(CharacterBody3D *p_character) {
	double speed = _upright_move_speed(p_character);
	const int stance = f_move_stance.read(p_character);
	// is_low(): crouched or sliding.
	if (stance == stance_crouch || stance == stance_slide) {
		speed *= crouch_speed_scale;
	}
	if (stance == stance_slow) {
		speed *= slow_walk_speed_scale;
	}
	return speed;
}

double HeroBodyCore::move_speed() {
	CharacterBody3D *character = _character();
	ERR_FAIL_NULL_V(character, 5.0);
	return _move_speed(character);
}

Object *HeroBodyCore::_character_underfoot(CharacterBody3D *p_character) {
	if (!p_character->is_on_floor()) {
		return nullptr;
	}

	Object *found = nullptr;
	double best_up = 0.7;
	bool world_floor = false;
	for (int i = 0; i < p_character->get_slide_collision_count(); i++) {
		const PhysicsServer3DTypes::MotionResult &hit = p_character->get_slide_collision(i);
		const double up = _hit_normal(hit).y;
		if (up <= 0.7) {
			continue;
		}

		Object *other = _hit_collider(hit);
		if (_is_character(other) && other != p_character) {
			if (up >= best_up) {
				best_up = up;
				found = other;
			}
		} else {
			world_floor = true;
		}
	}

	return world_floor ? nullptr : found;
}

Object *HeroBodyCore::character_underfoot() {
	CharacterBody3D *character = _character();
	ERR_FAIL_NULL_V(character, nullptr);
	return _character_underfoot(character);
}

bool HeroBodyCore::is_standing_on_character() {
	return character_underfoot() != nullptr;
}

void HeroBodyCore::_apply_gravity(CharacterBody3D *p_character, double p_delta) {
	Vector3 accel = p_character->get_gravity();
	Vector3 velocity = p_character->get_velocity();
	bool lift_hang = f_lift_hang.read(p_character);
	if (lift_hang && (p_character->is_on_floor() || (double)velocity.y <= 0.0)) {
		lift_hang = false;
		p_character->set(SNAME("_lift_hang"), false);
	}

	if (lift_hang && (double)velocity.y > 0.0) {
		static constexpr double LIFT_HANG_BAND = 6.0;
		static constexpr double LIFT_HANG_SCALE = 0.2;
		const double rise = VU::clampf((double)velocity.y / LIFT_HANG_BAND, 0.0, 1.0);
		double hang = 1.0 - rise;
		hang = hang * hang * (3.0 - 2.0 * hang);
		accel *= (real_t)VU::lerpf(1.0, LIFT_HANG_SCALE, hang);
	} else if ((double)velocity.y < 0.0) {
		static constexpr double FALL_GRAVITY_SCALE = 1.4;
		accel *= (real_t)FALL_GRAVITY_SCALE;
	}

	// Slowed time bends the arc: gravity falls with the square of the scale.
	const double air_scale = _time_scale(p_character, part_air);
	velocity += accel * (real_t)p_delta * (real_t)air_scale * (real_t)air_scale;
	static constexpr double MAX_FALL_SPEED = 32.0;
	velocity.y = (real_t)VU::maxf(velocity.y, -MAX_FALL_SPEED);
	p_character->set_velocity(velocity);
}

void HeroBodyCore::apply_gravity(double p_delta) {
	CharacterBody3D *character = _character();
	ERR_FAIL_NULL(character);
	_apply_gravity(character, p_delta);
}

void HeroBodyCore::_update_locomotion_anim(CharacterBody3D *p_character, double p_delta, const Vector2 &p_move_input) {
	static constexpr double LOCOMOTION_BLEND_SPEED = 5.5;
	Vector2 blend;
	const Vector3 velocity = p_character->get_velocity();
	// A slide holds the legs still, so a body with no slide pose glides on idle legs.
	Object *move_component = f_move_component.read_object(p_character);
	const bool sliding = (int)f_move_stance.read(p_character) == stance_slide;
	if (p_character->is_on_floor() && move_component && !sliding) {
		const Vector2 input = p_move_input.is_finite() ? p_move_input : _movement_direction(p_character, move_component);
		if ((double)input.length_squared() > 0.01) {
			blend = input.limit_length(1.0);
		} else {
			const Vector3 planar(velocity.x, 0.0, velocity.z);
			if ((double)planar.length() > 0.2) {
				const Basis basis = p_character->get_global_basis();
				Vector3 forward = -basis.get_column(2);
				Vector3 right = basis.get_column(0);
				forward.y = 0.0;
				right.y = 0.0;
				if ((double)forward.length_squared() > 0.001) {
					forward = forward.normalized();
				}
				if ((double)right.length_squared() > 0.001) {
					right = right.normalized();
				}
				const double speed = planar.length();
				const Vector3 dir = planar / (real_t)speed;
				blend = Vector2(dir.dot(right), dir.dot(forward)) * (real_t)VU::clampf(speed / _move_speed(p_character), 0.0, 1.0);
			}
		}
	}

	// The pause menu drops the body into idle with no blend.
	if (_pause_holds_idle(p_character) && (double)velocity.x == 0.0 && (double)velocity.z == 0.0) {
		p_character->set(SNAME("locomotion_blend"), Vector2());
		return;
	}

	const Vector2 now = f_locomotion_blend.read(p_character);
	p_character->set(SNAME("locomotion_blend"), now.move_toward(blend, (real_t)(LOCOMOTION_BLEND_SPEED * p_delta)));
}

void HeroBodyCore::update_locomotion_anim(double p_delta, const Vector2 &p_move_input) {
	CharacterBody3D *character = _character();
	ERR_FAIL_NULL(character);
	_update_locomotion_anim(character, p_delta, p_move_input);
}

double HeroBodyCore::health_fraction() {
	CharacterBody3D *character = _character();
	ERR_FAIL_NULL_V(character, 1.0);
	if (!(bool)character->call(SNAME("_simulates_body"))) {
		return character->call(SNAME("_replicated_living_health_ratio"));
	}

	// living_health_ratio(): health_component.living_health_ratio() if health_component else 1.0.
	Object *health = f_health_component.read_object(character);
	if (!health) {
		return 1.0;
	}

	// HealthComponent._health() and _regen(): _player.health and _player.regenerative_health, the
	// Character getters that read body.health and body.regenerative_health.
	Object *player = f_player.read_object(health);
	Object *hero = player ? f_body.read_object(player) : nullptr;
	Object *white = hero ? f_hero_health.read_object(hero) : nullptr;
	Object *regen = hero ? f_hero_regen.read_object(hero) : nullptr;
	// The pools' values add as GDScript adds them (Variant +, whatever their type), then convert as the
	// script's `var maximum: int` and float(...) do.
	const Variant white_max = white ? white->get(SNAME("max_value")) : Variant(0);
	const Variant regen_max = regen ? regen->get(SNAME("max_value")) : Variant(0);
	const int64_t maximum = Variant::evaluate(Variant::OP_ADD, white_max, regen_max);
	if (maximum <= 0) {
		return 1.0;
	}

	const Variant white_value = white ? white->get(SNAME("value")) : Variant(0);
	const Variant regen_value = regen ? regen->get(SNAME("value")) : Variant(0);
	const double living = Variant::evaluate(Variant::OP_ADD, white_value, regen_value);
	return living / (double)maximum;
}

// Character.is_launch_locked(): _launch and _launch.is_locked(), a knock up in any phase but IDLE.
bool HeroBodyCore::_launch_locked(CharacterBody3D *p_character) {
	Object *launch = f_launch.read_object(p_character);
	return launch && (int)f_launch_phase.read(launch) != launch_idle;
}

// Character.launch_in_air(): _launch and _launch.in_air(), the RISE and FALL phases.
bool HeroBodyCore::_launch_in_air(CharacterBody3D *p_character) {
	Object *launch = f_launch.read_object(p_character);
	if (!launch) {
		return false;
	}
	const int phase = f_launch_phase.read(launch);
	return phase == launch_rise || phase == launch_fall;
}

// Character.is_exiled(): _chrono != null and _chrono.exiled.
bool HeroBodyCore::_exiled(CharacterBody3D *p_character) {
	Object *chrono = f_chrono.read_object(p_character);
	return chrono && (bool)f_exiled.read(chrono);
}

// Character.is_stunned(): status_container and status_container.is_stunned().
bool HeroBodyCore::_stunned(CharacterBody3D *p_character) {
	Object *status = f_status_container.read_object(p_character);
	return status && (bool)f_stunned.read(status);
}

// Character.is_max_ecstatic(): the siren enchant (SirenController.is_enchanted) or the ecstasy lock
// (EcstasyController.is_max).
bool HeroBodyCore::_max_ecstatic(CharacterBody3D *p_character) {
	Object *siren = f_siren.read_object(p_character);
	if (siren && (bool)f_siren_enchanted.read(siren)) {
		return true;
	}
	Object *ecstasy = f_ecstasy.read_object(p_character);
	return ecstasy && (bool)f_ecstasy_max.read(ecstasy);
}

// Character.blocks_gameplay_input(): false unless _is_local(), and a dummy is never local. A local
// body asks the script (pause menu, chat, finale, rewind, open HUDs).
bool HeroBodyCore::_blocks_gameplay_input(CharacterBody3D *p_character) {
	if ((bool)f_is_dummy.read(p_character)) {
		return false;
	}
	return p_character->call(SNAME("blocks_gameplay_input"));
}

// Character.pause_holds_idle(): false unless _is_local(), as above.
bool HeroBodyCore::_pause_holds_idle(CharacterBody3D *p_character) {
	if ((bool)f_is_dummy.read(p_character)) {
		return false;
	}
	return p_character->call(SNAME("pause_holds_idle"));
}

// True when a SkillLoadout query list (filled by SkillLoadout._rebuild_queries) holds no skill. Then the
// query's loop runs no skill and its answer needs no call. A loadout without such a list always asks.
bool HeroBodyCore::_list_empty(Object *p_loadout, HeroField &p_list) {
	const Variant list = p_list.read(p_loadout);
	if (list.get_type() != Variant::ARRAY) {
		return false;
	}
	const Array skills = list;
	return skills.is_empty();
}

// skill_loadout and skill_loadout.is_movement_locked(): motion_holds of its player, then the skills of
// _movement_blockers, asked through the loadout while it has one.
bool HeroBodyCore::_movement_locked(CharacterBody3D *p_character) {
	Object *loadout = f_skill_loadout.read_object(p_character);
	if (!loadout) {
		return false;
	}
	if (f_loadout_player.read_object(loadout) == p_character && _list_empty(loadout, f_movement_blockers)) {
		return (int64_t)f_motion_holds.read(p_character) > 0;
	}
	return loadout->call(SNAME("is_movement_locked"));
}

// HeroMoveComponent._crouch_locked(): blocks_gameplay_input(), then skill_loadout.is_crouch_locked():
// a launch or the exile, then the skills of _action_blockers, asked through the loadout while it has one.
bool HeroBodyCore::_crouch_locked(CharacterBody3D *p_character) {
	if (_blocks_gameplay_input(p_character)) {
		return true;
	}
	Object *loadout = f_skill_loadout.read_object(p_character);
	if (!loadout) {
		return false;
	}
	if (f_loadout_player.read_object(loadout) == p_character && _list_empty(loadout, f_action_blockers)) {
		return _launch_locked(p_character) || _exiled(p_character);
	}
	return loadout->call(SNAME("is_crouch_locked"));
}

// skill_loadout.steer_movement(input): the input as is unless a skill of _steerers steers.
Vector2 HeroBodyCore::_steer_movement(CharacterBody3D *p_character, const Vector2 &p_input) {
	Object *loadout = f_skill_loadout.read_object(p_character);
	if (!loadout || _list_empty(loadout, f_steerers)) {
		return p_input;
	}
	return loadout->call(SNAME("steer_movement"), p_input);
}

// skill_loadout and skill_loadout.drive_planar(delta, input): false unless a skill of _planar_drivers
// may drive.
bool HeroBodyCore::_drive_planar(CharacterBody3D *p_character, double p_delta, const Vector2 &p_input) {
	Object *loadout = f_skill_loadout.read_object(p_character);
	if (!loadout || _list_empty(loadout, f_planar_drivers)) {
		return false;
	}
	return loadout->call(SNAME("drive_planar"), p_delta, p_input);
}

// Character._push_off_character(): speed away from a character under the feet.
bool HeroBodyCore::_push_off_character(CharacterBody3D *p_character) {
	if (_movement_locked(p_character)) {
		return false;
	}

	Node3D *support = Object::cast_to<Node3D>(_character_underfoot(p_character));
	if (!support) {
		return false;
	}

	static constexpr double CHARACTER_SLIDE_SPEED = 5.5;
	p_character->set_floor_snap_length(0.0);
	Vector3 away = p_character->get_global_position() - support->get_global_position();
	away.y = 0.0;
	if ((double)away.length_squared() < 0.0004) {
		const Vector3 side = p_character->get_global_basis().get_column(0);
		away = Vector3(side.x, 0.0, side.z);
	}
	if ((double)away.length_squared() < 0.0001) {
		away = Vector3(1, 0, 0);
	}

	away = away.normalized();
	Vector3 velocity = p_character->get_velocity();
	Vector3 flat(velocity.x, 0.0, velocity.z);
	double outward = flat.dot(away);
	const Vector3 tangent = flat - away * (real_t)outward;
	if (outward < CHARACTER_SLIDE_SPEED) {
		outward = CHARACTER_SLIDE_SPEED;
	}

	flat = tangent + away * (real_t)outward;
	velocity.x = flat.x;
	velocity.z = flat.z;
	p_character->set_velocity(velocity);
	return true;
}

// Character._apply_floor_pull().
void HeroBodyCore::_apply_floor_pull(CharacterBody3D *p_character) {
	if ((double)f_floor_pull_left.read(p_character) <= 0.0 || _launch_locked(p_character)) {
		return;
	}

	Vector3 velocity = p_character->get_velocity();
	if (!(bool)p_character->call(SNAME("is_flight_floor_blocked"))) {
		velocity.y = (real_t)VU::minf(velocity.y, -(double)f_floor_pull_speed.read(p_character));
		p_character->set_velocity(velocity);
	} else if (_is_flyer(p_character)) {
		velocity.y = (real_t)VU::minf(velocity.y, 0.0);
		p_character->set_velocity(velocity);
	}
}

// Character.is_mounting_step(): _steps != null and _steps.is_mounting(), through its native core.
bool HeroBodyCore::_is_mounting_step(CharacterBody3D *p_character) {
	Object *steps = f_steps.read_object(p_character);
	if (!steps) {
		return false;
	}
	HeroStepMount *mount = Object::cast_to<HeroStepMount>(f_step_core.read_object(steps));
	if (mount) {
		return mount->is_mounting();
	}
	return f_step_mounting.read(steps);
}

// `if _steps: _steps.cancel()`: StepMount.cancel() drops the rise, in the script and in its core.
void HeroBodyCore::_cancel_step(CharacterBody3D *p_character) {
	Object *steps = f_steps.read_object(p_character);
	if (!steps) {
		return;
	}
	if ((bool)f_step_mounting.read(steps)) {
		steps->set(f_step_mounting.get_name(), false);
	}
	HeroStepMount *mount = Object::cast_to<HeroStepMount>(f_step_core.read_object(steps));
	if (mount) {
		mount->cancel();
	}
}

// Character._try_step(): the step onto a low lip, through the StepMount of the body and its native core.
bool HeroBodyCore::_try_step(CharacterBody3D *p_character, double p_delta) {
	const bool skip = _is_flyer(p_character) || _launch_locked(p_character) || (bool)f_is_dead.read(p_character) ||
			(double)p_character->get_floor_snap_length() <= 0.0 || (double)p_character->get_velocity().y > 0.05;
	if (skip) {
		_cancel_step(p_character);
		return false;
	}

	Object *steps = f_steps.read_object(p_character);
	if (!steps) {
		steps = p_character->call(SNAME("_step_driver")).get_validated_object();
	}
	ERR_FAIL_NULL_V(steps, false);
	const double height = _step_height(p_character);
	steps->set(SNAME("step_height"), height);
	bool stepping;
	HeroStepMount *mount = Object::cast_to<HeroStepMount>(f_step_core.read_object(steps));
	if (mount) {
		// StepMount.begin() with its core: the core takes the height, then begins.
		mount->set_step_height(height);
		stepping = mount->begin(p_delta);
	} else {
		stepping = steps->call(SNAME("begin"), p_delta);
	}
	if (stepping) {
		_set_airborne(p_character, false);
	}
	return stepping;
}

// Character._clip_shove(): takes away the part of the shove driving into a wall.
void HeroBodyCore::_clip_shove(CharacterBody3D *p_character, bool p_stepping) {
	Vector3 shove = f_shove_velocity.read(p_character);
	const double floor_max = p_character->get_floor_max_angle();
	bool changed = false;
	for (int index = 0; index < p_character->get_slide_collision_count(); index++) {
		const PhysicsServer3DTypes::MotionResult &hit = p_character->get_slide_collision(index);
		const Node *node = Object::cast_to<Node>(_hit_collider(hit));
		const bool soaks = node && node->has_meta(soaks_shove_meta);
		const double angle = hit.collision_count > 0 ? (double)hit.collisions[0].get_angle(Vector3(0, 1, 0)) : 0.0;
		if (!soaks && (p_stepping || angle <= floor_max)) {
			continue;
		}

		Vector3 normal = _hit_normal(hit);
		normal.y = 0.0;
		if ((double)normal.length_squared() < 0.0001) {
			continue;
		}

		normal = normal.normalized();
		const double into = -shove.dot(normal);
		if (into > 0.0) {
			shove += normal * (real_t)into;
			changed = true;
		}
	}
	if (changed) {
		p_character->set(SNAME("_shove_velocity"), shove);
	}
}

void HeroBodyCore::_slide_with_shove(CharacterBody3D *p_character) {
	_push_off_character(p_character);
	// not is_launch_locked() and has_shove().
	const bool shoved = !_launch_locked(p_character) &&
			(double)((Vector3)f_shove_velocity.read(p_character)).length_squared() > 0.0001;
	Vector3 velocity = p_character->get_velocity();
	const double walk_x = velocity.x;
	const double walk_z = velocity.z;
	// A yank drags the body alone, so the walk adds nothing.
	if (shoved && (double)f_yank_left.read(p_character) > 0.0) {
		velocity.x = 0.0;
		velocity.z = 0.0;
	}

	// A taut leash keeps the walk from carrying the body farther away. The script works the
	// components as GDScript floats (doubles).
	const Vector3 leash = f_leash_out.read(p_character);
	const double away = (double)velocity.x * (double)leash.x + (double)velocity.z * (double)leash.z;
	if (away > 0.0) {
		velocity.x = (real_t)((double)velocity.x - (double)leash.x * away);
		velocity.z = (real_t)((double)velocity.z - (double)leash.z * away);
	}

	if (shoved) {
		const Vector3 shove = f_shove_velocity.read(p_character);
		velocity.x = (real_t)((double)velocity.x + (double)shove.x);
		velocity.z = (real_t)((double)velocity.z + (double)shove.z);
	}
	p_character->set_velocity(velocity);

	_apply_floor_pull(p_character);
	const double saved_snap = p_character->get_floor_snap_length();
	const bool stepping = _try_step(p_character, p_character->get_physics_process_delta_time());
	p_character->move_and_slide();
	if (shoved) {
		_clip_shove(p_character, stepping);
	}

	if (stepping) {
		Object *steps = f_steps.read_object(p_character);
		HeroStepMount *mount = steps ? Object::cast_to<HeroStepMount>(f_step_core.read_object(steps)) : nullptr;
		if (mount) {
			mount->finish(saved_snap);
		} else if (steps) {
			steps->call(SNAME("finish"), saved_snap);
		}
		_set_airborne(p_character, false);
		// The step face stops the body for the tick of the rise, so the walk speed goes on over it.
		if (!shoved) {
			Vector3 after = p_character->get_velocity();
			after.x = (real_t)walk_x;
			after.z = (real_t)walk_z;
			p_character->set_velocity(after);
		}
	}

	if (!shoved) {
		return;
	}

	// The walk speed holds the push off a character under the feet, so the shove never stays in it.
	Vector3 after = p_character->get_velocity();
	after.x = (real_t)walk_x;
	after.z = (real_t)walk_z;
	p_character->set_velocity(after);
}

void HeroBodyCore::slide_with_shove() {
	CharacterBody3D *character = _character();
	ERR_FAIL_NULL(character);
	_slide_with_shove(character);
}

void HeroBodyCore::_bind_methods() {
	ClassDB::bind_method(D_METHOD("setup", "character", "classes"), &HeroBodyCore::setup);
	ClassDB::bind_method(D_METHOD("upright_move_speed"), &HeroBodyCore::upright_move_speed);
	ClassDB::bind_method(D_METHOD("health_fraction"), &HeroBodyCore::health_fraction);
	ClassDB::bind_method(D_METHOD("move_speed"), &HeroBodyCore::move_speed);
	ClassDB::bind_method(D_METHOD("character_underfoot"), &HeroBodyCore::character_underfoot);
	ClassDB::bind_method(D_METHOD("is_standing_on_character"), &HeroBodyCore::is_standing_on_character);
	ClassDB::bind_method(D_METHOD("apply_gravity", "delta"), &HeroBodyCore::apply_gravity);
	ClassDB::bind_method(D_METHOD("update_locomotion_anim", "delta", "move_input"), &HeroBodyCore::update_locomotion_anim);
	ClassDB::bind_method(D_METHOD("slide_with_shove"), &HeroBodyCore::slide_with_shove);
	ClassDB::bind_method(D_METHOD("walk_tick", "delta", "idle"), &HeroBodyCore::walk_tick);
	ClassDB::bind_method(D_METHOD("walk_prepare", "delta", "idle"), &HeroBodyCore::walk_prepare);
	ClassDB::bind_method(D_METHOD("movement_direction"), &HeroBodyCore::movement_direction);
}
