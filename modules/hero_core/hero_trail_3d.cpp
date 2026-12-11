/**************************************************************************/
/*  hero_trail_3d.cpp                                                     */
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


#include "hero_trail_3d.h"

#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "scene/scene_string_names.h"
#include "servers/rendering/rendering_server.h"

static Vector3 _nlerp(const Vector3 &p_a, const Vector3 &p_b, real_t p_weight) {
	const Vector3 v = p_a.lerp(p_b, p_weight);
	const real_t length = v.length();
	return length > CMP_EPSILON ? v / length : p_a;
}

HeroTrail3D::HeroTrail3D() {
	// The base constructor made the mesh without UV2; make it again with it.
	_init_clear_mesh();
}

void HeroTrail3D::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_VISIBILITY_CHANGED: {
			// Mesh building is skipped while hidden; catch up when shown.
			if (is_visible_in_tree()) {
				rebuild();
			}
		} break;
	}
}

void HeroTrail3D::_init_clear_mesh() {
	if (_mesh.is_null()) {
		_mesh.instantiate();
		set_base(_mesh->get_rid());
	}
	uploaded_vertices = 0;

	PackedVector3Array mesh_vertices;
	PackedVector3Array mesh_normals;
	PackedColorArray mesh_colors;
	PackedVector2Array mesh_uvs;
	PackedVector2Array mesh_uv2s;
	PackedInt32Array mesh_indices;
	PackedFloat32Array mesh_custom0;

	mesh_vertices.resize(_last_vertex_count);
	mesh_normals.resize(_last_vertex_count);
	mesh_uvs.resize(_last_vertex_count);
	mesh_uv2s.resize(_last_vertex_count);
	mesh_colors.resize(_last_vertex_count);
	mesh_indices.resize(_last_vertex_count * 4);

	mesh_vertices.fill(Vector3());
	mesh_normals.fill(Vector3());
	mesh_uvs.fill(Vector2());
	mesh_uv2s.fill(Vector2());
	mesh_colors.fill(Color(1.0, 1.0, 1.0, 0.0));
	mesh_indices.fill(0);

	Array arrays;
	arrays.resize(RSE::ARRAY_MAX);
	arrays[RSE::ARRAY_VERTEX] = mesh_vertices;
	arrays[RSE::ARRAY_NORMAL] = mesh_normals;
	arrays[RSE::ARRAY_TEX_UV] = mesh_uvs;
	arrays[RSE::ARRAY_TEX_UV2] = mesh_uv2s;
	arrays[RSE::ARRAY_COLOR] = mesh_colors;
	arrays[RSE::ARRAY_INDEX] = mesh_indices;

	if (alignment == MESH_ALIGNMENT_BILLBOARD) {
		mesh_custom0.resize(_last_vertex_count * 4);
		mesh_custom0.fill(0.0);
		arrays[RSE::ARRAY_CUSTOM0] = mesh_custom0;
	}

	const uint64_t flags = uint64_t(RSE::ARRAY_CUSTOM_RGBA_FLOAT) << RSE::ARRAY_FORMAT_CUSTOM0_SHIFT;
	RenderingServerTypes::SurfaceData sd;
	Error err = RS::get_singleton()->mesh_create_surface_data_from_arrays(&sd, RSE::PRIMITIVE_TRIANGLES, arrays, Array(), Dictionary(), flags);
	ERR_FAIL_COND_MSG(err != OK, "HeroTrail3D failed mesh initialization.");

	mesh_surface_format = sd.format;
	vertex_buffer = sd.vertex_data;
	attribute_buffer = sd.attribute_data;
	index_buffer = sd.index_data;
	RS::get_singleton()->mesh_surface_make_offsets_from_format(sd.format | flags, sd.vertex_count, sd.index_count, mesh_surface_offsets, vertex_stride, normal_tangent_stride, attrib_stride, skin_stride);

	_mesh->clear_surfaces();
	_mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays, Array(), Dictionary(), flags);

	_ensure_material();
}

