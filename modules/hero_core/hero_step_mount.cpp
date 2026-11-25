/**************************************************************************/
/*  hero_step_mount.cpp                                                   */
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

#include "hero_step_mount.h"

#include "core/object/class_db.h"
#include "core/templates/sort_array.h"
#include "scene/3d/physics/character_body_3d.h"
#include "scene/resources/3d/world_3d.h"

// GDScript `float` locals are doubles while Vector3 holds real_t. Each expression below converts
// where the GDScript evaluator converts (a double times a Vector3 becomes a real_t first), so the
// two classes compute the same values bit for bit.

static const Vector3 UP(0, 1, 0);
static const Vector3 DOWN(0, -1, 0);

void HeroStepMount::setup(Object *p_body, double p_radius, const Callable &p_exclude, const Ref<Script> &p_character_script) {
	CharacterBody3D *body = Object::cast_to<CharacterBody3D>(p_body);
	ERR_FAIL_NULL_MSG(body, "HeroStepMount needs a CharacterBody3D.");
	body_id = body->get_instance_id();
	radius = p_radius;
	exclude = p_exclude;
	character_script = p_character_script;
}

void HeroStepMount::cancel() {
	mounting = false;
}

CharacterBody3D *HeroStepMount::_body() const {
	return Object::cast_to<CharacterBody3D>(ObjectDB::get_instance(body_id));
}

void HeroStepMount::_begin_queries() {
	space = nullptr;
	space_ready = false;
	excluded.clear();
	excluded_ready = false;
}

// `object is Character` of step_mount.gd: the script of the object or one of its bases.
bool HeroStepMount::_is_character(const Object *p_object) const {
	if (!p_object || character_script.is_null()) {
		return false;
	}
	ScriptInstance *script_instance = p_object->get_script_instance();
	if (!script_instance) {
		return false;
	}
	for (Ref<Script> script = script_instance->get_script(); script.is_valid(); script = script->get_base_script()) {
		if (script == character_script) {
			return true;
		}
	}
	return false;
}

bool HeroStepMount::_ray(CharacterBody3D *p_body, const Vector3 &p_from, const Vector3 &p_to, Hit &r_hit) {
	if (!space_ready) {
		space_ready = true;
		Ref<World3D> world = p_body->get_world_3d();
		space = world.is_valid() ? world->get_direct_space_state() : nullptr;
	}
	if (!space) {
		return false;
	}
	if (!excluded_ready) {
		excluded_ready = true;
		if (exclude.is_valid()) {
			const Array rids = exclude.call();
			for (int i = 0; i < rids.size(); i++) {
				excluded.insert(rids[i]);
			}
		}
	}

	// PhysicsRayQueryParameters3D.create(from, to), with the body mask and no areas.
	PhysicsDirectSpaceState3D::RayParameters params;
	params.from = p_from;
	params.to = p_to;
	params.collision_mask = p_body->get_collision_mask();
	params.collide_with_areas = false;
	params.exclude = excluded;

	PhysicsDirectSpaceState3D::RayResult result;
	if (!space->intersect_ray(params, result)) {
		return false;
	}
	r_hit.position = result.position;
	r_hit.normal = result.normal;
	r_hit.collider = result.collider;
	return true;
}

bool HeroStepMount::begin(double p_delta) {
	CharacterBody3D *body = _body();
	if (!body) {
		return false;
	}
	_begin_queries();

	if ((double)body->get_floor_snap_length() <= 0.0 || (double)body->get_velocity().y > 0.05) {
		mounting = false;
		return false;
	}

	if (mounting) {
		return _raise(body, p_delta);
	}

	if (!body->is_on_floor() && !_near_ground(body)) {
		return false;
	}

	const Vector3 velocity = body->get_velocity();
	const Vector3 horizontal(velocity.x, 0.0, velocity.z);
	if ((double)horizontal.length_squared() < 0.04) {
		return false;
	}

	const Vector3 dir = horizontal.normalized();
	if (hit.is_null()) {
		hit.instantiate();
	}

	const Vector3 probe = dir * (real_t)MAX((double)horizontal.length() * p_delta, 0.05);
	if (!body->test_move(body->get_global_transform(), probe, hit, body->get_safe_margin(), false, 4)) {
		return false;
	}

	if (!_pushing_into_ledge(dir)) {
		return false;
	}

	// The nearest face leading onto a low top wins. A probe grazing the corner of a low box reads
	// the floor beside the box, so the other probes still find the top.
	LocalVector<Face> faces;
	_faces(body, dir, faces);
	double floor_y = Math::NaN;
	for (const Face &face : faces) {
		floor_y = _top_past(body, face, dir);
		if (!Math::is_nan(floor_y)) {
			break;
		}
	}

	if (Math::is_nan(floor_y)) {
		return false;
	}

	if (!_wall_clears(body, dir, 0.4)) {
		return false;
	}

	mounting = true;
	mount_y = floor_y + 0.03;
	mount_left = STEP_MOUNT_TIME;
	return _raise(body, p_delta);
}

