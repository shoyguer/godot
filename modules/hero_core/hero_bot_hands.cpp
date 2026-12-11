/**************************************************************************/
/*  hero_bot_hands.cpp                                                    */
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

#include "hero_bot_hands.h"

#include "hero_body_core.h"
#include "hero_bot_aim.h"
#include "hero_bot_legs.h"
#include "hero_skill_loadout_core.h"

#include "core/config/engine.h"
#include "core/object/class_db.h"
#include "core/os/time.h"
#include "core/variant/variant_utility.h"
#include "scene/3d/node_3d.h"
#include "scene/3d/physics/character_body_3d.h"

// Each routine below is the routine of the same name in bot_hands.gd (or the BotPilot, BotSkillPlan,
// BotDifficulty, BotContact, HeroInput, Skill or SkillLoadout method it names), line for line. The math
// goes through VariantUtilityFunctions (the functions behind the GDScript utilities, so randf() and
// randf_range() draw from the same global generator), GDScript `float` values are doubles, vectors hold
// real_t, and each vector-scalar product is its own step. Variables of BotHands are written when the
// script writes them, so a callback into the game always sees the same state.
using VU = VariantUtilityFunctions;

static const Vector3 UP(0, 1, 0);
static const Vector3 VECTOR3_INF(Math::INF, Math::INF, Math::INF);

// is_instance_valid() of GDScript.
static bool _valid(const Variant &p_value) {
	return p_value.get_type() == Variant::OBJECT && p_value.get_validated_object() != nullptr;
}

static Node3D *_node3d(const Variant &p_value) {
	return Object::cast_to<Node3D>(p_value.get_validated_object());
}

// An object as GDScript holds it: null is a plain null.
static Variant _held(Object *p_object) {
	return p_object ? Variant(p_object) : Variant();
}

// True when p_object runs exactly p_script, not a script extending it.
static bool _runs_exactly(const Object *p_object, const Ref<Script> &p_script) {
	if (!p_object || p_script.is_null()) {
		return false;
	}
	ScriptInstance *instance = p_object->get_script_instance();
	return instance && instance->get_script() == p_script.ptr();
}

#pragma region Setup

void HeroBotHands::setup(Object *p_hands, const Dictionary &p_classes) {
	ERR_FAIL_NULL(p_hands);
	hands_id = p_hands->get_instance_id();
	hands_script = p_classes.get("BotHands", Variant());
	bot_pilot = p_classes.get("BotPilot", Variant());
	loadout_script = p_classes.get("SkillLoadout", Variant());
	hero_input_script = p_classes.get("HeroInput", Variant());
	character_script = p_classes.get("Character", Variant());
	character_gd = hero_gdscript(character_script);
	is_character.set_type(character_script);
	deployables_aim_point.set_script(p_classes.get("BotDeployables", Variant()));
	ERR_FAIL_COND_MSG(hands_script.is_null() || bot_pilot.is_null(), "HeroBotHands needs the BotHands and BotPilot scripts.");

	// Enums by name, so a reordered enum still reaches the core.
	auto enum_value = [](const Ref<Script> &p_script, const char *p_enum, const char *p_key, int64_t &r_value) {
		if (p_script.is_null()) {
			return;
		}
		bool valid = false;
		const Variant values = p_script->get(StringName(p_enum), &valid);
		if (!valid || values.get_type() != Variant::DICTIONARY) {
			return;
		}
		const Variant value = Dictionary(values).get(StringName(p_key), Variant());
		if (value.get_type() == Variant::INT) {
			r_value = value;
		}
	};
	enum_value(hands_script, "Phase", "IDLE", phase_idle);
	enum_value(hands_script, "Phase", "AIM", phase_aim);
	enum_value(hands_script, "Phase", "HOLD", phase_hold);
	enum_value(hands_script, "Phase", "CONFIRM", phase_confirm);
	enum_value(hands_script, "Phase", "SECOND", phase_second);
	enum_value(hands_script, "Phase", "PLACE", phase_place);
	enum_value(hands_script, "Phase", "RECOVER", phase_recover);
	enum_value(hands_script, "Phase", "ROUTINE", phase_routine);
	enum_value(hands_script, "Phase", "STEER", phase_steer);
	const Ref<Script> use_script = p_classes.get("BotSkillUse", Variant());
	enum_value(use_script, "Press", "TAP", press_tap);
	enum_value(use_script, "Press", "HOLD", press_hold);
	enum_value(use_script, "Press", "CONFIRM", press_confirm);
	enum_value(use_script, "Press", "TWICE", press_twice);
	enum_value(use_script, "Press", "CONFIRM_SECONDARY", press_confirm_secondary);
	enum_value(use_script, "Aim", "TARGET", aim_target);
	enum_value(use_script, "Aim", "TARGET_FEET", aim_target_feet);
	enum_value(use_script, "Aim", "SELF", aim_self);
	enum_value(use_script, "Aim", "AWAY", aim_away);
	enum_value(use_script, "Aim", "SIDE", aim_side);
	enum_value(use_script, "Aim", "ALLY", aim_ally);
	enum_value(use_script, "Aim", "PATH", aim_path);
	enum_value(use_script, "Aim", "ALLY_FEET", aim_ally_feet);
	enum_value(use_script, "Aim", "SELF_FEET", aim_self_feet);
	enum_value(use_script, "Aim", "THREAT_FLOOR", aim_threat_floor);
	enum_value(use_script, "Use", "ATTACK", use_attack);
	enum_value(use_script, "Use", "ESCAPE", use_escape);
	enum_value(use_script, "Use", "SUPPORT", use_support);
	enum_value(use_script, "Use", "MOBILITY", use_mobility);
	const Ref<Script> skill_script = p_classes.get("Skill", Variant());
	enum_value(skill_script, "Slot", "PRIMARY", slot_primary);
	enum_value(skill_script, "Slot", "SECONDARY", slot_secondary);
	action_names.clear();
	if (skill_script.is_valid()) {
		const Array names = skill_script->get(SNAME("ACTION_NAMES"));
		for (int i = 0; i < names.size(); i++) {
			action_names.push_back(names[i]);
		}
	}

	// The constants of the scripts, so a tuned constant reaches the core too.
	auto real = [](const Ref<Script> &p_script, const char *p_name, double &r_value) {
		if (p_script.is_null()) {
			return;
		}
		bool valid = false;
		const Variant value = p_script->get(StringName(p_name), &valid);
		if (valid && (value.get_type() == Variant::FLOAT || value.get_type() == Variant::INT)) {
			r_value = value;
		}
	};
	real(hands_script, "AIM_TIMEOUT", aim_timeout);
	real(hands_script, "AIM_CONE", aim_cone);
	real(hands_script, "CONFIRM_DELAY", confirm_delay);
	real(hands_script, "PLACE_WAIT", place_wait);
	real(hands_script, "SELF_FEET_REACH", self_feet_reach);
	real(hands_script, "RECOVER_TIME", recover_time);
	real(hands_script, "CHECK_PERIOD", check_period);
	real(hands_script, "HESITATION_RESET", hesitation_reset);
	real(hands_script, "LOOK_REACH", look_reach);
	real(hands_script, "THREAT_FLOOR_REACH", threat_floor_reach);
	real(hands_script, "STEER_GRACE", steer_grace);
	real(hands_script, "UNFIT_CLOSE", unfit_close);
	real(hands_script, "TRIGGER_GRACE", trigger_grace);
	real(hands_script, "FAILED_ROLL_REST", failed_roll_rest);
	{
		bool valid = false;
		const Variant value = hands_script->get(SNAME("RELOAD_ACTION"), &valid);
		if (valid && (value.get_type() == Variant::STRING_NAME || value.get_type() == Variant::STRING)) {
			reload_action = value;
		}
	}
	real(bot_pilot, "CHEST_Y", chest_y);
	real(bot_pilot, "UNDER_FIRE_TIME", under_fire_time);
	real(bot_pilot, "NEAR_COUNT_AGE", near_count_age);
	real(bot_pilot, "NEAR_COUNT_GUESS", near_count_guess);
	real(character_script, "CAM_STAND_Y", cam_stand_y);
	real(p_classes.get("BotAim", Variant()), "RESPONSE", aim_response);
}

