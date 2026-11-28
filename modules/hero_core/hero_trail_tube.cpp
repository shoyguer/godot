/**************************************************************************/
/*  hero_trail_tube.cpp                                                   */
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

// Generic tube through rings: the dome caps at both ends, the ring frames carried along the tube, and
// the tube's triangles with their radial normals. The math follows the GDScript fallback of the trails
// that use it step by step: GDScript `float` values are doubles and vectors hold floats.
using VU = VariantUtilityFunctions;

namespace {

// The way the tube points past one end: along the head direction for a fixed head, else away from the
// nearest ring far enough to give a direction.
Vector3 tube_end_dir(const LocalVector<Vector3> &p_centers, bool p_at_head, bool p_head_fixed, const Vector3 &p_head_dir) {
	if (p_at_head && p_head_fixed) {
		return p_head_dir;
	}

	const int end = p_at_head ? (int)p_centers.size() - 1 : 0;
	const int step = p_at_head ? -1 : 1;
	int inner = end + step;
	while (inner >= 0 && inner < (int)p_centers.size()) {
		const Vector3 away = p_centers[end] - p_centers[inner];
		if ((double)away.length_squared() > 0.0001) {
			return away.normalized();
		}
		inner += step;
	}
	return p_at_head ? p_head_dir : -p_head_dir;
}

// Rings past one end, so the end closes in a dome pushed out by its round share of the radius.
void tube_add_cap(LocalVector<Vector3> &r_centers, LocalVector<double> &r_radii, bool p_at_head, int p_cap_rings, double p_round, bool p_head_fixed, const Vector3 &p_head_dir) {
	const int end = p_at_head ? (int)r_centers.size() - 1 : 0;
	const Vector3 out_dir = tube_end_dir(r_centers, p_at_head, p_head_fixed, p_head_dir);
	const double radius = r_radii[end];
	const double push = p_round;
	for (int ring = 1; ring <= p_cap_rings; ring++) {
		const double angle = Math::PI * 0.5 * double(ring) / double(p_cap_rings);
		// The fallback reads centers[end] each ring: at the tail the ring just put in front becomes it.
		const Vector3 center = r_centers[end] + out_dir * (real_t)radius * (real_t)VU::sin(angle) * (real_t)push;
		const double ring_radius = radius * VU::cos(angle);
		if (p_at_head) {
			r_centers.push_back(center);
			r_radii.push_back(ring_radius);
		} else {
			r_centers.insert(0, center);
			r_radii.insert(0, ring_radius);
		}
	}
}

// Outward direction at an angle around a ring, from its side.
Vector3 tube_ring_dir(const Vector3 &p_axis, const Vector3 &p_side, double p_angle) {
	return p_side * (real_t)VU::cos(p_angle) + p_side.cross(p_axis) * (real_t)VU::sin(p_angle);
}

// One triangle with a normal per corner.
void tube_tri(ImmediateMesh *p_mesh, const Vector3 &p_a, const Vector3 &p_na, const Vector3 &p_b, const Vector3 &p_nb, const Vector3 &p_c, const Vector3 &p_nc) {
	p_mesh->surface_set_normal(p_na);
	p_mesh->surface_add_vertex(p_a);
	p_mesh->surface_set_normal(p_nb);
	p_mesh->surface_add_vertex(p_b);
	p_mesh->surface_set_normal(p_nc);
	p_mesh->surface_add_vertex(p_c);
}

} // namespace

void HeroTrailCore::build_tube(const Ref<ImmediateMesh> &p_mesh, const Array &p_rings, int p_sides, int p_cap_rings, double p_head_round, double p_tail_round, double p_min_radius, const Vector3 &p_head_dir, bool p_head_fixed) {
	ERR_FAIL_COND(p_mesh.is_null());
	if (p_rings.size() < 2) {
		return;
	}

	LocalVector<Vector3> centers;
	LocalVector<double> radii;
	double widest = -Math::INF;
	for (int i = 0; i < p_rings.size(); i++) {
		const Vector4 ring = p_rings[i];
		centers.push_back(Vector3(ring.x, ring.y, ring.z));
		radii.push_back(ring.w);
		widest = MAX(widest, (double)ring.w);
	}
	if (widest < p_min_radius) {
		return;
	}

	tube_add_cap(centers, radii, true, p_cap_rings, p_head_round, p_head_fixed, p_head_dir);
	tube_add_cap(centers, radii, false, p_cap_rings, p_tail_round, p_head_fixed, p_head_dir);

	// The axis of every ring, then a side frame carried along the tube.
	const int count = centers.size();
	LocalVector<Vector3> axes;
	for (int i = 0; i < count; i++) {
		const Vector3 ahead = centers[MIN(i + 1, count - 1)];
		const Vector3 behind = centers[MAX(i - 1, 0)];
		const Vector3 axis = ahead - behind;
		axes.push_back((double)axis.length_squared() < 0.000001 ? p_head_dir : axis.normalized());
	}

	LocalVector<Vector3> ring_sides;
	Vector3 side;
	for (const Vector3 &axis : axes) {
		side -= axis * side.dot(axis);
		if ((double)side.length_squared() < 0.0001) {
			const Vector3 ref = VU::absf(axis.y) < 0.95 ? Vector3(0, 1, 0) : Vector3(1, 0, 0);
			side = axis.cross(ref);
		}
		side = side.normalized();
		ring_sides.push_back(side);
	}

	p_mesh->surface_begin(Mesh::PRIMITIVE_TRIANGLES);
	for (int i = 0; i < count - 1; i++) {
		if (radii[i] < p_min_radius && radii[i + 1] < p_min_radius) {
			continue;
		}

		for (int s = 0; s < p_sides; s++) {
			const double angle_a = Math::TAU * double(s) / (double)p_sides;
			const double angle_b = Math::TAU * double(s + 1) / (double)p_sides;
			const Vector3 out_a0 = tube_ring_dir(axes[i], ring_sides[i], angle_a);
			const Vector3 out_a1 = tube_ring_dir(axes[i], ring_sides[i], angle_b);
			const Vector3 out_b0 = tube_ring_dir(axes[i + 1], ring_sides[i + 1], angle_a);
			const Vector3 out_b1 = tube_ring_dir(axes[i + 1], ring_sides[i + 1], angle_b);
			const Vector3 a0 = centers[i] + out_a0 * (real_t)radii[i];
			const Vector3 a1 = centers[i] + out_a1 * (real_t)radii[i];
			const Vector3 b0 = centers[i + 1] + out_b0 * (real_t)radii[i + 1];
			const Vector3 b1 = centers[i + 1] + out_b1 * (real_t)radii[i + 1];
			tube_tri(p_mesh.ptr(), a0, out_a0, a1, out_a1, b0, out_b0);
			tube_tri(p_mesh.ptr(), a1, out_a1, b1, out_b1, b0, out_b0);
		}
	}
	p_mesh->surface_end();
}
