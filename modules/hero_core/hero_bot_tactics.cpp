/**************************************************************************/
/*  hero_bot_tactics.cpp                                                  */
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

#include "hero_bot_tactics.h"

#include "hero_bot_legs.h"

#include "core/config/engine.h"
#include "core/os/os.h"
#include "core/object/class_db.h"
#include "core/templates/sort_array.h"
#include "core/variant/variant_utility.h"
#include "scene/3d/node_3d.h"
#include "scene/main/scene_tree.h"
#include "scene/resources/3d/world_3d.h"
#include "servers/navigation_3d/navigation_server_3d.h"
#include "servers/physics_3d/physics_server_3d.h"

// Each routine below is the routine of the same name in bot_tactics.gd (or the pilot, objective, door,
// spawn room and transit leg routine it names), line for line. The math goes through
// VariantUtilityFunctions (the functions behind the GDScript utilities), GDScript `float` values are
// doubles, vectors hold real_t, and each vector-scalar product is its own step.
using VU = VariantUtilityFunctions;

static const Vector3 UP(0, 1, 0);
static const Vector3 DOWN(0, -1, 0);
static const Vector3 VECTOR3_INF(Math::INF, Math::INF, Math::INF);

static Vector3 _flat(const Vector3 &p_vector) {
	return Vector3(p_vector.x, 0.0, p_vector.z);
}

static Node3D *_node3d(const Variant &p_value) {
	return Object::cast_to<Node3D>(p_value.get_validated_object());
}

// The `score` of a Spot with the Spot itself, for the sort of BotTactics._better.
struct HeroTacticsEntry {
	double score = 0.0;
	Variant spot;
};

struct HeroTacticsBetter {
	_FORCE_INLINE_ bool operator()(const HeroTacticsEntry &p_a, const HeroTacticsEntry &p_b) const {
		return p_a.score > p_b.score;
	}
};

#pragma region Setup

void HeroBotTactics::setup(Object *p_tactics, const Dictionary &p_classes) {
	ERR_FAIL_NULL(p_tactics);
	tactics_id = p_tactics->get_instance_id();
	tactics_script = p_classes.get("BotTactics", Variant());
	spot_script = p_classes.get("Spot", Variant());
	bot_pilot = p_classes.get("BotPilot", Variant());
	tuning_script = p_classes.get("BotTuning", Variant());
	level_nav = p_classes.get("LevelNav", Variant());
	doors_script = p_classes.get("BotDoors", Variant());
	heal_script = p_classes.get("BotHeal", Variant());
	smoke_script = p_classes.get("ReturnSigilFog", Variant());
	is_payload_rules.set_type(p_classes.get("PayloadRules", Variant()));
	corridor_group = p_classes.get("CORRIDOR_GROUP", StringName());
	heal_group = p_classes.get("HEAL_GROUP", StringName());
	payload_group = p_classes.get("PAYLOAD_GROUP", StringName());
	cover_none = p_classes.get("COVER_NONE", 0);
	cover_poor = p_classes.get("COVER_POOR", 1);
	spot_margin = p_classes.get("SPOT_MARGIN", 1.0);
	room_below = p_classes.get("ROOM_BELOW", 1.5);
	floor_reach = p_classes.get("FLOOR_REACH", 1.0);
	pilot_world_mask = p_classes.get("PILOT_WORLD_MASK", 1);
	ERR_FAIL_COND_MSG(tactics_script.is_null() || spot_script.is_null() || bot_pilot.is_null(), "HeroBotTactics needs the BotTactics, Spot and BotPilot scripts.");

	// The constants of the script, so a tuned constant reaches the core too.
	const Ref<Script> script = tactics_script;
	auto real = [&script](const char *p_name, double &r_value) {
		bool valid = false;
		const Variant value = script->get(StringName(p_name), &valid);
		if (valid && (value.get_type() == Variant::FLOAT || value.get_type() == Variant::INT)) {
			r_value = value;
		}
	};
	auto integer = [&script](const char *p_name, int64_t &r_value) {
		bool valid = false;
		const Variant value = script->get(StringName(p_name), &valid);
		if (valid && value.get_type() == Variant::INT) {
			r_value = value;
		}
	};
	real("GOAL_BONUS", c.goal_bonus);
	real("GOAL_PULL_CAP", c.goal_pull_cap);
	real("ALLY_REACH", c.ally_reach);
	real("PEEK_STEP", c.peek_step);
	integer("PEEK_CHECKS", c.peek_checks);
	real("DOOR_SPOT_SLACK", c.door_spot_slack);
	real("EYE_HEIGHT", c.eye_height);
	real("CHEST_HEIGHT", c.chest_height);
	integer("TOP_PICKS", c.top_picks);
	real("PICK_SOFTNESS", c.pick_softness);
	real("KEEP_BONUS", c.keep_bonus);
	real("KEEP_RADIUS", c.keep_radius);
	real("HELP_SPAN", c.help_span);
	real("HEIGHT_REACH", c.height_reach);
	real("TRAVEL_SCALE", c.travel_scale);
	real("DETOUR", c.detour);
	real("FLANK_ANGLE", c.flank_angle);
	real("GROUND_RISE", c.ground_rise);
	real("GROUND_DROP", c.ground_drop);
	real("GROUND_FLAT", c.ground_flat);
	integer("SIGHT_CHECKS", c.sight_checks);
	integer("UNITS_PER_FRAME", c.units_per_frame);
	integer("PEEK_UNITS", c.peek_units);
	integer("PICK_UNITS", c.pick_units);
	real("REACH_SLACK", c.reach_slack);
	integer("WORLD_MASK", c.world_mask);
	real("HEAL_WEIGHT", c.heal_weight);
	real("SMOKE_FEAR", c.smoke_fear);
	real("LINE_WEIGHT", c.line_weight);
	real("SAFETY_WEIGHT", c.safety_weight);
	real("DEFENSE_SIDE_DEPTH", c.defense_side_depth);
	real("LINE_DEPTH", c.line_depth);
	real("LINE_BOLDNESS", c.line_boldness);
	real("CROWDING_WEIGHT", c.crowding_weight);
	real("TRAVEL_WEIGHT", c.travel_weight);
	real("FIGHT_RANGE_WEIGHT", c.fight_range_weight);
	real("FIGHT_HEIGHT_WEIGHT", c.fight_height_weight);
	real("RANGED_HEIGHT_WEIGHT", c.ranged_height_weight);
	real("RANGED_FROM", c.ranged_from);
	real("RANGED_FULL", c.ranged_full);
	real("CAUTION_LINE_FLIP", c.caution_line_flip);
	real("FLANK_WEIGHT", c.flank_weight);
	real("RETREAT_SCALE", c.retreat_scale);
	real("SUPPORT_RANGE_WEIGHT", c.support_range_weight);
	real("ALLY_REACH_WIDTH", c.ally_reach_width);
	real("SUPPORT_LINE_WEIGHT", c.support_line_weight);
	real("HEAL_HURT_MIN", c.heal_hurt_min);
	real("FEAR_BASE", c.fear_base);
	real("FIGHT_SIGHT", c.fight_sight);
	real("FIGHT_EXPOSURE", c.fight_exposure);
	real("HURT_WARINESS", c.hurt_wariness);
	real("RETREAT_EXPOSURE", c.retreat_exposure);
	real("SUPPORT_SIGHT", c.support_sight);
	real("SUPPORT_BLIND", c.support_blind);
	real("SUPPORT_EXPOSURE", c.support_exposure);
	real("HOLD_RANGE_WEIGHT", c.hold_range_weight);
	real("HOLD_HEIGHT_WEIGHT", c.hold_height_weight);
	real("HOLD_SIGHT", c.hold_sight);
	real("HOLD_EXPOSURE", c.hold_exposure);
	real("PEEK_BONUS", c.peek_bonus);
	real("RETREAT_RANGE_SCALE", c.retreat_range_scale);
	real("RANGE_WIDTH_MIN", c.range_width_min);
	real("RANGE_WIDTH_SHARE", c.range_width_share);
	real("RANGE_FIT_MIN", c.range_fit_min);
	real("COHESION_MIN_SPREAD", c.cohesion_min_spread);
	real("COHESION_SLACK", c.cohesion_slack);
	real("RANGED_COHESION", c.ranged_cohesion);
	real("FLANK_TOLERANCE", c.flank_tolerance);
	real("DETOUR_MIN", c.detour_min);
	real("DETOUR_SLACK", c.detour_slack);
	real("SURGE_QUIT_HEALTH", c.surge_quit_health);
	real("SURGE_DEPTH", c.surge_depth);
}

