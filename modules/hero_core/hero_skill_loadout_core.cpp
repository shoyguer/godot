/**************************************************************************/
/*  hero_skill_loadout_core.cpp                                           */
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

#include "hero_skill_loadout_core.h"

#include "core/object/class_db.h"
#include "core/string/print_string.h"
#include "core/variant/variant_utility.h"
#include "scene/main/node.h"

// GDScript `float` values are doubles; maxf is the helper the GDScript utility calls.
using VU = VariantUtilityFunctions;
using SC = HeroSkillCore;

void HeroSkillLoadoutCore::setup(Object *p_loadout, const Ref<HeroSkillCore> &p_core, const Dictionary &p_classes) {
	Node *loadout = Object::cast_to<Node>(p_loadout);
	ERR_FAIL_NULL_MSG(loadout, "HeroSkillLoadoutCore needs the SkillLoadout node.");
	ERR_FAIL_COND_MSG(p_core.is_null(), "HeroSkillLoadoutCore needs the shared HeroSkillCore (Skill._base_core).");
	loadout_id = loadout->get_instance_id();
	core = p_core;
	const Ref<Script> tint = p_classes.get("EnemyTint", Variant());
	tint_begin.set_script(tint);
	tint_end.set_script(tint);
	part_skills = p_classes.get("part_skills", 7);
	part_cooldown = p_classes.get("part_cooldown", 8);
	scale_floor = p_classes.get("scale_floor", 0.05);
	launch_idle = p_classes.get("launch_idle", 0);
}

Node *HeroSkillLoadoutCore::_loadout() const {
	return Object::cast_to<Node>(ObjectDB::get_instance(loadout_id));
}

// SkillLoadout.skill_at(slot).
Object *HeroSkillLoadoutCore::_skill_at(Object *p_loadout, int p_slot) {
	const Array skills = f_skills.read(p_loadout);
	if (p_slot < 0 || p_slot >= skills.size()) {
		return nullptr;
	}
	return skills[p_slot].get_validated_object();
}

bool HeroSkillLoadoutCore::_verify_bool(bool p_native, Object *p_player, HeroCall &p_call) {
	if (likely(!verify)) {
		return p_native;
	}
	const bool script = p_call.call(p_player);
	if (script != p_native) {
		verify_mismatches++;
		if (verify_mismatches <= 10) {
			print_line(vformat("HeroSkillLoadoutCore verify: %s native %s, script %s", p_call.get_name(), p_native, script));
		}
	}
	return p_native;
}

// Body predicates whose GDScript is one line over variables of the body or of a controller it always
// has: the same reads, natively.

// is_launch_locked(): _launch and _launch.is_locked(), which is _phase != Phase.IDLE.
bool HeroSkillLoadoutCore::_is_launch_locked(Object *p_player) {
	Object *launch = c_launch.read_object(p_player);
	const bool locked = launch && (int64_t)launch_phase.read(launch) != launch_idle;
	return _verify_bool(locked, p_player, v_is_launch_locked);
}

// is_exiled(): _chrono != null and _chrono.exiled.
bool HeroSkillLoadoutCore::_is_exiled(Object *p_player) {
	Object *chrono = c_chrono.read_object(p_player);
	const bool exiled = chrono && (bool)chrono_exiled.read(chrono);
	return _verify_bool(exiled, p_player, v_is_exiled);
}

// is_max_ecstatic(): the siren's enchant, then the ecstasy at max.
bool HeroSkillLoadoutCore::_is_max_ecstatic(Object *p_player) {
	bool max = false;
	Object *siren = c_siren.read_object(p_player);
	if (siren && (bool)siren_enchanted.read(siren)) {
		max = true;
	} else {
		Object *ecstasy = c_ecstasy.read_object(p_player);
		max = ecstasy && (bool)ecstasy_max.read(ecstasy);
	}
	return _verify_bool(max, p_player, v_is_max_ecstatic);
}

// is_yanked(): _yank_left > 0.0.
bool HeroSkillLoadoutCore::_is_yanked(Object *p_player) {
	const bool yanked = (double)c_yank_left.read(p_player) > 0.0;
	return _verify_bool(yanked, p_player, v_is_yanked);
}

// is_shoulder_riding(): ride_carrier_peer != 0.
bool HeroSkillLoadoutCore::_is_shoulder_riding(Object *p_player) {
	const bool riding = (int64_t)c_ride_carrier_peer.read(p_player) != 0;
	return _verify_bool(riding, p_player, v_is_shoulder_riding);
}

// is_ledge_climbing(): _ledge != null and _ledge.is_climbing(). A body with no ledge climb answers
// natively; one with a climb asks it.
bool HeroSkillLoadoutCore::_is_ledge_climbing(Object *p_player) {
	if (!c_ledge.read_object(p_player)) {
		return _verify_bool(false, p_player, c_is_ledge_climbing);
	}
	return c_is_ledge_climbing.call(p_player);
}

// time_scale_of(part): _chrono.part_scale(part) if _chrono else 1.0, part_scale reading _scale.
double HeroSkillLoadoutCore::_time_scale_of(Object *p_player, int p_part) {
	double scale = 1.0;
	Object *chrono = c_chrono.read_object(p_player);
	if (chrono) {
		const PackedFloat32Array scales = chrono_scale.read(chrono);
		scale = p_part < scales.size() ? (double)scales[p_part] : 1.0;
	}
	if (unlikely(verify)) {
		const double script = v_time_scale_of.call(p_player, p_part);
		if (script != scale) {
			verify_mismatches++;
			if (verify_mismatches <= 10) {
				print_line(vformat("HeroSkillLoadoutCore verify: time_scale_of(%d) native %f, script %f", p_part, scale, script));
			}
		}
	}
	return scale;
}

