/**************************************************************************/
/*  hero_skill_core.h                                                     */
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

#include "hero_fields.h"

#include "core/object/ref_counted.h"
#include "core/templates/hash_map.h"
#include "core/templates/local_vector.h"
#include "modules/gdscript/gdscript_function.h"

// One method of a game script called from native code, the way GDScriptInstance::callp() runs it but
// without the name lookups: the first call on a script finds the function the script runs for the
// name (walking the bases), the next calls run it at once. The function is found again when the
// object runs another script or any script changes (GDScript::name_cache_epoch). Objects with no
// GDScript, or names the script lacks (a native method), go through Object::callp().
class HeroCall {
	StringName name;
	const GDScript *script = nullptr;
	uint32_t epoch = 0;
	GDScriptFunction *function = nullptr;

public:
	HeroCall() {}
	explicit HeroCall(const StringName &p_name) :
			name(p_name) {}

	const StringName &get_name() const { return name; }

	Variant callp(Object *p_object, const Variant **p_args, int p_argcount);

	template <typename... VarArgs>
	Variant call(Object *p_object, VarArgs... p_args) {
		Variant args[sizeof...(p_args) + 1] = { p_args..., Variant() };
		const Variant *argptrs[sizeof...(p_args) + 1];
		for (uint32_t i = 0; i < sizeof...(p_args); i++) {
			argptrs[i] = &args[i];
		}
		return callp(p_object, sizeof...(p_args) == 0 ? nullptr : (const Variant **)argptrs, sizeof...(p_args));
	}

	// The function GDScriptInstance::callp() runs for p_name on p_script, or null.
	static GDScriptFunction *find_function(const GDScript *p_script, const StringName &p_name);
};

// One static function of a game class (a GDScript), such as HeroInput.held(), called as GDScript::callp()
// runs it, with the function found once per script change.
class HeroStaticCall {
	StringName name;
	Ref<Script> script;
	uint32_t epoch = 0;
	GDScriptFunction *function = nullptr;

public:
	HeroStaticCall() {}
	explicit HeroStaticCall(const StringName &p_name) :
			name(p_name) {}

	void set_script(const Ref<Script> &p_script) {
		script = p_script;
		epoch = 0;
		function = nullptr;
	}
	bool is_valid() const { return script.is_valid(); }

	Variant callp(const Variant **p_args, int p_argcount);

	template <typename... VarArgs>
	Variant call(VarArgs... p_args) {
		Variant args[sizeof...(p_args) + 1] = { p_args..., Variant() };
		const Variant *argptrs[sizeof...(p_args) + 1];
		for (uint32_t i = 0; i < sizeof...(p_args); i++) {
			argptrs[i] = &args[i];
		}
		return callp(sizeof...(p_args) == 0 ? nullptr : (const Variant **)argptrs, sizeof...(p_args));
	}
};

class HeroSkillLoadoutCore;

// Shared native base of the game's Skill class (components/skill/skill.gd). Skills are Resources of
// many GDScript classes, so nothing native can be their base: this one object (Skill._base_core) holds
// what every skill shares and runs the bookkeeping of the base class on a given skill.
//
// - Per skill class (script), once: which methods of the base some script below Skill declares (its
//   "hooks"), the function each hook runs, and the slots of the base variables. A hook the class does
//   not override has the base answer, so native code answers it without a call; an overridden hook
//   calls the class's GDScript, in the same order as the script would.
// - Skill.tick() and Skill.tick_holstered() of the base, the shared cooldown, cast pacing, charge
//   refill and press-consume bookkeeping. skill.gd calls these when the native base is on, so a
//   skill that overrides tick() and calls super.tick() gets the native base at the same point.
// - Readers of the skill state for other native code (AI): cooldown_left, uses, charge_ready, ...
class HeroSkillCore : public RefCounted {
	GDCLASS(HeroSkillCore, RefCounted);

public:
	// Methods of the base class that native code asks or calls.
	enum Hook {
		H_TICK,
		H_TICK_HOLSTERED,
		H_USE_CAP,
		H_COOLDOWN_RATE,
		H_REFILL_USE,
		H_AWAITING_CONFIRM,
		H_CONFIRM_WITH_PRIMARY,
		H_TICK_LOOK_AIM_CANCEL,
		H_CONSUMES_PRIMARY,
		H_IS_TOGGLE,
		H_IS_HOLD,
		H_IS_MOVEMENT_KIND,
		H_BLOCKS_ACTIONS,
		H_BLOCKS_MOVEMENT,
		H_BLOCKS_ATTACKS,
		H_RESISTS_CC,
		H_WORKS_OUT_OF_TIME,
		H_ALLOWS_CROUCH,
		H_ALLOWS_JUMP,
		H_KEEPS_GRAVITY,
		H_IS_SILENCED,
		H_RIDE_BLOCKED,
		H_LOCKS_ON_RIDE,
		H_CAN_START,
		H_INTERRUPT,
		H_RELEASE,
		H_MOVE_SPEED_MULTIPLIER,
		H_STEER_MOVEMENT,
		H_DRIVE_PLANAR,
		H_ATTACK_RATE_SCALE,
		H_COOLDOWN_RATE_SCALE,
		H_CLAIMS_JUMP,
		H_CLAIMS_WHEEL,
		H_CLAIMS_INTERACT,
		H_STEER_LEDGE,
		H_OWNS_WALL_STEP,
		H_WALL_READY_NORMAL,
		H_HOLDS_VIEW,
		H_BLOCKS_RELOAD,
		H_DISABLES_SKILL,
		H_HUD_SKILL_FOR,
		H_COUNT,
	};