void HeroTrail3D::_build_render_points(int p_count) {
	const int steps = MAX(1, smoothing_steps);
	const int render_count = (p_count - 1) * steps + 1;
	r_points.resize(render_count);
	r_normals.resize(render_count);
	r_tangents.resize(render_count);
	r_ages.resize(render_count);

	// Ages: 0 at the head, 1 at the end of the lifetime. Without sample times (length limit) the age
	// is the share of the length, filled in by the caller.
	const bool timed = limit_mode == LIMIT_MODE_LIFETIME && _times.size() == p_count && lifetime > 0.0;
	const Vector3 *pts = points.ptr();
	const Vector3 *nrm = normals.ptr();
	const Vector3 *tan = tangents.ptr();

	int k = 0;
	for (int i = 0; i < p_count - 1; i++) {
		const Vector3 &p0 = pts[MAX(i - 1, 0)];
		const Vector3 &p1 = pts[i];
		const Vector3 &p2 = pts[i + 1];
		const Vector3 &p3 = pts[MIN(i + 2, p_count - 1)];
		const real_t age1 = timed ? CLAMP((_time - _times[i]) / lifetime, 0.0, 1.0) : 0.0;
		const real_t age2 = timed ? CLAMP((_time - _times[i + 1]) / lifetime, 0.0, 1.0) : 0.0;
		for (int s = 0; s < steps; s++) {
			const real_t u = real_t(s) / real_t(steps);
			r_points[k] = s == 0 ? p1 : p1.cubic_interpolate(p2, p0, p3, u);
			r_normals[k] = s == 0 ? nrm[i] : _nlerp(nrm[i], nrm[i + 1], u);
			r_tangents[k] = s == 0 ? tan[i] : _nlerp(tan[i], tan[i + 1], u);
			r_ages[k] = Math::lerp(age1, age2, u);
			k++;
		}
	}
	r_points[k] = pts[p_count - 1];
	r_normals[k] = nrm[p_count - 1];
	r_tangents[k] = tan[p_count - 1];
	r_ages[k] = timed ? CLAMP((_time - _times[p_count - 1]) / lifetime, 0.0, 1.0) : 0.0;

	// Billboards turn around the path itself: follow the smoothed curve, not the raw samples.
	if (steps > 1 && alignment == MESH_ALIGNMENT_BILLBOARD) {
		for (int j = 0; j < render_count; j++) {
			const Vector3 d = r_points[MAX(j - 1, 0)] - r_points[MIN(j + 1, render_count - 1)];
			const real_t length = d.length();
			if (length > CMP_EPSILON) {
				r_tangents[j] = d / length;
			}
		}
	}
}