#pragma endregion

#pragma region Work

bool HeroBotTactics::_start(Work &r_work) {
	Work &w = r_work;
	w.tactics = ObjectDB::get_instance(tactics_id);
	if (!w.tactics || tactics_script.is_null()) {
		return false;
	}
	w.job_ref = tactics_job.read(w.tactics);
	w.job = w.job_ref.get_validated_object();
	if (!w.job) {
		return false;
	}
	w.pilot = tactics_pilot.object(w.tactics);
	ERR_FAIL_NULL_V(w.pilot, false);
	w.body = _node3d(pilot_body.read(w.pilot));
	ERR_FAIL_NULL_V(w.body, false);
	w.tree = w.body->get_tree();
	ERR_FAIL_NULL_V(w.tree, false);
	const Ref<World3D> world = w.body->get_world_3d();
	ERR_FAIL_COND_V(world.is_null(), false);
	w.space = world->get_direct_space_state();
	ERR_FAIL_NULL_V(w.space, false);
	w.personality = pilot_personality.object(w.pilot);
	w.difficulty = pilot_difficulty.object(w.pilot);
	w.situation = pilot_situation.object(w.pilot);
	w.squad = pilot_squad.object(w.pilot);
	w.goal = pilot_goal.object(w.pilot);
	w.legs = pilot_legs.object(w.pilot);
	ERR_FAIL_COND_V(!w.personality || !w.difficulty || !w.situation || !w.goal || !w.legs, false);
	w.legs_core = Object::cast_to<HeroBotLegs>(legs_core.object(w.legs));
	w.area = pilot_area.read(w.pilot);
	w.now = bot_pilot->get(SNAME("clock"));
	w.frame = Engine::get_singleton()->get_physics_frames();

	w.mode = (int)pick_mode.integer(w.job);
	w.threat = pick_threat.vector3(w.job);
	w.ally = pick_ally.read(w.job);
	w.threats = pick_threats.read(w.job);
	w.wanted = pick_wanted.read(w.job);
	w.spots = pick_spots.read(w.job);

	w.anchor = tactics_anchor.vector3(w.tactics);
	w.spread = tactics_spread.real(w.tactics);
	w.spacing = tactics_spacing.real(w.tactics);
	w.taken = tactics_taken.read(w.tactics);
	w.door_spots = tactics_door_spots.read(w.tactics);
	w.surge_until = tactics_surge_until.real(w.tactics);
	Object *spot = tactics_spot.object(w.tactics);
	w.has_spot = spot != nullptr;
	if (spot) {
		w.spot_position = spot_position.vector3(spot);
	}

	w.goal_spot = goal_spot.vector3(w.goal);
	w.goal_reach = goal_reach.real(w.goal);
	w.goal_urgency = goal_urgency.real(w.goal);
	w.goal_pull = goal_pull.real(w.goal);
	w.goal_clear = goal_clear.real(w.goal);
	w.goal_paused = goal_paused.boolean(w.goal);
	w.goal_on_defense = goal_on_defense.boolean(w.goal);

	w.aggression = personality_aggression.real(w.personality);
	w.cohesion = personality_cohesion.real(w.personality);
	w.cover_style = personality_cover_style.integer(w.personality);
	w.caution = situation_caution.real(w.situation);
	w.cover_use = difficulty_cover_use.real(w.difficulty);
	w.smoke_users = smoke_script.is_valid() ? (int64_t)smoke_script->get(SNAME("_fog_users")) : 0;

	w.budget_frame = tactics_script->get(SNAME("_budget_frame"));
	w.budget_left = tactics_script->get(SNAME("_budget_left"));
	return true;
}

