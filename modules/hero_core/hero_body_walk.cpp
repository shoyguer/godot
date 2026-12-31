/**************************************************************************/
/*  hero_body_walk.cpp                                                    */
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

// The walk tick of HeroBodyCore: HeroMoveComponent input, HeroState.apply_vertical(),
// Character.update_stance() and HeroState.handle_player_velocity(), then slide_with_shove() and the leg
// blend, as states/hero_move_walk.gd and hero_move_idle.gd run them. Every branch keeps the script's
// order of reads, calls and writes; a setter runs through Object::set only when the value changes, as
// each setter guards itself.

#include "hero_body_core.h"

#include "hero_motion_core.h"

#include "core/variant/variant_utility.h"
#include "scene/3d/physics/character_body_3d.h"

using VU = VariantUtilityFunctions;

// Character.motion: HeroMotion of the body, made by the getter on first use.
Object *HeroBodyCore::_motion(CharacterBody3D *p_character) {
	Object *motion = f_motion.read_object(p_character);
	if (!motion) {
		motion = p_character->get(SNAME("motion")).get_validated_object();
	}
	return motion;
}

// HeroMotion.supported(): world ground holds the body, a rise onto a stair step included. Another
// character's head is no floor.
bool HeroBodyCore::_supported(CharacterBody3D *p_character) {
	const bool grounded = p_character->is_on_floor() || _is_mounting_step(p_character);
	return grounded && !_character_underfoot(p_character);
}

// HeroState._supported_by_floor(): is_on_floor() and not is_standing_on_character().
bool HeroBodyCore::_supported_by_floor(CharacterBody3D *p_character) {
	return p_character->is_on_floor() && !_character_underfoot(p_character);
}

// HeroMotion.in_coyote().
bool HeroBodyCore::_in_coyote(CharacterBody3D *p_character) {
	if (_supported(p_character)) {
		return false;
	}
	Object *motion = _motion(p_character);
	ERR_FAIL_NULL_V(motion, false);
	if ((double)f_coyote_left.read(motion) <= 0.0) {
		return false;
	}
	return (double)p_character->get_velocity().y <= coyote_max_rise;
}

// Character.set_anim_airborne(): the is_airborne setter, which returns at once on the same value.
void HeroBodyCore::_set_airborne(CharacterBody3D *p_character, bool p_airborne) {
	if ((bool)f_is_airborne.read(p_character) != p_airborne) {
		p_character->set(SNAME("is_airborne"), p_airborne);
	}
}

// `move_stance = stance`: the setter returns at once on the same value.
void HeroBodyCore::_set_stance(CharacterBody3D *p_character, int p_stance) {
	if ((int)f_move_stance.read(p_character) != p_stance) {
		p_character->set(SNAME("move_stance"), p_stance);
	}
}

// HeroMoveComponent.get_movement_direction(). A body steered by a HeroInput pad (a bot) reads it here;
// any other body, such as the local player on the real devices, asks the script.
Vector2 HeroBodyCore::_movement_direction(CharacterBody3D *p_character, Object *p_move_component) {
	ERR_FAIL_NULL_V(p_move_component, Vector2());
	Object *pad = f_hero_input.read_object(p_character);
	if (!pad || f_mc_player.read_object(p_move_component) != p_character) {
		return p_move_component->call(SNAME("get_movement_direction"));
	}

	if (_blocks_gameplay_input(p_character) || (bool)f_is_rooted.read(p_character) || _launch_locked(p_character)) {
		return Vector2();
	}

	// A stunned body still slides from a knockback, but takes no walk input.
	if (_stunned(p_character)) {
		return Vector2();
	}

	// forced_walk_input(): _siren.walk_input(), zero unless the siren holds the body enchanted.
	Object *siren = f_siren.read_object(p_character);
	if (siren && (bool)f_siren_enchanted.read(siren)) {
		const Vector2 forced = siren->call(SNAME("walk_input"));
		if (forced != Vector2()) {
			return forced;
		}
	}

	if (_max_ecstatic(p_character)) {
		return Vector2();
	}

	// HeroInput.movement(): the pad's move, at most 1 long. A pad never leans light, so _tilt_slow()
	// is false and the slow walk keeps the input as is.
	Vector2 input = ((Vector2)f_pad_move.read(pad)).limit_length(1.0);
	input = _steer_movement(p_character, input);

	// lure_input(input): _siren.lure_input(input), the input as is unless the lure builds
	// (SirenController.is_lured(): _build > 0 and not _enchanted).
	if (siren && (double)f_siren_build.read(siren) > 0.0 && !(bool)f_siren_enchanted.read(siren)) {
		input = siren->call(SNAME("lure_input"), input);
	}
	return input;
}

