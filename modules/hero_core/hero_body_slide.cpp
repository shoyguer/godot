/**************************************************************************/
/*  hero_body_slide.cpp                                                   */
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

// HeroSlide (components/move_component/hero_slide.gd) for HeroBodyCore: update() and drive() of the
// body's HeroSlide object. The slide's state stays in that object's variables: each is read where the
// script reads it and written where the script writes it (plain variables, so a write of the same
// value is skipped), so the script's other methods (is_active, stop, end_speed) see the same state.

#include "hero_body_core.h"

#include "hero_motion_core.h"

#include "core/variant/variant_utility.h"
#include "scene/3d/physics/character_body_3d.h"
#include "scene/resources/3d/world_3d.h"
#include "servers/physics_3d/physics_server_3d.h"

using VU = VariantUtilityFunctions;

// True when two values are the same bit for bit, so -0.0 and 0.0 differ as the script's write keeps them.
static bool _same_value(const Variant &p_a, const Variant &p_b) {
	if (p_a.get_type() != p_b.get_type()) {
		return false;
	}
	switch (p_a.get_type()) {
		case Variant::FLOAT: {
			const double a = p_a;
			const double b = p_b;
			return memcmp(&a, &b, sizeof(double)) == 0;
		}
		case Variant::VECTOR3: {
			const Vector3 a = p_a;
			const Vector3 b = p_b;
			return memcmp(&a, &b, sizeof(Vector3)) == 0;
		}
		default:
			return p_a == p_b;
	}
}

// Writes a plain variable of a script object when its value changes. With no setter, skipping the
// write of the same value leaves the object as the script's write would.
static void _put(Object *p_object, HeroField &p_field, const Variant &p_value) {
	if (!_same_value(p_field.read(p_object), p_value)) {
		p_object->set(p_field.get_name(), p_value);
	}
}

void HeroBodyCore::_read_slide_constants(const Ref<Script> &p_slide_script) {
	if (p_slide_script.is_null()) {
		return;
	}
	HashMap<StringName, Variant> constants;
	p_slide_script->get_constants(&constants);
	const auto take = [&constants](const char *p_name, double &r_value) {
		const Variant *value = constants.getptr(StringName(p_name));
		if (value) {
			r_value = *value;
		}
	};
	const Variant *ice = constants.getptr(StringName("ICE_META"));
	if (ice) {
		slide.ice_meta = *ice;
	}
	take("MIN_START", slide.min_start);
	take("RESTART_DELAY", slide.restart_delay);
	take("FRICTION", slide.friction);
	take("BRAKE", slide.brake);
	take("TURN", slide.turn);
	take("SLOPE_GAIN", slide.slope_gain);
	take("SLOPE_LIMIT", slide.slope_limit);
	take("SLOPE_WINDOW", slide.slope_window);
	take("SLOPE_SKIP", slide.slope_skip);
	take("SNAP", slide.snap);
	take("END_SPEED", slide.end_speed);
	take("RISE_SPEED", slide.rise_speed);
	take("SLOPE_MIN_SPEED", slide.slope_min_speed);
	take("HUG_SPEED", slide.hug_speed);
	take("FLOOR_UP", slide.floor_up);
	take("MOMENTUM_MARGIN", slide.momentum_margin);
	take("STEP_DROP_MIN", slide.step_drop_min);
	take("LEAP_BOOST", slide.leap_boost);
	take("LEAP_MIN_SPEED", slide.leap_min_speed);
	take("LEAP_LIFT_SCALE", slide.leap_lift_scale);
	take("LEAP_KEEP", slide.leap_keep);
	take("LEAP_RESET", slide.leap_reset);
}

// Character._slide_driver(): the HeroSlide of the body, made by the script on first use.
Object *HeroBodyCore::_slide_driver(CharacterBody3D *p_character) {
	Object *slide_object = f_slide.read_object(p_character);
	if (!slide_object) {
		slide_object = p_character->call(SNAME("_slide_driver")).get_validated_object();
	}
	return slide_object;
}

// Character.slide_active(): _slide != null and _slide.is_active().
bool HeroBodyCore::_slide_active(CharacterBody3D *p_character) {
	Object *slide_object = f_slide.read_object(p_character);
	return slide_object && (bool)f_sl_active.read(slide_object);
}

