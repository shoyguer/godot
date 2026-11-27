/**************************************************************************/
/*  hero_bot_aim.h                                                        */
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

#include "core/object/ref_counted.h"
#include "core/variant/callable.h"
#include "core/variant/variant.h"

class Node3D;

// Native core of the game's BotAim (components/bot/bot_aim.gd): the hand of a bot, which sees the
// target a moment late, predicts part of the motion, flicks past new targets and wobbles. Holds all
// the state of the GDScript class and runs track(), look(), on_wanted(), roll(), miss_at() and
// forward() in one call each, with the same order of random rolls, eye reads and body writes and the
// same float/double steps, so both classes aim the same way bit for bit.
class HeroBotAim : public RefCounted {
	GDCLASS(HeroBotAim, RefCounted);

public:
	// Constants of bot_aim.gd.
	static constexpr double RESPONSE = 14.0;
	static constexpr double LOOK_RESPONSE = 7.0;
	static constexpr double FLICK_ANGLE = 25.0;
	static constexpr double OVERSHOOT_CHANCE = 0.7;
	static constexpr double WOBBLE_PERIOD = 0.45;
	static constexpr double SETTLED_WOBBLE = 0.55;
	static constexpr double SETTLE_TIME = 0.6;
	static constexpr double SETTLE_CONE = 3.0;
	static constexpr double MOVING_WOBBLE = 1.35;
	static constexpr double MOVING_SPEED = 2.5;
	static constexpr double HISTORY = 0.6;
	static constexpr double FORGET_TIME = 0.8;
	static constexpr double LEAD_REACH = 1.0;
	static constexpr double DRIFT_NEAR = 0.5;
	static constexpr double DRIFT_FAR = 1.5;
	static constexpr int DRIFT_SAMPLES = 3;
	static constexpr double SETTLE_LOSS = 2.0;
	static constexpr double SHORT_FLICK = -0.6;
	static constexpr double FLICK_MIN_SHARE = 0.5;
	static constexpr double WOBBLE_VERTICAL = 0.6;
	static constexpr double WOBBLE_RESPONSE = 6.0;
	static constexpr double HEAD_WOBBLE = 1.35;
	static constexpr double HEAD_STEADY_RANGE = 12.0;

private:
	ObjectID body_id;
	Ref<RefCounted> difficulty;
	Callable eye;
	double pitch_min = 0.0;
	double pitch_max = 0.0;

	int64_t tracked_id = 0;
	double tracked_at = -Math::INF;
	PackedFloat32Array times;
	PackedVector3Array spots;
	Vector2 wobble;
	Vector2 wobble_goal;
	double wobble_left = 0.0;
	Vector2 flick;
	double settle = 0.0;
	double acquired_at = -Math::INF;
	double lead_bias = 0.0;
	double burst_scale = 1.0;
	Vector3 wanted = Vector3(Math::INF, Math::INF, Math::INF);

	Node3D *_body() const;
	double _difficulty(const StringName &p_field) const;
	double _aim_pitch(Node3D *p_body) const;
	Vector3 _eye() const;

	double _turn(Node3D *p_body, const Vector3 &p_point, double p_delta, double p_response, bool p_fresh);
	Vector3 _wobble_offset(Node3D *p_body, const Vector3 &p_eye, const Vector3 &p_point, double p_delta, double p_now, bool p_on_head, double p_error_override);
	static double _flight(const Vector3 &p_eye, const Vector3 &p_point, double p_speed);
	void _remember(double p_now, const Vector3 &p_point);
	Vector3 _spot_at(double p_when) const;
	Vector3 _forward(Node3D *p_body) const;
	double _miss_at(Node3D *p_body, const Vector3 &p_point) const;

protected:
	static void _bind_methods();

public:
	// p_body is the Character, p_difficulty its BotDifficulty, p_eye the pilot's eye callable, and the
	// pitch limits those of PlayerCamera.
	void setup(Object *p_body, const Ref<RefCounted> &p_difficulty, const Callable &p_eye, double p_pitch_min, double p_pitch_max);

	// BotAim.track(). p_node_id is the instance id of the target node, or 0; p_now is BotPilot.clock.
	double track(int64_t p_node_id, const Vector3 &p_point, const Vector3 &p_velocity, double p_lead_speed, double p_delta, double p_now, bool p_on_head, double p_error_override);
	double look(const Vector3 &p_point, double p_delta, double p_response);
	bool on_wanted(double p_slop) const;
	void roll(double p_burst_swing);
	double miss_at(const Vector3 &p_point) const;
	Vector3 forward() const;
};
