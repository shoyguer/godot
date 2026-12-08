/**************************************************************************/
/*  hero_anim_sync_core.h                                                 */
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

class CharacterBody3D;

// Native core of the per frame drawing of the game's Character body (Character._process, see
// hero_shooter/PLANO_CHARACTER.md section 3 point 4): the arms over a fall, the flight lean, the frozen
// facing, the slide hips and loudness, the walk or jog gait and its step pace, and the aim visuals of
// remote bodies and bots. One per body, made by the Character.
//
// It reads the live script variables (HeroField) and writes the AnimationTree where and when the
// scripts write it. The hero methods it runs (Hero.set_step_pace, set_slide_heading, sync_upper_overlay,
// sync_shoot_anim...) run natively only while the hero's script keeps the shared Hero version; a hero
// that defines one again, such as a hero with its own shoot overlay, is called through the Object
// (HeroOverride). The same holds for the Character methods, so a subclass override keeps deciding.
class HeroAnimSyncCore : public RefCounted {
	GDCLASS(HeroAnimSyncCore, RefCounted);

	ObjectID character_id;
	Ref<Script> character_script;
	Ref<Script> hero_script;
	Ref<Script> status_script;
	Ref<Script> match_finale;
	const GDScript *character_gd = nullptr;
	const GDScript *hero_gd = nullptr;
	const GDScript *status_gd = nullptr;

	// Character constants.
	int64_t stance_stand = 0;
	int64_t stance_slow = 2;
	int64_t stance_slide = 3;
	double fall_arms_close_time = 0.25;
	double fall_arms_open_time = 0.9;
	double fall_arms_speed = 1.0;
	double jump_arms_spread = 0.4;
	double jump_arms_time = 0.15;
	double air_arms_max_step = 0.02;
	double air_arms_stiffness = 90.0;
	double air_arms_damping = 9.0;
	double fly_lean_max = 0.0;
	double fly_lean_rate = 4.5;
	double fly_lean_pivot = 1.2;
	double body_yaw_face = Math::PI;
	double aim_pitch_bias = 0.0;
	double aim_pitch_range = 1.0;
	double walk_gait_above = 0.8;
	double walk_gait_below = 0.7;
	double slide_sound_fade = 2.0;
	double ally_sort_period = 0.1;
	// Hero constants.
	double slide_hip_turn = 90.0;
	double slide_back_angle = 120.0;
	double slide_hip_rate = 10.0;
	double walk_step_share = 0.5;
	Vector2 step_pace_range = Vector2(0.35, 1.6);
	// ChronoController constants.
	int64_t part_animation = 2;
	double scale_floor = 0.05;

	// Character.
	HeroField f_anim{ "_anim" };
	HeroField f_body{ "body" };
	HeroField f_is_airborne{ "is_airborne" };
	HeroField f_is_flying{ "is_flying" };
	HeroField f_is_dead{ "is_dead" };
	HeroField f_is_dummy{ "is_dummy" };
	HeroField f_arm_spread{ "_arm_spread" };
	HeroField f_arm_goal{ "_arm_goal" };
	HeroField f_arm_swing{ "_arm_swing" };
	HeroField f_fly_lean{ "_fly_lean" };
	HeroField f_body_scale{ "_body_scale" };
	HeroField f_frozen_yaw{ "_frozen_yaw" };
	HeroField f_turn_frozen{ "_turn_frozen" };
	HeroField f_ledge_facing{ "_ledge_facing" };
	HeroField f_ledge_turned{ "_ledge_turned" };
	HeroField f_ledge_yaw{ "_ledge_yaw" };
	HeroField f_move_stance{ "move_stance" };
	HeroField f_walk_gait{ "_walk_gait" };
	HeroField f_speed_scale{ "speed_scale" };
	HeroField f_status_container{ "status_container" };
	HeroField f_body_core{ "_body_core" };
	HeroField f_chrono{ "_chrono" };
	HeroField f_chrono_scale{ "_scale" };
	HeroField f_lying{ "_lying" };
	HeroField f_ally_sort_left{ "_ally_sort_left" };
	HeroField f_spawn_guarded{ "spawn_guarded" };
	HeroField f_marionette{ "marionette" };
	HeroField f_pose_snaps{ "_pose_snaps" };
	HeroField f_aim_pitch{ "aim_pitch" };
	// Hero, its data and the status container.
	HeroField f_data{ "data" };
	HeroField f_data_move_speed{ "move_speed" };
	HeroField f_anim_tree{ "anim_tree" };
	HeroField f_step_share{ "_step_share" };
	HeroField f_step_stance{ "_step_stance" };
	HeroField f_slide_yaw{ "_slide_yaw" };
	HeroField f_slide_hold{ "_slide_hold" };
	HeroField f_sliding{ "_sliding" };
	HeroField f_uses_weapon_aim{ "uses_weapon_aim" };
	HeroField f_shoot_anim_blend{ "shoot_anim_blend" };
	HeroField f_frozen{ "_frozen" };
	HeroField f_stunned{ "_stunned" };

