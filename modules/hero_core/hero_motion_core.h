/**************************************************************************/
/*  hero_motion_core.h                                                    */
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

#include "core/math/basis.h"
#include "core/math/vector2.h"
#include "core/math/vector3.h"
#include "core/object/ref_counted.h"

// Native core of the planar walk of the game's HeroMotion (components/move_component/hero_motion.gd):
// walk(), wish_velocity(), _walk_rate(), _carry() and turn_flat() in one call. The GDScript class
// reads the body values and hands them over; this class does the math with the same float/double
// steps as the GDScript evaluator, so both give the same velocity bit for bit.
class HeroMotionCore : public RefCounted {
	GDCLASS(HeroMotionCore, RefCounted);

public:
	// Constants of hero_motion.gd used by the walk.
	static constexpr double AIR_CONTROL = 0.6;
	static constexpr double AIR_IDLE_BRAKE = 0.2;
	static constexpr double AIR_WISH_SHARE = 0.35;
	static constexpr double RUN_OVERSPEED_DRAG = 9.0;
	static constexpr double RUN_IDLE_DRAG = 13.0;
	static constexpr double AIR_DRAG = 0.65;
	static constexpr double AIR_BRAKE = 4.0;
	static constexpr double GROUND_TURN = 5.0;
	static constexpr double AIR_TURN = 2.5;
	static constexpr double STEER_ANGLE = 100.0;
	static constexpr double MOMENTUM_SOFT = 16.0;
	static constexpr double MOMENTUM_MAX = 22.0;
	static constexpr double OVERSPEED_MARGIN = 0.05;

	// HeroMotion.turn_flat().
	static Vector3 turn_flat(const Vector3 &p_dir, const Vector3 &p_goal, double p_max_angle);

	// HeroMotion.wish_velocity() for a body with p_basis moving at p_move_speed.
	static Vector3 wish_velocity(const Basis &p_basis, const Vector2 &p_raw_input, double p_move_speed);

	// HeroMotion.walk(): the body velocity after one walk tick. Only x and z change. p_move_speed,
	// p_acceleration, p_friction, p_air_control and p_time_scale are the body's current_move_speed,
	// move_acceleration, move_friction, air_control and time_scale_of(MOVE); all are pure reads,
	// so reading each once gives what the GDScript reads give.
	Vector3 walk(const Vector3 &p_velocity, const Basis &p_basis, const Vector2 &p_raw_input, bool p_grounded, double p_move_speed,
			double p_acceleration, double p_friction, double p_air_control, double p_time_scale, double p_delta) const;
	// The same walk for native callers such as HeroBodyCore.walk_tick().
	static Vector3 walk_step(const Vector3 &p_velocity, const Basis &p_basis, const Vector2 &p_raw_input, bool p_grounded, double p_move_speed,
			double p_acceleration, double p_friction, double p_air_control, double p_time_scale, double p_delta);

protected:
	static void _bind_methods();
};