bool HeroBotHands::_begin(Call &r_call) {
	Call &c = r_call;
	c.hands = ObjectDB::get_instance(hands_id);
	if (!c.hands) {
		return false;
	}
	c.pilot = hands_pilot.object(c.hands);
	if (!c.pilot) {
		return false;
	}
	// A pilot always has its body; the script would stop on a missing one.
	c.body = _node3d(pilot_body.read(c.pilot));
	ERR_FAIL_NULL_V(c.body, false);
	_skill_cores(c);
	c.now = HeroSkillCore::script_static(bot_pilot, SNAME("clock"));
	c.skirmish = pilot_skirmish.boolean(c.pilot);
	return true;
}

// The loadout of c.body and, when the loadout runs on its own core, that core and the skill core: they
// answer the skill queries then; else the scripts do.
void HeroBotHands::_skill_cores(Call &r_call) {
	Call &c = r_call;
	c.loadout = hero_skill_loadout.object(c.body);
	if (c.loadout && (bool)HeroSkillCore::script_static(loadout_script, SNAME("use_native"))) {
		c.loadout_core = Object::cast_to<HeroSkillLoadoutCore>(loadout_core.object(c.loadout));
		c.skill_core = c.loadout_core ? c.loadout_core->get_skill_core().ptr() : nullptr;
		if (!c.skill_core) {
			c.loadout_core = nullptr;
		}
	}
}

bool HeroBotHands::skill_in_use(Object *p_body, Object *p_skill) {
	ERR_FAIL_NULL_V(p_skill, false);
	Call c;
	c.body = Object::cast_to<Node3D>(p_body);
	if (c.body) {
		_skill_cores(c);
	}
	return _is_in_use(c, p_skill);
}

bool HeroBotHands::skill_reloadable(Object *p_body, Object *p_skill) {
	ERR_FAIL_NULL_V(p_skill, false);
	Call c;
	c.body = Object::cast_to<Node3D>(p_body);
	if (c.body) {
		_skill_cores(c);
	}
	return _is_reloadable(c, p_skill);
}

bool HeroBotHands::skill_reload_showing(Object *p_body, Object *p_skill) {
	ERR_FAIL_NULL_V(p_skill, false);
	Call c;
	c.body = Object::cast_to<Node3D>(p_body);
	if (c.body) {
		_skill_cores(c);
	}
	return _reload_hud_active(c, p_skill);
}

const StringName &HeroBotHands::_action_for(int64_t p_slot) const {
	static const StringName empty;
	return (p_slot >= 0 && p_slot < action_names.size()) ? action_names[p_slot] : empty;
}

// BotHands._claim_press(): the static press frame every bot shares.
bool HeroBotHands::_claim_press() {
	const int64_t frame = (int64_t)Engine::get_singleton()->get_physics_frames();
	if (frame == (int64_t)HeroSkillCore::script_static(hands_script, SNAME("_press_frame"))) {
		return false;
	}
	hands_script->set(SNAME("_press_frame"), frame);
	return true;
}

#pragma endregion

#pragma region Pilot

HeroBotAim *HeroBotHands::_aim_core(Object *p_aim) {
	return p_aim ? Object::cast_to<HeroBotAim>(aim_core.object(p_aim)) : nullptr;
}

// pilot.aim.look(point, delta, BotAim.RESPONSE).
double HeroBotHands::_aim_look(Call &c, const Vector3 &p_point, double p_delta) {
	Object *aim = pilot_aim.object(c.pilot);
	HeroBotAim *core = _aim_core(aim);
	if (core) {
		return core->look(p_point, p_delta, aim_response);
	}
	return aim_look_call.call(aim, p_point, p_delta, aim_response);
}

// pilot.aim.forward().
Vector3 HeroBotHands::_aim_forward(Call &c) {
	Object *aim = pilot_aim.object(c.pilot);
	HeroBotAim *core = _aim_core(aim);
	if (core) {
		return core->forward();
	}
	return aim_forward_call.call(aim);
}

// pilot.input.hold(action, down): HeroInput.hold() on its dictionaries; any other pad runs its own.
void HeroBotHands::_input_hold(Call &c, const StringName &p_action, bool p_down) {
	Object *input = pilot_input.object(c.pilot);
	if (!input) {
		return;
	}
	if (!_runs_exactly(input, hero_input_script)) {
		input_hold_call.call(input, p_action, p_down);
		return;
	}
	Dictionary held = input_held.read(input);
	held.set(p_action, p_down);
	if (!p_down) {
		Dictionary taps = input_taps.read(input);
		taps.erase(p_action);
	}
}

// pilot.input.tap(action): HeroInput.tap().
void HeroBotHands::_input_tap(Call &c, const StringName &p_action) {
	Object *input = pilot_input.object(c.pilot);
	if (!input) {
		return;
	}
	if (!_runs_exactly(input, hero_input_script)) {
		input_tap_call.call(input, p_action);
		return;
	}
	Dictionary held = input_held.read(input);
	held.set(p_action, true);
	Dictionary taps = input_taps.read(input);
	taps.set(p_action, true);
}