	// Character methods run natively.
	HeroOverride o_tick_air_pose{ "_tick_air_pose" };
	HeroOverride o_tick_air_arms{ "_tick_air_arms" };
	HeroOverride o_tick_fly_lean{ "_tick_fly_lean" };
	HeroOverride o_tick_frozen_turn{ "_tick_frozen_turn" };
	HeroOverride o_tick_slide_sound{ "_tick_slide_sound" };
	HeroOverride o_tick_gait{ "_tick_gait" };
	HeroOverride o_update_aim_visuals{ "_update_aim_visuals" };
	HeroOverride o_is_held_still{ "is_held_still" };
	HeroOverride o_is_frozen{ "is_frozen" };
	HeroOverride o_is_stunned{ "is_stunned" };
	HeroOverride o_is_sliding{ "is_sliding" };
	HeroOverride o_speed_share{ "speed_share" };
	HeroOverride o_sync_shoot_arms{ "_sync_shoot_arms" };
	HeroOverride o_set_anim_aim_pitch{ "set_anim_aim_pitch" };
	HeroOverride o_is_local{ "_is_local" };
	HeroOverride o_has_multiplayer_peer{ "_has_multiplayer_peer" };
	HeroOverride o_tick_spawn_guard_blink{ "_tick_spawn_guard_blink" };
	HeroOverride o_moved_here{ "_moved_here" };
	HeroOverride o_apply_replicated_pose{ "_apply_replicated_pose" };
	// Hero methods.
	HeroOverride o_set_slide_heading{ "set_slide_heading" };
	HeroOverride o_hold_torso_for_slide{ "_hold_torso_for_slide" };
	HeroOverride o_hero_is_sliding{ "is_sliding" };
	HeroOverride o_set_step_pace{ "set_step_pace" };
	HeroOverride o_sync_upper_overlay{ "sync_upper_overlay" };
	HeroOverride o_wants_weapon_aim{ "wants_weapon_aim" };
	HeroOverride o_sync_shoot_anim{ "sync_shoot_anim" };
	// StatusContainer methods.
	HeroOverride o_sc_is_frozen{ "is_frozen" };
	HeroOverride o_sc_is_stunned{ "is_stunned" };

	CharacterBody3D *_character() const;
	void _air_arms(CharacterBody3D *p_character, double p_delta);
	void _fly_lean(CharacterBody3D *p_character, double p_delta);
	void _frozen_turn(CharacterBody3D *p_character);
	void _slide_sound(CharacterBody3D *p_character, double p_delta);
	void _gait(CharacterBody3D *p_character);
	void _aim_visuals(CharacterBody3D *p_character);
	bool _is_frozen(CharacterBody3D *p_character);
	bool _is_stunned(CharacterBody3D *p_character);
	bool _is_held_still(CharacterBody3D *p_character);
	bool _is_sliding(CharacterBody3D *p_character);
	double _speed_share(CharacterBody3D *p_character);
	double _upright_move_speed(CharacterBody3D *p_character);
	bool _has_multiplayer_peer(CharacterBody3D *p_character);
	bool _is_local(CharacterBody3D *p_character);
	void _set_slide_heading(Object *p_hero, double p_heading, bool p_sliding, double p_delta);
	void _hold_torso_for_slide(Object *p_hero, double p_delta);
	void _set_step_pace(Object *p_hero, int64_t p_stance, double p_share);
	void _sync_upper_overlay(Object *p_hero);
	void _sync_shoot_arms(CharacterBody3D *p_character);
	void _sync_shoot_anim(Object *p_hero);
	void _set_anim_aim_pitch(CharacterBody3D *p_character, double p_pitch);

protected:
	static void _bind_methods();

public:
	// Takes the Character and a dictionary of the scripts the frame asks: "Character", "Hero",
	// "StatusContainer" and "MatchFinale". Constants come from the scripts themselves.
	void setup(Object *p_character, const Dictionary &p_classes);

	// Character._process(delta) up to the local player's view: true when the frame is done, false
	// when the local player's look and aim still run (the script's part after `if not _is_local()`).
	bool process_frame(double p_delta);
	// The Character methods of the frame, each as the script runs it.
	void tick_air_arms(double p_delta);
	void tick_fly_lean(double p_delta);
	void tick_frozen_turn();
	void tick_slide_sound(double p_delta);
	void tick_gait();
	void update_aim_visuals();
};
