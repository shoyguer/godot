/**************************************************************************/
/*  hero_motion_core.cpp                                                  */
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

#include "hero_motion_core.h"

#include "core/math/math_funcs.h"
#include "core/object/class_db.h"

// GDScript `float` values are doubles while vectors hold real_t. Every expression converts where the
// GDScript evaluator converts: a double meeting a vector becomes a real_t first, and each
// vector-scalar product stays its own step, as in the script.

static const Vector3 UP(0, 1, 0);

Vector3 HeroMotionCore::turn_flat(const Vector3 &p_dir, const Vector3 &p_goal, double p_max_angle) {
	const double angle = p_dir.signed_angle_to(p_goal, UP);
	return p_dir.rotated(UP, (real_t)CLAMP(angle, -p_max_angle, p_max_angle));
}

Vector3 HeroMotionCore::wish_velocity(const Basis &p_basis, const Vector2 &p_raw_input, double p_move_speed) {
	if (p_raw_input == Vector2()) {
		return Vector3();
	}

	const Vector3 forward = -p_basis.get_column(2).normalized();
	const Vector3 right = p_basis.get_column(0).normalized();
	const Vector2 limited = p_raw_input.limit_length(1.0);
	const Vector3 move_dir = (forward * limited.y + right * limited.x).normalized();
	const double angle_factor = 1.0 - (1.0 - (double)move_dir.dot(forward)) * 0.25;
	const double speed_multiplier = CLAMP(angle_factor, 0.5, 1.0);
	return move_dir * (real_t)p_move_speed * limited.length() * (real_t)speed_multiplier;
}

Vector3 HeroMotionCore::walk(const Vector3 &p_velocity, const Basis &p_basis, const Vector2 &p_raw_input, bool p_grounded, double p_move_speed,
		double p_acceleration, double p_friction, double p_air_control, double p_time_scale, double p_delta) const {
	return walk_step(p_velocity, p_basis, p_raw_input, p_grounded, p_move_speed, p_acceleration, p_friction, p_air_control, p_time_scale, p_delta);
}

Vector3 HeroMotionCore::walk_step(const Vector3 &p_velocity, const Basis &p_basis, const Vector2 &p_raw_input, bool p_grounded, double p_move_speed,
		double p_acceleration, double p_friction, double p_air_control, double p_time_scale, double p_delta) {
	double cap = p_move_speed;
	// In the air the keys reach a small drift only. Past the drift the motion carries.
	if (!p_grounded) {
		cap *= AIR_WISH_SHARE;
	}

	const Vector3 target = wish_velocity(p_basis, p_raw_input, p_move_speed).limit_length((real_t)cap);
	Vector3 flat(p_velocity.x, 0.0, p_velocity.z);
	const double speed = flat.length();
	if (speed > cap + OVERSPEED_MARGIN) {
		// HeroMotion._carry().
		Vector3 dir = flat / (real_t)speed;
		double drag = p_grounded ? RUN_OVERSPEED_DRAG : AIR_DRAG;
		if (target != Vector3()) {
			const Vector3 wish = target.normalized();
			if ((double)dir.dot(wish) < Math::cos(Math::deg_to_rad(STEER_ANGLE))) {
				drag += p_grounded ? p_friction : AIR_BRAKE;
			} else {
				const double turn = p_grounded ? GROUND_TURN : AIR_TURN * p_air_control;
				dir = turn_flat(dir, wish, turn * p_time_scale * p_delta);
			}
		} else if (p_grounded) {
			drag += RUN_IDLE_DRAG;
		}

		if (speed > MOMENTUM_SOFT) {
			drag *= 2.0;
		}

		flat = dir * (real_t)MAX(speed - drag * p_time_scale * p_delta, cap);
	} else {
		// HeroMotion._walk_rate().
		const bool has_input = target != Vector3();
		double rate = has_input ? p_acceleration : p_friction;
		if (!p_grounded) {
			const double share = has_input ? AIR_CONTROL : AIR_IDLE_BRAKE;
			rate = rate * share * p_air_control;
		}
		flat = flat.move_toward(target, (real_t)(rate * p_delta));
	}

	flat = flat.limit_length((real_t)MOMENTUM_MAX);
	return Vector3(flat.x, p_velocity.y, flat.z);
}

void HeroMotionCore::_bind_methods() {
	ClassDB::bind_method(D_METHOD("walk", "velocity", "basis", "raw_input", "grounded", "move_speed", "acceleration", "friction", "air_control", "time_scale", "delta"), &HeroMotionCore::walk);
	ClassDB::bind_static_method("HeroMotionCore", D_METHOD("turn_flat", "dir", "goal", "max_angle"), &HeroMotionCore::turn_flat);
	ClassDB::bind_static_method("HeroMotionCore", D_METHOD("wish_velocity", "basis", "raw_input", "move_speed"), &HeroMotionCore::wish_velocity);
}
