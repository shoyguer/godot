/**************************************************************************/
/*  hero_body_core.cpp                                                    */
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

#include "hero_body_core.h"

#include "hero_step_mount.h"

#include "core/config/engine.h"
#include "core/object/class_db.h"
#include "core/variant/variant_utility.h"
#include "scene/3d/physics/character_body_3d.h"
#include "scene/3d/physics/kinematic_collision_3d.h"
#include "scene/main/scene_tree.h"

// GDScript `float` values are doubles and vectors hold real_t; each vector-scalar product is its own
// step, as in the scripts, and the scalar helpers are the ones the GDScript utilities call.
using VU = VariantUtilityFunctions;

void HeroBodyCore::setup(Object *p_character, const Dictionary &p_classes) {
	CharacterBody3D *character = Object::cast_to<CharacterBody3D>(p_character);
	ERR_FAIL_NULL_MSG(character, "HeroBodyCore needs the Character body.");
	character_id = character->get_instance_id();
	tar_exit = p_classes.get("TarExit", Variant());
	blizzard = p_classes.get("Blizzard", Variant());
	tar_group = p_classes.get("tar_group", StringName());
	blizzard_group = p_classes.get("blizzard_group", StringName());
	part_move = p_classes.get("part_move", 0);
	part_air = p_classes.get("part_air", 1);
	stance_stand = p_classes.get("stance_stand", 0);
	stance_slow = p_classes.get("stance_slow", 1);
	stance_crouch = p_classes.get("stance_crouch", 2);
	stance_slide = p_classes.get("stance_slide", 3);
	crouch_speed_scale = p_classes.get("crouch_speed_scale", 0.5);
	slow_walk_speed_scale = p_classes.get("slow_walk_speed_scale", 0.5);
	ground_snap_length = p_classes.get("ground_snap_length", 0.2);
	crouch_height_scale = p_classes.get("crouch_height_scale", 0.7);
	stand_height = p_classes.get("stand_height", 1.8);
	default_step_height = p_classes.get("step_height", HeroStepMount::STEP_HEIGHT);
	launch_idle = p_classes.get("launch_idle", 0);
	launch_rise = p_classes.get("launch_rise", 1);
	launch_fall = p_classes.get("launch_fall", 2);
	coyote_max_rise = p_classes.get("coyote_max_rise", 0.5);
	momentum_max = p_classes.get("momentum_max", 22.0);
	crouch_action = p_classes.get("crouch_action", StringName("fly_down"));
	slow_walk_action = p_classes.get("slow_walk_action", StringName("slow_walk"));
	character_script = p_classes.get("Character", Variant());
	soaks_shove_meta = p_classes.get("soaks_shove_meta", StringName());
	_read_slide_constants(p_classes.get("HeroSlide", Variant()));
}

CharacterBody3D *HeroBodyCore::_character() const {
	return Object::cast_to<CharacterBody3D>(ObjectDB::get_instance(character_id));
}

// TarExit.ground_slow(body), only called while a tar exit stands. Its first answer of a physics frame
// holds for the frame, as the script caches it; off the floor or out of the tree it answers 1 uncached.
double HeroBodyCore::_ground_slow(CharacterBody3D *p_body) {
	if (!p_body->is_inside_tree() || !p_body->is_on_floor()) {
		return 1.0;
	}

	const uint64_t frame = Engine::get_singleton()->get_physics_frames();
	if (frame == tar_frame) {
		return tar_value;
	}

	double share = 1.0;
	SceneTree *tree = p_body->get_tree();
	if (tar_exit.is_valid() && tree && tree->get_node_count_in_group(tar_group) > 0) {
		share = tar_exit->call(SNAME("ground_slow"), p_body);
	}
	tar_frame = frame;
	tar_value = share;
	return share;
}

// Blizzard.edge_drag(body), only called while a storm stands, with the script's per frame cache.
double HeroBodyCore::_edge_drag(CharacterBody3D *p_body) {
	if (!p_body->is_inside_tree()) {
		return 1.0;
	}

	const uint64_t frame = Engine::get_singleton()->get_physics_frames();
	if (frame == drag_frame) {
		return drag_value;
	}

	double share = 1.0;
	SceneTree *tree = p_body->get_tree();
	if (blizzard.is_valid() && tree && tree->get_node_count_in_group(blizzard_group) > 0) {
		share = blizzard->call(SNAME("edge_drag"), p_body);
	}
	drag_frame = frame;
	drag_value = share;
	return share;
}

// body.data, the CharacterData behind the Hero getters. Every Character getter falls back to the same
// value as the Hero getter (`body.x if body else d`, `data.x if data else d`), so a missing body and a
// missing data read the same.
Object *HeroBodyCore::_data(CharacterBody3D *p_character) {
	Object *hero = f_body.read_object(p_character);
	return hero ? f_data.read_object(hero) : nullptr;
}

