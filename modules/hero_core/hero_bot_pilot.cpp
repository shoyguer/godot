/**************************************************************************/
/*  hero_bot_pilot.cpp                                                    */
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

#include "hero_bot_pilot.h"

#include "hero_bot_aim.h"
#include "hero_bot_legs.h"

#include "core/config/engine.h"
#include "core/object/class_db.h"
#include "core/variant/variant_utility.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/physics/character_body_3d.h"
#include "scene/main/scene_tree.h"
#include "scene/main/viewport.h"
#include "scene/resources/3d/world_3d.h"
#include "servers/physics_3d/physics_server_3d.h"

// Each routine below is the routine of the same name in bot_pilot.gd, bot_senses.gd, bot_targeting.gd,
// bot_situation.gd or bot_squad.gd, line for line. The math goes through VariantUtilityFunctions (the
// functions behind the GDScript utilities), GDScript `float` values are doubles and vectors hold real_t,
// and each vector-scalar product is its own step. Random draws inside one GDScript expression run left to
// right, so they get their own statements here. Vector2 constants of the scripts hold floats, so F()
// narrows those the same way.
using VU = VariantUtilityFunctions;

static constexpr double F(double p_value) {
	return (double)(float)p_value;
}

static const Vector3 UP(0, 1, 0);
static const Vector3 VECTOR3_INF(Math::INF, Math::INF, Math::INF);

// is_instance_valid() of GDScript.
static bool _valid(const Variant &p_value) {
	return p_value.get_type() == Variant::OBJECT && p_value.get_validated_object() != nullptr;
}

static Node3D *_node3d(const Variant &p_value) {
	return Object::cast_to<Node3D>(p_value.get_validated_object());
}

static int64_t _id_of(const Object *p_object) {
	return (int64_t)p_object->get_instance_id();
}

// An object as GDScript holds it: null is a plain null.
static Variant _held(Object *p_object) {
	return p_object ? Variant(p_object) : Variant();
}

#pragma region Setup

void HeroBotPilot::setup(Object *p_pilot, const Dictionary &p_classes) {
	ERR_FAIL_NULL(p_pilot);
	pilot_id = p_pilot->get_instance_id();
	bot_pilot = p_classes.get("BotPilot", Variant());
	contact_script = p_classes.get("BotContact", Variant());
	deployables = p_classes.get("BotDeployables", Variant());
	doors = p_classes.get("BotDoors", Variant());
	fog = p_classes.get("ReturnSigilFog", Variant());
	ears = p_classes.get("BotEars", Variant());
	tuning_script = p_classes.get("BotTuning", Variant());
	level_nav = p_classes.get("LevelNav", Variant());
	is_character.set_type(p_classes.get("Character", Variant()));
	character.set_script(p_classes.get("Character", Variant()));
	is_clone.set_type(p_classes.get("AbyssalClone", Variant()));
	is_sniper.set_type(p_classes.get("Sniper", Variant()));
	is_payload_rules.set_type(p_classes.get("PayloadRules", Variant()));
	target_groups = p_classes.get("TARGET_GROUPS", PackedStringArray());
	cam_stand_y = p_classes.get("CAM_STAND_Y", 1.5);
	ERR_FAIL_COND_MSG(bot_pilot.is_null() || contact_script.is_null(), "HeroBotPilot needs the BotPilot and BotContact scripts.");
}

Object *HeroBotPilot::_pilot() const {
	return ObjectDB::get_instance(pilot_id);
}

double HeroBotPilot::_clock() const {
	return bot_pilot.is_valid() ? (double)bot_pilot->get(SNAME("clock")) : 0.0;
}

// BotTuning.current(): the loaded tuning, the same object every call once loaded.
Object *HeroBotPilot::_tuning() {
	if (tuning_script.is_null()) {
		return nullptr;
	}
	Object *current = tuning_script->get(SNAME("_current")).get_validated_object();
	if (current) {
		return current;
	}
	return tuning_script->call(SNAME("current")).get_validated_object();
}

// BotContact.new().
Variant HeroBotPilot::_new_contact(const Variant &p_node) {
	Variant contact = contact_script->call(SNAME("new"));
	contact_node.write(contact.get_validated_object(), p_node);
	return contact;
}

bool HeroBotPilot::_begin(Tick &r_tick) {
	Object *pilot = _pilot();
	if (!pilot) {
		return false;
	}
	r_tick.pilot = pilot;
	r_tick.body = _node3d(pilot_body.read(pilot));
	r_tick.senses = pilot_senses.object(pilot);
	if (!r_tick.body || !r_tick.senses || !r_tick.body->is_inside_tree()) {
		return false;
	}
	r_tick.tree = r_tick.body->get_tree();
	r_tick.squad = pilot_squad.object(pilot);
	r_tick.difficulty = pilot_difficulty.object(pilot);
	r_tick.aim = pilot_aim.object(pilot);
	r_tick.aim_core = r_tick.aim ? Object::cast_to<HeroBotAim>(aim_core.object(r_tick.aim)) : nullptr;
	r_tick.tuning = _tuning();
	r_tick.at = r_tick.body->get_global_position();
	r_tick.now = _clock();
	r_tick.skirmish = pilot_skirmish.boolean(pilot);
	r_tick.engage_range = pilot_engage_range.real(pilot);
	r_tick.area = pilot_area.read(pilot);
	return true;
}

#pragma endregion

#pragma region BotPilot

// BotPilot.advance(): the shared clock moves once per physics frame.
void HeroBotPilot::_advance(double p_delta) {
	const int64_t frame = (int64_t)Engine::get_singleton()->get_physics_frames();
	if ((int64_t)bot_pilot->get(SNAME("_clock_frame")) == frame) {
		return;
	}
	bot_pilot->set(SNAME("_clock_frame"), frame);
	bot_pilot->set(SNAME("clock"), (double)bot_pilot->get(SNAME("clock")) + p_delta);
}

bool HeroBotPilot::_has_target(Object *p_pilot) {
	if (pilot_skirmish.boolean(p_pilot)) {
		Object *target = pilot_target.object(p_pilot);
		return target && _valid(contact_node.read(target));
	}
	return _valid(pilot_host_target.read(p_pilot));
}

bool HeroBotPilot::_wants_full_detail(Tick &t) {
	if (!t.skirmish || pilot_intent.integer(t.pilot) != INTENT_SEARCH) {
		return true;
	}
	Object *hands = pilot_hands.object(t.pilot);
	CharacterBody3D *mover = Object::cast_to<CharacterBody3D>(t.body);
	const double now = t.now;
	if (now - pilot_fought_at.real(t.pilot) < FIGHT_MEMORY || (hands && hands_phase.integer(hands) != 0) ||
			!(mover && mover->is_on_floor())) {
		return true;
	}
	const Dictionary aimed_at = bot_pilot->get(SNAME("_aimed_at"));
	if (now - (double)aimed_at.get(_id_of(t.body), -Math::INF) < FIGHT_MEMORY) {
		return true;
	}
	const Array values = Dictionary(senses_contacts.read(t.senses)).values();
	for (int i = 0; i < values.size(); i++) {
		if (contact_visible.boolean(values[i].get_validated_object())) {
			return true;
		}
	}
	return _on_view(t.body);
}