	// Variables of the base class native code reads (and writes with Object::set()).
	enum Field {
		F_PLAYER,
		F_IS_HELD,
		F_SLOT,
		F_KIND,
		F_INNATE_INDEX,
		F_USES,
		F_MAX_USES,
		F_COOLDOWN,
		F_COOLDOWN_LEFT,
		F_CAST_COOLDOWN,
		F_CAST_COOLDOWN_LEFT,
		F_CONSUME_PRIMARY,
		F_CONSUME_SECONDARY,
		F_NEEDS_FREE_BODY,
		F_COUNT,
	};

	// What native code knows of one skill class. Entries live as long as the core and are refreshed in
	// place when the epoch moves, so a pointer to one stays valid across GDScript calls.
	struct SkillClass {
		const GDScript *script = nullptr;
		uint32_t epoch = 0;
		// Hooks some script below Skill declares.
		uint64_t overridden = 0;
		// What GDScriptInstance::callp() runs for each hook, or null (then Object::callp()).
		GDScriptFunction *function[H_COUNT] = {};
		// Member slot of each base variable, or -1 (then Object::get()).
		int field[F_COUNT] = {};
		bool melee = false;
		bool ultimate = false;
		bool run = false;

		_FORCE_INLINE_ bool overrides(Hook p_hook) const { return (overridden >> p_hook) & 1; }
	};

private:
	Ref<Script> skill_script;
	Ref<Script> melee_script;
	Ref<Script> ultimate_script;
	Ref<Script> run_script;
	Ref<Script> practice_rules;
	Ref<Script> hero_input_script;
	LocalVector<StringName> action_names;
	StringName skill_class_name;
	StringName infinite_skills_name;
	StringName use_native_base_name;
	StringName base_core_name;

	StringName hook_names[H_COUNT];
	StringName field_names[F_COUNT];

	HashMap<const GDScript *, SkillClass *> classes;
	SkillClass generic;
	// The last class found, as most lookups ask for the same skill again.
	const GDScript *last_script = nullptr;
	SkillClass *last_class = nullptr;

	HeroStaticCall practice_unlimited{ "unlimited_skills" };
	HeroStaticCall input_held_static{ "held" };
	HeroStaticCall input_just_static{ "just_pressed" };
	HeroStaticCall input_captured_static{ "captured" };
	HeroStaticCall slot_pressed_static{ "slot_pressed" };
	HeroStaticCall slot_just_static{ "slot_just_pressed" };

	HeroField f_pad_held{ "_held" };
	HeroField f_pad_just{ "_just" };
	HeroField f_player_hero_input{ "hero_input" };
	HeroField f_player_loadout{ "skill_loadout" };
	HeroField f_loadout_core{ "_core" };
	HeroCall pad_is_held{ "is_held" };
	HeroCall pad_is_just{ "is_just_pressed" };
	HeroCall loadout_cooldown_rate{ "cooldown_rate_multiplier" };

	void _fill_class(SkillClass &r_class, const GDScript *p_script);
	double _cooldown_rate(Object *p_skill);
	void _refill_use(Object *p_skill);
	int64_t _use_cap(Object *p_skill);

protected:
	static void _bind_methods();

public:
	HeroSkillCore();
	~HeroSkillCore();

