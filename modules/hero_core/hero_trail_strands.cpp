/**************************************************************************/
/*  hero_trail_strands.cpp                                                */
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

#include "hero_trail.h"

#include "core/math/math_defs.h"
#include "core/variant/variant_utility.h"
#include "scene/resources/surface_tool.h"

// Generic camera-facing strands along a path: the resample by length, the lines of quads offset and
// widened as their points age, the normals and the bounds. The math follows the GDScript fallback of the
// trails that use it step by step: GDScript `float` values are doubles, vectors and packed float arrays
// hold floats, and the scalar helpers are the ones the GDScript utilities call.
using VU = VariantUtilityFunctions;

namespace {

// The way across a strand at a point: square to the strand and the line to the eye, or to up, or to +X.
Vector3 strand_side(const Vector3 &p_point, const Vector3 &p_tangent, const Vector3 &p_eye) {
	Vector3 side = p_tangent.cross(p_eye - p_point);
	if ((double)side.length_squared() < 0.000001) {
		side = p_tangent.cross(Vector3(0, 1, 0));
	}
	if ((double)side.length_squared() < 0.000001) {
		side = p_tangent.cross(Vector3(1, 0, 0));
	}
	return side.normalized();
}

void strand_vert(SurfaceTool *p_st, const Vector3 &p_point, const Vector2 &p_uv, double p_tag, double p_spread) {
	p_st->set_color(Color(p_tag, p_spread, 1.0));
	p_st->set_uv(p_uv);
	p_st->add_vertex(p_point);
}

} // namespace

void HeroTrailCore::_configure_strands(const Dictionary &p_settings) {
	if (p_settings.has("segments")) {
		strand_segments = p_settings["segments"];
	}
	if (p_settings.has("min_length")) {
		strand_min_length = p_settings["min_length"];
	}
	if (p_settings.has("spread_from")) {
		strand_spread_from = p_settings["spread_from"];
	}
	if (p_settings.has("spread_to")) {
		strand_spread_to = p_settings["spread_to"];
	}
	if (p_settings.has("bounds_grow")) {
		strand_bounds_grow = p_settings["bounds_grow"];
	}
	if (p_settings.has("profiles")) {
		strand_profiles_source = p_settings["profiles"];
		strand_profiles.clear();
	}
	if (p_settings.has("lines")) {
		strand_lines.clear();
		const Array lines = p_settings["lines"];
		for (int i = 0; i < lines.size(); i++) {
			const Dictionary line = lines[i];
			StrandLine made;
			made.offset = line.get("offset", Vector3());
			made.spread = line.get("spread", 0.0);
			made.width = line.get("width", 0.0);
			made.bloom = line.get("bloom", 0.0);
			made.tag = line.get("tag", 0.0);
			strand_lines.push_back(made);
		}
	}
}

// The per-point shares for [param p_last] + 1 points, asked of the "profiles" callable once per point
// count. Without one, every share is 1.
const HeroTrailCore::StrandProfiles *HeroTrailCore::_strand_profiles_for(int p_last) {
	StrandProfiles *known = strand_profiles.getptr(p_last);
	if (known) {
		return known;
	}

	StrandProfiles made;
	if (strand_profiles_source.is_valid()) {
		const Array got = strand_profiles_source.call(p_last);
		if (got.size() >= 3) {
			made.pinch = got[0];
			made.bloom = got[1];
			made.taper = got[2];
		}
	}
	for (PackedFloat64Array *share : { &made.pinch, &made.bloom, &made.taper }) {
		if (share->size() < p_last + 1) {
			ERR_PRINT_ONCE("HeroTrailCore: the strand \"profiles\" callable gave fewer shares than points; the rest are 1.");
			const int had = share->size();
			share->resize(p_last + 1);
			for (int i = had; i <= p_last; i++) {
				share->set(i, 1.0);
			}
		}
	}
	return &strand_profiles.insert(p_last, made)->value;
}