bool HeroBotPilot::_on_view(Node3D *p_node) {
	const uint64_t frame = Engine::get_singleton()->get_physics_frames();
	if (frame != view_frame) {
		view_frame = frame;
		Viewport *viewport = p_node->get_viewport();
		Camera3D *camera = viewport ? viewport->get_camera_3d() : nullptr;
		view_camera = camera ? camera->get_instance_id() : ObjectID();
		view_planes = camera ? camera->get_frustum() : Vector<Plane>();
	}
	Camera3D *camera = Object::cast_to<Camera3D>(ObjectDB::get_instance(view_camera));
	if (!camera) {
		return true;
	}
	const Vector3 chest = p_node->get_global_position() + UP * CHEST_Y;
	if (camera->get_global_position().distance_squared_to(chest) <= DETAIL_NEAR * DETAIL_NEAR) {
		return true;
	}
	for (const Plane &plane : view_planes) {
		if (plane.distance_to(chest) > DETAIL_VIEW_RADIUS) {
			return false;
		}
	}
	return true;
}

// BotPilot.eye(). Nothing in a tick moves the body or its camera, so one read serves the tick.
Vector3 HeroBotPilot::_eye(Tick &t) {
	if (!t.eye_ready) {
		t.eye_ready = true;
		const Callable source = pilot_eye_source.read(t.pilot);
		if (source.is_valid()) {
			t.eye = source.call();
		} else {
			t.eye = t.body->get_global_position() + UP * _scaled(t.body, cam_stand_y);
		}
	}
	return t.eye;
}

// BotPilot._scaled(): hero_scale() returns _body_scale.
double HeroBotPilot::_scaled(const Object *p_node, double p_height) {
	if (!is_character.test(p_node)) {
		return p_height;
	}
	return p_height * hero_scale.real(p_node);
}

Vector3 HeroBotPilot::_chest_of(Node3D *p_node) {
	return p_node->get_global_position() + UP * _scaled(p_node, CHEST_Y);
}

Vector3 HeroBotPilot::_head_of(Node3D *p_node) {
	return p_node->get_global_position() + UP * _scaled(p_node, HEAD_Y);
}

bool HeroBotPilot::_allows(Tick &t, const Vector3 &p_point, double p_margin) {
	if (!t.area.is_valid()) {
		return true;
	}
	return t.area.call(p_point, p_margin).booleanize();
}

// aim.forward(): the native aim answers straight when BotAim runs on it.
Vector3 HeroBotPilot::_aim_forward(Tick &t) {
	if (t.aim_core) {
		return t.aim_core->forward();
	}
	return t.aim ? (Vector3)t.aim->call(SNAME("forward")) : Vector3();
}

bool HeroBotPilot::_in_view(Tick &t, const Vector3 &p_point) {
	Vector3 to = p_point - t.at;
	to.y = 0.0;
	if (to.length_squared() < 0.01) {
		return true;
	}
	Vector3 facing = _aim_forward(t);
	facing.y = 0.0;
	if (facing.length_squared() < 0.0001) {
		return true;
	}
	const double angle = VU::rad_to_deg(facing.angle_to(to));
	return angle <= difficulty_view_angle.real(t.difficulty) * 0.5;
}

// BotDeployables.is_deployable(): heroes and clones never are; the rest asks the script.
bool HeroBotPilot::_is_deployable(Node3D *p_node) {
	if (!p_node || is_character.test(p_node) || is_clone.test(p_node)) {
		return false;
	}
	return deployables.is_valid() && deployables->call(SNAME("is_deployable"), p_node).booleanize();
}

bool HeroBotPilot::_sees(Tick &t, Node3D *p_node) {
	if (_is_deployable(p_node)) {
		return deployables->call(SNAME("in_sight"), p_node, t.body, _eye(t)).booleanize();
	}
	if (_clear_line(t, _eye(t), _chest_of(p_node))) {
		return true;
	}
	return _clear_line(t, _eye(t), _head_of(p_node));
}

bool HeroBotPilot::_clear_line(Tick &t, const Vector3 &p_from, const Vector3 &p_to) {
	// ReturnSigilFog.conceals_view() answers false at once while no cloud lives.
	if (t.fog_users > 0 && fog->call(SNAME("conceals_view"), t.body, p_from, p_to).booleanize()) {
		return false;
	}
	if (_doors_hide(t, p_from, p_to)) {
		return false;
	}
	if (!t.space_ready) {
		t.space_ready = true;
		Ref<World3D> world = t.body->get_world_3d();
		t.space = world.is_valid() ? world->get_direct_space_state() : nullptr;
	}
	PhysicsDirectSpaceState3D *space = t.space;
	ERR_FAIL_NULL_V(space, true);
	PhysicsDirectSpaceState3D::RayParameters params;
	params.from = p_from;
	params.to = p_to;
	params.collision_mask = WORLD_MASK;
	PhysicsDirectSpaceState3D::RayResult result;
	return !space->intersect_ray(params, result);
}

// BotDoors.hides(tree, from, to) with no door to skip. planted() reads the doors once per physics frame;
// once read this frame, the list it returns is its _doors.
bool HeroBotPilot::_doors_hide(Tick &t, const Vector3 &p_from, const Vector3 &p_to) {
	if (doors.is_null()) {
		return false;
	}
	if (!t.doors_ready) {
		t.doors_ready = true;
		const int64_t frame = (int64_t)Engine::get_singleton()->get_physics_frames();
		if ((int64_t)doors->get(SNAME("_frame")) == frame) {
			t.doors = doors->get(SNAME("_doors"));
		} else {
			t.doors = doors->call(SNAME("planted"), t.tree);
		}
	}
	for (int i = 0; i < t.doors.size(); i++) {
		Object *door = t.doors[i].get_validated_object();
		if (door && door->call(SNAME("blocks_line"), p_from, p_to).booleanize()) {
			return true;
		}
	}
	return false;
}

bool HeroBotPilot::_is_valid_enemy(Tick &t, const Variant &p_other) {
	Node3D *other = _node3d(p_other);
	if (!other || other == t.body || !other->is_inside_tree()) {
		return false;
	}
	if (is_clone.test(other)) {
		if (!other->call(SNAME("is_alive")).booleanize() || character.is_ally_of(t.body, other->call(SNAME("caster")))) {
			return false;
		}
	} else if (is_character.test(other)) {
		if (hero_is_dead.boolean(other) || hero_invulnerable.boolean(other) || character.is_ally_of(t.body, other)) {
			return false;
		}
	} else if (deployables.is_null() || !deployables->call(SNAME("hostile_to"), other, t.body).booleanize()) {
		return false;
	}
	if ((double)t.at.distance_to(other->get_global_position()) > t.engage_range) {
		return false;
	}
	return _allows(t, other->get_global_position(), 0.0);
}

