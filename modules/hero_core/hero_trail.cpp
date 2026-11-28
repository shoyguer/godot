/**************************************************************************/
/*  hero_trail.cpp                                                        */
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

#include "hero_trail.h"

#include "hero_trail_ribbon.h"
#include "hero_trail_spin_strands.h"
#include "hero_trail_swoosh.h"

#include "core/config/engine.h"
#include "core/object/class_db.h"
#include "core/os/os.h"
#include "core/variant/variant_utility.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/main/viewport.h"

using VU = VariantUtilityFunctions;

void HeroTrailCore::setup(Object *p_node) {
	MeshInstance3D *node = Object::cast_to<MeshInstance3D>(p_node);
	ERR_FAIL_NULL_MSG(node, "HeroTrailCore needs the trail's MeshInstance3D.");
	node_id = node->get_instance_id();
	if (mesh.is_null()) {
		mesh.instantiate();
	}

	// The scripts' _ready(): top level at the origin, so the samples are world points.
	node->set_as_top_level(true);
	if (node->is_inside_tree()) {
		node->set_global_transform(Transform3D());
	} else {
		node->set_transform(Transform3D());
	}
	node->set_mesh(mesh);
}

void HeroTrailCore::configure(const Dictionary &p_settings) {
	if (p_settings.has("mode")) {
		mode = String(p_settings["mode"]) == "strokes" ? MODE_STROKES : MODE_FOLLOW;
	}
	if (p_settings.has("clock")) {
		const String kind = p_settings["clock"];
		clock_mode = kind == "delta" ? CLOCK_DELTA : (kind == "wall_usec" ? CLOCK_WALL_USEC : CLOCK_WALL_MSEC);
	}
	if (p_settings.has("time_precision")) {
		double_times = String(p_settings["time_precision"]) == "double";
	}
	if (p_settings.has("life")) {
		life = p_settings["life"];
	}
	if (p_settings.has("min_distance")) {
		min_distance = p_settings["min_distance"];
	}
	if (p_settings.has("min_distance_squared")) {
		min_distance_squared = p_settings["min_distance_squared"];
	}
	if (p_settings.has("near_rule")) {
		near_refresh = String(p_settings["near_rule"]) != "skip";
	}
	if (p_settings.has("jump_limit")) {
		jump_limit = p_settings["jump_limit"];
	}
	if (p_settings.has("max_points")) {
		max_points = MAX(1, (int)p_settings["max_points"]);
	}
	if (p_settings.has("turn_limit")) {
		turn_limit = p_settings["turn_limit"];
	}
	if (p_settings.has("turn_span")) {
		turn_span = p_settings["turn_span"];
	}
	if (p_settings.has("prune")) {
		prune_mode = String(p_settings["prune"]) == "keep_past" ? PRUNE_KEEP_PAST : PRUNE_KEEP;
	}
	if (p_settings.has("keep_following")) {
		keep_following = p_settings["keep_following"];
	}
	if (p_settings.has("keep_released")) {
		keep_released = p_settings["keep_released"];
	}
	if (p_settings.has("end")) {
		const String kind = p_settings["end"];
		end_mode = kind == "fade" ? END_FADE : (kind == "never" ? END_NEVER : END_SPENT);
	}
	if (p_settings.has("fade_time")) {
		fade_time = p_settings["fade_time"];
	}
	if (p_settings.has("release_sample")) {
		release_sample = p_settings["release_sample"];
	}
	if (p_settings.has("release_needs_tree")) {
		release_needs_tree = p_settings["release_needs_tree"];
	}
	if (p_settings.has("frees_node")) {
		frees_node = p_settings["frees_node"];
	}
	if (p_settings.has("hide_when_empty")) {
		hide_when_empty = p_settings["hide_when_empty"];
	}
	if (p_settings.has("eye_fallback")) {
		eye_fallback = p_settings["eye_fallback"];
	}
	if (p_settings.has("strands")) {
		_configure_strands(p_settings["strands"]);
	}

	if (p_settings.has("shape")) {
		const String kind = p_settings["shape"];
		HeroTrailShape *made = nullptr;
		if (kind == "ribbon") {
			made = memnew(HeroTrailRibbon);
		} else if (kind == "swoosh") {
			made = memnew(HeroTrailSwoosh);
		} else if (kind == "spin_strands") {
			made = memnew(HeroTrailSpinStrands);
		}
		ERR_FAIL_NULL_MSG(made, vformat("HeroTrailCore has no shape named \"%s\".", kind));
		if (shape) {
			memdelete(shape);
		}
		shape = made;
	}

	if (shape) {
		shape->configure(p_settings);
	}
}

