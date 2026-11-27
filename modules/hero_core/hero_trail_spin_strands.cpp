/**************************************************************************/
/*  hero_trail_spin_strands.cpp                                           */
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

#include "hero_trail_spin_strands.h"

#include "core/variant/variant_utility.h"
#include "scene/resources/immediate_mesh.h"

// GDScript `float` values are doubles and vectors hold real_t; each vector-scalar product is its own
// step, as in the script, and the scalar helpers are the ones the GDScript utilities call.
using VU = VariantUtilityFunctions;

static const Vector3 UP(0, 1, 0);

void HeroTrailSpinStrands::configure(const Dictionary &p_settings) {
	if (p_settings.has("steps")) {
		steps = MAX(1, (int)p_settings["steps"]);
	}
	if (p_settings.has("width")) {
		width = p_settings["width"];
	}
	if (p_settings.has("open_share")) {
		open_share = p_settings["open_share"];
	}
	if (p_settings.has("open_width")) {
		open_width = p_settings["open_width"];
	}
	if (p_settings.has("open_gain")) {
		open_gain = p_settings["open_gain"];
	}
}

void HeroTrailSpinStrands::build(const HeroTrailFrame &p_frame, ImmediateMesh *p_mesh) const {
	if (p_frame.strokes.is_empty()) {
		return;
	}

	const LocalVector<HeroTrailSample> &samples = p_frame.strokes[0]->samples;
	const int count = samples.size();
	if (count < 2) {
		return;
	}

	const Vector3 eye = p_frame.eye;
	const int last_sample = count - 1;
	LocalVector<Vector3> points;
	LocalVector<float> ages;
	for (int strand = 0; strand < MAX(p_frame.extra_count, 1); strand++) {
		points.clear();
		ages.clear();
		// One smoothed point: the middle on the curve, the offset turned between the samples.
		auto add = [&](int p_i, double p_u) {
			const Vector3 before = samples[MAX(p_i - 1, 0)].point;
			const Vector3 after = samples[MIN(p_i + 2, last_sample)].point;
			const Vector3 center = samples[p_i].point.cubic_interpolate(samples[p_i + 1].point, before, after, (real_t)p_u);
			points.push_back(center + samples[p_i].extra[strand].slerp(samples[p_i + 1].extra[strand], (real_t)p_u));
			const double time = VU::lerpf(samples[p_i].time, samples[p_i + 1].time, p_u);
			ages.push_back((float)VU::clampf((p_frame.clock - time) / p_frame.life, 0.0, 1.0));
		};

		for (int i = 0; i < count - 1; i++) {
			for (int step = 0; step < steps; step++) {
				add(i, double(step) / double(steps));
			}
		}
		add(count - 2, 1.0);

		// The strip facing the eye.
		const int last = points.size() - 1;
		p_mesh->surface_begin(Mesh::PRIMITIVE_TRIANGLE_STRIP);
		for (int i = 0; i <= last; i++) {
			const Vector3 along = points[MIN(i + 1, last)] - points[MAX(i - 1, 0)];
			Vector3 across = along.cross(eye - points[i]);
			if ((double)across.length_squared() < 0.000001) {
				across = along.cross(UP);
			}

			across = (double)across.length_squared() > 0.000001 ? across.normalized() : Vector3(1, 0, 0);
			const double age = ages[i];
			const double half = width * 0.5 * (open_width + open_gain * VU::smoothstep(0.0, open_share, age));
			p_mesh->surface_set_uv(Vector2((real_t)age, 0.0));
			p_mesh->surface_add_vertex(points[i] + across * (real_t)half);
			p_mesh->surface_set_uv(Vector2((real_t)age, 1.0));
			p_mesh->surface_add_vertex(points[i] - across * (real_t)half);
		}

		p_mesh->surface_end();
	}
}
