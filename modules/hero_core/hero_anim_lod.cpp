/**************************************************************************/
/*  hero_anim_lod.cpp                                                     */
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

#include "hero_anim_lod.h"

#include "core/config/engine.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "core/os/os.h"
#include "core/variant/variant_utility.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/3d/skeleton_3d.h"
#include "scene/3d/visual_instance_3d.h"
#include "scene/animation/animation_mixer.h"
#include "scene/main/scene_tree.h"
#include "scene/main/viewport.h"
#include "servers/rendering/renderer_scene_occlusion_cull.h"
#include "servers/rendering/rendering_server.h"
#include "servers/rendering/rendering_server_globals.h"

// GDScript `float` values are doubles and vectors hold real_t; the math goes through
// VariantUtilityFunctions as the script's utilities do, and the stagger roll comes from the same
// global generator, so both versions advance the same heroes by the same steps.
using VU = VariantUtilityFunctions;

static const Vector3 UP(0, 1, 0);

// Key of the script's dictionaries: the instance id as a GDScript int.
static Variant _key(const Object *p_object) {
	return (int64_t)(uint64_t)p_object->get_instance_id();
}

// The script's `hero.anim_tree`.
static AnimationMixer *_anim_tree(Object *p_hero) {
	return Object::cast_to<AnimationMixer>(p_hero->get(SNAME("anim_tree")).get_validated_object());
}

void HeroAnimLodCore::_set_camera(Camera3D *p_camera) {
	camera = p_camera;
	planes.clear();
	if (!camera) {
		camera_id = ObjectID();
		return;
	}

	camera_id = camera->get_instance_id();
	camera_transform = camera->get_global_transform();
	camera_projection = camera->get_camera_projection();
	Viewport *viewport = camera->get_viewport();
	viewport_id = viewport ? viewport->get_instance_id() : ObjectID();
	viewport_rid = viewport ? viewport->get_viewport_rid() : RID();
	const Vector<Plane> frustum = camera->get_frustum();
	for (const Plane &plane : frustum) {
		planes.push_back(plane);
	}
}

void HeroAnimLodCore::process(const Array &p_heroes, const Dictionary &p_boost_until, const Dictionary &p_held, const Dictionary &p_see_through, Object *p_local_body, Object *p_camera, double p_delta) {
	// Left over when no frame was drawn after the last call.
	skipped.clear();
	_set_camera(Object::cast_to<Camera3D>(p_camera));

	zoom = 1.0;
	if (camera && (double)camera->get_fov() > 1.0) {
		zoom = VU::tan(VU::deg_to_rad(REFERENCE_FOV) * 0.5) / VU::tan(VU::deg_to_rad(camera->get_fov()) * 0.5);
	}

	now = (int64_t)OS::get_singleton()->get_ticks_msec();
	local_body = p_local_body ? p_local_body->get_instance_id() : ObjectID();
	see_through = p_see_through;
	if (strict_view && !pre_draw_connected) {
		_connect_pre_draw(true);
	}

	// Same order as `for hero in _heroes`: the stagger rolls of new heroes come in list order.
	const Array heroes = p_heroes;
	for (int i = 0; i < heroes.size(); i++) {
		Node3D *hero = Object::cast_to<Node3D>(heroes[i].get_validated_object());
		if (hero) {
			tick_index = i;
			_tick(hero, p_delta, p_boost_until, p_held);
		}
	}

	camera = nullptr;
	if (entries.size() > (uint32_t)heroes.size()) {
		// Forgets freed heroes. Their ids never come back, so the script's lists simply keep them.
		LocalVector<ObjectID> gone;
		for (const KeyValue<ObjectID, Entry> &E : entries) {
			if (!ObjectDB::get_instance(E.key)) {
				gone.push_back(E.key);
			}
		}
		for (const ObjectID &id : gone) {
			entries.erase(id);
		}
	}
}

// HeroAnimLod._tick().
void HeroAnimLodCore::_tick(Node3D *p_hero, double p_delta, const Dictionary &p_boost_until, const Dictionary &p_held) {
	AnimationMixer *tree = _anim_tree(p_hero);
	if (!tree || !p_hero->is_inside_tree()) {
		return;
	}

	if (p_held.has(_key(p_hero))) {
		return;
	}

	const ObjectID id = p_hero->get_instance_id();
	Entry *entry = entries.getptr(id);
	if (!entry) {
		entry = &_adopt(p_hero, id);
	}

	const double waited = entry->waited + p_delta;
	if (waited < _interval(p_hero, *entry, p_boost_until)) {
		entry->waited = waited;
		if (entry->skip != SKIP_NONE) {
			skipped.push_back(id);
		}
		return;
	}

	_advance(p_hero, tree, *entry, waited);
}

