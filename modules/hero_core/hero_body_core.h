/**************************************************************************/
/*  hero_body_core.h                                                      */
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

#include "core/math/vector2.h"
#include "core/math/vector3.h"
#include "core/object/ref_counted.h"
#include "core/object/script_language.h"

class CharacterBody3D;

// Native core of the game's Character body (entities/hero/shared/character.gd), see
// hero_shooter/PLANO_CHARACTER.md. It answers the body's per-tick questions that today take many small
// GDScript calls, reading the live variables of the body and its parts (HeroField), so nothing is copied
// and nothing can go stale. Where a skill or an effect has to decide, it calls the same GDScript method
// in the same order as the script does; with none present, the answer stays native.
//
// First answer: Character.upright_move_speed, the walk speed chain: hero base speed, speed scale, the
// skills that scale speed (SkillLoadout._speed_scalers), the status multiplier, tar and blizzard drag
// (only called when such a node exists, keeping their per frame cache), snare, ecstasy and the chrono
// MOVE scale, multiplied in the script's order with the script's float/double steps.
// Second answer: Character.health_fraction(), the living health share the AI and the skills read.
//
// walk_tick() runs one whole tick of the walk and idle move states (states/hero_move_walk.gd and
// hero_move_idle.gd): the move input (HeroMoveComponent.get_movement_direction), the vertical step
// (HeroState.apply_vertical: roots, launches, movement locks, coyote time, jumps, gravity, floor snap),
// the stance (Character.update_stance with HeroMoveComponent.wanted_stance and the whole HeroSlide), the
// planar velocity (HeroState.handle_player_velocity: slide drive, skill drive, HeroMotion.walk), then
// slide_with_shove() and the leg blend. Hero and skill scripts still decide where they decide today:
// Hero.can_crouch/allows_slide/slide_style/slide_height_scale, the SkillLoadout queries while their skill
// lists hold a skill, the siren walk and lure while the siren works on the body, a jump press, and the
// whole input read of a body with no HeroInput pad (the local player).
class HeroBodyCore : public RefCounted {
	GDCLASS(HeroBodyCore, RefCounted);

	// Constants of HeroSlide (components/move_component/hero_slide.gd), read from its script in setup().
	struct SlideConstants {
		StringName ice_meta = "slide_ice";
		double min_start = 0.9;
		double restart_delay = 1.0;
		double friction = 5.0;
		double brake = 8.0;
		double turn = 1.2;
		double slope_gain = 1.0;
		double slope_limit = 0.8;
		double slope_window = 0.12;
		double slope_skip = 2.0;
		double snap = 0.6;
		double end_speed = 0.5;
		double rise_speed = 0.05;
		double slope_min_speed = 1.0;
		double hug_speed = 20.0;
		double floor_up = 0.7;
		double momentum_margin = 0.5;
		double step_drop_min = 0.03;
		double leap_boost = 4.0;
		double leap_min_speed = 0.75;
		double leap_lift_scale = 0.85;
		double leap_keep = 0.5;
		double leap_reset = 1.0;
	};

	ObjectID character_id;
	Ref<Script> tar_exit;
	Ref<Script> blizzard;
	StringName tar_group;
	StringName blizzard_group;
	int part_move = 0;
	int part_air = 1;
	int stance_stand = 0;
	int stance_slow = 1;
	int stance_crouch = 2;
	int stance_slide = 3;
	double crouch_speed_scale = 0.5;
	double slow_walk_speed_scale = 0.5;
	double ground_snap_length = 0.2;
	double crouch_height_scale = 0.7;
	double stand_height = 1.8;
	double default_step_height = 0.5;
	int launch_idle = 0;
	int launch_rise = 1;
	int launch_fall = 2;
	double coyote_max_rise = 0.5;
	double momentum_max = 22.0;
	StringName crouch_action = "fly_down";
	StringName slow_walk_action = "slow_walk";
	SlideConstants slide;
	Ref<Script> character_script;
	StringName soaks_shove_meta;

