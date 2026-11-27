/**************************************************************************/
/*  hero_tick_smoother.cpp                                                */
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


#include "hero_tick_smoother.h"

#include "core/config/engine.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "scene/3d/node_3d.h"
#include "scene/main/scene_tree.h"

Node3D *HeroTickSmoother::_body() const {
	return Object::cast_to<Node3D>(ObjectDB::get_instance(body_id));
}

void HeroTickSmoother::start(Object *p_body) {
	Node3D *body = Object::cast_to<Node3D>(p_body);
	body_id = body ? body->get_instance_id() : ObjectID();
	if (!body) {
		return;
	}

	snap();
	SceneTree *tree = body->get_tree();
	if (!tree) {
		return;
	}

	tree_id = tree->get_instance_id();
	const Callable physics = callable_mp(this, &HeroTickSmoother::_on_physics_frame);
	if (!tree->is_connected(SNAME("physics_frame"), physics)) {
		tree->connect(SNAME("physics_frame"), physics);
	}

	const Callable process = callable_mp(this, &HeroTickSmoother::_on_process_frame);
	if (!tree->is_connected(SNAME("process_frame"), process)) {
		tree->connect(SNAME("process_frame"), process);
	}
}

void HeroTickSmoother::stop() {
	Node3D *body = _body();
	if (body && body->is_inside_tree()) {
		_restore(body);
	}

	SceneTree *tree = Object::cast_to<SceneTree>(ObjectDB::get_instance(tree_id));
	if (tree) {
		const Callable physics = callable_mp(this, &HeroTickSmoother::_on_physics_frame);
		if (tree->is_connected(SNAME("physics_frame"), physics)) {
			tree->disconnect(SNAME("physics_frame"), physics);
		}

		const Callable process = callable_mp(this, &HeroTickSmoother::_on_process_frame);
		if (tree->is_connected(SNAME("process_frame"), process)) {
			tree->disconnect(SNAME("process_frame"), process);
		}
	}
	tree_id = ObjectID();
}

void HeroTickSmoother::snap() {
	Node3D *body = _body();
	if (!body || !body->is_inside_tree()) {
		return;
	}

	_restore(body);
	from = body->get_global_transform();
	simulated = from;
}

// Puts the body back on the simulated spot and marks where this tick starts.
void HeroTickSmoother::_on_physics_frame() {
	Node3D *body = _body();
	ERR_FAIL_NULL(body);
	if (!body->is_inside_tree()) {
		return;
	}

	_restore(body);
	from = body->get_global_transform();
}

// Moves the body to the drawn spot, part way from the previous tick to the latest one.
void HeroTickSmoother::_on_process_frame() {
	Node3D *body = _body();
	ERR_FAIL_NULL(body);
	if (!body->is_inside_tree()) {
		return;
	}

	_restore(body);
	simulated = body->get_global_transform();
	if ((double)from.origin.distance_squared_to(simulated.origin) > TELEPORT_STEP * TELEPORT_STEP) {
		from = simulated;
	}

	// A body standing still already sits on the drawn spot, so the frame skips the transform writes.
	const bool still = smooth_rotation ? from.is_equal_approx(simulated) : from.origin.is_equal_approx(simulated.origin);
	if (still) {
		return;
	}

	const double weight = Engine::get_singleton()->get_physics_interpolation_fraction();
	if (smooth_rotation) {
		body->set_global_transform(from.interpolate_with(simulated, (real_t)weight));
	} else {
		body->set_global_position(from.origin.lerp(simulated.origin, (real_t)weight));
	}

	drawn = body->get_global_transform();
	drawing = true;
}

// Puts a drawn body back on the simulated spot. A body a script moved after the draw keeps the new
// spot, and the next draw starts there.
void HeroTickSmoother::_restore(Node3D *p_body) {
	if (!drawing) {
		return;
	}

	drawing = false;
	const Transform3D now = p_body->get_global_transform();
	const bool untouched = smooth_rotation ? now.is_equal_approx(drawn) : now.origin.is_equal_approx(drawn.origin);
	if (!untouched) {
		simulated = now;
		from = now;
		return;
	}

	if (smooth_rotation) {
		p_body->set_global_transform(simulated);
	} else {
		p_body->set_global_position(simulated.origin);
	}
}

HeroTickSmoother::~HeroTickSmoother() {
	// Object's destructor drops the signal connections of this core; nothing else is held.
}

void HeroTickSmoother::_bind_methods() {
	ClassDB::bind_method(D_METHOD("start", "body"), &HeroTickSmoother::start);
	ClassDB::bind_method(D_METHOD("stop"), &HeroTickSmoother::stop);
	ClassDB::bind_method(D_METHOD("snap"), &HeroTickSmoother::snap);
	ClassDB::bind_method(D_METHOD("set_smooth_rotation", "enabled"), &HeroTickSmoother::set_smooth_rotation);
	ClassDB::bind_method(D_METHOD("is_smooth_rotation"), &HeroTickSmoother::is_smooth_rotation);
	ClassDB::bind_method(D_METHOD("is_drawing"), &HeroTickSmoother::is_drawing);
	ClassDB::bind_method(D_METHOD("get_simulated"), &HeroTickSmoother::get_simulated);

	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "smooth_rotation"), "set_smooth_rotation", "is_smooth_rotation");
}
