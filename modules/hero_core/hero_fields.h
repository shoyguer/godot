/**************************************************************************/
/*  hero_fields.h                                                         */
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

// One plain variable of a game script, read from native code each tick without a call: the first read
// on a script finds the variable's slot in the GDScript instance, the next reads take the slot at once.
// The slot is found again when the object runs another script or any script recompiles (the epoch of
// GDScript's name caches). A variable with a getter, a native property, or an object without a GDScript
// reads through Object::get(), so the value is always what `object.name` gives in GDScript.
class HeroField {
	StringName name;
	const GDScript *script = nullptr;
	uint32_t epoch = 0;
	int index = -1;

public:
	HeroField() {}
	explicit HeroField(const StringName &p_name) :
			name(p_name) {}

	const StringName &get_name() const { return name; }

	Variant read(const Object *p_object) {
		if (unlikely(!p_object)) {
			return Variant();
		}

		ScriptInstance *instance = p_object->get_script_instance();
		if (instance && instance->get_language() == GDScriptLanguage::get_singleton()) {
			const GDScriptInstance *gd_instance = static_cast<const GDScriptInstance *>(instance);
			const GDScript *gd_script = gd_instance->get_gdscript();
			const uint32_t now = GDScript::name_cache_epoch.get();
			if (gd_script != script || now != epoch) {
				script = gd_script;
				epoch = now;
				index = -1;
				if (gd_script) {
					const auto *info = gd_script->debug_get_member_indices().getptr(name);
					if (info && info->getter == StringName()) {
						index = info->index;
					}
				}
			}
			if (index >= 0 && index < gd_instance->member_count()) {
				return gd_instance->member_by_index(index);
			}
		}

		return p_object->get(name);
	}

	Object *read_object(const Object *p_object) {
		return read(p_object).get_validated_object();
	}
};