	// Fields of the Character.
	HeroField f_body{ "body" };
	HeroField f_speed_scale{ "speed_scale" };
	HeroField f_skill_loadout{ "skill_loadout" };
	HeroField f_status_container{ "status_container" };
	HeroField f_snare_left{ "_snare_left" };
	HeroField f_snare_speed{ "_snare_speed" };
	HeroField f_ecstasy{ "_ecstasy" };
	HeroField f_chrono{ "_chrono" };
	HeroField f_health_component{ "health_component" };
	HeroField f_move_stance{ "move_stance" };
	HeroField f_lift_hang{ "_lift_hang" };
	HeroField f_move_component{ "move_component" };
	HeroField f_locomotion_blend{ "locomotion_blend" };
	HeroField f_shove_velocity{ "_shove_velocity" };
	HeroField f_yank_left{ "_yank_left" };
	HeroField f_leash_out{ "_leash_out" };
	HeroField f_floor_pull_left{ "_floor_pull_left" };
	HeroField f_floor_pull_speed{ "_floor_pull_speed" };
	HeroField f_steps{ "_steps" };
	HeroField f_is_dead{ "is_dead" };
	HeroField f_is_rooted{ "is_rooted" };
	HeroField f_is_dummy{ "is_dummy" };
	HeroField f_hero_input{ "hero_input" };
	HeroField f_motion_holds{ "motion_holds" };
	HeroField f_launch{ "_launch" };
	HeroField f_siren{ "_siren" };
	HeroField f_motion{ "_motion" };
	HeroField f_slide{ "_slide" };
	HeroField f_is_airborne{ "is_airborne" };
	HeroField f_body_scale{ "_body_scale" };
	// Fields of its parts: StepMount, Hero, CharacterData, SkillLoadout, StatusContainer,
	// ChronoController, LaunchController, SirenController, EcstasyController, HeroInput,
	// HeroMoveComponent, HeroMotion and HealthComponent.
	HeroField f_step_core{ "_core" };
	HeroField f_step_mounting{ "_mounting" };
	HeroField f_data{ "data" };
	HeroField f_move_speed{ "move_speed" };
	HeroField f_data_is_flyer{ "is_flyer" };
	HeroField f_data_jump_force{ "jump_force" };
	HeroField f_data_acceleration{ "move_acceleration" };
	HeroField f_data_friction{ "move_friction" };
	HeroField f_data_air_control{ "air_control" };
	HeroField f_data_step_height{ "step_height" };
	HeroField f_speed_scalers{ "_speed_scalers" };
	HeroField f_movement_blockers{ "_movement_blockers" };
	HeroField f_steerers{ "_steerers" };
	HeroField f_planar_drivers{ "_planar_drivers" };
	HeroField f_action_blockers{ "_action_blockers" };
	HeroField f_loadout_player{ "player" };
	HeroField f_move_speed_mult{ "_move_speed_mult" };
	HeroField f_jump_mult{ "_jump_mult" };
	HeroField f_stunned{ "_stunned" };
	HeroField f_scale{ "_scale" };
	HeroField f_exiled{ "exiled" };
	HeroField f_launch_phase{ "_phase" };
	HeroField f_siren_enchanted{ "_enchanted" };
	HeroField f_siren_build{ "_build" };
	HeroField f_ecstasy_max{ "_max" };
	HeroField f_pad_move{ "move" };
	HeroField f_pad_held{ "_held" };
	HeroField f_mc_player{ "player" };
	HeroField f_pad_crouch{ "_pad_crouch" };
	HeroField f_buffer_left{ "_buffer_left" };
	HeroField f_coyote_left{ "_coyote_left" };
	HeroField f_player{ "_player" };
	HeroField f_hero_health{ "health" };
	HeroField f_hero_regen{ "regenerative_health" };
	// Fields of HeroSlide and of its SlideStyle.
	HeroField f_sl_style{ "_style" };
	HeroField f_sl_supported{ "_supported" };
	HeroField f_sl_active{ "_active" };
	HeroField f_sl_auto{ "_auto" };
	HeroField f_sl_crouch_held{ "_crouch_held" };
	HeroField f_sl_was_supported{ "_was_supported" };
	HeroField f_sl_fresh{ "_fresh" };
	HeroField f_sl_slope{ "_slope" };
	HeroField f_sl_drop{ "_drop" };
	HeroField f_sl_run{ "_run" };
	HeroField f_sl_speed{ "_speed" };
	HeroField f_sl_heading{ "_heading" };
	HeroField f_sl_last_spot{ "_last_spot" };
	HeroField f_sl_rest_left{ "_rest_left" };
	HeroField f_sl_leap_share{ "_leap_share" };
	HeroField f_sl_floor_time{ "_floor_time" };
	HeroField f_style_natural{ "natural" };
	HeroField f_style_slopes{ "slides_on_slopes" };
	HeroField f_style_slope_start{ "slope_start" };
	HeroField f_style_friction{ "friction_scale" };
	HeroField f_style_turn{ "turn_scale" };
	HeroField f_style_ice{ "ice_friction_scale" };

