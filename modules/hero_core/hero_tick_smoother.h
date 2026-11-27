/**************************************************************************/
/*  hero_tick_smoother.h                                                  */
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

#include "core/math/transform_3d.h"
#include "core/object/ref_counted.h"

class Node3D;

// Native core of the game's TickSmoother (components/tick_smoother/tick_smoother.gd): draws a body
// between its last two physics ticks. The script node stays where it is (scripts find it among the
// body's children and call snap()) and hands this core its body; the core connects its own callbacks
// to SceneTree.physics_frame and SceneTree.process_frame at the moment the script connected its own,
// so every smoother still runs at the same place among the other listeners of those signals. The
// callbacks do the script's math with the same calls and the same float/double conversions.
class HeroTickSmoother : public RefCounted {
	GDCLASS(HeroTickSmoother, RefCounted);

public:
	// Constant of tick_smoother.gd.
	static constexpr double TELEPORT_STEP = 3.0;

private:
	ObjectID body_id;
	ObjectID tree_id;
	bool smooth_rotation = false;
	Transform3D from;
	Transform3D simulated;
	Transform3D drawn;
	bool drawing = false;

	Node3D *_body() const;
	void _on_physics_frame();
	void _on_process_frame();
	void _restore(Node3D *p_body);

protected:
	static void _bind_methods();

public:
	// TickSmoother._enter_tree(): takes [param p_body], snaps and connects to its tree.
	void start(Object *p_body);
	// TickSmoother._exit_tree(): puts the body back on the simulated spot and disconnects.
	void stop();
	// TickSmoother.snap(): lands the drawn body on the simulated spot at once.
	void snap();

	void set_smooth_rotation(bool p_enabled) { smooth_rotation = p_enabled; }
	bool is_smooth_rotation() const { return smooth_rotation; }
	bool is_drawing() const { return drawing; }
	Transform3D get_simulated() const { return simulated; }

	~HeroTickSmoother();
};