// BotPilot.eye().
Vector3 HeroBotHands::_eye(Call &c) {
	const Callable source = pilot_eye_source.read(c.pilot);
	if (source.is_valid()) {
		return source.call();
	}
	return c.body->get_global_position() + UP * _scaled(c.body, cam_stand_y);
}

// BotPilot._scaled(): hero_scale() returns _body_scale.
double HeroBotHands::_scaled(const Object *p_node, double p_height) {
	if (!is_character.test(p_node)) {
		return p_height;
	}
	return p_height * hero_body_scale.real(p_node);
}

// BotPilot.chest_of().
Vector3 HeroBotHands::_chest_of(Node3D *p_node) {
	return p_node->get_global_position() + UP * _scaled(p_node, chest_y);
}

// BotPilot.has_target().
bool HeroBotHands::_has_target(Call &c) {
	if (c.skirmish) {
		Object *target = pilot_target.object(c.pilot);
		return target && _valid(contact_node.read(target));
	}
	return _valid(pilot_host_target.read(c.pilot));
}

// BotPilot.target_node().
Node3D *HeroBotHands::_target_node(Call &c) {
	if (c.skirmish) {
		return _has_target(c) ? _node3d(contact_node.read(pilot_target.object(c.pilot))) : nullptr;
	}
	return _node3d(pilot_host_target.read(c.pilot));
}

// BotPilot.target_visible(). A bot outside Skirmish asks its own sight test.
bool HeroBotHands::_target_visible(Call &c) {
	if (!_has_target(c)) {
		return false;
	}
	if (c.skirmish) {
		return contact_visible.boolean(pilot_target.object(c.pilot));
	}
	return pilot_sees.call(c.pilot, pilot_host_target.read(c.pilot)).booleanize();
}

// BotPilot.can_fire().
bool HeroBotHands::_can_fire(Call &c) {
	if (!c.skirmish) {
		return true;
	}
	if (!_has_target(c)) {
		return false;
	}
	Object *target = pilot_target.object(c.pilot);
	return contact_visible.boolean(target) && c.now >= contact_react_at.real(target);
}

// BotPilot.target_feet(), with BotContact.guess(clock, 1.0) for a hidden target.
Vector3 HeroBotHands::_target_feet(Call &c) {
	if (!_has_target(c)) {
		return c.body->get_global_position();
	}
	if (c.skirmish) {
		Object *target = pilot_target.object(c.pilot);
		if (!contact_visible.boolean(target)) {
			const double ahead = VU::clampf(c.now - contact_seen_at.real(target), 0.0, 1.0);
			const Vector3 velocity = contact_velocity.vector3(target);
			return contact_position.vector3(target) + Vector3(velocity.x, 0.0, velocity.z) * ahead;
		}
	}
	return _target_node(c)->get_global_position();
}

// BotPilot.target_distance().
double HeroBotHands::_target_distance(Call &c) {
	if (!_has_target(c)) {
		return Math::INF;
	}
	return c.body->get_global_position().distance_to(_target_feet(c));
}

// BotPilot.target_health().
double HeroBotHands::_target_health(Call &c) {
	Node3D *node = _target_node(c);
	if (!is_character.test(node)) {
		return 1.0;
	}
	return _health_fraction(node);
}

// BotPilot.target_point(false): the hands ask it only with a target.
Vector3 HeroBotHands::_target_point(Call &c, bool p_head) {
	Node3D *node = _target_node(c);
	ERR_FAIL_NULL_V_MSG(node, _eye(c), "HeroBotHands asks the target point only with a target.");
	ERR_FAIL_COND_V(p_head, Vector3());
	if (c.skirmish && contact_deployable.boolean(pilot_target.object(c.pilot))) {
		return deployables_aim_point.call(Variant(node));
	}
	const Vector3 feet = _target_feet(c);
	const double height = _scaled(node, chest_y);
	return feet + UP * height;
}

// BotPilot.enemies_near(): the contacts of BotSenses.recent(NEAR_COUNT_AGE), guessed ahead.
int64_t HeroBotHands::_enemies_near(Call &c, const Vector3 &p_point, double p_radius) {
	Object *senses = pilot_senses.object(c.pilot);
	ERR_FAIL_NULL_V(senses, 0);
	int64_t count = 0;
	const double now = c.now;
	const Array values = Dictionary(senses_contacts.read(senses)).values();
	for (int i = 0; i < values.size(); i++) {
		Object *contact = values[i].get_validated_object();
		const double seen_at = contact_seen_at.real(contact);
		if (!contact_visible.boolean(contact) && !(now - seen_at <= near_count_age)) {
			continue;
		}
		const double ahead = VU::clampf(now - seen_at, 0.0, near_count_guess);
		const Vector3 velocity = contact_velocity.vector3(contact);
		const Vector3 guess = contact_position.vector3(contact) + Vector3(velocity.x, 0.0, velocity.z) * ahead;
		if ((double)guess.distance_to(p_point) <= p_radius) {
			count += 1;
		}
	}
	return count;
}

// BotPilot.under_fire(): not body.recent_hits(window).is_empty(), read off Character._recent_hits.
bool HeroBotHands::_under_fire(Call &c) {
	const int64_t window = (int64_t)(under_fire_time * 1000.0);
	if (!o_recent_hits.is_base(c.body, character_gd)) {
		return !Dictionary(hero_recent_hits_call.call(c.body, window)).is_empty();
	}
	const int64_t now = (int64_t)Time::get_singleton()->get_ticks_msec();
	const Dictionary hits = hero_recent_hits.read(c.body);
	const Array stamps = hits.values();
	for (int i = 0; i < stamps.size(); i++) {
		const int64_t stamp = stamps[i];
		if (now - stamp <= window) {
			return true;
		}
	}
	return false;
}

// Character.health_fraction(): the body core's answer when the class keeps Character's own.
double HeroBotHands::_health_fraction(Object *p_character) {
	if (o_health_fraction.is_base(p_character, character_gd)) {
		HeroBodyCore *core = Object::cast_to<HeroBodyCore>(hero_body_core.object(p_character));
		if (core) {
			return core->health_fraction();
		}
	}
	return hero_health_fraction.call(p_character);
}

// BotPilot.away_from_threat(): the threat point belongs to the squad and the objective, so the pilot
// answers.
Vector3 HeroBotHands::_away_from_threat(Call &c) {
	return pilot_away_from_threat.call(c.pilot);
}

#pragma endregion

#pragma region Skills

// SkillLoadout.skill_at().
Object *HeroBotHands::_skill_at(Call &c, int64_t p_slot) {
	const Array skills = loadout_skills.read(c.loadout);
	if (p_slot < 0 || p_slot >= skills.size()) {
		return nullptr;
	}
	return skills[p_slot].get_validated_object();
}