// Character.slide_style(): null with no body, for a flyer, or while the hero allows no slide; else the
// hero's style. The hero scripts decide both.
Variant HeroBodyCore::_slide_style(CharacterBody3D *p_character) {
	Object *hero = f_body.read_object(p_character);
	if (!hero || _is_flyer(p_character) || !(bool)hero->call(SNAME("allows_slide"))) {
		return Variant();
	}
	return hero->call(SNAME("slide_style"));
}

// HeroSlide.update(wanted).
bool HeroBodyCore::_slide_update(CharacterBody3D *p_character, Object *p_slide, int p_wanted) {
	// The style and the footing stay the same for the whole update, so each is read once.
	const Variant style_value = _slide_style(p_character);
	_put(p_slide, f_sl_style, style_value);
	Object *style = style_value.get_validated_object();
	const bool supported = _supported(p_character);
	_put(p_slide, f_sl_supported, supported);
	_slide_tick_timers(p_character, p_slide, supported);
	// A natural glide ignores the crouch key.
	int wanted = p_wanted;
	if (style && (bool)f_style_natural.read(style)) {
		wanted = stance_stand;
	}

	const bool crouch = wanted == stance_crouch;
	// A slide starts on the crouch press, or on a landing with the crouch held.
	const bool fresh = crouch && (!(bool)f_sl_crouch_held.read(p_slide) || (supported && !(bool)f_sl_was_supported.read(p_slide)));
	_put(p_slide, f_sl_fresh, fresh);
	const bool sliding = _slide_step(p_character, p_slide, style, supported, wanted);
	_put(p_slide, f_sl_crouch_held, crouch);
	_put(p_slide, f_sl_was_supported, supported);
	return sliding;
}

// HeroSlide._update(wanted), with _style and _supported as update() just set them.
bool HeroBodyCore::_slide_step(CharacterBody3D *p_character, Object *p_slide, Object *p_style, bool p_supported, int p_wanted) {
	const double delta = p_character->get_physics_process_delta_time();
	const bool active = f_sl_active.read(p_slide);
	// The slope reads from the ground. Short hops between stair steps keep the reading.
	if (active || p_supported) {
		_slide_measure(p_character, p_slide, delta);
	}

	// A slide rides over stair steps: up through the step mount, down onto the next step.
	const bool held = active && ((bool)f_sl_auto.read(p_slide) || p_wanted == stance_crouch);
	if (held && (_is_mounting_step(p_character) || _slide_hug_floor(p_character, p_supported, delta, -Math::INF))) {
		p_character->set_floor_snap_length(slide.snap);
		return true;
	}

	// A hero sliding on slopes slides down stairs on its own: a step edge with floor just under the
	// next spot starts the slide.
	if (!active && p_style && (bool)f_style_slopes.read(p_style) && (double)f_sl_slope.read(p_slide) >= 0.0 &&
			_slide_hug_floor(p_character, p_supported, delta, slide.step_drop_min)) {
		const Vector3 velocity = p_character->get_velocity();
		const Vector2 flat(velocity.x, velocity.z);
		if ((double)flat.length() >= slide.slope_min_speed) {
			_slide_start(p_character, p_slide);
			_put(p_slide, f_sl_auto, true);
			p_character->set_floor_snap_length(slide.snap);
			return true;
		}
	}

	if (!p_supported) {
		if (active) {
			_slide_stop(p_character, p_slide);
		}

		return false;
	}

	if (active) {
		if (_slide_keeps(p_character, p_slide, p_style, p_wanted)) {
			p_character->set_floor_snap_length(slide.snap);
			return true;
		}

		_slide_stop(p_character, p_slide);
		return false;
	}

	if (!_slide_starts(p_character, p_slide, p_style, p_wanted)) {
		return false;
	}

	_slide_start(p_character, p_slide);
	return true;
}

