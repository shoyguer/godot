/**************************************************************************/
/*  hero_trail_flat_strip.cpp                                             */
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

#include "core/variant/variant_utility.h"
#include "scene/resources/mesh.h"

// Generic strip lying flat on the ground: three vertices per point (the two edges and the raised middle),
// rounded at the head by the meters to it, narrowed by the life, with the same add_surface_from_arrays()
// call as the GDScript fallback of the trails that use it. The math follows that fallback step by step:
// GDScript `float` values are doubles, vectors and packed float arrays hold floats.
using VU = VariantUtilityFunctions;

void HeroTrailCore::build_flat_strip(const Ref<ArrayMesh> &p_mesh, const PackedVector3Array &p_points, const PackedFloat32Array &p_ages, const PackedFloat32Array &p_marks, double p_life, double p_width, double p_nose, double p_crown, double p_end_width, double p_width_gain) {
	ERR_FAIL_COND(p_mesh.is_null());
	p_mesh->clear_surfaces();
	const int count = p_points.size();
	if (count < 2) {
		return;
	}
	ERR_FAIL_COND(p_ages.size() < count || p_marks.size() < count);

	const Vector3 up(0, 1, 0);
	PackedVector3Array verts;
	PackedVector2Array uvs;
	PackedColorArray colors;
	PackedInt32Array indices;
	verts.resize(count * 3);
	uvs.resize(count * 3);
	colors.resize(count * 3);
	indices.resize((count - 1) * 12);
	Vector3 *vw = verts.ptrw();
	Vector2 *uw = uvs.ptrw();
	Color *cw = colors.ptrw();
	int32_t *iw = indices.ptrw();

	const double head_mark = p_marks[count - 1];
	for (int i = 0; i < count; i++) {
		const Vector3 p = p_points[i];
		const Vector3 a = p_points[MAX(i - 1, 0)];
		const Vector3 b = p_points[MIN(i + 1, count - 1)];
		// The fallback subtracts the components as GDScript floats (doubles), then builds the vector.
		Vector3 dir((real_t)((double)b.x - (double)a.x), 0.0, (real_t)((double)b.z - (double)a.z));
		dir = (double)dir.length_squared() > 0.000001 ? dir.normalized() : Vector3(0, 0, -1);
		const Vector3 side = dir.cross(up).normalized();
		const double alive = 1.0 - VU::clampf((double)p_ages[i] / p_life, 0.0, 1.0);
		const double to_head = head_mark - (double)p_marks[i];
		const double round_nose = VU::sqrt(VU::clampf(to_head / p_nose, 0.0, 1.0));
		const double half = p_width * 0.5 * round_nose * (p_end_width + p_width_gain * alive);
		const double head_share = 1.0 - VU::clampf(to_head / p_nose, 0.0, 1.0);
		const Color tint(alive, head_share, 0.0, 1.0);
		const int row = i * 3;
		vw[row] = p - side * (real_t)half;
		vw[row + 1] = p + up * (real_t)p_crown * (real_t)alive;
		vw[row + 2] = p + side * (real_t)half;
		uw[row] = Vector2(0.0, p_marks[i]);
		uw[row + 1] = Vector2(0.5, p_marks[i]);
		uw[row + 2] = Vector2(1.0, p_marks[i]);
		cw[row] = tint;
		cw[row + 1] = tint;
		cw[row + 2] = tint;
	}

	for (int i = 0; i < count - 1; i++) {
		const int r0 = i * 3;
		const int r1 = r0 + 3;
		const int k = i * 12;
		for (int j = 0; j < 2; j++) {
			iw[k + j * 6] = r0 + j;
			iw[k + j * 6 + 1] = r1 + j;
			iw[k + j * 6 + 2] = r0 + j + 1;
			iw[k + j * 6 + 3] = r0 + j + 1;
			iw[k + j * 6 + 4] = r1 + j;
			iw[k + j * 6 + 5] = r1 + j + 1;
		}
	}

	Array arrays;
	arrays.resize(Mesh::ARRAY_MAX);
	arrays[Mesh::ARRAY_VERTEX] = verts;
	arrays[Mesh::ARRAY_TEX_UV] = uvs;
	arrays[Mesh::ARRAY_COLOR] = colors;
	arrays[Mesh::ARRAY_INDEX] = indices;
	p_mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
}