// Character.is_flyer: body.is_flyer, data.is_flyer.
bool HeroBodyCore::_is_flyer(CharacterBody3D *p_character) {
	Object *data = _data(p_character);
	return data ? (bool)f_data_is_flyer.read(data) : false;
}

// Character.upright_move_speed, step by step as the getter multiplies.
double HeroBodyCore::_upright_move_speed(CharacterBody3D *p_character) {
	// (body.move_speed if body else 5.0) * speed_scale; Hero.move_speed is data.move_speed or 5.0.
	Object *data = _data(p_character);
	const double base = data ? (double)f_move_speed.read(data) : 5.0;
	double speed = base * (double)f_speed_scale.read(p_character);

	// skill_loadout.move_speed_multiplier(): the product of the skills that declare it, in order.
	Object *loadout = f_skill_loadout.read_object(p_character);
	if (loadout) {
		double scale = 1.0;
		const Array scalers = f_speed_scalers.read(loadout);
		for (int i = 0; i < scalers.size(); i++) {
			Object *skill = scalers[i].get_validated_object();
			ERR_CONTINUE(!skill);
			scale *= (double)skill->call(SNAME("move_speed_multiplier"));
		}
		speed *= scale;
	}

	Object *status = f_status_container.read_object(p_character);
	if (status) {
		speed *= (double)f_move_speed_mult.read(status);
	}

	speed *= _ground_slow(p_character);
	speed *= _edge_drag(p_character);
	if ((double)f_snare_left.read(p_character) > 0.0) {
		speed *= (double)f_snare_speed.read(p_character);
	}

	// ecstasy_move_speed().
	Object *ecstasy = f_ecstasy.read_object(p_character);
	speed *= ecstasy ? (double)ecstasy->call(SNAME("move_speed")) : 1.0;

	speed *= _time_scale(p_character, part_move);
	return speed;
}

double HeroBodyCore::upright_move_speed() {
	CharacterBody3D *character = _character();
	ERR_FAIL_NULL_V(character, 5.0);
	return _upright_move_speed(character);
}

// time_scale_of(part): _chrono.part_scale(part) if _chrono else 1.0.
double HeroBodyCore::_time_scale(CharacterBody3D *p_character, int p_part) {
	Object *chrono = f_chrono.read_object(p_character);
	if (!chrono) {
		return 1.0;
	}
	const PackedFloat32Array scales = f_scale.read(chrono);
	return p_part < scales.size() ? (double)scales[p_part] : 1.0;
}

double HeroBodyCore::health_fraction() {
	CharacterBody3D *character = _character();
	ERR_FAIL_NULL_V(character, 1.0);
	if (!(bool)character->call(SNAME("_simulates_body"))) {
		return character->call(SNAME("_replicated_living_health_ratio"));
	}

	// living_health_ratio(): health_component.living_health_ratio() if health_component else 1.0.
	Object *health = f_health_component.read_object(character);
	if (!health) {
		return 1.0;
	}

	// HealthComponent._health() and _regen(): _player.health and _player.regenerative_health, the
	// Character getters that read body.health and body.regenerative_health.
	Object *player = f_player.read_object(health);
	Object *hero = player ? f_body.read_object(player) : nullptr;
	Object *white = hero ? f_hero_health.read_object(hero) : nullptr;
	Object *regen = hero ? f_hero_regen.read_object(hero) : nullptr;
	// The pools' values add as GDScript adds them (Variant +, whatever their type), then convert as the
	// script's `var maximum: int` and float(...) do.
	const Variant white_max = white ? white->get(SNAME("max_value")) : Variant(0);
	const Variant regen_max = regen ? regen->get(SNAME("max_value")) : Variant(0);
	const int64_t maximum = Variant::evaluate(Variant::OP_ADD, white_max, regen_max);
	if (maximum <= 0) {
		return 1.0;
	}

	const Variant white_value = white ? white->get(SNAME("value")) : Variant(0);
	const Variant regen_value = regen ? regen->get(SNAME("value")) : Variant(0);
	const double living = Variant::evaluate(Variant::OP_ADD, white_value, regen_value);
	return living / (double)maximum;
}

void HeroBodyCore::_bind_methods() {
	ClassDB::bind_method(D_METHOD("setup", "character", "classes"), &HeroBodyCore::setup);
	ClassDB::bind_method(D_METHOD("upright_move_speed"), &HeroBodyCore::upright_move_speed);
	ClassDB::bind_method(D_METHOD("health_fraction"), &HeroBodyCore::health_fraction);
}
