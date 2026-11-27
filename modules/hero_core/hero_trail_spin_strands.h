/**************************************************************************/
/*  hero_trail_spin_strands.h                                             */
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

// Spinning strands: one camera facing strip per tip of a spinning thing. The samples hold the middle
// (the point) and each tip's offset from it (the extra points). Between samples the middle follows a
// Catmull-Rom curve and each offset turns with slerp, so the strands curl around the path with the
// spin. Settings:
//
// - "steps": smooth steps between two samples.
// - "width": strand width in meters.
// - The half width at an age (0 new, 1 at the end of the life) is
//   width * 0.5 * ("open_width" + "open_gain" * smoothstep(0, "open_share", age)): a strand widens out of
//   the tip over the first "open_share" of its life.
// Without a camera the eye is the trail's "eye_fallback".
class HeroTrailSpinStrands : public HeroTrailShape {
	int steps = 3;
	double width = 0.08;
	double open_share = 0.15;
	double open_width = 0.35;
	double open_gain = 0.65;

public:
	virtual void configure(const Dictionary &p_settings) override;
	virtual void build(const HeroTrailFrame &p_frame, ImmediateMesh *p_mesh) const override;
};
