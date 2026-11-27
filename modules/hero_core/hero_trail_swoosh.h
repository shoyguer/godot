/**************************************************************************/
/*  hero_trail_swoosh.h                                                   */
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

#include "hero_trail_shape.h"

#include "core/object/ref_counted.h"

class Curve;

// Blade swoosh: each stroke of tip samples (the point) with the hilt as the first extra point, drawn as
// a strip smoothed with Catmull-Rom between samples. The outer edge follows the tip path; the width
// turns mostly toward the camera, on the hilt side, with some of the blade direction mixed in. Settings:
//
// - "steps": smooth steps between two samples.
// - "width": widest point in meters; "face_camera": share of the width turned to the camera.
// - The width share by age (0 new, 1 at the end of the life) rises from "head_width" at age 0 to 1 at
//   "widest_at", then falls to 0 at age 1:
//   - "rise": "sine" (lerp(head_width, 1, sin(t * PI / 2))) or "smoothstep"
//     (lerp(head_width, 1, smoothstep(0, 1, t))), t = age / widest_at;
//   - "fall": "cosine_pow" (pow(cos(u * PI / 2), "fall_power")) or "smoothstep" (smoothstep(1, 0, u)),
//     u = (age - widest_at) / (1 - widest_at).
//   Or "width_curve": a Curve sampled (baked) at the age, for any other profile; it replaces the formula
//   (null goes back to it).
// - "inner_share": the inner edge sits this share of the width past the tip path, on the far side;
//   0 keeps it on the path.
// - "keep_face": the strip keeps one face toward the view, so a path turning across the view never
//   twists it into a fan.
class HeroTrailSwoosh : public HeroTrailShape {
public:
	enum Rise {
		RISE_SINE,
		RISE_SMOOTHSTEP,
	};

	enum Fall {
		FALL_COSINE_POW,
		FALL_SMOOTHSTEP,
	};

private:
	int steps = 4;
	double width = 0.34;
	double face_camera = 0.65;
	Rise rise = RISE_SINE;
	Fall fall = FALL_COSINE_POW;
	double widest_at = 0.3;
	double head_width = 0.0;
	double fall_power = 1.0;
	Ref<Curve> width_curve;
	double inner_share = 0.0;
	bool keep_face = false;

	double _width_at(double p_age) const;
	Vector3 _side(const Vector3 &p_at, const Vector3 &p_along, const Vector3 &p_blade, const Vector3 &p_eye, bool p_has_eye) const;
	void _build_stroke(const HeroTrailStroke &p_stroke, const HeroTrailFrame &p_frame, ImmediateMesh *p_mesh) const;

public:
	virtual void configure(const Dictionary &p_settings) override;
	virtual void build(const HeroTrailFrame &p_frame, ImmediateMesh *p_mesh) const override;
};
