#include "behavior.h"
#include <limen/engine/viewpoint/viewpoint.h>
#include <limen/engine/description/description.h>
#include <limen/engine/animation/animator.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/io/io.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/camera/camera.h>
#include <limen/utils/math/matrix.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/init/init.h>

#include <mutex>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::ViewpointBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::ViewpointBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::ViewpointBehavior::State;
	// those that are on, the latest last; each with its uid, so one gone is passed by
	struct Seen { limen::Entity* entity = nullptr; size_t uid = 0; bool holds = false; };
	std::mutex& guard() { static auto* m = new std::mutex; return *m; }
	limen::stl::vector<Seen>& seen() { static auto* list = new limen::stl::vector<Seen>; return *list; }
	void drop( limen::Entity& self ) {
		std::lock_guard<std::mutex> lock( ::guard() );
		auto& list = ::seen();
		std::erase_if( list, [&]( const Seen& one ) { return one.entity == &self || !limen::Entity::alive( one.entity, one.uid ); } );
	}
	// where it sees from: its node's (of the model it is under: its parent's own, or the graph its parent is a node of), kept at its offset and
	// turn; else where it is
	pod::Transform<> eyeOf( limen::Object& self, const State& m ) {
		auto world = limen::transform::flatten( self.getComponent<pod::Transform<>>() );
		world.reference = NULL;
		if ( m.node.empty() || !self.hasParent() ) return world;
		auto& parent = self.getParent().as<limen::Object>();
		limen::Object* root = limen::graph::instanceOf( std::as_const( parent ) ) ? &parent : nullptr;
		if ( !root ) limen::graph::nodeOf( parent, &root );
		if ( !root || !limen::animator::of( *root ) ) return world;
		const auto& model = limen::graph::modelOf( *root );
		const auto* node = limen::graph::find( model, m.node );
		if ( !node ) return world;
		const int32_t index = (int32_t) ( node - model.nodes.data() );
		pod::Transform<> local;
		local.position = m.offset;
		local.orientation = m.turn;
		auto placed = limen::transform::fromMatrix( limen::matrix::multiply( limen::animator::worldOf( *root, index ), limen::transform::model( local ) ) );
		placed.scale = { 1, 1, 1 };
		placed.reference = NULL;
		return placed;
	}
	// its camera where it sees from, as wide as the player's eye
	void look( limen::Object& self, const State& m ) {
		auto& camera = self.getComponent<pod::Camera>();
		camera.transform = ::eyeOf( self, m );
		if ( !limen::scene::scenes.empty() ) {
			auto& player = limen::scene::current().getPlayer();
			if ( &player != &self && player.hasComponent<pod::Camera>() ) {
				const auto& eye = player.getComponent<pod::Camera>();
				for ( size_t i = 0; i < limen::camera::maxViews; ++i ) limen::camera::projection( camera, limen::camera::projection( eye, i ), (int) i );
			}
		}
		limen::camera::update( camera );
	}
	static limen::init::Registration viewpointProperties( []{ limen::property::bind<limen::ViewpointBehavior::State>(); } );
}

limen::Entity* limen::viewpoint::current() {
	std::lock_guard<std::mutex> lock( ::guard() );
	auto& list = ::seen();
	for ( auto it = list.rbegin(); it != list.rend(); ++it ) if ( limen::Entity::alive( it->entity, it->uid ) ) return it->entity;
	return nullptr;
}
bool limen::viewpoint::holds() {
	std::lock_guard<std::mutex> lock( ::guard() );
	auto& list = ::seen();
	for ( auto it = list.rbegin(); it != list.rend(); ++it ) if ( limen::Entity::alive( it->entity, it->uid ) ) return it->holds;
	return false;
}
void limen::ViewpointBehavior::set( limen::Object& self, bool on ) {
	auto& m = this->getComponent<State>();
	::drop( self );
	m.on = on;
	if ( !on ) return;
	::look( self, m );
	if ( !m.node.empty() ) {
		limen::Object* root = self.hasParent() && limen::graph::instanceOf( std::as_const( self.getParent().as<limen::Object>() ) ) ? &self.getParent().as<limen::Object>() : nullptr;
		LIMEN_MSG_DEBUG( "{}: seen from {} of {}: {}", self.name(), m.node, self.hasParent() ? self.getParent().name() : limen::stl::string( "nothing" ),
			!root ? "not a model's" : !limen::animator::of( *root ) ? "no animator" : !limen::graph::find( limen::graph::modelOf( *root ), m.node ) ? "no such node" : "found" );
	}
	std::lock_guard<std::mutex> lock( ::guard() );
	::seen().emplace_back( Seen{ &self, self.uid(), m.holds } );
	self.wake();
}

void limen::ViewpointBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	limen::io::attach( self );
	using Kind = limen::io::Kind;
	limen::io::declare( self, limen::io::Input{ "Enable", Kind::NONE, "the player sees from it", []( limen::Entity& e, const limen::io::Message& ) { set( e.as<limen::Object>(), true ); } } );
	limen::io::declare( self, limen::io::Input{ "Disable", Kind::NONE, "the player sees from its own eye again", []( limen::Entity& e, const limen::io::Message& ) { set( e.as<limen::Object>(), false ); } } );
	if ( m.on ) limen::io::atStart( self, []( limen::Entity& e ) { auto& self = e.as<limen::Object>(); if ( self.getComponent<State>().on ) set( self, true ); } );
}
void limen::ViewpointBehavior::tick( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	if ( m.on ) ::look( self, m );
}
void limen::ViewpointBehavior::render( limen::Object& self ) {}
void limen::ViewpointBehavior::destroy( limen::Object& self ) { ::drop( self ); }
#undef this

const limen::property::Table& limen::ViewpointBehavior::State::properties() {
	using Self = limen::ViewpointBehavior::State;
	static const auto table = limen::property::table<Self>( "viewpoint", {
		LIMEN_PROPERTY( on, "viewpoint.on", "the player sees from it, from its start" ),
		LIMEN_PROPERTY( holds, "viewpoint.holds", "the player is held where it is meanwhile" ),
		LIMEN_PROPERTY( node, "viewpoint.node", "the node of the model it is under it is fixed to (an attachment's bone); none: where it is" ),
		LIMEN_PROPERTY( offset, "viewpoint.offset", "from that node, metres in its space" ),
		LIMEN_PROPERTY( turn, "viewpoint.turn", "turned so in that node's space" ),
	} );
	return table;
}
// whether it is seen from
void limen::ViewpointBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {
	writer.u8( 1 );
	writer.u8( on ? 1 : 0 );
}
void limen::ViewpointBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {
	if ( reader.u8() != 1 ) return;
	const bool seen = reader.u8() != 0;
	if ( !reader.ok() ) return;
	limen::ViewpointBehavior::set( self, seen );
}