void HeroBotTactics::_close(Work &w) {
	if (w.budget_touched) {
		tactics_script->set(SNAME("_budget_frame"), w.budget_frame);
		tactics_script->set(SNAME("_budget_left"), w.budget_left);
	}
}

// BotTactics._units_left(), on the copy of the budget statics.
int64_t HeroBotTactics::_units_left(Work &w) {
	w.budget_touched = true;
	const int64_t frame = (int64_t)w.frame;
	if (frame != w.budget_frame) {
		w.budget_frame = frame;
		w.budget_left = c.units_per_frame;
	}
	return w.budget_left;
}

void HeroBotTactics::_spend(Work &w, int64_t p_units) {
	_units_left(w);
	w.budget_left -= p_units;
}

void HeroBotTactics::_finish(Work &w, const Variant &p_picked) {
	w.job->set(SNAME("picked"), p_picked);
	w.job->set(SNAME("finished_at"), w.now);
	if (p_picked.get_validated_object()) {
		w.tactics->set(SNAME("spot"), p_picked);
	}
	w.tactics->set(SNAME("_ready"), w.job_ref);
	w.tactics->set(SNAME("_job"), Variant());
}

// job.spots.sort_custom(_better): the same introsort over the same comparisons, so ties land the same.
void HeroBotTactics::_sort(Work &w) {
	const int count = w.spots.size();
	if (count == 0) {
		return;
	}
	Vector<HeroTacticsEntry> entries;
	entries.resize(count);
	HeroTacticsEntry *ptr = entries.ptrw();
	for (int i = 0; i < count; i++) {
		ptr[i].spot = w.spots[i];
		ptr[i].score = spot_score.real(ptr[i].spot.get_validated_object());
	}
	SortArray<HeroTacticsEntry, HeroTacticsBetter, true> sorter;
	sorter.sort(ptr, count);
	for (int i = 0; i < count; i++) {
		w.spots[i] = ptr[i].spot;
	}
}

// Spot.new() with its position and score, as _rough_score fills it.
Variant HeroBotTactics::_new_spot(const Vector3 &p_position, double p_score) {
	Variant spot = spot_script->call(SNAME("new"));
	Object *object = spot.get_validated_object();
	ERR_FAIL_NULL_V(object, Variant());
	object->set(SNAME("position"), p_position);
	object->set(SNAME("score"), p_score);
	return spot;
}

void HeroBotTactics::work() {
	Work w;
	if (!_start(w)) {
		return;
	}

	const int64_t first_stage = pick_stage.integer(w.job);
	const int64_t first_next = pick_next.integer(w.job);
	const int64_t first_peeks = pick_peeks.integer(w.job);
	int64_t stage = first_stage;
	int64_t next = first_next;
	int64_t peeks = first_peeks;
	bool done = false;
	while (!done && _units_left(w) > 0) {
		switch (stage) {
			case STAGE_SAMPLE: {
				if (next < w.wanted.size()) {
					const Vector3 ground = _land(w, w.wanted[next]);
					next += 1;
					_spend(w, 1);
					if (ground == VECTOR3_INF) {
						continue;
					}
					double score = 0.0;
					if (_rough_score(w, ground, score)) {
						w.spots.push_back(_new_spot(ground, score));
					}
					continue;
				}
				if (w.spots.is_empty()) {
					_finish(w, Variant());
					done = true;
					break;
				}
				_sort(w);
				if (w.spots.size() > c.sight_checks) {
					w.spots.resize((int)c.sight_checks);
				}
				next = 0;
				stage = STAGE_SIGHT;
			} break;
			case STAGE_SIGHT: {
				if (next < w.spots.size()) {
					_sight_score(w, w.spots[(int)next].get_validated_object());
					next += 1;
					_spend(w, (int64_t)w.threats.size() + 1);
					continue;
				}
				_sort(w);
				next = 0;
				stage = STAGE_PICK;
				const bool peeks_too = w.mode == MODE_FIGHT || w.mode == MODE_HOLD;
				if (peeks_too && w.cover_style != cover_none) {
					stage = STAGE_PEEK;
				}
			} break;
			case STAGE_PEEK: {
				if (next < w.spots.size() && peeks < c.peek_checks) {
					Object *candidate = w.spots[(int)next].get_validated_object();
					next += 1;
					if (!spot_sight.boolean(candidate)) {
						continue;
					}
					peeks += 1;
					_find_peek(w, candidate);
					_spend(w, c.peek_units);
					continue;
				}
				_sort(w);
				stage = STAGE_PICK;
			} break;
			case STAGE_PICK: {
				_spend(w, c.pick_units);
				_finish(w, _pick(w));
				done = true;
			} break;
			default: {
				// A stage the script does not know: its match runs no branch and spins. Stop instead.
				ERR_PRINT("HeroBotTactics: unknown pick stage.");
				done = true;
			} break;
		}
	}

	if (stage != first_stage) {
		w.job->set(SNAME("stage"), stage);
	}
	if (next != first_next) {
		w.job->set(SNAME("next"), next);
	}
	if (peeks != first_peeks) {
		w.job->set(SNAME("peeks"), peeks);
	}
	_close(w);
}

#pragma endregion

#pragma region Stages

Vector3 HeroBotTactics::_land(Work &w, const Vector3 &p_point) {
	const Vector3 ground = _ground(w, p_point);
	if (ground == VECTOR3_INF || !_allows(w, ground)) {
		return VECTOR3_INF;
	}

	// Transit corridors stay shut for most of a round, so only a transit walk picks a spot there.
	if (!w.goal_paused && _in_corridor(w, ground)) {
		return VECTOR3_INF;
	}

	if (w.goal_clear > 0.0 && (double)_flat(ground - w.goal_spot).length() < w.goal_clear) {
		return VECTOR3_INF;
	}

	if (_walk_blocked(w, ground) || _avoids(w, ground)) {
		return VECTOR3_INF;
	}

	if (_walls_off(w, ground)) {
		return VECTOR3_INF;
	}

	return ground;
}

