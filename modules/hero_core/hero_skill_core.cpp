/**************************************************************************/
/*  hero_skill_core.cpp                                                   */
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

#include "hero_skill_core.h"

#include "hero_skill_loadout_core.h"

#include "core/object/class_db.h"
#include "core/variant/variant_utility.h"

// GDScript `float` values are doubles; maxf/maxi are the helpers the GDScript utilities call.
using VU = VariantUtilityFunctions;

// Reads GDScript::_get() (protected) through a pointer to member named from a derived class, which C++
// allows: a static variable of a class is then two hash lookups, where Object::get() first walks the
// ClassDB properties of every native base of GDScript.
struct HeroScriptPeek : public GDScript {
	static bool get_static(const GDScript *p_script, const StringName &p_name, Variant &r_ret) {
		bool (GDScript::*getter)(const StringName &, Variant &) const = &HeroScriptPeek::_get;
		return (p_script->*getter)(p_name, r_ret);
	}
};

static const char *HOOK_NAMES[] = {
	"tick",
	"tick_holstered",
	"_use_cap",
	"_cooldown_rate",
	"_refill_use",
	"awaiting_primary_confirm",
	"confirm_with_primary",
	"_tick_look_aim_cancel",
	"consumes_primary",
	"is_toggle_skill",
	"is_hold_skill",
	"is_movement_kind",
	"blocks_actions",
	"blocks_movement",
	"blocks_attacks",
	"resists_crowd_control",
	"works_out_of_time",
	"allows_crouch",
	"allows_jump",
	"keeps_gravity",
	"is_silenced",
	"ride_blocked",
	"locks_on_ride",
	"can_start",
	"interrupt",
	"release",
	"move_speed_multiplier",
	"steer_movement",
	"drive_planar",
	"attack_rate_scale",
	"cooldown_rate_scale",
	"claims_jump",
	"claims_wheel",
	"claims_interact",
	"steer_ledge",
	"owns_wall_step",
	"wall_ready_normal",
	"holds_view",
	"blocks_reload",
	"disables_skill",
	"hud_skill_for",
};
static_assert(sizeof(HOOK_NAMES) / sizeof(HOOK_NAMES[0]) == HeroSkillCore::H_COUNT, "One name per hook.");

static const char *FIELD_NAMES[] = {
	"player",
	"is_held",
	"slot",
	"kind",
	"innate_index",
	"uses",
	"max_uses",
	"cooldown",
	"cooldown_left",
	"cast_cooldown",
	"cast_cooldown_left",
	"_consume_primary_until_release",
	"_consume_secondary_until_release",
	"needs_free_body",
};
static_assert(sizeof(FIELD_NAMES) / sizeof(FIELD_NAMES[0]) == HeroSkillCore::F_COUNT, "One name per field.");

static_assert(HeroSkillCore::H_COUNT <= 64, "Hooks fit one 64 bit mask.");

// HeroCall

GDScriptFunction *HeroCall::find_function(const GDScript *p_script, const StringName &p_name) {
	for (const GDScript *script = p_script; script; script = script->get_base().ptr()) {
		if (!script->is_script_valid()) {
			continue;
		}
		GDScriptFunction *const *function = script->get_member_functions().getptr(p_name);
		if (function) {
			return *function;
		}
	}
	return nullptr;
}

Variant HeroCall::callp(Object *p_object, const Variant **p_args, int p_argcount) {
	if (unlikely(!p_object)) {
		return Variant();
	}

	ScriptInstance *instance = p_object->get_script_instance();
	if (instance && !instance->is_placeholder() && instance->get_language() == GDScriptLanguage::get_singleton()) {
		GDScriptInstance *gd_instance = static_cast<GDScriptInstance *>(instance);
		const GDScript *gd_script = gd_instance->get_gdscript();
		const uint32_t now = GDScript::name_cache_epoch.get();
		if (gd_script != script || now != epoch) {
			script = gd_script;
			epoch = now;
			function = gd_script ? find_function(gd_script, name) : nullptr;
		}
		if (function) {
			// As Object::callp() runs a script method.
			Callable::CallError error;
#ifdef DEBUG_ENABLED
			_ObjectDebugLock debug_lock(p_object);
#endif
			const Variant ret = function->call(gd_instance, p_args, p_argcount, error);
			return error.error == Callable::CallError::CALL_OK ? ret : Variant();
		}
	}

	Callable::CallError error;
	const Variant ret = p_object->callp(name, p_args, p_argcount, error);
	return error.error == Callable::CallError::CALL_OK ? ret : Variant();
}

