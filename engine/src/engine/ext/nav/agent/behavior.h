#pragma once

#include <uf/config.h>
#include <uf/ext/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/nav/nav.h>
#include <uf/engine/agent/agent.h>
#include <uf/utils/math/vector.h>
#include <uf/utils/memory/unordered_map.h>
#include <uf/engine/property/property.h>

namespace ext {
	namespace NavAgentBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		// a character that walks where the nav mesh (ext::NavBehavior) lets it: finds the way to a point or place, follows it, plays walk and idle
		// it is moved, not simulated: no body, so what the mesh doesn't know of is not in the way
		struct Stop { uf::stl::string place; float from = 0.0f, to = 24.0f; bool timed = false; };
		// "random" (seeded by its name), or trait weights (the rest 1)
		struct Personality { bool random = false, weighted = false; uf::agent::Traits traits; };
		// what a change of a property makes again (uf::property)
		enum Changes : uint32_t { TRAITS = 1, WANDER = 2 }; // what it is like, its next wait
		UF_BEHAVIOR_DEFINE_METADATA(
			struct {
				float speed = 1.4f;
				float turn = 6.0f; // radians a second
				float arrive = 0.3f; // metres: a step is reached within this
				float stride = 1.4f;
				uf::stl::string idle = "idle_subtle";
				uf::stl::string walk = "walk_all";
				uf::stl::string bed, chair;
				uf::stl::vector<uf::stl::string> idles;
				uf::stl::string rest, gesture;
				struct { bool enabled = false; pod::Vector2f pause = { 2.0f, 8.0f }; uf::stl::vector<uf::stl::string> places; uf::stl::vector<Stop> routine; } wander; // (pause: seconds, least and most)
				uf::stl::string home;
				uf::stl::string start; // "home": placed in its house once the mesh is there
				bool voice = false; // says its lines aloud through llm:VALL-E.synthesize
				Personality personality;
				struct {
					bool enabled = false;
					bool model = false;
					float timeout = 30.0f;
					bool traits = false, randomTraits = false; // (of its personality)
					uf::agent::Traits character;
				} brain;
				struct { float radius = 0.7f; } avoid;
				struct { float range = 1.6f; float cooldown = 5.0f; } doors;
			} settings;
			uf::agent::Brain brain; // what it needs, remembers and has decided
			uf::stl::string said;
			double saidUntil = 0.0;
			double restUntil = 0.0; // until when it rests
			uf::stl::string settled;
			pod::Vector3f standAt = {}; float standYaw = 0.0f;
			uf::stl::string idleNow; // the idle that it is standing in
			uint64_t request = 0;
			double asked = 0.0;
			bool characterSet = false;
			double brainTime = -1.0; // the town's time that its needs are of
			size_t stop = 0; // where it is in its routine
			float waiting = -1.0f;
			uint32_t random = 0;
			uf::stl::unordered_map<size_t, double> opened;
			double doorsLooked = 0.0;
			uf::nav::Path path;
			size_t next = 0; // the step that it is going to
			pod::Vector3f from = {}; // where the leg that it is on began
			pod::Vector3f goal = {};
			bool moving = false;
			bool grounded = false; // put on the floor of the mesh, once
			bool yawKnown = false;
			float yaw = 0.0f;
			uf::stl::string status = "idle"; // idle | walking | arrived | no way
			uf::stl::string playing = "";

			void loaded(); // what its values make of it once they are read (its description's, as it is made)
			static const uf::property::Table& properties();
		);

