/**************************************************************************/
/*  hero_bot_tactics.h                                                    */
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

#include "hero_bot_fields.h"

#include "core/object/ref_counted.h"
#include "core/variant/callable.h"
#include "core/variant/variant.h"

class HeroBotLegs;
class Node3D;
class PhysicsDirectSpaceState3D;
class SceneTree;

// Native core of the spot pick job of the game's BotTactics (components/bot/bot_tactics.gd, _work()):
// the floor fit and the rough score of each sample, the sight score of the best few, the peek tests and
// the weighted pick with its walk checks, under the frame budget all picks share. The state stays in the
// game's objects: the core reads and writes the variables of the tactics, of its Pick and of each Spot
// (Spots are made from the script's own Spot class), and the budget statics of BotTactics, so every
// other script sees what it saw before. Simple queries of other game classes (play area rooms, transit
// corridors, spawn rooms, the help target, the objective, the Sniper lane, door rooms when none stand)
// are read natively the way their scripts compute them; the rest (the play area callable, healing zones,
// smoke, payload track, door cover, the legs when they run in GDScript) is asked through the scripts in
// the same order. Queries that cannot change inside one call (fight range, health, safe point, team
// layer, tuning) are asked once per call. The one random draw (the weighted pick) comes from the global
// generator, and the math keeps the float/double steps of the script.
class HeroBotTactics : public RefCounted {
	GDCLASS(HeroBotTactics, RefCounted);

	// BotTactics.Mode and BotTactics.Pick.Stage.
	enum Mode {
		MODE_FIGHT,
		MODE_RETREAT,
		MODE_SUPPORT,
		MODE_HOLD,
	};
	enum Stage {
		STAGE_SAMPLE,
		STAGE_SIGHT,
		STAGE_PEEK,
		STAGE_PICK,
	};

	// Constants of bot_tactics.gd, read from the script at setup.
	struct Constants {
		double goal_bonus = 1.2;
		double goal_pull_cap = 1.5;
		double ally_reach = 4.0;
		double peek_step = 1.2;
		int64_t peek_checks = 6;
		double door_spot_slack = 0.25;
		double eye_height = 1.6;
		double chest_height = 1.1;
		int64_t top_picks = 3;
		double pick_softness = 0.15;
		double keep_bonus = 0.3;
		double keep_radius = 1.5;
		double help_span = 15.0;
		double height_reach = 3.0;
		double travel_scale = 15.0;
		double detour = 2.5;
		double flank_angle = 100.0;
		double ground_rise = 2.0;
		double ground_drop = 4.0;
		double ground_flat = 0.7;
		int64_t sight_checks = 6;
		int64_t units_per_frame = 16;
		int64_t peek_units = 4;
		int64_t pick_units = 6;
		double reach_slack = 1.2;
		int64_t world_mask = 1;
		double heal_weight = 1.6;
		double smoke_fear = 1.5;
		double line_weight = 0.8;
		double safety_weight = 0.8;
		double defense_side_depth = 10.0;
		double line_depth = 7.0;
		double line_boldness = 0.8;
		double crowding_weight = 1.4;
		double travel_weight = 0.4;
		double fight_range_weight = 1.0;
		double fight_height_weight = 0.35;
		double ranged_height_weight = 0.6;
		double ranged_from = 10.0;
		double ranged_full = 26.0;
		double caution_line_flip = 2.0;
		double flank_weight = 0.9;
		double retreat_scale = 20.0;
		double support_range_weight = 1.0;
		double ally_reach_width = 2.5;
		double support_line_weight = 0.4;
		double heal_hurt_min = 0.2;
		double fear_base = 1.2;
		double fight_sight = 1.2;
		double fight_exposure = 0.5;
		double hurt_wariness = 2.0;
		double retreat_exposure = 1.5;
		double support_sight = 1.0;
		double support_blind = -0.5;
		double support_exposure = 0.6;
		double hold_range_weight = 0.4;
		double hold_height_weight = 0.5;
		double hold_sight = 1.0;
		double hold_exposure = 0.5;
		double peek_bonus = 0.8;
		double retreat_range_scale = 2.0;
		double range_width_min = 2.5;
		double range_width_share = 0.5;
		double range_fit_min = 0.5;
		double cohesion_min_spread = 3.0;
		double cohesion_slack = 2.5;
		double ranged_cohesion = 0.6;
		double flank_tolerance = 60.0;
		double detour_min = 3.0;
		double detour_slack = 4.0;
		double surge_quit_health = 0.4;
		double surge_depth = 10.0;
	};