// SkillLoadout.hud_skill_for(): the lenders' own answers; a class without hud_skill_for() lends nothing.
Object *HeroBotHands::_hud_skill_for(Call &c, int64_t p_slot) {
	if (!c.loadout_core) {
		return loadout_hud_skill_for.call(c.loadout, p_slot).get_validated_object();
	}
	const Array lenders = loadout_lenders.read(c.loadout);
	for (int i = 0; i < lenders.size(); i++) {
		Object *skill = lenders[i].get_validated_object();
		if (!skill || !c.skill_core->overrides(skill, HeroSkillCore::H_HUD_SKILL_FOR)) {
			continue;
		}
		Object *lent = c.skill_core->hook(skill, HeroSkillCore::H_HUD_SKILL_FOR, p_slot).get_validated_object();
		if (lent) {
			return lent;
		}
	}
	return nullptr;
}

bool HeroBotHands::_is_action_locked(Call &c) {
	if (c.loadout_core) {
		return c.loadout_core->is_action_locked();
	}
	return loadout_is_action_locked.call(c.loadout).booleanize();
}

bool HeroBotHands::_disables(Call &c, Object *p_skill) {
	if (c.loadout_core) {
		return c.loadout_core->disables(p_skill);
	}
	return loadout_disables.call(c.loadout, Variant(p_skill)).booleanize();
}

bool HeroBotHands::_can_start(Call &c, Object *p_skill) {
	if (c.skill_core) {
		return c.skill_core->can_start(p_skill);
	}
	return skill_can_start.call(p_skill).booleanize();
}

uint32_t HeroBotHands::_skill_flags(Call &c, Object *p_skill) {
	const uint32_t epoch = GDScript::name_cache_epoch.get();
	if (epoch != skill_flags_epoch) {
		skill_flags_epoch = epoch;
		skill_flags.clear();
	}
	const Ref<Script> script = p_skill->get_script();
	const Script *key = script.ptr();
	const uint32_t *found = skill_flags.getptr(key);
	if (found) {
		return *found;
	}
	uint32_t flags = 0;
	if (c.skill_core->declares(p_skill, SNAME("is_in_use"))) {
		flags |= DECLARES_IS_IN_USE;
	}
	if (c.skill_core->declares(p_skill, SNAME("is_reloadable"))) {
		flags |= DECLARES_IS_RELOADABLE;
	}
	if (c.skill_core->declares(p_skill, SNAME("reload_hud_active"))) {
		flags |= DECLARES_RELOAD_HUD_ACTIVE;
	}
	if (c.skill_core->declares(p_skill, SNAME("reload_progress"))) {
		flags |= DECLARES_RELOAD_PROGRESS;
	}
	skill_flags.insert(key, flags);
	return flags;
}

// Skill.is_in_use(): (is_hold_skill() or is_toggle_skill()) and is_held, unless the class answers itself.
bool HeroBotHands::_is_in_use(Call &c, Object *p_skill) {
	if (!c.skill_core || (_skill_flags(c, p_skill) & DECLARES_IS_IN_USE)) {
		return skill_is_in_use.call(p_skill).booleanize();
	}
	HeroSkillCore *core = c.skill_core;
	bool runs = core->overrides(p_skill, HeroSkillCore::H_IS_HOLD) && core->hook(p_skill, HeroSkillCore::H_IS_HOLD).booleanize();
	if (!runs) {
		runs = core->overrides(p_skill, HeroSkillCore::H_IS_TOGGLE) && core->hook(p_skill, HeroSkillCore::H_IS_TOGGLE).booleanize();
	}
	return runs && core->is_held(p_skill);
}

// Skill.awaiting_primary_confirm(): false unless the class answers itself.
bool HeroBotHands::_awaiting_confirm(Call &c, Object *p_skill) {
	if (!c.skill_core) {
		return skill_awaiting_confirm.call(p_skill).booleanize();
	}
	return c.skill_core->overrides(p_skill, HeroSkillCore::H_AWAITING_CONFIRM) &&
			c.skill_core->hook(p_skill, HeroSkillCore::H_AWAITING_CONFIRM).booleanize();
}

// Skill.is_reloadable(): false unless the class answers itself.
bool HeroBotHands::_is_reloadable(Call &c, Object *p_skill) {
	if (!c.skill_core || (_skill_flags(c, p_skill) & DECLARES_IS_RELOADABLE)) {
		return skill_is_reloadable.call(p_skill).booleanize();
	}
	return false;
}

// Skill.reload_hud_active(): reload_progress() > 0.0, unless the class answers itself.
bool HeroBotHands::_reload_hud_active(Call &c, Object *p_skill) {
	if (!c.skill_core) {
		return skill_reload_hud_active.call(p_skill).booleanize();
	}
	const uint32_t flags = _skill_flags(c, p_skill);
	if (flags & DECLARES_RELOAD_HUD_ACTIVE) {
		return skill_reload_hud_active.call(p_skill).booleanize();
	}
	if (flags & DECLARES_RELOAD_PROGRESS) {
		return (double)skill_reload_progress.call(p_skill) > 0.0;
	}
	return false;
}

#pragma endregion

#pragma region Hands

// BotHands.fire().
void HeroBotHands::_fire(Call &c, double p_delta, bool p_on_target) {
	Object *plan = pilot_plan.object(c.pilot);
	double burst_left = hands_burst_left.real(c.hands);
	if (burst_left > 0.0) {
		burst_left -= p_delta;
		_write(c, hands_burst_left, burst_left);
		// A player keeps the trigger down through a short slip of the aim.
		const double off_target_for = p_on_target ? 0.0 : hands_off_target_for.real(c.hands) + p_delta;
		_write(c, hands_off_target_for, off_target_for);
		_hold_primary(c, hands_charged_burst.boolean(c.hands) || off_target_for < trigger_grace);
		if (burst_left <= 0.0) {
			// BotSkillPlan.roll_pause().
			const Vector2 pause = plan_primary_pause.read(plan);
			const double roll = VU::randf_range(pause.x, VU::maxf(pause.x, pause.y));
			const double pause_scale = difficulty_pause_scale.real(pilot_difficulty.object(c.pilot));
			_write(c, hands_pause_left, roll * pause_scale);
		}
		return;
	}

	_hold_primary(c, false);
	const double pause_left = hands_pause_left.real(c.hands) - p_delta;
	_write(c, hands_pause_left, pause_left);
	if (pause_left > 0.0 || !p_on_target) {
		return;
	}

	const double charge = _charge_hold(c);
	const bool charged = charge > 0.0;
	_write(c, hands_charged_burst, charged);
	double burst;
	if (charged) {
		burst = charge;
	} else {
		// BotSkillPlan.roll_burst().
		const Vector2 span = plan_primary_burst.read(plan);
		burst = VU::randf_range(span.x, VU::maxf(span.x, span.y));
	}
	_write(c, hands_burst_left, burst);
	_write(c, hands_off_target_for, 0.0);
	_roll_aim_spot(c);
}