// HeroStaticCall

Variant HeroStaticCall::callp(const Variant **p_args, int p_argcount) {
	if (unlikely(script.is_null())) {
		return Variant();
	}

	const GDScript *gd_script = Object::cast_to<GDScript>(script.ptr());
	if (gd_script) {
		const uint32_t now = GDScript::name_cache_epoch.get();
		if (now != epoch) {
			epoch = now;
			// GDScript::callp() runs the first match up the bases.
			function = HeroCall::find_function(gd_script, name);
		}
		if (function && function->is_static()) {
			Callable::CallError error;
			const Variant ret = function->call(nullptr, p_args, p_argcount, error);
			return error.error == Callable::CallError::CALL_OK ? ret : Variant();
		}
	}

	Callable::CallError error;
	const Variant ret = script->callp(name, p_args, p_argcount, error);
	return error.error == Callable::CallError::CALL_OK ? ret : Variant();
}

// HeroSkillCore

HeroSkillCore::HeroSkillCore() {
	for (int i = 0; i < H_COUNT; i++) {
		hook_names[i] = StringName(HOOK_NAMES[i]);
	}
	for (int i = 0; i < F_COUNT; i++) {
		field_names[i] = StringName(FIELD_NAMES[i]);
		generic.field[i] = -1;
	}
	// A skill with no GDScript: every hook calls the object.
	generic.overridden = ~uint64_t(0);
	skill_class_name = StringName("Skill");
	infinite_skills_name = StringName("infinite_skills");
	use_native_base_name = StringName("use_native_base");
	base_core_name = StringName("_base_core");
}

HeroSkillCore::~HeroSkillCore() {
	for (KeyValue<const GDScript *, SkillClass *> &entry : classes) {
		memdelete(entry.value);
	}
	classes.clear();
}

void HeroSkillCore::setup(const Dictionary &p_classes) {
	skill_script = p_classes.get("Skill", Variant());
	melee_script = p_classes.get("MeleeSkill", Variant());
	ultimate_script = p_classes.get("UltimateSkill", Variant());
	run_script = p_classes.get("RunSkill", Variant());
	practice_rules = p_classes.get("PracticeRules", Variant());
	hero_input_script = p_classes.get("HeroInput", Variant());
	slot_primary = p_classes.get("slot_primary", 0);
	slot_secondary = p_classes.get("slot_secondary", 1);
	slot_ultimate = p_classes.get("slot_ultimate", 5);
	slot_melee = p_classes.get("slot_melee", 6);
	kind_attack = p_classes.get("kind_attack", 0);
	kind_movement = p_classes.get("kind_movement", 1);
	if (skill_script.is_valid() && skill_script->get_global_name() != StringName()) {
		skill_class_name = skill_script->get_global_name();
	}

	action_names.clear();
	const Array names = p_classes.get("action_names", Array());
	for (int i = 0; i < names.size(); i++) {
		action_names.push_back(names[i]);
	}

	practice_unlimited.set_script(practice_rules);
	input_held_static.set_script(hero_input_script);
	input_just_static.set_script(hero_input_script);
	input_captured_static.set_script(hero_input_script);
	slot_pressed_static.set_script(skill_script);
	slot_just_static.set_script(skill_script);

	// Classes found before the setup miss the class checks.
	for (KeyValue<const GDScript *, SkillClass *> &entry : classes) {
		entry.value->epoch = 0;
	}
}

