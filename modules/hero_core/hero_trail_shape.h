/**************************************************************************/
/*  hero_trail_shape.h                                                    */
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

#include "core/math/color.h"
#include "core/math/vector3.h"
#include "core/templates/local_vector.h"
#include "core/variant/dictionary.h"

class ImmediateMesh;

// One sample of a trail: the main point, up to MAX_EXTRA more points the source gives with it (the
// hilt of a blade, the offsets of spinning tips...), its time and the meters flown up to it. The time
// is kept in float or double as the game script keeps it (PackedFloat32Array or PackedFloat64Array), so
// the native ages match the script's bit for bit.
struct HeroTrailSample {
	static constexpr int MAX_EXTRA = 4;

	Vector3 point;
	Vector3 extra[MAX_EXTRA];
	double time = 0.0;
	float metres = 0.0f;
};

// A run of samples drawn as one piece. Most trails have one; in strokes mode a new stroke starts when
// the path turns back.
struct HeroTrailStroke {
	LocalVector<HeroTrailSample> samples;
};

// What a shape reads to build one frame of a trail.
struct HeroTrailFrame {
	// The strokes to draw, in drawing order.
	LocalVector<const HeroTrailStroke *> strokes;
	// Number of extra points per sample.
	int extra_count = 0;
	// The trail clock now, in the trail's own clock (seconds).
	double clock = 0.0;
	// Life of a sample in seconds, as set on the trail.
	double life = 0.0;
	// 1 while the trail follows, falling to 0 as a fading trail dies out.
	double fade = 1.0;
	// Values the script sets: a color tint and a size scale.
	Color tint = Color(1, 1, 1, 1);
	double size = 1.0;
	// The camera's position and right axis. Without a camera, has_camera is false, the eye is the trail's
	// "eye_fallback" setting and the right axis is +X; a shape may also branch on has_camera.
	bool has_camera = false;
	Vector3 eye;
	Vector3 right = Vector3(1, 0, 0);
};

// A way to turn the samples of a trail into a mesh: a ribbon facing the camera, a blade swoosh,
// spinning strands... Every shape is generic and driven by settings, so a new trail picks one with the
// "shape" setting and its numbers from GDScript alone (.claude/trail_core_api.md). A shape's math
// follows the GDScript fallback of the trails that use it step by step, so both draw the same mesh.
class HeroTrailShape {
public:
	// Reads the settings this shape knows; the others are left alone.
	virtual void configure(const Dictionary &p_settings) = 0;
	// Builds one frame into the mesh, which the trail has cleared.
	virtual void build(const HeroTrailFrame &p_frame, ImmediateMesh *p_mesh) const = 0;
	virtual ~HeroTrailShape() {}
};