// BotHands._charge_hold(): the gun's own hold for a charged primary, or -1.
double HeroBotHands::_charge_hold(Call &c) {
	Object *gun = c.loadout ? _skill_at(c, slot_primary) : nullptr;
	if (!gun || !gun->has_method(bot_hold_seconds)) {
		return -1.0;
	}
	Node3D *node = _target_node(c);
	CharacterBody3D *mover = Object::cast_to<CharacterBody3D>(node);
	const double speed = mover ? (double)mover->get_velocity().length() : 0.0;
	const double distance = _target_distance(c);
	return gun->call(bot_hold_seconds, distance, speed);
}

// BotHands.roll_aim_spot().
void HeroBotHands::_roll_aim_spot(Call &c) {
	const double head_chance = difficulty_head_chance.real(pilot_difficulty.object(c.pilot));
	_write(c, hands_aim_head, VU::randf() < head_chance);
	Object *aim = pilot_aim.object(c.pilot);
	HeroBotAim *core = _aim_core(aim);
	if (core) {
		core->roll(aim_burst_swing.real(aim));
	} else {
		aim_roll_call.call(aim);
	}
}

// BotHands.hold_primary().
void HeroBotHands::_hold_primary(Call &c, bool p_down) {
	_input_hold(c, _action_for(slot_primary), p_down);
}

// BotHands.try_cast().
bool HeroBotHands::_try_cast(Call &c, const Array &p_uses, double p_delta) {
	if (_busy(c)) {
		return false;
	}

	const double check_left = hands_check_left.real(c.hands) - p_delta;
	_write(c, hands_check_left, check_left);
	if (check_left > 0.0) {
		return false;
	}

	_write(c, hands_check_left, check_period);
	const Variant picked = _pick(c, p_uses);
	if (!_valid(picked)) {
		return false;
	}

	_start(c, picked);
	return true;
}

// BotHands.pick().
Variant HeroBotHands::_pick(Call &c, const Array &p_uses) {
	Object *plan = pilot_plan.object(c.pilot);
	if (!plan || !c.loadout || _is_action_locked(c)) {
		return Variant();
	}

	const double now = c.now;
	const Array skills = plan_skills.read(plan);
	Dictionary rest_until = hands_rest_until.read(c.hands);
	Dictionary unfit_at = hands_unfit_at.read(c.hands);
	for (int i = 0; i < skills.size(); i++) {
		const Variant candidate_ref = skills[i];
		Object *candidate = candidate_ref.get_validated_object();
		if (!candidate || !p_uses.has(use_use.read(candidate))) {
			continue;
		}
		if (use_skirmish_only.boolean(candidate) && !c.skirmish) {
			continue;
		}
		if (use_use.integer(candidate) == use_mobility && !c.skirmish) {
			continue;
		}
		if (now < (double)rest_until.get(candidate_ref, -Math::INF)) {
			continue;
		}
		if (!_ready(c, candidate_ref)) {
			continue;
		}
		if (!_fits_entry(c, candidate_ref)) {
			if (!unfit_at.has(candidate_ref)) {
				unfit_at.set(candidate_ref, now);
			}
			continue;
		}
		if (!_waited(c, candidate_ref, now)) {
			continue;
		}
		const double chance = use_chance.real(candidate);
		if (chance < 1.0 && VU::randf() > chance) {
			rest_until.set(candidate_ref, now + use_rest.real(candidate) * failed_roll_rest);
			continue;
		}
		return candidate_ref;
	}
	return Variant();
}

// BotHands.start().
void HeroBotHands::_start(Call &c, const Variant &p_picked) {
	Object *picked = p_picked.get_validated_object();
	ERR_FAIL_NULL(picked);
	_write(c, hands_entry, p_picked);
	const double rest = use_rest.real(picked) * difficulty_skill_rest_scale.real(pilot_difficulty.object(c.pilot));
	Dictionary rest_until = hands_rest_until.read(c.hands);
	rest_until.set(p_picked, c.now + rest);
	Dictionary ready_at = hands_ready_at.read(c.hands);
	ready_at.erase(p_picked);
	_hold_primary(c, false);
	_write(c, hands_burst_left, 0.0);
	_write(c, hands_side, VU::randf() < 0.5 ? -1.0 : 1.0);
	_write(c, hands_phase, phase_aim);
	_write(c, hands_left, use_aim.integer(picked) != aim_self ? aim_timeout : 0.0);
	const Variant routine = _routine_of(c, p_picked);
	_write(c, hands_routine, routine);
	Object *routine_object = routine.get_validated_object();
	if (routine_object) {
		_write(c, hands_phase, phase_routine);
		routine_begin.call(routine_object);
	}
}

// BotHands.tick_cast().
bool HeroBotHands::_tick_cast(Call &c, double p_delta) {
	if (!_busy(c)) {
		return false;
	}

	if (hands_phase.integer(c.hands) == phase_routine) {
		const Variant routine = hands_routine.read(c.hands);
		Object *routine_object = routine.get_validated_object();
		if (routine_object && routine_tick.call(routine_object, p_delta).booleanize()) {
			return true;
		}
		_write(c, hands_routine, Variant());
		_recover(c);
		return true;
	}

	const double gap = _cast_aim(c, p_delta);
	Object *entry = hands_entry.object(c.hands);
	ERR_FAIL_NULL_V(entry, _busy(c));
	if (use_strafe_on_press.boolean(entry) && hands_phase.integer(c.hands) == phase_aim) {
		Object *legs = pilot_legs.object(c.pilot);
		const Vector3 at = c.body->get_global_position();
		const Vector3 threat = pilot_threat_point.call(c.pilot);
		HeroBotLegs *core = legs ? Object::cast_to<HeroBotLegs>(legs_core.object(legs)) : nullptr;
		if (core) {
			core->strafe(p_delta, at, threat, 1.0);
		} else {
			legs_strafe_call.call(legs, p_delta, at, threat, 1.0);
		}
	}

	const double left = hands_left.real(c.hands) - p_delta;
	_write(c, hands_left, left);
	const int64_t phase = hands_phase.integer(c.hands);
	if (phase == phase_aim) {
		if (gap > aim_cone && left > 0.0) {
			return true;
		}
		if (!_claim_press()) {
			return true;
		}
		_press(c);
	} else if (phase == phase_hold) {
		if (left > 0.0) {
			return true;
		}
		_input_hold(c, _action_for(use_slot.integer(entry)), false);
		_after_press(c);
	} else if (phase == phase_confirm) {
		if (left > 0.0) {
			return true;
		}
		if (!_awaits_confirm(c)) {
			_recover(c);
			return true;
		}
		if (!_claim_press()) {
			return true;
		}
		_input_tap(c, _action_for(_confirm_slot(entry)));
		_write(c, hands_phase, phase_place);
		_write(c, hands_left, place_wait);
	} else if (phase == phase_place) {
		if (left > 0.0) {
			return true;
		}
		// An aim left open eats the next primary click, so the hands close the aim.
		_close_open_aim(c);
		_recover(c);
	} else if (phase == phase_second) {
		// A target out of sight for a blink keeps a scope open, so only a steady miss closes the scope.
		const bool fits_now = !use_close_when_unfit.boolean(entry) || _fits(c, entry);
		const double unfit_for = fits_now ? 0.0 : hands_unfit_for.real(c.hands) + p_delta;
		_write(c, hands_unfit_for, unfit_for);
		if (left > 0.0 && unfit_for < unfit_close) {
			return true;
		}
		_input_tap(c, _action_for(use_slot.integer(entry)));
		_recover(c);
	} else if (phase == phase_steer) {
		const bool running = _entry_skill_in_use(c) || hands_steer_age.real(c.hands) < steer_grace;
		_write(c, hands_steer_age, hands_steer_age.real(c.hands) + p_delta);
		if (left > 0.0 && running) {
			return true;
		}
		_recover(c);
	} else if (phase == phase_recover) {
		if (left <= 0.0) {
			_write(c, hands_phase, phase_idle);
		}
	}

	return _busy(c);
}