		// To a point of the world; false when there is no way (no mesh, or an end that is not on it)
		bool UF_API goTo( uf::Object& agent, const pod::Vector3f& at );
		// To the nearest area of a place of the map, by name
		bool UF_API goToPlace( uf::Object& agent, const uf::stl::string& place );
		void UF_API stop( uf::Object& agent );
		// Whether it goes to places of its own when it has nowhere to go (and `places`: only to these)
		void UF_API wander( uf::Object& agent, bool on );
		float UF_API hour();
		double UF_API time();
	}
}
namespace uf {
	namespace property {
		// a stop of a routine: its place's name, or { place, from, to } (the hours it is gone to between)
		template<> struct CodecOf<ext::NavAgentBehavior::Stop> {
			using T = ext::NavAgentBehavior::Stop;
			static Codec make() { return { Kind::OTHER, "stop",
				[]( void* f, const ext::json::Value& j ) {
					T stop;
					if ( j.is_object() ) {
						const bool from = j.contains( "from" ) && !j["from"].is_null(), to = j.contains( "to" ) && !j["to"].is_null();
						if ( j.contains( "place" ) ) stop.place = j["place"].as<uf::stl::string>( "" );
						if ( from ) stop.from = j["from"].as<float>( 0.0f );
						if ( to ) stop.to = j["to"].as<float>( 24.0f );
						stop.timed = from || to;
					} else stop.place = j.as<uf::stl::string>( "" );
					*(T*) f = stop;
					return true;
				},
				[]( const void* f, ext::json::Value& j ) {
					const T& stop = *(const T*) f;
					if ( !stop.timed ) { j = stop.place; return; }
					j = ext::json::Value();
					j["place"] = stop.place; j["from"] = stop.from; j["to"] = stop.to;
				},
				[]( const void* a, const void* b ) { const T& x = *(const T*) a; const T& y = *(const T*) b; return x.place == y.place && x.timed == y.timed && x.from == y.from && x.to == y.to; },
				nullptr,
				[]( const void* f, uf::stl::writer& w ) { const T& stop = *(const T*) f; bytes::put( w, stop.place ); bytes::put( w, stop.timed ); bytes::put( w, stop.from ); bytes::put( w, stop.to ); },
				[]( void* f, uf::stl::reader& r ) { T& stop = *(T*) f; bytes::get( r, stop.place ); bytes::get( r, stop.timed ); bytes::get( r, stop.from ); return bytes::get( r, stop.to ); } }; }
		};
		// "random", or { sociable, hardy, errands, curious, diligent, persona }
		template<> struct CodecOf<ext::NavAgentBehavior::Personality> {
			using T = ext::NavAgentBehavior::Personality;
			static Codec make() { return { Kind::OTHER, "random or traits",
				[]( void* f, const ext::json::Value& j ) {
					T p;
					if ( j.is_string() ) { if ( j.get<uf::stl::string>() != "random" ) return false; p.random = true; }
					else if ( j.is_object() ) {
						p.weighted = true;
						const auto weigh = [&]( const char* key, float& w ) { if ( j.contains( key ) && j[key].is_number() ) w = (float) j[key].get<double>(); };
						weigh( "sociable", p.traits.sociable ); weigh( "hardy", p.traits.hardy ); weigh( "errands", p.traits.errands ); weigh( "curious", p.traits.curious ); weigh( "diligent", p.traits.diligent );
						if ( j.contains( "persona" ) && j["persona"].is_string() ) p.traits.persona = j["persona"].get<uf::stl::string>();
					} else return false;
					*(T*) f = p;
					return true;
				},
				[]( const void* f, ext::json::Value& j ) {
					const T& p = *(const T*) f;
					j = ext::json::Value();
					if ( p.random ) { j = "random"; return; }
					if ( !p.weighted ) return;
					j["sociable"] = p.traits.sociable; j["hardy"] = p.traits.hardy; j["errands"] = p.traits.errands; j["curious"] = p.traits.curious; j["diligent"] = p.traits.diligent;
					if ( !p.traits.persona.empty() ) j["persona"] = p.traits.persona;
				},
				[]( const void* a, const void* b ) {
					const T& x = *(const T*) a; const T& y = *(const T*) b;
					return x.random == y.random && x.weighted == y.weighted && x.traits.sociable == y.traits.sociable && x.traits.hardy == y.traits.hardy && x.traits.errands == y.traits.errands
						&& x.traits.curious == y.traits.curious && x.traits.diligent == y.traits.diligent && x.traits.persona == y.traits.persona;
				},
				&assignWhole<T>,
				[]( const void* f, uf::stl::writer& w ) {
					const T& p = *(const T*) f;
					bytes::put( w, p.random ); bytes::put( w, p.weighted );
					bytes::put( w, p.traits.sociable ); bytes::put( w, p.traits.hardy ); bytes::put( w, p.traits.errands ); bytes::put( w, p.traits.curious ); bytes::put( w, p.traits.diligent );
					bytes::put( w, p.traits.persona );
				},
				[]( void* f, uf::stl::reader& r ) {
					T& p = *(T*) f;
					bytes::get( r, p.random ); bytes::get( r, p.weighted );
					bytes::get( r, p.traits.sociable ); bytes::get( r, p.traits.hardy ); bytes::get( r, p.traits.errands ); bytes::get( r, p.traits.curious ); bytes::get( r, p.traits.diligent );
					return bytes::get( r, p.traits.persona );
				} }; }
		};
	}
}