Array HeroTrailCore::build_strands(const PackedVector3Array &p_points, const PackedFloat32Array &p_ages, const Vector3 &p_eye, double p_spread_bias) {
	Array result;
	result.resize(2);
	const int count = MIN(p_points.size(), p_ages.size());
	if (count < 2) {
		return result;
	}

	// The resample: "segments" even steps along the path by length, when the path has more than two
	// points and is at least "min_length" long.
	LocalVector<Vector3> samples;
	LocalVector<float> ages;
	for (int i = 0; i < count; i++) {
		samples.push_back(p_points[i]);
		ages.push_back(p_ages[i]);
	}
	if (count > 2 && strand_segments >= 3) {
		LocalVector<float> lengths;
		double total = 0.0;
		lengths.push_back(0.0f);
		for (int i = 1; i < count; i++) {
			total += p_points[i - 1].distance_to(p_points[i]);
			lengths.push_back((float)total);
		}

		if (total >= strand_min_length) {
			LocalVector<Vector3> out;
			LocalVector<float> out_ages;
			for (int s = 0; s < strand_segments; s++) {
				const double d = total * double(s) / double(strand_segments - 1);
				int idx = 1;
				while (idx < (int)lengths.size() && (double)lengths[idx] < d) {
					idx += 1;
				}
				idx = MIN(idx, (int)lengths.size() - 1);
				const int a = MAX(idx - 1, 0);
				const double span = VU::maxf((double)lengths[idx] - (double)lengths[a], 0.0001);
				const double t = VU::clampf((d - (double)lengths[a]) / span, 0.0, 1.0);
				out.push_back(p_points[a].lerp(p_points[idx], (real_t)t));
				out_ages.push_back((float)VU::lerpf(p_ages[a], p_ages[idx], t));
			}
			samples = out;
			ages = out_ages;
		}
	}

	// The spread of each point: smoothstep of its age from "spread_from" to "spread_to", plus the bias,
	// clamped to 0..1. A bias of 0 leaves the smoothstep as it is.
	const int last = samples.size() - 1;
	LocalVector<double> spreads;
	for (int i = 0; i <= last; i++) {
		spreads.push_back(VU::clampf(VU::smoothstep(strand_spread_from, strand_spread_to, (double)ages[i]) + p_spread_bias, 0.0, 1.0));
	}
	const StrandProfiles *profiles = _strand_profiles_for(last);
	const double *pinch = profiles->pinch.ptr();
	const double *bloom = profiles->bloom.ptr();
	const double *taper = profiles->taper.ptr();

	// Each line: quads from the head (along 1) to the tail (along 0), then the normals.
	Ref<SurfaceTool> st;
	st.instantiate();
	st->begin(Mesh::PRIMITIVE_TRIANGLES);
	for (const StrandLine &line : strand_lines) {
		for (int i = 0; i < last; i++) {
			const double along0 = 1.0 - double(i) / double(last);
			const double along1 = 1.0 - double(i + 1) / double(last);
			const double spread0 = spreads[i];
			const double spread1 = spreads[i + 1];
			const Vector3 a = samples[i] + line.offset * (real_t)(line.spread * spread0 * pinch[i]);
			const Vector3 b = samples[i + 1] + line.offset * (real_t)(line.spread * spread1 * pinch[i + 1]);
			Vector3 tangent = b - a;
			if ((double)tangent.length_squared() < 0.0000001) {
				continue;
			}
			tangent = tangent.normalized();
			const double w0 = VU::lerpf(line.width, line.width + bloom[i] * line.bloom, spread0) * taper[i];
			const double w1 = VU::lerpf(line.width, line.width + bloom[i + 1] * line.bloom, spread1) * taper[i + 1];
			const Vector3 side0 = strand_side(a, tangent, p_eye) * (real_t)w0;
			const Vector3 side1 = strand_side(b, tangent, p_eye) * (real_t)w1;
			const Vector3 qa = a - side0;
			const Vector3 qb = b - side1;
			const Vector3 qc = b + side1;
			const Vector3 qd = a + side0;
			strand_vert(st.ptr(), qa, Vector2(along0, 0.0), line.tag, spread0);
			strand_vert(st.ptr(), qb, Vector2(along1, 0.0), line.tag, spread1);
			strand_vert(st.ptr(), qc, Vector2(along1, 1.0), line.tag, spread1);
			strand_vert(st.ptr(), qa, Vector2(along0, 0.0), line.tag, spread0);
			strand_vert(st.ptr(), qc, Vector2(along1, 1.0), line.tag, spread1);
			strand_vert(st.ptr(), qd, Vector2(along0, 1.0), line.tag, spread0);
		}
	}
	st->generate_normals();
	result[0] = st->commit();

	// The bounds of the resampled path, grown by "bounds_grow".
	AABB bounds(samples[0], Vector3());
	for (const Vector3 &point : samples) {
		bounds = bounds.expand(point);
	}
	result[1] = bounds.grow(strand_bounds_grow);
	return result;
}
