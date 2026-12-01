/**************************************************************************/
/*  hero_ledge_core.cpp                                                   */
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

#include "hero_ledge_core.h"

#include "core/object/class_db.h"
#include "core/variant/variant_utility.h"
#include "scene/3d/physics/character_body_3d.h"
#include "scene/resources/3d/capsule_shape_3d.h"
#include "scene/resources/3d/world_3d.h"

// GDScript `float` values are doubles and vectors hold real_t: a vector component read in a script is a
// double, so component arithmetic runs in double here too, and each vector-scalar product is its own
// step, as in the script.
using VU = VariantUtilityFunctions;

static const Vector3 UP(0, 1, 0);
static const Vector3 DOWN(0, -1, 0);

static double _const_of(const Ref<Script> &p_script, const StringName &p_name, double p_default) {
	if (p_script.is_null()) {
		return p_default;
	}
	bool valid = false;
	const Variant value = p_script->get(p_name, &valid);
	return valid ? (double)value : p_default;
}

static Vector<double> _list_of(const Ref<Script> &p_script, const StringName &p_name) {
	Vector<double> out;
	if (p_script.is_null()) {
		return out;
	}
	bool valid = false;
	const Array list = p_script->get(p_name, &valid);
	for (int i = 0; i < list.size(); i++) {
		out.push_back(list[i]);
	}
	return out;
}

void HeroLedgeCore::setup(Object *p_ledge, const Dictionary &p_classes) {
	ERR_FAIL_NULL_MSG(p_ledge, "HeroLedgeCore needs the LedgeClimb.");
	ledge_id = p_ledge->get_instance_id();
	ledge_script = p_classes.get("LedgeClimb", Variant());
	character_script = p_classes.get("Character", Variant());
	hero_script = p_classes.get("Hero", Variant());
	status_script = p_classes.get("StatusContainer", Variant());
	ledge_gd = hero_gdscript(ledge_script);
	character_gd = hero_gdscript(character_script);
	hero_gd = hero_gdscript(hero_script);
	status_gd = hero_gdscript(status_script);
	step_height_default = p_classes.get("step_height", step_height_default);

	const Ref<Script> &l = ledge_script;
	wall_face_y = _const_of(l, "WALL_FACE_Y", wall_face_y);
	push_dot = _const_of(l, "PUSH_DOT", push_dot);
	wall_probes = _list_of(l, "WALL_PROBES");
	ground_min_extra = _const_of(l, "GROUND_MIN_EXTRA", ground_min_extra);
	walk_rise_min = _const_of(l, "WALK_RISE_MIN", walk_rise_min);
	near_floor = _const_of(l, "NEAR_FLOOR", near_floor);
	land_lift = _const_of(l, "LAND_LIFT", land_lift);
	jump_clearance = _const_of(l, "JUMP_CLEARANCE", jump_clearance);
	lip_in = _const_of(l, "LIP_IN", lip_in);
	crest_step = _const_of(l, "CREST_STEP", crest_step);
	crest_up = _const_of(l, "CREST_UP", crest_up);
	drop_max = _const_of(l, "DROP_MAX", drop_max);
	land_tries = _list_of(l, "LAND_TRIES");
	momentum_fade = _const_of(l, "MOMENTUM_FADE", momentum_fade);
	stand_height = _const_of(character_script, "STAND_HEIGHT", stand_height);
	body_radius = _const_of(character_script, "BODY_RADIUS", body_radius);
}

Object *HeroLedgeCore::_ledge() const {
	return ObjectDB::get_instance(ledge_id);
}