	// Per physics frame first answers of TarExit.ground_slow() and Blizzard.edge_drag() for this body,
	// as the scripts cache them.
	uint64_t tar_frame = UINT64_MAX;
	double tar_value = 1.0;
	uint64_t drag_frame = UINT64_MAX;
	double drag_value = 1.0;

	CharacterBody3D *_character() const;
	double _ground_slow(CharacterBody3D *p_body);
	double _edge_drag(CharacterBody3D *p_body);
	double _time_scale(CharacterBody3D *p_character, int p_part);
	bool _is_character(const Object *p_object) const;

	// Speed chain and body values (hero_body_core.cpp).
	double _upright_move_speed(CharacterBody3D *p_character);
	double _move_speed(CharacterBody3D *p_character);
	Object *_data(CharacterBody3D *p_character);
	bool _is_flyer(CharacterBody3D *p_character);
	double _jump_velocity(CharacterBody3D *p_character);
	double _move_acceleration(CharacterBody3D *p_character);
	double _move_friction(CharacterBody3D *p_character);
	double _air_control(CharacterBody3D *p_character);
	double _step_height(CharacterBody3D *p_character);
	Object *_character_underfoot(CharacterBody3D *p_character);
	void _apply_gravity(CharacterBody3D *p_character, double p_delta);
	void _update_locomotion_anim(CharacterBody3D *p_character, double p_delta, const Vector2 &p_move_input);

	// Locks and skill queries (hero_body_core.cpp).
	bool _launch_locked(CharacterBody3D *p_character);
	bool _launch_in_air(CharacterBody3D *p_character);
	bool _exiled(CharacterBody3D *p_character);
	bool _stunned(CharacterBody3D *p_character);
	bool _max_ecstatic(CharacterBody3D *p_character);
	bool _blocks_gameplay_input(CharacterBody3D *p_character);
	bool _pause_holds_idle(CharacterBody3D *p_character);
	bool _list_empty(Object *p_loadout, HeroField &p_list);
	bool _movement_locked(CharacterBody3D *p_character);
	bool _crouch_locked(CharacterBody3D *p_character);
	Vector2 _steer_movement(CharacterBody3D *p_character, const Vector2 &p_input);
	bool _drive_planar(CharacterBody3D *p_character, double p_delta, const Vector2 &p_input);

	// Shove and step (hero_body_core.cpp).
	bool _push_off_character(CharacterBody3D *p_character);
	void _apply_floor_pull(CharacterBody3D *p_character);
	bool _is_mounting_step(CharacterBody3D *p_character);
	void _cancel_step(CharacterBody3D *p_character);
	bool _try_step(CharacterBody3D *p_character, double p_delta);
	void _clip_shove(CharacterBody3D *p_character, bool p_stepping);
	void _slide_with_shove(CharacterBody3D *p_character);

	// The walk tick (hero_body_walk.cpp).
	Object *_motion(CharacterBody3D *p_character);
	bool _supported(CharacterBody3D *p_character);
	bool _supported_by_floor(CharacterBody3D *p_character);
	bool _in_coyote(CharacterBody3D *p_character);
	void _set_airborne(CharacterBody3D *p_character, bool p_airborne);
	void _set_stance(CharacterBody3D *p_character, int p_stance);
	Vector2 _movement_direction(CharacterBody3D *p_character, Object *p_move_component);
	int _wanted_stance(CharacterBody3D *p_character, Object *p_move_component);
	bool _wants_jump(CharacterBody3D *p_character);
	void _jump(CharacterBody3D *p_character);
	void _fall_in_place(CharacterBody3D *p_character, double p_delta);
	void _apply_vertical(CharacterBody3D *p_character, double p_delta);
	double _stance_height_share(CharacterBody3D *p_character);
	bool _room_for(CharacterBody3D *p_character, double p_share);
	void _update_stance(CharacterBody3D *p_character);
	void _handle_velocity(CharacterBody3D *p_character, double p_delta, const Vector2 &p_raw_input);
	void _walk(CharacterBody3D *p_character, double p_delta, const Vector2 &p_raw_input);
	Vector2 _walk_prepare(CharacterBody3D *p_character, double p_delta, bool p_idle, int &r_stance);

