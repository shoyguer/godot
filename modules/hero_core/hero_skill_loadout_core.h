/**************************************************************************/
/*  hero_skill_loadout_core.h                                             */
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

#include "hero_skill_core.h"

// Native core of the game's SkillLoadout (components/skill/skill_loadout.gd), one per loadout. It runs
// the per tick loop of the loadout (SkillLoadout.physics_process / _tick_skills): gun keys, the melee
// cut, locks, reload press, every slot skill's press, hold, release and tick, the innate skills, the
// put away gun and the HUD lend watch, reading the live variables of the loadout, its skills, the
// body and the body's pad (HeroField). A skill's GDScript runs only where its class overrides the
// base (its tick, its locks, ...), in the order the script runs them. The rare branches (a press, a
// reload, a melee cut, a gun swap) call the loadout's own GDScript methods, so they stay as written.
//
// It also answers the loadout queries other systems ask many times per tick (is_movement_locked,
// move_speed_multiplier, steer_movement, drive_planar, ...): only skills whose class declares the
// query are asked, so with none equipped the answer is native.
//
// Native callers (movement, AI) can take the core from the loadout's `_core` variable and call these
// C++ methods directly: Object::cast_to<HeroSkillLoadoutCore>(loadout->get("_core")).
class HeroSkillLoadoutCore : public RefCounted {
	GDCLASS(HeroSkillLoadoutCore, RefCounted);

	ObjectID loadout_id;
	Ref<HeroSkillCore> core;
	int part_skills = 7;
	int part_cooldown = 8;
	double scale_floor = 0.05;
	int launch_idle = 0;
	bool verify = false;
	int64_t verify_mismatches = 0;

	StringName changed_signal{ "changed" };
	StringName weapon_1{ "weapon_1" };
	StringName weapon_2{ "weapon_2" };
	StringName weapon_swap{ "weapon_swap" };
	StringName weapon_next{ "weapon_next" };
	StringName weapon_previous{ "weapon_previous" };
	StringName reload_action{ "reload" };

	HeroStaticCall tint_begin{ "begin" };
	HeroStaticCall tint_end{ "end" };

	// Variables of the loadout.
	HeroField f_player{ "player" };
	HeroField f_skills{ "skills" };
	HeroField f_innate{ "_innate" };
	HeroField f_gun{ "gun" };
	HeroField f_gun_count{ "_gun_count" };
	HeroField f_primary_by_gun{ "_primary_by_gun" };
	HeroField f_secondary_by_gun{ "_secondary_by_gun" };
	HeroField f_reload_tap_left{ "_reload_tap_left" };
	HeroField f_reload_restarts{ "_reload_restarts" };
	HeroField f_hud_lends{ "_hud_lends" };
	HeroField f_action_blockers{ "_action_blockers" };
	HeroField f_movement_blockers{ "_movement_blockers" };
	HeroField f_attack_blockers{ "_attack_blockers" };
	HeroField f_steerers{ "_steerers" };
	HeroField f_planar_drivers{ "_planar_drivers" };
	HeroField f_speed_scalers{ "_speed_scalers" };
	HeroField f_attack_rate_scalers{ "_attack_rate_scalers" };
	HeroField f_cooldown_rate_scalers{ "_cooldown_rate_scalers" };
	HeroField f_jump_claimers{ "_jump_claimers" };
	HeroField f_wheel_claimers{ "_wheel_claimers" };
	HeroField f_interact_claimers{ "_interact_claimers" };
	HeroField f_ledge_steerers{ "_ledge_steerers" };
	HeroField f_wall_owners{ "_wall_owners" };
	HeroField f_view_holders{ "_view_holders" };
	HeroField f_disablers{ "_disablers" };
	HeroField f_locks{ "_locks" };

	// Methods of the loadout: the rare branches run as written.
	HeroCall l_cut_for_melee{ "cut_for_melee" };
	HeroCall l_press_reload_sweet_spots{ "_press_reload_sweet_spots" };
	HeroCall l_interrupt_reloads{ "interrupt_reloads" };
	HeroCall l_restart_reloads{ "_restart_reloads" };
	HeroCall l_reload_pressed{ "_reload_pressed" };
	HeroCall l_try_reload{ "_try_reload" };
	HeroCall l_try_press{ "_try_press" };
	HeroCall l_watch_hud_lends{ "_watch_hud_lends" };
	HeroCall l_is_primary_skill{ "is_primary_skill" };