// time_scale_relative(part): time_scale_of(part) / maxf(time_scale_of(SKILLS), SCALE_FLOOR).
double HeroSkillLoadoutCore::_time_scale_relative(Object *p_player, int p_part) {
	const double skills = _time_scale_of(p_player, part_skills);
	return _time_scale_of(p_player, p_part) / VU::maxf(skills, scale_floor);
}

// Skill answers.

// A hook whose base answer is false.
bool HeroSkillLoadoutCore::_s_bool(Object *p_skill, SC::Hook p_hook) {
	return core->overrides(p_skill, p_hook) && (bool)core->hook(p_skill, p_hook);
}

// Skill.is_movement_kind(): kind == Kind.MOVEMENT.
bool HeroSkillLoadoutCore::_s_is_movement_kind(Object *p_skill) {
	if (core->overrides(p_skill, SC::H_IS_MOVEMENT_KIND)) {
		return core->hook(p_skill, SC::H_IS_MOVEMENT_KIND);
	}
	return (int64_t)core->field(p_skill, SC::F_KIND) == core->kind_movement;
}

bool HeroSkillLoadoutCore::_s_awaiting(Object *p_skill) {
	return _s_bool(p_skill, SC::H_AWAITING_CONFIRM);
}

// Skill.consumes_primary(): awaiting_primary_confirm() or _consume_primary_until_release.
bool HeroSkillLoadoutCore::_s_consumes_primary(Object *p_skill) {
	if (core->overrides(p_skill, SC::H_CONSUMES_PRIMARY)) {
		return core->hook(p_skill, SC::H_CONSUMES_PRIMARY);
	}
	return _s_awaiting(p_skill) || (bool)core->field(p_skill, SC::F_CONSUME_PRIMARY);
}

// Skill.locks_on_ride(): a movement skill, needs_free_body, the ultimate slot or an UltimateSkill.
bool HeroSkillLoadoutCore::_s_locks_on_ride(Object *p_skill) {
	if (core->overrides(p_skill, SC::H_LOCKS_ON_RIDE)) {
		return core->hook(p_skill, SC::H_LOCKS_ON_RIDE);
	}
	if (_s_is_movement_kind(p_skill) || (bool)core->field(p_skill, SC::F_NEEDS_FREE_BODY)) {
		return true;
	}
	return (int64_t)core->field(p_skill, SC::F_SLOT) == core->slot_ultimate || core->class_of(p_skill)->ultimate;
}

// Skill.ride_blocked(): player != null and player.is_shoulder_riding() and locks_on_ride().
bool HeroSkillLoadoutCore::_s_ride_blocked(Object *p_skill) {
	if (core->overrides(p_skill, SC::H_RIDE_BLOCKED)) {
		return core->hook(p_skill, SC::H_RIDE_BLOCKED);
	}
	Object *player = core->field(p_skill, SC::F_PLAYER).get_validated_object();
	return player && _is_shoulder_riding(player) && _s_locks_on_ride(p_skill);
}

// Skill.is_silenced(): ice or a stun, or a silence on anything but primary fire.
bool HeroSkillLoadoutCore::_s_is_silenced(Object *p_skill) {
	if (core->overrides(p_skill, SC::H_IS_SILENCED)) {
		return core->hook(p_skill, SC::H_IS_SILENCED);
	}
	Object *player = core->field(p_skill, SC::F_PLAYER).get_validated_object();
	if (player && _call_bool(player, c_is_held_still)) {
		return true;
	}
	if (!player || !_call_bool(player, c_is_silenced)) {
		return false;
	}
	Object *loadout = c_skill_loadout.read_object(player);
	if (!loadout) {
		return true;
	}
	if (loadout == _loadout()) {
		return !is_primary_skill(p_skill);
	}
	return !(bool)l_is_primary_skill.call(loadout, p_skill);
}

// skill.tick(delta): the native base when the class keeps the base tick, else the class's tick (whose
// super.tick() reaches the native base through skill.gd).
void HeroSkillLoadoutCore::_s_tick(Object *p_skill, double p_delta, bool p_native_base) {
	if (p_native_base && !core->overrides(p_skill, SC::H_TICK)) {
		core->tick_base(p_skill, p_delta);
	} else {
		core->hook(p_skill, SC::H_TICK, p_delta);
	}
}

void HeroSkillLoadoutCore::_s_tick_holstered(Object *p_skill, double p_delta, bool p_native_base) {
	if (p_native_base && !core->overrides(p_skill, SC::H_TICK_HOLSTERED)) {
		core->tick_holstered_base(p_skill, p_delta);
	} else {
		core->hook(p_skill, SC::H_TICK_HOLSTERED, p_delta);
	}
}

// SkillLoadout.physics_process(delta).
void HeroSkillLoadoutCore::physics_process(double p_delta) {
	Node *loadout = _loadout();
	ERR_FAIL_NULL(loadout);
	const Variant player_v = f_player.read(loadout);
	Object *player = player_v.get_validated_object();
	if (player) {
		Node *node = Object::cast_to<Node>(player);
		const bool authority = node ? node->is_multiplayer_authority() : (bool)c_is_multiplayer_authority.call(player);
		if (!authority) {
			return;
		}
	}

	// Effects the skills spawn this tick belong to this player, so an enemy's turn red.
	tint_begin.call(player_v);
	// Slowed time stretches every skill timer. Cooldown, fire and reload rates divide this scale out.
	tick_skills(p_delta * (player ? _time_scale_of(player, part_skills) : 1.0));
	tint_end.call();
}