// Hooks are the methods some script below Skill declares; the functions are what
// GDScriptInstance::callp() would run, so a call through them is the call the script makes.
void HeroSkillCore::_fill_class(SkillClass &r_class, const GDScript *p_script) {
	r_class.script = p_script;
	r_class.overridden = 0;
	bool reached_base = false;
	for (const GDScript *script = p_script; script; script = script->get_base().ptr()) {
		if (script->get_global_name() == skill_class_name) {
			reached_base = true;
			break;
		}
		const HashMap<StringName, GDScriptFunction *> &functions = script->get_member_functions();
		for (int i = 0; i < H_COUNT; i++) {
			if (functions.has(hook_names[i])) {
				r_class.overridden |= uint64_t(1) << i;
			}
		}
	}
	if (!reached_base) {
		// Not a Skill: ask the object for everything.
		r_class.overridden = ~uint64_t(0);
	}

	for (int i = 0; i < H_COUNT; i++) {
		r_class.function[i] = HeroCall::find_function(p_script, hook_names[i]);
	}

	const auto &members = p_script->debug_get_member_indices();
	for (int i = 0; i < F_COUNT; i++) {
		const auto *info = members.getptr(field_names[i]);
		r_class.field[i] = (info && info->getter == StringName()) ? info->index : -1;
	}

	r_class.melee = melee_script.is_valid() && p_script->inherits_script(melee_script);
	r_class.ultimate = ultimate_script.is_valid() && p_script->inherits_script(ultimate_script);
	r_class.run = run_script.is_valid() && p_script->inherits_script(run_script);
}

const HeroSkillCore::SkillClass *HeroSkillCore::class_of(const Object *p_skill) {
	ScriptInstance *instance = p_skill ? p_skill->get_script_instance() : nullptr;
	if (!instance || instance->is_placeholder() || instance->get_language() != GDScriptLanguage::get_singleton()) {
		return &generic;
	}
	const GDScript *gd_script = static_cast<const GDScriptInstance *>(instance)->get_gdscript();
	if (!gd_script) {
		return &generic;
	}

	SkillClass *found = nullptr;
	if (gd_script == last_script && last_class) {
		found = last_class;
	} else {
		SkillClass **entry = classes.getptr(gd_script);
		if (entry) {
			found = *entry;
		} else {
			found = memnew(SkillClass);
			classes.insert(gd_script, found);
		}
		last_script = gd_script;
		last_class = found;
	}

	// A freed script bumps the epoch, so an address used again by a new script refills its entry.
	const uint32_t now = GDScript::name_cache_epoch.get();
	if (found->epoch != now || found->script != gd_script) {
		_fill_class(*found, gd_script);
		found->epoch = now;
	}
	return found;
}

Variant HeroSkillCore::field(const Object *p_skill, Field p_field) {
	if (unlikely(!p_skill)) {
		return Variant();
	}
	const SkillClass *skill_class = class_of(p_skill);
	const int index = skill_class->field[p_field];
	if (index >= 0) {
		const GDScriptInstance *instance = static_cast<const GDScriptInstance *>(p_skill->get_script_instance());
		if (index < instance->member_count()) {
			return instance->member_by_index(index);
		}
	}
	return p_skill->get(field_names[p_field]);
}

Variant HeroSkillCore::hookp(Object *p_skill, Hook p_hook, const Variant **p_args, int p_argcount) {
	if (unlikely(!p_skill)) {
		return Variant();
	}
	const SkillClass *skill_class = class_of(p_skill);
	GDScriptFunction *function = skill_class->function[p_hook];
	if (function) {
		GDScriptInstance *instance = static_cast<GDScriptInstance *>(p_skill->get_script_instance());
		Callable::CallError error;
#ifdef DEBUG_ENABLED
		_ObjectDebugLock debug_lock(p_skill);
#endif
		const Variant ret = function->call(instance, p_args, p_argcount, error);
		return error.error == Callable::CallError::CALL_OK ? ret : Variant();
	}

	Callable::CallError error;
	const Variant ret = p_skill->callp(hook_names[p_hook], p_args, p_argcount, error);
	return error.error == Callable::CallError::CALL_OK ? ret : Variant();
}

Variant HeroSkillCore::script_static(const Ref<Script> &p_script, const StringName &p_name) {
	if (p_script.is_null()) {
		return Variant();
	}
	const GDScript *gd_script = Object::cast_to<GDScript>(p_script.ptr());
	if (gd_script) {
		Variant value;
		if (HeroScriptPeek::get_static(gd_script, p_name, value)) {
			return value;
		}
	}
	return p_script->get(p_name);
}