	// BotTuning values the job reads.
	struct Tuning {
		double caution_range = 0.0;
		double surge_front = 0.0;
		double retreat_cohesion = 0.0;
		double spawn_fear = 0.0;
		double cohesion_weight = 0.0;
		double caution_cohesion = 0.0;
		double surge_cohesion = 0.0;
		double door_spot_bonus = 0.0;
		double call_pull = 0.0;
		double defense_side_margin = 0.0;
		double defense_side_weight = 0.0;
		double spawn_danger_meters = 0.0;
		double glint_exposure = 0.0;
		double door_cover_bonus = 0.0;
		double door_peek_reach = 0.0;
	};

	// What one call reads once: the tactics, the pick, the pilot and its parts, and the answers no step
	// of the call changes. Lazy entries are filled on first use, where the script first asks.
	struct Work {
		Object *tactics = nullptr;
		Variant job_ref;
		Object *job = nullptr;
		Object *pilot = nullptr;
		Node3D *body = nullptr;
		SceneTree *tree = nullptr;
		PhysicsDirectSpaceState3D *space = nullptr;
		Object *personality = nullptr;
		Object *difficulty = nullptr;
		Object *situation = nullptr;
		Object *squad = nullptr;
		Object *goal = nullptr;
		Object *legs = nullptr;
		HeroBotLegs *legs_core = nullptr;
		Callable area;
		double now = 0.0;
		uint64_t frame = 0;
		// Pick.
		int mode = MODE_FIGHT;
		Vector3 threat;
		Variant ally;
		PackedVector3Array threats;
		PackedVector3Array wanted;
		Array spots;
		// Tactics, fixed for the pick.
		Vector3 anchor;
		double spread = 0.0;
		double spacing = 0.0;
		PackedVector3Array taken;
		PackedVector3Array door_spots;
		double surge_until = 0.0;
		bool has_spot = false;
		Vector3 spot_position;
		// Objective.
		Vector3 goal_spot;
		double goal_reach = 0.0;
		double goal_urgency = 0.0;
		double goal_pull = 0.0;
		double goal_clear = 0.0;
		bool goal_paused = false;
		bool goal_on_defense = false;
		// Pilot parts.
		double aggression = 0.0;
		double cohesion = 0.0;
		int64_t cover_style = 0;
		double caution = 0.0;
		double cover_use = 0.0;
		int64_t smoke_users = 0;
		// Lazy.
		bool tuning_ready = false;
		Tuning tuning;
		bool band_ready = false;
		Vector2 band;
		bool health_ready = false;
		double health = 1.0;
		bool safe_ready = false;
		Vector3 safe;
		bool help_ready = false;
		Node3D *help = nullptr;
		bool flanker_ready = false;
		bool flanker = false;
		bool line_ready = false;
		double line = 0.0;
		bool zones_ready = false;
		Array zones;
		int64_t home_team = 0;
		bool rooms_ready = false;
		Array shut_rooms;
		bool lens_ready = false;
		Vector3 lens;
		bool doors_ready = false;
		Array doors;
		bool standing_ready = false;
		Array standing;
		bool keep_rooms_ready = false;
		Array keep_rooms;
		bool corridors_ready = false;
		Vector<Node3D *> corridors;
		Vector<Array> corridor_boxes;
		bool payload_ready = false;
		Object *payload = nullptr;
		// Budget of BotTactics (_budget_frame, _budget_left), written back on the way out.
		int64_t budget_frame = -1;
		int64_t budget_left = 0;
		bool budget_touched = false;
	};

	ObjectID tactics_id;
	Constants c;