void HeroTrailCore::set_value(const StringName &p_name, const Variant &p_value) {
	if (p_name == SNAME("tint")) {
		tint = p_value;
	} else if (p_name == SNAME("size")) {
		size = p_value;
	} else if (p_name == SNAME("linger")) {
		linger = p_value;
	} else {
		ERR_FAIL_MSG(vformat("HeroTrailCore has no value named \"%s\".", p_name));
	}
}

Variant HeroTrailCore::get_value(const StringName &p_name) const {
	if (p_name == SNAME("tint")) {
		return tint;
	} else if (p_name == SNAME("size")) {
		return size;
	} else if (p_name == SNAME("linger")) {
		return linger;
	} else if (p_name == SNAME("fade")) {
		return fade;
	} else if (p_name == SNAME("clock")) {
		return clock;
	}
	ERR_FAIL_V_MSG(Variant(), vformat("HeroTrailCore has no value named \"%s\".", p_name));
}

MeshInstance3D *HeroTrailCore::_node() const {
	return Object::cast_to<MeshInstance3D>(ObjectDB::get_instance(node_id));
}

// The trail clock as the scripts read it: Time.get_ticks_msec() * 0.001, Time.get_ticks_usec() *
// 0.000001, or the sum of the deltas.
double HeroTrailCore::_now() const {
	switch (clock_mode) {
		case CLOCK_WALL_MSEC: {
			const int64_t msec = clock_override_usec >= 0 ? clock_override_usec / 1000 : (int64_t)OS::get_singleton()->get_ticks_msec();
			return (double)msec * 0.001;
		}
		case CLOCK_WALL_USEC: {
			const int64_t usec = clock_override_usec >= 0 ? clock_override_usec : (int64_t)OS::get_singleton()->get_ticks_usec();
			return (double)usec * 0.000001;
		}
		case CLOCK_DELTA:
			break;
	}
	return clock;
}

// A time as the script stored it.
double HeroTrailCore::_keep_time(double p_time) const {
	return double_times ? p_time : (double)(float)p_time;
}

Node3D *HeroTrailCore::_target() const {
	return Object::cast_to<Node3D>(ObjectDB::get_instance(target_id));
}

HeroTrailStroke &HeroTrailCore::_follow_stroke() {
	if (strokes.is_empty()) {
		strokes.push_back(HeroTrailStroke());
	}
	return strokes[0];
}

void HeroTrailCore::follow(Object *p_target) {
	Node3D *target = Object::cast_to<Node3D>(p_target);
	ERR_FAIL_NULL_MSG(target, "HeroTrailCore follows a Node3D.");
	target_id = target->get_instance_id();
	use_tips = false;
	tip_ids.clear();
	extra_count = 0;
	_sample_follow();
}

void HeroTrailCore::follow_tips(Object *p_root, const TypedArray<Node3D> &p_tips) {
	Node3D *root = Object::cast_to<Node3D>(p_root);
	ERR_FAIL_NULL_MSG(root, "HeroTrailCore follows a Node3D.");
	target_id = root->get_instance_id();
	use_tips = true;
	tip_ids.clear();
	for (int i = 0; i < p_tips.size(); i++) {
		const Object *tip = p_tips[i].get_validated_object();
		tip_ids.push_back(tip ? tip->get_instance_id() : ObjectID());
	}
	// Without tips, one strand follows the root.
	extra_count = CLAMP((int)tip_ids.size(), 1, HeroTrailSample::MAX_EXTRA);
}

void HeroTrailCore::release() {
	if (released) {
		return;
	}

	released = true;
	Node3D *target = _target();
	if (release_sample && target && (!release_needs_tree || target->is_inside_tree())) {
		_sample_follow();
	}

	target_id = ObjectID();
	emit_signal(SNAME("released"));
}