bool HeroBotTactics::_rough_score(Work &w, const Vector3 &p_point, double &r_score) {
	const Vector3 threat = w.threat;
	const double distance = _flat(p_point - threat).length();
	double score = 0.0;
	switch (w.mode) {
		case MODE_FIGHT: {
			const double caution = w.caution;
			const double far = (double)_fight_range(w).y * _tuning(w).caution_range;
			double wanted = VU::lerpf(_preferred_range(w, w.mode), far, caution);
			if (_surging(w)) {
				wanted = _fight_range(w).x;
				score += _lead(w, p_point, threat) * _tuning(w).surge_front;
			}

			score += _range_fit(distance, wanted, _range_width(w)) * c.fight_range_weight;
			score += _height(p_point, threat) * (c.fight_height_weight + c.ranged_height_weight * _ranged(w));
			score += _front(w, p_point, threat) * c.line_weight * (1.0 - c.caution_line_flip * caution);
			score += _flank(w, p_point, threat) * c.flank_weight * (1.0 - caution);
			score += _help_score(w, p_point);
		} break;
		case MODE_RETREAT: {
			score += VU::clampf(distance / c.retreat_scale, 0.0, 1.0);
			score += _cohesion(w, p_point) * _tuning(w).retreat_cohesion;
			if (!w.safe_ready) {
				w.safe_ready = true;
				w.safe = w.pilot->call(SNAME("safe_point"));
			}
			score -= (double)_flat(p_point - w.safe).length() / c.retreat_scale * c.safety_weight;
		} break;
		case MODE_SUPPORT: {
			Node3D *ally = _node3d(w.ally);
			if (!ally) {
				return false;
			}

			const double ally_gap = p_point.distance_to(ally->get_global_position());
			score += _range_fit(ally_gap, c.ally_reach, c.ally_reach_width) * c.support_range_weight;
			score += _front(w, p_point, threat) * c.support_line_weight;
		} break;
		case MODE_HOLD: {
			score += _range_fit(distance, _preferred_range(w, w.mode), _range_width(w)) * c.hold_range_weight;
			score += _height(p_point, threat) * c.hold_height_weight;
		} break;
		default:
			break;
	}

	if (w.mode != MODE_RETREAT) {
		score += _objective(w, p_point);
	}

	// A hurt bot likes allied healing on the floor, and nobody likes standing in enemy smoke.
	const double hurt = 1.0 - _health(w);
	if (hurt > c.heal_hurt_min && _in_heal_zone(w, p_point)) {
		score += hurt * c.heal_weight;
	}

	if (_in_enemy_smoke(w, p_point)) {
		score -= c.smoke_fear * (c.fear_base - w.aggression);
	}

	const double danger = _spawn_danger(w, p_point);
	if (danger > 0.0) {
		const double fear = _tuning(w).spawn_fear * (c.fear_base - w.aggression);
		score -= danger * fear * (1.0 + hurt);
	}

	const Tuning &tuning = _tuning(w);
	double stay = tuning.cohesion_weight * (1.0 + w.caution * tuning.caution_cohesion);
	if (w.mode == MODE_FIGHT && _surging(w)) {
		stay *= tuning.surge_cohesion;
	}

	// A ranged kit fights from its own angle, not from inside the pack.
	if (w.mode == MODE_FIGHT) {
		stay *= VU::lerpf(1.0, c.ranged_cohesion, _ranged(w));
	}

	score += _cohesion(w, p_point) * stay * w.cohesion;
	score -= _defense_side(w, p_point);
	score -= _crowding(w, p_point) * c.crowding_weight;
	if (w.mode != MODE_HOLD) {
		score -= (double)w.body->get_global_position().distance_to(p_point) / c.travel_scale * c.travel_weight;
	}

	if (w.has_spot && (double)w.spot_position.distance_to(p_point) <= c.keep_radius) {
		score += c.keep_bonus;
	}

	if (_is_door_spot(w, p_point)) {
		score += tuning.door_spot_bonus;
	}

	r_score = score;
	return true;
}

void HeroBotTactics::_sight_score(Work &w, Object *p_candidate) {
	ERR_FAIL_NULL(p_candidate);
	const Vector3 point = spot_position.vector3(p_candidate);
	const bool sight = _sees(w, point, w.threats[0]);
	int64_t exposure = sight ? 1 : 0;
	for (int index = 1; index < w.threats.size(); index++) {
		if (_sees(w, point, w.threats[index])) {
			exposure += 1;
		}
	}

	const double health = _health(w);
	double score = spot_score.real(p_candidate);
	switch (w.mode) {
		case MODE_FIGHT: {
			score += sight ? c.fight_sight : 0.0;
			const double wary = (1.0 + (1.0 - health) * c.hurt_wariness) * (1.0 + w.caution);
			score -= VU::maxf((double)(exposure - 1), 0.0) * c.fight_exposure * wary;
		} break;
		case MODE_RETREAT: {
			score -= (double)exposure * c.retreat_exposure;
		} break;
		case MODE_SUPPORT: {
			Node3D *ally = _node3d(w.ally);
			const bool sees_ally = ally && _sees(w, point, ally->get_global_position());
			score += sees_ally ? c.support_sight : c.support_blind;
			score -= (double)exposure * c.support_exposure;
		} break;
		case MODE_HOLD: {
			score += sight ? c.hold_sight : 0.0;
			score -= VU::maxf((double)(exposure - 1), 0.0) * c.hold_exposure;
		} break;
		default:
			break;
	}

	// A wary bot keeps out of the scope line of a Sniper whose lens glinted at the bot.
	const Vector3 lens = _sniper_lane(w);
	if (lens != VECTOR3_INF && _clear_line(w, point + UP * (real_t)c.eye_height, lens)) {
		score -= _tuning(w).glint_exposure;
	}

	p_candidate->set(SNAME("sight"), sight);
	p_candidate->set(SNAME("score"), score);
}