void HeroTrail3D::_do_rebuild() {
	if (!_needs_rebuilding || !is_inside_tree() || !is_ready() || !is_visible_in_tree()) {
		return;
	}

	const int point_count = MIN(int(points.size()), MIN(int(normals.size()), int(tangents.size())));
	if (point_count < 2) {
		return;
	}

	// Keep the vertex count under the 16-bit index limit by lowering the smoothing.
	const int max_render = 65535 / 3;
	int steps = MAX(1, smoothing_steps);
	while (steps > 1 && (point_count - 1) * steps + 1 > max_render) {
		steps--;
	}
	const int saved_steps = smoothing_steps;
	smoothing_steps = steps;
	_build_render_points(MIN(point_count, max_render));
	smoothing_steps = saved_steps;
	const int render_count = int(r_points.size());

	if (render_count * 3 > _last_vertex_count) {
		while (render_count * 3 > _last_vertex_count) {
			_last_vertex_count *= 2;
		}
		_last_vertex_count = MIN(_last_vertex_count, 65535);
		_last_index_count = 0;
		_init_clear_mesh();
	}
	_needs_rebuilding = false;

	uint8_t *index_write = index_buffer.ptrw();
	for (int i = 0; i < render_count - 1; i++) {
		uint16_t *idx = (uint16_t *)&index_write[i * 12 * 2];
		const uint16_t k = uint16_t(i * 3);
		idx[0] = k;
		idx[1] = k + 3;
		idx[2] = k + 1;
		idx[3] = k + 1;
		idx[4] = k + 3;
		idx[5] = k + 4;
		idx[6] = k + 1;
		idx[7] = k + 4;
		idx[8] = k + 2;
		idx[9] = k + 2;
		idx[10] = k + 4;
		idx[11] = k + 5;
	}

	real_t length = 0.0;
	for (int i = 0; i < render_count - 1; i++) {
		length += r_points[i].distance_to(r_points[i + 1]);
	}
	const bool timed = limit_mode == LIMIT_MODE_LIFETIME && _times.size() == points.size() && lifetime > 0.0;

	const Transform3D inv_global_tf = get_global_transform_interpolated().affine_inverse();
	const Vector3 inv_scales = inv_global_tf.basis.get_scale();
	const real_t inv_scale = (inv_scales.x + inv_scales.y + inv_scales.z) / 3.0;
	const Color c = color.srgb_to_linear();
	const bool billboard = alignment == MESH_ALIGNMENT_BILLBOARD;
	uint8_t *write_vert = vertex_buffer.ptrw();
	uint8_t *write_attrib = attribute_buffer.ptrw();
	AABB bounds;

	real_t dist = 0.0;
	for (int i = 0; i < render_count; i++) {
		const int j0 = i * 3;
		const int j1 = j0 + 1;
		const int j2 = j0 + 2;

		Vector3 p = r_points[i];
		if (i > 0) {
			dist += r_points[i - 1].distance_to(p);
		}
		const real_t ratio = length > 0.0 ? dist / length : 0.0;
		const real_t age = timed ? r_ages[i] : ratio;

		real_t length_uv = 0.0;
		if (tiling_mode == TILING_MODE_TILE) {
			length_uv = (pin_uv ? dist + tiling_offset : dist) * tiling_multiplier;
		} else if (tiling_mode == TILING_MODE_STRETCH) {
			length_uv = ratio * tiling_multiplier;
		}

		real_t half_width = width * 0.5;
		if (width_curve.is_valid()) {
			half_width *= width_curve->sample(ratio);
		}
		if (width_by_age.is_valid()) {
			half_width *= width_by_age->sample_baked(age);
		}

		Vector3 tangent = r_tangents[i];
		Vector3 normal = r_normals[i];
		const Vector3 unit_side = inv_global_tf.basis.xform(normal.cross(tangent));
		Vector3 curve_binormal = unit_side * half_width;
		// Billboards turn the width toward the camera in the shader: the width must not depend on
		// the angle between the path and the node's up axis, only on the node's scale.
		const real_t curve_width = billboard ? half_width * inv_scale : curve_binormal.length();

		p = inv_global_tf.xform(p);
		if (!billboard && width_anchor != 0.0) {
			// Narrow toward one edge: the edge on the anchor side stays where the full width puts it.
			p += unit_side * (width_anchor * (width * 0.5 - half_width));
		}
		tangent = inv_global_tf.basis.xform(tangent);
		normal = inv_global_tf.basis.xform(normal);

		const Vector3 grow(curve_width, curve_width, curve_width);
		if (i == 0) {
			bounds = AABB(p - grow, grow * 2.0);
		} else {
			bounds.expand_to(p - grow);
			bounds.expand_to(p + grow);
		}

		const uint32_t vnormal = _encode_normal(normal);
		const Vector3 side = billboard ? Vector3() : curve_binormal;
		_encode_vertex(p + side, j2, write_vert);
		_encode_vertex(p, j1, write_vert);
		_encode_vertex(p - side, j0, write_vert);
		_write_normal(vnormal, j2, write_vert);
		_write_normal(vnormal, j1, write_vert);
		_write_normal(vnormal, j0, write_vert);

		_encode_uv(Vector2(length_uv, 0.0), j2, write_attrib);
		_encode_uv(Vector2(length_uv, 0.5), j1, write_attrib);
		_encode_uv(Vector2(length_uv, 1.0), j0, write_attrib);

		const Vector2 uv2(age, dist);
		for (int j : { j0, j1, j2 }) {
			float v_uv2[2] = { float(uv2.x), float(uv2.y) };
			memcpy(&write_attrib[j * attrib_stride + mesh_surface_offsets[RSE::ARRAY_TEX_UV2]], v_uv2, 8);
		}

		if (billboard) {
			Vector4 custom(tangent.x, tangent.y, tangent.z, -curve_width);
			_write_custom(custom, j2, write_attrib);
			custom.w = 0.0;
			_write_custom(custom, j1, write_attrib);
			custom.w = curve_width;
			_write_custom(custom, j0, write_attrib);
		}

		Color local_c = c;
		if (color_gradient.is_valid()) {
			local_c *= color_gradient->get_color_at_offset(ratio).srgb_to_linear();
		}
		if (color_by_age.is_valid()) {
			local_c *= color_by_age->get_color_at_offset(age).srgb_to_linear();
		}
		local_c.a *= fade;

		uint8_t col[4];
		_encode_color(local_c, col);
		_write_color(col, j2, write_attrib);
		_write_color(col, j1, write_attrib);
		_write_color(col, j0, write_attrib);
	}

	// Indices past the trail draw nothing: clear the ones the last build used.
	const int index_count = (render_count - 1) * 12;
	if (_last_index_count > index_count) {
		memset(&index_write[index_count * 2], 0, (_last_index_count - index_count) * 2);
	}
	const int index_upload = MAX(index_count, _last_index_count);
	_last_index_count = index_count;

	// Upload only the part in use: positions, normals (a second stream in the same buffer),
	// attributes, and the indices up to the furthest the last build drew.
	const int vertex_count = render_count * 3;
	const RID rid = _mesh->get_rid();
	RenderingServer *rs = RS::get_singleton();
	const int pos_from = mesh_surface_offsets[RSE::ARRAY_VERTEX];
	rs->mesh_surface_update_vertex_region(rid, 0, pos_from, vertex_buffer.slice(pos_from, pos_from + vertex_count * vertex_stride));
	const int nrm_from = mesh_surface_offsets[RSE::ARRAY_NORMAL];
	rs->mesh_surface_update_vertex_region(rid, 0, nrm_from, vertex_buffer.slice(nrm_from, nrm_from + vertex_count * normal_tangent_stride));
	rs->mesh_surface_update_attribute_region(rid, 0, 0, attribute_buffer.slice(0, vertex_count * attrib_stride));
	rs->mesh_surface_update_index_region(rid, 0, 0, index_buffer.slice(0, index_upload * 2));
	uploaded_vertices = vertex_count;

	set_custom_aabb(bounds);
}