Vector2 HeroBodyCore::movement_direction() {
	CharacterBody3D *character = _character();
	ERR_FAIL_NULL_V(character, Vector2());
	return _movement_direction(character, f_move_component.read_object(character));
}

// HeroMoveComponent.wanted_stance(), for a body with a HeroInput pad as above; any other body asks the
// script.
int HeroBodyCore::_wanted_stance(CharacterBody3D *p_character, Object *p_move_component) {
	Object *pad = f_hero_input.read_object(p_character);
	if (!pad || f_mc_player.read_object(p_move_component) != p_character) {
		return p_move_component->call(SNAME("wanted_stance"));
	}

	// _crouch_locked() or _launched().
	if (_crouch_locked(p_character) || _launch_locked(p_character)) {
		return stance_stand;
	}

	if (_movement_locked(p_character)) {
		return stance_stand;
	}

	// _update_pad_crouch() returns at once with a pad, and with a pad _key_crouch() is the held crouch
	// key (HeroInput.is_held: _held.get(action, false)).
	const Dictionary held = f_pad_held.read(pad);
	if ((bool)f_pad_crouch.read(p_move_component) || (bool)held.get(crouch_action, false)) {
		return stance_crouch;
	}

	if ((bool)held.get(slow_walk_action, false)) {
		return stance_slow;
	}

	// _tilt_slow() is false with a pad.
	return stance_stand;
}

// HeroState.wants_jump(): move_component.wants_jump(). Without a waiting press
// (HeroMotion.jump_requested(): _buffer_left > 0) it is false before any lock is read; a waiting press
// asks the script, which reads the locks, the skills that claim the jump and clears the pad crouch.
bool HeroBodyCore::_wants_jump(CharacterBody3D *p_character) {
	Object *move_component = f_move_component.read_object(p_character);
	ERR_FAIL_NULL_V(move_component, false);
	Object *motion = _motion(p_character);
	if (motion && (double)f_buffer_left.read(motion) <= 0.0) {
		return false;
	}
	return move_component->call(SNAME("wants_jump"));
}

// HeroState._jump(): spends the press (HeroMotion.consume_jump), carries a slide on, and leaves the floor.
void HeroBodyCore::_jump(CharacterBody3D *p_character) {
	Object *motion = _motion(p_character);
	ERR_FAIL_NULL(motion);
	motion->set(f_buffer_left.get_name(), 0.0);
	motion->set(f_coyote_left.get_name(), 0.0);
	Vector3 velocity = p_character->get_velocity();
	velocity.y = (real_t)_jump_velocity(p_character);
	p_character->set_velocity(velocity);
	// Character.slide_leap(): a jump out of a fast slide leaps long and low.
	_slide_leap(p_character);
	p_character->set_floor_snap_length(0.0);
	_set_airborne(p_character, true);
}

// HeroState._fall_in_place().
void HeroBodyCore::_fall_in_place(CharacterBody3D *p_character, double p_delta) {
	if (!_supported_by_floor(p_character)) {
		p_character->set_floor_snap_length(0.0);
		_apply_gravity(p_character, p_delta);
		_set_airborne(p_character, true);
	} else {
		Vector3 velocity = p_character->get_velocity();
		velocity.y = 0.0;
		p_character->set_velocity(velocity);
		_set_airborne(p_character, false);
	}
}

