/**************************************************************************/
/*  hero_vitals_core.h                                                    */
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

#include "hero_body_parts.h"

#include "core/object/ref_counted.h"

// Native core of the vitals of the game's Character body (entities/hero/shared/character.gd), see
// hero_shooter/PLANO_CHARACTER.md section 3 points 3 and 6. One per body, made by the Character.
//
// Ticks: HealthComponent.tick() (heal cut after a hit, overshield decay, out of combat regen) and
// StatusContainer.tick() with Character._tick_status() (status aging, seers, drip and damage pulse
// clocks). Reads the AI and the skills ask many times a frame: living_health_ratio(),
// remaining_hit_points(), is_critical(), is_ally_of(), combat_rids(), shot_exclude_rids_shared().
//
// Everything reads the live script variables (HeroField), so nothing is copied and no cache can go
// stale: shot_exclude_rids_shared() keeps the per physics frame cache the script keeps, in the script's
// own variables, so add_hurtbox()/remove_hurtbox() clear it as before. The rare parts (an overshield
// to decay, a status ending, a damage pulse, a drip, a regen heal) call the same script methods in the
// same order, and any script that defines one of the ported methods again is called through the
// Object (HeroOverride).
class HeroVitalsCore : public RefCounted {
	GDCLASS(HeroVitalsCore, RefCounted);

	ObjectID character_id;
	Ref<Script> character_script;
	Ref<Script> health_script;
	Ref<Script> status_script;
	Ref<Script> combat_tick_script;
	Ref<Script> practice_rules;
	const GDScript *character_gd = nullptr;
	const GDScript *health_gd = nullptr;
	const GDScript *status_gd = nullptr;
	const GDScript *combat_tick_gd = nullptr;
	double critical_health = 0.25;
	int64_t solo_team_base = 1000;
	int64_t team_a = 0;
	StringName players_group;
	// [group, script] pairs whose members add their shot RIDs for allies, in the script's order.
	Vector<StringName> exclude_groups;
	Vector<Ref<Script>> exclude_scripts;
	// HealthComponent constants.
	double white_regen_ratio = 0.04;
	double regen_health_ratio = 0.08;

	// Character.
	HeroField f_is_dead{ "is_dead" };
	HeroField f_invulnerable{ "invulnerable" };
	HeroField f_is_rooted{ "is_rooted" };
	HeroField f_team{ "team" };
	HeroField f_body{ "body" };
	HeroField f_marionette{ "marionette" };
	HeroField f_health_component{ "health_component" };
	HeroField f_status_container{ "status_container" };
	HeroField f_shot_exclude_frame{ "_shot_exclude_frame" };
	HeroField f_shot_exclude_cache{ "_shot_exclude_cache" };
	HeroField f_body_core{ "_body_core" };
	// Hero and parts.
	HeroField f_hero_health{ "health" };
	HeroField f_hero_regen{ "regenerative_health" };
	HeroField f_puppeteer_peer{ "puppeteer_peer" };
	// HealthComponent.
	HeroField f_hc_player{ "_player" };
	HeroField f_heal_reduce_left{ "_heal_reduce_left" };
	HeroField f_overshield{ "_overshield" };
	HeroField f_overshield_holds{ "_overshield_holds" };
	HeroField f_overshield_chunks{ "_overshield_chunks" };
	HeroField f_regen_delay_left{ "_regen_delay_left" };
	HeroField f_white_regen_delay_left{ "_white_regen_delay_left" };
	HeroField f_white_regen_frac{ "_white_regen_frac" };
	HeroField f_regen_frac{ "_regen_frac" };
	// StatusContainer, its CombatTick and its effects.
	HeroField f_sc_player{ "_player" };
	HeroField f_entries{ "_entries" };
	HeroField f_dot{ "_dot" };
	HeroField f_drip{ "_drip" };
	HeroField f_drip_left{ "_drip_left" };
	HeroField f_rooted{ "_rooted" };
	HeroField f_ct_left{ "_left" };
	HeroField f_ct_idle{ "_idle" };
	HeroField f_ct_interval{ "interval" };
	HeroField f_decays_by_stack{ "decays_by_stack" };
	HeroField f_ally_wash_damage{ "ally_wash_damage" };

	HeroHitVolumes hit_volumes;