// HeroSlide._tick_timers(supported): the wait for the next slide, and the slide jump boost coming back
// after a while on the floor.
void HeroBodyCore::_slide_tick_timers(CharacterBody3D *p_character, Object *p_slide, bool p_supported) {
	const double delta = p_character->get_physics_process_delta_time();
	_put(p_slide, f_sl_rest_left, VU::maxf((double)f_sl_rest_left.read(p_slide) - delta, 0.0));
	// The floor time stops at the reset, so the value holds still once the boost is whole.
	const double floor_time = p_supported ? VU::minf((double)f_sl_floor_time.read(p_slide) + delta, slide.leap_reset) : 0.0;
	_put(p_slide, f_sl_floor_time, floor_time);
	if (floor_time >= slide.leap_reset) {
		_put(p_slide, f_sl_leap_share, 1.0);
	}
}

// HeroSlide.stop().
void HeroBodyCore::_slide_stop(CharacterBody3D *p_character, Object *p_slide) {
	if (!(bool)f_sl_active.read(p_slide)) {
		return;
	}

	p_slide->set(f_sl_active.get_name(), false);
	_put(p_slide, f_sl_rest_left, slide.restart_delay);
	if ((double)p_character->get_velocity().y <= slide.rise_speed) {
		p_character->set_floor_snap_length(ground_snap_length);
	}
}

// Character.slide_leap(): HeroSlide.leap() of the body's slide, if it has one. The jump leaving a fast
// slide leaps long and low, less on each slide jump in a row. Runs right after the jump set the rise.
void HeroBodyCore::_slide_leap(CharacterBody3D *p_character) {
	Object *slide_object = f_slide.read_object(p_character);
	if (!slide_object || !(bool)f_sl_active.read(slide_object)) {
		return;
	}

	const Vector3 velocity = p_character->get_velocity();
	Vector3 flat(velocity.x, 0.0, velocity.z);
	const double speed = flat.length();
	if (speed < VU::maxf(slide.leap_min_speed * _upright_move_speed(p_character), 0.01)) {
		return;
	}

	const double share = f_sl_leap_share.read(slide_object);
	const double boosted = VU::minf(speed + slide.leap_boost * share, momentum_max);
	flat *= (real_t)(boosted / speed);
	Vector3 after = velocity;
	after.x = flat.x;
	after.z = flat.z;
	after.y = (real_t)((double)velocity.y * slide.leap_lift_scale);
	p_character->set_velocity(after);
	_put(slide_object, f_sl_leap_share, share * slide.leap_keep);
	// The tick after the jump may still read as on the floor, so the floor time starts over here.
	_put(slide_object, f_sl_floor_time, 0.0);
}

// HeroSlide.drive(delta, raw_input): friction, slope gain or loss, and a slow turn toward the keys.
void HeroBodyCore::_slide_drive(CharacterBody3D *p_character, Object *p_slide, double p_delta, const Vector2 &p_raw_input) {
	const Vector3 velocity = p_character->get_velocity();
	Vector3 flat(velocity.x, 0.0, velocity.z);
	double speed = flat.length();
	Vector3 dir = speed > 0.01 ? flat / (real_t)speed : (Vector3)f_sl_heading.read(p_slide);
	// The rise onto a stair step stops the body against the step face, so the slide keeps the speed.
	if (_is_mounting_step(p_character)) {
		const double kept = f_sl_speed.read(p_slide);
		if (kept > speed) {
			speed = kept;
			dir = f_sl_heading.read(p_slide);
		}
	}

	if (speed < 0.01 || dir == Vector3()) {
		return;
	}

	const Variant style_value = _slide_style(p_character);
	Object *style = style_value.get_validated_object();
	double friction = slide.friction;
	double turn = slide.turn;
	if (style) {
		friction *= (double)f_style_friction.read(style);
		turn *= (double)f_style_turn.read(style);
		if (_slide_on_ice(p_character)) {
			friction *= (double)f_style_ice.read(style);
		}
	}

	const double scale = _time_scale(p_character, part_move);
	// HeroMotion.wish_velocity(raw_input): zero with no input, before the walk speed is read.
	Vector3 wish;
	if (p_raw_input != Vector2()) {
		const Basis basis = p_character->get_global_basis();
		wish = HeroMotionCore::wish_velocity(basis, p_raw_input, _move_speed(p_character));
	}
	if (wish != Vector3()) {
		const Vector3 goal = wish.normalized();
		if ((double)dir.dot(goal) < -0.5) {
			friction += slide.brake;
		} else if ((double)dir.dot(goal) > 0.0) {
			dir = HeroMotionCore::turn_flat(dir, goal, turn * scale * p_delta);
		}
	}

	const double gravity = p_character->get_gravity().length();
	speed += (gravity * (double)f_sl_slope.read(p_slide) * slide.slope_gain - friction) * scale * p_delta;
	const double kept = VU::clampf(speed, 0.0, momentum_max);
	_put(p_slide, f_sl_speed, kept);
	_put(p_slide, f_sl_heading, dir);
	flat = dir * (real_t)kept;
	Vector3 after = p_character->get_velocity();
	after.x = flat.x;
	after.z = flat.z;
	p_character->set_velocity(after);
}

