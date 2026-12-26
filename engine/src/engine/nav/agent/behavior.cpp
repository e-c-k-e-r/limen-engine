#include <limen/config.h>
#include <limen/engine/description/description.h>
#include <limen/engine/io/io.h>
#include <limen/engine/ext.h>
#include "behavior.h"
#include <limen/utils/string/ext.h>
#include <limen/utils/io/inputs.h>
#include <limen/engine/gui/gui.h>
#include "../behavior.h"
#include "../../mover/behavior.h"
#include "../../volume/behavior.h"

#include <limen/engine/graph/graph.h>
#include <limen/engine/animation/animator.h>
#include <limen/utils/io/console.h>
#include <limen/utils/text/world.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/math/quaternion.h>
#include <limen/ext/json/json.h>
#include <limen/utils/time/time.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/init/init.h>
#include <limen/engine/settings/settings.h>
#include <limen/engine/property/entity.h>

#include <algorithm>
#include <cmath>
#include <sstream>

namespace {
	void personalized( limen::NavAgentBehavior::State& );
}

LIMEN_BEHAVIOR_REGISTER_CPP(limen::NavAgentBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::NavAgentBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

namespace {
	pod::Vector3f worldOf( limen::Object& agent ) { return limen::transform::flatten( agent.getComponent<pod::Transform<>>() ).position; }
	float wrap( float angle ) { while ( angle > 3.14159265f ) angle -= 6.2831853f; while ( angle < -3.14159265f ) angle += 6.2831853f; return angle; }
	void play( limen::Object& self, limen::NavAgentBehavior::State& metadata, const limen::stl::string& name, float speed ) {
		if ( !limen::graph::instanceOf( std::as_const( self ) ) ) return;
		if ( metadata.playing == name ) return;
		metadata.playing = name;
		limen::animator::animate( self, name, speed );
	}
	// the town's day clock, running from where it was set
	double& dayOffset() { static double offset = 0.0; return offset; }
	bool inHours( float hour, float from, float to ) { return from <= to ? ( from <= hour && hour < to ) : ( hour >= from || hour < to ); } // wraps midnight: 22 to 7
	bool active( const limen::NavAgentBehavior::Stop& stop, float hour ) { return !stop.timed || inHours( hour, stop.from, stop.to ); }
	limen::stl::vector<limen::Object*>& instances();
	float random( limen::NavAgentBehavior::State& metadata ) { // xorshift, [0, 1)
		uint32_t& x = metadata.random;
		x ^= x << 13; x ^= x >> 17; x ^= x << 5;
		return ( x >> 8 ) * ( 1.0f / 16777216.0f );
	}
	// push away from nearer agents, up to `radius` a second, none without a floor
	pod::Vector3f separation( limen::Object& self, const pod::Vector3f& at, float radius ) {
		pod::Vector3f push = {};
		for ( auto* other : instances() ) {
			if ( other == &self ) continue;
			const pod::Vector3f d = at - worldOf( *other );
			const float flat = std::sqrt( d.x * d.x + d.z * d.z );
			if ( flat >= radius || std::abs( d.y ) > 1.5f ) continue;
			if ( flat < 1.0e-3f ) { push.x += ( self.uid() < other->uid() ? 1.0f : -1.0f ); continue; }
			const float weight = ( radius - flat ) / radius;
			push.x += d.x / flat * weight; push.z += d.z / flat * weight;
		}
		return push * radius;
	}
	// agent-openable Movers, refound periodically, not every frame
	const limen::stl::vector<limen::Object*>& doors( double now ) {
		static limen::stl::vector<limen::Object*> list; static double found = -1.0e9; static void* scene = NULL;
		void* current = &limen::scene::current();
		if ( now - found < 3.0 && scene == current ) return list;
		found = now; scene = current; list.clear();
		for ( auto* entity : limen::scene::current().getGraph() ) {
			if ( !entity->hasComponent<limen::MoverBehavior::State>() || !entity->hasComponent<pod::Transform<>>() ) continue;
			if ( !entity->getComponent<limen::MoverBehavior::State>().npcs ) continue;
			list.emplace_back( (limen::Object*) entity );
		}
		return list;
	}
	void openDoors( limen::Object& self, limen::NavAgentBehavior::State& metadata, const pod::Vector3f& at ) {
		const double now = limen::physics::time::current;
		if ( now - metadata.doorsLooked < 0.25 ) return;
		metadata.doorsLooked = now;
		for ( auto* door : doors( now ) ) {
			const pod::Vector3f d = limen::transform::flatten( door->getComponent<pod::Transform<>>() ).position - at;
			if ( d.x * d.x + d.z * d.z > metadata.settings.doors.range * metadata.settings.doors.range || std::abs( d.y ) > 3.0f ) continue;
			auto& when = metadata.opened[door->uid()];
			if ( now - when < metadata.settings.doors.cooldown ) continue;
			when = now;
			limen::io::Message message;
			message.input = "Open";
			message.caller = message.activator = self.uid();
			limen::io::input( *door, message );
		}
	}
	limen::stl::vector<limen::Object*>& instances() {
		static auto* list = new limen::stl::vector<limen::Object*>;
		return *list;
	}
	// text over the head for as long as it takes to read: billboard, depth tested
	void speak( limen::Object& self, limen::NavAgentBehavior::State& metadata, const limen::stl::string& words ) {
		metadata.speech = words; metadata.speechUntil = limen::physics::time::current + 3.0 + 0.06 * (double) words.size();
		self.wake();
		if ( metadata.settings.voice ) {
			pod::payloads::speech payload;
			payload.text = words;
			payload.speaker = self.name(); // the same voice each time
			payload.callback = FMT_FORMAT( "sound:Emit.{}", self.uid() ); // the same hash as "sound:Emit.%UID%"
			limen::hook::call( "llm:VALL-E.synthesize", payload );
		}
	}
	// onto its home's bed or chair; unsettle puts it back where it stood
	bool settle( limen::Object& self, limen::NavAgentBehavior::State& metadata, const limen::stl::string& kind ) {
		if ( !metadata.settled.empty() ) return true;
		const auto& pose = kind == "bed" ? metadata.settings.bed : metadata.settings.chair;
		pod::Vector3f at; float yaw = 0.0f;
		if ( pose.empty() || !limen::NavBehavior::furniture( metadata.settings.home, kind, at, yaw ) ) return false;
		auto& transform = self.getComponent<pod::Transform<>>();
		const auto here = worldOf( self );
		metadata.standAt = here; metadata.standYaw = metadata.yaw;
		transform.position = transform.position + ( at - here );
		yaw += kind == "bed" ? 1.5707963f : 0.0f;
		metadata.yaw = yaw; metadata.yawKnown = true;
		transform.orientation = limen::quaternion::axisAngle<float>( pod::Vector3f{ 0, 1, 0 }, yaw );
		metadata.settled = kind;
		return true;
	}
	void unsettle( limen::Object& self, limen::NavAgentBehavior::State& metadata ) {
		if ( metadata.settled.empty() ) return;
		auto& transform = self.getComponent<pod::Transform<>>();
		transform.position = transform.position + ( metadata.standAt - worldOf( self ) );
		metadata.yaw = metadata.standYaw;
		transform.orientation = limen::quaternion::axisAngle<float>( pod::Vector3f{ 0, 1, 0 }, metadata.yaw );
		metadata.settled.clear();
	}
	// a random one of its idles
	void pickIdle( limen::NavAgentBehavior::State& metadata ) {
		const auto& idles = metadata.settings.idles;
		metadata.idleNow = idles.empty() ? metadata.settings.idle : idles[std::min<size_t>( idles.size() - 1, size_t( random( metadata ) * idles.size() ) )];
	}
	// the brain's view of the world and its actions: walk, say
	limen::agent::Context contextOf( limen::Object& self, limen::NavAgentBehavior::State& metadata ) {
		limen::agent::Context context;
		context.time = limen::NavAgentBehavior::time(); context.hour = limen::NavAgentBehavior::hour();
		context.name = self.name(); context.home = metadata.settings.home;
		const auto at = worldOf( self );
		context.place = limen::NavBehavior::placeAt( at );
		for ( const auto& place : limen::NavBehavior::places() ) if ( place.rfind( "House", 0 ) != 0 || place == context.home ) context.places.emplace_back( place );
		for ( const auto& stop : metadata.settings.wander.routine ) if ( active( stop, context.hour ) ) { context.routine = stop.place == "@home" ? metadata.settings.home : stop.place; break; }
		context.needs = &metadata.brain.needs; context.memory = &metadata.brain.memory;
		for ( auto* other : instances() ) {
			if ( other == &self ) continue;
			const auto there = worldOf( *other );
			if ( ( there.x - at.x ) * ( there.x - at.x ) + ( there.z - at.z ) * ( there.z - at.z ) > 8.0f * 8.0f ) continue;
			size_t met = 0;
			for ( const auto& record : metadata.brain.memory.records() ) if ( record.subject == other->name() ) ++met;
			context.nearby.push_back( { other->name(), limen::NavBehavior::placeAt( there ), std::min( 1.0f, 0.2f * (float) met ) } );
		}
		limen::Object* me = &self;
		context.goTo = [me]( const limen::stl::string& place ) { return limen::NavAgentBehavior::goToPlace( *me, place ); };
		context.settle = [me]( const limen::stl::string& what ) { return settle( *me, me->getComponent<limen::NavAgentBehavior::State>(), what ); };
		context.say = [me]( const limen::stl::string& to, const limen::stl::string& words ) {
			LIMEN_MSG_INFO( "{}: \"{}\" (to {})", me->name(), words, to );
			speak( *me, me->getComponent<limen::NavAgentBehavior::State>(), words );
			for ( auto* other : instances() ) {
				if ( other->name() != to ) continue;
				auto& heard = other->getComponent<limen::NavAgentBehavior::State>();
				heard.brain.memory.add( { limen::NavAgentBehavior::time(), "heard", limen::NavBehavior::placeAt( worldOf( *other ) ), me->name(), 0.5f, words }, limen::NavAgentBehavior::time() );
				heard.brain.needs.satisfy( "social", 0.4f );
			}
		};
		context.random = [&metadata]() { return random( metadata ); };
		return context;
	}
	void bring( limen::agent::Brain& brain, limen::agent::Context& context, double& was ) {
		if ( was >= 0.0 ) brain.needs.step( std::max( context.time - was, 0.0 ) );
		was = context.time;
		brain.arrive( limen::agent::standard(), context );
	}


	// the town's HUD: the clock, and the state of the pinned agent, else the nearest to the camera
	struct { bool shown = true; limen::stl::string pinned; } hud;
	limen::stl::string clockOf( double hours ) {
		const double h = std::fmod( std::max( hours, 0.0 ), 24.0 );
		return FMT_FORMAT( "{:02d}:{:02d}", (int) h, (int) ( ( h - std::floor( h ) ) * 60.0 ) );
	}
	void drawHud() {
		for ( const auto& e : limen::inputs::events() ) if ( !limen::inputs::focused() && e.type == limen::inputs::Event::KEY && e.pressed && !e.repeat && limen::string::lowercase( e.text ) == "h" ) hud.shown = !hud.shown;
		if ( !hud.shown || instances().empty() || limen::scene::scenes.empty() ) return;
		const auto size = limen::gui::screen();
		const pod::Vector4f panel = { 0.035f, 0.04f, 0.055f, 0.82f }, accent = { 0.9f, 0.6f, 0.2f, 1 }, dim = { 0.6f, 0.63f, 0.68f, 1 };
		const limen::gui::Style small = { .size = 13.0f, .color = { 0.85f, 0.87f, 0.9f, 1 }, .mono = true };

		// the clock
		const double now = limen::NavAgentBehavior::time();
		const float hour = limen::NavAgentBehavior::hour();
		const char* part = hour < 6.0f || hour >= 21.0f ? "night" : hour < 12.0f ? "morning" : hour < 17.0f ? "afternoon" : "evening";
		limen::gui::rect( { 12, 12, 176, 62 }, panel );
		limen::gui::rect( { 12, 12, 176, 2 }, accent );
		limen::gui::text( { 22, 16 }, clockOf( hour ), { .size = 30.0f } );
		limen::gui::text( { 22, 52 }, FMT_FORMAT( "day {}  {}", (int) std::floor( now / 24.0 ) + 1, part ), { .size = small.size, .color = dim, .mono = true } );

		// whom
		auto& scene = limen::scene::current();
		const auto eye = limen::transform::flatten( scene.getController().getComponent<pod::Transform<>>() ).position;
		limen::Object* who = NULL; float nearest = 40.0f * 40.0f;
		for ( auto* agent : instances() ) {
			if ( !hud.pinned.empty() ) { if ( agent->name() == hud.pinned ) { who = agent; break; } continue; }
			const float distance = limen::vector::distanceSquared( worldOf( *agent ), eye );
			if ( distance < nearest ) { nearest = distance; who = agent; }
		}
		if ( !who ) return;
		auto& metadata = who->getComponent<limen::NavAgentBehavior::State>();
		const auto& brain = metadata.brain;
		const float width = 380.0f, pad = 10.0f, line = limen::gui::lineHeight( small );
		const size_t decisions = std::min<size_t>( brain.log.size(), 4 );
		const float height = pad * 2 + 26 + line * ( 2 + brain.needs.names().size() + decisions ) + ( metadata.speech.empty() ? 0 : line ) + 8;
		const float x = 12, top = size.y - height - 12;
		limen::gui::rect( { x, top, width, height }, panel );
		limen::gui::rect( { x, top, width, 2 }, accent );
		float y = top + pad;
		const auto name = limen::gui::text( { x + pad, y }, who->name(), { .size = 22.0f } );
		const auto at = limen::NavBehavior::placeAt( worldOf( *who ) );
		limen::gui::text( { x + pad + name.x + 10, y + 7 }, FMT_FORMAT( "{}{}", at.empty() ? "outside" : at, hud.pinned.empty() ? "" : "  (pinned)" ), { .size = small.size, .color = dim, .mono = true } );
		y += 26;
		limen::gui::clip( { x, top, width - pad, height } );
		const auto character = brain.traits.describe();
		limen::gui::text( { x + pad, y }, character.empty() ? limen::stl::string( "ordinary" ) : character, { .size = 14.0f, .color = dim } );
		y += line;
		const double resting = metadata.restUntil - limen::physics::time::current;
		limen::gui::text( { x + pad, y }, FMT_FORMAT( "{}{}", !metadata.settled.empty() ? "resting in the " + metadata.settled : resting > 0.0 ? limen::stl::string( "resting" ) : metadata.status, metadata.request ? "  (thinking)" : "" ), small );
		y += line;
		// needs: 0 met, 1 urgent
		for ( const auto& need : brain.needs.names() ) {
			const float value = std::clamp( brain.needs.get( need ), 0.0f, 1.0f );
			limen::gui::text( { x + pad, y }, need, small );
			const pod::Vector4f track = { x + pad + 70, y + 4, 200, line - 8 };
			limen::gui::rect( track, { 1, 1, 1, 0.08f } );
			limen::gui::rect( { track.x, track.y, track.z * value, track.w }, value < 0.4f ? pod::Vector4f{ 0.35f, 0.8f, 0.45f, 1 } : value < 0.7f ? pod::Vector4f{ 0.95f, 0.75f, 0.3f, 1 } : pod::Vector4f{ 1.0f, 0.4f, 0.35f, 1 } );
			limen::gui::text( { track.x + track.z + 8, y }, FMT_FORMAT( "{:.2f}", value ), small );
			y += line;
		}
		// recent decisions, newest first
		for ( size_t i = 0; i < decisions; ++i ) {
			const auto& d = brain.log[brain.log.size() - 1 - i];
			limen::stl::string args;
			for ( const auto& [ key, value ] : d.args ) args += " " + key + "=" + ( value.size() > 32 ? value.substr( 0, 30 ) + ".." : value );
			const pod::Vector4f color = d.source == "model" ? pod::Vector4f{ 0.45f, 0.85f, 1.0f, 1 } : d.source.rfind( "model-", 0 ) == 0 ? pod::Vector4f{ 1.0f, 0.5f, 0.45f, 1 } : dim;
			limen::gui::text( { x + pad, y }, FMT_FORMAT( "{} {:<6} {}{}", clockOf( d.time ), d.source.substr( 0, 6 ), d.action, args ), { .size = small.size, .color = color, .mono = true } );
			y += line;
		}
		if ( !metadata.speech.empty() ) limen::gui::text( { x + pad, y }, "\"" + metadata.speech + "\"", { .size = 14.0f, .color = { 1, 1, 1, 1 } } );
		limen::gui::unclip();
	}

	limen::stl::string describe( const limen::stl::vector<limen::stl::string>& arguments ) {
		limen::string::Builder out;
		auto number = []( const limen::stl::string& text ) { return (float) std::strtod( text.c_str(), NULL ); };
		if ( arguments.empty() || arguments[0].empty() ) {
			for ( size_t i = 0; i < instances().size(); ++i ) {
				auto& agent = *instances()[i]; auto& metadata = agent.getComponent<limen::NavAgentBehavior::State>(); const auto at = worldOf( agent );
				out << i << ": " << agent.name() << " uid=" << agent.uid() << " " << metadata.status << " at " << at.x << " " << at.y << " " << at.z << " place=" << limen::NavBehavior::placeAt( at ) << ( metadata.settings.home.empty() ? "" : " home=" + metadata.settings.home ) << "\n";
			}
			return instances().empty() ? "no agents in the scene" : out.str();
		}
		if ( arguments[0] == "time" ) {
			if ( arguments.size() > 1 ) dayOffset() += number( arguments[1] ) - limen::NavAgentBehavior::hour();
			out << "hour " << limen::NavAgentBehavior::hour();
			return out.str();
		}
		if ( arguments[0] == "hud" ) {
			const auto& what = arguments.size() > 1 ? arguments[1] : limen::stl::string();
			if ( what == "on" || what == "off" ) hud.shown = what == "on";
			else if ( what == "auto" ) hud.pinned.clear();
			else if ( !what.empty() ) { for ( size_t i = 0; i < instances().size(); ++i ) if ( what == std::to_string( i ) || what == instances()[i]->name() ) hud.pinned = instances()[i]->name(); }
			else hud.shown = !hud.shown;
			return FMT_FORMAT( "hud {}{}", hud.shown ? "on" : "off", hud.pinned.empty() ? ", the nearest agent" : ", " + hud.pinned );
		}
		if ( arguments[0] == "doors" ) {
			for ( auto* door : doors( -1.0e9 ) ) { const auto at = worldOf( *door ); out << door->uid() << ": " << door->name() << " at " << at.x << " " << at.y << " " << at.z << " place=" << limen::NavBehavior::placeAt( at ) << "\n"; }
			return out.str().empty() ? "no doors in the scene" : out.str();
		}
		if ( arguments[0] == "plans" || arguments[0] == "reply" ) {
			auto* queue = limen::agent::queue();
			if ( !queue ) return "no queue planner (an agent with `brain.model` and no other planner makes it)";
			if ( arguments[0] == "plans" ) {
				for ( const auto& pending : queue->pending() ) out << "#" << pending.first << " " << pending.second.agent << "\n" << pending.second.summary << "\n" << ext::json::encode( pending.second.tools ) << "\n";
				return out.str().empty() ? "nothing is asked" : out.str();
			}
			if ( arguments.size() < 3 ) return "agent reply <id> <action> [key=value ...], agent reply <id> fail <why>";
			limen::agent::Reply reply; reply.ok = arguments[2] != "fail"; reply.action = arguments[2];
			limen::stl::string key;
			for ( size_t k = 3; k < arguments.size(); ++k ) {
				const auto eq = arguments[k].find( '=' );
				if ( !reply.ok ) reply.error += ( reply.error.empty() ? "" : " " ) + arguments[k];
				else if ( eq != limen::stl::string::npos ) { key = arguments[k].substr( 0, eq ); reply.arguments[key] = arguments[k].substr( eq + 1 ); }
				else if ( !key.empty() ) reply.arguments[key] = reply.arguments[key].as<limen::stl::string>( "" ) + " " + arguments[k];
			}
			return queue->reply( (uint64_t) std::strtoull( arguments[1].c_str(), NULL, 10 ), reply ) ? "answered" : "nothing is asked with that id";
		}
		if ( arguments.size() >= 2 && ( arguments[1] == "brain" || arguments[1] == "tools" || arguments[1] == "act" ) ) {
			for ( size_t i = 0; i < instances().size(); ++i ) {
				auto& agent = *instances()[i];
				if ( arguments[0] != std::to_string( i ) && agent.name() != arguments[0] ) continue;
				auto& metadata = agent.getComponent<limen::NavAgentBehavior::State>();
				auto context = contextOf( agent, metadata );
				if ( arguments[1] == "tools" ) return ext::json::encode( limen::agent::standard().tools( context ) );
				if ( arguments[1] == "act" ) {
					if ( arguments.size() < 3 ) return "agent <index|name> act <action> [key=value ...]";
					ext::json::Value given; limen::stl::string key;
					for ( size_t k = 3; k < arguments.size(); ++k ) {
						const auto eq = arguments[k].find( '=' );
						if ( eq != limen::stl::string::npos ) { key = arguments[k].substr( 0, eq ); given[key] = arguments[k].substr( eq + 1 ); }
						else if ( !key.empty() ) given[key] = given[key].as<limen::stl::string>( "" ) + " " + arguments[k];
					}
					limen::stl::string error;
					if ( !metadata.brain.actAs( limen::agent::standard(), arguments[2], given, context, error ) ) return "refused: " + error;
					if ( arguments[2] == "rest" ) { metadata.restUntil = limen::physics::time::current + 10.0; metadata.waiting = 10.0f; }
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
			if ( arguments[0] != "all" && arguments[0] != std::to_string( i ) && agent.name() != arguments[0] ) continue;
			if ( arguments[1] == "stop" ) { limen::NavAgentBehavior::stop( agent ); ++done; continue; }
			if ( arguments[1] == "model" ) {
				auto& m = agent.getComponent<limen::NavAgentBehavior::State>();
				m.settings.brain.model = arguments.size() < 3 || arguments[2] != "off"; m.settings.brain.enabled = true; m.settings.wander.enabled = true;
				if ( m.settings.brain.model ) limen::agent::queue( true );
				agent.wake(); ++done; continue;
			}
			if ( arguments[1] == "wander" ) { limen::NavAgentBehavior::wander( agent, arguments.size() < 3 || arguments[2] != "off" ); ++done; continue; }
			if ( arguments[1] == "say" && arguments.size() > 2 ) {
				limen::stl::string words = arguments[2];
				for ( size_t k = 3; k < arguments.size(); ++k ) words += " " + arguments[k];
				speak( agent, agent.getComponent<limen::NavAgentBehavior::State>(), words ); ++done; continue;
			}
			if ( arguments[1] != "goto" || arguments.size() < 3 ) return "agent <index|name|all> goto <x y z|place>";
			limen::stl::string place = arguments[2];
			for ( size_t k = 3; k < arguments.size(); ++k ) place += " " + arguments[k];
			const bool numeric = arguments.size() >= 5 && ( std::isdigit( (unsigned char) arguments[2][0] ) || arguments[2][0] == '-' );
			( numeric ? limen::NavAgentBehavior::goTo( agent, { number( arguments[2] ), number( arguments[3] ), number( arguments[4] ) } ) : limen::NavAgentBehavior::goToPlace( agent, place ) ) ? ++done : ++refused;
		}
		out << done << " agents sent, " << refused << " with no way";
		return out.str();
	}
}

void limen::NavAgentBehavior::initialize( limen::Object& self ) {
	auto& metadata = this->getComponent<limen::NavAgentBehavior::State>();
	limen::description::load( self, metadata );
	limen::NavAgentBehavior::loaded( metadata );
	instances().push_back( &self );
	static bool commanded = false;
	if ( !commanded ) {
		commanded = true;
		limen::console::registerCommand( "agent", "The characters that walk the navigation mesh: `agent` (list), `agent <index|name|all> goto <x y z|place>`, `agent <index|name|all> stop`, `agent <index|name|all> say <words>`, `agent hud [on|off|auto|<index|name>]` (H)", []( const limen::stl::vector<limen::stl::string>& arguments ) -> limen::stl::string { return describe( arguments ); });
		limen::gui::overlay( "town", drawHud );
	}
}
void limen::NavAgentBehavior::tick( limen::Object& self ) {
	const uint32_t token = this->wakeToken();
	// dead: it goes nowhere, its body where it fell
	if ( this->hasComponent<limen::HealthBehavior::State>() && this->getComponent<limen::HealthBehavior::State>().run.dead ) { this->sleepAt( limen::scene::SLEEP_NAV, token ); return; }
	auto& metadata = this->getComponent<limen::NavAgentBehavior::State>();
	auto& transform = this->getComponent<pod::Transform<>>();
	const float dt = std::min( (float) limen::physics::time::delta, 0.1f );
	if ( !metadata.speech.empty() ) {
		if ( limen::physics::time::current < metadata.speechUntil ) { const auto head = worldOf( self ); { limen::text::World text; text.string = metadata.speech; text.position = { head.x, head.y + 2.1f, head.z }; text.size = 0.22f; text.width = 5.0f; text.range = 30.0f; limen::text::drawWorld( text ); } this->stayAwake( limen::scene::SLEEP_NAV ); }
		else metadata.speech.clear();
	}

	if ( !metadata.grounded ) {
		if ( !limen::NavBehavior::available() ) { this->stayAwake( limen::scene::SLEEP_NAV ); return; }
		const pod::Vector3f at = worldOf( self ); float y;
		pod::Vector3f start;
		const uint32_t seed = uint32_t( self.uid() * 2654435761u );
		const float pick[3] = { ( seed & 0xFF ) / 255.0f, ( ( seed >> 8 ) & 0xFF ) / 255.0f, ( ( seed >> 16 ) & 0xFF ) / 255.0f };
		if ( metadata.settings.start == "home" && !metadata.settings.home.empty() && limen::NavBehavior::randomPoint( metadata.settings.home, pick, start ) ) transform.position = transform.position + ( start - at );
		else if ( limen::NavBehavior::floorAt( at, 2.0f, 4.0f, y ) ) transform.position.y += y - at.y;
		metadata.grounded = true;
		play( self, metadata, metadata.settings.idle, 1.0f );
	}
	if ( !metadata.random ) metadata.random = ( 2463534242u ^ uint32_t( self.uid() * 2654435761u ) ) | 1u;
	pod::Vector3f at = worldOf( self );
	if ( !metadata.moving ) {
		{
			const double now = limen::physics::time::current;
			if ( !metadata.settled.empty() && now >= metadata.restUntil ) unsettle( self, metadata );
			if ( metadata.idleNow.empty() ) pickIdle( metadata );
			const auto& rest = metadata.settings.rest, & gesture = metadata.settings.gesture;
			play( self, metadata,
				metadata.settled == "bed" ? metadata.settings.bed : metadata.settled == "chair" ? metadata.settings.chair :
				now < metadata.speechUntil && !gesture.empty() ? gesture : now < metadata.restUntil && !rest.empty() ? rest : metadata.idleNow, 1.0f );
		}
		const pod::Vector3f push = metadata.settings.avoid.radius > 0.0f ? separation( self, at, metadata.settings.avoid.radius * 0.5f ) : pod::Vector3f{};
		if ( push.x != 0.0f || push.z != 0.0f ) {
			const pod::Vector3f to = at + push * dt; float y;
			if ( limen::NavBehavior::floorAt( to, 0.6f, 1.0f, y ) ) { transform.position = transform.position + pod::Vector3f{ to.x - at.x, y - at.y, to.z - at.z }; at = worldOf( self ); }
		}
		if ( !metadata.settings.wander.enabled ) { if ( push.x != 0.0f || push.z != 0.0f ) this->stayAwake( limen::scene::SLEEP_NAV ); else this->sleepAt( limen::scene::SLEEP_NAV, token ); return; }
		if ( metadata.waiting < 0.0f ) metadata.waiting = metadata.settings.wander.pause.x + random( metadata ) * std::max( metadata.settings.wander.pause.y - metadata.settings.wander.pause.x, 0.0f );
		metadata.waiting -= dt;
		if ( !metadata.settings.wander.routine.empty() && metadata.stop > 0 && !active( metadata.settings.wander.routine[( metadata.stop - 1 ) % metadata.settings.wander.routine.size()], limen::NavAgentBehavior::hour() ) ) metadata.waiting = std::min( metadata.waiting, 0.0f );
		if ( metadata.waiting <= 0.0f && metadata.settings.brain.enabled ) {
			metadata.waiting = -1.0f;
			unsettle( self, metadata ); pickIdle( metadata );
			if ( !metadata.characterSet ) {
				metadata.characterSet = true;
				if ( metadata.settings.brain.randomTraits ) metadata.settings.brain.character = limen::agent::Traits::fromSeed( (uint32_t) std::hash<limen::stl::string>()( self.name() ) );
				if ( metadata.settings.brain.traits ) metadata.brain.setTraits( metadata.settings.brain.character );
			}
			auto context = contextOf( self, metadata );
			bring( metadata.brain, context, metadata.brainTime );
			const auto& registry = limen::agent::standard();
			auto byCode = [&]() {
				const auto choice = registry.choose( context, 0.1f, 0.08f );
				if ( choice.action && metadata.brain.act( registry, choice, context ) && choice.action->name == "rest" ) { metadata.waiting = 10.0f; metadata.restUntil = limen::physics::time::current + 10.0; } // a rest is a while
			};
			if ( metadata.settings.brain.model ) limen::agent::queue( true ); // the console's, when no other is set
			auto* planner = limen::agent::planner();
			if ( metadata.request ) {
				limen::agent::Reply reply;
				if ( planner && planner->poll( metadata.request, reply ) ) {
					metadata.request = 0;
					limen::stl::string error = reply.error;
					if ( reply.ok && metadata.brain.actAs( registry, reply.action, reply.arguments, context, error, "model" ) ) { if ( reply.action == "rest" ) { metadata.waiting = 10.0f; metadata.restUntil = limen::physics::time::current + 10.0; } }
					else {
						metadata.brain.note( { context.time, "model-rejected", reply.action, { { "error", error } }, 0.0f } );
						byCode();
						if ( !metadata.moving && metadata.waiting <= 0.0f ) metadata.waiting = 5.0f; // nothing it could do: don't ask again every tick
					}
				} else if ( !planner || limen::physics::time::current - metadata.asked > metadata.settings.brain.timeout ) {
					if ( planner ) planner->cancel( metadata.request );
					metadata.request = 0;
					metadata.brain.note( { context.time, "model-timeout", "", {}, 0.0f } );
					byCode();
				} else metadata.waiting = 0.5f; // not yet
			} else if ( metadata.settings.brain.model && planner ) {
				metadata.request = planner->submit( { context.name, metadata.brain.summary( context ), registry.tools( context ) } );
				metadata.asked = limen::physics::time::current;
				metadata.waiting = 0.5f;
			} else byCode();
		} else if ( metadata.waiting <= 0.0f ) {
			metadata.waiting = -1.0f;
			const auto& places = metadata.settings.wander.places;
			const float pick[3] = { random( metadata ), random( metadata ), random( metadata ) };
			pod::Vector3f target;
			// routine: places in order, repeated, by the hour; `@home` is its house, unknown places are skipped
			const auto& routine = metadata.settings.wander.routine;
			const float now = limen::NavAgentBehavior::hour();
			limen::stl::string place;
			bool routed = false;
			for ( size_t tried = 0; !routine.empty() && tried < routine.size() && !routed; ++tried ) {
				const auto& stop = routine[metadata.stop++ % routine.size()];
				if ( !active( stop, now ) ) continue;
				place = stop.place == "@home" ? metadata.settings.home : stop.place;
				routed = limen::NavBehavior::randomPoint( place, pick, target ) && limen::NavAgentBehavior::goTo( self, target );
			}
			if ( routine.empty() ) {
				place = places.empty() ? limen::stl::string() : places[std::min<size_t>( places.size() - 1, size_t( random( metadata ) * places.size() ) )];
				if ( limen::NavBehavior::randomPoint( place, pick, target ) ) limen::NavAgentBehavior::goTo( self, target );
			}
		}
		this->stayAwake( limen::scene::SLEEP_NAV );
		return;
	}
	metadata.waiting = -1.0f;
	if ( metadata.settings.doors.range > 0.0f ) openDoors( self, metadata, at );

	const auto& steps = metadata.path.steps;
	while ( metadata.next < steps.size() ) {
		const pod::Vector3f d = steps[metadata.next].at - at;
		if ( std::sqrt( d.x * d.x + d.z * d.z ) > metadata.settings.arrive * ( metadata.next + 1 == steps.size() ? 0.5f : 1.0f ) || ( steps[metadata.next].kind == limen::nav::LADDER && std::abs( d.y ) > 0.1f ) ) break;
		metadata.from = steps[metadata.next].at; ++metadata.next;
	}
	if ( metadata.next >= steps.size() ) {
		metadata.moving = false; metadata.status = metadata.path.complete ? "arrived" : "no way";
		pickIdle( metadata );
		play( self, metadata, metadata.settings.idle, 1.0f );
		if ( metadata.settings.wander.enabled ) this->stayAwake( limen::scene::SLEEP_NAV ); else this->sleepAt( limen::scene::SLEEP_NAV, token );
		return;
	}
	const auto& step = steps[metadata.next];
	pod::Vector3f to = step.at - at;
	const float flat = std::sqrt( to.x * to.x + to.z * to.z );
	pod::Vector3f move = {};
	if ( step.kind == limen::nav::LADDER ) {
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
			if ( limen::NavBehavior::floorAt( to, 0.6f, 1.0f, y ) ) { move.x += push.x * dt; move.z += push.z * dt; move.y = y - at.y; }
		}
	}
	transform.position = transform.position + move;
	// facing where it goes, at the rate that it turns
	if ( flat > 0.05f ) {
		const float want = std::atan2( to.x, to.z );
		if ( !metadata.yawKnown ) { metadata.yaw = want; metadata.yawKnown = true; }
		const float turn = metadata.settings.turn * dt, diff = wrap( want - metadata.yaw );
		metadata.yaw = wrap( metadata.yaw + std::clamp( diff, -turn, turn ) );
		transform.orientation = limen::quaternion::axisAngle<float>( pod::Vector3f{ 0, 1, 0 }, metadata.yaw );
	}
	metadata.status = "walking";
	play( self, metadata, metadata.settings.walk, metadata.settings.speed / std::max( metadata.settings.stride, 0.01f ) );
	this->stayAwake( limen::scene::SLEEP_NAV );
}
static limen::init::Registration NavAgentBehaviorSleeper( []{ limen::scene::registerSleeper( &limen::NavAgentBehavior::tick, limen::scene::SLEEP_NAV ); } );
void limen::NavAgentBehavior::render( limen::Object& self ){}
void limen::NavAgentBehavior::destroy( limen::Object& self ){
	auto& list = instances();
	list.erase( std::remove( list.begin(), list.end(), &self ), list.end() );
}
#undef this
const limen::property::Table& limen::NavAgentBehavior::State::properties() {
	using Self = limen::NavAgentBehavior::State;
	static const auto table = limen::property::table<Self>( "agent", {
		LIMEN_PROPERTY( settings.speed, "agent.speed", "walk speed, m/s" ).min( 0 ),
		LIMEN_PROPERTY( settings.turn, "agent.turn", "turn speed, radians/s" ).min( 0 ),
		LIMEN_PROPERTY( settings.arrive, "agent.arrive", "arrival radius, metres" ).min( 0 ),
		LIMEN_PROPERTY( settings.stride, "agent.stride", "metres per walk cycle (sets anim speed)" ).min( 0.01 ),
		LIMEN_PROPERTY( settings.idle, "agent.idle", "idle animation" ),
		LIMEN_PROPERTY( settings.walk, "agent.walk", "walk animation" ),
		LIMEN_PROPERTY( settings.rest, "agent.rest", "rest animation" ),
		LIMEN_PROPERTY( settings.bed, "agent.bed", "lying-in-bed animation" ),
		LIMEN_PROPERTY( settings.chair, "agent.chair", "sitting animation" ),
		LIMEN_PROPERTY( settings.idles, "agent.idles", "idle animations, one at a time" ),
		LIMEN_PROPERTY( settings.gesture, "agent.gesture", "talking animation" ),
		LIMEN_PROPERTY( settings.home, "agent.home", "home place" ),
		LIMEN_PROPERTY( settings.start, "agent.start", "start: home, or where placed" ).among( { "", "home" } ),
		LIMEN_PROPERTY( settings.voice, "agent.voice", "speak lines aloud" ),
		LIMEN_PROPERTY( settings.wander.enabled, "agent.wander.enabled", "wander when idle" ).effects( WANDER ),
		LIMEN_PROPERTY( settings.wander.pause, "agent.wander.pause", "wait per place, min and max seconds" ).effects( WANDER ),
		LIMEN_PROPERTY( settings.wander.places, "agent.wander.places", "places to visit; none = any" ),
		LIMEN_PROPERTY( settings.wander.routine, "agent.wander.routine", "places in turn: a name (@home), or { place, from, to } hours" ),
		LIMEN_PROPERTY( settings.personality, "agent.personality", "random, or { sociable, hardy, errands, curious, diligent, persona }" ).effects( TRAITS ),
		LIMEN_PROPERTY( settings.brain.enabled, "agent.brain.enabled", "choose actions by needs" ),
		LIMEN_PROPERTY( settings.brain.model, "agent.brain.model", "a model chooses its actions" ),
		LIMEN_PROPERTY( settings.brain.timeout, "agent.brain.timeout", "model timeout, seconds" ).min( 0 ),
		LIMEN_PROPERTY( settings.avoid.radius, "agent.avoid.radius", "avoidance radius, metres; 0 = off" ).min( 0 ),
		LIMEN_PROPERTY( settings.doors.range, "agent.doors.range", "door open range, metres; 0 = off" ).min( 0 ),
		LIMEN_PROPERTY( settings.doors.cooldown, "agent.doors.cooldown", "seconds before reopening a door" ).min( 0 ),
	} );
	return table;
}
namespace {
	// random traits are rolled from its name when it first thinks
	void personalized( limen::NavAgentBehavior::State& metadata ) {
		const auto& personality = metadata.settings.personality;
		auto& brain = metadata.settings.brain;
		brain.randomTraits = personality.random;
		brain.traits = personality.random || personality.weighted;
		brain.character = personality.weighted ? personality.traits : limen::agent::Traits();
	}
	// a property change: its character, given to its brain on its next think, its next wait; and a wake, it sleeps when idle
	void changed( limen::Entity& self, const limen::property::Property& property ) {
		auto& metadata = self.getComponent<limen::NavAgentBehavior::State>();
		if ( property.changes & limen::NavAgentBehavior::TRAITS ) { ::personalized( metadata ); metadata.characterSet = false; }
		if ( property.changes & limen::NavAgentBehavior::WANDER ) metadata.waiting = -1.0f;
		self.wake();
	}
	static limen::init::Registration navAgentProperties( []{ limen::property::bind<limen::NavAgentBehavior::State>( ::changed ); } );
}

bool limen::NavAgentBehavior::goTo( limen::Object& agent, const pod::Vector3f& at ) {
	auto& metadata = agent.getComponent<limen::NavAgentBehavior::State>();
	unsettle( agent, metadata );
	const pod::Vector3f here = limen::transform::flatten( agent.getComponent<pod::Transform<>>() ).position;
	limen::nav::Path path;
	if ( !limen::NavBehavior::route( here, at, path ) || path.steps.size() < 2 ) { metadata.status = "no way"; return false; }
	metadata.path = std::move( path ); metadata.next = 1; metadata.from = metadata.path.steps[0].at; metadata.goal = at;
	metadata.moving = true; metadata.status = "walking";
	agent.wake();
	return true;
}
bool limen::NavAgentBehavior::goToPlace( limen::Object& agent, const limen::stl::string& place ) {
	pod::Vector3f at;
	if ( !limen::NavBehavior::placeTarget( limen::transform::flatten( agent.getComponent<pod::Transform<>>() ).position, place, at ) ) return false;
	return goTo( agent, at );
}
namespace {
	// the day's clock, limen::settings block engine.ext.nav.day: speed over the world clock, starting hour
	struct Day {
		double scale = 60.0, start = 8.0;
		static const limen::property::Table& properties() {
			using Self = Day;
			static const auto table = limen::property::table<Self>( "day", {
				LIMEN_PROPERTY( scale, "scale", "day speed vs the world clock" ).min( 0 ),
				LIMEN_PROPERTY( start, "start", "starting hour" ).range( 0, 24 ),
			} );
			return table;
		}
	} day;
	static limen::init::Registration dayBlock( []{ limen::settings::add( "engine.ext.nav.day", ::day ); } );
}
double limen::NavAgentBehavior::time() {
	return ::day.start + dayOffset() + limen::physics::time::current * ::day.scale / 3600.0;
}
float limen::NavAgentBehavior::hour() {
	const double hours = limen::NavAgentBehavior::time();
	return (float) ( hours - 24.0 * std::floor( hours / 24.0 ) );
}
void limen::NavAgentBehavior::wander( limen::Object& agent, bool on ) {
	auto& metadata = agent.getComponent<limen::NavAgentBehavior::State>();
	metadata.settings.wander.enabled = on; metadata.waiting = -1.0f;
	agent.wake();
}
void limen::NavAgentBehavior::stop( limen::Object& agent ) {
	auto& metadata = agent.getComponent<limen::NavAgentBehavior::State>();
	metadata.moving = false; metadata.status = "idle";
	agent.wake();
}

// its character from its personality
void limen::NavAgentBehavior::loaded( limen::NavAgentBehavior::State& m ) { ::personalized( m ); }