bool HeroSkillCore::native_base_on() const {
	if (!(bool)script_static(skill_script, use_native_base_name)) {
		return false;
	}
	return script_static(skill_script, base_core_name).get_validated_object() != nullptr;
}

const StringName &HeroSkillCore::action_for(int p_slot) const {
	static const StringName empty;
	return (p_slot >= 0 && p_slot < (int)action_names.size()) ? action_names[p_slot] : empty;
}

// HeroInput.is_held(action): _held.get(action, false). A pad of another class runs its own method.
bool HeroSkillCore::pad_held(Object *p_pad, const StringName &p_action) {
	ScriptInstance *instance = p_pad->get_script_instance();
	if (instance && instance->get_language() == GDScriptLanguage::get_singleton() && !instance->is_placeholder() &&
			static_cast<const GDScriptInstance *>(instance)->get_gdscript() == hero_input_script.ptr()) {
		const Dictionary held = f_pad_held.read(p_pad);
		return held.get(p_action, false);
	}
	return pad_is_held.call(p_pad, p_action);
}

// HeroInput.is_just_pressed(action): _just.get(action, false).
bool HeroSkillCore::pad_just(Object *p_pad, const StringName &p_action) {
	ScriptInstance *instance = p_pad->get_script_instance();
	if (instance && instance->get_language() == GDScriptLanguage::get_singleton() && !instance->is_placeholder() &&
			static_cast<const GDScriptInstance *>(instance)->get_gdscript() == hero_input_script.ptr()) {
		const Dictionary just = f_pad_just.read(p_pad);
		return just.get(p_action, false);
	}
	return pad_is_just.call(p_pad, p_action);
}

// HeroInput.held(player, action): the pad of a body with one, else the devices (the script).
bool HeroSkillCore::input_held(const Variant &p_player, const StringName &p_action) {
	Object *player = p_player.get_validated_object();
	Object *pad = hero_input_of(player);
	if (player && pad) {
		return pad_held(pad, p_action);
	}
	return input_held_static.call(p_player, p_action);
}

bool HeroSkillCore::input_just_pressed(const Variant &p_player, const StringName &p_action) {
	Object *player = p_player.get_validated_object();
	Object *pad = hero_input_of(player);
	if (player && pad) {
		return pad_just(pad, p_action);
	}
	return input_just_static.call(p_player, p_action);
}

// HeroInput.captured(player): a pad always owns the input.
bool HeroSkillCore::input_captured(const Variant &p_player) {
	Object *player = p_player.get_validated_object();
	if (player && hero_input_of(player)) {
		return true;
	}
	return input_captured_static.call(p_player);
}

// Skill.slot_pressed(slot, by): the pad of a body with one, else the script (devices and the
// ultimate chord).
bool HeroSkillCore::slot_pressed(int p_slot, const Variant &p_by) {
	Object *by = p_by.get_validated_object();
	Object *pad = hero_input_of(by);
	if (by && pad && p_slot >= 0 && p_slot < (int)action_names.size()) {
		return pad_held(pad, action_names[p_slot]);
	}
	return slot_pressed_static.call(p_slot, p_by);
}

bool HeroSkillCore::slot_just_pressed(int p_slot, const Variant &p_by) {
	Object *by = p_by.get_validated_object();
	Object *pad = hero_input_of(by);
	if (by && pad && p_slot >= 0 && p_slot < (int)action_names.size()) {
		return pad_just(pad, action_names[p_slot]);
	}
	return slot_just_static.call(p_slot, p_by);
}

HeroSkillLoadoutCore *HeroSkillCore::loadout_core_of(const Object *p_player) {
	if (!p_player) {
		return nullptr;
	}
	Object *loadout = f_player_loadout.read_object(p_player);
	if (!loadout) {
		return nullptr;
	}
	return Object::cast_to<HeroSkillLoadoutCore>(f_loadout_core.read_object(loadout));
}

