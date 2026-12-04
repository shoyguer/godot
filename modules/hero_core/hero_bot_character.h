/**************************************************************************/
/*  hero_bot_character.h                                                  */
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

#include "hero_body_core.h"
#include "hero_body_parts.h"
#include "hero_bot_fields.h"
#include "hero_vitals_core.h"

#include "scene/main/node.h"

// Character methods the bot cores ask many times a tick whose GDScript only hands the question to the
// body's native core (`if _vitals_core: return _vitals_core.x()`) or reads two plain variables. Here they
// answer without a script call when the body runs Character's own method (HeroOverride), its core is
// there (the script's own guard) and the variables read are plain members. Anything else (a hero that
// defines the method again, a body without its core, a stand-in script of a check, a freed argument)
// calls the script as before, through Object::call().
class HeroBotCharacter {
	Ref<Script> character_script;
	const GDScript *character_gd = nullptr;
	HeroBotKind is_character;
	// Character.DUMMY_PEER_ID, when the script has it.
	bool has_dummy_peer_id = false;
	int64_t dummy_peer_id = -1;

	HeroBotField f_vitals_core{ "_vitals_core" };
	HeroBotField f_body_core{ "_body_core" };
	HeroBotField f_is_dummy{ "is_dummy" };
	HeroBotField f_dummy_peer_id{ "dummy_peer_id" };
	HeroBotField f_identity_concealed{ "_identity_concealed" };
	HeroBotField f_smoke_concealed{ "_smoke_concealed" };
	HeroOverride o_is_ally_of{ "is_ally_of" };
	HeroOverride o_is_critical{ "is_critical" };
	HeroOverride o_health_fraction{ "health_fraction" };
	HeroOverride o_get_peer_id{ "get_peer_id" };
	HeroOverride o_peer_id_of{ "_peer_id_of" };
	HeroOverride o_is_concealed{ "is_concealed" };

	HeroVitalsCore *_vitals(Object *p_character, HeroOverride &p_override) {
		if (!p_override.is_base(p_character, character_gd)) {
			return nullptr;
		}
		return Object::cast_to<HeroVitalsCore>(f_vitals_core.object(p_character));
	}

public:
	// p_character is the game's Character script (or a check's stand-in for it).
	void set_script(const Ref<Script> &p_character) {
		character_script = p_character;
		character_gd = hero_gdscript(p_character);
		is_character.set_type(p_character);
		has_dummy_peer_id = false;
		if (character_gd) {
			const Variant *value = character_gd->get_constants().getptr(SNAME("DUMMY_PEER_ID"));
			if (value && value->get_type() == Variant::INT) {
				has_dummy_peer_id = true;
				dummy_peer_id = *value;
			}
		}
	}

	// p_character.is_ally_of(p_other). The typed argument takes null or a Character; anything else, or a
	// freed object, goes to the script, which reports it as before.
	bool is_ally_of(Object *p_character, const Variant &p_other) {
		const bool plain = p_other.get_type() == Variant::NIL ||
				(p_other.get_type() == Variant::OBJECT && (p_other.get_validated_object() == nullptr ? p_other.is_null() : is_character.test(p_other)));
		HeroVitalsCore *core = plain ? _vitals(p_character, o_is_ally_of) : nullptr;
		if (core) {
			return core->is_ally_of(p_other);
		}
		return p_character->call(SNAME("is_ally_of"), p_other).booleanize();
	}

	// p_character.is_critical().
	bool is_critical(Object *p_character) {
		HeroVitalsCore *core = _vitals(p_character, o_is_critical);
		if (core) {
			return core->is_critical();
		}
		return p_character->call(SNAME("is_critical")).booleanize();
	}

	// p_character.health_fraction().
	double health_fraction(Object *p_character) {
		if (o_health_fraction.is_base(p_character, character_gd)) {
			HeroBodyCore *core = Object::cast_to<HeroBodyCore>(f_body_core.object(p_character));
			if (core) {
				return core->health_fraction();
			}
		}
		return p_character->call(SNAME("health_fraction"));
	}

	// p_character.get_peer_id(): _peer_id_of(self), the dummy's id or the multiplayer authority.
	int64_t get_peer_id(Object *p_character) {
		Node *node = Object::cast_to<Node>(p_character);
		if (node && has_dummy_peer_id && o_get_peer_id.is_base(p_character, character_gd) && o_peer_id_of.is_base(p_character, character_gd)) {
			const Variant *dummy = f_is_dummy.slot(p_character);
			const Variant *dummy_id = f_dummy_peer_id.slot(p_character);
			if (dummy && dummy_id && dummy->get_type() == Variant::BOOL && dummy_id->get_type() == Variant::INT) {
				if (dummy->operator bool()) {
					const int64_t id = *dummy_id;
					return id != 0 ? id : dummy_peer_id;
				}
				return node->get_multiplayer_authority();
			}
		}
		return p_character->call(SNAME("get_peer_id"));
	}

	// p_character.is_concealed(): _identity_concealed or _smoke_concealed.
	bool is_concealed(Object *p_character) {
		if (o_is_concealed.is_base(p_character, character_gd)) {
			const Variant *identity = f_identity_concealed.slot(p_character);
			const Variant *smoke = f_smoke_concealed.slot(p_character);
			if (identity && smoke) {
				return identity->booleanize() || smoke->booleanize();
			}
		}
		return p_character->call(SNAME("is_concealed")).booleanize();
	}
};