Array HeroBotPilot::_enemy_candidates(Tick &t) {
	Array found;
	for (const String &group : target_groups) {
		const Vector<Node *> nodes = t.tree->get_nodes_in_group(StringName(group));
		for (Node *node : nodes) {
			Node3D *other = Object::cast_to<Node3D>(node);
			if (!other) {
				continue;
			}
			if (_is_valid_enemy(t, other)) {
				found.push_back(other);
			}
		}
	}
	return found;
}

Array HeroBotPilot::_deployable_candidates(Tick &t) {
	Array found;
	if (deployables.is_null()) {
		return found;
	}
	const Array all = deployables->call(SNAME("all"), t.tree);
	for (int i = 0; i < all.size(); i++) {
		const Variant node = all[i];
		if (!_valid(node)) {
			continue;
		}
		if (_is_valid_enemy(t, node)) {
			found.push_back(node);
		}
	}
	return found;
}

// BotPilot.busy_for_sounds() with helping() inlined.
bool HeroBotPilot::_busy_for_sounds(Tick &t) {
	const int64_t intent = pilot_intent.integer(t.pilot);
	if (intent == INTENT_RETREAT || intent == INTENT_SUPPORT) {
		return true;
	}
	Object *target = pilot_target.object(t.pilot);
	if (target && contact_visible.boolean(target) && !contact_deployable.boolean(target)) {
		return true;
	}
	Object *help = pilot_help.object(t.pilot);
	return help && !hero_is_dead.boolean(help) && t.now < pilot_help_until.real(t.pilot);
}

// BotPilot._tick_transit(): off a corridor it only resets the stall guard; in one it runs in the script.
void HeroBotPilot::_tick_transit(Tick &t, double p_delta) {
	Object *transit = pilot_transit.object(t.pilot);
	const bool in_leg = transit && transit_leg.object(transit) != nullptr;
	Object *goal = pilot_goal.object(t.pilot);
	const bool corridor = goal && goal_corridor.boolean(goal);
	const Vector3 spot = goal ? goal_spot.vector3(goal) : VECTOR3_INF;
	if (!(corridor || in_leg) || spot == VECTOR3_INF || hero_is_dead.boolean(t.body)) {
		// Plain variables with no setter: a write of the same value changes nothing.
		if (pilot_transit_best.real(t.pilot) != Math::INF) {
			pilot_transit_best.write(t.pilot, Math::INF);
		}
		if (pilot_transit_left.real(t.pilot) != TRANSIT_STALL) {
			pilot_transit_left.write(t.pilot, TRANSIT_STALL);
		}
		if (pilot_transit_skips.integer(t.pilot) != 0) {
			pilot_transit_skips.write(t.pilot, 0);
		}
		return;
	}
	t.pilot->call(SNAME("_tick_transit"), p_delta);
}

// BotPilot._keep_off_ark(): PayloadRules.active() is the first node of the "payload" group, as PayloadRules.
void HeroBotPilot::_keep_off_ark(Tick &t) {
	Object *legs = pilot_legs.object(t.pilot);
	if (!legs) {
		return;
	}
	Node *first = t.tree->get_first_node_in_group(SNAME("payload"));
	Object *rules = is_payload_rules.test(first) ? first : nullptr;
	Object *goal = pilot_goal.object(t.pilot);
	const Vector3 ark_way = goal ? goal_ark_way.vector3(goal) : Vector3();
	Vector3 center = VECTOR3_INF;
	Vector3 way(0, 0, -1);
	Vector2 half;
	if (rules && ark_way != Vector3()) {
		center = rules->call(SNAME("ark_position"));
		way = ark_way;
		Object *tuning = _tuning();
		half = tuning ? (Vector2)tuning_ark_keep_out.read(tuning) : Vector2();
	}
	HeroBotLegs *core = Object::cast_to<HeroBotLegs>(legs_core.object(legs));
	if (core) {
		core->keep_out(center, way, half);
	} else {
		legs->call(SNAME("keep_out"), center, way, half);
	}
}

void HeroBotPilot::tick(double p_delta) {
	Tick t;
	if (!_begin(t)) {
		return;
	}
	Object *pilot = t.pilot;

	_advance(p_delta);
	// Only advance() moves the clock, so one read serves the tick.
	t.now = _clock();
	if (level_nav.is_valid()) {
		// LevelNav.refresh_crossings() returns at once with no crossing sets.
		const Array sets = level_nav->get(SNAME("_crossing_sets"));
		if (!sets.is_empty()) {
			level_nav->call(SNAME("refresh_crossings"));
		}
	}
	if (t.squad) {
		_squad_update(t, t.squad);
	}

	const double goal_left = pilot_goal_left.real(pilot) - p_delta;
	if (goal_left <= 0.0) {
		pilot_goal_left.write(pilot, GOAL_PERIOD);
		Object *goal = pilot_goal.object(pilot);
		if (goal) {
			goal->call(SNAME("refresh"), pilot);
		}
	} else {
		pilot_goal_left.write(pilot, goal_left);
	}

	t.tuning = _tuning();
	t.fog_users = fog.is_valid() ? (int64_t)fog->get(SNAME("_fog_users")) : 0;
	bool choose = _senses_tick(t, p_delta);
	if (!choose) {
		Object *target = pilot_target.object(pilot);
		choose = target && !_valid(contact_node.read(target));
	}
	if (choose) {
		_choose(t);
	}

	if (_has_target(pilot)) {
		Object *target = pilot_target.object(pilot);
		Object *node = target ? contact_node.object(target) : nullptr;
		if (node) {
			const double now = t.now;
			pilot_fought_at.write(pilot, now);
			Dictionary aimed_at = bot_pilot->get(SNAME("_aimed_at"));
			aimed_at.set(_id_of(node), now);
		}
	}

	pilot_full_detail.write(pilot, _wants_full_detail(t));
	_situation_tick(t, p_delta);
	if (t.skirmish && t.squad) {
		// BotCalls.tick() and BotPilot._tick_help() count their timers down first and return while the
		// timer runs; the script runs the rest, counting the same step itself.
		Object *calls = pilot_calls.object(pilot);
		if (calls) {
			const double left = calls_left.real(calls) - p_delta;
			if (left > 0.0) {
				calls_left.write(calls, left);
			} else {
				calls->call(SNAME("tick"), p_delta);
			}
		}
		const double help_left = pilot_help_left.real(pilot) - p_delta;
		if (help_left > 0.0) {
			pilot_help_left.write(pilot, help_left);
		} else {
			pilot->call(SNAME("_tick_help"), p_delta);
		}
	}

	_tick_transit(t, p_delta);
	// BotTactics.advance() works only on a pick under way.
	Object *tactics = pilot_tactics.object(pilot);
	if (tactics && tactics_job.object(tactics)) {
		tactics->call(SNAME("advance"));
	}

	_keep_off_ark(t);
	Object *legs = pilot_legs.object(pilot);
	if (legs) {
		HeroBotLegs *core = Object::cast_to<HeroBotLegs>(legs_core.object(legs));
		if (core) {
			core->tick(p_delta);
		} else {
			legs->call(SNAME("tick"), p_delta);
		}
	}
}

