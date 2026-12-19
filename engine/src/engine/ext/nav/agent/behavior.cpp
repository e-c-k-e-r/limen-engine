#include <uf/config.h>
#include <uf/engine/description/description.h>
#include <uf/engine/io/io.h>
#include <uf/engine/ext.h>
#include "behavior.h"
#include <uf/utils/string/ext.h>
#include <uf/utils/io/inputs.h>
#include <uf/engine/gui/gui.h>
#include "../behavior.h"
#include "../../mover/behavior.h"

#include <uf/engine/graph/graph.h>
#include <uf/utils/io/console.h>
#include <uf/utils/text/world.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/math/quaternion.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/utils/time/time.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/singletons/pre_main.h>
#include <uf/engine/settings/settings.h>
#include <uf/engine/property/entity.h>

#include <algorithm>
#include <cmath>
#include <sstream>

namespace {
	void personalized( ext::NavAgentBehavior::Metadata& );
}

UF_BEHAVIOR_REGISTER_CPP(ext::NavAgentBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::NavAgentBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

namespace {
	pod::Vector3f worldOf( uf::Object& agent ) { return uf::transform::flatten( agent.getComponent<pod::Transform<>>() ).position; }
	float wrap( float angle ) { while ( angle > 3.14159265f ) angle -= 6.2831853f; while ( angle < -3.14159265f ) angle += 6.2831853f; return angle; }
	void play( uf::Object& self, ext::NavAgentBehavior::Metadata& metadata, const uf::stl::string& name, float speed ) {
		if ( !self.hasComponent<pod::Graph>() ) return;
		if ( metadata.playing == name ) return;
		metadata.playing = name;
		uf::graph::animate( self.getComponent<pod::Graph>(), name, speed );
	}
	// the town's day: a clock that goes from where it was set
	double& dayOffset() { static double offset = 0.0; return offset; }
	bool inHours( float hour, float from, float to ) { return from <= to ? ( from <= hour && hour < to ) : ( hour >= from || hour < to ); } // a stop that goes over midnight: 22 to 7
	bool active( const ext::NavAgentBehavior::Stop& stop, float hour ) { return !stop.timed || inHours( hour, stop.from, stop.to ); }
	uf::stl::vector<uf::Object*>& instances();
	float random( ext::NavAgentBehavior::Metadata& metadata ) { // (xorshift: [0, 1))
		uint32_t& x = metadata.random;
		x ^= x << 13; x ^= x >> 17; x ^= x << 5;
		return ( x >> 8 ) * ( 1.0f / 16777216.0f );
	}
	// push away from nearer agents, up to `radius` a second, none without a floor
	pod::Vector3f separation( uf::Object& self, const pod::Vector3f& at, float radius ) {
		pod::Vector3f push = {};
		for ( auto* other : instances() ) {
			if ( other == &self ) continue;
			const pod::Vector3f d = at - worldOf( *other );
			const float flat = std::sqrt( d.x * d.x + d.z * d.z );
			if ( flat >= radius || std::abs( d.y ) > 1.5f ) continue;
			if ( flat < 1.0e-3f ) { push.x += ( self.getUid() < other->getUid() ? 1.0f : -1.0f ); continue; }
			const float weight = ( radius - flat ) / radius;
			push.x += d.x / flat * weight; push.z += d.z / flat * weight;
		}
		return push * radius;
	}
	// doors (Movers that let agents open them) found from time to time, not every frame
	const uf::stl::vector<uf::Object*>& doors( double now ) {
		static uf::stl::vector<uf::Object*> list; static double found = -1.0e9; static void* scene = NULL;
		void* current = &uf::scene::getCurrentScene();
		if ( now - found < 3.0 && scene == current ) return list;
		found = now; scene = current; list.clear();
		for ( auto* entity : uf::scene::getCurrentScene().getGraph() ) {
			if ( !entity->hasComponent<ext::MoverBehavior::Metadata>() || !entity->hasComponent<pod::Transform<>>() ) continue;
			if ( !entity->getComponent<ext::MoverBehavior::Metadata>().npcs ) continue;
			list.emplace_back( (uf::Object*) entity );
		}
		return list;
	}
	void openDoors( uf::Object& self, ext::NavAgentBehavior::Metadata& metadata, const pod::Vector3f& at ) {
		const double now = uf::physics::time::current;
		if ( now - metadata.doorsLooked < 0.25 ) return;
		metadata.doorsLooked = now;
		for ( auto* door : doors( now ) ) {
			const pod::Vector3f d = uf::transform::flatten( door->getComponent<pod::Transform<>>() ).position - at;
			if ( d.x * d.x + d.z * d.z > metadata.settings.doors.range * metadata.settings.doors.range || std::abs( d.y ) > 3.0f ) continue;
			auto& when = metadata.opened[door->getUid()];
			if ( now - when < metadata.settings.doors.cooldown ) continue;
			when = now;
			uf::io::Message message;
			message.input = "Open";
			message.caller = message.activator = self.getUid();
			uf::io::input( *door, message );
		}
	}
	uf::stl::vector<uf::Object*>& instances() {
		static auto* list = new uf::stl::vector<uf::Object*>;
		return *list;
	}
	// speech as text over the head for as long as it takes to read, billboard, depth tested
	void speak( uf::Object& self, ext::NavAgentBehavior::Metadata& metadata, const uf::stl::string& words ) {
		metadata.said = words; metadata.saidUntil = uf::physics::time::current + 3.0 + 0.06 * (double) words.size();
		self.wake();
		if ( metadata.settings.voice ) {
			ext::json::Value payload;
			payload["text"] = words;
			payload["speaker"] = self.getName(); // the same voice each time
			payload["callback"] = FMT_FORMAT( "sound:Emit.{}", self.getUid() ); // the same hash as "sound:Emit.%UID%"
			uf::hooks.call( "llm:VALL-E.synthesize", payload );
		}
	}
	// onto the bed or chair of its home, moved there and back to where it stood when done
	bool settle( uf::Object& self, ext::NavAgentBehavior::Metadata& metadata, const uf::stl::string& kind ) {
		if ( !metadata.settled.empty() ) return true;
		const auto& pose = kind == "bed" ? metadata.settings.bed : metadata.settings.chair;
		pod::Vector3f at; float yaw = 0.0f;
		if ( pose.empty() || !ext::NavBehavior::furniture( metadata.settings.home, kind, at, yaw ) ) return false;
		auto& transform = self.getComponent<pod::Transform<>>();
		const auto here = worldOf( self );
		metadata.standAt = here; metadata.standYaw = metadata.yaw;
		transform.position = transform.position + ( at - here );
		yaw += kind == "bed" ? 1.5707963f : 0.0f;
		metadata.yaw = yaw; metadata.yawKnown = true;
		transform.orientation = uf::quaternion::axisAngle<float>( pod::Vector3f{ 0, 1, 0 }, yaw );
		metadata.settled = kind;
		return true;
	}
	void unsettle( uf::Object& self, ext::NavAgentBehavior::Metadata& metadata ) {
		if ( metadata.settled.empty() ) return;
		auto& transform = self.getComponent<pod::Transform<>>();
		transform.position = transform.position + ( metadata.standAt - worldOf( self ) );
		metadata.yaw = metadata.standYaw;
		transform.orientation = uf::quaternion::axisAngle<float>( pod::Vector3f{ 0, 1, 0 }, metadata.yaw );
		metadata.settled.clear();
	}
	// one of the idles that it has, at random
	void pickIdle( ext::NavAgentBehavior::Metadata& metadata ) {
		const auto& idles = metadata.settings.idles;
		metadata.idleNow = idles.empty() ? metadata.settings.idle : idles[std::min<size_t>( idles.size() - 1, size_t( random( metadata ) * idles.size() ) )];
	}
	// what the brain is told of the world and what it can do: walk, say
	uf::agent::Context contextOf( uf::Object& self, ext::NavAgentBehavior::Metadata& metadata ) {
		uf::agent::Context context;
		context.time = ext::NavAgentBehavior::time(); context.hour = ext::NavAgentBehavior::hour();
		context.name = self.getName(); context.home = metadata.settings.home;
		const auto at = worldOf( self );
		context.place = ext::NavBehavior::placeAt( at );
		for ( const auto& place : ext::NavBehavior::places() ) if ( place.rfind( "House", 0 ) != 0 || place == context.home ) context.places.emplace_back( place );
		for ( const auto& stop : metadata.settings.wander.routine ) if ( active( stop, context.hour ) ) { context.routine = stop.place == "@home" ? metadata.settings.home : stop.place; break; }
		context.needs = &metadata.brain.needs; context.memory = &metadata.brain.memory;
		for ( auto* other : instances() ) {
			if ( other == &self ) continue;
			const auto there = worldOf( *other );
			if ( ( there.x - at.x ) * ( there.x - at.x ) + ( there.z - at.z ) * ( there.z - at.z ) > 8.0f * 8.0f ) continue;
			size_t met = 0;
			for ( const auto& record : metadata.brain.memory.records() ) if ( record.subject == other->getName() ) ++met;
			context.nearby.push_back( { other->getName(), ext::NavBehavior::placeAt( there ), std::min( 1.0f, 0.2f * (float) met ) } );
		}
		uf::Object* me = &self;
		context.goTo = [me]( const uf::stl::string& place ) { return ext::NavAgentBehavior::goToPlace( *me, place ); };
		context.settle = [me]( const uf::stl::string& what ) { return settle( *me, me->getComponent<ext::NavAgentBehavior::Metadata>(), what ); };
		context.say = [me]( const uf::stl::string& to, const uf::stl::string& words ) {
			UF_MSG_INFO( "{}: \"{}\" (to {})", me->getName(), words, to );
			speak( *me, me->getComponent<ext::NavAgentBehavior::Metadata>(), words );
			for ( auto* other : instances() ) {
				if ( other->getName() != to ) continue;
				auto& heard = other->getComponent<ext::NavAgentBehavior::Metadata>();
				heard.brain.memory.add( { ext::NavAgentBehavior::time(), "heard", ext::NavBehavior::placeAt( worldOf( *other ) ), me->getName(), 0.5f, words }, ext::NavAgentBehavior::time() );
				heard.brain.needs.satisfy( "social", 0.4f );
			}
		};
		context.random = [&metadata]() { return random( metadata ); };
		return context;
	}
	void bring( uf::agent::Brain& brain, uf::agent::Context& context, double& was ) {
		if ( was >= 0.0 ) brain.needs.step( std::max( context.time - was, 0.0 ) );
		was = context.time;
		brain.arrive( uf::agent::standard(), context );
	}


	// the town's HUD: the clock, and what one agent is (the one pinned, else the nearest to the camera)
	struct { bool shown = true; uf::stl::string pinned; } hud;
	uf::stl::string clockOf( double hours ) {
		const double h = std::fmod( std::max( hours, 0.0 ), 24.0 );
		return FMT_FORMAT( "{:02d}:{:02d}", (int) h, (int) ( ( h - std::floor( h ) ) * 60.0 ) );
	}
	void drawHud() {
		for ( const auto& e : uf::inputs::events() ) if ( !uf::inputs::focused() && e.type == uf::inputs::Event::KEY && e.pressed && !e.repeat && uf::string::lowercase( e.text ) == "h" ) hud.shown = !hud.shown;
		if ( !hud.shown || instances().empty() || uf::scene::scenes.empty() ) return;
		const auto size = uf::gui::screen();
		const pod::Vector4f panel = { 0.035f, 0.04f, 0.055f, 0.82f }, accent = { 0.9f, 0.6f, 0.2f, 1 }, dim = { 0.6f, 0.63f, 0.68f, 1 };
		const uf::gui::Style small = { .size = 13.0f, .color = { 0.85f, 0.87f, 0.9f, 1 }, .mono = true };

		// the clock
		const double now = ext::NavAgentBehavior::time();
		const float hour = ext::NavAgentBehavior::hour();
		const char* part = hour < 6.0f || hour >= 21.0f ? "night" : hour < 12.0f ? "morning" : hour < 17.0f ? "afternoon" : "evening";
		uf::gui::rect( { 12, 12, 176, 62 }, panel );
		uf::gui::rect( { 12, 12, 176, 2 }, accent );
		uf::gui::text( { 22, 16 }, clockOf( hour ), { .size = 30.0f } );
		uf::gui::text( { 22, 52 }, FMT_FORMAT( "day {}  {}", (int) std::floor( now / 24.0 ) + 1, part ), { .size = small.size, .color = dim, .mono = true } );

		// whom
		auto& scene = uf::scene::getCurrentScene();
		const auto eye = uf::transform::flatten( scene.getController().getComponent<pod::Transform<>>() ).position;
		uf::Object* who = NULL; float nearest = 40.0f * 40.0f;
		for ( auto* agent : instances() ) {
			if ( !hud.pinned.empty() ) { if ( agent->getName() == hud.pinned ) { who = agent; break; } continue; }
			const float distance = uf::vector::distanceSquared( worldOf( *agent ), eye );
			if ( distance < nearest ) { nearest = distance; who = agent; }
		}
		if ( !who ) return;
		auto& metadata = who->getComponent<ext::NavAgentBehavior::Metadata>();
		const auto& brain = metadata.brain;
		const float width = 380.0f, pad = 10.0f, line = uf::gui::lineHeight( small );
		const size_t decisions = std::min<size_t>( brain.log.size(), 4 );
		const float height = pad * 2 + 26 + line * ( 2 + brain.needs.names().size() + decisions ) + ( metadata.said.empty() ? 0 : line ) + 8;
		const float x = 12, top = size.y - height - 12;
		uf::gui::rect( { x, top, width, height }, panel );
		uf::gui::rect( { x, top, width, 2 }, accent );
		float y = top + pad;
		const auto name = uf::gui::text( { x + pad, y }, who->getName(), { .size = 22.0f } );
		const auto at = ext::NavBehavior::placeAt( worldOf( *who ) );
		uf::gui::text( { x + pad + name.x + 10, y + 7 }, FMT_FORMAT( "{}{}", at.empty() ? "outside" : at, hud.pinned.empty() ? "" : "  (pinned)" ), { .size = small.size, .color = dim, .mono = true } );
		y += 26;
		uf::gui::clip( { x, top, width - pad, height } );
		const auto character = brain.traits.describe();
		uf::gui::text( { x + pad, y }, character.empty() ? uf::stl::string( "ordinary" ) : character, { .size = 14.0f, .color = dim } );
		y += line;
		const double resting = metadata.restUntil - uf::physics::time::current;
		uf::gui::text( { x + pad, y }, FMT_FORMAT( "{}{}", !metadata.settled.empty() ? "resting in the " + metadata.settled : resting > 0.0 ? uf::stl::string( "resting" ) : metadata.status, metadata.request ? "  (thinking)" : "" ), small );
		y += line;
		// needs: 0 met, 1 urgent
		for ( const auto& need : brain.needs.names() ) {
			const float value = std::clamp( brain.needs.get( need ), 0.0f, 1.0f );
			uf::gui::text( { x + pad, y }, need, small );
			const pod::Vector4f track = { x + pad + 70, y + 4, 200, line - 8 };
			uf::gui::rect( track, { 1, 1, 1, 0.08f } );
			uf::gui::rect( { track.x, track.y, track.z * value, track.w }, value < 0.4f ? pod::Vector4f{ 0.35f, 0.8f, 0.45f, 1 } : value < 0.7f ? pod::Vector4f{ 0.95f, 0.75f, 0.3f, 1 } : pod::Vector4f{ 1.0f, 0.4f, 0.35f, 1 } );
			uf::gui::text( { track.x + track.z + 8, y }, FMT_FORMAT( "{:.2f}", value ), small );
			y += line;
		}
		// what it decided last, newest first
		for ( size_t i = 0; i < decisions; ++i ) {
			const auto& d = brain.log[brain.log.size() - 1 - i];
			uf::stl::string args;
			for ( const auto& [ key, value ] : d.args ) args += " " + key + "=" + ( value.size() > 32 ? value.substr( 0, 30 ) + ".." : value );
			const pod::Vector4f color = d.source == "model" ? pod::Vector4f{ 0.45f, 0.85f, 1.0f, 1 } : d.source.rfind( "model-", 0 ) == 0 ? pod::Vector4f{ 1.0f, 0.5f, 0.45f, 1 } : dim;
			uf::gui::text( { x + pad, y }, FMT_FORMAT( "{} {:<6} {}{}", clockOf( d.time ), d.source.substr( 0, 6 ), d.action, args ), { .size = small.size, .color = color, .mono = true } );
			y += line;
		}
		if ( !metadata.said.empty() ) uf::gui::text( { x + pad, y }, "\"" + metadata.said + "\"", { .size = 14.0f, .color = { 1, 1, 1, 1 } } );
		uf::gui::unclip();
	}

	uf::stl::string describe( const uf::stl::vector<uf::stl::string>& arguments ) {
		std::ostringstream out;
		auto number = []( const uf::stl::string& text ) { return (float) std::strtod( text.c_str(), NULL ); };
		if ( arguments.empty() || arguments[0].empty() ) {
			for ( size_t i = 0; i < instances().size(); ++i ) {
				auto& agent = *instances()[i]; auto& metadata = agent.getComponent<ext::NavAgentBehavior::Metadata>(); const auto at = worldOf( agent );
				out << i << ": " << agent.getName() << " uid=" << agent.getUid() << " " << metadata.status << " at " << at.x << " " << at.y << " " << at.z << " place=" << ext::NavBehavior::placeAt( at ) << ( metadata.settings.home.empty() ? "" : " home=" + metadata.settings.home ) << "\n";
			}
			return instances().empty() ? "no agents in the scene" : out.str();
		}
		if ( arguments[0] == "time" ) {
			if ( arguments.size() > 1 ) dayOffset() += number( arguments[1] ) - ext::NavAgentBehavior::hour();
			out << "hour " << ext::NavAgentBehavior::hour();
			return out.str();
		}
		if ( arguments[0] == "hud" ) {
			const auto& what = arguments.size() > 1 ? arguments[1] : uf::stl::string();
			if ( what == "on" || what == "off" ) hud.shown = what == "on";
			else if ( what == "auto" ) hud.pinned.clear();
			else if ( !what.empty() ) { for ( size_t i = 0; i < instances().size(); ++i ) if ( what == std::to_string( i ) || what == instances()[i]->getName() ) hud.pinned = instances()[i]->getName(); }
			else hud.shown = !hud.shown;
			return FMT_FORMAT( "hud {}{}", hud.shown ? "on" : "off", hud.pinned.empty() ? ", the nearest agent" : ", " + hud.pinned );
		}
		if ( arguments[0] == "doors" ) {
			for ( auto* door : doors( -1.0e9 ) ) { const auto at = worldOf( *door ); out << door->getUid() << ": " << door->getName() << " at " << at.x << " " << at.y << " " << at.z << " place=" << ext::NavBehavior::placeAt( at ) << "\n"; }
			return out.str().empty() ? "no doors in the scene" : out.str();
		}
		if ( arguments[0] == "plans" || arguments[0] == "reply" ) {
			auto* queue = uf::agent::queue();
			if ( !queue ) return "no queue planner (an agent with `brain.model` and no other planner makes it)";
			if ( arguments[0] == "plans" ) {
				for ( const auto& pending : queue->pending() ) out << "#" << pending.first << " " << pending.second.agent << "\n" << pending.second.summary << "\n" << pending.second.tools.serialize() << "\n";
				return out.str().empty() ? "nothing is asked" : out.str();
			}
			if ( arguments.size() < 3 ) return "agent reply <id> <action> [key=value ...], agent reply <id> fail <why>";
			uf::agent::Reply reply; reply.ok = arguments[2] != "fail"; reply.action = arguments[2];
			uf::stl::string key;
			for ( size_t k = 3; k < arguments.size(); ++k ) {
				const auto eq = arguments[k].find( '=' );
				if ( !reply.ok ) reply.error += ( reply.error.empty() ? "" : " " ) + arguments[k];
				else if ( eq != uf::stl::string::npos ) { key = arguments[k].substr( 0, eq ); reply.arguments[key] = arguments[k].substr( eq + 1 ); }
				else if ( !key.empty() ) reply.arguments[key] = reply.arguments[key].as<uf::stl::string>( "" ) + " " + arguments[k];
			}
			return queue->reply( (uint64_t) std::strtoull( arguments[1].c_str(), NULL, 10 ), reply ) ? "answered" : "nothing is asked with that id";
		}
		if ( arguments.size() >= 2 && ( arguments[1] == "brain" || arguments[1] == "tools" || arguments[1] == "act" ) ) {
			for ( size_t i = 0; i < instances().size(); ++i ) {
				auto& agent = *instances()[i];
				if ( arguments[0] != std::to_string( i ) && agent.getName() != arguments[0] ) continue;
				auto& metadata = agent.getComponent<ext::NavAgentBehavior::Metadata>();
				auto context = contextOf( agent, metadata );
				if ( arguments[1] == "tools" ) return uf::agent::standard().tools( context ).serialize();
				if ( arguments[1] == "act" ) {
					if ( arguments.size() < 3 ) return "agent <index|name> act <action> [key=value ...]";
					uf::Serializer given; uf::stl::string key;
					for ( size_t k = 3; k < arguments.size(); ++k ) {
						const auto eq = arguments[k].find( '=' );
						if ( eq != uf::stl::string::npos ) { key = arguments[k].substr( 0, eq ); given[key] = arguments[k].substr( eq + 1 ); }
						else if ( !key.empty() ) given[key] = given[key].as<uf::stl::string>( "" ) + " " + arguments[k];
					}
					uf::stl::string error;
					if ( !metadata.brain.actAs( uf::agent::standard(), arguments[2], given, context, error ) ) return "refused: " + error;
					if ( arguments[2] == "rest" ) { metadata.restUntil = uf::physics::time::current + 10.0; metadata.waiting = 10.0f; }
					agent.wake();
					return "done";
				}
				out << metadata.brain.summary( context ) << "\n";
				for ( const auto& d : metadata.brain.log ) { out << "  " << d.time << " " << d.source << " " << d.action; for ( const auto& a : d.args ) out << " " << a.first << "=" << a.second; out << " (" << d.utility << ")\n"; }
				return out.str();
			}
			return "no such agent";
		}
		if ( arguments.size() < 2 ) return "agent, agent <index|name|all> goto <x y z|place>, agent <index|name|all> stop, agent <index|name|all> wander [on|off], agent <index|name|all> say <words>";
		size_t done = 0, refused = 0;
		for ( size_t i = 0; i < instances().size(); ++i ) {
			auto& agent = *instances()[i];
			if ( arguments[0] != "all" && arguments[0] != std::to_string( i ) && agent.getName() != arguments[0] ) continue;
			if ( arguments[1] == "stop" ) { ext::NavAgentBehavior::stop( agent ); ++done; continue; }
			if ( arguments[1] == "model" ) {
				auto& m = agent.getComponent<ext::NavAgentBehavior::Metadata>();
				m.settings.brain.model = arguments.size() < 3 || arguments[2] != "off"; m.settings.brain.enabled = true; m.settings.wander.enabled = true;
				if ( m.settings.brain.model ) uf::agent::queue( true );
				agent.wake(); ++done; continue;
			}
			if ( arguments[1] == "wander" ) { ext::NavAgentBehavior::wander( agent, arguments.size() < 3 || arguments[2] != "off" ); ++done; continue; }
			if ( arguments[1] == "say" && arguments.size() > 2 ) {
				uf::stl::string words = arguments[2];
				for ( size_t k = 3; k < arguments.size(); ++k ) words += " " + arguments[k];
				speak( agent, agent.getComponent<ext::NavAgentBehavior::Metadata>(), words ); ++done; continue;
			}
			if ( arguments[1] != "goto" || arguments.size() < 3 ) return "agent <index|name|all> goto <x y z|place>";
			uf::stl::string place = arguments[2];
			for ( size_t k = 3; k < arguments.size(); ++k ) place += " " + arguments[k];
			const bool numeric = arguments.size() >= 5 && ( std::isdigit( (unsigned char) arguments[2][0] ) || arguments[2][0] == '-' );
			( numeric ? ext::NavAgentBehavior::goTo( agent, { number( arguments[2] ), number( arguments[3] ), number( arguments[4] ) } ) : ext::NavAgentBehavior::goToPlace( agent, place ) ) ? ++done : ++refused;
		}
		out << done << " agents sent, " << refused << " with no way";
		return out.str();
	}
}

void ext::NavAgentBehavior::initialize( uf::Object& self ) {
	auto& metadata = this->getComponent<ext::NavAgentBehavior::Metadata>();
	uf::description::load( self, metadata );
	metadata.loaded();
	instances().push_back( &self );
	static bool commanded = false;
	if ( !commanded ) {
		commanded = true;
		uf::console::registerCommand( "agent", "The characters that walk the navigation mesh: `agent` (list), `agent <index|name|all> goto <x y z|place>`, `agent <index|name|all> stop`, `agent <index|name|all> say <words>`, `agent hud [on|off|auto|<index|name>]` (H)", []( const uf::stl::vector<uf::stl::string>& arguments ) -> uf::stl::string { return describe( arguments ); });
		uf::gui::overlay( "town", drawHud );
	}
}
void ext::NavAgentBehavior::tick( uf::Object& self ) {
	const uint32_t token = this->wakeToken();
	auto& metadata = this->getComponent<ext::NavAgentBehavior::Metadata>();
	auto& transform = this->getComponent<pod::Transform<>>();
	const float dt = std::min( (float) uf::physics::time::delta, 0.1f );
	if ( !metadata.said.empty() ) {
		if ( uf::physics::time::current < metadata.saidUntil ) { const auto head = worldOf( self ); { uf::text::World text; text.string = metadata.said; text.position = { head.x, head.y + 2.1f, head.z }; text.size = 0.22f; text.width = 5.0f; text.range = 30.0f; uf::text::drawWorld( text ); } this->stayAwake( uf::scene::SLEEP_NAV ); }
		else metadata.said.clear();
	}

	if ( !metadata.grounded ) {
		if ( !ext::NavBehavior::available() ) { this->stayAwake( uf::scene::SLEEP_NAV ); return; }
		const pod::Vector3f at = worldOf( self ); float y;
		pod::Vector3f start;
		const uint32_t seed = uint32_t( self.getUid() * 2654435761u );
		const float pick[3] = { ( seed & 0xFF ) / 255.0f, ( ( seed >> 8 ) & 0xFF ) / 255.0f, ( ( seed >> 16 ) & 0xFF ) / 255.0f };
		if ( metadata.settings.start == "home" && !metadata.settings.home.empty() && ext::NavBehavior::randomPoint( metadata.settings.home, pick, start ) ) transform.position = transform.position + ( start - at );
		else if ( ext::NavBehavior::floorAt( at, 2.0f, 4.0f, y ) ) transform.position.y += y - at.y;
		metadata.grounded = true;
		play( self, metadata, metadata.settings.idle, 1.0f );
	}
	if ( !metadata.random ) metadata.random = ( 2463534242u ^ uint32_t( self.getUid() * 2654435761u ) ) | 1u;
	pod::Vector3f at = worldOf( self );
	if ( !metadata.moving ) {
		{
			const double now = uf::physics::time::current;
			if ( !metadata.settled.empty() && now >= metadata.restUntil ) unsettle( self, metadata );
			if ( metadata.idleNow.empty() ) pickIdle( metadata );
			const auto& rest = metadata.settings.rest, & gesture = metadata.settings.gesture;
			play( self, metadata,
				metadata.settled == "bed" ? metadata.settings.bed : metadata.settled == "chair" ? metadata.settings.chair :
				now < metadata.saidUntil && !gesture.empty() ? gesture : now < metadata.restUntil && !rest.empty() ? rest : metadata.idleNow, 1.0f );
		}
		const pod::Vector3f push = metadata.settings.avoid.radius > 0.0f ? separation( self, at, metadata.settings.avoid.radius * 0.5f ) : pod::Vector3f{};
		if ( push.x != 0.0f || push.z != 0.0f ) {
			const pod::Vector3f to = at + push * dt; float y;
			if ( ext::NavBehavior::floorAt( to, 0.6f, 1.0f, y ) ) { transform.position = transform.position + pod::Vector3f{ to.x - at.x, y - at.y, to.z - at.z }; at = worldOf( self ); }
		}
		if ( !metadata.settings.wander.enabled ) { if ( push.x != 0.0f || push.z != 0.0f ) this->stayAwake( uf::scene::SLEEP_NAV ); else this->sleepAt( uf::scene::SLEEP_NAV, token ); return; }
		if ( metadata.waiting < 0.0f ) metadata.waiting = metadata.settings.wander.pause.x + random( metadata ) * std::max( metadata.settings.wander.pause.y - metadata.settings.wander.pause.x, 0.0f );
		metadata.waiting -= dt;
		if ( !metadata.settings.wander.routine.empty() && metadata.stop > 0 && !active( metadata.settings.wander.routine[( metadata.stop - 1 ) % metadata.settings.wander.routine.size()], ext::NavAgentBehavior::hour() ) ) metadata.waiting = std::min( metadata.waiting, 0.0f );
		if ( metadata.waiting <= 0.0f && metadata.settings.brain.enabled ) {
			metadata.waiting = -1.0f;
			unsettle( self, metadata ); pickIdle( metadata );
			if ( !metadata.characterSet ) {
				metadata.characterSet = true;
				if ( metadata.settings.brain.randomTraits ) metadata.settings.brain.character = uf::agent::Traits::fromSeed( (uint32_t) std::hash<uf::stl::string>()( self.getName() ) );
				if ( metadata.settings.brain.traits ) metadata.brain.setTraits( metadata.settings.brain.character );
			}
			auto context = contextOf( self, metadata );
			bring( metadata.brain, context, metadata.brainTime );
			const auto& registry = uf::agent::standard();
			auto byCode = [&]() {
				const auto choice = registry.choose( context, 0.1f, 0.08f );
				if ( choice.action && metadata.brain.act( registry, choice, context ) && choice.action->name == "rest" ) { metadata.waiting = 10.0f; metadata.restUntil = uf::physics::time::current + 10.0; } // a rest is a while
			};
			if ( metadata.settings.brain.model ) uf::agent::queue( true ); // the console's, when no other is set
			auto* planner = uf::agent::planner();
			if ( metadata.request ) {
				uf::agent::Reply reply;
				if ( planner && planner->poll( metadata.request, reply ) ) {
					metadata.request = 0;
					uf::stl::string error = reply.error;
					if ( reply.ok && metadata.brain.actAs( registry, reply.action, reply.arguments, context, error, "model" ) ) { if ( reply.action == "rest" ) { metadata.waiting = 10.0f; metadata.restUntil = uf::physics::time::current + 10.0; } }
					else {
						metadata.brain.note( { context.time, "model-rejected", reply.action, { { "error", error } }, 0.0f } );
						byCode();
						if ( !metadata.moving && metadata.waiting <= 0.0f ) metadata.waiting = 5.0f; // nothing it could do: don't ask again every tick
					}
				} else if ( !planner || uf::physics::time::current - metadata.asked > metadata.settings.brain.timeout ) {
					if ( planner ) planner->cancel( metadata.request );
					metadata.request = 0;
					metadata.brain.note( { context.time, "model-timeout", "", {}, 0.0f } );
					byCode();
				} else metadata.waiting = 0.5f; // not yet
			} else if ( metadata.settings.brain.model && planner ) {
				metadata.request = planner->submit( { context.name, metadata.brain.summary( context ), registry.tools( context ) } );
				metadata.asked = uf::physics::time::current;
				metadata.waiting = 0.5f;
			} else byCode();
		} else if ( metadata.waiting <= 0.0f ) {
			metadata.waiting = -1.0f;
			const auto& places = metadata.settings.wander.places;
			const float pick[3] = { random( metadata ), random( metadata ), random( metadata ) };
			pod::Vector3f target;
			// routine: places in order, repeated, by the hour. `@home` is where it lives, unknown places are passed
			const auto& routine = metadata.settings.wander.routine;
			const float now = ext::NavAgentBehavior::hour();
			uf::stl::string place;
			bool went = false;
			for ( size_t tried = 0; !routine.empty() && tried < routine.size() && !went; ++tried ) {
				const auto& stop = routine[metadata.stop++ % routine.size()];
				if ( !active( stop, now ) ) continue;
				place = stop.place == "@home" ? metadata.settings.home : stop.place;
				went = ext::NavBehavior::randomPoint( place, pick, target ) && ext::NavAgentBehavior::goTo( self, target );
			}
			if ( routine.empty() ) {
				place = places.empty() ? uf::stl::string() : places[std::min<size_t>( places.size() - 1, size_t( random( metadata ) * places.size() ) )];
				if ( ext::NavBehavior::randomPoint( place, pick, target ) ) ext::NavAgentBehavior::goTo( self, target );
			}
		}
		this->stayAwake( uf::scene::SLEEP_NAV );
		return;
	}
	metadata.waiting = -1.0f;
	if ( metadata.settings.doors.range > 0.0f ) openDoors( self, metadata, at );

	const auto& steps = metadata.path.steps;
	while ( metadata.next < steps.size() ) {
		const pod::Vector3f d = steps[metadata.next].at - at;
		if ( std::sqrt( d.x * d.x + d.z * d.z ) > metadata.settings.arrive * ( metadata.next + 1 == steps.size() ? 0.5f : 1.0f ) || ( steps[metadata.next].kind == uf::nav::LADDER && std::abs( d.y ) > 0.1f ) ) break;
		metadata.from = steps[metadata.next].at; ++metadata.next;
	}
	if ( metadata.next >= steps.size() ) {
		metadata.moving = false; metadata.status = metadata.path.complete ? "arrived" : "no way";
		pickIdle( metadata );
		play( self, metadata, metadata.settings.idle, 1.0f );
		if ( metadata.settings.wander.enabled ) this->stayAwake( uf::scene::SLEEP_NAV ); else this->sleepAt( uf::scene::SLEEP_NAV, token );
		return;
	}
	const auto& step = steps[metadata.next];
	pod::Vector3f to = step.at - at;
	const float flat = std::sqrt( to.x * to.x + to.z * to.z );
	pod::Vector3f move = {};
	if ( step.kind == uf::nav::LADDER ) {
		const float length = std::max( std::abs( to.y ), 1.0e-4f );
		move = { 0, to.y / length * std::min( length, metadata.settings.speed * 0.5f * dt ), 0 };
		if ( flat > 0.05f ) { move.x = to.x / flat * std::min( flat, metadata.settings.speed * dt ); move.z = to.z / flat * std::min( flat, metadata.settings.speed * dt ); }
	} else if ( flat > 1.0e-4f ) {
		const float stepLength = std::min( flat, metadata.settings.speed * dt );
		move.x = to.x / flat * stepLength; move.z = to.z / flat * stepLength;
		const pod::Vector3f leg = step.at - metadata.from; const float legFlat = std::sqrt( leg.x * leg.x + leg.z * leg.z );
		const pod::Vector3f here = at + move - metadata.from;
		const float along = legFlat > 1.0e-4f ? std::clamp( std::sqrt( here.x * here.x + here.z * here.z ) / legFlat, 0.0f, 1.0f ) : 1.0f;
		move.y = metadata.from.y + leg.y * along - at.y;
	}
	if ( metadata.settings.avoid.radius > 0.0f ) {
		const pod::Vector3f push = separation( self, at, metadata.settings.avoid.radius );
		if ( push.x != 0.0f || push.z != 0.0f ) {
			const pod::Vector3f to = at + move + push * dt; float y;
			if ( ext::NavBehavior::floorAt( to, 0.6f, 1.0f, y ) ) { move.x += push.x * dt; move.z += push.z * dt; move.y = y - at.y; }
		}
	}
	transform.position = transform.position + move;
	// facing where it goes, at the rate that it turns
	if ( flat > 0.05f ) {
		const float want = std::atan2( to.x, to.z );
		if ( !metadata.yawKnown ) { metadata.yaw = want; metadata.yawKnown = true; }
		const float turn = metadata.settings.turn * dt, diff = wrap( want - metadata.yaw );
		metadata.yaw = wrap( metadata.yaw + std::clamp( diff, -turn, turn ) );
		transform.orientation = uf::quaternion::axisAngle<float>( pod::Vector3f{ 0, 1, 0 }, metadata.yaw );
	}
	metadata.status = "walking";
	play( self, metadata, metadata.settings.walk, metadata.settings.speed / std::max( metadata.settings.stride, 0.01f ) );
	this->stayAwake( uf::scene::SLEEP_NAV );
}
static uf::StaticInitialization NavAgentBehaviorSleeper( []{ uf::scene::registerSleeper( &ext::NavAgentBehavior::tick, uf::scene::SLEEP_NAV ); } );
void ext::NavAgentBehavior::render( uf::Object& self ){}
void ext::NavAgentBehavior::destroy( uf::Object& self ){
	auto& list = instances();
	list.erase( std::remove( list.begin(), list.end(), &self ), list.end() );
}
#undef this
const uf::property::Table& ext::NavAgentBehavior::Metadata::properties() {
	using Self = ext::NavAgentBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "agent", {
		UF_PROPERTY( settings.speed, "agent.speed", "walk speed, m/s" ).min( 0 ),
		UF_PROPERTY( settings.turn, "agent.turn", "turn speed, radians/s" ).min( 0 ),
		UF_PROPERTY( settings.arrive, "agent.arrive", "arrival radius, metres" ).min( 0 ),
		UF_PROPERTY( settings.stride, "agent.stride", "metres per walk cycle (sets anim speed)" ).min( 0.01 ),
		UF_PROPERTY( settings.idle, "agent.idle", "idle animation" ),
		UF_PROPERTY( settings.walk, "agent.walk", "walk animation" ),
		UF_PROPERTY( settings.rest, "agent.rest", "rest animation" ),
		UF_PROPERTY( settings.bed, "agent.bed", "lying-in-bed animation" ),
		UF_PROPERTY( settings.chair, "agent.chair", "sitting animation" ),
		UF_PROPERTY( settings.idles, "agent.idles", "idle animations, one at a time" ),
		UF_PROPERTY( settings.gesture, "agent.gesture", "talking animation" ),
		UF_PROPERTY( settings.home, "agent.home", "home place" ),
		UF_PROPERTY( settings.start, "agent.start", "start: home, or where placed" ).among( { "", "home" } ),
		UF_PROPERTY( settings.voice, "agent.voice", "speak lines aloud" ),
		UF_PROPERTY( settings.wander.enabled, "agent.wander.enabled", "wander when idle" ).effects( WANDER ),
		UF_PROPERTY( settings.wander.pause, "agent.wander.pause", "wait per place, min and max seconds" ).effects( WANDER ),
		UF_PROPERTY( settings.wander.places, "agent.wander.places", "places to visit; none = any" ),
		UF_PROPERTY( settings.wander.routine, "agent.wander.routine", "places in turn: a name (@home), or { place, from, to } hours" ),
		UF_PROPERTY( settings.personality, "agent.personality", "random, or { sociable, hardy, errands, curious, diligent, persona }" ).effects( TRAITS ),
		UF_PROPERTY( settings.brain.enabled, "agent.brain.enabled", "choose actions by needs" ),
		UF_PROPERTY( settings.brain.model, "agent.brain.model", "a model chooses its actions" ),
		UF_PROPERTY( settings.brain.timeout, "agent.brain.timeout", "model timeout, seconds" ).min( 0 ),
		UF_PROPERTY( settings.avoid.radius, "agent.avoid.radius", "avoidance radius, metres; 0 = off" ).min( 0 ),
		UF_PROPERTY( settings.doors.range, "agent.doors.range", "door open range, metres; 0 = off" ).min( 0 ),
		UF_PROPERTY( settings.doors.cooldown, "agent.doors.cooldown", "seconds before reopening a door" ).min( 0 ),
	} );
	return table;
}
namespace {
	// what its personality says it is like: "random" (of its name, when it first thinks), or the weights it says (the rest 1)
	void personalized( ext::NavAgentBehavior::Metadata& metadata ) {
		const auto& personality = metadata.settings.personality;
		auto& brain = metadata.settings.brain;
		brain.randomTraits = personality.is_string() && personality.as<uf::stl::string>( "" ) == "random";
		brain.traits = brain.randomTraits || personality.is_object();
		brain.character = uf::agent::Traits();
		if ( !personality.is_object() ) return;
		auto& character = brain.character;
		const auto weigh = [&]( const char* key, float& weight ) { if ( personality.contains( key ) ) weight = personality[key].as( weight ); };
		weigh( "sociable", character.sociable ); weigh( "hardy", character.hardy ); weigh( "errands", character.errands ); weigh( "curious", character.curious ); weigh( "diligent", character.diligent );
		if ( personality.contains( "persona" ) ) character.persona = personality["persona"].as( character.persona );
	}
	// what a change of one of its properties makes again: what it is like (given to its brain as it next thinks), its next wait; and a look (it sleeps while it has nothing to do)
	void changed( uf::Entity& self, const uf::property::Property& property ) {
		auto& metadata = self.getComponent<ext::NavAgentBehavior::Metadata>();
		if ( property.changes & ext::NavAgentBehavior::TRAITS ) { ::personalized( metadata ); metadata.characterSet = false; }
		if ( property.changes & ext::NavAgentBehavior::WANDER ) metadata.waiting = -1.0f;
		self.wake();
	}
	static uf::StaticInitialization navAgentProperties( []{ uf::property::bind<ext::NavAgentBehavior::Metadata>( ::changed ); } );
}