	// Variables of the body and its parts.
	HeroField c_hero_input{ "hero_input" };
	HeroField c_is_dead{ "is_dead" };
	HeroField c_is_dummy{ "is_dummy" };
	HeroField c_motion_holds{ "motion_holds" };
	HeroField c_skill_loadout{ "skill_loadout" };
	HeroField c_status_container{ "status_container" };
	HeroField c_launch{ "_launch" };
	HeroField c_chrono{ "_chrono" };
	HeroField c_ecstasy{ "_ecstasy" };
	HeroField c_siren{ "_siren" };
	HeroField c_ledge{ "_ledge" };
	HeroField c_yank_left{ "_yank_left" };
	HeroField c_ride_carrier_peer{ "ride_carrier_peer" };
	HeroField launch_phase{ "_phase" };
	HeroField chrono_exiled{ "exiled" };
	HeroField chrono_scale{ "_scale" };
	HeroField ecstasy_max{ "_max" };
	HeroField siren_enchanted{ "_enchanted" };

	// Methods of the body the loop asks as written.
	HeroCall c_is_held_still{ "is_held_still" };
	HeroCall c_is_silenced{ "is_silenced" };
	HeroCall c_is_mobility_locked{ "is_mobility_locked" };
	HeroCall c_is_escape_locked{ "is_escape_locked" };
	HeroCall c_is_ledge_climbing{ "is_ledge_climbing" };
	HeroCall c_blocks_gameplay_input{ "blocks_gameplay_input" };
	HeroCall c_is_multiplayer_authority{ "is_multiplayer_authority" };
	HeroCall c_equip_gun{ "equip_gun" };
	HeroCall status_cooldown_rate{ "cooldown_rate_multiplier" };
	// Methods of the body read natively above; called only by the verify mode.
	HeroCall v_is_launch_locked{ "is_launch_locked" };
	HeroCall v_is_exiled{ "is_exiled" };
	HeroCall v_is_max_ecstatic{ "is_max_ecstatic" };
	HeroCall v_is_yanked{ "is_yanked" };
	HeroCall v_is_shoulder_riding{ "is_shoulder_riding" };
	HeroCall v_time_scale_of{ "time_scale_of" };

	Node *_loadout() const;
	Object *_skill_at(Object *p_loadout, int p_slot);
	bool _verify_bool(bool p_native, Object *p_player, HeroCall &p_call);

	// Body predicates. The ones marked native read the variables their one line GDScript reads; the
	// others call the body's method.
	bool _is_launch_locked(Object *p_player); // native
	bool _is_exiled(Object *p_player); // native
	bool _is_max_ecstatic(Object *p_player); // native
	bool _is_yanked(Object *p_player); // native
	bool _is_shoulder_riding(Object *p_player); // native
	bool _is_ledge_climbing(Object *p_player); // native while the body has no ledge climb
	double _time_scale_of(Object *p_player, int p_part); // native
	double _time_scale_relative(Object *p_player, int p_part);
	bool _call_bool(Object *p_object, HeroCall &p_call) { return p_object && (bool)p_call.call(p_object); }

	// Skill answers: the base answer natively, the class's GDScript where it overrides the hook.
	bool _s_bool(Object *p_skill, HeroSkillCore::Hook p_hook);
	bool _s_is_held(Object *p_skill) { return core->field(p_skill, HeroSkillCore::F_IS_HELD); }
	int _s_slot(Object *p_skill) { return core->field(p_skill, HeroSkillCore::F_SLOT); }
	bool _s_is_movement_kind(Object *p_skill);
	bool _s_awaiting(Object *p_skill);
	bool _s_consumes_primary(Object *p_skill);
	bool _s_locks_on_ride(Object *p_skill);
	bool _s_ride_blocked(Object *p_skill);
	bool _s_is_silenced(Object *p_skill);
	void _s_interrupt(Object *p_skill) { core->hook(p_skill, HeroSkillCore::H_INTERRUPT); }
	void _s_release(Object *p_skill) { core->hook(p_skill, HeroSkillCore::H_RELEASE); }
	void _s_tick(Object *p_skill, double p_delta, bool p_native_base);
	void _s_tick_holstered(Object *p_skill, double p_delta, bool p_native_base);