void HeroBotPilot::choose_target() {
	Tick t;
	if (!_begin(t)) {
		return;
	}
	_choose(t);
}

#pragma endregion

#pragma region BotSenses

bool HeroBotPilot::_senses_tick(Tick &t, double p_delta) {
	Object *senses = t.senses;
	const double left = senses_left.real(senses) - p_delta;
	if (left > 0.0) {
		senses_left.write(senses, left);
		return false;
	}
	senses_left.write(senses, SENSES_PERIOD);

	Dictionary contacts = senses_contacts.read(senses);
	const Array candidates = _enemy_candidates(t);
	for (int i = 0; i < candidates.size(); i++) {
		Node3D *node = _node3d(candidates[i]);
		if (node) {
			_look_at(t, contacts, node);
		}
	}

	Dictionary spotted = senses_deployables.read(senses);
	const Array placed = _deployable_candidates(t);
	for (int i = 0; i < placed.size(); i++) {
		Node3D *node = _node3d(placed[i]);
		if (node) {
			_look_at_deployable(t, spotted, node);
		}
	}

	_feel_hits(t, contacts, candidates);
	_hear_shots(t, contacts, candidates);
	_hear_steps(t, contacts, candidates);
	_hear_squad(t, contacts);
	_forget(t);
	return true;
}

void HeroBotPilot::_look_at(Tick &t, Dictionary &p_contacts, Node3D *p_node) {
	const double now = t.now;
	Object *contact = p_contacts.get(p_node, Variant()).get_validated_object();
	const bool near = (double)t.at.distance_to(p_node->get_global_position()) <= CLOSE_RANGE;
	const bool in_view = near || _in_view(t, p_node->get_global_position());
	const bool sees = in_view && _sees(t, p_node);
	const bool glints = _check_glint(t, p_node);
	if (!sees) {
		// A revealed enemy or a glinting lens shows the spot through walls, with no shot.
		if (glints || _revealed(t, p_node)) {
			_know(t, p_contacts, p_node);
		} else if (contact) {
			contact_visible.write(contact, false);
		}
		return;
	}

	Variant made;
	if (!contact) {
		made = _new_contact(p_node);
		contact = made.get_validated_object();
		p_contacts.set(p_node, made);
	}

	// A sighting after a sound, a hit, or a callout still costs a reaction, a shorter one.
	const bool lost = _age(now, contact_seen_at.real(contact)) > LOST_AFTER;
	const bool heard = contact_heard.boolean(contact);
	const bool fresh = !contact_visible.boolean(contact) && (lost || heard);
	if (fresh) {
		double alert = 1.0;
		if (heard && !lost) {
			alert = contact_sound.boolean(contact) ? SOUND_REACTION : ALERT_REACTION;
		}
		contact_noticed_at.write(contact, now);
		const double reaction = t.difficulty->call(SNAME("roll_reaction"));
		contact_react_at.write(contact, now + reaction * alert * _surprise(t, p_node));
		if (t.squad) {
			t.squad->call(SNAME("note_fight"));
		}
	}

	contact_visible.write(contact, true);
	contact_heard.write(contact, false);
	_refresh(t, contact, p_node);
	if (t.squad) {
		_squad_post(t, t.squad, contact);
	}
	if (fresh) {
		Object *calls = pilot_calls.object(t.pilot);
		if (calls) {
			calls->call(SNAME("on_sighting"), contact);
		}
	}
}

void HeroBotPilot::_look_at_deployable(Tick &t, Dictionary &p_deployables, Node3D *p_node) {
	const double now = t.now;
	Object *contact = p_deployables.get(p_node, Variant()).get_validated_object();
	const bool in_view = _in_view(t, p_node->get_global_position());
	if (!in_view || !_sees(t, p_node)) {
		if (contact) {
			contact_visible.write(contact, false);
		}
		return;
	}

	Variant made;
	if (!contact) {
		made = _new_contact(p_node);
		contact = made.get_validated_object();
		contact_deployable.write(contact, true);
		p_deployables.set(p_node, made);
	}

	if (!contact_visible.boolean(contact) && _age(now, contact_seen_at.real(contact)) > LOST_AFTER) {
		contact_noticed_at.write(contact, now);
		const double reaction = t.difficulty->call(SNAME("roll_reaction"));
		contact_react_at.write(contact, now + reaction);
	}

	contact_visible.write(contact, true);
	_refresh(t, contact, p_node);
}

void HeroBotPilot::_feel_hits(Tick &t, Dictionary &p_contacts, const Array &p_candidates) {
	const double now = t.now;
	const int64_t window_ms = (int64_t)(HIT_NOTICE * 1000.0);
	const Dictionary hits = t.body->call(SNAME("recent_hits"), window_ms);
	Dictionary hit_seen = senses_hit_seen.read(t.senses);
	const Array peers = hits.keys();
	for (int i = 0; i < peers.size(); i++) {
		const Variant peer = peers[i];
		const int64_t stamp = hits[peer];
		const int64_t peer_id = peer;
		if ((int64_t)hit_seen.get(peer_id, 0) == stamp) {
			continue;
		}

		hit_seen.set(peer_id, stamp);
		const Variant shooter_value = t.body->call(SNAME("player_by_peer"), peer_id);
		Node3D *shooter = _node3d(shooter_value);
		if (!shooter || !p_candidates.has(shooter_value)) {
			continue;
		}

		Object *contact = p_contacts.get(shooter, Variant()).get_validated_object();
		if (!contact) {
			const Variant made = _new_contact(shooter);
			contact = made.get_validated_object();
			p_contacts.set(shooter, made);
		}

		contact_hurt_at.write(contact, now);
		if (contact_visible.boolean(contact)) {
			continue;
		}

		// The bot feels the hit and the rough side, not the exact spot.
		const double x = VU::randf_range(-1.0, 1.0);
		const double z = VU::randf_range(-1.0, 1.0);
		const Vector3 spread(x, 0.0, z);
		contact_position.write(contact, shooter->get_global_position() + spread * FELT_SPREAD);
		contact_velocity.write(contact, Vector3());
		contact_seen_at.write(contact, now);
		contact_heard.write(contact, true);
	}
}

