/**************************************************************************/
/*  hero_bot_fields.h                                                     */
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

#include "modules/gdscript/gdscript.h"

#include "core/object/object.h"
#include "core/object/script_language.h"
#include "core/string/string_name.h"
#include "core/variant/variant.h"

// Field reads and type tests the bot cores make on game scripts many times a tick.

// One variable of a game script, read without a call. Like HeroField (hero_fields.h), but it keeps the
// slot of up to four scripts, since the bot cores read the same name on bodies of several hero scripts
// (a bot, a player, a dummy). A variable with a getter, a native property, or an object without a
// GDScript reads through Object::get(). Writes go through Object::set(), so typed members convert and
// setters run as with `object.name = value` in GDScript.
class HeroBotField {
	static constexpr int WAYS = 4;

	struct Way {
		const GDScript *script = nullptr;
		int index = -1;
	};

	StringName name;
	Way ways[WAYS];
	uint32_t epoch = 0;
	int next = 0;

	int _index_of(const GDScript *p_script) {
		const uint32_t now = GDScript::name_cache_epoch.get();
		if (now != epoch) {
			epoch = now;
			for (Way &way : ways) {
				way = Way();
			}
			next = 0;
		}
		for (const Way &way : ways) {
			if (way.script == p_script) {
				return way.index;
			}
		}
		Way &way = ways[next];
		next = (next + 1) % WAYS;
		way.script = p_script;
		way.index = -1;
		const auto *info = p_script->debug_get_member_indices().getptr(name);
		if (info && info->getter == StringName()) {
			way.index = info->index;
		}
		return way.index;
	}

public:
	HeroBotField() {}
	explicit HeroBotField(const char *p_name) :
			name(p_name) {}

	const StringName &get_name() const { return name; }

	// The member slot of the variable in p_object, or null when it reads through Object::get(). Valid until
	// the object's members change; the typed reads below take their value from it without a Variant copy
	// (no reference count traffic for objects).
	const Variant *slot(const Object *p_object) {
		ScriptInstance *instance = p_object->get_script_instance();
		if (instance && instance->get_language() == GDScriptLanguage::get_singleton()) {
			const GDScriptInstance *gd_instance = static_cast<const GDScriptInstance *>(instance);
			const GDScript *gd_script = gd_instance->get_gdscript();
			if (gd_script) {
				const int index = _index_of(gd_script);
				if (index >= 0 && index < gd_instance->member_count()) {
					return &gd_instance->member_by_index(index);
				}
			}
		}
		return nullptr;
	}

	Variant read(const Object *p_object) {
		if (unlikely(!p_object)) {
			return Variant();
		}
		const Variant *value = slot(p_object);
		return value ? *value : p_object->get(name);
	}

	Object *object(const Object *p_object) {
		if (unlikely(!p_object)) {
			return nullptr;
		}
		const Variant *value = slot(p_object);
		return value ? value->get_validated_object() : p_object->get(name).get_validated_object();
	}
	double real(const Object *p_object) {
		if (unlikely(!p_object)) {
			return 0.0;
		}
		const Variant *value = slot(p_object);
		return value ? (double)*value : (double)p_object->get(name);
	}
	bool boolean(const Object *p_object) {
		if (unlikely(!p_object)) {
			return false;
		}
		const Variant *value = slot(p_object);
		return value ? value->booleanize() : p_object->get(name).booleanize();
	}
	int64_t integer(const Object *p_object) {
		if (unlikely(!p_object)) {
			return 0;
		}
		const Variant *value = slot(p_object);
		return value ? (int64_t)*value : (int64_t)p_object->get(name);
	}
	Vector3 vector3(const Object *p_object) {
		if (unlikely(!p_object)) {
			return Vector3();
		}
		const Variant *value = slot(p_object);
		return value ? (Vector3)*value : (Vector3)p_object->get(name);
	}

	void write(Object *p_object, const Variant &p_value) const {
		if (p_object) {
			p_object->set(name, p_value);
		}
	}
};

// True when the script of p_object is p_script or extends it, the test of GDScript's `is` with a script
// type. The answer per object script is kept until any script recompiles.
class HeroBotKind {
	static constexpr int WAYS = 8;

	struct Way {
		const Script *script = nullptr;
		bool answer = false;
	};

	Ref<Script> type;
	Way ways[WAYS];
	uint32_t epoch = 0;
	int next = 0;

public:
	void set_type(const Ref<Script> &p_type) {
		type = p_type;
		epoch = 0;
	}
	const Ref<Script> &get_type() const { return type; }

	bool test(const Object *p_object) {
		if (!p_object || type.is_null()) {
			return false;
		}
		ScriptInstance *instance = p_object->get_script_instance();
		if (!instance) {
			return false;
		}
		// A GDScript instance hands its script without a reference; get_script() would add and drop one.
		const Script *script = instance->get_language() == GDScriptLanguage::get_singleton()
				? static_cast<const Script *>(static_cast<const GDScriptInstance *>(instance)->get_gdscript())
				: instance->get_script().ptr();
		const uint32_t now = GDScript::name_cache_epoch.get();
		if (now != epoch) {
			epoch = now;
			for (Way &way : ways) {
				way = Way();
			}
			next = 0;
		}
		for (const Way &way : ways) {
			if (way.script == script && script) {
				return way.answer;
			}
		}
		bool answer = false;
		const Script *walk = script;
		while (walk) {
			if (walk == type.ptr()) {
				answer = true;
				break;
			}
			walk = walk->get_base_script().ptr();
		}
		Way &way = ways[next];
		next = (next + 1) % WAYS;
		way.script = script;
		way.answer = answer;
		return answer;
	}

	bool test(const Variant &p_value) { return test(p_value.get_validated_object()); }
};
