/**************************************************************************/
/*  hero_trail.h                                                          */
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
#include "core/templates/hash_map.h"
#include "core/templates/local_vector.h"
#include "core/variant/callable.h"
#include "core/variant/typed_array.h"
#include "scene/resources/immediate_mesh.h"

class MeshInstance3D;
class Node3D;

// Native base of the game's trails: one class for every ribbon, swoosh and strand that samples moving
// points and draws them as they age. The game trail keeps its node and its public API (so the
// material, the enemy tint, layers, instance uniforms and the scene the replay spawns stay as they
// were) and hands each frame to this core from its own _process, so the samples are taken at the same
// moment of the frame as before. The core holds the samples, the clock, the release and the fade, and
// builds the mesh through ImmediateMesh, as the scripts did, with a shape chosen by the "shape"
// setting.
//
// Two ways to feed it, by the "mode" setting:
// - "follow": the core samples a target node each frame (follow()), or a root node and its tip nodes
//   (follow_tips(): the root's position is the point and each tip's offset from it is an extra point).
//   The trail lets go on release(), or when the target leaves the tree.
// - "strokes": the game pushes samples (add(): a point and up to four extra points), the core starts a
//   new stroke when the path turns back, and cut() ends the open stroke. The samples age out of every
//   stroke as each frame is drawn.
//
// Settings (configure()), each one read from the game trail it comes from:
// - "clock": "wall_msec" (Time.get_ticks_msec() * 0.001), "wall_usec" (Time.get_ticks_usec() *
//   0.000001), or "delta" (sum of the frame deltas).
// - "time_precision": "float" or "double", as the script kept the times.
// - "life": seconds a sample lives.
// - "min_distance": a sample closer than this to the newest one is not added; "near_rule" "refresh"
//   (default) refreshes the newest time instead, "skip" does nothing. Or "min_distance_squared", for
//   the same test on the squared distance as some scripts wrote it. With tips, the test compares the
//   first tip.
// - "jump_limit": a step longer than this clears the trail (the meters keep counting); 0 for none.
// - "max_points": most samples kept; the oldest drop first.
// - "turn_limit": in strokes mode, degrees the path may turn back before a new stroke starts, measured
//   against the path over the last "turn_span" meters; 0 for none.
// - "prune": "keep" drops samples older than the life down to "keep_following" (or "keep_released"
//   once released) samples; "keep_past" keeps the newest sample past the life as the tail and, once
//   released, drops the last one too. Strokes always prune as "keep_past".
// - "end": "spent" frees the node once released with fewer than two samples and no "linger" left;
//   "fade" fades over "fade_time" seconds once released, then frees the node; "never" keeps it.
// - "release_sample": release() takes a last sample of the target (default true), and
//   "release_needs_tree" asks for the target inside the tree for it.
// - "hide_when_empty": the mesh node shows only while there is something to draw.
// - "frees_node": the core frees the mesh node when the trail ends (default true); false leaves it to
//   the script, for a trail whose mesh node sits under its own root (process() returns true).
// - "eye_fallback": the eye the shapes use when the viewport has no camera (default (0, 100, 0)).
// - "shape": "ribbon" (HeroTrailRibbon), "swoosh" (HeroTrailSwoosh), "spin_strands"
//   (HeroTrailSpinStrands); the shape reads its own settings from the same dictionary.
// - "strands": settings of build_strands() (see there).
// Values (set_value()): "tint" (Color), "size" (float), "linger" (float seconds).
//
// Mesh builders for trails that keep their own samples in GDScript (each one generic, documented in
// .claude/trail_core_api.md): build_bands(), build_tube(), build_flat_strip() and build_strands().
// They need no setup().
class HeroTrailCore : public RefCounted {
	GDCLASS(HeroTrailCore, RefCounted);

public:
	enum Mode {
		MODE_FOLLOW,
		MODE_STROKES,
	};

	enum Clock {
		CLOCK_WALL_MSEC,
		CLOCK_WALL_USEC,
		CLOCK_DELTA,
	};

	enum Prune {
		PRUNE_KEEP,
		PRUNE_KEEP_PAST,
	};

