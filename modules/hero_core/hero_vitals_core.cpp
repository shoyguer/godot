/**************************************************************************/
/*  hero_vitals_core.cpp                                                  */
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

#include "hero_vitals_core.h"

#include "hero_body_core.h"

#include "core/config/engine.h"
#include "core/object/class_db.h"
#include "core/templates/local_vector.h"
#include "core/variant/variant_utility.h"
#include "scene/main/multiplayer_api.h"
#include "scene/main/node.h"
#include "scene/main/scene_tree.h"

// GDScript `float` values are doubles; the scalar helpers are the ones the GDScript utilities call.
using VU = VariantUtilityFunctions;

static Variant _script_const(const Ref<Script> &p_script, const StringName &p_name, const Variant &p_default) {
	if (p_script.is_null()) {
		return p_default;
	}
	bool valid = false;
	const Variant value = p_script->get(p_name, &valid);
	return valid ? value : p_default;
}

void HeroVitalsCore::setup(Object *p_character, const Dictionary &p_classes) {
	ERR_FAIL_NULL_MSG(p_character, "HeroVitalsCore needs the Character body.");
	character_id = p_character->get_instance_id();
	character_script = p_classes.get("Character", Variant());
	health_script = p_classes.get("HealthComponent", Variant());
	status_script = p_classes.get("StatusContainer", Variant());
	combat_tick_script = p_classes.get("CombatTick", Variant());
	practice_rules = p_classes.get("PracticeRules", Variant());
	character_gd = hero_gdscript(character_script);
	health_gd = hero_gdscript(health_script);
	status_gd = hero_gdscript(status_script);
	combat_tick_gd = hero_gdscript(combat_tick_script);
	solo_team_base = p_classes.get("solo_team_base", 1000);
	team_a = p_classes.get("team_a", 0);
	players_group = p_classes.get("players_group", StringName("match_players"));
	critical_health = _script_const(character_script, "CRITICAL_HEALTH", 0.25);
	white_regen_ratio = _script_const(health_script, "WHITE_REGEN_RATIO", 0.04);
	regen_health_ratio = _script_const(health_script, "REGEN_HEALTH_RATIO", 0.08);

	exclude_groups.clear();
	exclude_scripts.clear();
	const Array groups = p_classes.get("exclude_groups", Array());
	for (int i = 0; i < groups.size(); i++) {
		const Array pair = groups[i];
		ERR_CONTINUE(pair.size() != 2);
		exclude_groups.push_back(pair[0]);
		exclude_scripts.push_back(pair[1]);
	}
}

Object *HeroVitalsCore::_character() const {
	return ObjectDB::get_instance(character_id);
}

// A plain script variable written only when the script would change it: the same value written again
// changes nothing a plain variable (no setter) shows.
void HeroVitalsCore::_write(Object *p_object, const StringName &p_name, const Variant &p_value, const Variant &p_now) {
	if (p_value != p_now || p_value.get_type() != p_now.get_type()) {
		p_object->set(p_name, p_value);
	}
}