	// Game scripts and constants, handed over by bot_tactics.gd.
	Ref<Script> tactics_script;
	Ref<Script> spot_script;
	Ref<Script> bot_pilot;
	Ref<Script> tuning_script;
	Ref<Script> level_nav;
	Ref<Script> doors_script;
	Ref<Script> heal_script;
	Ref<Script> smoke_script;
	HeroBotKind is_payload_rules;
	StringName corridor_group;
	StringName heal_group;
	StringName payload_group;
	int64_t cover_none = 0;
	int64_t cover_poor = 1;
	double spot_margin = 1.0;
	double room_below = 1.5;
	double floor_reach = 1.0;
	int64_t pilot_world_mask = 1;

	// BotTactics.
	HeroBotField tactics_pilot{ "pilot" };
	HeroBotField tactics_spot{ "spot" };
	HeroBotField tactics_job{ "_job" };
	HeroBotField tactics_anchor{ "_anchor_now" };
	HeroBotField tactics_spread{ "_spread_now" };
	HeroBotField tactics_spacing{ "_spacing_now" };
	HeroBotField tactics_taken{ "_taken_now" };
	HeroBotField tactics_door_spots{ "_door_spots_now" };
	HeroBotField tactics_surge_until{ "_surge_until" };
	// BotTactics.Pick.
	HeroBotField pick_mode{ "mode" };
	HeroBotField pick_threat{ "threat" };
	HeroBotField pick_ally{ "ally" };
	HeroBotField pick_threats{ "threats" };
	HeroBotField pick_wanted{ "wanted" };
	HeroBotField pick_spots{ "spots" };
	HeroBotField pick_stage{ "stage" };
	HeroBotField pick_next{ "next" };
	HeroBotField pick_peeks{ "peeks" };
	// BotTactics.Spot.
	HeroBotField spot_position{ "position" };
	HeroBotField spot_sight{ "sight" };
	HeroBotField spot_score{ "score" };
	// BotPilot.
	HeroBotField pilot_body{ "body" };
	HeroBotField pilot_personality{ "personality" };
	HeroBotField pilot_difficulty{ "difficulty" };
	HeroBotField pilot_situation{ "situation" };
	HeroBotField pilot_squad{ "squad" };
	HeroBotField pilot_goal{ "goal" };
	HeroBotField pilot_legs{ "legs" };
	HeroBotField pilot_plan{ "plan" };
	HeroBotField pilot_area{ "area" };
	HeroBotField pilot_help{ "_help" };
	HeroBotField pilot_help_until{ "_help_until" };
	HeroBotField pilot_glint_wary{ "_glint_wary" };
	HeroBotField pilot_glint_until{ "_glint_until" };
	HeroBotField pilot_glint_sniper{ "_glint_sniper" };
	HeroBotField pilot_glint_lens{ "_glint_lens" };
	// Parts.
	HeroBotField hero_is_dead{ "is_dead" };
	HeroBotField hero_team{ "team" };
	HeroBotField personality_aggression{ "aggression" };
	HeroBotField personality_cohesion{ "cohesion" };
	HeroBotField personality_cover_style{ "cover_style" };
	HeroBotField difficulty_cover_use{ "cover_use" };
	HeroBotField situation_caution{ "caution" };
	HeroBotField squad_flanker{ "flanker" };
	HeroBotField plan_line{ "line" };
	HeroBotField legs_core{ "_core" };
	HeroBotField goal_spot{ "spot" };
	HeroBotField goal_reach{ "reach" };
	HeroBotField goal_urgency{ "urgency" };
	HeroBotField goal_pull{ "pull" };
	HeroBotField goal_clear{ "clear" };
	HeroBotField goal_paused{ "paused" };
	HeroBotField goal_on_defense{ "on_defense" };
	HeroBotField zone_team{ "team" };
	HeroBotField zone_size{ "size" };
	HeroBotField corridor_areas{ "areas" };
	HeroBotField keep_room_top{ "top" };
	HeroBotField keep_room_center{ "center" };
	HeroBotField payload_progress{ "progress" };
	// BotTuning.
	HeroBotField tuning_caution_range{ "caution_range" };
	HeroBotField tuning_surge_front{ "surge_front" };
	HeroBotField tuning_retreat_cohesion{ "retreat_cohesion" };
	HeroBotField tuning_spawn_fear{ "spawn_fear" };
	HeroBotField tuning_cohesion_weight{ "cohesion_weight" };
	HeroBotField tuning_caution_cohesion{ "caution_cohesion" };
	HeroBotField tuning_surge_cohesion{ "surge_cohesion" };
	HeroBotField tuning_door_spot_bonus{ "door_spot_bonus" };
	HeroBotField tuning_call_pull{ "call_pull" };
	HeroBotField tuning_defense_side_margin{ "defense_side_margin" };
	HeroBotField tuning_defense_side_weight{ "defense_side_weight" };
	HeroBotField tuning_spawn_danger_meters{ "spawn_danger_meters" };
	HeroBotField tuning_glint_exposure{ "glint_exposure" };
	HeroBotField tuning_door_cover_bonus{ "door_cover_bonus" };
	HeroBotField tuning_door_peek_reach{ "door_peek_reach" };