void HeroBotTactics::_find_peek(Work &w, Object *p_candidate) {
	ERR_FAIL_NULL(p_candidate);
	const Vector3 position = spot_position.vector3(p_candidate);
	const Vector3 door_cover = _door_cover(w, position, w.threat);
	if (door_cover != VECTOR3_INF) {
		const double score = spot_score.real(p_candidate) + (c.peek_bonus * w.cover_use + _tuning(w).door_cover_bonus);
		p_candidate->set(SNAME("cover"), door_cover);
		p_candidate->set(SNAME("score"), score);
		return;
	}

	const bool poor = w.cover_style == cover_poor;
	const Vector3 away = _flat(position - w.threat);
	if ((double)away.length_squared() < 0.0001) {
		return;
	}

	const Vector3 right = UP.cross(away.normalized());
	static const double SIDES[2] = { 1.0, -1.0 };
	for (const double side : SIDES) {
		const Vector3 step = _ground(w, position + right * (real_t)side * (real_t)c.peek_step);
		if (step == VECTOR3_INF || !_allows(w, step)) {
			continue;
		}

		if (!poor && _sees(w, step, w.threat)) {
			continue;
		}

		const double score = spot_score.real(p_candidate) + c.peek_bonus * w.cover_use;
		p_candidate->set(SNAME("cover"), step);
		p_candidate->set(SNAME("score"), score);
		break;
	}
}

Variant HeroBotTactics::_pick(Work &w) {
	const int count = (int)MIN((int64_t)w.spots.size(), c.top_picks);
	ERR_FAIL_COND_V(count <= 0, Variant());
	LocalVector<Variant> pool;
	LocalVector<float> weights;
	pool.resize(count);
	weights.resize(count);
	for (int index = 0; index < count; index++) {
		pool[index] = w.spots[index];
	}
	const double best = spot_score.real(pool[0].get_validated_object());
	double total = 0.0;
	for (int index = 0; index < count; index++) {
		const double weight = VU::pow(0.5, (best - spot_score.real(pool[index].get_validated_object())) / c.pick_softness);
		weights[index] = (float)weight;
		total += weight;
	}

	int rolled = 0;
	double roll = VU::randf() * total;
	for (int index = 0; index < count; index++) {
		roll -= (double)weights[index];
		if (roll <= 0.0) {
			rolled = index;
			break;
		}
	}

	if (!_detour(w, spot_position.vector3(pool[rolled].get_validated_object()))) {
		return pool[rolled];
	}

	for (int index = 0; index < count; index++) {
		if (index != rolled && !_detour(w, spot_position.vector3(pool[index].get_validated_object()))) {
			return pool[index];
		}
	}

	return w.spots[0];
}

#pragma endregion

#pragma region Score

// BotTuning.current(): the loaded tuning, the same object every call once loaded.
const HeroBotTactics::Tuning &HeroBotTactics::_tuning(Work &w) {
	if (w.tuning_ready) {
		return w.tuning;
	}
	w.tuning_ready = true;
	Object *tuning = nullptr;
	if (tuning_script.is_valid()) {
		tuning = tuning_script->get(SNAME("_current")).get_validated_object();
		if (!tuning) {
			tuning = tuning_script->call(SNAME("current")).get_validated_object();
		}
	}
	ERR_FAIL_NULL_V(tuning, w.tuning);
	Tuning &t = w.tuning;
	t.caution_range = tuning_caution_range.real(tuning);
	t.surge_front = tuning_surge_front.real(tuning);
	t.retreat_cohesion = tuning_retreat_cohesion.real(tuning);
	t.spawn_fear = tuning_spawn_fear.real(tuning);
	t.cohesion_weight = tuning_cohesion_weight.real(tuning);
	t.caution_cohesion = tuning_caution_cohesion.real(tuning);
	t.surge_cohesion = tuning_surge_cohesion.real(tuning);
	t.door_spot_bonus = tuning_door_spot_bonus.real(tuning);
	t.call_pull = tuning_call_pull.real(tuning);
	t.defense_side_margin = tuning_defense_side_margin.real(tuning);
	t.defense_side_weight = tuning_defense_side_weight.real(tuning);
	t.spawn_danger_meters = tuning_spawn_danger_meters.real(tuning);
	t.glint_exposure = tuning_glint_exposure.real(tuning);
	t.door_cover_bonus = tuning_door_cover_bonus.real(tuning);
	t.door_peek_reach = tuning_door_peek_reach.real(tuning);
	return w.tuning;
}

// pilot.fight_range(): the plan's band, or the ultimate's while it runs. Asked once per call.
Vector2 HeroBotTactics::_fight_range(Work &w) {
	if (!w.band_ready) {
		w.band_ready = true;
		w.band = w.pilot->call(SNAME("fight_range"));
	}
	return w.band;
}

// pilot.body.health_fraction(), asked once per call.
double HeroBotTactics::_health(Work &w) {
	if (!w.health_ready) {
		w.health_ready = true;
		w.health = w.body->call(SNAME("health_fraction"));
	}
	return w.health;
}

bool HeroBotTactics::_surging(Work &w) {
	if (w.now >= w.surge_until) {
		return false;
	}
	return _health(w) >= c.surge_quit_health;
}

double HeroBotTactics::_preferred_range(Work &w, int p_mode) {
	const Vector2 band = _fight_range(w);
	if (p_mode == MODE_RETREAT) {
		return (double)band.y * c.retreat_range_scale;
	}
	return VU::lerpf(band.y, band.x, w.aggression);
}

double HeroBotTactics::_range_width(Work &w) {
	const Vector2 band = _fight_range(w);
	return VU::maxf(c.range_width_min, ((double)band.y - (double)band.x) * c.range_width_share);
}

double HeroBotTactics::_range_fit(double p_distance, double p_wanted, double p_width) const {
	const double gap = (p_distance - p_wanted) / VU::maxf(p_width, c.range_fit_min);
	return VU::exp(-gap * gap);
}

double HeroBotTactics::_height(const Vector3 &p_point, const Vector3 &p_threat) const {
	return VU::clampf(((double)p_point.y - (double)p_threat.y) / c.height_reach, -1.0, 1.0);
}