// HeroSlide._starts(wanted).
bool HeroBodyCore::_slide_starts(CharacterBody3D *p_character, Object *p_slide, Object *p_style, int p_wanted) {
	const Vector3 velocity = p_character->get_velocity();
	if ((double)velocity.y > slide.rise_speed || !p_style) {
		return false;
	}

	const Vector2 flat(velocity.x, velocity.z);
	_put(p_slide, f_sl_auto, false);
	if ((bool)f_style_slopes.read(p_style) && (double)f_sl_slope.read(p_slide) >= (double)f_style_slope_start.read(p_style)) {
		const bool auto_start = (double)flat.length() >= slide.slope_min_speed;
		_put(p_slide, f_sl_auto, auto_start);
		if (auto_start) {
			return true;
		}
	}

	if ((bool)f_style_natural.read(p_style)) {
		const bool auto_start = (double)flat.length() >= _slide_start_speed(p_character, p_style);
		_put(p_slide, f_sl_auto, auto_start);
		return auto_start;
	}

	if (p_wanted != stance_crouch) {
		return false;
	}

	// A slide starts on the crouch press, or on a landing with the crouch held. A crouch walk stays
	// a crouch walk.
	const bool landing = (bool)f_sl_supported.read(p_slide) && !(bool)f_sl_was_supported.read(p_slide);
	if (!(bool)f_sl_fresh.read(p_slide) || ((int)f_move_stance.read(p_character) == stance_crouch && !landing)) {
		return false;
	}

	// Right after a slide only a landing slides again.
	if ((double)f_sl_rest_left.read(p_slide) > 0.0 && !landing) {
		return false;
	}

	return (double)flat.length() >= _slide_start_speed(p_character, p_style);
}

// HeroSlide._keeps(wanted).
bool HeroBodyCore::_slide_keeps(CharacterBody3D *p_character, Object *p_slide, Object *p_style, int p_wanted) {
	const Vector3 velocity = p_character->get_velocity();
	if ((double)velocity.y > slide.rise_speed || !p_style) {
		return false;
	}

	const Vector2 flat(velocity.x, velocity.z);
	const bool fast = (double)flat.length() >= _slide_end_speed(p_character, p_style);
	if ((bool)f_sl_auto.read(p_slide)) {
		if (p_wanted == stance_crouch) {
			_put(p_slide, f_sl_auto, false);
		}

		return fast || ((bool)f_style_slopes.read(p_style) && (double)f_sl_slope.read(p_slide) >= (double)f_style_slope_start.read(p_style) * 0.5);
	}

	return p_wanted == stance_crouch && fast;
}

// HeroSlide._start_speed(style).
double HeroBodyCore::_slide_start_speed(CharacterBody3D *p_character, Object *p_style) {
	const double walk = _upright_move_speed(p_character);
	if ((bool)f_style_natural.read(p_style)) {
		return walk + slide.momentum_margin;
	}

	return slide.min_start * walk;
}

// HeroSlide._end_speed(style).
double HeroBodyCore::_slide_end_speed(CharacterBody3D *p_character, Object *p_style) {
	const double walk = _upright_move_speed(p_character);
	if ((bool)f_style_natural.read(p_style)) {
		return walk;
	}

	return slide.end_speed * walk;
}

// HeroSlide._start(): the slide carries the flat speed of the body.
void HeroBodyCore::_slide_start(CharacterBody3D *p_character, Object *p_slide) {
	const Vector3 velocity = p_character->get_velocity();
	Vector3 flat(velocity.x, 0.0, velocity.z);
	const double speed = flat.length();
	const Vector3 dir = flat.normalized();
	const double kept = VU::minf(speed, momentum_max);
	_put(p_slide, f_sl_speed, kept);
	_put(p_slide, f_sl_heading, dir);
	flat = dir * (real_t)kept;
	Vector3 after = p_character->get_velocity();
	after.x = flat.x;
	after.z = flat.z;
	p_character->set_velocity(after);
	p_character->set_floor_snap_length(slide.snap);
	_put(p_slide, f_sl_active, true);
}