// The update of HeroAnimLod._tick(): advances the tree and the skeleton by the time waited.
void HeroAnimLodCore::_advance(Node3D *p_hero, AnimationMixer *p_tree, Entry &p_entry, double p_waited) {
	p_entry.waited = 0.0;
	// Slowed time stretches the animation clock of the body.
	const double step = VU::maxf(p_waited, 0.0) * (double)p_hero->get_meta(SNAME("anim_scale"), 1.0);
	if (p_tree->is_active()) {
		p_tree->advance(step);
	}

	// The skeleton runs the aim modifiers and the ragdoll, even while the tree rests.
	Skeleton3D *skeleton = Object::cast_to<Skeleton3D>(ObjectDB::get_instance(p_entry.skeleton));
	if (skeleton) {
		skeleton->advance(step);
	}

	if (tracing) {
		trace.push_back(tick_index);
		trace.push_back(step);
	}
}

// HeroAnimLod._interval(), with the extras.
double HeroAnimLodCore::_interval(Node3D *p_hero, Entry &p_entry, const Dictionary &p_boost_until) {
	p_entry.skip = SKIP_NONE;
	if (!camera || (bool)p_hero->call(SNAME("is_ragdolling")) || now < (int64_t)p_boost_until.get(_key(p_hero), 0)) {
		p_entry.hidden_frames = 0;
		return 0.0;
	}

	if (local_body.is_valid() && local_body == p_hero->get_instance_id()) {
		p_entry.hidden_frames = 0;
		return 0.0;
	}

	const Vector3 chest = p_hero->get_global_position() + UP * (real_t)CHEST_HEIGHT;
	const double distance = camera->get_global_position().distance_to(chest);
	if (!_seen(p_hero, p_entry, chest, camera_transform.origin, true)) {
		return 1.0 / (distance <= BEHIND_RANGE ? BEHIND_NEAR_RATE : BEHIND_FAR_RATE);
	}

	const double seen = distance / zoom;
	if (seen <= NEAR_RANGE) {
		return 0.0;
	}

	return 1.0 / (seen <= MID_RANGE ? MID_RATE : FAR_RATE);
}

// HeroAnimLod._on_screen(): true when a sphere around the point touches the camera view.
bool HeroAnimLodCore::_on_screen(const Vector3 &p_point) const {
	for (const Plane &plane : planes) {
		if ((double)plane.distance_to(p_point) > VIEW_RADIUS) {
			return false;
		}
	}

	return true;
}

// True when the hero may show from [param p_eye] with the current planes. With the extras off this is
// the script's sphere test. [param p_count] is true for the schedule, which counts the frames hidden
// in a row, and false for the check before the draw, which only tests again what the schedule skipped.
bool HeroAnimLodCore::_seen(Node3D *p_hero, Entry &p_entry, const Vector3 &p_chest, const Vector3 &p_eye, bool p_count) {
	bool inside = _on_screen(p_chest);
	AABB bounds;
	bool have_bounds = false;
	if (!inside && strict_view) {
		bounds = _bounds(p_hero, p_entry);
		have_bounds = true;
		inside = _box_in_view(bounds);
	}

	if (!inside) {
		p_entry.skip = SKIP_OUTSIDE;
		if (p_count) {
			p_entry.hidden_frames = 0;
		}
		return false;
	}

	if (!wall_test || see_through.has(_key(p_hero))) {
		if (p_count) {
			p_entry.hidden_frames = 0;
		}
		return true;
	}

	if (!have_bounds) {
		bounds = _bounds(p_hero, p_entry);
	}

	const bool hidden = _hidden_by_wall(bounds, p_eye);
	if (p_count) {
		p_entry.hidden_frames = hidden ? p_entry.hidden_frames + 1 : 0;
	}

	if (hidden && p_entry.hidden_frames >= HIDDEN_FRAMES) {
		p_entry.skip = SKIP_WALL;
		return false;
	}

	return true;
}

