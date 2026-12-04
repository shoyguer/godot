/**************************************************************************/
/*  hero_time_trail.cpp                                                   */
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

#include "hero_time_trail.h"

#include "core/config/engine.h"
#include "core/object/class_db.h"
#include "core/variant/variant_internal.h"
#include "scene/3d/physics/character_body_3d.h"

// Writes a static variable of a GDScript class through GDScript::_set() (protected), reached by a pointer
// to member named from a derived class, as HeroScriptPeek reads them: it writes the slot as the VM's
// static assignment does, without the ClassDB walk of Object::set().
struct HeroTimeTrailPeek : public GDScript {
	static bool set_static(GDScript *p_script, const StringName &p_name, const Variant &p_value) {
		bool (GDScript::*setter)(const StringName &, const Variant &) = &HeroTimeTrailPeek::_set;
		return (p_script->*setter)(p_name, p_value);
	}
};

static void _set_static(const Ref<Script> &p_script, const StringName &p_name, const Variant &p_value) {
	GDScript *gd_script = Object::cast_to<GDScript>(p_script.ptr());
	if (gd_script && HeroTimeTrailPeek::set_static(gd_script, p_name, p_value)) {
		return;
	}
	p_script->set(p_name, p_value);
}

// The storage of one variable of a trail. The trail's script owns the slot; the core writes it in place
// as the VM's member assignment does (the member vector of an instance is its own, never shared).
static _FORCE_INLINE_ Variant *_slot(GDScriptInstance *p_instance, int p_index) {
	return const_cast<Variant *>(&p_instance->member_by_index(p_index));
}

static Variant _script_const(const Ref<Script> &p_script, const char *p_name, const Variant &p_default) {
	const Variant value = HeroSkillCore::script_static(p_script, StringName(p_name));
	return value.get_type() == Variant::NIL ? p_default : value;
}

