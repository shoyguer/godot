/**************************************************************************/
/*  hero_time_trail.h                                                     */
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
#include "hero_skill_core.h"

#include "core/object/ref_counted.h"
#include "core/templates/hash_map.h"
#include "core/templates/local_vector.h"

// One plain variable of game objects of many scripts (bodies of every hero, skills of every class),
// read without a call. Like HeroField, but it keeps the slot of every script it met, found again when
// any script recompiles (the epoch of GDScript's name caches). A variable with a getter, a native
// property, or an object without a GDScript reads through Object::get().
class HeroTimeTrailField {
	StringName name;
	HashMap<const GDScript *, int> slots;
	uint32_t epoch = 0;
	const GDScript *last_script = nullptr;
	int last_index = -1;

public:
	explicit HeroTimeTrailField(const char *p_name) :
			name(p_name) {}

	const StringName &get_name() const { return name; }
	Variant read(const Object *p_object);
	Object *read_object(const Object *p_object) { return read(p_object).get_validated_object(); }
};

// `object is Script` for one script type, the answer kept per object script until any script
// recompiles.
class HeroTimeTrailKind {
	Ref<Script> type;
	HashMap<const Script *, bool> answers;
	uint32_t epoch = 0;

public:
	void set_type(const Ref<Script> &p_type) {
		type = p_type;
		answers.clear();
		epoch = 0;
	}
	bool test(const Object *p_object);
};

// Native core of the per tick time rewind recording of the game (components/time_rewind/time_trail.gd
// and skill_trail.gd): TimeTrail.sample() and record(), SkillTrail.sample(), record() and _gather() in
// one call each. The trails stay the game's own TimeTrail and SkillTrail objects in the body's meta: the
// core writes their variables (the ring arrays, first, count, last time, the gathered skill set) in
// place, so the GDScript readers (pose_at, restore, health_extreme, cut_after, the rewind playback) see
// exactly what the script would have stored. The clock and the round break poll read and write the
// statics of TimeTrail. Body, health and skill values are read natively where the shared script would
// read them; HealthComponent.white_health()/regen_health(), SkillLoadout.all_skills() and
// ShootSkill.has_infinite_ammo() run their own GDScript where a subclass defines them again.
class HeroTimeTrail : public RefCounted {
	GDCLASS(HeroTimeTrail, RefCounted);

	// Member slots of a trail script (TimeTrail or SkillTrail), found once per script change.
	struct Ring {
		const GDScript *script = nullptr;
		uint32_t epoch = 0;
		bool ok = false;
		int data = -1;
		int list = -1; // TimeTrail._ids, SkillTrail._sets.
		int capacity = -1;
		int first = -1;
		int count = -1;
		int last_time = -1;
		int skills = -1; // SkillTrail._skills.
	};

	// What the recorder reads of one skill class.
	struct SkillInfo {
		const GDScript *script = nullptr;
		uint32_t epoch = 0;
		int cooldown_left = -1;
		int cast_cooldown_left = -1;
		int uses = -1;
		int ammo = -1;
		int magazine_size = -1;
		bool ultimate = false;
		bool shoot = false;
		// has_infinite_ammo() is ShootSkill's own (no class below defines it again).
		bool infinite_base = false;
	};

	bool ready = false;
	// Off for a second core (the check) that must leave the round break barrier to the game's own.
	bool poll = true;

	Ref<Script> time_script;
	Ref<Script> skill_trail_script;
	Ref<Script> match_rules;
	Ref<Script> loadout_script;
	Ref<Script> ultimate_script;
	Ref<Script> shoot_script;
	Ref<Script> health_script;
	Ref<Script> character_script;
	const GDScript *time_gd = nullptr;
	const GDScript *skill_trail_gd = nullptr;
	const GDScript *loadout_gd = nullptr;
	const GDScript *shoot_gd = nullptr;
	const GDScript *health_gd = nullptr;

	// TimeTrail constants.
	StringName time_meta;
	double time_rate = 30.0;
	int64_t time_stride = 14;
	int64_t flag_dead = 1;
	int64_t flag_airborne = 2;
	int64_t flag_flying = 4;
	int64_t flag_running = 8;
	int64_t stance_shift = 4;
	int64_t s_t = 0;
	int64_t s_x = 1;
	int64_t s_y = 2;
	int64_t s_z = 3;
	int64_t s_yaw = 4;
	int64_t s_pitch = 5;
	int64_t s_vx = 6;
	int64_t s_vy = 7;
	int64_t s_vz = 8;
	int64_t s_bx = 9;
	int64_t s_by = 10;
	int64_t s_white = 11;
	int64_t s_regen = 12;
	int64_t s_flags = 13;
	// SkillTrail constants.
	StringName skill_meta;
	double skill_rate = 30.0;
	int64_t max_skills = 16;
	int64_t per_skill = 4;
	int64_t skill_stride = 65;