	enum End {
		END_SPENT,
		END_FADE,
		END_NEVER,
	};

private:
	ObjectID node_id;
	ObjectID target_id;
	LocalVector<ObjectID> tip_ids;
	bool use_tips = false;
	Ref<ImmediateMesh> mesh;
	HeroTrailShape *shape = nullptr;

	Mode mode = MODE_FOLLOW;
	Clock clock_mode = CLOCK_WALL_MSEC;
	bool double_times = false;
	double life = 0.2;
	double min_distance = 0.0;
	double min_distance_squared = 0.0;
	bool near_refresh = true;
	double jump_limit = 0.0;
	int max_points = 32;
	double turn_limit = 0.0;
	double turn_span = 0.0;
	Prune prune_mode = PRUNE_KEEP;
	int keep_following = 1;
	int keep_released = 0;
	End end_mode = END_SPENT;
	double fade_time = 0.2;
	bool release_sample = true;
	bool release_needs_tree = false;
	bool hide_when_empty = false;
	bool frees_node = true;
	Vector3 eye_fallback = Vector3(0, 100, 0);

	// One line of build_strands(), from the "strands" settings.
	struct StrandLine {
		Vector3 offset;
		double spread = 0.0;
		double width = 0.0;
		double bloom = 0.0;
		double tag = 0.0;
	};

	// Per-point shares of build_strands() for one point count, head to tail.
	struct StrandProfiles {
		PackedFloat64Array pinch;
		PackedFloat64Array bloom;
		PackedFloat64Array taper;
	};

	LocalVector<StrandLine> strand_lines;
	int strand_segments = 0;
	double strand_min_length = 0.0;
	double strand_spread_from = 0.0;
	double strand_spread_to = 1.0;
	double strand_bounds_grow = 0.0;
	Callable strand_profiles_source;
	HashMap<int, StrandProfiles> strand_profiles;

	LocalVector<HeroTrailStroke> strokes;
	// Stroke the new samples go to, or -1 when none is open (strokes mode).
	int open = -1;
	int extra_count = 0;
	uint64_t drawn_frame = UINT64_MAX;
	double clock = 0.0;
	double flown = 0.0;
	double fade = 1.0;
	double linger = 0.0;
	Color tint = Color(1, 1, 1, 1);
	double size = 1.0;
	bool released = false;
	// Test hook: a fixed wall clock in microseconds, or -1 for the real one.
	int64_t clock_override_usec = -1;

	MeshInstance3D *_node() const;
	double _now() const;
	double _keep_time(double p_time) const;
	Node3D *_target() const;
	HeroTrailStroke &_follow_stroke();
	void _sample_follow();
	void _push(HeroTrailStroke &p_stroke, const HeroTrailSample &p_sample);
	bool _turns_back(const HeroTrailStroke &p_stroke, const Vector3 &p_point) const;
	void _prune(HeroTrailStroke &p_stroke, double p_now, bool p_keep_past);
	void _rebuild();
	void _rebuild_strokes();
	void _build(const HeroTrailFrame &p_frame_base, double p_clock);
	void _configure_strands(const Dictionary &p_settings);
	const StrandProfiles *_strand_profiles_for(int p_last);

protected:
	static void _bind_methods();

public:
	// Takes the game trail's mesh node: makes it top level at the origin and gives it the trail mesh.
	void setup(Object *p_node);
	void configure(const Dictionary &p_settings);
	void set_value(const StringName &p_name, const Variant &p_value);
	Variant get_value(const StringName &p_name) const;

	// Follow mode: starts following [param p_target] and takes its first sample.
	void follow(Object *p_target);
	// Follow mode: samples [param p_root] with the offset of each of [param p_tips] from it.
	void follow_tips(Object *p_root, const TypedArray<Node3D> &p_tips);
	// Follow mode: stops following. Takes a last sample when set to, and lets the trail age out.
	// Emits "released" once.
	void release();
	bool is_released() const { return released; }

	// Strokes mode: adds [param p_point] with [param p_extra] points to the open stroke, starting one
	// when none is open or the path turns back.
	void add(const Vector3 &p_point, const PackedVector3Array &p_extra);
	// Strokes mode: ends the open stroke; what was drawn ages out.
	void cut();