// Height of the low top behind p_face the body walks onto along p_dir, or NaN when the face leads
// nowhere the body steps onto.
double HeroStepMount::_top_past(CharacterBody3D *p_body, const Face &p_face, const Vector3 &p_dir) {
	const Vector3 normal = p_face.normal;
	const Vector3 outward(normal.x, 0.0, normal.z);
	if ((double)outward.length_squared() < 0.0001) {
		return Math::NaN;
	}

	const Vector3 into = -outward.normalized();
	if ((double)p_dir.dot(into) < 0.45) {
		return Math::NaN;
	}

	const Vector3 face_pos = p_face.position;
	const double feet_y = p_body->get_global_position().y;
	const Vector3 samples[2] = { face_pos + into * (real_t)0.08, face_pos + p_dir * (real_t)0.08 };
	for (const Vector3 &sample : samples) {
		Hit ground;
		if (!_ground(p_body, Vector3(sample.x, (real_t)feet_y, sample.z), feet_y, ground)) {
			continue;
		}

		const double floor_y = ground.position.y;
		const double rise = floor_y - feet_y;
		if (rise >= STEP_MIN_RISE && rise <= step_height) {
			return floor_y;
		}
	}

	return Math::NaN;
}

// Sticks the body once the new surface is under the feet.
void HeroStepMount::finish(double p_saved_snap) {
	CharacterBody3D *body = _body();
	if (!body) {
		return;
	}
	_begin_queries();

	body->set_floor_snap_length(p_saved_snap);
	if (!mounting) {
		return;
	}

	if (!_feet_supported(body)) {
		Vector3 velocity = body->get_velocity();
		velocity.y = 0.0;
		body->set_velocity(velocity);
		return;
	}

	mounting = false;
	body->apply_floor_snap();
}

bool HeroStepMount::_raise(CharacterBody3D *p_body, double p_delta) {
	mount_left -= p_delta;
	const Vector3 velocity = p_body->get_velocity();
	const Vector3 horizontal(velocity.x, 0.0, velocity.z);
	if (mount_left <= 0.0 || (double)horizontal.length_squared() < 0.04) {
		mounting = false;
		return false;
	}

	const double remaining = mount_y - (double)p_body->get_global_position().y;
	if (remaining > 0.0) {
		double climb = CLAMP((double)horizontal.length() * STEP_CLIMB_SHARE, STEP_CLIMB_SPEED, STEP_CLIMB_MAX);
		if (remaining < 0.04) {
			climb *= MAX(remaining / 0.04, 0.35);
		}

		Vector3 position = p_body->get_global_position();
		position.y = (real_t)((double)position.y + MIN(remaining, climb * p_delta));
		p_body->set_global_position(position);
	}

	Vector3 new_velocity = p_body->get_velocity();
	new_velocity.y = 0.0;
	p_body->set_velocity(new_velocity);
	p_body->set_floor_snap_length(0.0);
	return true;
}

bool HeroStepMount::_feet_supported(CharacterBody3D *p_body) {
	if ((double)p_body->get_global_position().y < mount_y - 0.03) {
		return false;
	}

	const Vector3 position = p_body->get_global_position();
	Hit ray_hit;
	if (!_ray(p_body, position + UP * (real_t)0.02, position + DOWN * (real_t)0.1, ray_hit)) {
		return false;
	}

	if (_is_character(ray_hit.collider)) {
		return false;
	}

	if ((double)ray_hit.normal.y < Math::cos((double)p_body->get_floor_max_angle())) {
		return false;
	}

	const double hit_y = ray_hit.position.y;
	return hit_y >= mount_y - 0.055;
}

bool HeroStepMount::_pushing_into_ledge(const Vector3 &p_dir) const {
	bool pushing = false;
	for (int i = 0; i < hit->get_collision_count(); i++) {
		if (_is_character(hit->get_collider(i))) {
			return false;
		}

		const Vector3 normal = hit->get_normal(i);
		if ((double)normal.y < -0.05) {
			continue;
		}

		const Vector3 flat(normal.x, 0.0, normal.z);
		if ((double)flat.length_squared() < 0.0004) {
			continue;
		}

		if ((double)p_dir.dot(-flat.normalized()) > 0.2) {
			pushing = true;
		}
	}

	return pushing;
}