// Adds a sample of the target, or refreshes or skips it when the target barely moved, and counts the
// meters. With tips, each tip's offset from the root rides along, and the first tip is tested.
void HeroTrailCore::_sample_follow() {
	Node3D *target = _target();
	ERR_FAIL_NULL(target);
	const double now = _now();
	HeroTrailStroke &stroke = _follow_stroke();

	HeroTrailSample sample;
	sample.point = target->get_global_position();
	Vector3 test = sample.point;
	if (use_tips) {
		for (int k = 0; k < extra_count; k++) {
			const Node3D *tip = k < (int)tip_ids.size() ? Object::cast_to<Node3D>(ObjectDB::get_instance(tip_ids[k])) : nullptr;
			const Vector3 spot = tip ? tip->get_global_position() : sample.point;
			if (k == 0) {
				test = spot;
			}
			sample.extra[k] = spot - sample.point;
		}
	}

	const uint32_t count = stroke.samples.size();
	if (count > 0) {
		HeroTrailSample &last = stroke.samples[count - 1];
		const Vector3 before = use_tips ? last.point + last.extra[0] : last.point;
		bool near = false;
		double step = 0.0;
		if (min_distance_squared > 0.0) {
			near = (double)test.distance_squared_to(before) < min_distance_squared;
		} else {
			step = test.distance_to(before);
			near = step < min_distance;
		}

		if (near) {
			if (near_refresh) {
				last.time = _keep_time(now);
			}
			return;
		}

		if (min_distance_squared <= 0.0) {
			// A jump such as a rewind starts a new trail. The meters keep counting.
			if (jump_limit > 0.0 && step > jump_limit) {
				stroke.samples.clear();
			} else {
				flown += step;
			}
		}
	}

	sample.time = _keep_time(now);
	sample.metres = (float)flown;
	_push(stroke, sample);
}

void HeroTrailCore::_push(HeroTrailStroke &p_stroke, const HeroTrailSample &p_sample) {
	p_stroke.samples.push_back(p_sample);
	while ((int)p_stroke.samples.size() > max_points) {
		p_stroke.samples.remove_at(0);
	}
}

void HeroTrailCore::add(const Vector3 &p_point, const PackedVector3Array &p_extra) {
	const double now = _now();
	if (open >= 0 && !strokes[open].samples.is_empty()) {
		const LocalVector<HeroTrailSample> &samples = strokes[open].samples;
		if ((double)samples[samples.size() - 1].point.distance_to(p_point) < min_distance) {
			return;
		}
	}

	if (open >= 0 && _turns_back(strokes[open], p_point)) {
		open = -1;
	}

	if (open < 0) {
		strokes.push_back(HeroTrailStroke());
		open = strokes.size() - 1;
	}

	HeroTrailSample sample;
	sample.point = p_point;
	const int extras = MIN((int)p_extra.size(), HeroTrailSample::MAX_EXTRA);
	for (int k = 0; k < extras; k++) {
		sample.extra[k] = p_extra[k];
	}
	extra_count = MAX(extra_count, extras);
	sample.time = _keep_time(now);
	_push(strokes[open], sample);
	_rebuild_strokes();
}

// True when [param p_point] turns back sharply from the path of [param p_stroke], measured against the
// path over the last turn_span meters.
bool HeroTrailCore::_turns_back(const HeroTrailStroke &p_stroke, const Vector3 &p_point) const {
	if (turn_limit <= 0.0) {
		return false;
	}

	const int count = p_stroke.samples.size();
	if (count < 2) {
		return false;
	}

	const Vector3 head = p_stroke.samples[count - 1].point;
	int back = count - 2;
	while (back > 0 && (double)head.distance_to(p_stroke.samples[back].point) < turn_span) {
		back -= 1;
	}

	const Vector3 before = head - p_stroke.samples[back].point;
	const Vector3 now_dir = p_point - head;
	if ((double)before.length_squared() < 0.000001 || (double)now_dir.length_squared() < 0.000001) {
		return false;
	}

	return VU::rad_to_deg(before.angle_to(now_dir)) > turn_limit;
}

void HeroTrailCore::cut() {
	open = -1;
}

void HeroTrailCore::clear() {
	strokes.clear();
	open = -1;
	if (mesh.is_valid()) {
		mesh->clear_surfaces();
	}

	if (mode == MODE_STROKES) {
		MeshInstance3D *node = _node();
		if (node) {
			node->set_visible(false);
			node->set_process(false);
		}
	}
}

