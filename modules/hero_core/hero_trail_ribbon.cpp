/**************************************************************************/
/*  hero_trail_ribbon.cpp                                                 */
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

#include "hero_trail_ribbon.h"

#include "core/variant/variant_utility.h"
#include "scene/resources/immediate_mesh.h"

// GDScript `float` values are doubles and vectors hold real_t; each vector-scalar product is its own
// step, as in the scripts, and the scalar helpers are the ones the GDScript utilities call.
using VU = VariantUtilityFunctions;

static const Vector3 UP(0, 1, 0);

void HeroTrailRibbon::configure(const Dictionary &p_settings) {
	if (p_settings.has("side")) {
		side = String(p_settings["side"]) == "end_on" ? SIDE_END_ON : SIDE_CROSS;
	}
	if (p_settings.has("width_mode")) {
		width_mode = String(p_settings["width_mode"]) == "life" ? WIDTH_LIFE : WIDTH_ALONG;
	}
	if (p_settings.has("width")) {
		width = p_settings["width"];
	}
	if (p_settings.has("tail_width")) {
		tail_width = p_settings["tail_width"];
	}
	if (p_settings.has("tail_share")) {
		tail_share = p_settings["tail_share"];
	}
	if (p_settings.has("uv_x")) {
		uv_x = String(p_settings["uv_x"]) == "metres" ? CHANNEL_METRES : CHANNEL_ALONG;
	}
	if (p_settings.has("alpha")) {
		alpha = String(p_settings["alpha"]) == "life" ? CHANNEL_LIFE : CHANNEL_FADE;
	}
	if (p_settings.has("slide_tail")) {
		slide_tail = p_settings["slide_tail"];
	}
	if (p_settings.has("life_floor")) {
		life_floor = p_settings["life_floor"];
	}
	if (p_settings.has("end_on_from")) {
		end_on_from = p_settings["end_on_from"];
	}
	if (p_settings.has("end_on_to")) {
		end_on_to = p_settings["end_on_to"];
	}
}

// The "end_on" side: the unit way across the streak, square to the path and the eye line; seen nearly
// end on, that way swings about, so it eases over to the camera's right.
Vector3 HeroTrailRibbon::_facing_side(const Vector3 &p_ahead, const Vector3 &p_to_eye, const Vector3 &p_right) const {
	if ((double)p_ahead.length_squared() < 0.000001 || (double)p_to_eye.length_squared() < 0.000001) {
		return p_right;
	}

	const Vector3 way = p_ahead.normalized();
	const Vector3 across = way.cross(p_to_eye.normalized());
	const double end_on = VU::smoothstep(end_on_from, end_on_to, VU::absf(way.dot(p_to_eye.normalized())));
	if (end_on <= 0.0) {
		return across.normalized();
	}

	const Vector3 flat = across.dot(p_right) >= 0.0 ? p_right : -p_right;
	const Vector3 eased = (double)across.length_squared() > 0.000001 ? across.normalized().lerp(flat, (real_t)end_on) : flat;
	return (double)eased.length_squared() > 0.000001 ? eased.normalized() : p_right;
}

void HeroTrailRibbon::build(const HeroTrailFrame &p_frame, ImmediateMesh *p_mesh) const {
	if (p_frame.strokes.is_empty()) {
		return;
	}

	const LocalVector<HeroTrailSample> &samples = p_frame.strokes[0]->samples;
	const int count = samples.size();
	if (count < 2) {
		return;
	}

	const Vector3 eye = p_frame.eye;
	const Vector3 right = p_frame.right;
	const double span = life_floor > 0.0 ? VU::maxf(p_frame.life, life_floor) : p_frame.life;

	// The tail sample past its life slides up the path to where the life ends.
	double tail = 0.0;
	if (slide_tail) {
		const double tail_age = p_frame.clock - samples[0].time;
		const double next_age = p_frame.clock - samples[1].time;
		if (tail_age > span && tail_age > next_age) {
			tail = VU::clampf((tail_age - span) / (tail_age - next_age), 0.0, 1.0);
		}
	}

	p_mesh->surface_begin(Mesh::PRIMITIVE_TRIANGLE_STRIP);
	for (int i = 0; i < count; i++) {
		Vector3 point = samples[i].point;
		double metres = samples[i].metres;
		if (slide_tail && i == 0) {
			point = point.lerp(samples[1].point, (real_t)tail);
			metres = VU::lerpf(metres, samples[1].metres, tail);
		}

		const Vector3 ahead = samples[MIN(i + 1, count - 1)].point - samples[MAX(i - 1, 0)].point;
		const double along = 1.0 - double(i) / double(count - 1);
		const bool needs_life = width_mode == WIDTH_LIFE || alpha == CHANNEL_LIFE;
		const double life = needs_life ? VU::clampf(1.0 - (p_frame.clock - samples[i].time) / span, 0.0, 1.0) : 0.0;

		Vector3 across;
		if (side == SIDE_END_ON) {
			across = _facing_side(ahead, eye - point, right);
		} else {
			across = ahead.cross(eye - point);
			if ((double)across.length_squared() < 0.000001) {
				across = UP;
			}
			across = across.normalized();
		}

		if (width_mode == WIDTH_ALONG) {
			across = across * (real_t)width;
			across = across * (real_t)VU::lerpf(1.0, tail_share, along);
		} else {
			across = across * (real_t)(VU::lerpf(tail_width, width, life) * p_frame.size);
		}

		const double a = alpha == CHANNEL_LIFE ? life : p_frame.fade;
		const Color tone(p_frame.tint.r, p_frame.tint.g, p_frame.tint.b, (float)a);
		const double u = uv_x == CHANNEL_METRES ? metres : along;
		p_mesh->surface_set_color(tone);
		p_mesh->surface_set_uv(Vector2((real_t)u, 0.0));
		p_mesh->surface_add_vertex(point - across);
		p_mesh->surface_set_color(tone);
		p_mesh->surface_set_uv(Vector2((real_t)u, 1.0));
		p_mesh->surface_add_vertex(point + across);
	}

	p_mesh->surface_end();
}