void HeroBotPilot::_hear_shots(Tick &t, Dictionary &p_contacts, const Array &p_candidates) {
	const double now = t.now;
	if (ears.is_null()) {
		return;
	}
	const Array shots = ears->call(SNAME("since"), senses_heard_since.real(t.senses));
	senses_heard_since.write(t.senses, now);
	for (int i = 0; i < shots.size(); i++) {
		const Array shot = shots[i];
		const Variant shooter_value = shot[0];
		const Vector3 spot = shot[1];
		if (!p_candidates.has(shooter_value)) {
			continue;
		}
		Node3D *shooter = _node3d(shooter_value);
		if (!shooter) {
			continue;
		}

		const double gap = t.at.distance_to(spot);
		if (gap > tuning_shot_hear_range.real(t.tuning)) {
			continue;
		}

		Object *contact = p_contacts.get(shooter, Variant()).get_validated_object();
		if (contact && (contact_visible.boolean(contact) || _age(now, contact_seen_at.real(contact)) < SENSES_PERIOD)) {
			continue;
		}

		if (!_notices(t, shooter, 1.0, false)) {
			continue;
		}

		_hear(t, p_contacts, shooter, spot, HEARD_SPREAD);
	}
}

void HeroBotPilot::_hear_steps(Tick &t, Dictionary &p_contacts, const Array &p_candidates) {
	const double now = t.now;
	Object *tuning = t.tuning;
	const Vector3 at = t.at;
	const double step_hear_range = tuning_step_hear_range.real(tuning);
	const double reach_squared = step_hear_range * step_hear_range;
	for (int i = 0; i < p_candidates.size(); i++) {
		Node3D *node = _node3d(p_candidates[i]);
		if (!node || !is_character.test(node)) {
			continue;
		}

		if ((double)node->get_global_position().distance_squared_to(at) > reach_squared) {
			continue;
		}

		CharacterBody3D *hero = Object::cast_to<CharacterBody3D>(node);
		const Vector3 velocity = hero ? hero->get_velocity() : (Vector3)node->get(SNAME("velocity"));
		const double flat = Vector2(velocity.x, velocity.z).length();
		if (flat < tuning_step_speed.real(tuning) || VU::absf(velocity.y) > STEP_AIR_SPEED) {
			continue;
		}

		if (character.is_concealed(node)) {
			continue;
		}

		Object *contact = p_contacts.get(node, Variant()).get_validated_object();
		if (contact && (contact_visible.boolean(contact) || _age(now, contact_seen_at.real(contact)) < SENSES_PERIOD)) {
			continue;
		}

		// Steps give a rough side once per roll, so running steps never track an enemy through a wall.
		if (!_notices(t, node, tuning_step_hearing.real(tuning), true)) {
			continue;
		}

		_hear(t, p_contacts, node, node->get_global_position(), STEP_SPREAD);
	}
}

void HeroBotPilot::_hear(Tick &t, Dictionary &p_contacts, Node3D *p_node, const Vector3 &p_spot, double p_spread) {
	Object *contact = p_contacts.get(p_node, Variant()).get_validated_object();
	if (!contact) {
		const Variant made = _new_contact(p_node);
		contact = made.get_validated_object();
		p_contacts.set(p_node, made);
	}

	const double x = VU::randf_range(-1.0, 1.0);
	const double z = VU::randf_range(-1.0, 1.0);
	const Vector3 offset(x, 0.0, z);
	const Vector3 position = p_spot + offset * p_spread;
	contact_position.write(contact, position);
	contact_velocity.write(contact, Vector3());
	contact_seen_at.write(contact, t.now);
	contact_heard.write(contact, true);
	contact_sound.write(contact, true);
	contact_visible.write(contact, false);
	if (t.squad) {
		_squad_track(t, t.squad, p_node, contact_position.vector3(contact));
	}
}

bool HeroBotPilot::_notices(Tick &t, Node3D *p_node, double p_share, bool p_once) {
	const double now = t.now;
	const int64_t key = _id_of(p_node);
	Dictionary ear_rolls = senses_ears.read(t.senses);
	const Vector2 held = ear_rolls.get(key, Vector2(-Math::INF, 0.0));
	if (now < (double)held.x) {
		return (double)held.y > 0.5 && !p_once;
	}

	Object *tuning = t.tuning;
	double chance = difficulty_hearing.real(t.difficulty) * p_share;
	if (_busy_for_sounds(t)) {
		chance *= tuning_hearing_busy.real(tuning);
	}

	const bool heard = VU::randf() < chance;
	if (ear_rolls.size() >= EAR_LIMIT) {
		ear_rolls.clear();
	}

	ear_rolls.set(key, Vector2(now + tuning_ear_hold.real(tuning), heard ? 1.0 : 0.0));
	return heard;
}

double HeroBotPilot::_surprise(Tick &t, Node3D *p_node) {
	Vector3 to = p_node->get_global_position() - t.at;
	Vector3 facing = _aim_forward(t);
	to.y = 0.0;
	facing.y = 0.0;
	if (to.length_squared() < 0.01 || facing.length_squared() < 0.0001) {
		return 1.0;
	}
	const double off = VU::clampf(VU::rad_to_deg(facing.angle_to(to)) / SURPRISE_ANGLE, 0.0, 1.0);
	return 1.0 + off * difficulty_surprise.real(t.difficulty);
}

// BotSenses._revealed(): StatusContainer.is_revealed() and is_marked() return _revealed and _marked.
bool HeroBotPilot::_revealed(Tick &t, Node3D *p_node) {
	if (!is_character.test(p_node)) {
		return false;
	}
	Object *statuses = hero_status.object(p_node);
	if (!statuses) {
		return false;
	}
	if (status_revealed.boolean(statuses) && statuses->call(SNAME("reveals_to"), t.body).booleanize()) {
		return true;
	}
	if (t.body->call(SNAME("senses_through_walls"), p_node).booleanize()) {
		return true;
	}
	return status_marked.boolean(statuses) && statuses->call(SNAME("marks_for"), t.body).booleanize();
}

bool HeroBotPilot::_check_glint(Tick &t, Node3D *p_node) {
	if (!is_character.test(p_node)) {
		return false;
	}
	Object *sniper = hero_body.object(p_node);
	if (!is_sniper.test(sniper)) {
		return false;
	}
	const Vector3 eye = _eye(t);
	if (!sniper->call(SNAME("scope_faces"), eye).booleanize()) {
		return false;
	}
	const Vector3 lens = sniper->call(SNAME("lens_point"));
	if (!_in_view(t, lens) || !_clear_line(t, eye, lens)) {
		return false;
	}
	t.pilot->call(SNAME("note_glint"), p_node, lens);
	return true;
}

void HeroBotPilot::_know(Tick &t, Dictionary &p_contacts, Node3D *p_node) {
	Object *contact = p_contacts.get(p_node, Variant()).get_validated_object();
	if (!contact) {
		const Variant made = _new_contact(p_node);
		contact = made.get_validated_object();
		p_contacts.set(p_node, made);
	}
	_refresh(t, contact, p_node);
	contact_visible.write(contact, false);
	contact_heard.write(contact, true);
	if (t.squad) {
		_squad_track(t, t.squad, p_node, contact_position.vector3(contact));
	}
}