// The meta key handed over in p_classes[p_key], else the script's META constant.
static StringName _meta_key(const Dictionary &p_classes, const char *p_key, const Ref<Script> &p_script, const char *p_default) {
	const Variant key = p_classes.has(p_key) ? p_classes[p_key] : _script_const(p_script, "META", p_default);
	const StringName name = key;
	return name;
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// HeroTimeTrailField, HeroTimeTrailKind

Variant HeroTimeTrailField::read(const Object *p_object) {
	if (unlikely(!p_object)) {
		return Variant();
	}

	ScriptInstance *instance = p_object->get_script_instance();
	if (instance && !instance->is_placeholder() && instance->get_language() == GDScriptLanguage::get_singleton()) {
		const GDScriptInstance *gd_instance = static_cast<const GDScriptInstance *>(instance);
		const GDScript *gd_script = gd_instance->get_gdscript();
		const uint32_t now = GDScript::name_cache_epoch.get();
		if (now != epoch) {
			epoch = now;
			slots.clear();
			last_script = nullptr;
			last_index = -1;
		}
		int index = -1;
		if (gd_script && gd_script == last_script) {
			index = last_index;
		} else if (gd_script) {
			const int *found = slots.getptr(gd_script);
			if (found) {
				index = *found;
			} else {
				const auto *info = gd_script->debug_get_member_indices().getptr(name);
				if (info && info->getter == StringName()) {
					index = info->index;
				}
				slots.insert(gd_script, index);
			}
			last_script = gd_script;
			last_index = index;
		}
		if (index >= 0 && index < gd_instance->member_count()) {
			return gd_instance->member_by_index(index);
		}
	}

	return p_object->get(name);
}

bool HeroTimeTrailKind::test(const Object *p_object) {
	if (!p_object || type.is_null()) {
		return false;
	}
	ScriptInstance *instance = p_object->get_script_instance();
	if (!instance) {
		return false;
	}
	const Ref<Script> script = instance->get_script();
	if (script.is_null()) {
		return false;
	}
	const uint32_t now = GDScript::name_cache_epoch.get();
	if (now != epoch) {
		epoch = now;
		answers.clear();
	}
	const bool *found = answers.getptr(script.ptr());
	if (found) {
		return *found;
	}
	// As the VM's `is` with a script type: the object's script or one of its bases.
	bool answer = false;
	Ref<Script> walk = script;
	while (walk.is_valid()) {
		if (walk == type) {
			answer = true;
			break;
		}
		walk = walk->get_base_script();
	}
	answers.insert(script.ptr(), answer);
	return answer;
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Lookups

GDScriptInstance *HeroTimeTrail::_ring_instance(Object *p_trail, Ring &r_ring, const GDScript *p_script, bool p_skills) {
	if (!p_trail || !p_script) {
		return nullptr;
	}
	ScriptInstance *instance = p_trail->get_script_instance();
	if (!instance || instance->is_placeholder() || instance->get_language() != GDScriptLanguage::get_singleton()) {
		return nullptr;
	}
	GDScriptInstance *gd_instance = static_cast<GDScriptInstance *>(instance);
	if (gd_instance->get_gdscript() != p_script) {
		return nullptr;
	}

	const uint32_t now = GDScript::name_cache_epoch.get();
	if (r_ring.script != p_script || r_ring.epoch != now) {
		r_ring = Ring();
		r_ring.script = p_script;
		r_ring.epoch = now;
		const auto &members = p_script->debug_get_member_indices();
		// Plain variables only: the core writes their storage, which a setter or getter would skip.
		auto plain = [&](const char *p_name) -> int {
			const auto *info = members.getptr(StringName(p_name));
			return (info && info->getter == StringName() && info->setter == StringName()) ? info->index : -1;
		};
		r_ring.data = plain("_data");
		r_ring.list = plain(p_skills ? "_sets" : "_ids");
		r_ring.capacity = plain("_capacity");
		r_ring.first = plain("_first");
		r_ring.count = plain("_count");
		r_ring.last_time = plain("_last_time");
		r_ring.skills = p_skills ? plain("_skills") : -1;
		r_ring.ok = r_ring.data >= 0 && r_ring.list >= 0 && r_ring.capacity >= 0 && r_ring.first >= 0 && r_ring.count >= 0 &&
				r_ring.last_time >= 0 && (!p_skills || r_ring.skills >= 0);
	}
	if (!r_ring.ok) {
		return nullptr;
	}
	const int last = MAX(MAX(MAX(r_ring.data, r_ring.list), MAX(r_ring.capacity, r_ring.first)), MAX(MAX(r_ring.count, r_ring.last_time), r_ring.skills));
	return last < gd_instance->member_count() ? gd_instance : nullptr;
}

HeroTimeTrail::SkillInfo *HeroTimeTrail::_skill_info(const Object *p_skill) {
	ScriptInstance *instance = p_skill ? p_skill->get_script_instance() : nullptr;
	const GDScript *gd_script = nullptr;
	if (instance && !instance->is_placeholder() && instance->get_language() == GDScriptLanguage::get_singleton()) {
		gd_script = static_cast<const GDScriptInstance *>(instance)->get_gdscript();
	}
	if (!gd_script) {
		// No GDScript: every read goes through the object, every method is called.
		generic_skill = SkillInfo();
		generic_skill.ultimate = is_ultimate.test(p_skill);
		generic_skill.shoot = is_shoot.test(p_skill);
		return &generic_skill;
	}

	const uint32_t now = GDScript::name_cache_epoch.get();
	if (now != skill_infos_epoch) {
		skill_infos_epoch = now;
		skill_infos.clear();
		last_skill_script = nullptr;
		last_skill_info = nullptr;
	}
	if (gd_script == last_skill_script && last_skill_info) {
		return last_skill_info;
	}

	SkillInfo *info = skill_infos.getptr(gd_script);
	if (!info) {
		SkillInfo fresh;
		fresh.script = gd_script;
		fresh.epoch = now;
		const auto &members = gd_script->debug_get_member_indices();
		auto readable = [&](const StringName &p_name) -> int {
			const auto *found = members.getptr(p_name);
			return (found && found->getter == StringName()) ? found->index : -1;
		};
		fresh.cooldown_left = readable(cooldown_left_name);
		fresh.cast_cooldown_left = readable(cast_cooldown_left_name);
		fresh.uses = readable(uses_name);
		fresh.ammo = readable(ammo_name);
		fresh.magazine_size = readable(magazine_size_name);
		fresh.ultimate = is_ultimate.test(p_skill);
		fresh.shoot = is_shoot.test(p_skill);
		if (fresh.shoot && shoot_gd) {
			// ShootSkill's own has_infinite_ammo() unless a class below defines it again.
			for (const GDScript *walk = gd_script; walk; walk = walk->get_base().ptr()) {
				if (walk == shoot_gd) {
					fresh.infinite_base = true;
					break;
				}
				if (walk->get_member_functions().has(has_infinite_ammo_name)) {
					break;
				}
			}
		}
		// HashMap elements keep their address until erased, so the pointer outlives later inserts.
		info = &skill_infos.insert(gd_script, fresh)->value;
	}
	last_skill_script = gd_script;
	last_skill_info = info;
	return info;
}

Variant HeroTimeTrail::_member(const Object *p_object, int p_index, const StringName &p_name) {
	if (p_index >= 0) {
		const GDScriptInstance *gd_instance = static_cast<const GDScriptInstance *>(p_object->get_script_instance());
		if (p_index < gd_instance->member_count()) {
			return gd_instance->member_by_index(p_index);
		}
	}
	return p_object->get(p_name);
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Clock and trails

// TimeTrail.clock(): _clock_base + float(Engine.get_physics_frames() - _clock_frame) / float(ticks per second).
double HeroTimeTrail::_clock() {
	const double base = HeroSkillCore::script_static(time_script, clock_base_name);
	const int64_t base_frame = HeroSkillCore::script_static(time_script, clock_frame_name);
	const int64_t frames = (int64_t)Engine::get_singleton()->get_physics_frames();
	return base + (double)(frames - base_frame) / (double)Engine::get_singleton()->get_physics_ticks_per_second();
}

// The round break poll of TimeTrail.sample(): the first sample of a physics frame asks MatchRules.
void HeroTimeTrail::_poll(int64_t p_frame, double p_now) {
	const int64_t polled = HeroSkillCore::script_static(time_script, poll_frame_name);
	if (p_frame == polled) {
		return;
	}
	_set_static(time_script, poll_frame_name, p_frame);
	if (round_break.call().booleanize()) {
		_set_static(time_script, barrier_name, p_now);
	}
}

// TimeTrail.of(body) / SkillTrail.of(body), and a new trail in the meta while the body has none.
Object *HeroTimeTrail::_trail_of(Object *p_body, const StringName &p_meta, const Ref<Script> &p_script) {
	if (p_body->has_meta(p_meta)) {
		Object *trail = p_body->get_meta(p_meta).get_validated_object();
		if (trail) {
			return trail;
		}
	}
	const Variant made = p_script->call(new_name);
	p_body->set_meta(p_meta, made);
	// The meta holds the trail now.
	return made.get_validated_object();
}

// HealthComponent._health() / _regen() on a Character: the getter of Character.health reads the pool
// of the spawned hero (body.health if body else null); any other body answers itself.
Object *HeroTimeTrail::_pool_of(Object *p_player, HeroTimeTrailField &p_field) {
	if (!p_player) {
		return nullptr;
	}
	if (!is_character.test(p_player)) {
		return p_player->get(p_field.get_name()).get_validated_object();
	}
	Object *hero = c_body.read_object(p_player);
	return hero ? p_field.read_object(hero) : nullptr;
}

// HealthComponent.white_health(): pool.value if pool else 0.
int64_t HeroTimeTrail::_white_health(Object *p_health) {
	if (!o_white_health.is_base(p_health, health_gd) || !o_health_pool.is_base(p_health, health_gd)) {
		return health_white.call(p_health);
	}
	Object *pool = _pool_of(hc_player.read_object(p_health), h_health);
	return pool ? (int64_t)pool->get(value_name) : 0;
}

// HealthComponent.regen_health(): pool.value if pool else 0.
int64_t HeroTimeTrail::_regen_health(Object *p_health) {
	if (!o_regen_health.is_base(p_health, health_gd) || !o_regen_pool.is_base(p_health, health_gd)) {
		return health_regen.call(p_health);
	}
	Object *pool = _pool_of(hc_player.read_object(p_health), h_regenerative_health);
	return pool ? (int64_t)pool->get(value_name) : 0;
}

// SkillLoadout.all_skills(): the cached list while it holds, else the script rebuilds it.
Array HeroTimeTrail::_all_skills(Object *p_loadout) {
	if (o_all_skills.is_base(p_loadout, loadout_gd) && !l_all_dirty.read(p_loadout).booleanize()) {
		return l_all_cache.read(p_loadout);
	}
	return loadout_all_skills.call(p_loadout);
}

// SkillTrail._gather(loadout): every skill but the ultimates, the same array while the set holds. A new
// set becomes SkillTrail._skills, typed as the old one (Array[Skill]).
Array HeroTimeTrail::_gather(Variant *p_skills, const Array &p_held) {
	const Array current = *VariantInternal::get_array(p_skills);
	const int held_size = p_held.size();
	int64_t kept = 0;
	bool same = true;
	for (int i = 0; i < held_size; i++) {
		const Variant &skill = p_held[i];
		if (_skill_info(skill.get_validated_object())->ultimate) {
			continue;
		}
		if (kept >= max_skills) {
			break;
		}
		if (kept >= current.size()) {
			same = false;
			break;
		}
		bool valid = true;
		Variant differs;
		Variant::evaluate(Variant::OP_NOT_EQUAL, current[kept], skill, differs, valid);
		if (differs.booleanize()) {
			same = false;
			break;
		}
		kept++;
	}
	if (same && kept == current.size()) {
		return current;
	}

	Array found;
	found.set_typed(current.get_typed_builtin(), current.get_typed_class_name(), current.get_typed_script());
	for (int i = 0; i < held_size; i++) {
		const Variant &skill = p_held[i];
		if (_skill_info(skill.get_validated_object())->ultimate) {
			continue;
		}
		found.push_back(skill);
		if (found.size() >= max_skills) {
			break;
		}
	}
	if (found == current) {
		return current;
	}
	*p_skills = found;
	return found;
}

// SkillTrail._ammo_of(skill): -1 for a skill with no magazine or an endless one, else the rounds left.
double HeroTimeTrail::_ammo_of(Object *p_skill, SkillInfo *p_info) {
	if (!p_info->shoot) {
		return -1.0;
	}
	bool infinite = false;
	if (p_info->infinite_base) {
		infinite = (int64_t)_member(p_skill, p_info->magazine_size, magazine_size_name) < 0;
	} else {
		infinite = skill_has_infinite_ammo.call(p_skill).booleanize();
	}
	return infinite ? -1.0 : (double)_member(p_skill, p_info->ammo, ammo_name);
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// TimeTrail.record()

// False when the trail or the body is not what the script lays out; the caller then runs the script.
bool HeroTimeTrail::_record_time(Object *p_trail, Object *p_body, double p_now) {
	CharacterBody3D *body = Object::cast_to<CharacterBody3D>(p_body);
	GDScriptInstance *trail = _ring_instance(p_trail, time_ring, time_gd, false);
	if (!trail || !body) {
		return false;
	}

	{
		const Variant *v_data = _slot(trail, time_ring.data);
		const Variant *v_ids = _slot(trail, time_ring.list);
		const Variant *v_capacity = _slot(trail, time_ring.capacity);
		const Variant *v_first = _slot(trail, time_ring.first);
		const Variant *v_count = _slot(trail, time_ring.count);
		const Variant *v_last = _slot(trail, time_ring.last_time);
		if (v_data->get_type() != Variant::PACKED_FLOAT64_ARRAY || v_ids->get_type() != Variant::ARRAY || v_capacity->get_type() != Variant::INT ||
				v_first->get_type() != Variant::INT || v_count->get_type() != Variant::INT || v_last->get_type() != Variant::FLOAT) {
			return false;
		}
		const int64_t capacity = *VariantInternal::get_int(v_capacity);
		const int64_t first = *VariantInternal::get_int(v_first);
		const int64_t count = *VariantInternal::get_int(v_count);
		if (capacity <= 0 || first < 0 || first >= capacity || count < 0 || count > capacity ||
				VariantInternal::get_float64_array(v_data)->size() < capacity * time_stride || VariantInternal::get_array(v_ids)->size() < capacity) {
			return false;
		}

		if (p_now - *VariantInternal::get_float(v_last) < 1.0 / time_rate - 0.0001) {
			return true;
		}
	}

	// The reads, in the script's order. Only the health queries may run GDScript (an override).
	const Vector3 at = body->get_global_position();
	const Vector3 vel = body->get_velocity();
	const Vector2 blend = c_locomotion_blend.read(p_body);
	int64_t flags = (int64_t)((uint64_t)(int64_t)c_move_stance.read(p_body) << stance_shift);
	if (c_is_dead.read(p_body).booleanize()) {
		flags |= flag_dead;
	}
	if (c_is_airborne.read(p_body).booleanize()) {
		flags |= flag_airborne;
	}
	if (c_is_flying.read(p_body).booleanize()) {
		flags |= flag_flying;
	}
	if (c_is_running.read(p_body).booleanize()) {
		flags |= flag_running;
	}
	int64_t white = 0;
	int64_t regen = 0;
	Object *health = c_health_component.read_object(p_body);
	if (health) {
		white = _white_health(health);
		regen = _regen_health(health);
	}
	const real_t yaw = body->get_rotation().y;
	const double pitch = c_aim_pitch.read(p_body);
	const Variant id = c_character_id.read(p_body);

	// The ring step (_last_time, _first, _count) and the sample.
	*VariantInternal::get_float(_slot(trail, time_ring.last_time)) = p_now;
	const int64_t capacity = *VariantInternal::get_int(_slot(trail, time_ring.capacity));
	int64_t *first = VariantInternal::get_int(_slot(trail, time_ring.first));
	int64_t *count = VariantInternal::get_int(_slot(trail, time_ring.count));
	int64_t slot = 0;
	if (*count == capacity) {
		slot = *first;
		*first = (*first + 1) % capacity;
	} else {
		slot = (*first + *count) % capacity;
		*count += 1;
	}

	PackedFloat64Array *data = VariantInternal::get_float64_array(_slot(trail, time_ring.data));
	double *w = data->ptrw();
	const int64_t base = slot * time_stride;
	w[base + s_t] = p_now;
	w[base + s_x] = at.x;
	w[base + s_y] = at.y;
	w[base + s_z] = at.z;
	w[base + s_yaw] = yaw;
	w[base + s_pitch] = pitch;
	w[base + s_vx] = vel.x;
	w[base + s_vy] = vel.y;
	w[base + s_vz] = vel.z;
	w[base + s_bx] = blend.x;
	w[base + s_by] = blend.y;
	w[base + s_white] = (double)white;
	w[base + s_regen] = (double)regen;
	w[base + s_flags] = (double)flags;
	VariantInternal::get_array(_slot(trail, time_ring.list))->set(slot, id);
	return true;
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// SkillTrail.record()

bool HeroTimeTrail::_record_skills(Object *p_trail, Object *p_loadout, double p_now) {
	GDScriptInstance *trail = _ring_instance(p_trail, skill_ring, skill_trail_gd, true);
	if (!trail || !p_loadout) {
		return false;
	}

	{
		const Variant *v_data = _slot(trail, skill_ring.data);
		const Variant *v_sets = _slot(trail, skill_ring.list);
		const Variant *v_capacity = _slot(trail, skill_ring.capacity);
		const Variant *v_first = _slot(trail, skill_ring.first);
		const Variant *v_count = _slot(trail, skill_ring.count);
		const Variant *v_last = _slot(trail, skill_ring.last_time);
		const Variant *v_skills = _slot(trail, skill_ring.skills);
		if (v_data->get_type() != Variant::PACKED_FLOAT64_ARRAY || v_sets->get_type() != Variant::ARRAY || v_capacity->get_type() != Variant::INT ||
				v_first->get_type() != Variant::INT || v_count->get_type() != Variant::INT || v_last->get_type() != Variant::FLOAT ||
				v_skills->get_type() != Variant::ARRAY) {
			return false;
		}
		const int64_t capacity = *VariantInternal::get_int(v_capacity);
		const int64_t first = *VariantInternal::get_int(v_first);
		const int64_t count = *VariantInternal::get_int(v_count);
		if (capacity <= 0 || first < 0 || first >= capacity || count < 0 || count > capacity ||
				VariantInternal::get_float64_array(v_data)->size() < capacity * skill_stride || VariantInternal::get_array(v_sets)->size() < capacity) {
			return false;
		}

		if (p_now - *VariantInternal::get_float(v_last) < 1.0 / skill_rate - 0.0001) {
			return true;
		}
	}

	*VariantInternal::get_float(_slot(trail, skill_ring.last_time)) = p_now;
	int64_t slot = 0;
	{
		const int64_t capacity = *VariantInternal::get_int(_slot(trail, skill_ring.capacity));
		int64_t *first = VariantInternal::get_int(_slot(trail, skill_ring.first));
		int64_t *count = VariantInternal::get_int(_slot(trail, skill_ring.count));
		if (*count == capacity) {
			slot = *first;
			*first = (*first + 1) % capacity;
		} else {
			slot = (*first + *count) % capacity;
			*count += 1;
		}
	}

	// all_skills() may run the loadout's GDScript (a rebuilt cache or an override).
	const Array held = _all_skills(p_loadout);
	const Array skills = _gather(_slot(trail, skill_ring.skills), held);
	VariantInternal::get_array(_slot(trail, skill_ring.list))->set(slot, skills);

	// The values of each skill, then the writes: has_infinite_ammo() of a class may run GDScript.
	const int64_t skill_count = skills.size();
	skill_values.resize((uint32_t)(skill_count * 4));
	for (int64_t index = 0; index < skill_count; index++) {
		Object *skill = skills[(int)index].get_validated_object();
		double *values = &skill_values[(uint32_t)(index * 4)];
		if (unlikely(!skill)) {
			// The script stops on a null skill; nothing of it is stored.
			values[0] = values[1] = values[2] = values[3] = 0.0;
			continue;
		}
		SkillInfo *info = _skill_info(skill);
		values[0] = (double)_member(skill, info->cooldown_left, cooldown_left_name);
		values[1] = (double)_member(skill, info->cast_cooldown_left, cast_cooldown_left_name);
		values[2] = (double)_member(skill, info->uses, uses_name);
		values[3] = _ammo_of(skill, info);
	}

	PackedFloat64Array *data = VariantInternal::get_float64_array(_slot(trail, skill_ring.data));
	const int64_t size = data->size();
	double *w = data->ptrw();
	const int64_t base = slot * skill_stride;
	w[base] = p_now;
	for (int64_t index = 0; index < skill_count; index++) {
		if (unlikely(skills[(int)index].get_validated_object() == nullptr)) {
			continue;
		}
		const int64_t at = base + 1 + index * per_skill;
		if (unlikely(at + 3 >= size)) {
			break;
		}
		const double *values = &skill_values[(uint32_t)(index * 4)];
		w[at] = values[0];
		w[at + 1] = values[1];
		w[at + 2] = values[2];
		w[at + 3] = values[3];
	}
	return true;
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Public

bool HeroTimeTrail::setup(const Dictionary &p_classes) {
	ready = false;
	time_script = p_classes.get("TimeTrail", Variant());
	skill_trail_script = p_classes.get("SkillTrail", Variant());
	match_rules = p_classes.get("MatchRules", Variant());
	loadout_script = p_classes.get("SkillLoadout", Variant());
	ultimate_script = p_classes.get("UltimateSkill", Variant());
	shoot_script = p_classes.get("ShootSkill", Variant());
	health_script = p_classes.get("HealthComponent", Variant());
	character_script = p_classes.get("Character", Variant());
	time_gd = Object::cast_to<GDScript>(time_script.ptr());
	skill_trail_gd = Object::cast_to<GDScript>(skill_trail_script.ptr());
	loadout_gd = Object::cast_to<GDScript>(loadout_script.ptr());
	shoot_gd = Object::cast_to<GDScript>(shoot_script.ptr());
	health_gd = Object::cast_to<GDScript>(health_script.ptr());
	ERR_FAIL_COND_V_MSG(!time_gd || !skill_trail_gd || match_rules.is_null() || ultimate_script.is_null() || shoot_script.is_null() ||
					character_script.is_null(),
			false, "HeroTimeTrail.setup(): a game class is missing.");

	time_meta = _meta_key(p_classes, "time_meta", time_script, "time_trail");
	time_rate = _script_const(time_script, "RATE_HZ", 30.0);
	time_stride = _script_const(time_script, "STRIDE", 14);
	flag_dead = _script_const(time_script, "FLAG_DEAD", 1);
	flag_airborne = _script_const(time_script, "FLAG_AIRBORNE", 2);
	flag_flying = _script_const(time_script, "FLAG_FLYING", 4);
	flag_running = _script_const(time_script, "FLAG_RUNNING", 8);
	stance_shift = _script_const(time_script, "STANCE_SHIFT", 4);
	s_t = _script_const(time_script, "_T", 0);
	s_x = _script_const(time_script, "_X", 1);
	s_y = _script_const(time_script, "_Y", 2);
	s_z = _script_const(time_script, "_Z", 3);
	s_yaw = _script_const(time_script, "_YAW", 4);
	s_pitch = _script_const(time_script, "_PITCH", 5);
	s_vx = _script_const(time_script, "_VX", 6);
	s_vy = _script_const(time_script, "_VY", 7);
	s_vz = _script_const(time_script, "_VZ", 8);
	s_bx = _script_const(time_script, "_BX", 9);
	s_by = _script_const(time_script, "_BY", 10);
	s_white = _script_const(time_script, "_WHITE", 11);
	s_regen = _script_const(time_script, "_REGEN", 12);
	s_flags = _script_const(time_script, "_FLAGS", 13);
	skill_meta = _meta_key(p_classes, "skill_meta", skill_trail_script, "skill_trail");
	skill_rate = _script_const(skill_trail_script, "RATE_HZ", 30.0);
	max_skills = _script_const(skill_trail_script, "MAX_SKILLS", 16);
	per_skill = _script_const(skill_trail_script, "PER_SKILL", 4);
	skill_stride = _script_const(skill_trail_script, "STRIDE", 65);
	poll = p_classes.get("poll", true);

	const int64_t slots[] = { s_t, s_x, s_y, s_z, s_yaw, s_pitch, s_vx, s_vy, s_vz, s_bx, s_by, s_white, s_regen, s_flags };
	for (const int64_t slot : slots) {
		ERR_FAIL_COND_V_MSG(slot < 0 || slot >= time_stride, false, "HeroTimeTrail.setup(): a TimeTrail slot is out of the stride.");
	}
	ERR_FAIL_COND_V_MSG(time_rate <= 0.0 || skill_rate <= 0.0 || max_skills <= 0 || per_skill < 4 || skill_stride < 1 + max_skills * per_skill,
			false, "HeroTimeTrail.setup(): the trail constants do not fit.");

	round_break.set_script(match_rules);
	is_character.set_type(character_script);
	is_ultimate.set_type(ultimate_script);
	is_shoot.set_type(shoot_script);
	time_ring = Ring();
	skill_ring = Ring();
	skill_infos.clear();
	skill_infos_epoch = 0;
	last_skill_script = nullptr;
	last_skill_info = nullptr;
	ready = true;
	return true;
}

double HeroTimeTrail::clock() {
	ERR_FAIL_COND_V(!ready, 0.0);
	return _clock();
}

// TimeTrail.sample(body).
void HeroTimeTrail::sample_time(Object *p_body) {
	ERR_FAIL_COND(!ready);
	ERR_FAIL_NULL(p_body);
	const int64_t frame = (int64_t)Engine::get_singleton()->get_physics_frames();
	const double now = _clock();
	if (poll) {
		_poll(frame, now);
	}

	Object *trail = _trail_of(p_body, time_meta, time_script);
	if (!trail) {
		return;
	}
	if (!_record_time(trail, p_body, now)) {
		trail_record.call(trail, p_body, now);
	}
}

// SkillTrail.sample(body).
void HeroTimeTrail::sample_skills(Object *p_body) {
	ERR_FAIL_COND(!ready);
	ERR_FAIL_NULL(p_body);
	Object *loadout = c_skill_loadout.read_object(p_body);
	if (!loadout) {
		return;
	}

	Object *trail = _trail_of(p_body, skill_meta, skill_trail_script);
	if (!trail) {
		return;
	}
	const double now = _clock();
	if (!_record_skills(trail, loadout, now)) {
		trail_record.call(trail, loadout, now);
	}
}

void HeroTimeTrail::record_time(Object *p_trail, Object *p_body, double p_now) {
	ERR_FAIL_COND(!ready);
	ERR_FAIL_NULL(p_trail);
	if (!_record_time(p_trail, p_body, p_now)) {
		trail_record.call(p_trail, p_body, p_now);
	}
}

void HeroTimeTrail::record_skills(Object *p_trail, Object *p_loadout, double p_now) {
	ERR_FAIL_COND(!ready);
	ERR_FAIL_NULL(p_trail);
	if (!_record_skills(p_trail, p_loadout, p_now)) {
		trail_record.call(p_trail, p_loadout, p_now);
	}
}

void HeroTimeTrail::_bind_methods() {
	ClassDB::bind_method(D_METHOD("setup", "classes"), &HeroTimeTrail::setup);
	ClassDB::bind_method(D_METHOD("clock"), &HeroTimeTrail::clock);
	ClassDB::bind_method(D_METHOD("sample_time", "body"), &HeroTimeTrail::sample_time);
	ClassDB::bind_method(D_METHOD("sample_skills", "body"), &HeroTimeTrail::sample_skills);
	ClassDB::bind_method(D_METHOD("record_time", "trail", "body", "now"), &HeroTimeTrail::record_time);
	ClassDB::bind_method(D_METHOD("record_skills", "trail", "loadout", "now"), &HeroTimeTrail::record_skills);
}