	// Drops every sample and stroke.
	void clear();
	// One frame of the game trail's _process. Returns true when the trail ended (and freed its node,
	// unless "frees_node" is off).
	bool process(double p_delta);

	// Bands between consecutive rows of points, into [param p_mesh]: band b is one triangle strip from
	// row b to row b + 1, from the newest sample to the oldest, with UV.y b and b + 1, UV.x the age over
	// [param p_life] at [param p_now] clamped to 0..1, UV2.x the meters of [param p_along] when given, and
	// every vertex in [param p_color]. One call per stroke.
	void build_bands(const Ref<ImmediateMesh> &p_mesh, const Array &p_rows, const PackedFloat64Array &p_times, const PackedFloat32Array &p_along, double p_life, double p_now, const Color &p_color, const Ref<Material> &p_material);

	// Closed tube through [param p_rings] (Vector4: center and radius, tail first), into [param p_mesh]
	// (hero_trail_tube.cpp): [param p_cap_rings] dome rings past each end (pushed out by
	// [param p_head_round] / [param p_tail_round] of the end radius), a side frame carried along the
	// tube so it never twists, [param p_sides] sides, one triangle list with radial normals. Segments
	// whose two radii are under [param p_min_radius] are skipped; nothing is drawn when every ring is.
	// [param p_head_dir] is the fallback axis and, with [param p_head_fixed], the way the head dome points.
	void build_tube(const Ref<ImmediateMesh> &p_mesh, const Array &p_rings, int p_sides, int p_cap_rings, double p_head_round, double p_tail_round, double p_min_radius, const Vector3 &p_head_dir, bool p_head_fixed);

	// Strip lying flat along a path on the ground (hero_trail_flat_strip.cpp): three vertices across each
	// point (left edge, middle raised by [param p_crown] times its life, right edge), sides square to the
	// path on the horizontal plane, an indexed triangle list. [param p_mesh] is cleared and gets one
	// surface. Each point's life is 1 - age / [param p_life]; its half width is
	// [param p_width] / 2 * nose * ([param p_end_width] + [param p_width_gain] * life), nose being
	// sqrt of the meters to the head over [param p_nose] (clamped to 1). UV: x 0 / 0.5 / 1, y the meters
	// ([param p_marks]); COLOR: r the life, g 1 - meters to the head / nose (clamped), b 0, a 1.
	void build_flat_strip(const Ref<ArrayMesh> &p_mesh, const PackedVector3Array &p_points, const PackedFloat32Array &p_ages, const PackedFloat32Array &p_marks, double p_life, double p_width, double p_nose, double p_crown, double p_end_width, double p_width_gain);

	// Camera-facing strands along a path (hero_trail_strands.cpp), with the "strands" settings: the path
	// (points [param p_points] with ages [param p_ages], head last, in the space of the node that shows
	// the mesh) is resampled by length, then each line is drawn as quads facing [param p_eye], offset
	// and widened as its points age; [param p_spread_bias] is added to the spread of every point.
	// Returns [ArrayMesh or null, AABB]: null with fewer than two points. The "strands" settings:
	// "segments" and "min_length" of the resample; "spread_from" / "spread_to", the smoothstep of a
	// point's age that gives its spread s (plus the bias, clamped to 0..1); "lines", one
	// {offset, spread, width, bloom, tag} per strand: point + offset * spread * s * pinch, width
	// lerp(width, width + bloom * bloom_share, s) * taper, COLOR (tag, s, 1); "profiles", a callable
	// (last) -> [pinch, bloom_share, taper] of last + 1 shares from the head, asked once per point count;
	// "bounds_grow" of the returned AABB.
	Array build_strands(const PackedVector3Array &p_points, const PackedFloat32Array &p_ages, const Vector3 &p_eye, double p_spread_bias);

	int get_sample_count() const;
	Ref<ImmediateMesh> get_mesh() const { return mesh; }
	void set_clock_override_usec(int64_t p_usec) { clock_override_usec = p_usec; }

	~HeroTrailCore();
};