	// HeroSlide (hero_body_slide.cpp).
	void _read_slide_constants(const Ref<Script> &p_slide_script);
	Object *_slide_driver(CharacterBody3D *p_character);
	bool _slide_active(CharacterBody3D *p_character);
	Variant _slide_style(CharacterBody3D *p_character);
	bool _slide_update(CharacterBody3D *p_character, Object *p_slide, int p_wanted);
	bool _slide_step(CharacterBody3D *p_character, Object *p_slide, Object *p_style, bool p_supported, int p_wanted);
	void _slide_tick_timers(CharacterBody3D *p_character, Object *p_slide, bool p_supported);
	void _slide_stop(CharacterBody3D *p_character, Object *p_slide);
	void _slide_leap(CharacterBody3D *p_character);
	void _slide_drive(CharacterBody3D *p_character, Object *p_slide, double p_delta, const Vector2 &p_raw_input);
	bool _slide_starts(CharacterBody3D *p_character, Object *p_slide, Object *p_style, int p_wanted);
	bool _slide_keeps(CharacterBody3D *p_character, Object *p_slide, Object *p_style, int p_wanted);
	double _slide_start_speed(CharacterBody3D *p_character, Object *p_style);
	double _slide_end_speed(CharacterBody3D *p_character, Object *p_style);
	void _slide_start(CharacterBody3D *p_character, Object *p_slide);
	void _slide_measure(CharacterBody3D *p_character, Object *p_slide, double p_delta);
	bool _slide_hug_floor(CharacterBody3D *p_character, bool p_supported, double p_delta, double p_min_drop);
	bool _slide_on_ice(CharacterBody3D *p_character);

protected:
	static void _bind_methods();

public:
	// Takes the Character and the classes and constants the body asks, see character.gd _ready():
	// "TarExit", "Blizzard", "Character", "HeroSlide" (scripts), "tar_group", "blizzard_group", the
	// chrono parts, the stances, the launch phases and the Character, StepMount, HeroMotion and
	// HeroMoveComponent constants the walk uses.
	void setup(Object *p_character, const Dictionary &p_classes);

	// Character.upright_move_speed.
	double upright_move_speed();
	// Character.health_fraction(): _simulates_body() and the replicated ratio stay the script's; the
	// living health ratio of HealthComponent reads the pools natively.
	double health_fraction();
	// Character.move_speed (and current_move_speed): the upright speed under crouch and slow walk.
	double move_speed();
	// Character._character_underfoot(): the character the body stands on, or null on world ground.
	Object *character_underfoot();
	bool is_standing_on_character();
	// Character.apply_gravity().
	void apply_gravity(double p_delta);
	// Character.update_locomotion_anim(); the move input is Vector2.INF to read it again.
	void update_locomotion_anim(double p_delta, const Vector2 &p_move_input);
	// Character.slide_with_shove(): push off a character underfoot, yank, leash, shove, floor pull, the
	// step onto a lip, move_and_slide() and the clip of the shove against walls.
	void slide_with_shove();

	// One physics_process() of the walk state (p_idle false) or of the idle state (p_idle true) of
	// HeroState: input, vertical, stance, planar velocity, slide_with_shove() and the leg blend, with
	// every side effect in the script's order. True when the state hands over: the walk to idle, or
	// idle to the walk.
	bool walk_tick(double p_delta, bool p_idle);
	// The part of walk_tick() before slide_with_shove(): input, vertical, stance and planar velocity.
	// Returns the move input. For the equivalence check, which runs it beside the GDScript from the
	// same state.
	Vector2 walk_prepare(double p_delta, bool p_idle);
	// HeroMoveComponent.get_movement_direction() of the body.
	Vector2 movement_direction();
};