// SkillLoadout._tick_skills(delta): routes input to every skill and ticks every skill once.
void HeroSkillLoadoutCore::tick_skills(double p_delta) {
	Node *loadout = _loadout();
	ERR_FAIL_NULL(loadout);
	ERR_FAIL_COND(core.is_null());
	const bool native_base = core->native_base_on();
	const Variant player_v = f_player.read(loadout);
	Object *player = player_v.get_validated_object();

	_tick_gun_select(loadout, player);
	const bool captured = core->input_captured(player_v);
	// The melee cuts the skills on its cancel list first, so their locks and holds never read the press.
	Object *melee = _skill_at(loadout, core->slot_melee);
	if (melee && core->class_of(melee)->melee && captured && !_s_is_held(melee)) {
		if (core->slot_pressed(core->slot_melee, player_v)) {
			l_cut_for_melee.call(loadout, melee);
		}
	}

	const bool locked = _is_action_locked(loadout, player);
	const bool primary_consumed = _primary_is_consumed(loadout);
	const Variant holder_v = _attack_holder(loadout);
	Object *holder = holder_v.get_validated_object();
	const bool reload_now = _reload_pressed(loadout, player, captured, locked, p_delta);
	if (reload_now) {
		l_press_reload_sweet_spots.call(loadout);
	}

	// A hard hit drops every reload. Each one starts over once the body is free.
	if (locked || _reload_broken(player)) {
		l_interrupt_reloads.call(loadout);
	}

	{
		const Array restarts = f_reload_restarts.read(loadout);
		if (!restarts.is_empty()) {
			l_restart_reloads.call(loadout, captured, locked);
		}
	}

	const bool climbing = player && _is_ledge_climbing(player);
	const Array skills = f_skills.read(loadout);
	for (int i = 0; i < skills.size(); i++) {
		// Holds the skill for the iteration, as the loop variable of the script does.
		const Variant skill_v = skills[i];
		Object *skill = skill_v.get_validated_object();
		if (!skill) {
			continue;
		}

		// An idle skill with no press only ticks, whatever the locks say. The checks below decide for
		// a held skill or a press.
		if (!climbing && !locked && !_s_is_held(skill) && !_press_wanted(skill, player, captured)) {
			_s_tick(skill, p_delta, native_base);
			continue;
		}

		// A ledge climb holds fire and casts. A movement skill cancels the climb and starts.
		if (climbing && !_s_is_movement_kind(skill)) {
			if (_s_is_held(skill)) {
				_s_interrupt(skill);
			}
			_s_tick(skill, p_delta, native_base);
			continue;
		}

		if (locked && !_s_bool(skill, SC::H_BLOCKS_ACTIONS) && !_free_out_of_time(skill, player)) {
			if (_s_bool(skill, SC::H_RESISTS_CC)) {
				_s_tick(skill, p_delta, native_base);
				continue;
			}
			if (_s_is_held(skill)) {
				_s_interrupt(skill);
			}
			continue;
		}

		if (player && _is_max_ecstatic(player)) {
			if (_s_is_held(skill) && !_s_bool(skill, SC::H_RESISTS_CC)) {
				_s_interrupt(skill);
			}
			_s_tick(skill, p_delta, native_base);
			continue;
		}

		if (_s_is_silenced(skill) && !_s_bool(skill, SC::H_RESISTS_CC)) {
			if (_s_is_held(skill)) {
				_s_interrupt(skill);
			}
			_s_tick(skill, p_delta, native_base);
			continue;
		}

		if (player && _call_bool(player, c_is_mobility_locked) && _s_is_movement_kind(skill)) {
			if (_s_is_held(skill)) {
				_s_interrupt(skill);
			}
			_s_tick(skill, p_delta, native_base);
			continue;
		}

		if (player && _call_bool(player, c_is_escape_locked) && _s_is_movement_kind(skill)) {
			if (_s_is_held(skill)) {
				_s_interrupt(skill);
			}
			_s_tick(skill, p_delta, native_base);
			continue;
		}

		// On an ally's shoulder the skills that move the body and the ultimate stay locked.
		if (_s_ride_blocked(skill)) {
			if (_s_is_held(skill)) {
				_s_interrupt(skill);
			}
			_s_tick(skill, p_delta, native_base);
			continue;
		}

		if (_s_slot(skill) == core->slot_primary && primary_consumed) {
			if (_s_is_held(skill)) {
				_s_interrupt(skill);
			}
			_s_tick(skill, p_delta, native_base);
			continue;
		}

		if (_attack_held_back(skill, holder)) {
			if (_s_is_held(skill)) {
				_s_interrupt(skill);
			}
			_s_tick(skill, p_delta, native_base);
			continue;
		}

		if (_s_bool(skill, SC::H_IS_TOGGLE)) {
			_tick_toggle(loadout, skill, player, captured);
		} else {
			const bool wants_held = captured && core->slot_pressed(_s_slot(skill), player_v);
			if (wants_held && !_s_is_held(skill)) {
				if (_can_start_hold(loadout, skill, player, captured)) {
					l_try_press.call(loadout, skill_v);
				}
			} else if (!wants_held && _s_is_held(skill)) {
				_s_release(skill);
			}
		}

		_s_tick(skill, p_delta, native_base);
	}

	_tick_innate(loadout, player, p_delta, native_base);
	_tick_holstered(loadout, p_delta, native_base);
	if (reload_now) {
		l_try_reload.call(loadout);
	}

	_watch_hud_lends(loadout);
}