	StringName clock_base_name{ "_clock_base" };
	StringName clock_frame_name{ "_clock_frame" };
	StringName poll_frame_name{ "_poll_frame" };
	StringName barrier_name{ "barrier" };
	StringName value_name{ "value" };
	StringName new_name{ "new" };
	StringName cooldown_left_name{ "cooldown_left" };
	StringName cast_cooldown_left_name{ "cast_cooldown_left" };
	StringName uses_name{ "uses" };
	StringName ammo_name{ "ammo" };
	StringName magazine_size_name{ "magazine_size" };
	StringName has_infinite_ammo_name{ "has_infinite_ammo" };

	Ring time_ring;
	Ring skill_ring;
	HashMap<const GDScript *, SkillInfo> skill_infos;
	uint32_t skill_infos_epoch = 0;
	const GDScript *last_skill_script = nullptr;
	SkillInfo *last_skill_info = nullptr;
	SkillInfo generic_skill;
	// Values of one skill sample, gathered before the ring is written.
	LocalVector<double> skill_values;

	HeroStaticCall round_break{ "is_round_break" };
	HeroCall trail_record{ "record" };
	HeroCall loadout_all_skills{ "all_skills" };
	HeroCall skill_has_infinite_ammo{ "has_infinite_ammo" };
	HeroCall health_white{ "white_health" };
	HeroCall health_regen{ "regen_health" };

	HeroOverride o_all_skills{ "all_skills" };
	HeroOverride o_white_health{ "white_health" };
	HeroOverride o_regen_health{ "regen_health" };
	HeroOverride o_health_pool{ "_health" };
	HeroOverride o_regen_pool{ "_regen" };

	HeroTimeTrailKind is_character;
	HeroTimeTrailKind is_ultimate;
	HeroTimeTrailKind is_shoot;

	// Character.
	HeroTimeTrailField c_locomotion_blend{ "locomotion_blend" };
	HeroTimeTrailField c_move_stance{ "move_stance" };
	HeroTimeTrailField c_is_dead{ "is_dead" };
	HeroTimeTrailField c_is_airborne{ "is_airborne" };
	HeroTimeTrailField c_is_flying{ "is_flying" };
	HeroTimeTrailField c_is_running{ "is_running" };
	HeroTimeTrailField c_health_component{ "health_component" };
	HeroTimeTrailField c_aim_pitch{ "aim_pitch" };
	HeroTimeTrailField c_character_id{ "character_id" };
	HeroTimeTrailField c_skill_loadout{ "skill_loadout" };
	HeroTimeTrailField c_body{ "body" };
	// The hero under a Character.
	HeroTimeTrailField h_health{ "health" };
	HeroTimeTrailField h_regenerative_health{ "regenerative_health" };
	// HealthComponent.
	HeroField hc_player{ "_player" };
	// SkillLoadout.
	HeroField l_all_dirty{ "_all_dirty" };
	HeroField l_all_cache{ "_all_cache" };

	GDScriptInstance *_ring_instance(Object *p_trail, Ring &r_ring, const GDScript *p_script, bool p_skills);
	SkillInfo *_skill_info(const Object *p_skill);
	static Variant _member(const Object *p_object, int p_index, const StringName &p_name);

	double _clock();
	void _poll(int64_t p_frame, double p_now);
	Object *_trail_of(Object *p_body, const StringName &p_meta, const Ref<Script> &p_script);

	Object *_pool_of(Object *p_player, HeroTimeTrailField &p_field);
	int64_t _white_health(Object *p_health);
	int64_t _regen_health(Object *p_health);

	Array _all_skills(Object *p_loadout);
	Array _gather(Variant *p_skills, const Array &p_held);
	double _ammo_of(Object *p_skill, SkillInfo *p_info);

	bool _record_time(Object *p_trail, Object *p_body, double p_now);
	bool _record_skills(Object *p_trail, Object *p_loadout, double p_now);

protected:
	static void _bind_methods();

public:
	// Takes the game classes: "TimeTrail", "SkillTrail", "MatchRules", "SkillLoadout", "UltimateSkill",
	// "ShootSkill", "HealthComponent", "Character" (scripts). The constants come from the trail scripts.
	// Optional: "time_meta" and "skill_meta" (meta keys in place of TimeTrail.META and SkillTrail.META)
	// and "poll" (false: never poll the round break), for a second core such as the equivalence check.
	// False when a class or a constant is missing; the core then must not be used.
	bool setup(const Dictionary &p_classes);

	// TimeTrail.clock().
	double clock();
	// TimeTrail.sample(body) and SkillTrail.sample(body).
	void sample_time(Object *p_body);
	void sample_skills(Object *p_body);
	// TimeTrail.record(body, now) and SkillTrail.record(loadout, now) on a given trail.
	void record_time(Object *p_trail, Object *p_body, double p_now);
	void record_skills(Object *p_trail, Object *p_loadout, double p_now);
};