// Step faces the probes hit ahead along p_dir, nearest first.
void HeroStepMount::_faces(CharacterBody3D *p_body, const Vector3 &p_dir, LocalVector<Face> &r_faces) {
	const Vector3 side(-p_dir.z, 0.0, p_dir.x);
	const double reach = radius + 0.35;
	static constexpr double HEIGHTS[3] = { 0.02, 0.08, 0.16 };
	static constexpr double OFFSETS[3] = { 0.0, 0.18, -0.18 };
	for (const double height : HEIGHTS) {
		for (const double offset : OFFSETS) {
			const Vector3 from = p_body->get_global_position() - p_dir * (real_t)0.06 + UP * (real_t)height + side * (real_t)offset;
			Hit ray_hit;
			if (!_ray(p_body, from, from + p_dir * (real_t)reach, ray_hit)) {
				continue;
			}

			if (_is_character(ray_hit.collider)) {
				continue;
			}

			const Vector3 normal = ray_hit.normal;
			if ((double)normal.y >= STEP_FACE_Y || (double)normal.y < -0.05) {
				continue;
			}

			const double dist = from.distance_to(ray_hit.position);
			if (dist >= 0.75) {
				continue;
			}

			Face face;
			face.position = ray_hit.position;
			face.normal = normal;
			face.dist = dist;
			r_faces.push_back(face);
		}
	}

	// Array.sort_custom() runs the same SortArray, so equal distances keep the same order.
	if (r_faces.size() > 1) {
		SortArray<Face, FaceDistance> sorter;
		sorter.sort(r_faces.ptr(), r_faces.size());
	}
}

bool HeroStepMount::_wall_clears(CharacterBody3D *p_body, const Vector3 &p_dir, double p_travel) {
	const Vector3 from = p_body->get_global_position() + UP * (real_t)(step_height + 0.06);
	Hit ray_hit;
	if (!_ray(p_body, from, from + p_dir * (real_t)p_travel, ray_hit)) {
		return true;
	}

	return (double)ray_hit.normal.y >= STEP_FACE_Y;
}

bool HeroStepMount::_ground(CharacterBody3D *p_body, const Vector3 &p_at, double p_feet_y, Hit &r_hit) {
	const Vector3 from(p_at.x, (real_t)(p_feet_y + step_height + 0.08), p_at.z);
	const Vector3 to(p_at.x, (real_t)(p_feet_y - 0.05), p_at.z);
	if (!_ray(p_body, from, to, r_hit)) {
		return false;
	}

	if (_is_character(r_hit.collider)) {
		return false;
	}

	return (double)r_hit.normal.y >= Math::cos((double)p_body->get_floor_max_angle());
}

bool HeroStepMount::_near_ground(CharacterBody3D *p_body) {
	const Vector3 position = p_body->get_global_position();
	Hit ray_hit;
	if (!_ray(p_body, position + UP * (real_t)0.05, position + DOWN * (real_t)0.35, ray_hit)) {
		return false;
	}

	return (double)ray_hit.normal.y >= Math::cos((double)p_body->get_floor_max_angle());
}

void HeroStepMount::_bind_methods() {
	ClassDB::bind_method(D_METHOD("setup", "body", "radius", "exclude", "character_script"), &HeroStepMount::setup);
	ClassDB::bind_method(D_METHOD("cancel"), &HeroStepMount::cancel);
	ClassDB::bind_method(D_METHOD("is_mounting"), &HeroStepMount::is_mounting);
	ClassDB::bind_method(D_METHOD("begin", "delta"), &HeroStepMount::begin);
	ClassDB::bind_method(D_METHOD("finish", "saved_snap"), &HeroStepMount::finish);
	ClassDB::bind_method(D_METHOD("set_step_height", "height"), &HeroStepMount::set_step_height);
	ClassDB::bind_method(D_METHOD("get_step_height"), &HeroStepMount::get_step_height);
	ClassDB::bind_method(D_METHOD("set_radius", "radius"), &HeroStepMount::set_radius);
	ClassDB::bind_method(D_METHOD("get_radius"), &HeroStepMount::get_radius);
	ClassDB::bind_method(D_METHOD("get_mount_y"), &HeroStepMount::get_mount_y);
	ClassDB::bind_method(D_METHOD("get_mount_left"), &HeroStepMount::get_mount_left);

	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "step_height"), "set_step_height", "get_step_height");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "radius"), "set_radius", "get_radius");
}