// SkillLoadout._tick_gun_select(): swaps guns on the weapon keys.
void HeroSkillLoadoutCore::_tick_gun_select(Node *p_loadout, Object *p_player) {
	if (!((int64_t)f_gun_count.read(p_loadout) > 1) || !p_player || (bool)c_is_dead.read(p_player)) {
		return;
	}

	if ((bool)c_is_dummy.read(p_player) && !c_hero_input.read_object(p_player)) {
		return;
	}

	if (_call_bool(p_player, c_blocks_gameplay_input) || _is_max_ecstatic(p_player)) {
		return;
	}

	Node *node = Object::cast_to<Node>(p_player);
	if (!(node ? node->is_multiplayer_authority() : (bool)c_is_multiplayer_authority.call(p_player))) {
		return;
	}

	const Variant player_v = p_player;
	if (!core->input_captured(player_v)) {
		return;
	}

	if (core->input_just_pressed(player_v, weapon_1)) {
		c_equip_gun.call(p_player, 0);
	} else if (core->input_just_pressed(player_v, weapon_2)) {
		c_equip_gun.call(p_player, 1);
	} else if (core->input_just_pressed(player_v, weapon_swap)) {
		c_equip_gun.call(p_player, (int64_t)1 - (int64_t)f_gun.read(p_loadout));
	} else if (_wheel_swap_pressed(p_loadout, p_player)) {
		c_equip_gun.call(p_player, (int64_t)1 - (int64_t)f_gun.read(p_loadout));
	}
}

bool HeroSkillLoadoutCore::_wheel_swap_pressed(Node *p_loadout, Object *p_player) {
	const Variant player_v = p_player;
	const bool next = core->input_just_pressed(player_v, weapon_next);
	const bool previous = core->input_just_pressed(player_v, weapon_previous);
	if (!next && !previous) {
		return false;
	}
	return !claims_wheel();
}

bool HeroSkillLoadoutCore::_primary_is_consumed(Node *p_loadout) {
	const Array skills = f_skills.read(p_loadout);
	for (int i = 0; i < skills.size(); i++) {
		Object *skill = skills[i].get_validated_object();
		if (skill && _s_consumes_primary(skill)) {
			return true;
		}
	}
	return false;
}

// First skill holding back every attack, or null.
Object *HeroSkillLoadoutCore::_attack_holder(Node *p_loadout) {
	const Array blockers = f_attack_blockers.read(p_loadout);
	for (int i = 0; i < blockers.size(); i++) {
		Object *skill = blockers[i].get_validated_object();
		if (skill && _s_bool(skill, SC::H_BLOCKS_ATTACKS)) {
			return skill;
		}
	}
	return nullptr;
}

// SkillLoadout._reload_pressed(): false at once with no tap window and no reload press; anything else
// runs the script, which starts with the same two reads.
bool HeroSkillLoadoutCore::_reload_pressed(Node *p_loadout, Object *p_player, bool p_captured, bool p_locked, double p_delta) {
	const double tap_left = f_reload_tap_left.read(p_loadout);
	if (tap_left > 0.0 || core->input_just_pressed(f_player.read(p_loadout), reload_action)) {
		return l_reload_pressed.call(p_loadout, p_captured, p_locked, p_delta);
	}
	return false;
}

// SkillLoadout._reload_broken(): a stun, ice, a launch, a carry, a yank or the full Ecstasy.
bool HeroSkillLoadoutCore::_reload_broken(Object *p_player) {
	if (!p_player) {
		return false;
	}
	if (_call_bool(p_player, c_is_held_still) || _is_launch_locked(p_player)) {
		return true;
	}
	return _is_yanked(p_player) || _is_max_ecstatic(p_player);
}

bool HeroSkillLoadoutCore::_free_out_of_time(Object *p_skill, Object *p_player) {
	if (!p_player || !_is_exiled(p_player) || _is_launch_locked(p_player)) {
		return false;
	}
	return _s_bool(p_skill, SC::H_WORKS_OUT_OF_TIME);
}

bool HeroSkillLoadoutCore::_attack_held_back(Object *p_skill, Object *p_holder) {
	if (!p_holder || p_holder == p_skill) {
		return false;
	}
	return (int64_t)core->field(p_skill, SC::F_KIND) == core->kind_attack;
}

// SkillLoadout._press_wanted(): the held bind, or the tap of a toggle.
bool HeroSkillLoadoutCore::_press_wanted(Object *p_skill, Object *p_player, bool p_captured) {
	if (!p_captured) {
		return false;
	}
	const Variant player_v = p_player;
	if (_s_bool(p_skill, SC::H_IS_TOGGLE)) {
		return core->slot_just_pressed(_s_slot(p_skill), player_v);
	}
	return core->slot_pressed(_s_slot(p_skill), player_v);
}

void HeroSkillLoadoutCore::_tick_toggle(Node *p_loadout, Object *p_skill, Object *p_player, bool p_captured) {
	if (!p_captured) {
		if (_s_is_held(p_skill)) {
			_s_interrupt(p_skill);
		}
		return;
	}

	if (!core->slot_just_pressed(_s_slot(p_skill), Variant(p_player))) {
		return;
	}

	if (_s_is_held(p_skill)) {
		_s_release(p_skill);
	} else {
		l_try_press.call(p_loadout, p_skill);
	}
}

