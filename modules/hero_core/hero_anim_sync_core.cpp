/**************************************************************************/
/*  hero_anim_sync_core.cpp                                               */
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

#include "hero_anim_sync_core.h"

#include "hero_body_core.h"

#include "core/object/class_db.h"
#include "core/variant/variant_utility.h"
#include "scene/3d/physics/character_body_3d.h"
#include "scene/animation/animation_blend_tree.h"
#include "scene/animation/animation_tree.h"
#include "scene/main/multiplayer_api.h"

// GDScript `float` values are doubles and vectors hold real_t; each vector-scalar product is its own
// step, as in the scripts, and the scalar helpers are the ones the GDScript utilities call.
using VU = VariantUtilityFunctions;

static double _const_of(const Ref<Script> &p_script, const StringName &p_name, double p_default) {
	if (p_script.is_null()) {
		return p_default;
	}
	bool valid = false;
	const Variant value = p_script->get(p_name, &valid);
	return valid ? (double)value : p_default;
}

void HeroAnimSyncCore::setup(Object *p_character, const Dictionary &p_classes) {
	CharacterBody3D *character = Object::cast_to<CharacterBody3D>(p_character);
	ERR_FAIL_NULL_MSG(character, "HeroAnimSyncCore needs the Character body.");
	character_id = character->get_instance_id();
	character_script = p_classes.get("Character", Variant());
	hero_script = p_classes.get("Hero", Variant());
	status_script = p_classes.get("StatusContainer", Variant());
	match_finale = p_classes.get("MatchFinale", Variant());
	part_animation = p_classes.get("part_animation", part_animation);
	scale_floor = p_classes.get("scale_floor", scale_floor);
	character_gd = hero_gdscript(character_script);
	hero_gd = hero_gdscript(hero_script);
	status_gd = hero_gdscript(status_script);

	const Ref<Script> &c = character_script;
	if (c.is_valid()) {
		bool valid = false;
		const Dictionary stance = c->get(SNAME("Stance"), &valid);
		stance_stand = stance.get("STAND", 0);
		stance_slow = stance.get("SLOW", 2);
		stance_slide = stance.get("SLIDE", 3);
	}
	fall_arms_close_time = _const_of(c, "FALL_ARMS_CLOSE_TIME", fall_arms_close_time);
	fall_arms_open_time = _const_of(c, "FALL_ARMS_OPEN_TIME", fall_arms_open_time);
	fall_arms_speed = _const_of(c, "FALL_ARMS_SPEED", fall_arms_speed);
	jump_arms_spread = _const_of(c, "JUMP_ARMS_SPREAD", jump_arms_spread);
	jump_arms_time = _const_of(c, "JUMP_ARMS_TIME", jump_arms_time);
	air_arms_max_step = _const_of(c, "AIR_ARMS_MAX_STEP", air_arms_max_step);
	air_arms_stiffness = _const_of(c, "AIR_ARMS_STIFFNESS", air_arms_stiffness);
	air_arms_damping = _const_of(c, "AIR_ARMS_DAMPING", air_arms_damping);
	fly_lean_max = _const_of(c, "FLY_LEAN_MAX", fly_lean_max);
	fly_lean_rate = _const_of(c, "FLY_LEAN_RATE", fly_lean_rate);
	fly_lean_pivot = _const_of(c, "FLY_LEAN_PIVOT", fly_lean_pivot);
	body_yaw_face = _const_of(c, "BODY_YAW_FACE", body_yaw_face);
	aim_pitch_bias = _const_of(c, "AIM_PITCH_BIAS", aim_pitch_bias);
	aim_pitch_range = _const_of(c, "AIM_PITCH_RANGE", aim_pitch_range);
	walk_gait_above = _const_of(c, "WALK_GAIT_ABOVE", walk_gait_above);
	walk_gait_below = _const_of(c, "WALK_GAIT_BELOW", walk_gait_below);
	slide_sound_fade = _const_of(c, "SLIDE_SOUND_FADE", slide_sound_fade);
	ally_sort_period = _const_of(c, "ALLY_SORT_PERIOD", ally_sort_period);
	slide_hip_turn = _const_of(hero_script, "SLIDE_HIP_TURN", slide_hip_turn);
	slide_back_angle = _const_of(hero_script, "SLIDE_BACK_ANGLE", slide_back_angle);
	slide_hip_rate = _const_of(hero_script, "SLIDE_HIP_RATE", slide_hip_rate);
	walk_step_share = _const_of(hero_script, "WALK_STEP_SHARE", walk_step_share);
	if (hero_script.is_valid()) {
		bool valid = false;
		const Variant range = hero_script->get(SNAME("STEP_PACE_RANGE"), &valid);
		if (valid && range.get_type() == Variant::VECTOR2) {
			step_pace_range = range;
		}
	}
}