// BotHands.cast_aim().
double HeroBotHands::_cast_aim(Call &c, double p_delta) {
	Object *entry = hands_entry.object(c.hands);
	if (!entry) {
		return 0.0;
	}
	const int64_t aim = use_aim.integer(entry);
	if (aim == aim_self) {
		return 0.0;
	}

	const Vector3 eye = _eye(c);
	if (aim == aim_target) {
		return pilot_track_target.call(c.pilot, p_delta, use_lead_speed.real(entry), false);
	}
	if (aim == aim_target_feet) {
		return _aim_look(c, _target_feet(c), p_delta);
	}
	if (aim == aim_away) {
		const Vector3 away = _lifted(c, _away_from_threat(c));
		return _aim_look(c, eye + away * look_reach, p_delta);
	}
	if (aim == aim_side) {
		const Vector3 right = UP.cross(_away_from_threat(c)).normalized();
		const double side = hands_side.real(c.hands);
		return _aim_look(c, eye + _lifted(c, right * side) * look_reach, p_delta);
	}
	if (aim == aim_ally) {
		Node3D *ally = _node3d(hands_ally.read(c.hands));
		if (!ally) {
			return 0.0;
		}
		return _aim_look(c, _chest_of(ally), p_delta);
	}
	if (aim == aim_ally_feet) {
		Node3D *ally = _node3d(hands_ally.read(c.hands));
		if (!ally) {
			return 0.0;
		}
		return _aim_look(c, ally->get_global_position(), p_delta);
	}
	if (aim == aim_self_feet) {
		Vector3 ahead = _aim_forward(c);
		ahead.y = 0.0;
		const Vector3 floor_spot = c.body->get_global_position() + ahead.normalized() * self_feet_reach;
		return _aim_look(c, floor_spot, p_delta);
	}
	if (aim == aim_threat_floor) {
		const Vector3 toward = -_away_from_threat(c);
		const Vector3 spot = c.body->get_global_position() + toward * threat_floor_reach;
		return _aim_look(c, spot, p_delta);
	}
	if (aim == aim_path) {
		// A bot waiting in place has no goal, so no path to look along.
		const Vector3 travel_goal = pilot_travel_goal.vector3(c.pilot);
		if (travel_goal == VECTOR3_INF) {
			return 0.0;
		}
		Object *legs = pilot_legs.object(c.pilot);
		HeroBotLegs *core = legs ? Object::cast_to<HeroBotLegs>(legs_core.object(legs)) : nullptr;
		const Vector3 corner = core ? core->heading(travel_goal) : (Vector3)legs_heading_call.call(legs, travel_goal);
		const Vector3 ahead(corner.x - eye.x, 0.0, corner.z - eye.z);
		if ((double)ahead.length_squared() < 0.0001) {
			return 0.0;
		}
		const Vector3 path_look = _lifted(c, ahead.normalized());
		return _aim_look(c, eye + path_look * look_reach, p_delta);
	}
	return 0.0;
}

// BotHands.maybe_reload().
void HeroBotHands::_maybe_reload(Call &c, bool p_engaged) {
	ERR_FAIL_NULL(c.loadout);
	Object *gun = _hud_skill_for(c, slot_primary);
	if (!gun) {
		gun = _skill_at(c, slot_primary);
	}
	if (!gun || !_is_reloadable(c, gun) || _reload_hud_active(c, gun)) {
		return;
	}

	const int64_t uses = skill_uses.integer(gun);
	const int64_t max_uses = skill_max_uses.integer(gun);
	if (uses >= max_uses) {
		return;
	}

	const double reload_below = plan_reload_below.real(pilot_plan.object(c.pilot));
	const int64_t low = VU::maxi(1, VU::ceili((double)max_uses * reload_below));
	if (uses <= 0 || (uses <= low && !p_engaged)) {
		_input_tap(c, reload_action);
	}
}

// BotHands._has_ready().
bool HeroBotHands::_has_ready(Call &c, int64_t p_use, bool p_allies_only) {
	Object *plan = pilot_plan.object(c.pilot);
	if (!plan) {
		return false;
	}

	const double now = c.now;
	const Array skills = plan_skills.read(plan);
	const Dictionary rest_until = hands_rest_until.read(c.hands);
	for (int i = 0; i < skills.size(); i++) {
		const Variant candidate_ref = skills[i];
		Object *candidate = candidate_ref.get_validated_object();
		if (!candidate || use_use.integer(candidate) != p_use) {
			continue;
		}
		if (p_allies_only && _is_self_cast(candidate)) {
			continue;
		}
		if (use_skirmish_only.boolean(candidate) && !c.skirmish) {
			continue;
		}
		if (now < (double)rest_until.get(candidate_ref, -Math::INF)) {
			continue;
		}
		if (_ready(c, candidate_ref)) {
			return true;
		}
	}
	return false;
}

// BotHands.is_self_cast().
bool HeroBotHands::_is_self_cast(Object *p_candidate) {
	const int64_t aim = use_aim.integer(p_candidate);
	return aim == aim_self || aim == aim_self_feet;
}