bool HeroSkillLoadoutCore::_can_start_hold(Node *p_loadout, Object *p_skill, Object *p_player, bool p_captured) {
	if (!_s_bool(p_skill, SC::H_IS_HOLD)) {
		return true;
	}
	const int slot = _s_slot(p_skill);
	if (slot != core->slot_primary && slot != core->slot_secondary) {
		return true;
	}
	if (_paired_hold_active(p_loadout, p_skill)) {
		return false;
	}
	return !_same_frame_dual_hold(p_loadout, p_skill, p_player, p_captured);
}

bool HeroSkillLoadoutCore::_paired_hold_active(Node *p_loadout, Object *p_skill) {
	const int other_slot = _s_slot(p_skill) == core->slot_primary ? core->slot_secondary : core->slot_primary;
	Object *other = _skill_at(p_loadout, other_slot);
	return other && _s_bool(other, SC::H_IS_HOLD) && _s_is_held(other);
}

bool HeroSkillLoadoutCore::_same_frame_dual_hold(Node *p_loadout, Object *p_skill, Object *p_player, bool p_captured) {
	Object *primary = _skill_at(p_loadout, core->slot_primary);
	Object *secondary = _skill_at(p_loadout, core->slot_secondary);
	if (!primary || !secondary) {
		return false;
	}
	if (!_s_bool(primary, SC::H_IS_HOLD) || !_s_bool(secondary, SC::H_IS_HOLD)) {
		return false;
	}
	const Variant player_v = p_player;
	const bool primary_new = p_captured && core->input_just_pressed(player_v, core->action_for(core->slot_primary));
	const bool secondary_new = p_captured && core->input_just_pressed(player_v, core->action_for(core->slot_secondary));
	if (!primary_new || !secondary_new) {
		return false;
	}
	return _s_slot(p_skill) == core->slot_secondary;
}

// SkillLoadout._tick_innate(): the locks only stop a held skill, so an idle one skips the checks.
void HeroSkillLoadoutCore::_tick_innate(Node *p_loadout, Object *p_player, double p_delta, bool p_native_base) {
	if (!p_player) {
		return;
	}
	const Array innate = f_innate.read(p_loadout);
	for (int i = 0; i < innate.size(); i++) {
		const Variant skill_v = innate[i];
		Object *skill = skill_v.get_validated_object();
		if (!skill) {
			continue;
		}

		if (_s_is_held(skill)) {
			const bool silenced = _s_is_silenced(skill) && !_s_bool(skill, SC::H_RESISTS_CC);
			const bool mobility_locked = _call_bool(p_player, c_is_mobility_locked) && _s_is_movement_kind(skill);
			if (silenced || _is_max_ecstatic(p_player) || mobility_locked || _s_ride_blocked(skill)) {
				_s_interrupt(skill);
			}
		}

		_s_tick(skill, p_delta, p_native_base);
	}
}

// SkillLoadout._tick_holstered(): keeps the charges of the put away gun recharging.
void HeroSkillLoadoutCore::_tick_holstered(Node *p_loadout, double p_delta, bool p_native_base) {
	const int64_t gun_count = f_gun_count.read(p_loadout);
	for (int64_t index = 0; index < gun_count; index++) {
		if (index == (int64_t)f_gun.read(p_loadout)) {
			continue;
		}

		const Array primary_by_gun = f_primary_by_gun.read(p_loadout);
		if (index < primary_by_gun.size()) {
			const Variant primary_v = primary_by_gun[index];
			Object *primary = primary_v.get_validated_object();
			if (primary) {
				_s_tick_holstered(primary, p_delta, p_native_base);
			}
		}

		const Array secondary_by_gun = f_secondary_by_gun.read(p_loadout);
		if (index < secondary_by_gun.size()) {
			const Variant secondary_v = secondary_by_gun[index];
			Object *secondary = secondary_v.get_validated_object();
			if (secondary) {
				_s_tick_holstered(secondary, p_delta, p_native_base);
			}
		}
	}
}

// SkillLoadout._watch_hud_lends(): a loadout no HUD listens to drops what it saw; one with a HUD runs
// the script.
void HeroSkillLoadoutCore::_watch_hud_lends(Node *p_loadout) {
	if (!p_loadout->has_connections(changed_signal)) {
		Array lends = f_hud_lends.read(p_loadout);
		if (!lends.is_empty()) {
			lends.clear();
		}
		return;
	}
	l_watch_hud_lends.call(p_loadout);
}

bool HeroSkillLoadoutCore::_is_action_locked(Node *p_loadout, Object *p_player) {
	if (p_player && _is_launch_locked(p_player)) {
		return true;
	}

	// Outside of time nobody shoots or casts.
	if (p_player && _is_exiled(p_player)) {
		return true;
	}

	const Array blockers = f_action_blockers.read(p_loadout);
	for (int i = 0; i < blockers.size(); i++) {
		Object *skill = blockers[i].get_validated_object();
		if (skill && _s_bool(skill, SC::H_BLOCKS_ACTIONS)) {
			return true;
		}
	}
	return false;
}

// The loadout queries. Each reads its skill list from the loadout and asks only the skills whose class
// declares the query; a skill keeping the base answer changes nothing (x * 1.0, the input as is).

bool HeroSkillLoadoutCore::is_action_locked() {
	Node *loadout = _loadout();
	ERR_FAIL_NULL_V(loadout, false);
	return _is_action_locked(loadout, f_player.read_object(loadout));
}