void HeroBotPilot::_hear_squad(Tick &t, Dictionary &p_contacts) {
	if (!t.squad) {
		return;
	}
	const Array heard = _squad_heard(t, t.squad);
	for (int i = 0; i < heard.size(); i++) {
		Object *call_in = heard[i].get_validated_object();
		const Variant node = contact_node.read(call_in);
		if (!_valid(node)) {
			continue;
		}

		Object *contact = p_contacts.get(node, Variant()).get_validated_object();
		const double call_seen_at = contact_seen_at.real(call_in);
		if (contact && (contact_visible.boolean(contact) || contact_seen_at.real(contact) >= call_seen_at)) {
			continue;
		}

		if (!contact) {
			const Variant made = _new_contact(node);
			contact = made.get_validated_object();
			p_contacts.set(node, made);
		}

		contact_position.write(contact, contact_position.read(call_in));
		contact_velocity.write(contact, contact_velocity.read(call_in));
		contact_health.write(contact, contact_health.read(call_in));
		contact_seen_at.write(contact, call_seen_at);
		contact_heard.write(contact, true);
		contact_visible.write(contact, false);
	}
}

void HeroBotPilot::_forget(Tick &t) {
	const double now = t.now;
	// A freed enemy stays a key, and a typed read of a freed node errors.
	for (int pass = 0; pass < 2; pass++) {
		Dictionary known = pass == 0 ? senses_contacts.read(t.senses) : senses_deployables.read(t.senses);
		const Array keys = known.keys();
		for (int i = 0; i < keys.size(); i++) {
			const Variant key = keys[i];
			if (!_valid(key)) {
				known.erase(key);
				continue;
			}

			Object *contact = known[key].get_validated_object();
			const bool gone = !_is_valid_enemy(t, contact_node.read(contact));
			if (gone || (!contact_visible.boolean(contact) && _age(now, contact_seen_at.real(contact)) > MEMORY)) {
				known.erase(key);
			}
		}
	}
}

void HeroBotPilot::_refresh(Tick &t, Object *p_contact, Node3D *p_node) {
	contact_position.write(p_contact, p_node->get_global_position());
	contact_seen_at.write(p_contact, t.now);
	contact_sound.write(p_contact, false);
	CharacterBody3D *mover = Object::cast_to<CharacterBody3D>(p_node);
	contact_velocity.write(p_contact, mover ? mover->get_velocity() : Vector3());
	const bool hero = is_character.test(p_node);
	contact_health.write(p_contact, hero ? character.health_fraction(p_node) : 1.0);
}

// BotSenses.recent().
Array HeroBotPilot::_recent(Tick &t, double p_seconds) {
	Array found;
	const double now = t.now;
	const Array values = Dictionary(senses_contacts.read(t.senses)).values();
	for (int i = 0; i < values.size(); i++) {
		Object *contact = values[i].get_validated_object();
		if (contact_visible.boolean(contact) || _age(now, contact_seen_at.real(contact)) <= p_seconds) {
			found.push_back(values[i]);
		}
	}
	return found;
}

// BotContact.guess().
Vector3 HeroBotPilot::_guess(Object *p_contact, double p_now, double p_reach) {
	const double ahead = VU::clampf(_age(p_now, contact_seen_at.real(p_contact)), 0.0, p_reach);
	const Vector3 velocity = contact_velocity.vector3(p_contact);
	return contact_position.vector3(p_contact) + Vector3(velocity.x, 0.0, velocity.z) * ahead;
}

#pragma endregion

#pragma region BotTargeting

void HeroBotPilot::_choose(Tick &t) {
	Object *pilot = t.pilot;
	Object *targeting = pilot_targeting.object(pilot);
	if (!targeting) {
		return;
	}
	Object *target = pilot_target.object(pilot);
	if (target && !_valid(contact_node.read(target))) {
		target = nullptr;
	}

	const double now = t.now;
	Object *best = nullptr;
	double best_score = -Math::INF;
	double current_score = -Math::INF;
	Object *focus = t.squad ? _squad_focus(t, t.squad) : nullptr;
	Object *sniper = t.squad ? _squad_sniper_for(t, t.squad) : nullptr;
	const Dictionary peel = _read_peel(t);
	// primary_reach() only reads the kit in hand, which no step of the pick changes.
	const double reach = pilot->call(SNAME("primary_reach"));
	Object *keep = pilot_target.object(pilot);
	const Array values = Dictionary(senses_contacts.read(t.senses)).values();
	for (int i = 0; i < values.size(); i++) {
		Object *contact = values[i].get_validated_object();
		const bool hurting = now - contact_hurt_at.real(contact) < UNDER_FIRE_TIME;
		const bool hunted = sniper && contact_node.object(contact) == sniper;
		if (!contact_visible.boolean(contact) && _age(now, contact_seen_at.real(contact)) > TARGET_MEMORY && !hurting && !hunted) {
			continue;
		}

		const double score = _score_of(t, contact, hurting, focus, sniper, reach, peel, keep);
		if (contact == target) {
			current_score = score;
		}

		if (score > best_score) {
			best_score = score;
			best = contact;
		}
	}

	// Deployables in sight join while the bot cares to break them. Any other deployable waits until the
	// gun reaches it, so no bot shoots at a pool across the map.
	const Array spotted_values = Dictionary(senses_deployables.read(t.senses)).values();
	for (int i = 0; i < spotted_values.size(); i++) {
		Object *spotted = spotted_values[i].get_validated_object();
		const Variant node_value = contact_node.read(spotted);
		if (!contact_visible.boolean(spotted) || !_valid(node_value)) {
			continue;
		}

		Node3D *node = _node3d(node_value);
		const int kind = deployables->call(SNAME("weight"), node_value, pilot);
		const bool far = (double)t.at.distance_to(contact_position.vector3(spotted)) > reach;
		if (kind == WEIGHT_MINOR && far) {
			continue;
		}

		if (!node || !_cares_about(t, targeting, node, kind)) {
			continue;
		}

		const double deploy_score = _score_of(t, spotted, false, focus, sniper, reach, peel, keep) + _deployable_bonus(t, kind);
		if (spotted == target) {
			current_score = deploy_score;
		}

		if (deploy_score > best_score) {
			best_score = deploy_score;
			best = spotted;
		}
	}

	pilot_target.write(pilot, _held(target));
	if (best == target) {
		return;
	}

	if (target && current_score > -Math::INF && best_score < current_score + SWITCH_MARGIN) {
		return;
	}

	if (target && contact_visible.boolean(target) && best && contact_visible.boolean(best)) {
		const double react = (double)t.difficulty->call(SNAME("roll_reaction")) * SWITCH_REACTION;
		contact_react_at.write(best, VU::maxf(contact_react_at.real(best), now + react));
	}

	pilot_target.write(pilot, _held(best));
}

