/**************************************************************************/
/*  hero_trail_swoosh.cpp                                                 */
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

#include "hero_trail_swoosh.h"

#include "core/math/math_defs.h"
#include "core/variant/variant_utility.h"
#include "scene/resources/curve.h"
#include "scene/resources/immediate_mesh.h"

// GDScript `float` values are doubles and vectors hold real_t; each vector-scalar product is its own
// step, as in the scripts, and the scalar helpers are the ones the GDScript utilities call.
using VU = VariantUtilityFunctions;

void HeroTrailSwoosh::configure(const Dictionary &p_settings) {
	if (p_settings.has("steps")) {
		steps = MAX(1, (int)p_settings["steps"]);
	}
	if (p_settings.has("width")) {
		width = p_settings["width"];
	}
	if (p_settings.has("face_camera")) {
		face_camera = p_settings["face_camera"];
	}
	if (p_settings.has("rise")) {
		rise = String(p_settings["rise"]) == "smoothstep" ? RISE_SMOOTHSTEP : RISE_SINE;
	}
	if (p_settings.has("fall")) {
		fall = String(p_settings["fall"]) == "smoothstep" ? FALL_SMOOTHSTEP : FALL_COSINE_POW;
	}
	if (p_settings.has("widest_at")) {
		widest_at = p_settings["widest_at"];
	}
	if (p_settings.has("head_width")) {
		head_width = p_settings["head_width"];
	}
	if (p_settings.has("fall_power")) {
		fall_power = p_settings["fall_power"];
	}
	if (p_settings.has("width_curve")) {
		width_curve = p_settings["width_curve"];
	}
	if (p_settings.has("inner_share")) {
		inner_share = p_settings["inner_share"];
	}
	if (p_settings.has("keep_face")) {
		keep_face = p_settings["keep_face"];
	}
}

// Width share at an age: the curve when set, else the rise and the fall. lerpf(0, 1, x) is x exactly, so
// a rise from 0 is the bare ease.
double HeroTrailSwoosh::_width_at(double p_age) const {
	if (width_curve.is_valid()) {
		return width_curve->sample_baked((real_t)p_age);
	}

	if (p_age <= widest_at) {
		const double t = p_age / widest_at;
		const double ease = rise == RISE_SINE ? VU::sin(t * Math::PI * 0.5) : VU::smoothstep(0.0, 1.0, t);
		return VU::lerpf(head_width, 1.0, ease);
	}

	const double u = (p_age - widest_at) / (1.0 - widest_at);
	if (fall == FALL_COSINE_POW) {
		return VU::pow(VU::cos(u * Math::PI * 0.5), fall_power);
	}
	return VU::smoothstep(1.0, 0.0, u);
}

// The way from the tip path toward the inner edge: mostly across the path as the camera sees it, on the
// hilt side, with some of the blade direction mixed in.
Vector3 HeroTrailSwoosh::_side(const Vector3 &p_at, const Vector3 &p_along, const Vector3 &p_blade, const Vector3 &p_eye, bool p_has_eye) const {
	const Vector3 inward = p_blade.normalized();
	if (!p_has_eye || (double)p_along.length_squared() < 0.000001) {
		return inward;
	}

	Vector3 across = p_along.cross(p_at - p_eye);
	if ((double)across.length_squared() < 0.000001) {
		return inward;
	}

	across = across.normalized();
	if (across.dot(inward) < 0.0) {
		across = -across;
	}

	const Vector3 side = across.lerp(inward, (real_t)(1.0 - face_camera));
	if ((double)side.length_squared() < 0.000001) {
		return inward;
	}

	return side.normalized();
}

void HeroTrailSwoosh::build(const HeroTrailFrame &p_frame, ImmediateMesh *p_mesh) const {
	for (const HeroTrailStroke *stroke : p_frame.strokes) {
		_build_stroke(*stroke, p_frame, p_mesh);
	}
}

// The stroke smoothed into points, blade sides and ages, then one strip.
void HeroTrailSwoosh::_build_stroke(const HeroTrailStroke &p_stroke, const HeroTrailFrame &p_frame, ImmediateMesh *p_mesh) const {
	const LocalVector<HeroTrailSample> &samples = p_stroke.samples;
	const int count = samples.size();
	if (count < 2) {
		return;
	}

	LocalVector<Vector3> points;
	LocalVector<Vector3> sides;
	LocalVector<float> ages;
	const int last_sample = count - 1;
	auto add = [&](int p_i, double p_u) {
		const int before = MAX(p_i - 1, 0);
		const int after = MIN(p_i + 2, last_sample);
		points.push_back(samples[p_i].point.cubic_interpolate(samples[p_i + 1].point, samples[before].point, samples[after].point, (real_t)p_u));
		const Vector3 blade_a = samples[p_i].extra[0] - samples[p_i].point;
		const Vector3 blade_b = samples[p_i + 1].extra[0] - samples[p_i + 1].point;
		sides.push_back(blade_a.lerp(blade_b, (real_t)p_u));
		const double at = VU::lerpf(samples[p_i].time, samples[p_i + 1].time, p_u);
		ages.push_back((float)VU::clampf((p_frame.clock - at) / p_frame.life, 0.0, 1.0));
	};

	for (int i = 0; i < count - 1; i++) {
		for (int step = 0; step < steps; step++) {
			add(i, double(step) / double(steps));
		}
	}
	add(count - 2, 1.0);

	const bool has_eye = p_frame.has_camera;
	const Vector3 eye = has_eye ? p_frame.eye : Vector3();
	const int last = points.size() - 1;
	Vector3 last_side;
	p_mesh->surface_begin(Mesh::PRIMITIVE_TRIANGLE_STRIP);
	for (int i = 0; i <= last; i++) {
		const Vector3 along = points[MIN(i + 1, last)] - points[MAX(i - 1, 0)];
		Vector3 side = _side(points[i], along, sides[i], eye, has_eye);
		if (keep_face) {
			if (side.dot(last_side) < 0.0) {
				side = -side;
			}
			last_side = side;
		}

		const double age = ages[i];
		const double reach = width * _width_at(age);
		p_mesh->surface_set_uv(Vector2((real_t)age, 0.0));
		p_mesh->surface_add_vertex(points[i] + side * (real_t)reach);
		p_mesh->surface_set_uv(Vector2((real_t)age, 1.0));
		if (inner_share > 0.0) {
			p_mesh->surface_add_vertex(points[i] - side * (real_t)reach * (real_t)inner_share);
		} else {
			p_mesh->surface_add_vertex(points[i]);
		}
	}

	p_mesh->surface_end();
}