bool HeroTrail3D::_get_emission_override(Transform3D &r_xform) const {
	if (!has_emission) {
		return false;
	}
	r_xform = last_emission;
	return true;
}

void HeroTrail3D::_process_trail() {
	if (finished || !is_inside_tree()) {
		return;
	}

	if (!released && follow_id.is_valid()) {
		Node3D *target = ObjectDB::get_instance<Node3D>(follow_id);
		if (target && target->is_inside_tree()) {
			last_emission = target->get_global_transform_interpolated() * follow_offset;
			has_emission = true;
		} else if (has_emission) {
			release();
		} else {
			return; // Not placed yet: no sample at the origin.
		}
	}

	if (released && fade_time > 0.0 && can_process()) {
		fade -= get_process_delta_time() / fade_time;
		if (fade <= 0.0) {
			fade = 0.0;
			_finish();
			return;
		}
		_needs_rebuilding = true;
	}

	Trail3D::_process_trail();

	if (released && !finished) {
		const int count = points.size();
		if (count < 2 || (count == 2 && points[0].distance_squared_to(points[1]) <= CMP_EPSILON2)) {
			_finish();
		}
	}
}

void HeroTrail3D::_target_exiting() {
	Node3D *target = ObjectDB::get_instance<Node3D>(follow_id);
	if (target && target->is_inside_tree()) {
		// The last place the target was: the head ends there.
		last_emission = target->get_global_transform() * follow_offset;
		has_emission = true;
	}
	release();
}

void HeroTrail3D::_finish() {
	if (finished) {
		return;
	}
	finished = true;
	emit_signal(SNAME("finished"));
	if (free_on_finish) {
		queue_free();
	} else {
		clear();
	}
}