// BotTargeting.score_of(). p_keep is pilot.target as score_of reads it (the target before the pick).
double HeroBotPilot::_score_of(Tick &t, Object *p_contact, bool p_hurting, Object *p_focus, Object *p_sniper, double p_reach, const Dictionary &p_peel, Object *p_keep) {
	Object *tuning = t.tuning;
	Object *difficulty = t.difficulty;
	const Vector3 position = contact_position.vector3(p_contact);
	const double distance = t.at.distance_to(position);
	const double close = VU::exp(-distance / VU::maxf(tuning_target_near.real(tuning), 1.0));
	double score = close * tuning_target_close.real(tuning);
	if (p_hurting) {
		score += tuning_target_hurting.real(tuning) + close * tuning_target_hurting_close.real(tuning);
	}

	// An enemy who takes a big share of the health turns the bot around, more so with game sense.
	const double tactics_sense = difficulty_tactics_sense.real(difficulty);
	const double sense = VU::lerpf(F(0.5), F(1.0), tactics_sense);
	const Variant node_value = contact_node.read(p_contact);
	Object *pain = pilot_pain.object(t.pilot);
	const double pain_share = pain ? (double)pain->call(SNAME("from_node"), node_value) : 0.0;
	score += pain_share * tuning_target_pain.real(tuning) * sense;
	Object *node = node_value.get_validated_object();
	if (is_character.test(node)) {
		const int64_t peer_id = character.get_peer_id(node);
		const double peel = p_peel.get(peer_id, 0.0);
		score += VU::minf(peel, PEEL_CAP) * tuning_target_peel.real(tuning) * tactics_sense;
		// The member sent after a Sniper goes for the Sniper.
		if (t.squad && p_sniper == node) {
			score += tuning_target_sniper.real(tuning);
		}
	}

	// A hurt enemy is worth finishing, more so up close.
	const double focus_low = difficulty_focus_low.real(difficulty);
	score += (1.0 - contact_health.real(p_contact)) * tuning_target_low.real(tuning) * focus_low * VU::lerpf(F(0.5), F(1.0), close);
	if (p_focus && node == p_focus) {
		score += tuning_target_focus.real(tuning) * focus_low;
	}

	if (distance > p_reach) {
		score -= tuning_target_out_of_reach.real(tuning);
	}

	const bool visible = contact_visible.boolean(p_contact);
	score += visible ? SEEN_BONUS : -UNSEEN_LOSS;
	// A sound comes after an enemy in sight.
	if (contact_sound.boolean(p_contact) && !visible) {
		score -= tuning_target_heard.real(tuning);
	}
	const Vector3 to = position - t.at;
	const Vector3 facing = _aim_forward(t);
	if (to.length_squared() > 0.01) {
		const double turn = Vector3(facing.x, 0.0, facing.z).angle_to(Vector3(to.x, 0.0, to.z));
		score -= turn / Math::PI * TURN_LOSS;
	}

	if (p_contact == p_keep) {
		score += tuning_target_keep.real(tuning);
	}

	return score;
}

Dictionary HeroBotPilot::_read_peel(Tick &t) {
	Object *targeting = pilot_targeting.object(t.pilot);
	Dictionary peel = targeting_peel.read(targeting);
	peel.clear();
	if (!t.squad) {
		return peel;
	}

	Object *tuning = t.tuning;
	const Vector3 at = t.at;
	const int64_t window_ms = (int64_t)(PEEL_TIME * 1000.0);
	const Array allies = _squad_allies(t, t.squad);
	for (int i = 0; i < allies.size(); i++) {
		Node3D *ally = _node3d(allies[i]);
		if (!ally) {
			continue;
		}
		const bool calls = character.is_critical(ally) || _squad_asks_of(t.squad, ally) >= 0;
		const double reach = calls ? tuning_call_reach.real(tuning) : tuning_peel_range.real(tuning);
		if ((double)ally->get_global_position().distance_to(at) > reach) {
			continue;
		}

		const double share = calls ? tuning_critical_peel.real(tuning) : 1.0;
		const Dictionary hits = ally->call(SNAME("recent_hits"), window_ms);
		const Array peers = hits.keys();
		for (int j = 0; j < peers.size(); j++) {
			const int64_t peer_id = peers[j];
			peel.set(peer_id, (double)peel.get(peer_id, 0.0) + share);
		}
	}
	return peel;
}

bool HeroBotPilot::_cares_about(Tick &t, Object *p_targeting, Node3D *p_node, int p_kind) {
	const double now = t.now;
	const int64_t key = (int64_t)((uint64_t)_id_of(p_node) * 4u + (uint64_t)(int64_t)p_kind);
	Dictionary interest = targeting_interest.read(p_targeting);
	const Variant held = interest.get(key, Variant());
	if (held.get_type() == Variant::ARRAY) {
		const Array pair = held;
		if (now < (double)pair[0]) {
			return pair[1].booleanize();
		}
	}

	const double chance = deployables->call(SNAME("chance"), difficulty_deployable_focus.real(t.difficulty), p_kind);
	const bool cares = VU::randf() < chance;
	if (interest.size() >= INTEREST_LIMIT) {
		interest.clear();
	}

	Array pair;
	pair.push_back(now + tuning_deploy_interest_time.real(t.tuning));
	pair.push_back(cares);
	interest.set(key, pair);
	return cares;
}

double HeroBotPilot::_deployable_bonus(Tick &t, int p_kind) {
	Object *tuning = t.tuning;
	switch (p_kind) {
		case WEIGHT_MAIN:
			return tuning_target_main_deployable.real(tuning);
		case WEIGHT_PROBLEM:
			return -tuning_target_problem_deployable.real(tuning);
		default:
			return -tuning_target_minor_deployable.real(tuning);
	}
}

#pragma endregion

#pragma region BotSituation

void HeroBotPilot::_situation_tick(Tick &t, double p_delta) {
	Object *situation = pilot_situation.object(t.pilot);
	if (!situation) {
		return;
	}
	const double left = situation_left.real(situation) - p_delta;
	if (left > 0.0) {
		situation_left.write(situation, left);
		return;
	}
	situation_left.write(situation, SITUATION_PERIOD);

	Object *tuning = t.tuning;
	const Vector3 at = t.at;
	int64_t allies_near = 0;
	int64_t others = 0;
	// Human allies count like bots, so a bot next to a player never feels alone.
	if (t.squad) {
		const double ally_near_range = tuning_ally_near_range.real(tuning);
		const Array allies = _squad_allies(t, t.squad);
		for (int i = 0; i < allies.size(); i++) {
			Node3D *ally = _node3d(allies[i]);
			others += 1;
			if (ally && (double)ally->get_global_position().distance_to(at) <= ally_near_range) {
				allies_near += 1;
			}
		}
	}

	int64_t enemies_near = 0;
	const double now = t.now;
	const double enemy_near_range = tuning_enemy_near_range.real(tuning);
	const Array recent = _recent(t, SEEN_TIME);
	for (int i = 0; i < recent.size(); i++) {
		if ((double)_guess(recent[i].get_validated_object(), now, GUESS_AHEAD).distance_to(at) <= enemy_near_range) {
			enemies_near += 1;
		}
	}

	const int64_t pressure = enemies_near - (allies_near + 1);
	const bool alone = others > 0 && allies_near == 0;
	// Bold bots shrug off part of the odds, scared ones feel them more, and dull bots barely notice.
	double raw = (double)MAX(pressure, (int64_t)0) * tuning_caution_per_enemy.real(tuning);
	if (alone) {
		raw += tuning_caution_alone.real(tuning);
	}

	Object *personality = pilot_personality.object(t.pilot);
	const double temper = VU::lerpf(F(1.2), F(0.5), personality ? personality_aggression.real(personality) : 0.0);
	const double sense = VU::lerpf(F(0.35), F(1.25), difficulty_tactics_sense.real(t.difficulty));
	situation_allies_near.write(situation, allies_near);
	situation_enemies_near.write(situation, enemies_near);
	situation_pressure.write(situation, pressure);
	situation_alone.write(situation, alone);
	situation_caution.write(situation, VU::clampf(raw * temper * sense, 0.0, 1.0));
}