	bool _start(Work &r_work);
	void _close(Work &w);
	int64_t _units_left(Work &w);
	void _spend(Work &w, int64_t p_units);
	void _finish(Work &w, const Variant &p_picked);
	void _sort(Work &w);
	Variant _new_spot(const Vector3 &p_position, double p_score);

	// Stages.
	Vector3 _land(Work &w, const Vector3 &p_point);
	bool _rough_score(Work &w, const Vector3 &p_point, double &r_score);
	void _sight_score(Work &w, Object *p_candidate);
	void _find_peek(Work &w, Object *p_candidate);
	Variant _pick(Work &w);

	// Helpers of the score.
	const Tuning &_tuning(Work &w);
	Vector2 _fight_range(Work &w);
	double _health(Work &w);
	bool _surging(Work &w);
	double _preferred_range(Work &w, int p_mode);
	double _range_width(Work &w);
	double _range_fit(double p_distance, double p_wanted, double p_width) const;
	double _height(const Vector3 &p_point, const Vector3 &p_threat) const;
	double _help_score(Work &w, const Vector3 &p_point);
	double _cohesion(Work &w, const Vector3 &p_point) const;
	double _ranged(Work &w);
	double _front(Work &w, const Vector3 &p_point, const Vector3 &p_threat);
	double _lead(Work &w, const Vector3 &p_point, const Vector3 &p_threat) const;
	double _flank(Work &w, const Vector3 &p_point, const Vector3 &p_threat);
	double _objective(Work &w, const Vector3 &p_point) const;
	double _defense_side(Work &w, const Vector3 &p_point);
	double _crowding(Work &w, const Vector3 &p_point) const;
	bool _is_door_spot(Work &w, const Vector3 &p_point) const;
	double _spawn_danger(Work &w, const Vector3 &p_point);
	bool _in_heal_zone(Work &w, const Vector3 &p_point);
	bool _in_enemy_smoke(Work &w, const Vector3 &p_point);

	// Queries.
	Vector3 _ground(Work &w, const Vector3 &p_point) const;
	bool _allows(Work &w, const Vector3 &p_point);
	bool _in_corridor(Work &w, const Vector3 &p_point);
	bool _walk_blocked(Work &w, const Vector3 &p_point);
	bool _in_room(Node3D *p_zone, const Vector3 &p_point);
	bool _avoids(Work &w, const Vector3 &p_point);
	bool _walls_off(Work &w, const Vector3 &p_point);
	bool _sees(Work &w, const Vector3 &p_point, const Vector3 &p_threat);
	bool _clear_line(Work &w, const Vector3 &p_from, const Vector3 &p_to);
	Vector3 _sniper_lane(Work &w);
	Vector3 _door_cover(Work &w, const Vector3 &p_point, const Vector3 &p_threat);
	bool _detour(Work &w, const Vector3 &p_point);

protected:
	static void _bind_methods();

public:
	// p_tactics is the BotTactics; p_classes maps class names to the game scripts and constants the
	// core reads (see bot_tactics.gd for the keys).
	void setup(Object *p_tactics, const Dictionary &p_classes);

	// BotTactics._work().
	void work();
};