void HeroTrailCore::_prune(HeroTrailStroke &p_stroke, double p_now, bool p_keep_past) {
	LocalVector<HeroTrailSample> &samples = p_stroke.samples;
	if (!p_keep_past) {
		const int keep = released ? keep_released : keep_following;
		while ((int)samples.size() > keep && p_now - samples[0].time > life) {
			samples.remove_at(0);
		}
		return;
	}

	// The newest sample past the life stays as the tail, which the shape may cut to the life.
	while (samples.size() > 1 && p_now - samples[1].time > life) {
		samples.remove_at(0);
	}
	if (released && samples.size() == 1 && p_now - samples[0].time > life) {
		samples.remove_at(0);
	}
}

void HeroTrailCore::_build(const HeroTrailFrame &p_frame_base, double p_clock) {
	MeshInstance3D *node = _node();
	if (!node || !shape) {
		return;
	}

	HeroTrailFrame frame = p_frame_base;
	frame.extra_count = extra_count;
	frame.clock = p_clock;
	frame.life = life;
	frame.fade = fade;
	frame.tint = tint;
	frame.size = size;
	frame.eye = eye_fallback;
	Viewport *viewport = node->get_viewport();
	Camera3D *camera = viewport ? viewport->get_camera_3d() : nullptr;
	if (camera) {
		frame.has_camera = true;
		frame.eye = camera->get_global_position();
		frame.right = camera->get_global_basis().get_column(0);
	}

	shape->build(frame, mesh.ptr());
}

void HeroTrailCore::_rebuild() {
	mesh->clear_surfaces();
	const int count = strokes.is_empty() ? 0 : strokes[0].samples.size();
	if (hide_when_empty) {
		MeshInstance3D *node = _node();
		if (node) {
			node->set_visible(count >= 2);
		}
	}
	if (count < 2) {
		return;
	}

	HeroTrailFrame frame;
	frame.strokes.push_back(&strokes[0]);
	_build(frame, _now());
}

// Strokes mode: ages every stroke, drops the empty closed ones, and draws the rest, newest first.
void HeroTrailCore::_rebuild_strokes() {
	drawn_frame = Engine::get_singleton()->get_process_frames();
	const double now = _now();
	mesh->clear_surfaces();
	for (int i = (int)strokes.size() - 1; i >= 0; i--) {
		_prune(strokes[i], now, true);
		if (strokes[i].samples.size() < 2 && i != open) {
			strokes.remove_at(i);
			if (open > i) {
				open -= 1;
			}
		}
	}

	HeroTrailFrame frame;
	for (int i = (int)strokes.size() - 1; i >= 0; i--) {
		if (strokes[i].samples.size() >= 2) {
			frame.strokes.push_back(&strokes[i]);
		}
	}

	if (!frame.strokes.is_empty()) {
		_build(frame, now);
	}

	MeshInstance3D *node = _node();
	if (node) {
		node->set_visible(!frame.strokes.is_empty());
		node->set_process(!strokes.is_empty());
	}
}

bool HeroTrailCore::process(double p_delta) {
	MeshInstance3D *node = _node();
	ERR_FAIL_NULL_V(node, false);
	if (mode == MODE_STROKES) {
		if (drawn_frame != Engine::get_singleton()->get_process_frames()) {
			_rebuild_strokes();
		}
		return false;
	}

	if (clock_mode == CLOCK_DELTA) {
		clock += p_delta;
	}

	if (!released) {
		Node3D *target = _target();
		if (target && target->is_inside_tree()) {
			_sample_follow();
		} else {
			release();
		}
	}

	if (end_mode == END_FADE && released) {
		fade -= p_delta / VU::maxf(fade_time, 0.01);
		if (fade <= 0.0) {
			if (frees_node) {
				node->queue_free();
			}
			return true;
		}
	}

	_prune(_follow_stroke(), _now(), prune_mode == PRUNE_KEEP_PAST);
	if (end_mode == END_SPENT && released) {
		linger -= p_delta;
		if (strokes[0].samples.size() < 2 && linger <= 0.0) {
			if (frees_node) {
				node->queue_free();
			}
			return true;
		}
	}

	_rebuild();
	return false;
}