// HeroState.apply_vertical().
void HeroBodyCore::_apply_vertical(CharacterBody3D *p_character, double p_delta) {
	if ((bool)f_is_rooted.read(p_character)) {
		_fall_in_place(p_character, p_delta);
		return;
	}

	if (_launch_locked(p_character)) {
		if (_launch_in_air(p_character)) {
			p_character->set_floor_snap_length(0.0);
			if (!_supported_by_floor(p_character)) {
				_apply_gravity(p_character, p_delta);
			}

			_set_airborne(p_character, true);
			return;
		}

		if (!_supported_by_floor(p_character)) {
			p_character->set_floor_snap_length(0.0);
			_apply_gravity(p_character, p_delta);
			_set_airborne(p_character, true);
		} else {
			Vector3 velocity = p_character->get_velocity();
			velocity.y = 0.0;
			p_character->set_velocity(velocity);
			p_character->set_floor_snap_length(ground_snap_length);
			_set_airborne(p_character, false);
		}

		return;
	}

	if (_movement_locked(p_character)) {
		// Asked only under a lock: every locking skill decides whether the body falls.
		Object *loadout = f_skill_loadout.read_object(p_character);
		if (loadout && (bool)loadout->call(SNAME("falls_while_locked"))) {
			_fall_in_place(p_character, p_delta);
		}

		return;
	}

	if (!_supported_by_floor(p_character)) {
		if (_character_underfoot(p_character)) {
			p_character->set_floor_snap_length(0.0);
			if (_wants_jump(p_character)) {
				_jump(p_character);
				return;
			}
		}

		// A jump right after walking off a ledge still leaves as from the ground.
		if (_in_coyote(p_character) && _wants_jump(p_character)) {
			_jump(p_character);
			return;
		}

		_apply_gravity(p_character, p_delta);
		_set_airborne(p_character, true);
	} else if (_wants_jump(p_character)) {
		_jump(p_character);
	} else {
		const double rise = p_character->get_velocity().y;
		if (rise > 0.05) {
			p_character->set_floor_snap_length(0.0);
			_set_airborne(p_character, true);
		} else {
			if (rise <= 0.0) {
				p_character->set_floor_snap_length(ground_snap_length);
			}

			_set_airborne(p_character, false);
		}
	}
}

// Character.stance_height_share().
double HeroBodyCore::_stance_height_share(CharacterBody3D *p_character) {
	const int stance = f_move_stance.read(p_character);
	if (stance == stance_slide) {
		Object *hero = f_body.read_object(p_character);
		if (hero) {
			return hero->call(SNAME("slide_height_scale"));
		}
	}

	// is_low().
	if (stance == stance_crouch || stance == stance_slide) {
		return crouch_height_scale;
	}

	return 1.0;
}

// Character._room_for(): a low body has room overhead to grow to p_share of the standing height.
bool HeroBodyCore::_room_for(CharacterBody3D *p_character, double p_share) {
	const double rise = stand_height * (double)f_body_scale.read(p_character) * (p_share - _stance_height_share(p_character));
	if (rise <= 0.0) {
		return true;
	}

	return !p_character->test_move(p_character->get_global_transform(), Vector3(0, 1, 0) * (real_t)rise);
}

// Character.update_stance().
void HeroBodyCore::_update_stance(CharacterBody3D *p_character) {
	int wanted = stance_stand;
	Object *move_component = f_move_component.read_object(p_character);
	if (move_component) {
		wanted = _wanted_stance(p_character, move_component);
	}

	// A crouch at a run slides first. See HeroSlide.
	Object *slide_object = _slide_driver(p_character);
	ERR_FAIL_NULL(slide_object);
	if (_slide_update(p_character, slide_object, wanted)) {
		_set_stance(p_character, stance_slide);
		return;
	}

	int goal = stance_stand;
	Object *hero = f_body.read_object(p_character);
	// In the air only the crouch holds, so a jump with the crouch held stays crouched.
	if (hero && (bool)hero->call(SNAME("can_crouch")) && (p_character->is_on_floor() || wanted == stance_crouch)) {
		goal = wanted;
	}

	// A body low under a ceiling stays low until there is room overhead.
	const bool crouches = hero && (bool)hero->call(SNAME("can_crouch"));
	const int stance = f_move_stance.read(p_character);
	const bool low = stance == stance_crouch || stance == stance_slide;
	if (low && goal != stance_crouch && crouches && !_room_for(p_character, 1.0)) {
		goal = stance_crouch;
	}

	const double goal_share = goal == stance_crouch ? crouch_height_scale : 1.0;
	if (stance == stance_slide && !_room_for(p_character, goal_share)) {
		goal = stance_slide;
	}

	_set_stance(p_character, goal);
}