// World bounds of everything the hero draws: every visible GeometryInstance3D under it, each with the
// box the renderer culls (its custom box, or the mesh box for the skeleton pose the renderer holds,
// plus the extra cull margin).
AABB HeroAnimLodCore::_bounds(Node3D *p_hero, const Entry &p_entry) const {
	AABB bounds;
	bool has = false;
	if (p_hero->is_visible_in_tree()) {
		_grow_bounds(p_hero, bounds, has);
	}

	if (RSG::threaded) {
		// The renderer's pose boxes live on the render thread: pad the bones instead.
		Skeleton3D *skeleton = Object::cast_to<Skeleton3D>(ObjectDB::get_instance(p_entry.skeleton));
		if (skeleton && skeleton->is_inside_tree()) {
			const Transform3D to_world = skeleton->get_global_transform();
			const Vector3 pad(BONE_PAD, BONE_PAD, BONE_PAD);
			for (int i = 0; i < skeleton->get_bone_count(); i++) {
				const Vector3 bone = to_world.xform(skeleton->get_bone_global_pose(i).origin);
				const AABB box(bone - pad, pad * 2.0);
				bounds = has ? bounds.merge(box) : box;
				has = true;
			}
		}
	}

	if (!has) {
		const real_t radius = (real_t)VIEW_RADIUS;
		const Vector3 chest = p_hero->get_global_position() + UP * (real_t)CHEST_HEIGHT;
		bounds = AABB(chest - Vector3(radius, radius, radius), Vector3(radius, radius, radius) * 2.0);
	}

	return bounds;
}

void HeroAnimLodCore::_grow_bounds(Node *p_node, AABB &r_bounds, bool &r_has) const {
	const Node3D *node_3d = Object::cast_to<Node3D>(p_node);
	if (node_3d && !node_3d->is_visible()) {
		return;
	}

	const GeometryInstance3D *geometry = Object::cast_to<GeometryInstance3D>(p_node);
	if (geometry) {
		AABB local = geometry->get_custom_aabb();
		if (!local.has_volume()) {
			const MeshInstance3D *mesh_instance = Object::cast_to<MeshInstance3D>(p_node);
			if (mesh_instance && mesh_instance->get_mesh().is_valid() && !RSG::threaded && RSG::mesh_storage) {
				const Ref<SkinReference> skin = mesh_instance->get_skin_reference();
				local = RSG::mesh_storage->mesh_get_aabb(mesh_instance->get_mesh()->get_rid(), skin.is_valid() ? skin->get_skeleton() : RID());
			} else {
				local = geometry->get_aabb();
			}
		}

		local.grow_by(geometry->get_extra_cull_margin());
		const AABB world = geometry->get_global_transform().xform(local);
		r_bounds = r_has ? r_bounds.merge(world) : world;
		r_has = true;
	}

	for (int i = 0; i < p_node->get_child_count(); i++) {
		_grow_bounds(p_node->get_child(i), r_bounds, r_has);
	}
}

// True when the box touches the camera view: the corner deepest inside each plane is not outside it.
bool HeroAnimLodCore::_box_in_view(const AABB &p_box) const {
	const Vector3 end = p_box.get_end();
	for (const Plane &plane : planes) {
		const Vector3 deepest(plane.normal.x > 0 ? p_box.position.x : end.x, plane.normal.y > 0 ? p_box.position.y : end.y, plane.normal.z > 0 ? p_box.position.z : end.z);
		if (plane.distance_to(deepest) > 0) {
			return false;
		}
	}

	return true;
}