// _help(): pilot.help_target() is the ally while helping() holds.
double HeroBotTactics::_help_score(Work &w, const Vector3 &p_point) {
	if (!w.help_ready) {
		w.help_ready = true;
		Node3D *help = _node3d(pilot_help.read(w.pilot));
		if (help && !hero_is_dead.boolean(help) && w.now < pilot_help_until.real(w.pilot)) {
			w.help = help;
		}
	}
	if (!w.help) {
		return 0.0;
	}
	const double gap = p_point.distance_to(w.help->get_global_position());
	return -VU::clampf(gap / c.help_span, 0.0, 1.0) * _tuning(w).call_pull;
}

double HeroBotTactics::_cohesion(Work &w, const Vector3 &p_point) const {
	if (w.anchor == VECTOR3_INF) {
		return 0.0;
	}
	const double wanted = w.spread;
	const double gap = VU::maxf(VU::absf((double)p_point.distance_to(w.anchor) - wanted) - c.cohesion_slack, 0.0);
	return -VU::clampf(gap / VU::maxf(wanted, c.cohesion_min_spread), 0.0, 1.0);
}

double HeroBotTactics::_ranged(Work &w) {
	return VU::clampf(VU::inverse_lerp(c.ranged_from, c.ranged_full, _fight_range(w).y), 0.0, 1.0);
}

double HeroBotTactics::_front(Work &w, const Vector3 &p_point, const Vector3 &p_threat) {
	if (w.anchor == VECTOR3_INF) {
		return 0.0;
	}
	const Vector3 forward = _flat(p_threat - w.anchor);
	if ((double)forward.length_squared() < 0.01) {
		return 0.0;
	}
	const double along = _flat(p_point - w.anchor).dot(forward.normalized());
	if (!w.line_ready) {
		w.line_ready = true;
		w.line = plan_line.real(pilot_plan.object(w.pilot));
	}
	const double wish = w.line + (w.aggression - 0.5) * c.line_boldness;
	return VU::clampf(along / c.line_depth, -1.0, 1.0) * VU::clampf(wish, -1.0, 1.0);
}

double HeroBotTactics::_lead(Work &w, const Vector3 &p_point, const Vector3 &p_threat) const {
	Vector3 anchor = w.anchor;
	if (anchor == VECTOR3_INF) {
		anchor = w.body->get_global_position();
	}
	const Vector3 forward = _flat(p_threat - anchor);
	if ((double)forward.length_squared() < 0.01) {
		return 0.0;
	}
	const double along = _flat(p_point - anchor).dot(forward.normalized());
	return VU::clampf(along / c.surge_depth, -1.0, 1.0);
}

double HeroBotTactics::_flank(Work &w, const Vector3 &p_point, const Vector3 &p_threat) {
	if (!w.flanker_ready) {
		w.flanker_ready = true;
		w.flanker = w.squad && squad_flanker.object(w.squad) == w.pilot;
	}
	if (!w.flanker) {
		return 0.0;
	}
	if (w.anchor == VECTOR3_INF) {
		return 0.0;
	}
	const Vector3 squad_side = _flat(w.anchor - p_threat);
	const Vector3 own_side = _flat(p_point - p_threat);
	if ((double)squad_side.length_squared() < 0.01 || (double)own_side.length_squared() < 0.01) {
		return 0.0;
	}
	const double angle = VU::rad_to_deg(squad_side.angle_to(own_side));
	return VU::clampf(1.0 - VU::absf(angle - c.flank_angle) / c.flank_tolerance, -1.0, 1.0);
}

// _objective() with BotObjective.holds().
double HeroBotTactics::_objective(Work &w, const Vector3 &p_point) const {
	if (w.goal_spot == VECTOR3_INF || w.goal_urgency <= 0.0) {
		return 0.0;
	}
	const Vector2 flat((real_t)((double)p_point.x - (double)w.goal_spot.x), (real_t)((double)p_point.z - (double)w.goal_spot.z));
	if ((double)flat.length() <= w.goal_reach) {
		return c.goal_bonus * w.goal_urgency * w.goal_pull;
	}
	const double gap = (double)_flat(p_point - w.goal_spot).length() - w.goal_reach;
	return -VU::minf(gap / c.travel_scale, c.goal_pull_cap) * w.goal_urgency * w.goal_pull;
}

// _defense_side(), with PayloadRules.active() as the first node of the payload group.
double HeroBotTactics::_defense_side(Work &w, const Vector3 &p_point) {
	if (!w.goal_on_defense) {
		return 0.0;
	}
	if (!w.payload_ready) {
		w.payload_ready = true;
		Node *first = w.tree->get_first_node_in_group(payload_group);
		w.payload = is_payload_rules.test(first) ? first : nullptr;
	}
	if (!w.payload) {
		return 0.0;
	}
	const Tuning &tuning = _tuning(w);
	const double meters = w.payload->call(SNAME("meters_of"), p_point);
	const double behind = payload_progress.real(w.payload) - meters - tuning.defense_side_margin;
	if (behind <= 0.0) {
		return 0.0;
	}
	return VU::clampf(behind / c.defense_side_depth, 0.0, 1.0) * tuning.defense_side_weight;
}

double HeroBotTactics::_crowding(Work &w, const Vector3 &p_point) const {
	double crowding = 0.0;
	const int count = w.taken.size();
	const Vector3 *taken = w.taken.ptr();
	for (int i = 0; i < count; i++) {
		const double gap = p_point.distance_to(taken[i]);
		if (gap < w.spacing) {
			crowding += 1.0 - gap / w.spacing;
		}
	}
	return crowding;
}

bool HeroBotTactics::_is_door_spot(Work &w, const Vector3 &p_point) const {
	const double slack = c.door_spot_slack * c.door_spot_slack;
	const int count = w.door_spots.size();
	const Vector3 *spots = w.door_spots.ptr();
	for (int i = 0; i < count; i++) {
		if ((double)_flat(spots[i] - p_point).length_squared() < slack) {
			return true;
		}
	}
	return false;
}