	// Character methods run natively.
	HeroOverride o_is_puppeted{ "is_puppeted" };
	HeroOverride o_is_ally_of{ "is_ally_of" };
	HeroOverride o_has_washable_goo{ "has_washable_goo" };
	HeroOverride o_health_fraction{ "health_fraction" };
	HeroOverride o_living_health_ratio{ "living_health_ratio" };
	HeroOverride o_tick_status{ "_tick_status" };
	// HealthComponent methods.
	HeroOverride o_hc_is_authority{ "_is_authority" };
	HeroOverride o_hc_tick_heal_reduction{ "_tick_heal_reduction" };
	HeroOverride o_hc_tick_overshield{ "_tick_overshield" };
	HeroOverride o_hc_tick_regen{ "_tick_regen" };
	HeroOverride o_hc_sync_regen_value{ "_sync_regen_value" };
	HeroOverride o_hc_sync_overshield_value{ "_sync_overshield_value" };
	HeroOverride o_hc_living_health_ratio{ "living_health_ratio" };
	HeroOverride o_hc_remaining_hit_points{ "remaining_hit_points" };
	// StatusContainer methods.
	HeroOverride o_sc_tick{ "tick" };
	HeroOverride o_sc_shed_stack{ "_shed_stack" };
	HeroOverride o_sc_age_seers{ "_age_seers" };
	HeroOverride o_sc_drip_blood{ "_drip_blood" };
	HeroOverride o_sc_apply_dots{ "_apply_dots" };
	HeroOverride o_sc_can_apply_dot{ "_can_apply_dot" };
	HeroOverride o_sc_is_rooted{ "is_rooted" };
	HeroOverride o_sc_washable_id{ "washable_id" };
	// CombatTick methods.
	HeroOverride o_ct_reset{ "reset" };
	HeroOverride o_ct_consume{ "consume" };

	Object *_character() const;
	static void _write(Object *p_object, const StringName &p_name, const Variant &p_value, const Variant &p_now);
	Object *_pool_of(Object *p_player, HeroField &p_field);
	bool _is_authority(Object *p_health, Object *p_player);
	bool _is_puppeted(Object *p_player);
	void _tick_heal_reduction(Object *p_health, double p_delta);
	void _tick_overshield(Object *p_health, Object *p_player, double p_delta);
	void _tick_regen(Object *p_health, Object *p_player, double p_delta);
	void _sync_regen_value(Object *p_health, Object *p_player);
	bool _shed_stack(Object *p_status, Dictionary &p_entry);
	bool _age_seers(Object *p_status, Dictionary &p_entry, double p_delta);
	bool _can_apply_dot(Object *p_status);
	void _drip_blood(Object *p_status, double p_delta);
	void _apply_dots(Object *p_status, double p_delta);
	void _reset_dot(Object *p_dot);
	int64_t _consume_dot(Object *p_dot, double p_delta);
	bool _status_rooted(Object *p_status);
	bool _has_washable_goo(Object *p_character);
	bool _is_ally(Object *p_character, Object *p_other);
	bool _teams_allied(int64_t p_a, int64_t p_b) const;
	double _living_health_ratio(Object *p_health);

protected:
	static void _bind_methods();

public:
	// Takes the Character and a dictionary of the classes and values the vitals ask: "Character",
	// "HealthComponent", "StatusContainer", "CombatTick", "PracticeRules" (scripts), "solo_team_base"
	// (Deathmatch.TEAM_BASE), "team_a" (Steamworks.TEAM_A), "players_group" ("match_players"), and
	// "exclude_groups": an Array of [group, script] pairs as shot_exclude_rids_shared() walks them.
	void setup(Object *p_character, const Dictionary &p_classes);

	// HealthComponent.tick(delta) of p_health, the body's health component.
	void health_tick(Object *p_health, double p_delta);
	// StatusContainer.tick(delta) of p_status, the body's status container.
	void status_tick(Object *p_status, double p_delta);
	// Character._tick_status(delta).
	void tick_status(double p_delta);

	// Character.living_health_ratio() and HealthComponent.living_health_ratio().
	double living_health_ratio();
	double health_living_ratio(Object *p_health);
	// Character.remaining_hit_points() and HealthComponent.remaining_hit_points().
	int64_t remaining_hit_points();
	int64_t health_remaining_hit_points(Object *p_health);
	// Character.is_critical().
	bool is_critical();
	// Character.is_ally_of(other).
	bool is_ally_of(const Variant &p_other);
	// Character.combat_rids().
	TypedArray<RID> combat_rids();
	// Character.shot_exclude_rids_shared(): the frame's shared array.
	Variant shot_exclude_rids_shared();
};
