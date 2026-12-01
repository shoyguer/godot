/**************************************************************************/
/*  hero_body_parts.h                                                     */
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

#include "core/object/object.h"
#include "core/object/script_language.h"
#include "core/variant/typed_array.h"
#include "scene/3d/physics/collision_object_3d.h"

// One method of a shared game script (Character, Hero, HealthComponent...) that native code runs in
// place of the script. is_base() tells whether an object still runs the shared version: its script is
// the base script, or extends it without defining the method again. A hero or a subclass that defines
// the method again gets it called through the Object, so its override keeps deciding. The answer is
// kept per script and found again when any script recompiles (the epoch of GDScript's name caches).
class HeroOverride {
	StringName method;
	const GDScript *script = nullptr;
	const GDScript *base = nullptr;
	uint32_t epoch = 0;
	bool own = false;

public:
	explicit HeroOverride(const StringName &p_method) :
			method(p_method) {}

	const StringName &get_method() const { return method; }

	bool is_base(const Object *p_object, const GDScript *p_base) {
		if (unlikely(!p_object || !p_base)) {
			return false;
		}
		ScriptInstance *instance = p_object->get_script_instance();
		if (!instance || instance->get_language() != GDScriptLanguage::get_singleton()) {
			return false;
		}
		const GDScript *gd_script = static_cast<const GDScriptInstance *>(instance)->get_gdscript();
		const uint32_t now = GDScript::name_cache_epoch.get();
		if (gd_script != script || p_base != base || now != epoch) {
			script = gd_script;
			base = p_base;
			epoch = now;
			own = false;
			const GDScript *walk = gd_script;
			while (walk) {
				if (walk == p_base) {
					own = true;
					break;
				}
				if (walk->get_member_functions().has(method)) {
					break;
				}
				walk = walk->get_base().ptr();
			}
		}
		return own;
	}
};

// The GDScript class behind a Ref<Script> handed over by the game, or null.
static inline const GDScript *hero_gdscript(const Ref<Script> &p_script) {
	return Object::cast_to<GDScript>(p_script.ptr());
}

// `object is Script`: the object runs the script or one that extends it.
static inline bool hero_is_script(const Object *p_object, const Ref<Script> &p_script) {
	if (!p_object || p_script.is_null()) {
		return false;
	}
	ScriptInstance *instance = p_object->get_script_instance();
	if (!instance) {
		return false;
	}
	Ref<Script> script = instance->get_script();
	return script.is_valid() && script->inherits_script(p_script);
}

// The hit volumes of a Character: Character.combat_rids(), the body RID, the head, torso and legs
// hurtboxes and the boxes added on top, such as a tail.
class HeroHitVolumes {
	HeroField f_head{ "_hurt_head" };
	HeroField f_torso{ "_hurt_body" };
	HeroField f_legs{ "_hurt_legs" };
	HeroField f_extra{ "_extra_hurtboxes" };
	HeroOverride o_combat_rids{ "combat_rids" };

	static RID _rid(Object *p_box) {
		CollisionObject3D *box = Object::cast_to<CollisionObject3D>(p_box);
		return box ? box->get_rid() : RID();
	}

public:
	// Character.combat_rids() of p_character. A script that defines combat_rids() again answers itself,
	// unless p_from_script: Character.combat_rids() itself asks, so its own code is what runs.
	TypedArray<RID> rids(Object *p_character, const GDScript *p_character_script, bool p_from_script = false) {
		if (!p_from_script && !o_combat_rids.is_base(p_character, p_character_script)) {
			return TypedArray<RID>(p_character->call(o_combat_rids.get_method()));
		}

		TypedArray<RID> out;
		out.push_back(_rid(p_character));
		Object *boxes[3] = { f_head.read_object(p_character), f_torso.read_object(p_character), f_legs.read_object(p_character) };
		for (Object *box : boxes) {
			if (box) {
				out.push_back(_rid(box));
			}
		}

		// The script skips a box freed without remove_hurtbox(), as is_instance_valid() does.
		const Array extra = f_extra.read(p_character);
		for (int i = 0; i < extra.size(); i++) {
			Object *box = extra[i].get_validated_object();
			if (box) {
				out.push_back(_rid(box));
			}
		}
		return out;
	}
};
