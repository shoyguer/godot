/**************************************************************************/
/*  hero_bot_aim.cpp                                                      */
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

#include "hero_bot_aim.h"

#include "core/object/class_db.h"
#include "core/variant/variant_utility.h"
#include "scene/3d/physics/character_body_3d.h"

// The math goes through VariantUtilityFunctions, the functions the GDScript utilities (sin, atan2,
// randf_range, lerpf, angle_difference...) call, so every value matches the script bit for bit.
// GDScript `float` values are doubles and vectors hold real_t; each vector-scalar product is its own
// step, as in the script. Random rolls come from the same global generator, in the same order.
using VU = VariantUtilityFunctions;

static const Vector3 UP(0, 1, 0);

void HeroBotAim::setup(Object *p_body, const Ref<RefCounted> &p_difficulty, const Callable &p_eye, double p_pitch_min, double p_pitch_max) {
	Node3D *body = Object::cast_to<Node3D>(p_body);
	ERR_FAIL_NULL_MSG(body, "HeroBotAim needs the bot body.");
	body_id = body->get_instance_id();
	difficulty = p_difficulty;
	eye = p_eye;
	pitch_min = p_pitch_min;
	pitch_max = p_pitch_max;
}

Node3D *HeroBotAim::_body() const {
	return Object::cast_to<Node3D>(ObjectDB::get_instance(body_id));
}

// A field of the BotDifficulty, read the way the script reads it.
double HeroBotAim::_difficulty(const StringName &p_field) const {
	ERR_FAIL_COND_V(difficulty.is_null(), 0.0);
	return difficulty->get(p_field);
}

// Character.aim_pitch, through Object::get() as the script's `body.aim_pitch`.
double HeroBotAim::_aim_pitch(Node3D *p_body) const {
	return p_body->get(SNAME("aim_pitch"));
}

// The script calls the eye callable at each use; so does this class.
Vector3 HeroBotAim::_eye() const {
	return eye.call();
}

double HeroBotAim::track(int64_t p_node_id, const Vector3 &p_point, const Vector3 &p_velocity, double p_lead_speed, double p_delta, double p_now,
		bool p_on_head, double p_error_override) {
	Node3D *body = _body();
	ERR_FAIL_NULL_V(body, 0.0);
	const double now = p_now;
	// A target hidden for a blink stays the same target, so cover edges cause no flick.
	const bool fresh = p_node_id != tracked_id || now - tracked_at > FORGET_TIME;
	tracked_at = now;
	if (fresh) {
		tracked_id = p_node_id;
		times.clear();
		spots.clear();
		settle = 0.0;
		acquired_at = now;
	}

	_remember(now, p_point);
	const Vector3 eye_pos = _eye();
	// The hand works from where the target stood a moment ago, plus part of the motion.
	const double lag = _difficulty(SNAME("tracking_lag"));
	const Vector3 late = _spot_at(now - lag);
	const Vector3 drift = _spot_at(now - lag * DRIFT_NEAR) - _spot_at(now - lag * DRIFT_FAR);
	Vector3 late_velocity = drift / (real_t)VU::maxf(lag, 0.01);
	if (times.size() < DRIFT_SAMPLES) {
		late_velocity = p_velocity;
	}

	Vector3 guess = late + late_velocity * (real_t)lag * (real_t)_difficulty(SNAME("prediction"));
	guess += late_velocity * (real_t)_flight(eye_pos, guess, p_lead_speed) * (real_t)(1.0 + lead_bias);
	const Vector3 aimed = guess + _wobble_offset(body, eye_pos, guess, p_delta, now, p_on_head, p_error_override);
	wanted = aimed;
	_turn(body, aimed, p_delta, RESPONSE, fresh);
	const Vector3 exact = p_point + p_velocity * (real_t)_flight(eye_pos, p_point, p_lead_speed);
	const double miss = _miss_at(body, exact);
	const double miss_angle = VU::rad_to_deg(VU::atan2(miss, VU::maxf(eye_pos.distance_to(exact), 0.5)));
	if (miss_angle <= SETTLE_CONE) {
		settle = VU::minf(settle + p_delta / SETTLE_TIME, 1.0);
	} else {
		settle = VU::maxf(settle - p_delta * SETTLE_LOSS, 0.0);
	}

	return miss;
}