// BotHands._lifted().
Vector3 HeroBotHands::_lifted(Call &c, const Vector3 &p_direction) {
	Object *entry = hands_entry.object(c.hands);
	if (!entry) {
		return p_direction;
	}
	const double lift = use_lift.real(entry);
	if (lift <= 0.0) {
		return p_direction;
	}
	const double angle = VU::deg_to_rad(lift);
	return (p_direction * VU::cos(angle) + UP * VU::sin(angle)).normalized();
}

// The skill of the running entry: skill_for(entry), else the slot's own skill.
Object *HeroBotHands::_entry_skill(Call &c, Object *p_entry) {
	Object *skill = _skill_for(c, p_entry);
	if (!skill) {
		skill = _skill_at(c, use_slot.integer(p_entry));
	}
	return skill;
}

// BotHands._close_open_aim().
void HeroBotHands::_close_open_aim(Call &c) {
	Object *entry = hands_entry.object(c.hands);
	ERR_FAIL_NULL(entry);
	Object *skill = _entry_skill(c, entry);
	if (skill && _awaiting_confirm(c, skill)) {
		skill_cancel_look_aim.call(skill);
	}
}

// BotHands._ready().
bool HeroBotHands::_ready(Call &c, const Variant &p_candidate) {
	Object *candidate = p_candidate.get_validated_object();
	// A plain gun entry belongs to the first gun, so the second gun in hand skips the entry.
	const int64_t slot = use_slot.integer(candidate);
	const bool gun_slot = slot == slot_primary || slot == slot_secondary;
	if (gun_slot && StringName(use_skill_class.read(candidate)).is_empty() && loadout_gun.integer(c.loadout) != 0) {
		return false;
	}

	const Variant routine = _routine_of(c, p_candidate);
	Object *routine_object = routine.get_validated_object();
	Object *own = routine_object ? routine_own_skill.call(routine_object).get_validated_object() : nullptr;
	Object *skill = own ? own : _skill_for(c, candidate);
	if (!skill || !_can_start(c, skill)) {
		return false;
	}

	// A skill such as a soul projection disables every other skill but lends its own follow ups.
	const bool lent = _hud_skill_for(c, slot) == skill;
	if (!lent && _disables(c, skill)) {
		return false;
	}

	if (!_is_in_use(c, skill) || use_press.integer(candidate) == press_twice) {
		return true;
	}

	return routine_object != nullptr && routine_starts_in_use.call(routine_object).booleanize();
}

// BotHands._fits_entry().
bool HeroBotHands::_fits_entry(Call &c, const Variant &p_candidate) {
	Object *candidate = p_candidate.get_validated_object();
	const int64_t min_allies_down = use_min_allies_down.integer(candidate);
	if (min_allies_down > 0) {
		const int64_t down = pilot_allies_down.call(c.pilot, use_ally_below_health.real(candidate));
		if (down < min_allies_down) {
			return false;
		}
	}

	// Blood costs belong to Hematophagy, so the script judges them.
	if (use_max_anemia.real(candidate) < 1.0 && hands_short_of_blood.call(c.hands, p_candidate).booleanize()) {
		return false;
	}

	if (StringName(use_routine.read(candidate)).is_empty()) {
		return _fits(c, candidate);
	}

	const Variant routine = _routine_of(c, p_candidate);
	Object *routine_object = routine.get_validated_object();
	return routine_object && routine_fits.call(routine_object).booleanize();
}

// BotHands._routine_of(): the routine made before, else the script makes it (routines are hero code).
Variant HeroBotHands::_routine_of(Call &c, const Variant &p_candidate) {
	Object *candidate = p_candidate.get_validated_object();
	if (StringName(use_routine.read(candidate)).is_empty()) {
		return Variant();
	}
	const Dictionary routines = hands_routines.read(c.hands);
	const Variant *made = routines.getptr(p_candidate);
	if (made) {
		return *made;
	}
	return hands_routine_of.call(c.hands, p_candidate);
}

// BotHands._fits().
bool HeroBotHands::_fits(Call &c, Object *p_candidate) {
	const int64_t use = use_use.integer(p_candidate);
	if (use == use_escape) {
		if (!_under_fire(c)) {
			return false;
		}
		return _health_fraction(c.body) <= use_below_health.real(p_candidate);
	}
	if (use == use_support) {
		if (_is_self_cast(p_candidate)) {
			return _health_fraction(c.body) <= use_below_health.real(p_candidate);
		}
		const Variant ally = pilot_hurt_ally.call(c.pilot, use_min_range.real(p_candidate), use_max_range.real(p_candidate),
				use_ally_below_health.real(p_candidate), use_needs_sight.boolean(p_candidate));
		_write(c, hands_ally, _held(ally.get_validated_object()));
		return _valid(hands_ally.read(c.hands));
	}
	if (use == use_mobility) {
		const Vector3 travel_goal = pilot_travel_goal.vector3(c.pilot);
		if (travel_goal == VECTOR3_INF) {
			return false;
		}
		const double travel = c.body->get_global_position().distance_to(travel_goal);
		return travel >= use_min_range.real(p_candidate) && travel <= use_max_range.real(p_candidate);
	}
	return _fits_attack(c, p_candidate);
}

// BotHands._fits_attack().
bool HeroBotHands::_fits_attack(Call &c, Object *p_candidate) {
	if (!_has_target(c) || !_can_fire(c)) {
		return false;
	}

	const double distance = _target_distance(c);
	if (distance < use_min_range.real(p_candidate) || distance > use_max_range.real(p_candidate)) {
		return false;
	}

	if (use_needs_sight.boolean(p_candidate) && !_target_visible(c)) {
		return false;
	}

	if (_target_health(c) > use_target_below_health.real(p_candidate)) {
		return false;
	}

	const int64_t min_enemies = use_min_enemies.integer(p_candidate);
	if (min_enemies <= 1) {
		return true;
	}

	const int64_t crowd = _enemies_near(c, _target_point(c, false), use_crowd_radius.real(p_candidate));
	return crowd >= min_enemies;
}

// BotHands._waited().
bool HeroBotHands::_waited(Call &c, const Variant &p_candidate, double p_now) {
	Dictionary unfit_at = hands_unfit_at.read(c.hands);
	Dictionary ready_at = hands_ready_at.read(c.hands);
	if (unfit_at.has(p_candidate)) {
		if (p_now - (double)unfit_at.get(p_candidate, Variant()) > hesitation_reset) {
			ready_at.erase(p_candidate);
		}
		unfit_at.erase(p_candidate);
	}

	if (!ready_at.has(p_candidate)) {
		// BotDifficulty.roll_hesitation().
		const Vector2 hesitation = difficulty_skill_hesitation.read(pilot_difficulty.object(c.pilot));
		const double roll = VU::randf_range(hesitation.x, VU::maxf(hesitation.x, hesitation.y));
		ready_at.set(p_candidate, p_now + roll * use_hesitation.real(p_candidate.get_validated_object()));
	}

	return p_now >= (double)ready_at.get(p_candidate, Variant());
}