bool HeroSkillCore::declares(Object *p_skill, const StringName &p_method) {
	ERR_FAIL_NULL_V(p_skill, false);
	Ref<Script> walk = p_skill->get_script();
	while (walk.is_valid() && walk->get_global_name() != skill_class_name) {
		const GDScript *gd_script = Object::cast_to<GDScript>(walk.ptr());
		if (gd_script) {
			if (gd_script->get_member_functions().has(p_method)) {
				return true;
			}
		} else if (walk->has_method(p_method)) {
			return true;
		}
		walk = walk->get_base_script();
	}
	return false;
}

// Skill._use_cap(): maxi(max_uses, 1).
int64_t HeroSkillCore::_use_cap(Object *p_skill) {
	if (overrides(p_skill, H_USE_CAP)) {
		return hook(p_skill, H_USE_CAP);
	}
	return VU::maxi((int64_t)field(p_skill, F_MAX_USES), 1);
}

// Skill._cooldown_rate(): the cooldown speed of player.skill_loadout, natively when that loadout has
// a core.
double HeroSkillCore::_cooldown_rate(Object *p_skill) {
	if (overrides(p_skill, H_COOLDOWN_RATE)) {
		return hook(p_skill, H_COOLDOWN_RATE);
	}
	Object *player = field(p_skill, F_PLAYER).get_validated_object();
	if (!player) {
		return 1.0;
	}
	Object *loadout = f_player_loadout.read_object(player);
	if (!loadout) {
		return 1.0;
	}
	HeroSkillLoadoutCore *loadout_core = Object::cast_to<HeroSkillLoadoutCore>(f_loadout_core.read_object(loadout));
	if (loadout_core) {
		return loadout_core->cooldown_rate_multiplier();
	}
	return loadout_cooldown_rate.call(loadout);
}

// Skill._refill_use(): one charge back; the next one starts recharging while charges are missing.
void HeroSkillCore::_refill_use(Object *p_skill) {
	if (overrides(p_skill, H_REFILL_USE)) {
		hook(p_skill, H_REFILL_USE);
		return;
	}
	const int64_t cap = _use_cap(p_skill);
	const int64_t now_uses = field(p_skill, F_USES);
	if (now_uses >= cap) {
		return;
	}

	set_field(p_skill, F_USES, now_uses + 1);
	if ((int64_t)field(p_skill, F_USES) < cap && (double)field(p_skill, F_COOLDOWN) > 0.0) {
		set_field(p_skill, F_COOLDOWN_LEFT, (double)field(p_skill, F_COOLDOWN));
	}
}

// Skill.tick() of the base class, line by line. A member the script reads as the left operand of an
// operator is read when the operator runs, after the call on its right (GDScript reads members in
// place), so the cooldown is read after the cooldown rate.
void HeroSkillCore::tick_base(Object *p_skill, double p_delta) {
	ERR_FAIL_NULL(p_skill);

	// The flag is false outside the practice range, so the call waits for it.
	if ((bool)script_static(practice_rules, infinite_skills_name) && (bool)practice_unlimited.call(field(p_skill, F_PLAYER))) {
		const int64_t cap = _use_cap(p_skill);
		set_field(p_skill, F_USES, cap);
		set_field(p_skill, F_COOLDOWN_LEFT, 0.0);
	}

	const double cast_left = field(p_skill, F_CAST_COOLDOWN_LEFT);
	if (cast_left > 0.0) {
		set_field(p_skill, F_CAST_COOLDOWN_LEFT, VU::maxf(cast_left - p_delta, 0.0));
	}

	if ((double)field(p_skill, F_COOLDOWN_LEFT) > 0.0) {
		const double rate = _cooldown_rate(p_skill);
		const double left = VU::maxf((double)field(p_skill, F_COOLDOWN_LEFT) - p_delta * rate, 0.0);
		set_field(p_skill, F_COOLDOWN_LEFT, left);
		if ((double)field(p_skill, F_COOLDOWN_LEFT) <= 0.0) {
			_refill_use(p_skill);
		}
	}

	if ((bool)field(p_skill, F_CONSUME_PRIMARY) && !input_held(field(p_skill, F_PLAYER), action_for(slot_primary))) {
		set_field(p_skill, F_CONSUME_PRIMARY, false);
	}

	if ((bool)field(p_skill, F_CONSUME_SECONDARY) && !input_held(field(p_skill, F_PLAYER), action_for(slot_secondary))) {
		set_field(p_skill, F_CONSUME_SECONDARY, false);
	}

	// Every skill ticks this each tick and most wait for no confirm, so the question is asked once.
	const bool awaiting = overrides(p_skill, H_AWAITING_CONFIRM) && (bool)hook(p_skill, H_AWAITING_CONFIRM);
	if (awaiting && input_just_pressed(field(p_skill, F_PLAYER), action_for(slot_primary))) {
		hook(p_skill, H_CONFIRM_WITH_PRIMARY);
	}

	if (awaiting) {
		hook(p_skill, H_TICK_LOOK_AIM_CANCEL);
	}
}