	// Takes the classes and constants the base asks: "Skill", "MeleeSkill", "UltimateSkill", "RunSkill",
	// "PracticeRules", "HeroInput" (scripts), "action_names" (Skill.ACTION_NAMES), "slot_primary",
	// "slot_secondary", "slot_ultimate", "slot_melee" (Skill.Slot), "kind_attack", "kind_movement"
	// (Skill.Kind).
	void setup(const Dictionary &p_classes);

	int slot_primary = 0;
	int slot_secondary = 1;
	int slot_ultimate = 5;
	int slot_melee = 6;
	int kind_attack = 0;
	int kind_movement = 1;

	// Class of p_skill; never null (an object with no GDScript gets a class that calls everything).
	const SkillClass *class_of(const Object *p_skill);
	bool overrides(const Object *p_skill, Hook p_hook) { return class_of(p_skill)->overrides(p_hook); }

	Variant field(const Object *p_skill, Field p_field);
	void set_field(Object *p_skill, Field p_field, const Variant &p_value) { p_skill->set(field_names[p_field], p_value); }

	Variant hookp(Object *p_skill, Hook p_hook, const Variant **p_args, int p_argcount);
	template <typename... VarArgs>
	Variant hook(Object *p_skill, Hook p_hook, VarArgs... p_args) {
		Variant args[sizeof...(p_args) + 1] = { p_args..., Variant() };
		const Variant *argptrs[sizeof...(p_args) + 1];
		for (uint32_t i = 0; i < sizeof...(p_args); i++) {
			argptrs[i] = &args[i];
		}
		return hookp(p_skill, p_hook, sizeof...(p_args) == 0 ? nullptr : (const Variant **)argptrs, sizeof...(p_args));
	}

	// Reads a static variable of a GDScript class (constants first, as `Class.name` does).
	static Variant script_static(const Ref<Script> &p_script, const StringName &p_name);
	// Skill.use_native_base and Skill._base_core, read live.
	bool native_base_on() const;

	// The input helpers of HeroInput and Skill: a body with a pad reads the pad's dictionaries, any
	// other caller (the real devices) runs the GDScript static helper.
	bool pad_held(Object *p_pad, const StringName &p_action);
	bool pad_just(Object *p_pad, const StringName &p_action);
	bool input_held(const Variant &p_player, const StringName &p_action);
	bool input_just_pressed(const Variant &p_player, const StringName &p_action);
	bool input_captured(const Variant &p_player);
	bool slot_pressed(int p_slot, const Variant &p_by);
	bool slot_just_pressed(int p_slot, const Variant &p_by);
	const StringName &action_for(int p_slot) const;
	Object *hero_input_of(const Object *p_player) { return p_player ? f_player_hero_input.read_object(p_player) : nullptr; }
	// The native core of player.skill_loadout, or null.
	HeroSkillLoadoutCore *loadout_core_of(const Object *p_player);

	// SkillLoadout._declared_by(skill).has(name), done right: a script below Skill declares the method
	// (Script.get_script_method_list() also lists the base methods, so the script version lists every
	// method for every class; the base answers are neutral, so both give the same loadout answers).
	bool declares(Object *p_skill, const StringName &p_method);
	bool overrides_method(Object *p_skill, const StringName &p_method) { return declares(p_skill, p_method); }

	// Skill.tick() and Skill.tick_holstered() of the base class.
	void tick_base(Object *p_skill, double p_delta);
	void tick_holstered_base(Object *p_skill, double p_delta);

	// Readers of the skill state, for native code such as the bot AI.
	double cooldown_left(Object *p_skill) { return field(p_skill, F_COOLDOWN_LEFT); }
	double cast_cooldown_left(Object *p_skill) { return field(p_skill, F_CAST_COOLDOWN_LEFT); }
	int64_t uses(Object *p_skill) { return field(p_skill, F_USES); }
	int64_t use_cap(Object *p_skill) { return _use_cap(p_skill); }
	bool is_held(Object *p_skill) { return field(p_skill, F_IS_HELD); }
	// The charge and pacing gates of can_start(): a charge left and no cast pacing running.
	bool charge_ready(Object *p_skill);
	// Skill.can_start(): the class's own when it overrides it, else the base answer natively.
	bool can_start(Object *p_skill);
};