double HeroBotAim::look(const Vector3 &p_point, double p_delta, double p_response) {
	Node3D *body = _body();
	ERR_FAIL_NULL_V(body, 0.0);
	settle = 0.0;
	wanted = Vector3(Math::INF, Math::INF, Math::INF);
	return _turn(body, p_point, p_delta, p_response, false);
}

bool HeroBotAim::on_wanted(double p_slop) const {
	if (wanted == Vector3(Math::INF, Math::INF, Math::INF)) {
		return false;
	}
	Node3D *body = _body();
	ERR_FAIL_NULL_V(body, false);
	return _miss_at(body, wanted) <= p_slop;
}

void HeroBotAim::roll(double p_burst_swing) {
	const double lead_error = _difficulty(SNAME("lead_error"));
	lead_bias = VU::randf_range(-lead_error, lead_error);
	burst_scale = VU::randf_range(1.0 - p_burst_swing, 1.0 + p_burst_swing);
}

double HeroBotAim::miss_at(const Vector3 &p_point) const {
	Node3D *body = _body();
	ERR_FAIL_NULL_V(body, 0.0);
	return _miss_at(body, p_point);
}

Vector3 HeroBotAim::forward() const {
	Node3D *body = _body();
	ERR_FAIL_NULL_V(body, Vector3());
	return _forward(body);
}

double HeroBotAim::_miss_at(Node3D *p_body, const Vector3 &p_point) const {
	const Vector3 to = p_point - _eye();
	const double along = VU::maxf(to.dot(_forward(p_body)), 0.0);
	return (to - _forward(p_body) * (real_t)along).length();
}

Vector3 HeroBotAim::_forward(Node3D *p_body) const {
	const double yaw = p_body->get_rotation().y;
	const double pitch = _aim_pitch(p_body);
	return Vector3(-VU::sin(yaw) * VU::cos(pitch), VU::sin(pitch), -VU::cos(yaw) * VU::cos(pitch));
}

// Turns yaw and pitch toward p_point. A fresh target with a big gap gets a flick with an overshoot or
// a short fall. Returns the gap left, in degrees.
double HeroBotAim::_turn(Node3D *p_body, const Vector3 &p_point, double p_delta, double p_response, bool p_fresh) {
	const Vector3 to = p_point - _eye();
	if ((double)to.length_squared() < 0.0001) {
		return 0.0;
	}

	const double want_yaw = VU::atan2(-to.x, -to.z);
	const double flat = Vector2(to.x, to.z).length();
	const double want_pitch = VU::atan2(to.y, flat);
	double yaw_gap = VU::angle_difference(p_body->get_rotation().y, want_yaw);
	double pitch_gap = want_pitch - _aim_pitch(p_body);
	const double gap_degrees = VU::rad_to_deg(Vector2(yaw_gap, pitch_gap).length());
	if (p_fresh && gap_degrees > FLICK_ANGLE) {
		const double side = VU::randf() < OVERSHOOT_CHANCE ? 1.0 : SHORT_FLICK;
		Vector2 kick = Vector2(yaw_gap, pitch_gap) * (real_t)_difficulty(SNAME("flick_error"));
		kick = kick * (real_t)side;
		flick = kick * (real_t)VU::randf_range(FLICK_MIN_SHARE, 1.0);
	}

	flick *= (real_t)VU::exp(-p_delta / VU::maxf(_difficulty(SNAME("flick_time")), 0.01));
	yaw_gap += flick.x;
	pitch_gap += flick.y;
	const double share = 1.0 - VU::exp(-p_delta * p_response);
	const double step = VU::deg_to_rad(_difficulty(SNAME("turn_rate"))) * p_delta;
	Vector3 rotation = p_body->get_rotation();
	rotation.y = (real_t)((double)rotation.y + VU::clampf(yaw_gap * share, -step, step));
	p_body->set_rotation(rotation);
	const double pitch = _aim_pitch(p_body) + VU::clampf(pitch_gap * share, -step, step);
	p_body->set(SNAME("aim_pitch"), VU::clampf(pitch, pitch_min, pitch_max));
	return gap_degrees;
}