// Skill.tick_holstered() of the base class.
void HeroSkillCore::tick_holstered_base(Object *p_skill, double p_delta) {
	ERR_FAIL_NULL(p_skill);

	const double cast_left = field(p_skill, F_CAST_COOLDOWN_LEFT);
	if (cast_left > 0.0) {
		set_field(p_skill, F_CAST_COOLDOWN_LEFT, VU::maxf(cast_left - p_delta, 0.0));
	}

	if ((double)field(p_skill, F_COOLDOWN_LEFT) <= 0.0) {
		return;
	}

	const double rate = _cooldown_rate(p_skill);
	const double left = VU::maxf((double)field(p_skill, F_COOLDOWN_LEFT) - p_delta * rate, 0.0);
	set_field(p_skill, F_COOLDOWN_LEFT, left);
	if ((double)field(p_skill, F_COOLDOWN_LEFT) <= 0.0) {
		_refill_use(p_skill);
	}
}

bool HeroSkillCore::charge_ready(Object *p_skill) {
	ERR_FAIL_NULL_V(p_skill, false);
	return (int64_t)field(p_skill, F_USES) > 0 && (double)field(p_skill, F_CAST_COOLDOWN_LEFT) <= 0.0;
}

bool HeroSkillCore::can_start(Object *p_skill) {
	ERR_FAIL_NULL_V(p_skill, false);
	if (overrides(p_skill, H_CAN_START)) {
		return hook(p_skill, H_CAN_START);
	}
	HeroSkillLoadoutCore *loadout_core = loadout_core_of(field(p_skill, F_PLAYER).get_validated_object());
	if (loadout_core) {
		return loadout_core->skill_can_start_base(p_skill);
	}
	return hook(p_skill, H_CAN_START);
}

void HeroSkillCore::_bind_methods() {
	ClassDB::bind_method(D_METHOD("setup", "classes"), &HeroSkillCore::setup);
	ClassDB::bind_method(D_METHOD("declares", "skill", "method"), &HeroSkillCore::declares);
	ClassDB::bind_method(D_METHOD("tick_base", "skill", "delta"), &HeroSkillCore::tick_base);
	ClassDB::bind_method(D_METHOD("tick_holstered_base", "skill", "delta"), &HeroSkillCore::tick_holstered_base);
	ClassDB::bind_method(D_METHOD("cooldown_left", "skill"), &HeroSkillCore::cooldown_left);
	ClassDB::bind_method(D_METHOD("cast_cooldown_left", "skill"), &HeroSkillCore::cast_cooldown_left);
	ClassDB::bind_method(D_METHOD("uses", "skill"), &HeroSkillCore::uses);
	ClassDB::bind_method(D_METHOD("use_cap", "skill"), &HeroSkillCore::use_cap);
	ClassDB::bind_method(D_METHOD("is_held", "skill"), &HeroSkillCore::is_held);
	ClassDB::bind_method(D_METHOD("charge_ready", "skill"), &HeroSkillCore::charge_ready);
	ClassDB::bind_method(D_METHOD("can_start", "skill"), &HeroSkillCore::can_start);
	ClassDB::bind_method(D_METHOD("overrides_method", "skill", "method"), &HeroSkillCore::overrides_method);}