// HeroSlide._measure_slope(delta): the height lost per meter of run, so stair steps read as a ramp.
void HeroBodyCore::_slide_measure(CharacterBody3D *p_character, Object *p_slide, double p_delta) {
	const Vector3 spot = p_character->get_global_position();
	const Vector3 moved = spot - (Vector3)f_sl_last_spot.read(p_slide);
	_put(p_slide, f_sl_last_spot, spot);
	const double run = Vector2(moved.x, moved.z).length();
	if (run < 0.001 || (double)moved.length() > slide.slope_skip) {
		return;
	}

	// The drop and the run average apart.
	const double blend = 1.0 - VU::exp(-p_delta / slide.slope_window);
	const double drop = VU::lerpf(f_sl_drop.read(p_slide), -(double)moved.y, blend);
	_put(p_slide, f_sl_drop, drop);
	const double run_mean = VU::lerpf(f_sl_run.read(p_slide), run, blend);
	_put(p_slide, f_sl_run, run_mean);
	_put(p_slide, f_sl_slope, VU::clampf(drop / VU::maxf(run_mean, 0.001), -slide.slope_limit, slide.slope_limit));
}

// HeroSlide._hug_floor(delta, min_drop): drops a sliding body off a stair edge onto the floor under the
// next spot, within SNAP.
bool HeroBodyCore::_slide_hug_floor(CharacterBody3D *p_character, bool p_supported, double p_delta, double p_min_drop) {
	if (p_supported || (double)p_character->get_velocity().y > slide.rise_speed) {
		return false;
	}

	const Vector3 velocity = p_character->get_velocity();
	const Vector3 flat(velocity.x, 0.0, velocity.z);
	const Vector3 ahead = p_character->get_global_position() + flat * (real_t)p_delta;
	Ref<World3D> world = p_character->get_world_3d();
	ERR_FAIL_COND_V(world.is_null(), false);
	PhysicsDirectSpaceState3D *space = world->get_direct_space_state();
	ERR_FAIL_NULL_V(space, false);
	// PhysicsRayQueryParameters3D.create(top, bottom, collision_mask) with the body excluded.
	PhysicsServer3DTypes::RayParameters params;
	params.from = ahead + Vector3(0, 1, 0) * (real_t)0.2;
	params.to = ahead + Vector3(0, -1, 0) * (real_t)slide.snap;
	params.collision_mask = p_character->get_collision_mask();
	params.exclude.insert(p_character->get_rid());
	PhysicsServer3DTypes::RayResult hit;
	if (!space->intersect_ray(params, hit)) {
		return false;
	}

	if ((double)hit.normal.y < slide.floor_up) {
		return false;
	}

	const double drop = (double)p_character->get_global_position().y - (double)hit.position.y;
	if (drop < p_min_drop) {
		return false;
	}

	if (drop > 0.0) {
		Vector3 after = p_character->get_velocity();
		after.y = (real_t)(-VU::minf(drop / VU::maxf(p_delta, 0.001), slide.hug_speed));
		p_character->set_velocity(after);
	}

	return true;
}

// HeroSlide._on_ice(): the body stands on a floor tagged ICE_META.
bool HeroBodyCore::_slide_on_ice(CharacterBody3D *p_character) {
	for (int index = 0; index < p_character->get_slide_collision_count(); index++) {
		const PhysicsServer3DTypes::MotionResult hit = p_character->get_slide_collision(index);
		if (hit.collision_count <= 0 || (double)hit.collisions[0].normal.y < 0.7) {
			continue;
		}

		if (!hit.collisions[0].collider_id.is_valid()) {
			continue;
		}
		const Node *node = Object::cast_to<Node>(ObjectDB::get_instance(hit.collisions[0].collider_id));
		if (!node) {
			continue;
		}

		if (node->has_meta(slide.ice_meta)) {
			return true;
		}
	}

	return false;
}