// BotHands._press().
void HeroBotHands::_press(Call &c) {
	Object *entry = hands_entry.object(c.hands);
	ERR_FAIL_NULL(entry);
	const StringName action = _action_for(use_slot.integer(entry));
	const int64_t press = use_press.integer(entry);
	if (press == press_tap) {
		_input_tap(c, action);
		_after_press(c);
	} else if (press == press_hold) {
		_input_hold(c, action, true);
		_write(c, hands_phase, phase_hold);
		_write(c, hands_left, use_hold_time.real(entry));
	} else if (press == press_confirm || press == press_confirm_secondary) {
		_input_tap(c, action);
		_write(c, hands_phase, phase_confirm);
		_write(c, hands_left, confirm_delay);
	} else if (press == press_twice) {
		_input_tap(c, action);
		_write(c, hands_phase, phase_second);
		_write(c, hands_left, use_hold_time.real(entry));
		_write(c, hands_unfit_for, 0.0);
	}
}

// BotHands._awaits_confirm().
bool HeroBotHands::_awaits_confirm(Call &c) {
	Object *entry = hands_entry.object(c.hands);
	ERR_FAIL_NULL_V(entry, false);
	Object *skill = _entry_skill(c, entry);
	return skill && _awaiting_confirm(c, skill);
}

// BotHands._confirm_slot().
int64_t HeroBotHands::_confirm_slot(Object *p_entry) {
	if (use_press.integer(p_entry) == press_confirm_secondary) {
		return slot_secondary;
	}
	return slot_primary;
}

// BotHands._after_press().
void HeroBotHands::_after_press(Call &c) {
	Object *entry = hands_entry.object(c.hands);
	ERR_FAIL_NULL(entry);
	const double steer_time = use_steer_time.real(entry);
	if (steer_time <= 0.0) {
		_recover(c);
		return;
	}

	_write(c, hands_phase, phase_steer);
	_write(c, hands_left, steer_time);
	_write(c, hands_steer_age, 0.0);
}

// BotHands._entry_skill_in_use().
bool HeroBotHands::_entry_skill_in_use(Call &c) {
	Object *entry = hands_entry.object(c.hands);
	ERR_FAIL_NULL_V(entry, false);
	Object *skill = _entry_skill(c, entry);
	return skill && _is_in_use(c, skill);
}

// BotHands._recover().
void HeroBotHands::_recover(Call &c) {
	_write(c, hands_phase, phase_recover);
	_write(c, hands_left, recover_time);
}

// BotHands.skill_for().
Object *HeroBotHands::_skill_for(Call &c, Object *p_candidate) {
	const int64_t slot = use_slot.integer(p_candidate);
	Object *lent = _hud_skill_for(c, slot);
	const StringName skill_class = use_skill_class.read(p_candidate);
	if (skill_class.is_empty()) {
		return lent ? nullptr : _skill_at(c, slot);
	}

	Object *skill = lent ? lent : _skill_at(c, slot);
	if (!skill) {
		return nullptr;
	}
	const Ref<Script> script = skill->get_script();
	if (script.is_null()) {
		return nullptr;
	}
	return script->get_global_name() == skill_class ? skill : nullptr;
}

#pragma endregion

#pragma region Entry points

void HeroBotHands::fire(double p_delta, bool p_on_target) {
	Call c;
	if (_begin(c)) {
		_fire(c, p_delta, p_on_target);
	}
}

void HeroBotHands::roll_aim_spot() {
	Call c;
	if (_begin(c)) {
		_roll_aim_spot(c);
	}
}

void HeroBotHands::hold_primary(bool p_down) {
	Call c;
	if (_begin(c)) {
		_hold_primary(c, p_down);
	}
}

bool HeroBotHands::try_cast(const Array &p_uses, double p_delta) {
	Call c;
	return _begin(c) && _try_cast(c, p_uses, p_delta);
}

Variant HeroBotHands::pick(const Array &p_uses) {
	Call c;
	return _begin(c) ? _pick(c, p_uses) : Variant();
}

void HeroBotHands::start(const Variant &p_picked) {
	Call c;
	if (_begin(c)) {
		_start(c, p_picked);
	}
}

bool HeroBotHands::tick_cast(double p_delta) {
	Call c;
	return _begin(c) && _tick_cast(c, p_delta);
}

double HeroBotHands::cast_aim(double p_delta) {
	Call c;
	return _begin(c) ? _cast_aim(c, p_delta) : 0.0;
}

void HeroBotHands::maybe_reload(bool p_engaged) {
	Call c;
	if (_begin(c)) {
		_maybe_reload(c, p_engaged);
	}
}

bool HeroBotHands::has_ready(int64_t p_use, bool p_allies_only) {
	Call c;
	return _begin(c) && _has_ready(c, p_use, p_allies_only);
}

Variant HeroBotHands::skill_for(const Variant &p_candidate) {
	Call c;
	Object *candidate = p_candidate.get_validated_object();
	if (!candidate || !_begin(c) || !c.loadout) {
		return Variant();
	}
	return _held(_skill_for(c, candidate));
}

void HeroBotHands::_bind_methods() {
	ClassDB::bind_method(D_METHOD("setup", "hands", "classes"), &HeroBotHands::setup);
	ClassDB::bind_method(D_METHOD("fire", "delta", "on_target"), &HeroBotHands::fire);
	ClassDB::bind_method(D_METHOD("roll_aim_spot"), &HeroBotHands::roll_aim_spot);
	ClassDB::bind_method(D_METHOD("hold_primary", "down"), &HeroBotHands::hold_primary);
	ClassDB::bind_method(D_METHOD("try_cast", "uses", "delta"), &HeroBotHands::try_cast);
	ClassDB::bind_method(D_METHOD("pick", "uses"), &HeroBotHands::pick);
	ClassDB::bind_method(D_METHOD("start", "picked"), &HeroBotHands::start);
	ClassDB::bind_method(D_METHOD("tick_cast", "delta"), &HeroBotHands::tick_cast);
	ClassDB::bind_method(D_METHOD("cast_aim", "delta"), &HeroBotHands::cast_aim);
	ClassDB::bind_method(D_METHOD("maybe_reload", "engaged"), &HeroBotHands::maybe_reload);
	ClassDB::bind_method(D_METHOD("has_ready", "use", "allies_only"), &HeroBotHands::has_ready);
	ClassDB::bind_method(D_METHOD("skill_for", "candidate"), &HeroBotHands::skill_for);
}

#pragma endregion
