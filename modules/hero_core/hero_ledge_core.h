/**************************************************************************/
/*  hero_ledge_core.h                                                     */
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
#include "servers/physics_3d/physics_server_3d.h"

class CharacterBody3D;

// Native core of the game's LedgeClimb (components/ledge/ledge_climb.gd, see
// hero_shooter/PLANO_CHARACTER.md section 3 point 5): the per tick look for a ledge while no climb runs,
// that is the remembered run, the wait after a climb, the checks that keep a body from climbing and the
// probes that find the ledge (_can_climb, _find with _wall, _landing, _highest, _jump_reaches,
// _near_floor, _walkable_rise, _path_clear and the rays), with the same physics queries in the same
// order and the script's float/double steps. A climb found starts in the script (_begin), and a climb
// under way runs in the script (_advance), as both are rare and full of calls to the body.
//
// It reads the live script variables (HeroField); a Character or Hero method the probes use runs
// natively only while the script keeps the shared version (HeroOverride).
class HeroLedgeCore : public RefCounted {
	GDCLASS(HeroLedgeCore, RefCounted);

	struct Hit {
		bool hit = false;
		Vector3 position;
		Vector3 normal;
		Object *collider = nullptr;
	};

	struct Landing {
		Vector3 position;
		double crest = 0.0;
		double lift = 0.0;
	};

	ObjectID ledge_id;
	Ref<Script> character_script;
	Ref<Script> hero_script;
	Ref<Script> status_script;
	Ref<Script> ledge_script;
	const GDScript *character_gd = nullptr;
	const GDScript *hero_gd = nullptr;
	const GDScript *status_gd = nullptr;
	const GDScript *ledge_gd = nullptr;

	// Constants of LedgeClimb, Character and StepMount.
	double wall_face_y = 0.3;
	double push_dot = 0.35;
	Vector<double> wall_probes;
	double ground_min_extra = 0.05;
	double walk_rise_min = 0.08;
	double near_floor = 0.35;
	double land_lift = 0.03;
	double jump_clearance = 0.1;
	double lip_in = 0.05;
	double crest_step = 0.15;
	double crest_up = 0.6;
	double drop_max = 2.0;
	Vector<double> land_tries;
	double momentum_fade = 12.0;
	double stand_height = 1.8;
	double body_radius = 0.3;
	double step_height_default = 0.35;

	// Rays of one look: the space and the excluded RIDs, read once.
	PhysicsDirectSpaceState3D *space = nullptr;
	HashSet<RID> excluded;
	bool queries_ready = false;

	// LedgeClimb.
	HeroField f_player{ "_player" };
	HeroField f_style{ "_style" };
	HeroField f_climbing{ "_climbing" };
	HeroField f_recent{ "_recent" };
	HeroField f_wait{ "_wait" };
	// Character.
	HeroField f_body{ "body" };
	HeroField f_is_dead{ "is_dead" };
	HeroField f_is_flying{ "is_flying" };
	HeroField f_is_rooted{ "is_rooted" };
	HeroField f_snare_left{ "_snare_left" };
	HeroField f_status_container{ "status_container" };
	HeroField f_marionette{ "marionette" };
	HeroField f_steps{ "_steps" };
	HeroField f_skill_loadout{ "skill_loadout" };
	HeroField f_launch{ "_launch" };
	HeroField f_body_scale{ "_body_scale" };
	HeroField f_capsule{ "_capsule" };
	HeroField f_move_component{ "move_component" };
	// Hero, its data, its climb style and the parts.
	HeroField f_data{ "data" };
	HeroField f_data_ledge{ "ledge" };
	HeroField f_data_is_flyer{ "is_flyer" };
	HeroField f_data_step_height{ "step_height" };
	HeroField f_from_ground{ "from_ground" };
	HeroField f_reach_ahead{ "reach_ahead" };
	HeroField f_min_rise{ "min_rise" };
	HeroField f_max_rise_scale{ "max_rise_scale" };
	HeroField f_top_depth{ "top_depth" };
	HeroField f_clear{ "clear" };
	HeroField f_frozen{ "_frozen" };
	HeroField f_stunned{ "_stunned" };
	HeroField f_puppeteer_peer{ "puppeteer_peer" };