// True when the occluders surely hide the bounds from [param p_eye] on the frame about to be drawn,
// judged from the occlusion buffer of the last drawn frame (see the class comment).
bool HeroAnimLodCore::_hidden_by_wall(const AABB &p_bounds, const Vector3 &p_eye) const {
	if (RSG::threaded) {
		return false;
	}

	RendererSceneOcclusionCull *occlusion = RendererSceneOcclusionCull::get_singleton();
	const RendererSceneOcclusionCull::HZBuffer *buffer = occlusion ? occlusion->buffer_get_ptr(viewport_rid) : nullptr;
	if (!buffer || buffer->is_empty() || !buffer->update_camera_set || buffer->update_camera_orthogonal) {
		return false;
	}

	// Only the buffer of the frame just drawn.
	if (buffer->get_occlusion_frame() + 1 != Engine::get_singleton()->get_frames_drawn()) {
		return false;
	}

	const Size2i size = buffer->get_occlusion_buffer_size();
	const Projection &projection = buffer->update_camera_projection;
	if (size.x <= 0 || size.y <= 0 || projection.columns[0][0] == 0 || projection.columns[1][1] == 0) {
		return false;
	}

	const Vector3 last_eye = buffer->update_camera_transform.origin;
	const real_t moved = last_eye.distance_to(p_eye);
	real_t farthest = 0;
	for (int i = 0; i < 8; i++) {
		farthest = MAX(farthest, last_eye.distance_to(p_bounds.get_endpoint(i)));
	}

	// One buffer pixel at the far side of the bounds.
	const real_t tan_x = 1.0f / Math::abs(projection.columns[0][0]);
	const real_t tan_y = 1.0f / Math::abs(projection.columns[1][1]);
	const real_t pixel = farthest * 2.0f * MAX(tan_x / size.x, tan_y / size.y);

	real_t margin = JITTER_PIXELS * pixel;
	if (moved > 0) {
		// An occluder at distance s turns at most moved / (s - moved) radians as seen from the eye, the
		// hero at most moved / (d - moved); in meters at the hero's far side that is the margin below.
		float nearest = FLT_MAX;
		if (!buffer->get_nearest_occluder_at_update(p_bounds.grow(MAX_MARGIN), nearest)) {
			return false;
		}
		if ((real_t)nearest <= moved || farthest <= moved) {
			return false;
		}
		margin += farthest * (moved / ((real_t)nearest - moved) + moved / (farthest - moved));
	}

	if (margin > MAX_MARGIN) {
		return false;
	}

	return buffer->is_aabb_hidden_at_update(p_bounds.grow(margin));
}

// Right before the draw: when the camera changed after the schedule ran, heroes skipped as unseen are
// tested again with the final camera, and the ones that may show are caught up at once.
void HeroAnimLodCore::_on_pre_draw() {
	if (skipped.is_empty()) {
		return;
	}

	Viewport *viewport = Object::cast_to<Viewport>(ObjectDB::get_instance(viewport_id));
	Camera3D *final_camera = viewport ? viewport->get_camera_3d() : nullptr;
	if (!final_camera || (final_camera->get_instance_id() == camera_id && final_camera->get_global_transform() == camera_transform && final_camera->get_camera_projection() == camera_projection)) {
		skipped.clear();
		return;
	}

	_set_camera(final_camera);
	bool caught_up = false;
	for (const ObjectID &id : skipped) {
		Node3D *hero = Object::cast_to<Node3D>(ObjectDB::get_instance(id));
		Entry *entry = entries.getptr(id);
		if (!hero || !entry || !hero->is_inside_tree() || entry->skip == SKIP_NONE) {
			continue;
		}

		AnimationMixer *tree = _anim_tree(hero);
		if (!tree) {
			continue;
		}

		const Vector3 chest = hero->get_global_position() + UP * (real_t)CHEST_HEIGHT;
		if (!_seen(hero, *entry, chest, camera_transform.origin, false)) {
			continue;
		}

		_advance(hero, tree, *entry, entry->waited);
		entry->skip = SKIP_NONE;
		// The skeleton would apply the new pose on the next frame: apply it for this draw.
		Skeleton3D *skeleton = Object::cast_to<Skeleton3D>(ObjectDB::get_instance(entry->skeleton));
		if (skeleton && skeleton->is_inside_tree()) {
			skeleton->notification(Skeleton3D::NOTIFICATION_UPDATE_SKELETON);
		}
		caught_up = true;
	}

	skipped.clear();
	camera = nullptr;
	if (caught_up) {
		// Bone attachments moved with the new pose: send their transforms before the draw.
		SceneTree *tree = SceneTree::get_singleton();
		if (tree) {
			tree->flush_transform_notifications();
		}
	}
}

void HeroAnimLodCore::_connect_pre_draw(bool p_connect) {
	RenderingServer *rs = RenderingServer::get_singleton();
	if (!rs) {
		pre_draw_connected = false;
		return;
	}

	const Callable callback = callable_mp(this, &HeroAnimLodCore::_on_pre_draw);
	if (p_connect && !rs->is_connected(SNAME("frame_pre_draw"), callback)) {
		rs->connect(SNAME("frame_pre_draw"), callback);
	} else if (!p_connect && rs->is_connected(SNAME("frame_pre_draw"), callback)) {
		rs->disconnect(SNAME("frame_pre_draw"), callback);
	}
	pre_draw_connected = p_connect;
}