CharacterBody3D *HeroAnimSyncCore::_character() const {
	return Object::cast_to<CharacterBody3D>(ObjectDB::get_instance(character_id));
}

static void _write(Object *p_object, const StringName &p_name, const Variant &p_value, const Variant &p_now) {
	// A plain script variable written again with the same value changes nothing it shows.
	if (p_value != p_now) {
		p_object->set(p_name, p_value);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Reads

bool HeroAnimSyncCore::_is_frozen(CharacterBody3D *p_character) {
	if (!o_is_frozen.is_base(p_character, character_gd)) {
		return p_character->call(o_is_frozen.get_method());
	}
	Object *status = f_status_container.read_object(p_character);
	if (!status) {
		return false;
	}
	if (!o_sc_is_frozen.is_base(status, status_gd)) {
		return status->call(o_sc_is_frozen.get_method());
	}
	return f_frozen.read(status);
}

bool HeroAnimSyncCore::_is_stunned(CharacterBody3D *p_character) {
	if (!o_is_stunned.is_base(p_character, character_gd)) {
		return p_character->call(o_is_stunned.get_method());
	}
	Object *status = f_status_container.read_object(p_character);
	if (!status) {
		return false;
	}
	if (!o_sc_is_stunned.is_base(status, status_gd)) {
		return status->call(o_sc_is_stunned.get_method());
	}
	return f_stunned.read(status);
}

// Character.is_held_still(): is_frozen() or is_stunned().
bool HeroAnimSyncCore::_is_held_still(CharacterBody3D *p_character) {
	if (!o_is_held_still.is_base(p_character, character_gd)) {
		return p_character->call(o_is_held_still.get_method());
	}
	return _is_frozen(p_character) || _is_stunned(p_character);
}

// Character.is_sliding(): move_stance == Stance.SLIDE.
bool HeroAnimSyncCore::_is_sliding(CharacterBody3D *p_character) {
	if (!o_is_sliding.is_base(p_character, character_gd)) {
		return p_character->call(o_is_sliding.get_method());
	}
	return (int64_t)f_move_stance.read(p_character) == stance_slide;
}

// The getter Character.upright_move_speed, which asks the body core when the body has one.
double HeroAnimSyncCore::_upright_move_speed(CharacterBody3D *p_character) {
	HeroBodyCore *core = Object::cast_to<HeroBodyCore>(f_body_core.read_object(p_character));
	if (core) {
		return core->upright_move_speed();
	}
	return p_character->get(SNAME("upright_move_speed"));
}

// Character.speed_share(): current_move_speed over the natural run speed (body.move_speed * speed_scale)
// and over the chrono ANIMATION scale.
double HeroAnimSyncCore::_speed_share(CharacterBody3D *p_character) {
	if (!o_speed_share.is_base(p_character, character_gd)) {
		return p_character->call(o_speed_share.get_method());
	}
	// Hero.move_speed: data.move_speed if data else 5.0.
	Object *hero = f_body.read_object(p_character);
	double base = 5.0;
	if (hero) {
		Object *data = f_data.read_object(hero);
		base = data ? (double)f_data_move_speed.read(data) : 5.0;
	}
	const double natural = base * (double)f_speed_scale.read(p_character);
	if (natural <= 0.01) {
		return 1.0;
	}
	// current_move_speed is move_speed, which asks the body core when the body has one.
	HeroBodyCore *core = Object::cast_to<HeroBodyCore>(f_body_core.read_object(p_character));
	const double current = core ? core->move_speed() : (double)p_character->get(SNAME("current_move_speed"));
	// The time slow on the animation clock stays out: time_scale_of(ANIMATION), at least SCALE_FLOOR.
	double anim = 1.0;
	Object *chrono = f_chrono.read_object(p_character);
	if (chrono) {
		const PackedFloat32Array scales = f_chrono_scale.read(chrono);
		if (part_animation < scales.size()) {
			anim = (double)scales[part_animation];
		}
	}
	return current / natural / MAX(anim, scale_floor);
}

// Character._has_multiplayer_peer(): is_inside_tree() and multiplayer and multiplayer.has_multiplayer_peer().
bool HeroAnimSyncCore::_has_multiplayer_peer(CharacterBody3D *p_character) {
	if (!o_has_multiplayer_peer.is_base(p_character, character_gd)) {
		return p_character->call(o_has_multiplayer_peer.get_method());
	}
	if (!p_character->is_inside_tree()) {
		return false;
	}
	Ref<MultiplayerAPI> multiplayer = p_character->get_multiplayer();
	return multiplayer.is_valid() && multiplayer->has_multiplayer_peer();
}

// Character._is_local(): never a dummy; with no peer every body is local, else the authority's.
bool HeroAnimSyncCore::_is_local(CharacterBody3D *p_character) {
	if (!o_is_local.is_base(p_character, character_gd)) {
		return p_character->call(o_is_local.get_method());
	}
	if ((bool)f_is_dummy.read(p_character)) {
		return false;
	}
	if (!_has_multiplayer_peer(p_character)) {
		return true;
	}
	return p_character->is_multiplayer_authority();
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Hero methods

// Hero.is_sliding(): _sliding.
static bool _hero_sliding(Object *p_hero, HeroOverride &p_override, const GDScript *p_hero_gd, HeroField &p_sliding) {
	if (!p_override.is_base(p_hero, p_hero_gd)) {
		return p_hero->call(p_override.get_method());
	}
	return p_sliding.read(p_hero);
}

// Hero._hold_torso_for_slide(delta): returns at once when no slide holds the torso and no hold is
// left; any hold runs the script.
void HeroAnimSyncCore::_hold_torso_for_slide(Object *p_hero, double p_delta) {
	if (!o_hold_torso_for_slide.is_base(p_hero, hero_gd)) {
		p_hero->call(o_hold_torso_for_slide.get_method(), p_delta);
		return;
	}
	const bool holds = _hero_sliding(p_hero, o_hero_is_sliding, hero_gd, f_sliding) && (bool)p_hero->call(SNAME("has_slide_pose"));
	const double goal = holds ? 1.0 : 0.0;
	if (VU::is_zero_approx(goal) && VU::is_zero_approx((double)f_slide_hold.read(p_hero))) {
		return;
	}
	p_hero->call(o_hold_torso_for_slide.get_method(), p_delta);
}

// Hero.set_slide_heading(heading, sliding, delta): eases the hips toward the slide.
void HeroAnimSyncCore::_set_slide_heading(Object *p_hero, double p_heading, bool p_sliding, double p_delta) {
	if (!o_set_slide_heading.is_base(p_hero, hero_gd)) {
		p_hero->call(o_set_slide_heading.get_method(), p_heading, p_sliding, p_delta);
		return;
	}
	double goal = 0.0;
	if (p_sliding && (bool)p_hero->call(SNAME("has_slide_pose"))) {
		const double limit = VU::deg_to_rad(slide_hip_turn);
		goal = p_heading;
		if (VU::absf(goal) > VU::deg_to_rad(slide_back_angle)) {
			goal -= VU::signf(goal) * Math::PI;
		}
		goal = VU::clampf(goal, -limit, limit);
	}

	const Variant now = f_slide_yaw.read(p_hero);
	double yaw = VU::lerp_angle((double)now, goal, 1.0 - VU::exp(-slide_hip_rate * p_delta));
	if (VU::is_zero_approx(goal) && VU::absf(yaw) < 0.002) {
		yaw = 0.0;
	}
	_write(p_hero, SNAME("_slide_yaw"), yaw, now);
	_hold_torso_for_slide(p_hero, p_delta);
}

// Hero.set_step_pace(stance, share): the step paces, written only on a change of share or stance.
void HeroAnimSyncCore::_set_step_pace(Object *p_hero, int64_t p_stance, double p_share) {
	if (!o_set_step_pace.is_base(p_hero, hero_gd)) {
		p_hero->call(o_set_step_pace.get_method(), p_stance, p_share);
		return;
	}
	AnimationTree *tree = Object::cast_to<AnimationTree>(f_anim_tree.read_object(p_hero));
	if (!tree) {
		return;
	}
	Ref<AnimationNodeBlendTree> root = tree->get_root_animation_node();
	if (root.is_null()) {
		return;
	}
	if (VU::is_equal_approx(p_share, (double)f_step_share.read(p_hero)) && p_stance == (int64_t)f_step_stance.read(p_hero)) {
		return;
	}

	p_hero->set(SNAME("_step_share"), p_share);
	p_hero->set(SNAME("_step_stance"), p_stance);
	const double low = step_pace_range.x;
	const double high = step_pace_range.y;
	static const StringName walk_pace = "walk_pace";
	static const StringName slow_pace = "slow_pace";
	static const StringName crouch_pace = "crouch_pace";
	if (root->has_node(walk_pace)) {
		tree->set(SNAME("parameters/walk_pace/scale"), VU::clampf(p_share, low, high));
	}
	if (root->has_node(slow_pace)) {
		tree->set(SNAME("parameters/slow_pace/scale"), VU::clampf(p_share / walk_step_share, low, high));
	}
	if (root->has_node(crouch_pace)) {
		tree->set(SNAME("parameters/crouch_pace/scale"), VU::clampf(p_share, low, high));
	}
}

// Hero.sync_upper_overlay(): the pistol or spell overlay weight.
void HeroAnimSyncCore::_sync_upper_overlay(Object *p_hero) {
	if (!o_sync_upper_overlay.is_base(p_hero, hero_gd)) {
		p_hero->call(o_sync_upper_overlay.get_method());
		return;
	}
	Object *tree = f_anim_tree.read_object(p_hero);
	if (!tree) {
		return;
	}
	const bool aims = o_wants_weapon_aim.is_base(p_hero, hero_gd) ? (bool)f_uses_weapon_aim.read(p_hero) : (bool)p_hero->call(o_wants_weapon_aim.get_method());
	tree->set(SNAME("parameters/body/blend_amount"), aims ? 1.0 : 0.0);
}

// Hero.sync_shoot_anim(): the shoot overlay follows the one shot.
void HeroAnimSyncCore::_sync_shoot_anim(Object *p_hero) {
	if (!o_sync_shoot_anim.is_base(p_hero, hero_gd)) {
		p_hero->call(o_sync_shoot_anim.get_method());
		return;
	}
	if (!(bool)f_uses_weapon_aim.read(p_hero)) {
		return;
	}
	Object *tree = f_anim_tree.read_object(p_hero);
	if (!tree) {
		return;
	}
	const bool shooting = tree->get(SNAME("parameters/shoot/internal_active"));
	tree->set(SNAME("parameters/shoot_arms/blend_amount"), shooting ? f_shoot_anim_blend.read(p_hero) : Variant(0.0));
}

// Character._sync_shoot_arms(): the hero's shoot overlay, or the tree's own with no hero.
void HeroAnimSyncCore::_sync_shoot_arms(CharacterBody3D *p_character) {
	if (!o_sync_shoot_arms.is_base(p_character, character_gd)) {
		p_character->call(o_sync_shoot_arms.get_method());
		return;
	}
	Object *hero = f_body.read_object(p_character);
	if (hero) {
		_sync_shoot_anim(hero);
		return;
	}
	Object *anim = f_anim.read_object(p_character);
	if (!anim) {
		return;
	}
	const bool shooting = anim->get(SNAME("parameters/shoot/internal_active"));
	anim->set(SNAME("parameters/shoot_arms/blend_amount"), shooting ? 1.0 : 0.0);
}

// Character.set_anim_aim_pitch(pitch).
void HeroAnimSyncCore::_set_anim_aim_pitch(CharacterBody3D *p_character, double p_pitch) {
	if (!o_set_anim_aim_pitch.is_base(p_character, character_gd)) {
		p_character->call(o_set_anim_aim_pitch.get_method(), p_pitch);
		return;
	}
	Object *anim = f_anim.read_object(p_character);
	if (!anim) {
		return;
	}
	const double amount = VU::clampf((p_pitch - aim_pitch_bias) / aim_pitch_range, -1.0, 1.0);
	anim->set(SNAME("parameters/aim/blend_position"), amount);
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Character frame steps

// Character._tick_air_arms(delta): the arms lift on a jump and spread over a fall, on a spring.
void HeroAnimSyncCore::_air_arms(CharacterBody3D *p_character, double p_delta) {
	Object *anim = f_anim.read_object(p_character);
	if (!anim) {
		return;
	}

	double arm_goal = f_arm_goal.read(p_character);
	double goal = 0.0;
	double rate = 1.0 / fall_arms_close_time;
	if ((bool)f_is_airborne.read(p_character) && !(bool)f_is_flying.read(p_character)) {
		const bool falling = (double)p_character->get_velocity().y < -fall_arms_speed;
		goal = falling ? 1.0 : jump_arms_spread;
		if (goal > arm_goal) {
			rate = falling ? 1.0 / fall_arms_open_time : jump_arms_spread / jump_arms_time;
		}
	}

	double spread = f_arm_spread.read(p_character);
	double swing = f_arm_swing.read(p_character);
	const bool still = VU::absf(spread) + VU::absf(swing) < 0.001;
	if (goal <= 0.0 && arm_goal <= 0.0 && still) {
		return;
	}

	arm_goal = VU::move_toward(arm_goal, goal, rate * p_delta);
	double left = p_delta;
	while (left > 0.0) {
		const double step = VU::minf(left, air_arms_max_step);
		const double pull = air_arms_stiffness * (arm_goal - spread) - air_arms_damping * swing;
		swing += pull * step;
		spread += swing * step;
		left -= step;
	}
	p_character->set(SNAME("_arm_goal"), arm_goal);
	p_character->set(SNAME("_arm_swing"), swing);
	p_character->set(SNAME("_arm_spread"), spread);
	anim->set(SNAME("parameters/air/fall/blend_amount"), 1.0 - VU::clampf(spread, 0.0, 1.0));
}

// Character._tick_fly_lean(delta): a flying body leans toward its planar velocity.
void HeroAnimSyncCore::_fly_lean(CharacterBody3D *p_character, double p_delta) {
	Node3D *hero = Object::cast_to<Node3D>(f_body.read_object(p_character));
	if (!hero) {
		return;
	}

	Vector2 target;
	if ((bool)f_is_flying.read(p_character) && (bool)f_is_airborne.read(p_character) && !(bool)f_is_dead.read(p_character)) {
		const Vector2 drift = p_character->call(SNAME("flight_drift"));
		const double scale = hero->call(SNAME("flight_lean_scale"));
		target = drift * (real_t)fly_lean_max * (real_t)scale;
	}

	Vector2 lean = f_fly_lean.read(p_character);
	if (target == Vector2() && lean == Vector2()) {
		return;
	}

	lean = lean.lerp(target, (real_t)(1.0 - VU::exp(-fly_lean_rate * p_delta)));
	if (target == Vector2() && (double)lean.length() < 0.001) {
		lean = Vector2();
	}
	p_character->set(SNAME("_fly_lean"), lean);

	const Basis turn = Basis::from_euler(Vector3(lean.y, (real_t)body_yaw_face, lean.x));
	const Vector3 center = Vector3(0, 1, 0) * (real_t)fly_lean_pivot * (real_t)(double)f_body_scale.read(p_character);
	hero->set_transform(Transform3D(turn, center - turn.xform(center)));
}

// Character._tick_frozen_turn(): a frozen body keeps the facing the freeze caught; a climbing one
// faces the wall.
void HeroAnimSyncCore::_frozen_turn(CharacterBody3D *p_character) {
	Node3D *hero = Object::cast_to<Node3D>(f_body.read_object(p_character));
	if (!hero) {
		return;
	}

	const bool dead = f_is_dead.read(p_character);
	const bool frozen = _is_held_still(p_character) && !dead;
	const Variant turn_frozen = f_turn_frozen.read(p_character);
	if (frozen && !(bool)turn_frozen) {
		p_character->set(SNAME("_frozen_yaw"), (double)p_character->get_rotation().y);
	}

	const Variant ledge_turned = f_ledge_turned.read(p_character);
	const bool facing = (bool)f_ledge_facing.read(p_character) && !dead;
	if (facing) {
		Vector3 rotation = hero->get_rotation();
		rotation.y = (real_t)(body_yaw_face + VU::angle_difference((double)p_character->get_rotation().y, (double)f_ledge_yaw.read(p_character)));
		hero->set_rotation(rotation);
	} else if (frozen) {
		Vector3 rotation = hero->get_rotation();
		rotation.y = (real_t)(body_yaw_face + VU::angle_difference((double)p_character->get_rotation().y, (double)f_frozen_yaw.read(p_character)));
		hero->set_rotation(rotation);
	} else if ((bool)turn_frozen || (bool)ledge_turned) {
		Vector3 rotation = hero->get_rotation();
		rotation.y = (real_t)body_yaw_face;
		hero->set_rotation(rotation);
	}

	_write(p_character, SNAME("_turn_frozen"), frozen, turn_frozen);
	_write(p_character, SNAME("_ledge_turned"), facing, ledge_turned);
}

// Character._tick_slide_sound(delta): the hips turn toward the slide and the loop follows the speed.
void HeroAnimSyncCore::_slide_sound(CharacterBody3D *p_character, double p_delta) {
	Object *hero = f_body.read_object(p_character);
	if (!hero) {
		return;
	}

	const Vector3 velocity = p_character->get_velocity();
	const Vector3 flat(velocity.x, 0.0, velocity.z);
	const bool sliding = _is_sliding(p_character) && (double)flat.length_squared() > 0.01;
	double heading = 0.0;
	if (sliding) {
		heading = (-p_character->get_global_basis().get_column(2)).signed_angle_to(flat, Vector3(0, 1, 0));
	}
	_set_slide_heading(hero, heading, sliding, p_delta);
	if (!_is_sliding(p_character)) {
		return;
	}

	const double walk = VU::maxf(_upright_move_speed(p_character), 0.1);
	Object *slide = p_character->call(SNAME("_slide_driver")).get_validated_object();
	ERR_FAIL_NULL(slide);
	const double low = slide->call(SNAME("end_speed"));
	const double full = VU::maxf(walk, low + slide_sound_fade);
	hero->call(SNAME("set_slide_loudness"), ((double)flat.length() - low) / VU::maxf(full - low, 0.1), p_delta);
}

// Character._tick_gait(): the jog and the walk steps swap with the speed, and the steps keep its pace.
void HeroAnimSyncCore::_gait(CharacterBody3D *p_character) {
	Object *anim = f_anim.read_object(p_character);
	Object *hero = f_body.read_object(p_character);
	if (!anim || !hero) {
		return;
	}

	const double share = _speed_share(p_character);
	const int64_t stance = f_move_stance.read(p_character);
	const bool upright = stance == stance_stand || stance == stance_slow;
	const bool walk_gait = f_walk_gait.read(p_character);
	const bool walk = upright && share < (walk_gait ? walk_gait_above : walk_gait_below);
	if (walk != walk_gait) {
		p_character->set(SNAME("_walk_gait"), walk);
		anim->set(SNAME("parameters/gait/transition_request"), p_character->call(SNAME("_gait_name")));
	}
	_set_step_pace(hero, f_move_stance.read(p_character), share);
}

// Character._update_aim_visuals(): the mesh faces forward, the shoot overlay and the aim pitch follow.
void HeroAnimSyncCore::_aim_visuals(CharacterBody3D *p_character) {
	Node3D *hero = Object::cast_to<Node3D>(f_body.read_object(p_character));
	Object *anim = f_anim.read_object(p_character);
	if (!hero || !anim || (bool)f_is_dead.read(p_character)) {
		return;
	}
	if (!p_character->is_inside_tree()) {
		return;
	}

	if (!(bool)f_turn_frozen.read(p_character) && !(bool)f_ledge_turned.read(p_character)) {
		Vector3 rotation = hero->get_rotation();
		rotation.y = (real_t)body_yaw_face;
		hero->set_rotation(rotation);
	}
	_sync_upper_overlay(hero);
	_sync_shoot_arms(p_character);
	_set_anim_aim_pitch(p_character, f_aim_pitch.read(p_character));
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Entries

bool HeroAnimSyncCore::process_frame(double p_delta) {
	CharacterBody3D *character = _character();
	ERR_FAIL_NULL_V(character, true);

	if ((bool)f_lying.read(character)) {
		character->call(SNAME("_place_lie"));
	}

	if (_is_local(character)) {
		const double left = (double)f_ally_sort_left.read(character) - p_delta;
		character->set(SNAME("_ally_sort_left"), left);
		if (left <= 0.0) {
			character->set(SNAME("_ally_sort_left"), ally_sort_period);
			character->call(SNAME("_sort_ally_wall_fills"));
		}
	}

	if (o_tick_air_pose.is_base(character, character_gd)) {
		if (o_tick_air_arms.is_base(character, character_gd)) {
			_air_arms(character, p_delta);
		} else {
			character->call(o_tick_air_arms.get_method(), p_delta);
		}
		if (o_tick_fly_lean.is_base(character, character_gd)) {
			_fly_lean(character, p_delta);
		} else {
			character->call(o_tick_fly_lean.get_method(), p_delta);
		}
	} else {
		character->call(o_tick_air_pose.get_method(), p_delta);
	}

	if (o_tick_frozen_turn.is_base(character, character_gd)) {
		_frozen_turn(character);
	} else {
		character->call(o_tick_frozen_turn.get_method());
	}

	if (o_tick_slide_sound.is_base(character, character_gd)) {
		_slide_sound(character, p_delta);
	} else {
		character->call(o_tick_slide_sound.get_method(), p_delta);
	}

	if (o_tick_gait.is_base(character, character_gd)) {
		_gait(character);
	} else {
		character->call(o_tick_gait.get_method());
	}

	// MatchFinale.is_posing(): the lineup of the match end owns the bodies.
	if (match_finale.is_valid() && (bool)match_finale->call(SNAME("is_posing"))) {
		return true;
	}

	// _tick_spawn_guard_blink(): only a guarded body blinks.
	if (o_tick_spawn_guard_blink.is_base(character, character_gd)) {
		if ((bool)f_spawn_guarded.read(character) && f_body.read_object(character)) {
			character->call(o_tick_spawn_guard_blink.get_method());
		}
	} else {
		character->call(o_tick_spawn_guard_blink.get_method());
	}

	if (_is_local(character)) {
		return false;
	}

	// _moved_here(): marionette != null and marionette.moves_here().
	bool moved_here;
	if (o_moved_here.is_base(character, character_gd)) {
		Object *marionette = f_marionette.read_object(character);
		moved_here = marionette && (bool)marionette->call(SNAME("moves_here"));
	} else {
		moved_here = character->call(o_moved_here.get_method());
	}
	if (!moved_here) {
		// _apply_replicated_pose() does nothing with no pose buffered, the case of the bots.
		if (!o_apply_replicated_pose.is_base(character, character_gd) || !((Array)f_pose_snaps.read(character)).is_empty()) {
			character->call(o_apply_replicated_pose.get_method());
		}
	}

	if (!(bool)f_is_dead.read(character)) {
		if (o_update_aim_visuals.is_base(character, character_gd)) {
			_aim_visuals(character);
		} else {
			character->call(o_update_aim_visuals.get_method());
		}
	}
	return true;
}

void HeroAnimSyncCore::tick_air_arms(double p_delta) {
	CharacterBody3D *character = _character();
	ERR_FAIL_NULL(character);
	_air_arms(character, p_delta);
}

void HeroAnimSyncCore::tick_fly_lean(double p_delta) {
	CharacterBody3D *character = _character();
	ERR_FAIL_NULL(character);
	_fly_lean(character, p_delta);
}

void HeroAnimSyncCore::tick_frozen_turn() {
	CharacterBody3D *character = _character();
	ERR_FAIL_NULL(character);
	_frozen_turn(character);
}

void HeroAnimSyncCore::tick_slide_sound(double p_delta) {
	CharacterBody3D *character = _character();
	ERR_FAIL_NULL(character);
	_slide_sound(character, p_delta);
}

void HeroAnimSyncCore::tick_gait() {
	CharacterBody3D *character = _character();
	ERR_FAIL_NULL(character);
	_gait(character);
}

void HeroAnimSyncCore::update_aim_visuals() {
	CharacterBody3D *character = _character();
	ERR_FAIL_NULL(character);
	_aim_visuals(character);
}

void HeroAnimSyncCore::_bind_methods() {
	ClassDB::bind_method(D_METHOD("setup", "character", "classes"), &HeroAnimSyncCore::setup);
	ClassDB::bind_method(D_METHOD("process_frame", "delta"), &HeroAnimSyncCore::process_frame);
	ClassDB::bind_method(D_METHOD("tick_air_arms", "delta"), &HeroAnimSyncCore::tick_air_arms);
	ClassDB::bind_method(D_METHOD("tick_fly_lean", "delta"), &HeroAnimSyncCore::tick_fly_lean);
	ClassDB::bind_method(D_METHOD("tick_frozen_turn"), &HeroAnimSyncCore::tick_frozen_turn);
	ClassDB::bind_method(D_METHOD("tick_slide_sound", "delta"), &HeroAnimSyncCore::tick_slide_sound);
	ClassDB::bind_method(D_METHOD("tick_gait"), &HeroAnimSyncCore::tick_gait);
	ClassDB::bind_method(D_METHOD("update_aim_visuals"), &HeroAnimSyncCore::update_aim_visuals);
}