// pilot.spawn_danger() with BotPilot.enemy_spawn_gap(): the active rooms come from BotPilot._active_zones(),
// read from its statics once filled this physics frame.
double HeroBotTactics::_spawn_danger(Work &w, const Vector3 &p_point) {
	const double reach = _tuning(w).spawn_danger_meters;
	if (reach <= 0.0) {
		return 0.0;
	}
	if (!w.zones_ready) {
		w.zones_ready = true;
		if ((int64_t)bot_pilot->get(SNAME("_zones_frame")) == (int64_t)w.frame) {
			w.zones = bot_pilot->get(SNAME("_zones"));
		} else {
			w.zones = bot_pilot->call(SNAME("_active_zones"), w.tree);
		}
		w.home_team = w.body->call(SNAME("home_team"));
	}
	double nearest = Math::INF;
	for (int i = 0; i < w.zones.size(); i++) {
		Node3D *zone = _node3d(w.zones[i]);
		ERR_CONTINUE(!zone);
		if (zone_team.integer(zone) == w.home_team) {
			continue;
		}
		const Vector3 local = zone->to_local(p_point);
		const Vector3 size = zone_size.vector3(zone);
		const double out_x = VU::maxf(VU::absf(local.x) - (double)size.x * 0.5, 0.0);
		const double out_z = VU::maxf(VU::absf(local.z) - (double)size.z * 0.5, 0.0);
		nearest = VU::minf(nearest, Vector2((real_t)out_x, (real_t)out_z).length());
	}
	return VU::clampf(1.0 - nearest / reach, 0.0, 1.0);
}

// BotHeal.in_zone(): nothing heals with no zone in the group; else the script answers.
bool HeroBotTactics::_in_heal_zone(Work &w, const Vector3 &p_point) {
	if (heal_script.is_null() || w.tree->get_node_count_in_group(heal_group) == 0) {
		return false;
	}
	return heal_script->call(SNAME("in_zone"), w.body, p_point).booleanize();
}

// pilot.in_enemy_smoke(): false at once while no cloud lives; else the pilot answers.
bool HeroBotTactics::_in_enemy_smoke(Work &w, const Vector3 &p_point) {
	if (w.smoke_users <= 0) {
		return false;
	}
	return w.pilot->call(SNAME("in_enemy_smoke"), p_point).booleanize();
}

#pragma endregion

#pragma region Queries

Vector3 HeroBotTactics::_ground(Work &w, const Vector3 &p_point) const {
	PhysicsDirectSpaceState3D::RayParameters params;
	params.from = p_point + UP * (real_t)c.ground_rise;
	params.to = p_point + DOWN * (real_t)c.ground_drop;
	params.collision_mask = (uint32_t)c.world_mask;
	PhysicsDirectSpaceState3D::RayResult hit;
	if (!w.space->intersect_ray(params, hit)) {
		return VECTOR3_INF;
	}
	if ((double)hit.normal.y < c.ground_flat) {
		return VECTOR3_INF;
	}
	return hit.position;
}

// pilot.allows(point) with its default margin.
bool HeroBotTactics::_allows(Work &w, const Vector3 &p_point) {
	if (!w.area.is_valid()) {
		return true;
	}
	return w.area.call(p_point, spot_margin).booleanize();
}

// LevelNav.in_corridor() with TransitLeg.contains(): the point in the leg's frame inside any of its boxes.
bool HeroBotTactics::_in_corridor(Work &w, const Vector3 &p_point) {
	if (!w.corridors_ready) {
		w.corridors_ready = true;
		SceneTree *tree = Object::cast_to<SceneTree>(OS::get_singleton()->get_main_loop());
		if (tree && corridor_group != StringName()) {
			const Vector<Node *> legs = tree->get_nodes_in_group(corridor_group);
			for (Node *node : legs) {
				Node3D *leg = Object::cast_to<Node3D>(node);
				if (leg) {
					w.corridors.push_back(leg);
					w.corridor_boxes.push_back(corridor_areas.read(leg));
				}
			}
		}
	}
	for (int i = 0; i < w.corridors.size(); i++) {
		const Vector3 local = w.corridors[i]->to_local(p_point);
		const Array &areas = w.corridor_boxes[i];
		for (int j = 0; j < areas.size(); j++) {
			const AABB box = areas[j];
			if (box.has_point(local)) {
				return true;
			}
		}
	}
	return false;
}

// pilot.walk_blocked(): the shut rooms of the bot's team layer, read from LevelNav._shut_rooms.
bool HeroBotTactics::_walk_blocked(Work &w, const Vector3 &p_point) {
	if (!w.rooms_ready) {
		w.rooms_ready = true;
		if (level_nav.is_valid()) {
			const Variant layer = level_nav->call(SNAME("team_layer"), hero_team.read(w.body));
			const Dictionary shut = level_nav->get(SNAME("_shut_rooms"));
			const Variant found = shut.get(layer, Variant());
			if (found.get_type() == Variant::ARRAY) {
				w.shut_rooms = found;
			}
		}
	}
	for (int i = 0; i < w.shut_rooms.size(); i++) {
		Node3D *zone = _node3d(w.shut_rooms[i]);
		if (!zone) {
			continue;
		}
		if (_in_room(zone, p_point) && !_in_room(zone, w.body->get_global_position())) {
			return true;
		}
	}
	return false;
}

// BotPilot._in_room().
bool HeroBotTactics::_in_room(Node3D *p_zone, const Vector3 &p_point) {
	const Vector3 local = p_zone->to_local(p_point);
	const Vector3 size = zone_size.vector3(p_zone);
	if (VU::absf(local.x) > (double)size.x * 0.5 || VU::absf(local.z) > (double)size.z * 0.5) {
		return false;
	}
	return (double)local.y >= -room_below && (double)local.y <= (double)size.y;
}

// pilot.legs.avoids(): the native legs answer straight.
bool HeroBotTactics::_avoids(Work &w, const Vector3 &p_point) {
	if (w.legs_core) {
		return w.legs_core->avoids(p_point);
	}
	return w.legs->call(SNAME("avoids"), p_point).booleanize();
}

