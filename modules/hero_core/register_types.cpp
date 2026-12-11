/**************************************************************************/
/*  register_types.cpp                                                    */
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

#include "register_types.h"

#include "hero_anim_lod.h"
#include "hero_anim_sync_core.h"
#include "hero_body_core.h"
#include "hero_bot_aim.h"
#include "hero_bot_drive.h"
#include "hero_bot_hands.h"
#include "hero_bot_legs.h"
#include "hero_bot_pilot.h"
#include "hero_bot_tactics.h"
#include "hero_ledge_core.h"
#include "hero_motion_core.h"
#include "hero_skill_core.h"
#include "hero_skill_loadout_core.h"
#include "hero_step_mount.h"
#include "hero_tick_smoother.h"
#include "hero_time_trail.h"
#include "hero_trail.h"
#include "hero_trail_3d.h"
#include "hero_vitals_core.h"

#include "core/object/class_db.h"

void initialize_hero_core_module(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}

	GDREGISTER_CLASS(HeroAnimLodCore);
	GDREGISTER_CLASS(HeroAnimSyncCore);
	GDREGISTER_CLASS(HeroBodyCore);
	GDREGISTER_CLASS(HeroBotAim);
	GDREGISTER_CLASS(HeroBotDrive);
	GDREGISTER_CLASS(HeroBotHands);
	GDREGISTER_CLASS(HeroBotLegs);
	GDREGISTER_CLASS(HeroBotPilot);
	GDREGISTER_CLASS(HeroBotTactics);
	GDREGISTER_CLASS(HeroLedgeCore);
	GDREGISTER_CLASS(HeroMotionCore);
	GDREGISTER_CLASS(HeroSkillCore);
	GDREGISTER_CLASS(HeroSkillLoadoutCore);
	GDREGISTER_CLASS(HeroStepMount);
	GDREGISTER_CLASS(HeroTickSmoother);
	GDREGISTER_CLASS(HeroTimeTrail);
	GDREGISTER_CLASS(HeroTrailCore);
	GDREGISTER_CLASS(HeroTrail3D);
	GDREGISTER_CLASS(HeroVitalsCore);
}

void uninitialize_hero_core_module(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}
}