// HeroAnimLod._adopt(): takes over the animation clock. The hero starts after a small random wait.
HeroAnimLodCore::Entry &HeroAnimLodCore::_adopt(Node3D *p_hero, ObjectID p_id) {
	Entry &entry = entries[p_id];
	AnimationMixer *tree = _anim_tree(p_hero);
	if (tree) {
		tree->set_callback_mode_process(AnimationMixer::ANIMATION_CALLBACK_MODE_PROCESS_MANUAL);
	}

	Skeleton3D *skeleton = Object::cast_to<Skeleton3D>(p_hero->call(SNAME("rig_skeleton")).get_validated_object());
	if (skeleton) {
		skeleton->set_modifier_callback_mode_process(Skeleton3D::MODIFIER_CALLBACK_MODE_PROCESS_MANUAL);
		entry.skeleton = skeleton->get_instance_id();
	}

	entry.waited = -VU::randf() * STAGGER;
	return entry;
}

// HeroAnimLod._exit_tree(): gives every hero back the engine animation clock.
void HeroAnimLodCore::release_all(const Array &p_heroes) {
	for (int i = 0; i < p_heroes.size(); i++) {
		Node3D *hero = Object::cast_to<Node3D>(p_heroes[i].get_validated_object());
		if (!hero) {
			continue;
		}

		AnimationMixer *tree = _anim_tree(hero);
		if (tree) {
			tree->set_callback_mode_process(AnimationMixer::ANIMATION_CALLBACK_MODE_PROCESS_IDLE);
		}

		const Entry *entry = entries.getptr(hero->get_instance_id());
		Skeleton3D *skeleton = entry ? Object::cast_to<Skeleton3D>(ObjectDB::get_instance(entry->skeleton)) : nullptr;
		if (skeleton) {
			skeleton->set_modifier_callback_mode_process(Skeleton3D::MODIFIER_CALLBACK_MODE_PROCESS_IDLE);
		}
	}

	entries.clear();
	skipped.clear();
	see_through = Dictionary();
	_connect_pre_draw(false);
}

void HeroAnimLodCore::set_wall_test(bool p_enabled) {
	wall_test = p_enabled;
}

void HeroAnimLodCore::set_strict_view(bool p_enabled) {
	strict_view = p_enabled;
	if (!strict_view && pre_draw_connected) {
		_connect_pre_draw(false);
	}
}

PackedFloat64Array HeroAnimLodCore::take_trace() {
	PackedFloat64Array taken = trace;
	trace.clear();
	return taken;
}

HeroAnimLodCore::~HeroAnimLodCore() {
	// Object's destructor drops the frame_pre_draw connection.
}

void HeroAnimLodCore::_bind_methods() {
	ClassDB::bind_method(D_METHOD("process", "heroes", "boost_until", "held", "see_through", "local_body", "camera", "delta"), &HeroAnimLodCore::process);
	ClassDB::bind_method(D_METHOD("release_all", "heroes"), &HeroAnimLodCore::release_all);
	ClassDB::bind_method(D_METHOD("set_wall_test", "enabled"), &HeroAnimLodCore::set_wall_test);
	ClassDB::bind_method(D_METHOD("is_wall_test"), &HeroAnimLodCore::is_wall_test);
	ClassDB::bind_method(D_METHOD("set_strict_view", "enabled"), &HeroAnimLodCore::set_strict_view);
	ClassDB::bind_method(D_METHOD("is_strict_view"), &HeroAnimLodCore::is_strict_view);
	ClassDB::bind_method(D_METHOD("set_tracing", "enabled"), &HeroAnimLodCore::set_tracing);
	ClassDB::bind_method(D_METHOD("is_tracing"), &HeroAnimLodCore::is_tracing);
	ClassDB::bind_method(D_METHOD("take_trace"), &HeroAnimLodCore::take_trace);

	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "wall_test"), "set_wall_test", "is_wall_test");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "strict_view"), "set_strict_view", "is_strict_view");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "tracing"), "set_tracing", "is_tracing");
}