bool HeroSkillLoadoutCore::is_movement_locked() {
	Node *loadout = _loadout();
	ERR_FAIL_NULL_V(loadout, false);
	Object *player = f_player.read_object(loadout);
	if (player && (int64_t)c_motion_holds.read(player) > 0) {
		return true;
	}
	const Array blockers = f_movement_blockers.read(loadout);
	for (int i = 0; i < blockers.size(); i++) {
		Object *skill = blockers[i].get_validated_object();
		if (skill && _s_bool(skill, SC::H_BLOCKS_MOVEMENT)) {
			return true;
		}
	}
	return false;
}

bool HeroSkillLoadoutCore::falls_while_locked() {
	Node *loadout = _loadout();
	ERR_FAIL_NULL_V(loadout, false);
	Object *player = f_player.read_object(loadout);
	if (player && (int64_t)c_motion_holds.read(player) > 0) {
		return false;
	}
	bool falls = false;
	const Array blockers = f_movement_blockers.read(loadout);
	for (int i = 0; i < blockers.size(); i++) {
		Object *skill = blockers[i].get_validated_object();
		if (!skill || !_s_bool(skill, SC::H_BLOCKS_MOVEMENT)) {
			continue;
		}
		if (!_s_bool(skill, SC::H_KEEPS_GRAVITY)) {
			return false;
		}
		falls = true;
	}
	return falls;
}

bool HeroSkillLoadoutCore::is_crouch_locked() {
	Node *loadout = _loadout();
	ERR_FAIL_NULL_V(loadout, false);
	Object *player = f_player.read_object(loadout);
	if (player && (_is_launch_locked(player) || _is_exiled(player))) {
		return true;
	}
	const Array blockers = f_action_blockers.read(loadout);
	for (int i = 0; i < blockers.size(); i++) {
		Object *skill = blockers[i].get_validated_object();
		if (skill && _s_bool(skill, SC::H_BLOCKS_ACTIONS) && !_s_bool(skill, SC::H_ALLOWS_CROUCH)) {
			return true;
		}
	}
	return false;
}

bool HeroSkillLoadoutCore::is_jump_locked() {
	Node *loadout = _loadout();
	ERR_FAIL_NULL_V(loadout, false);
	Object *player = f_player.read_object(loadout);
	if (player && _is_launch_locked(player)) {
		return true;
	}
	const Array blockers = f_action_blockers.read(loadout);
	for (int i = 0; i < blockers.size(); i++) {
		Object *skill = blockers[i].get_validated_object();
		if (skill && _s_bool(skill, SC::H_BLOCKS_ACTIONS) && !_s_bool(skill, SC::H_ALLOWS_JUMP)) {
			return true;
		}
	}
	return false;
}

double HeroSkillLoadoutCore::move_speed_multiplier() {
	Node *loadout = _loadout();
	ERR_FAIL_NULL_V(loadout, 1.0);
	double scale = 1.0;
	const Array scalers = f_speed_scalers.read(loadout);
	for (int i = 0; i < scalers.size(); i++) {
		Object *skill = scalers[i].get_validated_object();
		if (skill && core->overrides(skill, SC::H_MOVE_SPEED_MULTIPLIER)) {
			scale *= (double)core->hook(skill, SC::H_MOVE_SPEED_MULTIPLIER);
		}
	}
	return scale;
}

Vector2 HeroSkillLoadoutCore::steer_movement(const Vector2 &p_input) {
	Node *loadout = _loadout();
	ERR_FAIL_NULL_V(loadout, p_input);
	Vector2 steered = p_input;
	const Array steerers = f_steerers.read(loadout);
	for (int i = 0; i < steerers.size(); i++) {
		Object *skill = steerers[i].get_validated_object();
		if (skill && core->overrides(skill, SC::H_STEER_MOVEMENT)) {
			steered = core->hook(skill, SC::H_STEER_MOVEMENT, steered);
		}
	}
	return steered;
}

bool HeroSkillLoadoutCore::drive_planar(double p_delta, const Vector2 &p_input) {
	Node *loadout = _loadout();
	ERR_FAIL_NULL_V(loadout, false);
	const Array drivers = f_planar_drivers.read(loadout);
	for (int i = 0; i < drivers.size(); i++) {
		Object *skill = drivers[i].get_validated_object();
		if (skill && core->overrides(skill, SC::H_DRIVE_PLANAR) && (bool)core->hook(skill, SC::H_DRIVE_PLANAR, p_delta, p_input)) {
			return true;
		}
	}
	return false;
}

Vector3 HeroSkillLoadoutCore::steer_ledge(const Vector3 &p_wish) {
	Node *loadout = _loadout();
	ERR_FAIL_NULL_V(loadout, p_wish);
	Vector3 steered = p_wish;
	const Array steerers = f_ledge_steerers.read(loadout);
	for (int i = 0; i < steerers.size(); i++) {
		Object *skill = steerers[i].get_validated_object();
		if (skill && core->overrides(skill, SC::H_STEER_LEDGE)) {
			steered = core->hook(skill, SC::H_STEER_LEDGE, steered);
		}
	}
	return steered;
}

bool HeroSkillLoadoutCore::claims_jump() {
	Node *loadout = _loadout();
	ERR_FAIL_NULL_V(loadout, false);
	const Array claimers = f_jump_claimers.read(loadout);
	for (int i = 0; i < claimers.size(); i++) {
		Object *skill = claimers[i].get_validated_object();
		if (skill && _s_bool(skill, SC::H_CLAIMS_JUMP)) {
			return true;
		}
	}
	return false;
}

