#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/nav/nav.h>
#include <limen/engine/agent/agent.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/memory/unordered_map.h>
#include <limen/engine/property/property.h>

namespace limen {
	namespace NavAgentBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		// a character walking the nav mesh to a point or place, playing walk and idle
		// moved, not simulated: no body, so what the mesh doesn't know of is not in the way
		struct Stop { limen::stl::string place; float from = 0.0f, to = 24.0f; bool timed = false; };
		// "random", seeded by its name, or trait weights, the rest 1
		struct Personality { bool random = false, weighted = false; limen::agent::Traits traits; };
		// property change flags
		enum Changes : uint32_t { TRAITS = 1, WANDER = 2 }; // its character, its next wait
		LIMEN_BEHAVIOR_DEFINE_STATE(
			struct {
				float speed = 1.4f;
				float turn = 6.0f; // radians a second
				float arrive = 0.3f; // metres: a step is reached within this
				float stride = 1.4f;
				limen::stl::string idle = "idle_subtle";
				limen::stl::string walk = "walk_all";
				limen::stl::string bed, chair;
				limen::stl::vector<limen::stl::string> idles;
				limen::stl::string rest, gesture;
				struct { bool enabled = false; pod::Vector2f pause = { 2.0f, 8.0f }; limen::stl::vector<limen::stl::string> places; limen::stl::vector<Stop> routine; } wander; // pause: min, max seconds
				limen::stl::string home;
				limen::stl::string start; // "home": placed in its house once the mesh is there
				bool voice = false; // speaks its lines through llm:VALL-E.synthesize
				Personality personality;
				struct {
					bool enabled = false;
					bool model = false;
					float timeout = 30.0f;
					bool traits = false, randomTraits = false; // of its personality
					limen::agent::Traits character;
				} brain;
				struct { float radius = 0.7f; } avoid;
				struct { float range = 1.6f; float cooldown = 5.0f; } doors;
			} settings;
			limen::agent::Brain brain; // needs, memory, decisions
			limen::stl::string speech; // shown over its head
			double speechUntil = 0.0;
			double restUntil = 0.0;
			limen::stl::string settled;
			pod::Vector3f standAt = {}; float standYaw = 0.0f;
			limen::stl::string idleNow; // the idle it stands in
			uint64_t request = 0;
			double asked = 0.0;
			bool characterSet = false;
			double brainTime = -1.0; // town time its needs are at
			size_t stop = 0; // index into its routine
			float waiting = -1.0f;
			uint32_t random = 0;
			limen::stl::unordered_map<size_t, double> opened;
			double doorsLooked = 0.0;
			limen::nav::Path path;
			size_t next = 0; // step it walks to
			pod::Vector3f from = {}; // start of its current leg
			pod::Vector3f goal = {};
			bool moving = false;
			bool grounded = false; // snapped to the mesh floor, once
			bool yawKnown = false;
			float yaw = 0.0f;
			limen::stl::string status = "idle"; // idle | walking | arrived | no way
			limen::stl::string playing = "";

			static const limen::property::Table& properties();
		);
		// derived state, once its description is read
		void LIMEN_API loaded( State& );

