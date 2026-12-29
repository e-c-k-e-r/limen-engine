#pragma once

// what the NPC capability behaviours (attack.cpp, search.cpp, patrol.cpp, deploy.cpp, topple.cpp, alarm.cpp) share: the clock, sounds, clips,
// its weapon, its knowledge
#include <limen/engine/npc/behavior.h>
#include <limen/engine/animation/animator.h>
#include <limen/engine/animation/animated.h>
#include <limen/engine/inventory/behavior.h>
#include <limen/engine/inventory/inventory.h>
#include <limen/engine/inventory/weapon.h>
#include <limen/engine/property/entity.h>
#include <limen/engine/sound/sound.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/time/time.h>

#include <algorithm>
#include <cmath>

namespace limen {
	namespace npc {
		namespace common {
			using Npc = limen::NpcBehavior::State;
			using Known = limen::NpcBehavior::Known;
			inline double now() { return limen::time::simulation::current; }
			inline float uniform() { static uint32_t seed = 0x2545f491u; seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return ( seed & 0xffffff ) / (float) 0x1000000; }
			inline pod::Vector3f placeOf( limen::Object& self ) { return limen::transform::flatten( self.getComponent<pod::Transform<>>() ).position; }
			inline void say( limen::Object& self, const limen::stl::string& sound ) { if ( !sound.empty() ) limen::sound::play( self, sound ); }
			inline Task task( const char* kind, const limen::stl::string& text = "", float number = 0.0f ) { return Task{ kind, text, number }; }
			// an activity's clip once; what it stands in; how long one lasts
			inline void once( limen::Object& self, const limen::stl::string& activity ) { limen::npc::play( self, limen::npc::clipFor( self, activity ) ); }
			inline void stand( limen::Object& self, const limen::stl::string& activity ) { limen::npc::play( self, limen::npc::clipFor( self, activity ), true ); }
			inline float lengthOf( limen::Object& self, const limen::stl::string& activity ) { return limen::npc::length( self, limen::npc::clipFor( self, activity ) ); }
			inline limen::Object* weaponOf( limen::Object& self ) {
				auto* held = self.hasComponent<limen::InventoryBehavior::State>() ? limen::inventory::held( self ) : nullptr;
				return held && limen::weapon::is( *held ) ? held : nullptr;
			}
			// seconds between its weapon's shots
			inline float rateOf( limen::Object& self ) {
				float rate = 0.1f;
				if ( auto* weapon = common::weaponOf( self ) ) limen::property::get( *weapon, "weapon.primary.rate", rate );
				return std::max( rate, 0.01f );
			}
			// how near it fights from: its own reach (0: as far as it sees), no further than its weapon reaches (a club's swing)
			inline float reachOf( limen::Object& self, float own ) {
				float range = 0.0f;
				if ( auto* weapon = common::weaponOf( self ) ) limen::property::get( *weapon, "weapon.primary.range", range );
				if ( range <= 0.0f ) return own;
				return own > 0.0f ? std::min( own, range ) : range;
			}
			inline const Known* knownOf( const Npc& m, size_t uid ) { for ( const auto& k : m.run.known ) if ( k.uid == uid ) return &k; return nullptr; }
			inline const Known* enemyOf( limen::Object& self ) { const auto& m = self.getComponent<Npc>(); return m.run.enemy ? common::knownOf( m, m.run.enemy ) : nullptr; }
			// calm: no enemy, its alertness under 2
			inline bool calm( limen::Object& self ) { const auto& m = self.getComponent<Npc>(); return !m.run.enemy && m.run.alert < 2; }
			// where it is told that it is disturbed while calm
			constexpr uint64_t DISTURBED = limen::npc::SEE_HATE | limen::npc::NEW_ENEMY | limen::npc::HEAR_ANY | limen::npc::HURT | limen::npc::TIPPED | limen::npc::DISABLED;
		}
	}
}
