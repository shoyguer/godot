/**************************************************************************/
/*  hero_anim_lod.h                                                       */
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

#include "core/math/aabb.h"
#include "core/math/plane.h"
#include "core/math/projection.h"
#include "core/object/ref_counted.h"
#include "core/templates/hash_map.h"
#include "core/templates/local_vector.h"
#include "core/templates/rid.h"

class AnimationMixer;
class Camera3D;
class Node;
class Node3D;

// Native core of the game's HeroAnimLod (entities/hero/shared/hero_anim_lod.gd): the per-frame loop
// that picks how often each hero's AnimationTree and Skeleton3D advance. Same ranges, rates, frustum
// test, zoom, boost, hold and random stagger as the script, with the same float/double arithmetic and
// the same global random rolls in the same order, so both advance every hero by the same steps.
// The script keeps the static API (track, untrack, boost, hold_pose) and hands its lists to process().
//
// Two extras, each behind its own switch, so a hero on screen never shows a stale pose:
//
// - strict_view: the view test also takes the hero's real bounds (every visible mesh, with the pose
//   the renderer holds), not only the sphere at the chest, so a long tail or a raised arm in view
//   counts. And right before the frame is drawn (RenderingServer.frame_pre_draw), when the camera
//   moved after the schedule ran (a camera cut, a tween, a late script), every hero skipped as unseen
//   is tested again with the final camera and caught up at once when it may show.
//
// - wall_test: a hero inside the view that the occluders hide animates at the off-screen rate. The
//   test asks the occlusion buffer of the last drawn frame, with the camera of that frame, whether the
//   hero's bounds grown by a safety margin were hidden. The margin covers the buffer's jitter (a few
//   buffer pixels at the hero's distance) and how far the occluder edges can slide in front of the
//   hero for the distance the camera moved since that frame (camera shift times distance over the
//   nearest occluder distance). The hero moving is already covered: its current bounds are tested.
//   The buffer hides a body only after it was hidden for the jitter cycle, so the hero must test
//   hidden that many frames in a row first. Allies and revealed enemies (the see_through list) are
//   drawn through walls, so they never count as hidden.
class HeroAnimLodCore : public RefCounted {
	GDCLASS(HeroAnimLodCore, RefCounted);

public:
	// Constants of hero_anim_lod.gd.
	static constexpr double NEAR_RANGE = 25.0;
	static constexpr double MID_RANGE = 50.0;
	static constexpr double BEHIND_RANGE = 45.0;
	static constexpr double MID_RATE = 30.0;
	static constexpr double FAR_RATE = 15.0;
	static constexpr double BEHIND_NEAR_RATE = 15.0;
	static constexpr double BEHIND_FAR_RATE = 5.0;
	static constexpr double VIEW_RADIUS = 1.5;
	static constexpr double CHEST_HEIGHT = 1.0;
	static constexpr double REFERENCE_FOV = 75.0;
	static constexpr double STAGGER = 0.1;

	// Wall test: buffer pixels of margin for the jitter, the largest margin in meters, and the
	// frames in a row a hero must test hidden (the jitter cycle of the occlusion buffer).
	static constexpr real_t JITTER_PIXELS = 3.0;
	static constexpr real_t MAX_MARGIN = 2.0;
	static constexpr int HIDDEN_FRAMES = 9;
	// Without the renderer's pose bounds (threaded rendering), meters around the bones.
	static constexpr real_t BONE_PAD = 0.5;

private:
	enum Skip {
		SKIP_NONE,
		// Outside the view.
		SKIP_OUTSIDE,
		// Inside the view, hidden by occluders.
		SKIP_WALL,
	};

	struct Entry {
		// Seconds since the last update. Negative while the first random wait runs.
		double waited = 0.0;
		ObjectID skeleton;
		// Why the hero was skipped on this frame, when it was.
		Skip skip = SKIP_NONE;
		// Frames in a row the wall test found the hero hidden.
		int hidden_frames = 0;
	};

	HashMap<ObjectID, Entry> entries;
	bool wall_test = false;
	bool strict_view = false;
	bool tracing = false;
	// Pairs of (index in the hero list, step).
	PackedFloat64Array trace;
	int tick_index = 0;

	// Values of the frame being processed, kept for the check before the draw.
	Camera3D *camera = nullptr;
	ObjectID camera_id;
	ObjectID viewport_id;
	RID viewport_rid;
	Transform3D camera_transform;
	Projection camera_projection;
	LocalVector<Plane> planes;
	double zoom = 1.0;
	int64_t now = 0;
	ObjectID local_body;
	Dictionary see_through;
	// Heroes skipped as unseen on this frame.
	LocalVector<ObjectID> skipped;
	bool pre_draw_connected = false;

	void _tick(Node3D *p_hero, double p_delta, const Dictionary &p_boost_until, const Dictionary &p_held);
	double _interval(Node3D *p_hero, Entry &p_entry, const Dictionary &p_boost_until);
	void _advance(Node3D *p_hero, AnimationMixer *p_tree, Entry &p_entry, double p_waited);
	bool _on_screen(const Vector3 &p_point) const;
	Entry &_adopt(Node3D *p_hero, ObjectID p_id);

	bool _seen(Node3D *p_hero, Entry &p_entry, const Vector3 &p_chest, const Vector3 &p_eye, bool p_count);
	AABB _bounds(Node3D *p_hero, const Entry &p_entry) const;
	void _grow_bounds(Node *p_node, AABB &r_bounds, bool &r_has) const;
	bool _box_in_view(const AABB &p_box) const;
	bool _hidden_by_wall(const AABB &p_bounds, const Vector3 &p_eye) const;
	void _set_camera(Camera3D *p_camera);
	void _on_pre_draw();
	void _connect_pre_draw(bool p_connect);

protected:
	static void _bind_methods();

public:
	// One frame of HeroAnimLod._process(): [param p_heroes] the tracked heroes, [param p_boost_until]
	// msec times by instance id, [param p_held] held heroes by instance id, [param p_see_through]
	// heroes drawn through walls by instance id, [param p_local_body] the local player's body or null.
	void process(const Array &p_heroes, const Dictionary &p_boost_until, const Dictionary &p_held, const Dictionary &p_see_through, Object *p_local_body, Object *p_camera, double p_delta);
	// HeroAnimLod._release() for every valid hero in [param p_heroes], then forgets every hero.
	void release_all(const Array &p_heroes);

	void set_wall_test(bool p_enabled);
	bool is_wall_test() const { return wall_test; }
	void set_strict_view(bool p_enabled);
	bool is_strict_view() const { return strict_view; }

	// Records (index in the hero list, step) for every update, for the equivalence check.
	void set_tracing(bool p_enabled) { tracing = p_enabled; }
	bool is_tracing() const { return tracing; }
	PackedFloat64Array take_trace();

	~HeroAnimLodCore();
};