bool HeroSkillLoadoutCore::claims_wheel() {
	Node *loadout = _loadout();
	ERR_FAIL_NULL_V(loadout, false);
	const Array claimers = f_wheel_claimers.read(loadout);
	for (int i = 0; i < claimers.size(); i++) {
		Object *skill = claimers[i].get_validated_object();
		if (skill && _s_bool(skill, SC::H_CLAIMS_WHEEL)) {
			return true;
		}
	}
	return false;
}

bool HeroSkillLoadoutCore::claims_interact() {
	Node *loadout = _loadout();
	ERR_FAIL_NULL_V(loadout, false);
	const Array claimers = f_interact_claimers.read(loadout);
	for (int i = 0; i < claimers.size(); i++) {
		Object *skill = claimers[i].get_validated_object();
		if (skill && _s_bool(skill, SC::H_CLAIMS_INTERACT)) {
			return true;
		}
	}
	return false;
}

bool HeroSkillLoadoutCore::holds_view() {
	Node *loadout = _loadout();
	ERR_FAIL_NULL_V(loadout, false);
	const Array holders = f_view_holders.read(loadout);
	for (int i = 0; i < holders.size(); i++) {
		Object *skill = holders[i].get_validated_object();
		if (skill && _s_bool(skill, SC::H_HOLDS_VIEW)) {
			return true;
		}
	}
	return false;
}

bool HeroSkillLoadoutCore::owns_wall_step() {
	Node *loadout = _loadout();
	ERR_FAIL_NULL_V(loadout, false);
	const Array owners = f_wall_owners.read(loadout);
	for (int i = 0; i < owners.size(); i++) {
		Object *skill = owners[i].get_validated_object();
		if (skill && _s_bool(skill, SC::H_OWNS_WALL_STEP)) {
			return true;
		}
	}
	return false;
}

Vector3 HeroSkillLoadoutCore::wall_ready_normal() {
	Node *loadout = _loadout();
	ERR_FAIL_NULL_V(loadout, Vector3());
	const Array owners = f_wall_owners.read(loadout);
	for (int i = 0; i < owners.size(); i++) {
		Object *skill = owners[i].get_validated_object();
		if (skill && _s_bool(skill, SC::H_OWNS_WALL_STEP)) {
			if (core->overrides(skill, SC::H_WALL_READY_NORMAL)) {
				return core->hook(skill, SC::H_WALL_READY_NORMAL);
			}
			return Vector3();
		}
	}
	return Vector3();
}

double HeroSkillLoadoutCore::attack_rate_multiplier() {
	Node *loadout = _loadout();
	ERR_FAIL_NULL_V(loadout, 1.0);
	double scale = 1.0;
	const Array scalers = f_attack_rate_scalers.read(loadout);
	for (int i = 0; i < scalers.size(); i++) {
		Object *skill = scalers[i].get_validated_object();
		if (skill && core->overrides(skill, SC::H_ATTACK_RATE_SCALE)) {
			scale *= (double)core->hook(skill, SC::H_ATTACK_RATE_SCALE);
		}
	}
	return scale;
}

// SkillLoadout.cooldown_rate_multiplier(): the skills' scales, the chrono COOLDOWN scale relative to
// the skill scale, then the statuses on the body.
double HeroSkillLoadoutCore::cooldown_rate_multiplier() {
	Node *loadout = _loadout();
	ERR_FAIL_NULL_V(loadout, 1.0);
	double scale = 1.0;
	const Array scalers = f_cooldown_rate_scalers.read(loadout);
	for (int i = 0; i < scalers.size(); i++) {
		Object *skill = scalers[i].get_validated_object();
		if (skill && core->overrides(skill, SC::H_COOLDOWN_RATE_SCALE)) {
			scale *= (double)core->hook(skill, SC::H_COOLDOWN_RATE_SCALE);
		}
	}

	Object *player = f_player.read_object(loadout);
	if (player) {
		scale *= _time_scale_relative(player, part_cooldown);
	}

	if (player) {
		Object *status = c_status_container.read_object(player);
		if (status) {
			scale *= (double)status_cooldown_rate.call(status);
		}
	}
	return scale;
}

bool HeroSkillLoadoutCore::other_locks(Object *p_first, Object *p_second) {
	Node *loadout = _loadout();
	ERR_FAIL_NULL_V(loadout, false);
	const Array locks = f_locks.read(loadout);
	for (int i = 0; i < locks.size(); i++) {
		Object *skill = locks[i].get_validated_object();
		if (!skill || skill == p_first || skill == p_second) {
			continue;
		}
		if (_s_bool(skill, SC::H_BLOCKS_ACTIONS) || _s_bool(skill, SC::H_BLOCKS_MOVEMENT)) {
			return true;
		}
	}
	return false;
}

bool HeroSkillLoadoutCore::disables(Object *p_skill) {
	Node *loadout = _loadout();
	ERR_FAIL_NULL_V(loadout, false);
	const Array disablers = f_disablers.read(loadout);
	for (int i = 0; i < disablers.size(); i++) {
		Object *other = disablers[i].get_validated_object();
		if (!other || other == p_skill || !core->overrides(other, SC::H_DISABLES_SKILL)) {
			continue;
		}
		if ((bool)core->hook(other, SC::H_DISABLES_SKILL, Variant(p_skill))) {
			return true;
		}
	}
	return false;
}