void HeroTrailCore::build_bands(const Ref<ImmediateMesh> &p_mesh, const Array &p_rows, const PackedFloat64Array &p_times, const PackedFloat32Array &p_along, double p_life, double p_now, const Color &p_color, const Ref<Material> &p_material) {
	ERR_FAIL_COND(p_mesh.is_null());
	const int count = p_times.size();
	const bool has_along = p_along.size() >= count;
	for (int band = 0; band + 1 < p_rows.size(); band++) {
		const PackedVector3Array near = p_rows[band];
		const PackedVector3Array far = p_rows[band + 1];
		ERR_FAIL_COND(near.size() < count || far.size() < count);
		const real_t near_v = (real_t)band;
		const real_t far_v = (real_t)((double)band + 1.0);
		p_mesh->surface_begin(Mesh::PRIMITIVE_TRIANGLE_STRIP, p_material);
		// Every vertex wears the same color, and the mesh keeps the color set last, so one set before the
		// first vertex fills the same colors.
		p_mesh->surface_set_color(p_color);
		for (int k = count - 1; k >= 0; k--) {
			const double age = VU::clampf((p_now - p_times[k]) / p_life, 0.0, 1.0);
			if (has_along) {
				p_mesh->surface_set_uv2(Vector2(p_along[k], 0.0));
			}
			p_mesh->surface_set_uv(Vector2((real_t)age, near_v));
			p_mesh->surface_add_vertex(near[k]);
			p_mesh->surface_set_uv(Vector2((real_t)age, far_v));
			p_mesh->surface_add_vertex(far[k]);
		}
		p_mesh->surface_end();
	}
}

int HeroTrailCore::get_sample_count() const {
	int count = 0;
	for (const HeroTrailStroke &stroke : strokes) {
		count += stroke.samples.size();
	}
	return count;
}

HeroTrailCore::~HeroTrailCore() {
	if (shape) {
		memdelete(shape);
	}
}

void HeroTrailCore::_bind_methods() {
	ClassDB::bind_method(D_METHOD("setup", "node"), &HeroTrailCore::setup);
	ClassDB::bind_method(D_METHOD("configure", "settings"), &HeroTrailCore::configure);
	ClassDB::bind_method(D_METHOD("set_value", "name", "value"), &HeroTrailCore::set_value);
	ClassDB::bind_method(D_METHOD("get_value", "name"), &HeroTrailCore::get_value);
	ClassDB::bind_method(D_METHOD("follow", "target"), &HeroTrailCore::follow);
	ClassDB::bind_method(D_METHOD("follow_tips", "root", "tips"), &HeroTrailCore::follow_tips);
	ClassDB::bind_method(D_METHOD("release"), &HeroTrailCore::release);
	ClassDB::bind_method(D_METHOD("is_released"), &HeroTrailCore::is_released);
	ClassDB::bind_method(D_METHOD("add", "point", "extra"), &HeroTrailCore::add);
	ClassDB::bind_method(D_METHOD("cut"), &HeroTrailCore::cut);
	ClassDB::bind_method(D_METHOD("clear"), &HeroTrailCore::clear);
	ClassDB::bind_method(D_METHOD("process", "delta"), &HeroTrailCore::process);
	ClassDB::bind_method(D_METHOD("build_bands", "mesh", "rows", "times", "along", "life", "now", "color", "material"), &HeroTrailCore::build_bands);
	ClassDB::bind_method(D_METHOD("build_tube", "mesh", "rings", "sides", "cap_rings", "head_round", "tail_round", "min_radius", "head_dir", "head_fixed"), &HeroTrailCore::build_tube);
	ClassDB::bind_method(D_METHOD("build_flat_strip", "mesh", "points", "ages", "marks", "life", "width", "nose", "crown", "end_width", "width_gain"), &HeroTrailCore::build_flat_strip);
	ClassDB::bind_method(D_METHOD("build_strands", "points", "ages", "eye", "spread_bias"), &HeroTrailCore::build_strands);
	ClassDB::bind_method(D_METHOD("get_sample_count"), &HeroTrailCore::get_sample_count);
	ClassDB::bind_method(D_METHOD("get_mesh"), &HeroTrailCore::get_mesh);
	ClassDB::bind_method(D_METHOD("set_clock_override_usec", "usec"), &HeroTrailCore::set_clock_override_usec);

	ADD_SIGNAL(MethodInfo("released"));
}