bool HeroLedgeCore::_is_character(const Object *p_object) const {
	return hero_is_script(p_object, character_script);
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Character reads

// Character.ledge_style(): body.data.ledge, or null without a hero or its data.
Object *HeroLedgeCore::_ledge_style(CharacterBody3D *p_character) {
	if (!o_ledge_style.is_base(p_character, character_gd)) {
		return p_character->call(o_ledge_style.get_method()).get_validated_object();
	}
	Object *hero = f_body.read_object(p_character);
	Object *data = hero ? f_data.read_object(hero) : nullptr;
	return data ? f_data_ledge.read_object(data) : nullptr;
}

bool HeroLedgeCore::_is_held_still(CharacterBody3D *p_character) {
	if (!o_is_held_still.is_base(p_character, character_gd)) {
		return p_character->call(o_is_held_still.get_method());
	}
	// is_frozen() or is_stunned(), each status_container and its answer.
	bool frozen;
	if (o_is_frozen.is_base(p_character, character_gd)) {
		Object *status = f_status_container.read_object(p_character);
		frozen = status && (o_sc_is_frozen.is_base(status, status_gd) ? (bool)f_frozen.read(status) : (bool)status->call(o_sc_is_frozen.get_method()));
	} else {
		frozen = p_character->call(o_is_frozen.get_method());
	}
	if (frozen) {
		return true;
	}
	if (!o_is_stunned.is_base(p_character, character_gd)) {
		return p_character->call(o_is_stunned.get_method());
	}
	Object *status = f_status_container.read_object(p_character);
	return status && (o_sc_is_stunned.is_base(status, status_gd) ? (bool)f_stunned.read(status) : (bool)status->call(o_sc_is_stunned.get_method()));
}

// Character.is_puppeted(): marionette != null and marionette.puppeteer_peer != 0.
bool HeroLedgeCore::_is_puppeted(CharacterBody3D *p_character) {
	if (!o_is_puppeted.is_base(p_character, character_gd)) {
		return p_character->call(o_is_puppeted.get_method());
	}
	Object *marionette = f_marionette.read_object(p_character);
	return marionette && (int64_t)f_puppeteer_peer.read(marionette) != 0;
}

// Character.is_mobility_locked(): is_rooted or is_snared().
bool HeroLedgeCore::_is_mobility_locked(CharacterBody3D *p_character) {
	if (!o_is_mobility_locked.is_base(p_character, character_gd)) {
		return p_character->call(o_is_mobility_locked.get_method());
	}
	if ((bool)f_is_rooted.read(p_character)) {
		return true;
	}
	if (!o_is_snared.is_base(p_character, character_gd)) {
		return p_character->call(o_is_snared.get_method());
	}
	return (double)f_snare_left.read(p_character) > 0.0;
}

// Character.is_launch_locked(): _launch and _launch.is_locked().
bool HeroLedgeCore::_is_launch_locked(CharacterBody3D *p_character) {
	if (!o_is_launch_locked.is_base(p_character, character_gd)) {
		return p_character->call(o_is_launch_locked.get_method());
	}
	Object *launch = f_launch.read_object(p_character);
	return launch && (bool)launch->call(SNAME("is_locked"));
}

// Character.is_mounting_step(): _steps != null and _steps.is_mounting().
bool HeroLedgeCore::_is_mounting_step(CharacterBody3D *p_character) {
	if (!o_is_mounting_step.is_base(p_character, character_gd)) {
		return p_character->call(o_is_mounting_step.get_method());
	}
	Object *steps = f_steps.read_object(p_character);
	return steps && (bool)steps->call(SNAME("is_mounting"));
}

// Character.ledge_wish(): the flat world direction the hero pushes toward, steered by the skills.
Vector3 HeroLedgeCore::_ledge_wish(CharacterBody3D *p_character) {
	if (!o_ledge_wish.is_base(p_character, character_gd)) {
		return p_character->call(o_ledge_wish.get_method());
	}
	Object *move = f_move_component.read_object(p_character);
	const Vector2 input = move ? (Vector2)move->call(SNAME("get_movement_direction")) : Vector2();
	Vector3 wish;
	if ((double)input.length_squared() >= 0.04) {
		const Basis basis = p_character->get_global_basis();
		const Vector3 forward = -basis.get_column(2);
		const Vector3 right = basis.get_column(0);
		wish = forward * input.y + right * input.x;
		wish.y = 0.0;
		wish = wish.normalized();
	}
	Object *loadout = f_skill_loadout.read_object(p_character);
	if (loadout) {
		wish = loadout->call(SNAME("steer_ledge"), wish);
	}
	return wish;
}

double HeroLedgeCore::_hero_scale(CharacterBody3D *p_character) {
	if (!o_hero_scale.is_base(p_character, character_gd)) {
		return p_character->call(o_hero_scale.get_method());
	}
	return f_body_scale.read(p_character);
}

// Character.body_radius(): _capsule.radius if _capsule else BODY_RADIUS.
double HeroLedgeCore::_body_radius(CharacterBody3D *p_character) {
	if (!o_body_radius.is_base(p_character, character_gd)) {
		return p_character->call(o_body_radius.get_method());
	}
	CapsuleShape3D *capsule = Object::cast_to<CapsuleShape3D>(f_capsule.read_object(p_character));
	return capsule ? (double)capsule->get_radius() : body_radius;
}

// Character.step_height(): body.step_height (data.step_height if data else StepMount.STEP_HEIGHT).
double HeroLedgeCore::_step_height(CharacterBody3D *p_character) {
	if (!o_step_height.is_base(p_character, character_gd)) {
		return p_character->call(o_step_height.get_method());
	}
	Object *hero = f_body.read_object(p_character);
	if (!hero) {
		return step_height_default;
	}
	Object *data = f_data.read_object(hero);
	return data ? (double)f_data_step_height.read(data) : step_height_default;
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Probes

void HeroLedgeCore::_begin_queries() {
	queries_ready = false;
	space = nullptr;
	excluded.clear();
}

// LedgeClimb._ray(from, to): first hit on the body's layers, no areas, no back faces, the body's own
// hit volumes left out. The space and the excluded RIDs are read once per look: nothing in a look
// changes them.
bool HeroLedgeCore::_ray(CharacterBody3D *p_character, const Vector3 &p_from, const Vector3 &p_to, Hit &r_hit) {
	r_hit = Hit();
	if (!queries_ready) {
		queries_ready = true;
		Ref<World3D> world = p_character->get_world_3d();
		space = world.is_valid() ? world->get_direct_space_state() : nullptr;
		const TypedArray<RID> rids = hit_volumes.rids(p_character, character_gd);
		for (int i = 0; i < rids.size(); i++) {
			excluded.insert(rids[i]);
		}
	}
	if (!space) {
		return false;
	}

	PhysicsDirectSpaceState3D::RayParameters params;
	params.from = p_from;
	params.to = p_to;
	params.collision_mask = p_character->get_collision_mask();
	params.collide_with_areas = false;
	params.hit_back_faces = false;
	params.exclude = excluded;

	PhysicsDirectSpaceState3D::RayResult result;
	if (!space->intersect_ray(params, result)) {
		return false;
	}
	r_hit.hit = true;
	r_hit.position = result.position;
	r_hit.normal = result.normal;
	r_hit.collider = result.collider;
	return true;
}

// LedgeClimb._wall(): the nearest near vertical wall ahead along the wish, over the wall probes.
bool HeroLedgeCore::_wall(CharacterBody3D *p_character, const Vector3 &p_feet, const Vector3 &p_wish, double p_height, double p_reach, Hit &r_best) {
	r_best = Hit();
	double best_dist = Math::INF;
	for (const double share : wall_probes) {
		const Vector3 from = p_feet + UP * (real_t)(p_height * share);
		Hit hit;
		if (!_ray(p_character, from, from + p_wish * (real_t)p_reach, hit) || _is_character(hit.collider)) {
			continue;
		}
		if (VU::absf(hit.normal.y) > wall_face_y) {
			continue;
		}
		const double dist = from.distance_to(hit.position);
		if (dist >= best_dist) {
			continue;
		}
		best_dist = dist;
		r_best = hit;
	}
	return r_best.hit;
}

// LedgeClimb._surface_y(): the first surface under the spot between top and bottom, or -INF.
double HeroLedgeCore::_surface_y(CharacterBody3D *p_character, const Vector3 &p_at, double p_top, double p_bottom) {
	Hit hit;
	if (!_ray(p_character, Vector3(p_at.x, (real_t)p_top, p_at.z), Vector3(p_at.x, (real_t)p_bottom, p_at.z), hit) || _is_character(hit.collider)) {
		return -Math::INF;
	}
	return hit.position.y;
}

// LedgeClimb._highest(): the highest surface between near and far past the wall face.
double HeroLedgeCore::_highest(CharacterBody3D *p_character, const Vector3 &p_face, const Vector3 &p_into, double p_near, double p_far, double p_lip_y) {
	double highest = -Math::INF;
	double read = VU::maxf(p_near, lip_in);
	while (read <= p_far + 0.001) {
		const double surface = _surface_y(p_character, p_face + p_into * (real_t)read, p_lip_y + crest_up, p_lip_y - drop_max);
		highest = VU::maxf(highest, surface);
		read += crest_step;
	}
	return highest;
}

// LedgeClimb._path_clear(): the body fits straight up to the lift, then across over the landing.
bool HeroLedgeCore::_path_clear(CharacterBody3D *p_character, const Vector3 &p_feet, const Vector3 &p_land, double p_lift_y) {
	const Transform3D start = p_character->get_global_transform();
	if (p_character->test_move(start, Vector3(0.0, (real_t)(p_lift_y - (double)p_feet.y), 0.0))) {
		return false;
	}
	const Transform3D lifted(start.basis, Vector3(p_feet.x, (real_t)p_lift_y, p_feet.z));
	const Vector3 across((real_t)((double)p_land.x - (double)p_feet.x), 0.0, (real_t)((double)p_land.z - (double)p_feet.z));
	return !p_character->test_move(lifted, across);
}

// LedgeClimb._landing(): the spot past the lip where the feet land, trying deeper spots until the
// body fits the path.
bool HeroLedgeCore::_landing(CharacterBody3D *p_character, Object *p_style, const Vector3 &p_feet, const Vector3 &p_face, const Vector3 &p_into, double p_radius, double p_lip_y, Landing &r_landing) {
	const double walkable = VU::cos((double)p_character->get_floor_max_angle());
	const double depth = p_radius + (double)f_top_depth.read(p_style);
	for (const double extra : land_tries) {
		const double land_depth = depth + extra;
		const Vector3 at = p_face + p_into * (real_t)land_depth;
		Hit hit;
		if (!_ray(p_character, Vector3(at.x, (real_t)(p_lip_y + crest_up), at.z), Vector3(at.x, (real_t)(p_lip_y - drop_max), at.z), hit) || _is_character(hit.collider)) {
			continue;
		}
		if ((double)hit.normal.y < walkable) {
			continue;
		}

		// Steps and ramps under the whole body on the way and at the landing raise the path.
		const double crest = VU::maxf(p_lip_y, _highest(p_character, p_face, p_into, lip_in, land_depth + p_radius, p_lip_y));
		const double land_y = VU::maxf(hit.position.y, _highest(p_character, p_face, p_into, land_depth - p_radius, land_depth + p_radius, p_lip_y));
		const Vector3 land(at.x, (real_t)land_y, at.z);
		const double lift_y = VU::maxf(crest, land_y) + (double)f_clear.read(p_style);
		if (!_path_clear(p_character, p_feet, land, lift_y)) {
			continue;
		}
		r_landing.position = land;
		r_landing.crest = VU::maxf(crest, land_y);
		r_landing.lift = lift_y;
		return true;
	}
	return false;
}

// LedgeClimb._jump_reaches(): the feet get over the top with no climb, by the jump still rising or,
// on the ground, by the hero's jump. A hero whose skill takes the jump key jumps nowhere.
bool HeroLedgeCore::_jump_reaches(CharacterBody3D *p_character, double p_top_y) {
	const double gravity = VU::absf(p_character->get_gravity().y);
	if (gravity < 0.01) {
		return false;
	}
	double rise_speed = p_character->get_velocity().y;
	if (p_character->is_on_floor()) {
		Object *loadout = f_skill_loadout.read_object(p_character);
		if (loadout && (bool)loadout->call(SNAME("claims_jump"))) {
			return false;
		}
		rise_speed = p_character->get(SNAME("jump_velocity"));
	}
	if (rise_speed <= 0.0) {
		return false;
	}
	const double apex = (double)p_character->get_global_position().y + rise_speed * rise_speed / (2.0 * gravity);
	return apex >= p_top_y + jump_clearance;
}

// LedgeClimb._near_floor(): walkable floor just under the feet.
bool HeroLedgeCore::_near_floor(CharacterBody3D *p_character, const Vector3 &p_feet) {
	Hit hit;
	if (!_ray(p_character, p_feet + UP * (real_t)0.05, p_feet + DOWN * (real_t)near_floor, hit) || _is_character(hit.collider)) {
		return false;
	}
	return (double)hit.normal.y >= VU::cos((double)p_character->get_floor_max_angle());
}

// LedgeClimb._walkable_rise(): stairs or a ramp lead up to the wall.
bool HeroLedgeCore::_walkable_rise(CharacterBody3D *p_character, const Vector3 &p_feet, const Vector3 &p_wish, double p_radius, double p_face_dist) {
	const double walkable = VU::cos((double)p_character->get_floor_max_angle());
	double along = p_radius * 0.5;
	while (along < p_face_dist) {
		const Vector3 at = p_feet + p_wish * (real_t)along;
		along += crest_step;
		const Vector3 top = at + UP * (real_t)(_step_height(p_character) + 0.05);
		Hit hit;
		if (!_ray(p_character, top, at + DOWN * (real_t)0.05, hit) || _is_character(hit.collider)) {
			continue;
		}
		if ((double)hit.normal.y >= walkable && (double)hit.position.y - (double)p_feet.y >= walk_rise_min) {
			return true;
		}
	}
	return false;
}

// LedgeClimb._find(): the ledge in front in reach of the style, or an empty dictionary.
Dictionary HeroLedgeCore::_find(Object *p_ledge, CharacterBody3D *p_character) {
	_begin_queries();
	const Vector3 wish = _ledge_wish(p_character);
	if (wish == Vector3()) {
		return Dictionary();
	}
	// _can_climb() just read the style of the hero.
	Object *style = f_style.read_object(p_ledge);
	ERR_FAIL_NULL_V(style, Dictionary());

	const double height = stand_height * _hero_scale(p_character);
	const double radius = _body_radius(p_character);
	const Vector3 feet = p_character->get_global_position();
	Hit wall;
	if (!_wall(p_character, feet, wish, height, radius + (double)f_reach_ahead.read(style), wall)) {
		return Dictionary();
	}

	const Vector3 hit_normal = wall.normal;
	const Vector3 outward = Vector3(hit_normal.x, 0.0, hit_normal.z).normalized();
	const Vector3 into = -outward;
	if ((double)wish.dot(into) < push_dot) {
		return Dictionary();
	}

	double min_rise = f_min_rise.read(style);
	if (p_character->is_on_floor()) {
		min_rise = VU::maxf(min_rise, _step_height(p_character) + ground_min_extra);
	}

	// Stairs or a ramp before the wall lead up on foot, so the step mount takes them.
	if (p_character->is_on_floor() || _near_floor(p_character, feet)) {
		const Vector3 face_pos = wall.position;
		const double face_dist = Vector2((real_t)((double)face_pos.x - (double)feet.x), (real_t)((double)face_pos.z - (double)feet.z)).length();
		if (_walkable_rise(p_character, feet, wish, radius, face_dist)) {
			return Dictionary();
		}
	}

	const double max_rise = (double)f_max_rise_scale.read(style) * height;
	const Vector3 edge = wall.position;
	const Vector3 face(edge.x, feet.y, edge.z);
	// The lip is the top right behind the wall face, the part the hands grab.
	const Vector3 lip_at = face + into * (real_t)lip_in;
	const Vector3 lip_from = lip_at + UP * (real_t)(max_rise + 0.05);
	Hit lip;
	if (!_ray(p_character, lip_from, lip_at + UP * (real_t)min_rise, lip) || _is_character(lip.collider)) {
		return Dictionary();
	}
	if ((double)lip.normal.y < wall_face_y) {
		return Dictionary();
	}

	const double lip_y = lip.position.y;
	Landing landing;
	if (!_landing(p_character, style, feet, face, into, radius, lip_y, landing)) {
		return Dictionary();
	}
	const double crest = landing.crest;
	if (crest - (double)feet.y > max_rise + crest_up) {
		return Dictionary();
	}
	// A ledge the jump reaches gets no climb, so only ledges out of reach take one.
	if (_jump_reaches(p_character, crest)) {
		return Dictionary();
	}

	Dictionary spot;
	spot["edge"] = Vector3(edge.x, (real_t)lip_y, edge.z);
	spot["land"] = landing.position + UP * (real_t)land_lift;
	spot["lift"] = landing.lift;
	spot["crest"] = crest;
	spot["normal"] = outward;
	spot["rise"] = lip_y - (double)feet.y;
	spot["gap"] = VU::maxf((double)(face - feet).dot(into) - radius, 0.0);
	return spot;
}

// LedgeClimb._remember(delta): the fastest recent flat velocity, fading.
void HeroLedgeCore::_remember(Object *p_ledge, CharacterBody3D *p_character, double p_delta) {
	const Vector3 velocity = p_character->get_velocity();
	const Vector3 flat(velocity.x, 0.0, velocity.z);
	const double speed = flat.length();
	const Variant now = f_recent.read(p_ledge);
	const Vector3 recent = now;
	const double faded = (double)recent.length() - momentum_fade * p_delta;
	const Vector3 next = speed >= faded ? flat : recent.normalized() * (real_t)faded;
	if (Variant(next) != now) {
		p_ledge->set(SNAME("_recent"), next);
	}
}

// LedgeClimb._can_climb(): nothing keeps the body from starting a climb. Every check reads only, in
// the script's order, so the calls into skills and controllers come in the same order too.
bool HeroLedgeCore::_can_climb(Object *p_ledge, CharacterBody3D *p_character) {
	Object *style = _ledge_style(p_character);
	const Variant now = f_style.read(p_ledge);
	if (now.get_validated_object() != style || (style == nullptr) != (now.get_type() == Variant::NIL)) {
		p_ledge->set(SNAME("_style"), style);
	}
	if (!style) {
		return false;
	}

	// A body on its feet is the common case, and most styles climb only from the air.
	if (!(bool)f_from_ground.read(style) && p_character->is_on_floor()) {
		return false;
	}

	Object *hero = f_body.read_object(p_character);
	if (!hero) {
		return false;
	}
	const bool allows = o_allows_ledge.is_base(hero, hero_gd) ? true : (bool)hero->call(o_allows_ledge.get_method());
	if (!allows) {
		return false;
	}

	// is_dead or is_flyer (body.is_flyer: data.is_flyer if data else false) or is_flying.
	if ((bool)f_is_dead.read(p_character)) {
		return false;
	}
	Object *data = f_data.read_object(hero);
	if (data && (bool)f_data_is_flyer.read(data)) {
		return false;
	}
	if ((bool)f_is_flying.read(p_character)) {
		return false;
	}

	if (_is_mobility_locked(p_character) || _is_launch_locked(p_character)) {
		return false;
	}
	if (_is_held_still(p_character) || _is_puppeted(p_character)) {
		return false;
	}
	if (_is_mounting_step(p_character)) {
		return false;
	}

	Object *loadout = f_skill_loadout.read_object(p_character);
	return !(loadout && (bool)loadout->call(SNAME("is_movement_locked")));
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Entries

void HeroLedgeCore::tick(double p_delta) {
	Object *ledge = _ledge();
	ERR_FAIL_NULL(ledge);
	CharacterBody3D *character = Object::cast_to<CharacterBody3D>(f_player.read_object(ledge));
	ERR_FAIL_NULL(character);

	if ((bool)f_climbing.read(ledge)) {
		ledge->call(SNAME("_advance"), p_delta);
		return;
	}

	if (o_remember.is_base(ledge, ledge_gd)) {
		_remember(ledge, character, p_delta);
	} else {
		ledge->call(o_remember.get_method(), p_delta);
	}
	const double wait = VU::maxf((double)f_wait.read(ledge) - p_delta, 0.0);
	if (Variant(wait) != f_wait.read(ledge)) {
		ledge->set(SNAME("_wait"), wait);
	}
	if (wait > 0.0) {
		return;
	}
	const bool can = o_can_climb.is_base(ledge, ledge_gd) ? _can_climb(ledge, character) : (bool)ledge->call(o_can_climb.get_method());
	if (!can) {
		return;
	}

	const Dictionary spot = o_find.is_base(ledge, ledge_gd) ? _find(ledge, character) : (Dictionary)ledge->call(o_find.get_method());
	if (!spot.is_empty()) {
		ledge->call(SNAME("_begin"), spot);
	}
}

bool HeroLedgeCore::can_climb() {
	Object *ledge = _ledge();
	ERR_FAIL_NULL_V(ledge, false);
	CharacterBody3D *character = Object::cast_to<CharacterBody3D>(f_player.read_object(ledge));
	ERR_FAIL_NULL_V(character, false);
	return _can_climb(ledge, character);
}

Dictionary HeroLedgeCore::find() {
	Object *ledge = _ledge();
	ERR_FAIL_NULL_V(ledge, Dictionary());
	CharacterBody3D *character = Object::cast_to<CharacterBody3D>(f_player.read_object(ledge));
	ERR_FAIL_NULL_V(character, Dictionary());
	return _find(ledge, character);
}

void HeroLedgeCore::_bind_methods() {
	ClassDB::bind_method(D_METHOD("setup", "ledge", "classes"), &HeroLedgeCore::setup);
	ClassDB::bind_method(D_METHOD("tick", "delta"), &HeroLedgeCore::tick);
	ClassDB::bind_method(D_METHOD("can_climb"), &HeroLedgeCore::can_climb);
	ClassDB::bind_method(D_METHOD("find"), &HeroLedgeCore::find);
}