	HeroHitVolumes hit_volumes;

	// LedgeClimb methods run natively.
	HeroOverride o_remember{ "_remember" };
	HeroOverride o_can_climb{ "_can_climb" };
	HeroOverride o_find{ "_find" };
	// Character methods.
	HeroOverride o_ledge_style{ "ledge_style" };
	HeroOverride o_is_mobility_locked{ "is_mobility_locked" };
	HeroOverride o_is_snared{ "is_snared" };
	HeroOverride o_is_launch_locked{ "is_launch_locked" };
	HeroOverride o_is_held_still{ "is_held_still" };
	HeroOverride o_is_frozen{ "is_frozen" };
	HeroOverride o_is_stunned{ "is_stunned" };
	HeroOverride o_is_puppeted{ "is_puppeted" };
	HeroOverride o_is_mounting_step{ "is_mounting_step" };
	HeroOverride o_ledge_wish{ "ledge_wish" };
	HeroOverride o_hero_scale{ "hero_scale" };
	HeroOverride o_body_radius{ "body_radius" };
	HeroOverride o_step_height{ "step_height" };
	// Hero and StatusContainer methods.
	HeroOverride o_allows_ledge{ "allows_ledge" };
	HeroOverride o_sc_is_frozen{ "is_frozen" };
	HeroOverride o_sc_is_stunned{ "is_stunned" };

	Object *_ledge() const;
	bool _is_character(const Object *p_object) const;
	Object *_ledge_style(CharacterBody3D *p_character);
	bool _is_held_still(CharacterBody3D *p_character);
	bool _is_puppeted(CharacterBody3D *p_character);
	bool _is_mobility_locked(CharacterBody3D *p_character);
	bool _is_launch_locked(CharacterBody3D *p_character);
	bool _is_mounting_step(CharacterBody3D *p_character);
	Vector3 _ledge_wish(CharacterBody3D *p_character);
	double _hero_scale(CharacterBody3D *p_character);
	double _body_radius(CharacterBody3D *p_character);
	double _step_height(CharacterBody3D *p_character);

	void _remember(Object *p_ledge, CharacterBody3D *p_character, double p_delta);
	bool _can_climb(Object *p_ledge, CharacterBody3D *p_character);
	Dictionary _find(Object *p_ledge, CharacterBody3D *p_character);
	bool _ray(CharacterBody3D *p_character, const Vector3 &p_from, const Vector3 &p_to, Hit &r_hit);
	bool _wall(CharacterBody3D *p_character, const Vector3 &p_feet, const Vector3 &p_wish, double p_height, double p_reach, Hit &r_best);
	bool _landing(CharacterBody3D *p_character, Object *p_style, const Vector3 &p_feet, const Vector3 &p_face, const Vector3 &p_into, double p_radius, double p_lip_y, Landing &r_landing);
	double _highest(CharacterBody3D *p_character, const Vector3 &p_face, const Vector3 &p_into, double p_near, double p_far, double p_lip_y);
	double _surface_y(CharacterBody3D *p_character, const Vector3 &p_at, double p_top, double p_bottom);
	bool _jump_reaches(CharacterBody3D *p_character, double p_top_y);
	bool _near_floor(CharacterBody3D *p_character, const Vector3 &p_feet);
	bool _walkable_rise(CharacterBody3D *p_character, const Vector3 &p_feet, const Vector3 &p_wish, double p_radius, double p_face_dist);
	bool _path_clear(CharacterBody3D *p_character, const Vector3 &p_feet, const Vector3 &p_land, double p_lift_y);
	void _begin_queries();

protected:
	static void _bind_methods();

public:
	// Takes the LedgeClimb and a dictionary of the scripts it asks: "LedgeClimb", "Character", "Hero",
	// "StatusContainer", and "step_height" (StepMount.STEP_HEIGHT). Constants come from the scripts.
	void setup(Object *p_ledge, const Dictionary &p_classes);

	// LedgeClimb.tick(delta).
	void tick(double p_delta);
	// LedgeClimb._can_climb() and LedgeClimb._find(), for the equivalence check.
	bool can_climb();
	Dictionary find();
};