		// false when there is no way: no mesh, or an end off it
		bool LIMEN_API goTo( limen::Object& agent, const pod::Vector3f& at );
		// to the nearest area of a named place of the map
		bool LIMEN_API goToPlace( limen::Object& agent, const limen::stl::string& place );
		void LIMEN_API stop( limen::Object& agent );
		// picks its own places when idle; `places` limits them
		void LIMEN_API wander( limen::Object& agent, bool on );
		float LIMEN_API hour();
		double LIMEN_API time();
	}
}
namespace limen {
	namespace property {
		// a routine stop: a place name, or { place, from, to } hours
		template<> struct CodecOf<limen::NavAgentBehavior::Stop> {
			using T = limen::NavAgentBehavior::Stop;
			static Codec make() { Codec c = { Kind::OTHER, "stop",
				[]( const Codec&, void* f, const ext::json::Value& j ) {
					T stop;
					if ( j.is_object() ) {
						const bool from = j.contains( "from" ) && !j["from"].is_null(), to = j.contains( "to" ) && !j["to"].is_null();
						if ( j.contains( "place" ) ) stop.place = j["place"].as<limen::stl::string>( "" );
						if ( from ) stop.from = j["from"].as<float>( 0.0f );
						if ( to ) stop.to = j["to"].as<float>( 24.0f );
						stop.timed = from || to;
					} else stop.place = j.as<limen::stl::string>( "" );
					*(T*) f = stop;
					return true;
				},
				[]( const Codec&, const void* f, ext::json::Value& j ) {
					const T& stop = *(const T*) f;
					if ( !stop.timed ) { j = stop.place; return; }
					j = ext::json::Value();
					j["place"] = stop.place; j["from"] = stop.from; j["to"] = stop.to;
				},
				[]( const Codec&, const void* a, const void* b ) { const T& x = *(const T*) a; const T& y = *(const T*) b; return x.place == y.place && x.timed == y.timed && x.from == y.from && x.to == y.to; },
				nullptr,
				[]( const Codec&, const void* f, limen::stl::writer& w ) { const T& stop = *(const T*) f; bytes::put( w, stop.place ); bytes::put( w, stop.timed ); bytes::put( w, stop.from ); bytes::put( w, stop.to ); },
				[]( const Codec&, void* f, limen::stl::reader& r ) { T& stop = *(T*) f; bytes::get( r, stop.place ); bytes::get( r, stop.timed ); bytes::get( r, stop.from ); return bytes::get( r, stop.to ); } };
				c.shapes = []( const Codec&, const void* f ) -> size_t { return ( (const T*) f )->timed ? shape::OBJECT : shape::STRING; };
				return c; }
		};
		// "random", or { sociable, hardy, errands, curious, diligent, persona }
		template<> struct CodecOf<limen::NavAgentBehavior::Personality> {
			using T = limen::NavAgentBehavior::Personality;
			static Codec make() { Codec c = { Kind::OTHER, "random or traits",
				[]( const Codec&, void* f, const ext::json::Value& j ) {
					T p;
					if ( j.is_string() ) { if ( j.get<limen::stl::string>() != "random" ) return false; p.random = true; }
					else if ( j.is_object() ) {
						p.weighted = true;
						const auto weigh = [&]( const char* key, float& w ) { if ( j.contains( key ) && j[key].is_number() ) w = (float) j[key].get<double>(); };
						weigh( "sociable", p.traits.sociable ); weigh( "hardy", p.traits.hardy ); weigh( "errands", p.traits.errands ); weigh( "curious", p.traits.curious ); weigh( "diligent", p.traits.diligent );
						if ( j.contains( "persona" ) && j["persona"].is_string() ) p.traits.persona = j["persona"].get<limen::stl::string>();
					} else return false;
					*(T*) f = p;
					return true;
				},
				[]( const Codec&, const void* f, ext::json::Value& j ) {
					const T& p = *(const T*) f;
					j = ext::json::Value();
					if ( p.random ) { j = "random"; return; }
					if ( !p.weighted ) return;
					j["sociable"] = p.traits.sociable; j["hardy"] = p.traits.hardy; j["errands"] = p.traits.errands; j["curious"] = p.traits.curious; j["diligent"] = p.traits.diligent;
					if ( !p.traits.persona.empty() ) j["persona"] = p.traits.persona;
				},
				[]( const Codec&, const void* a, const void* b ) {
					const T& x = *(const T*) a; const T& y = *(const T*) b;
					return x.random == y.random && x.weighted == y.weighted && x.traits.sociable == y.traits.sociable && x.traits.hardy == y.traits.hardy && x.traits.errands == y.traits.errands
						&& x.traits.curious == y.traits.curious && x.traits.diligent == y.traits.diligent && x.traits.persona == y.traits.persona;
				},
				&assignWhole<T>,
				[]( const Codec&, const void* f, limen::stl::writer& w ) {
					const T& p = *(const T*) f;
					bytes::put( w, p.random ); bytes::put( w, p.weighted );
					bytes::put( w, p.traits.sociable ); bytes::put( w, p.traits.hardy ); bytes::put( w, p.traits.errands ); bytes::put( w, p.traits.curious ); bytes::put( w, p.traits.diligent );
					bytes::put( w, p.traits.persona );
				},
				[]( const Codec&, void* f, limen::stl::reader& r ) {
					T& p = *(T*) f;
					bytes::get( r, p.random ); bytes::get( r, p.weighted );
					bytes::get( r, p.traits.sociable ); bytes::get( r, p.traits.hardy ); bytes::get( r, p.traits.errands ); bytes::get( r, p.traits.curious ); bytes::get( r, p.traits.diligent );
					return bytes::get( r, p.traits.persona );
				} };
				c.shapes = []( const Codec&, const void* f ) -> size_t {
					const T& p = *(const T*) f;
					if ( p.random || !p.weighted ) return p.random ? shape::STRING : shape::NONE;
					size_t seed = shape::OBJECT; // traits, with a persona or not
					if ( !p.traits.persona.empty() ) limen::hash( seed, limen::stl::string( "persona" ) );
					return seed;
				};
				return c; }
		};
	}
}