void HeroTrail3D::follow(Node3D *p_target) {
	ERR_FAIL_NULL(p_target);
	Node3D *old = ObjectDB::get_instance<Node3D>(follow_id);
	if (old && old->is_connected(SceneStringName(tree_exiting), callable_mp(this, &HeroTrail3D::_target_exiting))) {
		old->disconnect(SceneStringName(tree_exiting), callable_mp(this, &HeroTrail3D::_target_exiting));
	}

	follow_id = p_target->get_instance_id();
	p_target->connect(SceneStringName(tree_exiting), callable_mp(this, &HeroTrail3D::_target_exiting));

	// Samples come from the target; the trail itself stays at the world origin.
	set_as_top_level(true);
	set_transform(Transform3D());

	has_emission = p_target->is_inside_tree();
	if (has_emission) {
		last_emission = p_target->get_global_transform() * follow_offset;
	}
	released = false;
	finished = false;
	fade = 1.0;
	set_emitting(true);
	clear();
}

Node3D *HeroTrail3D::get_follow_target() const {
	return ObjectDB::get_instance<Node3D>(follow_id);
}

void HeroTrail3D::release() {
	if (released) {
		return;
	}
	released = true;

	Node3D *target = ObjectDB::get_instance<Node3D>(follow_id);
	if (target && target->is_connected(SceneStringName(tree_exiting), callable_mp(this, &HeroTrail3D::_target_exiting))) {
		target->disconnect(SceneStringName(tree_exiting), callable_mp(this, &HeroTrail3D::_target_exiting));
	}
	follow_id = ObjectID();

	// The head moves to where the target let go; no new sample after this.
	if (has_emission && points.size() >= 2) {
		points.write[0] = last_emission.origin;
		_needs_rebuilding = true;
	}
	set_emitting(false);
	emit_signal(SNAME("released"));
}

bool HeroTrail3D::is_released() const {
	return released;
}

bool HeroTrail3D::is_finished() const {
	return finished;
}

real_t HeroTrail3D::get_fade() const {
	return fade;
}

void HeroTrail3D::restart() {
	released = false;
	finished = false;
	fade = 1.0;
	if (!follow_id.is_valid()) {
		// Without a target the trail samples itself again, not the last place a target let go.
		has_emission = false;
	}
	if (is_emitting()) {
		clear();
	} else {
		set_emitting(true);
	}
}

void HeroTrail3D::set_smoothing_steps(int p_steps) {
	smoothing_steps = CLAMP(p_steps, 1, 16);
	rebuild();
}

int HeroTrail3D::get_smoothing_steps() const {
	return smoothing_steps;
}

void HeroTrail3D::set_width_by_age(const Ref<Curve> &p_curve) {
	if (width_by_age.is_valid()) {
		width_by_age->disconnect_changed(callable_mp((Trail3D *)this, &Trail3D::rebuild));
	}
	width_by_age = p_curve;
	if (width_by_age.is_valid()) {
		width_by_age->connect_changed(callable_mp((Trail3D *)this, &Trail3D::rebuild));
	}
	rebuild();
}

Ref<Curve> HeroTrail3D::get_width_by_age() const {
	return width_by_age;
}

void HeroTrail3D::set_color_by_age(const Ref<Gradient> &p_gradient) {
	if (color_by_age.is_valid()) {
		color_by_age->disconnect_changed(callable_mp((Trail3D *)this, &Trail3D::rebuild));
	}
	color_by_age = p_gradient;
	if (color_by_age.is_valid()) {
		color_by_age->connect_changed(callable_mp((Trail3D *)this, &Trail3D::rebuild));
	}
	rebuild();
}

Ref<Gradient> HeroTrail3D::get_color_by_age() const {
	return color_by_age;
}

void HeroTrail3D::set_width_anchor(real_t p_anchor) {
	width_anchor = CLAMP(p_anchor, -1.0, 1.0);
	rebuild();
}

real_t HeroTrail3D::get_width_anchor() const {
	return width_anchor;
}