bool ext::NavAgentBehavior::goTo( uf::Object& agent, const pod::Vector3f& at ) {
	auto& metadata = agent.getComponent<ext::NavAgentBehavior::Metadata>();
	unsettle( agent, metadata );
	const pod::Vector3f here = uf::transform::flatten( agent.getComponent<pod::Transform<>>() ).position;
	uf::nav::Path path;
	if ( !ext::NavBehavior::route( here, at, path ) || path.steps.size() < 2 ) { metadata.status = "no way"; return false; }
	metadata.path = std::move( path ); metadata.next = 1; metadata.from = metadata.path.steps[0].at; metadata.goal = at;
	metadata.moving = true; metadata.status = "walking";
	agent.wake();
	return true;
}
bool ext::NavAgentBehavior::goToPlace( uf::Object& agent, const uf::stl::string& place ) {
	pod::Vector3f at;
	if ( !ext::NavBehavior::placeTarget( uf::transform::flatten( agent.getComponent<pod::Transform<>>() ).position, place, at ) ) return false;
	return goTo( agent, at );
}
namespace {
	// the day's clock (engine.ext.nav.day, a block of uf::settings): how much faster than the world's it goes, and its hour at the start
	struct Day {
		double scale = 60.0, start = 8.0;
		static const uf::property::Table& properties() {
			using Self = Day;
			static const auto table = uf::property::table<Self>( "day", {
				UF_PROPERTY( scale, "scale", "day speed vs the world clock" ).min( 0 ),
				UF_PROPERTY( start, "start", "starting hour" ).range( 0, 24 ),
			} );
			return table;
		}
	} day;
	static uf::StaticInitialization dayBlock( []{ uf::settings::add( "engine.ext.nav.day", ::day ); } );
}
double ext::NavAgentBehavior::time() {
	return ::day.start + dayOffset() + uf::physics::time::current * ::day.scale / 3600.0;
}
float ext::NavAgentBehavior::hour() {
	const double hours = ext::NavAgentBehavior::time();
	return (float) ( hours - 24.0 * std::floor( hours / 24.0 ) );
}
void ext::NavAgentBehavior::wander( uf::Object& agent, bool on ) {
	auto& metadata = agent.getComponent<ext::NavAgentBehavior::Metadata>();
	metadata.settings.wander.enabled = on; metadata.waiting = -1.0f;
	agent.wake();
}
void ext::NavAgentBehavior::stop( uf::Object& agent ) {
	auto& metadata = agent.getComponent<ext::NavAgentBehavior::Metadata>();
	metadata.moving = false; metadata.status = "idle";
	agent.wake();
}

// what it is like, as its personality says
void ext::NavAgentBehavior::Metadata::loaded() { ::personalized( *this ); }