// SkillLoadout.is_primary_skill(): a primary fire skill of either gun. Innate skills never are.
bool HeroSkillLoadoutCore::is_primary_skill(Object *p_skill) {
	Node *loadout = _loadout();
	ERR_FAIL_NULL_V(loadout, false);
	if (!p_skill || (int64_t)core->field(p_skill, SC::F_INNATE_INDEX) >= 0) {
		return false;
	}
	if (p_skill == _skill_at(loadout, core->slot_primary)) {
		return true;
	}
	const Array primary_by_gun = f_primary_by_gun.read(loadout);
	return primary_by_gun.has(Variant(p_skill));
}

// Skill.can_start() of the base class, for p_skill and its own player.
bool HeroSkillLoadoutCore::skill_can_start_base(Object *p_skill) {
	ERR_FAIL_NULL_V(p_skill, false);
	if ((int64_t)core->field(p_skill, SC::F_USES) <= 0) {
		return false;
	}
	if ((double)core->field(p_skill, SC::F_CAST_COOLDOWN_LEFT) > 0.0) {
		return false;
	}
	Object *player = core->field(p_skill, SC::F_PLAYER).get_validated_object();
	if (player && _is_max_ecstatic(player)) {
		return false;
	}
	if (_s_is_movement_kind(p_skill) && player && _call_bool(player, c_is_mobility_locked)) {
		return false;
	}
	if (_s_is_movement_kind(p_skill) && player && _call_bool(player, c_is_escape_locked)) {
		return false;
	}
	if (_s_ride_blocked(p_skill)) {
		return false;
	}
	if (_s_is_silenced(p_skill)) {
		return false;
	}
	return true;
}

void HeroSkillLoadoutCore::_bind_methods() {
	ClassDB::bind_method(D_METHOD("setup", "loadout", "skill_core", "classes"), &HeroSkillLoadoutCore::setup);
	ClassDB::bind_method(D_METHOD("get_skill_core"), &HeroSkillLoadoutCore::get_skill_core);
	ClassDB::bind_method(D_METHOD("physics_process", "delta"), &HeroSkillLoadoutCore::physics_process);
	ClassDB::bind_method(D_METHOD("tick_skills", "delta"), &HeroSkillLoadoutCore::tick_skills);
	ClassDB::bind_method(D_METHOD("declares", "skill", "method"), &HeroSkillLoadoutCore::declares);
	ClassDB::bind_method(D_METHOD("is_action_locked"), &HeroSkillLoadoutCore::is_action_locked);
	ClassDB::bind_method(D_METHOD("is_movement_locked"), &HeroSkillLoadoutCore::is_movement_locked);
	ClassDB::bind_method(D_METHOD("falls_while_locked"), &HeroSkillLoadoutCore::falls_while_locked);
	ClassDB::bind_method(D_METHOD("is_crouch_locked"), &HeroSkillLoadoutCore::is_crouch_locked);
	ClassDB::bind_method(D_METHOD("is_jump_locked"), &HeroSkillLoadoutCore::is_jump_locked);
	ClassDB::bind_method(D_METHOD("move_speed_multiplier"), &HeroSkillLoadoutCore::move_speed_multiplier);
	ClassDB::bind_method(D_METHOD("steer_movement", "input"), &HeroSkillLoadoutCore::steer_movement);
	ClassDB::bind_method(D_METHOD("drive_planar", "delta", "input"), &HeroSkillLoadoutCore::drive_planar);
	ClassDB::bind_method(D_METHOD("steer_ledge", "wish"), &HeroSkillLoadoutCore::steer_ledge);
	ClassDB::bind_method(D_METHOD("claims_jump"), &HeroSkillLoadoutCore::claims_jump);
	ClassDB::bind_method(D_METHOD("claims_wheel"), &HeroSkillLoadoutCore::claims_wheel);
	ClassDB::bind_method(D_METHOD("claims_interact"), &HeroSkillLoadoutCore::claims_interact);
	ClassDB::bind_method(D_METHOD("holds_view"), &HeroSkillLoadoutCore::holds_view);
	ClassDB::bind_method(D_METHOD("owns_wall_step"), &HeroSkillLoadoutCore::owns_wall_step);
	ClassDB::bind_method(D_METHOD("wall_ready_normal"), &HeroSkillLoadoutCore::wall_ready_normal);
	ClassDB::bind_method(D_METHOD("attack_rate_multiplier"), &HeroSkillLoadoutCore::attack_rate_multiplier);
	ClassDB::bind_method(D_METHOD("cooldown_rate_multiplier"), &HeroSkillLoadoutCore::cooldown_rate_multiplier);
	ClassDB::bind_method(D_METHOD("other_locks", "first", "second"), &HeroSkillLoadoutCore::other_locks);
	ClassDB::bind_method(D_METHOD("disables", "skill"), &HeroSkillLoadoutCore::disables);
	ClassDB::bind_method(D_METHOD("is_primary_skill", "skill"), &HeroSkillLoadoutCore::is_primary_skill);
	ClassDB::bind_method(D_METHOD("skill_can_start_base", "skill"), &HeroSkillLoadoutCore::skill_can_start_base);
	ClassDB::bind_method(D_METHOD("set_verify", "verify"), &HeroSkillLoadoutCore::set_verify);
	ClassDB::bind_method(D_METHOD("get_verify"), &HeroSkillLoadoutCore::get_verify);
	ClassDB::bind_method(D_METHOD("get_verify_mismatches"), &HeroSkillLoadoutCore::get_verify_mismatches);
}