void HeroTrail3D::set_fade_time(real_t p_time) {
	fade_time = MAX(p_time, 0.0);
}

real_t HeroTrail3D::get_fade_time() const {
	return fade_time;
}

void HeroTrail3D::set_free_on_finish(bool p_free) {
	free_on_finish = p_free;
}

bool HeroTrail3D::get_free_on_finish() const {
	return free_on_finish;
}

void HeroTrail3D::set_follow_offset(const Transform3D &p_offset) {
	follow_offset = p_offset;
}

Transform3D HeroTrail3D::get_follow_offset() const {
	return follow_offset;
}

void HeroTrail3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_smoothing_steps", "steps"), &HeroTrail3D::set_smoothing_steps);
	ClassDB::bind_method(D_METHOD("get_smoothing_steps"), &HeroTrail3D::get_smoothing_steps);
	ClassDB::bind_method(D_METHOD("set_width_by_age", "curve"), &HeroTrail3D::set_width_by_age);
	ClassDB::bind_method(D_METHOD("get_width_by_age"), &HeroTrail3D::get_width_by_age);
	ClassDB::bind_method(D_METHOD("set_color_by_age", "gradient"), &HeroTrail3D::set_color_by_age);
	ClassDB::bind_method(D_METHOD("get_color_by_age"), &HeroTrail3D::get_color_by_age);
	ClassDB::bind_method(D_METHOD("set_width_anchor", "anchor"), &HeroTrail3D::set_width_anchor);
	ClassDB::bind_method(D_METHOD("get_width_anchor"), &HeroTrail3D::get_width_anchor);
	ClassDB::bind_method(D_METHOD("set_fade_time", "time"), &HeroTrail3D::set_fade_time);
	ClassDB::bind_method(D_METHOD("get_fade_time"), &HeroTrail3D::get_fade_time);
	ClassDB::bind_method(D_METHOD("set_free_on_finish", "free"), &HeroTrail3D::set_free_on_finish);
	ClassDB::bind_method(D_METHOD("get_free_on_finish"), &HeroTrail3D::get_free_on_finish);
	ClassDB::bind_method(D_METHOD("set_follow_offset", "offset"), &HeroTrail3D::set_follow_offset);
	ClassDB::bind_method(D_METHOD("get_follow_offset"), &HeroTrail3D::get_follow_offset);

	ClassDB::bind_method(D_METHOD("follow", "target"), &HeroTrail3D::follow);
	ClassDB::bind_method(D_METHOD("get_follow_target"), &HeroTrail3D::get_follow_target);
	ClassDB::bind_method(D_METHOD("release"), &HeroTrail3D::release);
	ClassDB::bind_method(D_METHOD("is_released"), &HeroTrail3D::is_released);
	ClassDB::bind_method(D_METHOD("is_finished"), &HeroTrail3D::is_finished);
	ClassDB::bind_method(D_METHOD("get_fade"), &HeroTrail3D::get_fade);
	ClassDB::bind_method(D_METHOD("restart"), &HeroTrail3D::restart);

	ADD_GROUP("Hero", "");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "smoothing_steps", PROPERTY_HINT_RANGE, "1,16,1"), "set_smoothing_steps", "get_smoothing_steps");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "width_by_age", PROPERTY_HINT_RESOURCE_TYPE, Curve::get_class_static()), "set_width_by_age", "get_width_by_age");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "color_by_age", PROPERTY_HINT_RESOURCE_TYPE, Gradient::get_class_static()), "set_color_by_age", "get_color_by_age");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "width_anchor", PROPERTY_HINT_RANGE, "-1,1,0.01"), "set_width_anchor", "get_width_anchor");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "fade_time", PROPERTY_HINT_RANGE, "0,5,0.01,or_greater,suffix:s"), "set_fade_time", "get_fade_time");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "free_on_finish"), "set_free_on_finish", "get_free_on_finish");
	ADD_PROPERTY(PropertyInfo(Variant::TRANSFORM3D, "follow_offset"), "set_follow_offset", "get_follow_offset");

	ADD_SIGNAL(MethodInfo("released"));
	ADD_SIGNAL(MethodInfo("finished"));
}