// Wobble offset in meters across the view at p_point. Shrinks once settled.
Vector3 HeroBotAim::_wobble_offset(Node3D *p_body, const Vector3 &p_eye, const Vector3 &p_point, double p_delta, double p_now, bool p_on_head, double p_error_override) {
	wobble_left -= p_delta;
	if (wobble_left <= 0.0) {
		wobble_left = WOBBLE_PERIOD;
		const double horizontal = VU::randf_range(-1.0, 1.0);
		const double vertical = VU::randf_range(-WOBBLE_VERTICAL, WOBBLE_VERTICAL);
		wobble_goal = Vector2(horizontal, vertical);
	}

	wobble = wobble.lerp(wobble_goal, (real_t)VU::clampf(p_delta * WOBBLE_RESPONSE, 0.0, 1.0));
	double size = p_error_override >= 0.0 ? p_error_override : _difficulty(SNAME("aim_error")) * burst_scale;
	size *= VU::lerpf(1.0, SETTLED_WOBBLE, settle);
	// The first shots on a new target shake more, so a flick rarely lands a clean hit at once.
	const double acquired = (p_now - acquired_at) / VU::maxf(_difficulty(SNAME("acquire_time")), 0.01);
	size *= VU::lerpf(_difficulty(SNAME("acquire_wobble")), 1.0, VU::clampf(acquired, 0.0, 1.0));
	CharacterBody3D *character = Object::cast_to<CharacterBody3D>(p_body);
	const Vector3 velocity = character ? character->get_velocity() : Vector3();
	const double flat_speed = Vector2(velocity.x, velocity.z).length();
	if (flat_speed > MOVING_SPEED) {
		size *= MOVING_WOBBLE;
	}

	const Vector3 view = p_point - p_eye;
	if ((double)view.length_squared() < 0.0001) {
		return Vector3();
	}

	if (p_on_head) {
		size *= HEAD_WOBBLE * VU::maxf(1.0, (double)view.length() / HEAD_STEADY_RANGE);
	}

	const Vector3 right = view.cross(UP).normalized();
	const Vector3 up = right.cross(view).normalized();
	return (right * wobble.x + up * wobble.y) * (real_t)size;
}

// Seconds a projectile of p_speed flies from p_eye to p_point. 0 for hitscan.
double HeroBotAim::_flight(const Vector3 &p_eye, const Vector3 &p_point, double p_speed) {
	if (p_speed <= 0.0) {
		return 0.0;
	}

	return VU::minf((double)p_eye.distance_to(p_point) / p_speed, LEAD_REACH);
}

// Adds the target spot at clock time p_now and drops samples older than HISTORY.
void HeroBotAim::_remember(double p_now, const Vector3 &p_point) {
	times.push_back((float)p_now);
	spots.push_back(p_point);
	while (times.size() > 2 && p_now - (double)times[0] > HISTORY) {
		times.remove_at(0);
		spots.remove_at(0);
	}
}

// Target spot at clock time p_when, blended between the two nearest samples.
Vector3 HeroBotAim::_spot_at(double p_when) const {
	if (spots.is_empty()) {
		return Vector3();
	}

	if (p_when <= (double)times[0]) {
		return spots[0];
	}

	for (int index = times.size() - 1; index > 0; index--) {
		if ((double)times[index - 1] > p_when) {
			continue;
		}

		const double span = VU::maxf((double)times[index] - (double)times[index - 1], 0.0001);
		const double weight = VU::clampf((p_when - (double)times[index - 1]) / span, 0.0, 1.0);
		return spots[index - 1].lerp(spots[index], (real_t)weight);
	}

	return spots[spots.size() - 1];
}

void HeroBotAim::_bind_methods() {
	ClassDB::bind_method(D_METHOD("setup", "body", "difficulty", "eye", "pitch_min", "pitch_max"), &HeroBotAim::setup);
	ClassDB::bind_method(D_METHOD("track", "node_id", "point", "velocity", "lead_speed", "delta", "now", "on_head", "error_override"), &HeroBotAim::track);
	ClassDB::bind_method(D_METHOD("look", "point", "delta", "response"), &HeroBotAim::look);
	ClassDB::bind_method(D_METHOD("on_wanted", "slop"), &HeroBotAim::on_wanted);
	ClassDB::bind_method(D_METHOD("roll", "burst_swing"), &HeroBotAim::roll);
	ClassDB::bind_method(D_METHOD("miss_at", "point"), &HeroBotAim::miss_at);
	ClassDB::bind_method(D_METHOD("forward"), &HeroBotAim::forward);
}
