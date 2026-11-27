/**************************************************************************/
/*  hero_trail_ribbon.h                                                   */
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

// Ribbon facing the camera: one strip through the samples, two vertices per sample, from the tail to
// the head. Settings:
//
// - "side": "cross" turns the width square to the path and the line to the eye; "end_on" does the
//   same and eases over to the camera's right when the path points at the eye, by smoothstep between
//   the cosines "end_on_from" and "end_on_to" of the angle between the path and the eye line.
// - "width_mode": "along" is "width" times lerp(1, "tail_share", along), along being 1 at the tail
//   and 0 at the head by sample index; "life" is lerp("tail_width", "width", life) times the size,
//   life being 1 for a new sample and 0 at the end of its life.
// - "uv_x": "along" or "metres" (meters flown); UV.y is 0 on the left edge and 1 on the right.
// - "alpha": "fade" or "life" in COLOR.a; COLOR.rgb is the tint.
// - "slide_tail": slides the oldest sample up the path to where its life ends.
// - "life_floor": the shortest life the ages are measured against; 0 for none.
// Without a camera the eye is the trail's "eye_fallback" and the right axis +X.
class HeroTrailRibbon : public HeroTrailShape {
public:
	enum Side {
		SIDE_CROSS,
		SIDE_END_ON,
	};

	enum Width {
		WIDTH_ALONG,
		WIDTH_LIFE,
	};

	enum Channel {
		CHANNEL_ALONG,
		CHANNEL_METRES,
		CHANNEL_FADE,
		CHANNEL_LIFE,
	};

private:
	Side side = SIDE_CROSS;
	Width width_mode = WIDTH_ALONG;
	double width = 0.08;
	double tail_width = 0.0;
	double tail_share = 0.25;
	Channel uv_x = CHANNEL_ALONG;
	Channel alpha = CHANNEL_FADE;
	bool slide_tail = false;
	double life_floor = 0.0;
	double end_on_from = 0.9;
	double end_on_to = 0.99;

	Vector3 _facing_side(const Vector3 &p_ahead, const Vector3 &p_to_eye, const Vector3 &p_right) const;

public:
	virtual void configure(const Dictionary &p_settings) override;
	virtual void build(const HeroTrailFrame &p_frame, ImmediateMesh *p_mesh) const override;
};