// `player.health` and `player.regenerative_health`: on a Character the getter reads the pool of the
// spawned hero (body.health if body else null); any other script answers itself.
Object *HeroVitalsCore::_pool_of(Object *p_player, HeroField &p_field) {
	if (!p_player) {
		return nullptr;
	}
	if (!hero_is_script(p_player, character_script)) {
		return p_player->get(p_field.get_name()).get_validated_object();
	}
	Object *hero = f_body.read_object(p_player);
	return hero ? p_field.read_object(hero) : nullptr;
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// HealthComponent.tick()

// HealthComponent._is_authority(): no peer, or the body's own peer.
bool HeroVitalsCore::_is_authority(Object *p_health, Object *p_player) {
	if (!o_hc_is_authority.is_base(p_health, health_gd)) {
		return p_health->call(o_hc_is_authority.get_method());
	}
	Node *node = Object::cast_to<Node>(p_player);
	if (!node) {
		return false;
	}
	// A body out of the tree has no multiplayer: the script stops on the null there, so nothing ticks.
	Ref<MultiplayerAPI> multiplayer = node->get_multiplayer();
	if (multiplayer.is_null()) {
		return false;
	}
	if (multiplayer->get_multiplayer_peer().is_null()) {
		return true;
	}
	return node->is_multiplayer_authority();
}

// Character.is_puppeted(): marionette != null and marionette.puppeteer_peer != 0.
bool HeroVitalsCore::_is_puppeted(Object *p_player) {
	if (!o_is_puppeted.is_base(p_player, character_gd)) {
		return p_player->call(o_is_puppeted.get_method());
	}
	Object *marionette = f_marionette.read_object(p_player);
	return marionette && (int64_t)f_puppeteer_peer.read(marionette) != 0;
}

void HeroVitalsCore::_tick_heal_reduction(Object *p_health, double p_delta) {
	if (!o_hc_tick_heal_reduction.is_base(p_health, health_gd)) {
		p_health->call(o_hc_tick_heal_reduction.get_method(), p_delta);
		return;
	}
	const double left = f_heal_reduce_left.read(p_health);
	if (left <= 0.0) {
		return;
	}
	p_health->set(SNAME("_heal_reduce_left"), VU::maxf(left - p_delta, 0.0));
}

// The common case, no overshield holds and no chunks, natively; any overshield runs the script.
void HeroVitalsCore::_tick_overshield(Object *p_health, Object *p_player, double p_delta) {
	if (!o_hc_tick_overshield.is_base(p_health, health_gd)) {
		p_health->call(o_hc_tick_overshield.get_method(), p_delta);
		return;
	}
	const Dictionary holds = f_overshield_holds.read(p_health);
	const Array chunks = f_overshield_chunks.read(p_health);
	if (!holds.is_empty() || !chunks.is_empty()) {
		p_health->call(o_hc_tick_overshield.get_method(), p_delta);
		return;
	}

	// _prune_overshield_holds() has nothing to prune; with no chunk the overshield drops to 0.
	if ((int64_t)f_overshield.read(p_health) == 0) {
		return;
	}
	p_health->set(SNAME("_overshield"), 0);
	if (!o_hc_sync_overshield_value.is_base(p_health, health_gd)) {
		p_health->call(o_hc_sync_overshield_value.get_method());
		return;
	}
	// _sync_overshield_value(): if _player: _player.overshield_value = _overshield.
	Object *player = f_hc_player.read_object(p_health);
	if (player) {
		player->set(SNAME("overshield_value"), f_overshield.read(p_health));
	}
}

// HealthComponent._sync_regen_value(): the replicated regen health follows the pool.
void HeroVitalsCore::_sync_regen_value(Object *p_health, Object *p_player) {
	if (!o_hc_sync_regen_value.is_base(p_health, health_gd)) {
		p_health->call(o_hc_sync_regen_value.get_method());
		return;
	}
	Object *player = f_hc_player.read_object(p_health);
	if (!player) {
		return;
	}
	Object *pool = _pool_of(player, f_hero_regen);
	player->set(SNAME("regen_health_value"), pool ? pool->get(SNAME("value")) : Variant(0));
}

void HeroVitalsCore::_tick_regen(Object *p_health, Object *p_player, double p_delta) {
	if (!o_hc_tick_regen.is_base(p_health, health_gd)) {
		p_health->call(o_hc_tick_regen.get_method(), p_delta);
		return;
	}
	static const StringName value_name = "value";
	static const StringName max_name = "max_value";

	Object *health = _pool_of(p_player, f_hero_health);
	if (!health) {
		return;
	}
	// A Marionette puppet regains nothing until the ride ends.
	if (_is_puppeted(p_player)) {
		return;
	}

	double regen_delay = f_regen_delay_left.read(p_health);
	if (regen_delay > 0.0) {
		regen_delay = VU::maxf(regen_delay - p_delta, 0.0);
		p_health->set(SNAME("_regen_delay_left"), regen_delay);
	}
	double white_delay = f_white_regen_delay_left.read(p_health);
	if (white_delay > 0.0) {
		white_delay = VU::maxf(white_delay - p_delta, 0.0);
		p_health->set(SNAME("_white_regen_delay_left"), white_delay);
	}

	// white_health_max() and white_health() ask _health() again; it is the same pool.
	int64_t applied = 0;
	const int64_t white_max = health->get(max_name);
	int64_t white = health->get(value_name);
	if (white_delay <= 0.0 && white_max > 0 && white < white_max) {
		double frac = (double)f_white_regen_frac.read(p_health) + (double)white_max * white_regen_ratio * p_delta;
		const int64_t restored = (int64_t)Math::floor(frac);
		if (restored > 0) {
			frac -= (double)restored;
		}
		// The script writes the share before it touches the pool.
		p_health->set(SNAME("_white_regen_frac"), frac);
		if (restored > 0) {
			const int64_t white_applied = MIN(restored, white_max - white);
			if (white_applied > 0) {
				// health.value = mini(health.max_value, health.value + white_applied)
				const int64_t top = health->get(max_name);
				const int64_t raised = Variant::evaluate(Variant::OP_ADD, health->get(value_name), white_applied);
				health->set(value_name, MIN(top, raised));
				applied += white_applied;
				Object *again = _pool_of(p_player, f_hero_health);
				white = again ? (int64_t)again->get(value_name) : 0;
			}
		}
	}

	Object *pool = _pool_of(p_player, f_hero_regen);
	const bool white_full = white_max <= 0 || white >= white_max;
	if (!white_full) {
		_write(p_health, SNAME("_regen_frac"), 0.0, f_regen_frac.read(p_health));
	} else if (regen_delay <= 0.0 && pool && !(bool)pool->call(SNAME("is_filled"))) {
		double frac = (double)f_regen_frac.read(p_health) + (double)pool->get(max_name) * regen_health_ratio * p_delta;
		const int64_t restored = (int64_t)Math::floor(frac);
		if (restored > 0) {
			frac -= (double)restored;
		}
		p_health->set(SNAME("_regen_frac"), frac);
		if (restored > 0) {
			const int64_t room = Variant::evaluate(Variant::OP_SUBTRACT, pool->get(max_name), pool->get(value_name));
			const int64_t regen_applied = MIN(restored, room);
			if (regen_applied > 0) {
				pool->call(SNAME("increase"), regen_applied);
				applied += regen_applied;
			}
		}
	}

	if (applied <= 0) {
		return;
	}
	_sync_regen_value(p_health, p_player);
	p_player->call(SNAME("note_health_restored"), applied);
}

void HeroVitalsCore::health_tick(Object *p_health, double p_delta) {
	ERR_FAIL_NULL(p_health);
	// if not _player or _player.is_dead: return
	Object *player = f_hc_player.read_object(p_health);
	if (!player || (bool)f_is_dead.read(player)) {
		return;
	}
	// Each part below runs on the authority only, asked once for the tick as the script does.
	if (!_is_authority(p_health, player)) {
		return;
	}
	_tick_heal_reduction(p_health, p_delta);
	_tick_overshield(p_health, player, p_delta);
	_tick_regen(p_health, player, p_delta);
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// StatusContainer.tick() and Character._tick_status()

// StatusContainer._shed_stack(entry): one stack off an effect that decays by stack.
bool HeroVitalsCore::_shed_stack(Object *p_status, Dictionary &p_entry) {
	if (!o_sc_shed_stack.is_base(p_status, status_gd)) {
		return p_status->call(o_sc_shed_stack.get_method(), p_entry);
	}
	Object *effect = p_entry.get("effect", Variant()).get_validated_object();
	const int64_t stacks = p_entry.get("stacks", 1);
	if (!effect || !(bool)f_decays_by_stack.read(effect) || stacks <= 1) {
		return false;
	}
	p_entry["stacks"] = stacks - 1;
	return true;
}

// StatusContainer._age_seers(entry, delta): true when a seer dropped.
bool HeroVitalsCore::_age_seers(Object *p_status, Dictionary &p_entry, double p_delta) {
	if (!o_sc_age_seers.is_base(p_status, status_gd)) {
		return p_status->call(o_sc_age_seers.get_method(), p_entry, p_delta);
	}
	Dictionary seers = p_entry.get("seers", Dictionary());
	if (seers.is_empty()) {
		return false;
	}

	bool dropped = false;
	const Array keys = seers.keys();
	for (int i = 0; i < keys.size(); i++) {
		const Variant seer = keys[i];
		double left = seers.get(seer, Variant());
		if (!VU::is_instance_valid(seer)) {
			seers.erase(seer);
			dropped = true;
			continue;
		}
		if (left <= 0.0) {
			continue;
		}
		left -= p_delta;
		if (left <= 0.0) {
			seers.erase(seer);
			dropped = true;
		} else {
			seers[seer] = left;
		}
	}
	return dropped;
}

// StatusContainer._can_apply_dot(): a living, hurtable body on its own peer.
bool HeroVitalsCore::_can_apply_dot(Object *p_status) {
	if (!o_sc_can_apply_dot.is_base(p_status, status_gd)) {
		return p_status->call(o_sc_can_apply_dot.get_method());
	}
	Object *player = f_sc_player.read_object(p_status);
	if (!player || (bool)f_is_dead.read(player) || (bool)f_invulnerable.read(player)) {
		return false;
	}
	Node *node = Object::cast_to<Node>(player);
	if (!node) {
		return false;
	}
	// Out of the tree the script stops on the null multiplayer; its caller then reads a null answer.
	Ref<MultiplayerAPI> multiplayer = node->get_multiplayer();
	if (multiplayer.is_null()) {
		return false;
	}
	if (multiplayer->get_multiplayer_peer().is_null()) {
		return true;
	}
	return node->is_multiplayer_authority();
}

// CombatTick.reset() with ready true.
void HeroVitalsCore::_reset_dot(Object *p_dot) {
	if (!o_ct_reset.is_base(p_dot, combat_tick_gd)) {
		p_dot->call(o_ct_reset.get_method());
		return;
	}
	_write(p_dot, SNAME("_left"), 0.0, f_ct_left.read(p_dot));
	_write(p_dot, SNAME("_idle"), Math::INF, f_ct_idle.read(p_dot));
}

// CombatTick.consume(delta): pulses elapsed this tick.
int64_t HeroVitalsCore::_consume_dot(Object *p_dot, double p_delta) {
	if (!o_ct_consume.is_base(p_dot, combat_tick_gd)) {
		return p_dot->call(o_ct_consume.get_method(), p_delta);
	}
	double left = (double)f_ct_left.read(p_dot) - p_delta;
	const double interval = f_ct_interval.read(p_dot);
	int64_t pulses = 0;
	while (left <= 0.0) {
		left += interval;
		pulses += 1;
		if (pulses >= 8) {
			left = interval;
			break;
		}
	}
	p_dot->set(SNAME("_left"), left);
	return pulses;
}

// StatusContainer._drip_blood(delta): the drip clock runs in the script while a bleed drips.
void HeroVitalsCore::_drip_blood(Object *p_status, double p_delta) {
	if (!o_sc_drip_blood.is_base(p_status, status_gd)) {
		p_status->call(o_sc_drip_blood.get_method(), p_delta);
		return;
	}
	Object *drip = f_drip.read_object(p_status);
	if (!drip || !_can_apply_dot(p_status)) {
		_write(p_status, SNAME("_drip_left"), -1.0, f_drip_left.read(p_status));
		return;
	}
	p_status->call(o_sc_drip_blood.get_method(), p_delta);
}

// StatusContainer._apply_dots(delta): the pulse clock natively; a pulse runs the script's damage and
// heal loop (_apply_dot_pulses), as the script does after the clock.
void HeroVitalsCore::_apply_dots(Object *p_status, double p_delta) {
	if (!o_sc_apply_dots.is_base(p_status, status_gd)) {
		p_status->call(o_sc_apply_dots.get_method(), p_delta);
		return;
	}
	if (!_can_apply_dot(p_status)) {
		return;
	}
	Object *dot = f_dot.read_object(p_status);
	if (!dot) {
		// The first pulse makes the clock: the script makes it and goes on.
		p_status->call(o_sc_apply_dots.get_method(), p_delta);
		return;
	}
	const int64_t pulses = _consume_dot(dot, p_delta);
	if (pulses <= 0) {
		return;
	}
	p_status->call(SNAME("_apply_dot_pulses"), pulses);
}

void HeroVitalsCore::status_tick(Object *p_status, double p_delta) {
	ERR_FAIL_NULL(p_status);
	Dictionary entries = f_entries.read(p_status);
	if (entries.is_empty()) {
		Object *dot = f_dot.read_object(p_status);
		if (dot) {
			_reset_dot(dot);
		}
		_write(p_status, SNAME("_drip_left"), -1.0, f_drip_left.read(p_status));
		return;
	}

	// Nothing in the loop adds or erases entries, so the dictionary is walked in place, in its order.
	bool shed = false;
	LocalVector<Variant> expired;
	for (const Variant *key = entries.next(nullptr); key; key = entries.next(key)) {
		Variant *slot = entries.getptr(*key);
		if (!slot) {
			continue;
		}
		Dictionary entry = *slot;
		double remaining = entry.get("time_left", 0.0);
		if (remaining <= 0.0) {
			continue;
		}
		remaining -= p_delta;
		if (remaining <= 0.0 && !_shed_stack(p_status, entry)) {
			expired.push_back(*key);
			continue;
		}
		if (remaining <= 0.0) {
			remaining = entry.get("stack_time", 0.0);
			shed = true;
		}
		if (_age_seers(p_status, entry, p_delta)) {
			shed = true;
		}
		entry["time_left"] = remaining;
	}

	if (!expired.is_empty() || shed) {
		for (const Variant &id : expired) {
			entries.erase(id);
		}
		p_status->call(SNAME("_recompute"));
	}

	_drip_blood(p_status, p_delta);
	_apply_dots(p_status, p_delta);
}

bool HeroVitalsCore::_status_rooted(Object *p_status) {
	if (!o_sc_is_rooted.is_base(p_status, status_gd)) {
		return p_status->call(o_sc_is_rooted.get_method());
	}
	return f_rooted.read(p_status);
}

void HeroVitalsCore::tick_status(double p_delta) {
	Object *character = _character();
	ERR_FAIL_NULL(character);
	Object *status = f_status_container.read_object(character);
	if (!status || (bool)f_is_dead.read(character)) {
		return;
	}

	if (o_sc_tick.is_base(status, status_gd)) {
		status_tick(status, p_delta);
	} else {
		status->call(o_sc_tick.get_method(), p_delta);
	}
	// A root a status held ends with the status, unless max ecstasy holds the body.
	if ((bool)f_is_rooted.read(character) && !_status_rooted(status) && !(bool)character->call(SNAME("is_max_ecstatic"))) {
		character->call(SNAME("_clear_root_local"));
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Reads

// HealthComponent.living_health_ratio(): living health over white plus regenerative maximums. The pools'
// values add as GDScript adds them (Variant +), then convert as `var maximum: int` and float(...) do.
double HeroVitalsCore::_living_health_ratio(Object *p_health) {
	Object *player = f_hc_player.read_object(p_health);
	Object *white = _pool_of(player, f_hero_health);
	Object *regen = _pool_of(player, f_hero_regen);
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

double HeroVitalsCore::health_living_ratio(Object *p_health) {
	ERR_FAIL_NULL_V(p_health, 1.0);
	return _living_health_ratio(p_health);
}

double HeroVitalsCore::living_health_ratio() {
	Object *character = _character();
	ERR_FAIL_NULL_V(character, 1.0);
	Object *health = f_health_component.read_object(character);
	if (!health) {
		return 1.0;
	}
	if (!o_hc_living_health_ratio.is_base(health, health_gd)) {
		return health->call(o_hc_living_health_ratio.get_method());
	}
	return _living_health_ratio(health);
}

// HealthComponent.remaining_hit_points(): _overshield + regen_health() + white_health().
int64_t HeroVitalsCore::health_remaining_hit_points(Object *p_health) {
	ERR_FAIL_NULL_V(p_health, 0);
	Object *player = f_hc_player.read_object(p_health);
	Object *regen = _pool_of(player, f_hero_regen);
	Object *white = _pool_of(player, f_hero_health);
	const int64_t overshield = f_overshield.read(p_health);
	const int64_t regen_value = regen ? (int64_t)regen->get(SNAME("value")) : 0;
	const int64_t white_value = white ? (int64_t)white->get(SNAME("value")) : 0;
	return overshield + regen_value + white_value;
}

int64_t HeroVitalsCore::remaining_hit_points() {
	Object *character = _character();
	ERR_FAIL_NULL_V(character, 0);
	Object *health = f_health_component.read_object(character);
	if (!health) {
		return 0;
	}
	if (!o_hc_remaining_hit_points.is_base(health, health_gd)) {
		return health->call(o_hc_remaining_hit_points.get_method());
	}
	return health_remaining_hit_points(health);
}

// Character.is_critical(): not is_dead and health_fraction() <= CRITICAL_HEALTH. The health share comes
// from the body core when the body has one, as Character.health_fraction() asks it.
bool HeroVitalsCore::is_critical() {
	Object *character = _character();
	ERR_FAIL_NULL_V(character, false);
	if ((bool)f_is_dead.read(character)) {
		return false;
	}
	double fraction;
	HeroBodyCore *body_core = o_health_fraction.is_base(character, character_gd) ? Object::cast_to<HeroBodyCore>(f_body_core.read_object(character)) : nullptr;
	if (body_core) {
		fraction = body_core->health_fraction();
	} else {
		fraction = character->call(o_health_fraction.get_method());
	}
	return fraction <= critical_health;
}

// Character.is_ally_of(other) of p_character, through its own script when a script defines it again.
bool HeroVitalsCore::_is_ally(Object *p_character, Object *p_other) {
	if (!o_is_ally_of.is_base(p_character, character_gd)) {
		return p_character->call(o_is_ally_of.get_method(), p_other);
	}
	if (!p_other || p_other == p_character) {
		return true;
	}

	return _teams_allied(f_team.read(p_character), f_team.read(p_other));
}

// Character.teams_allied(a, b), the static rule: one team, or on the Practice Range with rivals on,
// a Free for All player and the Team A bots.
bool HeroVitalsCore::_teams_allied(int64_t p_a, int64_t p_b) const {
	if (p_a == p_b) {
		return true;
	}
	// PracticeRules.rivals_active(): active and rivals (static variables of the script).
	if (practice_rules.is_null() || !(bool)practice_rules->get(SNAME("active")) || !(bool)practice_rules->get(SNAME("rivals"))) {
		return false;
	}
	// Deathmatch.is_solo_team(team): team >= TEAM_BASE.
	if (p_a >= solo_team_base) {
		return p_b == team_a;
	}
	return p_b >= solo_team_base && p_a == team_a;
}

bool HeroVitalsCore::is_ally_of(const Variant &p_other) {
	Object *character = _character();
	ERR_FAIL_NULL_V(character, true);
	Object *other = p_other.get_validated_object();
	if (!other || other == character) {
		return true;
	}
	return _teams_allied(f_team.read(character), f_team.read(other));
}

TypedArray<RID> HeroVitalsCore::combat_rids() {
	Object *character = _character();
	ERR_FAIL_NULL_V(character, TypedArray<RID>());
	return hit_volumes.rids(character, character_gd, true);
}

// Character.has_washable_goo() of p_other: status_container and not status_container.washable_id().is_empty().
bool HeroVitalsCore::_has_washable_goo(Object *p_other) {
	if (!o_has_washable_goo.is_base(p_other, character_gd)) {
		return p_other->call(o_has_washable_goo.get_method());
	}
	Object *status = f_status_container.read_object(p_other);
	if (!status) {
		return false;
	}
	if (!o_sc_washable_id.is_base(status, status_gd)) {
		return !StringName(status->call(o_sc_washable_id.get_method())).is_empty();
	}
	// washable_id(): the first effect allies wash off with their shots.
	const Dictionary entries = f_entries.read(status);
	for (const Variant *key = entries.next(nullptr); key; key = entries.next(key)) {
		const Dictionary entry = entries[*key];
		Object *effect = entry.get("effect", Variant()).get_validated_object();
		if (effect && (double)f_ally_wash_damage.read(effect) > 0.0) {
			return !StringName(*key).is_empty();
		}
	}
	return false;
}

Variant HeroVitalsCore::shot_exclude_rids_shared() {
	Object *character = _character();
	Node *node = Object::cast_to<Node>(character);
	ERR_FAIL_NULL_V(node, Variant());
	const int64_t frame = (int64_t)Engine::get_singleton()->get_physics_frames();
	if (frame == (int64_t)f_shot_exclude_frame.read(character)) {
		return f_shot_exclude_cache.read(character);
	}

	TypedArray<RID> rids = hit_volumes.rids(character, character_gd);
	if (!node->is_inside_tree()) {
		character->set(SNAME("_shot_exclude_frame"), frame);
		character->set(SNAME("_shot_exclude_cache"), rids);
		return rids;
	}

	SceneTree *tree = node->get_tree();
	// The members are held by id, so one freed by a call below is skipped as the script would.
	LocalVector<ObjectID> members;
	const Vector<Node *> players = tree->get_nodes_in_group(players_group);
	for (Node *player : players) {
		members.push_back(player->get_instance_id());
	}
	for (const ObjectID &id : members) {
		Object *other = ObjectDB::get_instance(id);
		if (!hero_is_script(other, character_script)) {
			continue;
		}
		if (other == character || !_is_ally(character, other)) {
			continue;
		}
		// Allies wash goo off with their shots, so a gooey ally stays in the way.
		if (_has_washable_goo(other)) {
			continue;
		}
		rids.append_array(hit_volumes.rids(other, character_gd));
	}

	static const StringName caster_name = "caster";
	static const StringName shot_rids_name = "shot_rids";
	for (int g = 0; g < exclude_groups.size(); g++) {
		if (tree->get_node_count_in_group(exclude_groups[g]) == 0) {
			continue;
		}
		members.clear();
		const Vector<Node *> nodes = tree->get_nodes_in_group(exclude_groups[g]);
		for (Node *member : nodes) {
			members.push_back(member->get_instance_id());
		}
		const Ref<Script> &kind = exclude_scripts[g];
		for (const ObjectID &id : members) {
			Object *member = ObjectDB::get_instance(id);
			if (!hero_is_script(member, kind)) {
				continue;
			}
			Object *owner = member->call(caster_name).get_validated_object();
			if (owner && !_is_ally(character, owner)) {
				continue;
			}
			rids.append_array(member->call(shot_rids_name));
		}
	}

	character->set(SNAME("_shot_exclude_frame"), frame);
	character->set(SNAME("_shot_exclude_cache"), rids);
	return rids;
}

void HeroVitalsCore::_bind_methods() {
	ClassDB::bind_method(D_METHOD("setup", "character", "classes"), &HeroVitalsCore::setup);
	ClassDB::bind_method(D_METHOD("health_tick", "health", "delta"), &HeroVitalsCore::health_tick);
	ClassDB::bind_method(D_METHOD("status_tick", "status", "delta"), &HeroVitalsCore::status_tick);
	ClassDB::bind_method(D_METHOD("tick_status", "delta"), &HeroVitalsCore::tick_status);
	ClassDB::bind_method(D_METHOD("living_health_ratio"), &HeroVitalsCore::living_health_ratio);
	ClassDB::bind_method(D_METHOD("health_living_ratio", "health"), &HeroVitalsCore::health_living_ratio);
	ClassDB::bind_method(D_METHOD("remaining_hit_points"), &HeroVitalsCore::remaining_hit_points);
	ClassDB::bind_method(D_METHOD("health_remaining_hit_points", "health"), &HeroVitalsCore::health_remaining_hit_points);
	ClassDB::bind_method(D_METHOD("is_critical"), &HeroVitalsCore::is_critical);
	ClassDB::bind_method(D_METHOD("is_ally_of", "other"), &HeroVitalsCore::is_ally_of);
	ClassDB::bind_method(D_METHOD("combat_rids"), &HeroVitalsCore::combat_rids);
	ClassDB::bind_method(D_METHOD("shot_exclude_rids_shared"), &HeroVitalsCore::shot_exclude_rids_shared);
}