#pragma endregion

#pragma region BotSquad

void HeroBotPilot::_squad_update(Tick &t, Object *p_squad) {
	const int64_t frame = (int64_t)Engine::get_singleton()->get_physics_frames();
	if (squad_frame.integer(p_squad) == frame) {
		return;
	}

	squad_frame.write(p_squad, frame);
	const double now = t.now;
	// A freed enemy stays a key, and a typed read of a freed node errors.
	Dictionary calls = squad_calls.read(p_squad);
	const Array call_keys = calls.keys();
	for (int i = 0; i < call_keys.size(); i++) {
		const Variant key = call_keys[i];
		if (!_valid(key)) {
			calls.erase(key);
			continue;
		}
		Object *callout = calls[key].get_validated_object();
		if (_age(now, contact_seen_at.real(callout)) > CALLOUT_LIFE) {
			calls.erase(key);
		}
	}

	Dictionary tracks = squad_tracks.read(p_squad);
	const Array track_keys = tracks.keys();
	for (int i = 0; i < track_keys.size(); i++) {
		if (!_valid(track_keys[i])) {
			tracks.erase(track_keys[i]);
		}
	}

	Array asks = squad_asks.read(p_squad);
	for (int index = asks.size() - 1; index > -1; index--) {
		const Array ask = asks[index];
		if (!_valid(ask[0]) || now > (double)ask[2]) {
			asks.remove_at(index);
		}
	}

	if (now - squad_humans_at.real(p_squad) >= HUMAN_PERIOD) {
		p_squad->call(SNAME("_read_humans"), now);
	}
}

void HeroBotPilot::_squad_post(Tick &t, Object *p_squad, Object *p_contact) {
	const Variant node = contact_node.read(p_contact);
	if (!_valid(node)) {
		return;
	}

	Dictionary calls = squad_calls.read(p_squad);
	Object *callout = calls.get(node, Variant()).get_validated_object();
	if (!callout) {
		const Variant made = _new_contact(node);
		callout = made.get_validated_object();
		calls.set(node, made);
	}

	const double now = t.now;
	const Vector3 position = contact_position.vector3(p_contact);
	contact_position.write(callout, position);
	contact_velocity.write(callout, contact_velocity.read(p_contact));
	contact_health.write(callout, contact_health.read(p_contact));
	contact_seen_at.write(callout, now);
	contact_heard.write(callout, true);
	squad_last_call.write(p_squad, now);
	_squad_track(t, p_squad, node, position);
}

void HeroBotPilot::_squad_track(Tick &t, Object *p_squad, const Variant &p_node, const Vector3 &p_spot) {
	if (!is_character.test(p_node)) {
		return;
	}
	Dictionary tracks = squad_tracks.read(p_squad);
	tracks.set(p_node, Vector4(p_spot.x, p_spot.y, p_spot.z, t.now));
}

Array HeroBotPilot::_squad_heard(Tick &t, Object *p_squad) {
	Array found;
	const double now = t.now;
	const Array values = Dictionary(squad_calls.read(p_squad)).values();
	for (int i = 0; i < values.size(); i++) {
		const double age = _age(now, contact_seen_at.real(values[i].get_validated_object()));
		if (age >= CALLOUT_DELAY && age <= CALLOUT_LIFE) {
			found.push_back(values[i]);
		}
	}
	return found;
}

Array HeroBotPilot::_squad_humans(Object *p_squad) {
	Array found;
	const Array humans = squad_humans.read(p_squad);
	for (int i = 0; i < humans.size(); i++) {
		Node *human = Object::cast_to<Node>(humans[i].get_validated_object());
		if (human && human->is_inside_tree() && !hero_is_dead.boolean(human)) {
			found.push_back(humans[i]);
		}
	}
	return found;
}

Array HeroBotPilot::_squad_allies(Tick &t, Object *p_squad) {
	Array found = _squad_humans(p_squad);
	const Array members = squad_members.read(p_squad);
	for (int i = 0; i < members.size(); i++) {
		Object *member = members[i].get_validated_object();
		if (!member || member == t.pilot) {
			continue;
		}
		// BotPilot.alive().
		const Variant body = pilot_body.read(member);
		if (_valid(body) && !hero_is_dead.boolean(body.get_validated_object())) {
			found.push_back(body);
		}
	}
	return found;
}

int64_t HeroBotPilot::_squad_asks_of(Object *p_squad, Object *p_ally) {
	const Array asks = squad_asks.read(p_squad);
	for (int i = 0; i < asks.size(); i++) {
		const Array ask = asks[i];
		if (_valid(ask[0]) && ask[0].get_validated_object() == p_ally) {
			return ask[1];
		}
	}
	return -1;
}

Object *HeroBotPilot::_squad_focus(Tick &t, Object *p_squad) {
	Object *best = nullptr;
	double best_health = 0.999;
	const double now = t.now;
	const Array values = Dictionary(squad_calls.read(p_squad)).values();
	for (int i = 0; i < values.size(); i++) {
		Object *callout = values[i].get_validated_object();
		if (_age(now, contact_seen_at.real(callout)) > CALLOUT_DELAY * FOCUS_AGE) {
			continue;
		}
		const double health = contact_health.real(callout);
		if (health < best_health) {
			best_health = health;
			best = contact_node.object(callout);
		}
	}
	return best;
}

Object *HeroBotPilot::_squad_sniper_for(Tick &t, Object *p_squad) {
	if (squad_sniper_hunter.object(p_squad) != t.pilot || t.now >= squad_sniper_until.real(p_squad)) {
		return nullptr;
	}
	Object *sniper = squad_sniper.object(p_squad);
	if (!sniper || hero_is_dead.boolean(sniper)) {
		return nullptr;
	}
	return sniper;
}

#pragma endregion

void HeroBotPilot::_bind_methods() {
	ClassDB::bind_method(D_METHOD("setup", "pilot", "classes"), &HeroBotPilot::setup);
	ClassDB::bind_method(D_METHOD("tick", "delta"), &HeroBotPilot::tick);
	ClassDB::bind_method(D_METHOD("choose_target"), &HeroBotPilot::choose_target);
}