	// Pieces of SkillLoadout._tick_skills(), in its order.
	void _tick_gun_select(Node *p_loadout, Object *p_player);
	bool _wheel_swap_pressed(Node *p_loadout, Object *p_player);
	bool _primary_is_consumed(Node *p_loadout);
	Object *_attack_holder(Node *p_loadout);
	bool _reload_pressed(Node *p_loadout, Object *p_player, bool p_captured, bool p_locked, double p_delta);
	bool _reload_broken(Object *p_player);
	bool _free_out_of_time(Object *p_skill, Object *p_player);
	bool _attack_held_back(Object *p_skill, Object *p_holder);
	bool _press_wanted(Object *p_skill, Object *p_player, bool p_captured);
	void _tick_toggle(Node *p_loadout, Object *p_skill, Object *p_player, bool p_captured);
	bool _can_start_hold(Node *p_loadout, Object *p_skill, Object *p_player, bool p_captured);
	bool _paired_hold_active(Node *p_loadout, Object *p_skill);
	bool _same_frame_dual_hold(Node *p_loadout, Object *p_skill, Object *p_player, bool p_captured);
	void _tick_innate(Node *p_loadout, Object *p_player, double p_delta, bool p_native_base);
	void _tick_holstered(Node *p_loadout, double p_delta, bool p_native_base);
	void _watch_hud_lends(Node *p_loadout);
	bool _is_action_locked(Node *p_loadout, Object *p_player);

protected:
	static void _bind_methods();

public:
	// Takes the loadout, the shared skill core (Skill._base_core) and the classes and constants the
	// loop asks: "EnemyTint" (script), "part_skills", "part_cooldown" (ChronoController.Part),
	// "scale_floor" (ChronoController.SCALE_FLOOR), "launch_idle" (LaunchController.Phase.IDLE).
	void setup(Object *p_loadout, const Ref<HeroSkillCore> &p_core, const Dictionary &p_classes);
	Ref<HeroSkillCore> get_skill_core() const { return core; }

	// SkillLoadout.physics_process(delta) and _tick_skills(delta).
	void physics_process(double p_delta);
	void tick_skills(double p_delta);

	// SkillLoadout._declaring(): true when a script below Skill declares p_method.
	bool declares(Object *p_skill, const StringName &p_method) { return core.is_valid() && core->declares(p_skill, p_method); }

	// The loadout queries, as the GDScript answers them.
	bool is_action_locked();
	bool is_movement_locked();
	bool falls_while_locked();
	bool is_crouch_locked();
	bool is_jump_locked();
	double move_speed_multiplier();
	Vector2 steer_movement(const Vector2 &p_input);
	bool drive_planar(double p_delta, const Vector2 &p_input);
	Vector3 steer_ledge(const Vector3 &p_wish);
	bool claims_jump();
	bool claims_wheel();
	bool claims_interact();
	bool holds_view();
	bool owns_wall_step();
	Vector3 wall_ready_normal();
	double attack_rate_multiplier();
	double cooldown_rate_multiplier();
	bool other_locks(Object *p_first, Object *p_second);
	bool disables(Object *p_skill);
	bool is_primary_skill(Object *p_skill);
	// Skill.can_start() of the base for p_skill (the core calls the class's own when it overrides it).
	bool skill_can_start_base(Object *p_skill);

	// Verify mode, for the equivalence check: every body predicate read natively also runs its
	// GDScript method, and a different answer counts as a mismatch.
	void set_verify(bool p_verify) { verify = p_verify; }
	bool get_verify() const { return verify; }
	int64_t get_verify_mismatches() const { return verify_mismatches; }
};
