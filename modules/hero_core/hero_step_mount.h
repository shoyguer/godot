/**************************************************************************/
/*  hero_step_mount.h                                                     */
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
#include "core/object/script_language.h"
#include "core/variant/callable.h"
#include "scene/3d/physics/kinematic_collision_3d.h"
#include "servers/physics_3d/physics_server_3d.h"

class CharacterBody3D;

// Native core of the game's StepMount (components/move_component/step_mount.gd): raises a walking
// body onto a low lip while it keeps its own walking speed. Same rules, same order of physics
// queries and the same float/double arithmetic as the GDScript class, so both give the same answers;
// the GDScript class keeps its API and hands begin() and finish() to this one.
class HeroStepMount : public RefCounted {
	GDCLASS(HeroStepMount, RefCounted);

public:
	// Constants of step_mount.gd.
	static constexpr double STEP_HEIGHT = 0.5;
	static constexpr double STEP_MIN_RISE = 0.02;
	static constexpr double STEP_FACE_Y = 0.42;
	static constexpr double STEP_CLIMB_SPEED = 2.2;
	static constexpr double STEP_CLIMB_SHARE = 0.9;
	static constexpr double STEP_CLIMB_MAX = 7.0;
	static constexpr double STEP_MOUNT_TIME = 0.45;

private:
	struct Hit {
		Vector3 position;
		Vector3 normal;
		Object *collider = nullptr;
	};

	struct Face {
		Vector3 position;
		Vector3 normal;
		double dist = 0.0;
	};

	// Array::sort_custom() with `a.dist < b.dist`, through the same SortArray.
	struct FaceDistance {
		_FORCE_INLINE_ bool operator()(const Face &p_a, const Face &p_b) const { return p_a.dist < p_b.dist; }
	};

	ObjectID body_id;
	double radius = 0.3;
	double step_height = STEP_HEIGHT;
	Callable exclude;
	Ref<Script> character_script;

	Ref<KinematicCollision3D> hit;
	bool mounting = false;
	double mount_y = 0.0;
	double mount_left = 0.0;

	// Ray query state of one begin() or finish() call. step_mount.gd calls the exclude callable on
	// every ray; within one call the excluded bodies cannot change, so it is read once.
	PhysicsDirectSpaceState3D *space = nullptr;
	bool space_ready = false;
	HashSet<RID> excluded;
	bool excluded_ready = false;

	CharacterBody3D *_body() const;
	void _begin_queries();
	bool _ray(CharacterBody3D *p_body, const Vector3 &p_from, const Vector3 &p_to, Hit &r_hit);
	bool _is_character(const Object *p_object) const;

	bool _raise(CharacterBody3D *p_body, double p_delta);
	bool _feet_supported(CharacterBody3D *p_body);
	bool _pushing_into_ledge(const Vector3 &p_dir) const;
	void _faces(CharacterBody3D *p_body, const Vector3 &p_dir, LocalVector<Face> &r_faces);
	double _top_past(CharacterBody3D *p_body, const Face &p_face, const Vector3 &p_dir);
	bool _wall_clears(CharacterBody3D *p_body, const Vector3 &p_dir, double p_travel);
	bool _ground(CharacterBody3D *p_body, const Vector3 &p_at, double p_feet_y, Hit &r_hit);
	bool _near_ground(CharacterBody3D *p_body);

protected:
	static void _bind_methods();

public:
	void setup(Object *p_body, double p_radius, const Callable &p_exclude, const Ref<Script> &p_character_script);
	void cancel();
	bool is_mounting() const { return mounting; }
	bool begin(double p_delta);
	void finish(double p_saved_snap);

	void set_step_height(double p_height) { step_height = p_height; }
	double get_step_height() const { return step_height; }
	void set_radius(double p_radius) { radius = p_radius; }
	double get_radius() const { return radius; }
	double get_mount_y() const { return mount_y; }
	double get_mount_left() const { return mount_left; }
};