// HeroMotion.walk(), with the reads of its native path (each a pure read) in the same order.
void HeroBodyCore::_walk(CharacterBody3D *p_character, double p_delta, const Vector2 &p_raw_input) {
	const Vector3 velocity = p_character->get_velocity();
	const Basis basis = p_character->get_global_basis();
	const bool grounded = _supported(p_character);
	const double speed = _move_speed(p_character);
	const double acceleration = _move_acceleration(p_character);
	const double friction = _move_friction(p_character);
	const double air_control = _air_control(p_character);
	const double time_scale = _time_scale(p_character, part_move);
	p_character->set_velocity(HeroMotionCore::walk_step(velocity, basis, p_raw_input, grounded, speed, acceleration, friction,
			air_control, time_scale, p_delta));
}

// HeroState.handle_player_velocity().
void HeroBodyCore::_handle_velocity(CharacterBody3D *p_character, double p_delta, const Vector2 &p_raw_input) {
	if ((bool)f_is_rooted.read(p_character) || (_launch_locked(p_character) && !_launch_in_air(p_character))) {
		Vector3 velocity = p_character->get_velocity();
		velocity.x = 0.0;
		velocity.z = 0.0;
		p_character->set_velocity(velocity);
		return;
	}

	if (_launch_in_air(p_character)) {
		return;
	}

	if (_movement_locked(p_character)) {
		return;
	}

	// A slide carries the body on its own speed, ahead of any crawl or walk.
	if (_slide_active(p_character)) {
		Object *slide_object = _slide_driver(p_character);
		ERR_FAIL_NULL(slide_object);
		_slide_drive(p_character, slide_object, p_delta, p_raw_input);
		return;
	}

	// A skill such as Thalassa's crawl moves the body on its own terms.
	if (_drive_planar(p_character, p_delta, p_raw_input)) {
		return;
	}

	// The pause menu stops the body at once, so the hero stands in idle.
	if (_pause_holds_idle(p_character)) {
		Vector3 velocity = p_character->get_velocity();
		velocity.x = 0.0;
		velocity.z = 0.0;
		p_character->set_velocity(velocity);
		return;
	}

	_walk(p_character, p_delta, p_raw_input);
}

// The walk and idle states up to slide_with_shove(). r_stance takes the stance before the vertical
// step, which the leg blend compares with the stance after.
Vector2 HeroBodyCore::_walk_prepare(CharacterBody3D *p_character, double p_delta, bool p_idle, int &r_stance) {
	// HeroState.get_movement_direction(): move_component.get_movement_direction().
	const Vector2 raw_input = _movement_direction(p_character, f_move_component.read_object(p_character));
	r_stance = f_move_stance.read(p_character);
	_apply_vertical(p_character, p_delta);
	_update_stance(p_character);
	// The idle state moves the body only while it moves or takes input.
	if (!p_idle || p_character->get_velocity() != Vector3() || raw_input != Vector2()) {
		_handle_velocity(p_character, p_delta, raw_input);
	}
	return raw_input;
}

Vector2 HeroBodyCore::walk_prepare(double p_delta, bool p_idle) {
	CharacterBody3D *character = _character();
	ERR_FAIL_NULL_V(character, Vector2());
	int stance = 0;
	return _walk_prepare(character, p_delta, p_idle, stance);
}

bool HeroBodyCore::walk_tick(double p_delta, bool p_idle) {
	CharacterBody3D *character = _character();
	ERR_FAIL_NULL_V(character, false);
	int stance = 0;
	const Vector2 raw_input = _walk_prepare(character, p_delta, p_idle, stance);
	_slide_with_shove(character);
	// The leg blend reuses the input read above. A stance change reshapes the input, so the blend
	// reads it again then.
	const bool same_stance = (int)f_move_stance.read(character) == stance;
	_update_locomotion_anim(character, p_delta, same_stance ? raw_input : Vector2(Math::INF, Math::INF));
	if (p_idle) {
		return raw_input != Vector2();
	}

	return raw_input == Vector2() && (double)character->get_velocity().length() < 0.1;
}