// BotDoors.walls_off(): the keep rooms of the standing doors, read from the statics once filled this frame.
bool HeroBotTactics::_walls_off(Work &w, const Vector3 &p_point) {
	if (doors_script.is_null()) {
		return false;
	}
	if (!w.keep_rooms_ready) {
		w.keep_rooms_ready = true;
		if ((int64_t)doors_script->get(SNAME("_frame")) == (int64_t)w.frame) {
			w.keep_rooms = doors_script->get(SNAME("_rooms"));
		} else {
			w.keep_rooms = doors_script->call(SNAME("rooms"), w.tree);
		}
	}
	for (int i = 0; i < w.keep_rooms.size(); i++) {
		Object *room = w.keep_rooms[i].get_validated_object();
		ERR_CONTINUE(!room);
		if ((double)p_point.y > keep_room_top.real(room) || (double)p_point.y < (double)keep_room_center.vector3(room).y - floor_reach) {
			continue;
		}
		if (room->call(SNAME("holds"), p_point).booleanize()) {
			return true;
		}
	}
	return false;
}

bool HeroBotTactics::_sees(Work &w, const Vector3 &p_point, const Vector3 &p_threat) {
	const Vector3 eye = p_point + UP * (real_t)c.eye_height;
	const Vector3 chest = p_threat + UP * (real_t)c.chest_height;
	return _clear_line(w, eye, chest);
}

// pilot.clear_line(): smoke (asked only while a cloud lives), planted doors, then the world ray.
bool HeroBotTactics::_clear_line(Work &w, const Vector3 &p_from, const Vector3 &p_to) {
	if (w.smoke_users > 0 && smoke_script->call(SNAME("conceals_view"), w.body, p_from, p_to).booleanize()) {
		return false;
	}
	if (doors_script.is_valid()) {
		if (!w.doors_ready) {
			w.doors_ready = true;
			if ((int64_t)doors_script->get(SNAME("_frame")) == (int64_t)w.frame) {
				w.doors = doors_script->get(SNAME("_doors"));
			} else {
				w.doors = doors_script->call(SNAME("planted"), w.tree);
			}
		}
		for (int i = 0; i < w.doors.size(); i++) {
			Object *door = w.doors[i].get_validated_object();
			if (door && door->call(SNAME("blocks_line"), p_from, p_to).booleanize()) {
				return false;
			}
		}
	}
	PhysicsDirectSpaceState3D::RayParameters params;
	params.from = p_from;
	params.to = p_to;
	params.collision_mask = (uint32_t)pilot_world_mask;
	PhysicsDirectSpaceState3D::RayResult hit;
	return !w.space->intersect_ray(params, hit);
}

// pilot.sniper_lane().
Vector3 HeroBotTactics::_sniper_lane(Work &w) {
	if (!w.lens_ready) {
		w.lens_ready = true;
		w.lens = VECTOR3_INF;
		if (pilot_glint_wary.boolean(w.pilot) && w.now < pilot_glint_until.real(w.pilot)) {
			Object *sniper = pilot_glint_sniper.object(w.pilot);
			if (sniper && !hero_is_dead.boolean(sniper)) {
				w.lens = pilot_glint_lens.vector3(w.pilot);
			}
		}
	}
	return w.lens;
}

Vector3 HeroBotTactics::_door_cover(Work &w, const Vector3 &p_point, const Vector3 &p_threat) {
	const double reach = _tuning(w).door_peek_reach;
	if (doors_script.is_null()) {
		return VECTOR3_INF;
	}
	if (!w.standing_ready) {
		w.standing_ready = true;
		if ((int64_t)doors_script->get(SNAME("_frame")) == (int64_t)w.frame) {
			w.standing = doors_script->get(SNAME("_standing"));
		} else {
			w.standing = doors_script->call(SNAME("standing"), w.tree);
		}
	}
	for (int i = 0; i < w.standing.size(); i++) {
		const Variant door = w.standing[i];
		if (!doors_script->call(SNAME("shelters"), door, w.body).booleanize()) {
			continue;
		}
		Node3D *node = _node3d(door);
		ERR_CONTINUE(!node);
		if ((double)_flat(node->get_global_position() - p_point).length() > reach) {
			continue;
		}
		const Vector3 behind = doors_script->call(SNAME("cover_spot"), door, p_threat);
		if (behind == VECTOR3_INF) {
			continue;
		}
		const Vector3 ground = _ground(w, behind);
		if (ground == VECTOR3_INF || !_allows(w, ground)) {
			continue;
		}
		if (!_sees(w, ground, p_threat)) {
			return ground;
		}
	}
	return VECTOR3_INF;
}

bool HeroBotTactics::_detour(Work &w, const Vector3 &p_point) {
	const double straight = w.body->get_global_position().distance_to(p_point);
	if (straight < c.detour_min) {
		return false;
	}
	const RID map = w.body->get_world_3d()->get_navigation_map();
	if (NavigationServer3D::get_singleton()->map_get_iteration_id(map) == 0) {
		return false;
	}

	// A walk past the detour length counts as a detour, so the search stops there.
	const double longest = straight * c.detour + c.detour_slack;
	PackedVector3Array path;
	if (w.legs_core) {
		path = w.legs_core->probe_path(p_point, longest + c.reach_slack);
	} else {
		path = w.legs->call(SNAME("probe_path"), p_point, longest + c.reach_slack);
	}
	if (path.size() < 2) {
		return true;
	}
	if ((double)_flat(path[path.size() - 1] - p_point).length() > c.reach_slack) {
		return true;
	}
	double length = 0.0;
	for (int index = 1; index < path.size(); index++) {
		length += path[index - 1].distance_to(path[index]);
	}
	return length > longest;
}

#pragma endregion

void HeroBotTactics::_bind_methods() {
	ClassDB::bind_method(D_METHOD("setup", "tactics", "classes"), &HeroBotTactics::setup);
	ClassDB::bind_method(D_METHOD("work"), &HeroBotTactics::work);
}
