/**************************************************************************/
/*  hero_trail_3d.h                                                       */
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

#include "core/object/object_id.h"
#include "scene/3d/trail_3d.h"
#include "scene/resources/curve.h"
#include "scene/resources/gradient.h"

// Trail3D with what the game's own trails needed on top of the built-in one:
// - smoothing: Catmull-Rom sub-steps between samples, so fast swings and spins stay round;
// - width and color by age (0 at the head, 1 at the end of the lifetime), on top of the
//   built-in curves by length;
// - follow a node from anywhere in the tree and let go of it (by call or when it leaves
//   the tree), then shrink, fade and free itself, so a trail outlives the projectile it follows;
// - width anchor: in local alignment the ribbon can narrow toward one edge (a blade's tip line)
//   instead of toward its middle;
// - UV2 = (age, meters from the head), so shaders can fade by age while UV keeps the tiling;
// - mesh uploads limited to the part of the buffers in use, and no mesh work while hidden.
class HeroTrail3D : public Trail3D {
	GDCLASS(HeroTrail3D, Trail3D);

	int smoothing_steps = 1;
	Ref<Curve> width_by_age;
	Ref<Gradient> color_by_age;
	real_t fade_time = 0.0;
	real_t width_anchor = 0.0;
	bool free_on_finish = true;
	Transform3D follow_offset;

	ObjectID follow_id;
	Transform3D last_emission;
	bool has_emission = false;
	bool released = false;
	bool finished = false;
	real_t fade = 1.0;

	// Rendered (smoothed) points, rebuilt on each mesh build.
	LocalVector<Vector3> r_points;
	LocalVector<Vector3> r_normals;
	LocalVector<Vector3> r_tangents;
	LocalVector<real_t> r_ages;
	int uploaded_vertices = 0;

	void _target_exiting();
	void _finish();
	void _build_render_points(int p_count);

protected:
	void _notification(int p_what);
	static void _bind_methods();

	void _init_clear_mesh() override;
	void _do_rebuild() override;
	void _process_trail() override;
	bool _get_emission_override(Transform3D &r_xform) const override;

public:
	void set_smoothing_steps(int p_steps);
	int get_smoothing_steps() const;

	void set_width_by_age(const Ref<Curve> &p_curve);
	Ref<Curve> get_width_by_age() const;

	void set_color_by_age(const Ref<Gradient> &p_gradient);
	Ref<Gradient> get_color_by_age() const;

	void set_width_anchor(real_t p_anchor);
	real_t get_width_anchor() const;

	void set_fade_time(real_t p_time);
	real_t get_fade_time() const;

	void set_free_on_finish(bool p_free);
	bool get_free_on_finish() const;

	void set_follow_offset(const Transform3D &p_offset);
	Transform3D get_follow_offset() const;

	void follow(Node3D *p_target);
	Node3D *get_follow_target() const;
	void release();
	bool is_released() const;
	bool is_finished() const;
	real_t get_fade() const;
	void restart();

	HeroTrail3D();
};
