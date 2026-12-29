#include "common.h"
#include <limen/engine/description/description.h>
#include <limen/engine/io/io.h>
#include <limen/engine/object/object.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/utils/init/init.h>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::DeployBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::DeployBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::DeployBehavior::State;
	using limen::npc::Task;
	using limen::npc::Status;
	namespace npc = limen::npc;
	namespace common = limen::npc::common;
	using common::Npc;
	// it has something to open: an activity or a slide (else it is always open)
	bool opens( const State& s ) { return !s.activities.open.empty() || !s.activities.close.empty() || !s.slide.node.empty(); }
	void opened( limen::Object& self, bool open ) {
		auto& s = this->getComponent<State>();
		s.run.open = open;
		this->getComponent<Npc>().run.ready = open;
	}

	struct Turn { const char* name; float (*bid)( limen::Object& ); npc::Schedule (*schedule)( limen::Object& ); };
	const Turn TURNS[] = {
		// told off: it closes
		{ "deploy.off", []( limen::Object& self ) -> float {
			const auto& s = this->getComponent<State>();
			return !this->getComponent<Npc>().on && s.run.open && ::opens( s ) ? 90.0f : 0.0f;
		}, []( limen::Object& ) { return npc::Schedule{ "off", { common::task( "release" ), common::task( "aim", "ahead" ), common::task( "face", "ahead", 2.0f ), common::task( "deploy:close" ) } }; } },
		// one in sight, or its alertness come to its wakes: it opens
		{ "deploy.open", []( limen::Object& self ) -> float {
			const auto& s = this->getComponent<State>();
			const auto& m = this->getComponent<Npc>();
			return m.on && !s.run.open && ( ( m.run.conditions & npc::SEE_ENEMY ) || ( s.wakes > 0 && m.run.alert >= s.wakes ) ) ? 55.0f : 0.0f;
		}, []( limen::Object& ) { return npc::Schedule{ "open", { common::task( "deploy:open" ) }, npc::TIPPED | npc::DISABLED }; } },
		// open with nothing else to do: it closes
		{ "deploy.retire", []( limen::Object& self ) -> float {
			const auto& s = this->getComponent<State>();
			return this->getComponent<Npc>().on && s.run.open && ::opens( s ) ? 20.0f : 0.0f;
		}, []( limen::Object& ) {
			return npc::Schedule{ "retire", { common::task( "release" ), common::task( "line", "retire", 1 ), common::task( "aim", "ahead" ), common::task( "face", "ahead", 2.0f ), common::task( "deploy:close" ) }, npc::SEE_ENEMY | npc::TIPPED };
		} },
	};
	void defineTasks() {
		// opens: its sound, its line, OnDeploy, its activity once (its slide out); then it stands open, ready
		npc::defineTask( "deploy:open", []( limen::Object& self, const Task&, bool first, float since ) -> Status {
			auto& s = this->getComponent<State>();
			if ( s.run.open ) return npc::DONE;
			if ( first ) {
				common::say( self, s.sounds.open );
				npc::line( self, "deploy" );
				limen::io::fire( self, "OnDeploy" );
				common::once( self, s.activities.open );
				s.run.slideTo = 1.0f;
			}
			if ( since < common::lengthOf( self, s.activities.open ) || ( !s.slide.node.empty() && s.run.opened < 1.0f ) ) return npc::RUNNING;
			::opened( self, true );
			common::stand( self, s.activities.openIdle );
			common::say( self, s.sounds.opened );
			return npc::DONE;
		} );
		// closes: its sound, OnRetire (not as it was tipped over), its activity once (its slide in); then it stands closed, not ready
		npc::defineTask( "deploy:close", []( limen::Object& self, const Task&, bool first, float since ) -> Status {
			auto& s = this->getComponent<State>();
			if ( !s.run.open ) return npc::DONE;
			const bool tipped = this->getComponent<Npc>().run.tipped;
			if ( first ) {
				common::say( self, s.sounds.close );
				if ( !tipped ) limen::io::fire( self, "OnRetire" );
				common::once( self, s.activities.close );
				s.run.slideTo = 0.0f;
			}
			if ( since < common::lengthOf( self, s.activities.close ) || ( !s.slide.node.empty() && s.run.opened > 0.0f ) ) return npc::RUNNING;
			::opened( self, false );
			common::stand( self, s.activities.closedIdle );
			if ( !tipped ) npc::line( self, "autosearch" );
			return npc::DONE;
		} );
	}
	static limen::init::Registration deploySetup( []{ limen::property::bind<limen::DeployBehavior::State>(); ::defineTasks(); } );
}

void limen::DeployBehavior::initialize( limen::Object& self ) {
	auto& s = this->getComponent<State>();
	limen::description::load( self, s );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( s );
	limen::io::attach( self );
	for ( const char* name : { "OnDeploy", "OnRetire" } ) limen::io::declare( self, limen::io::Output{ name, limen::io::Kind::NONE, "" } );
	// (its slide as its NPC ticks: on its first bidder; a behaviour of its own on its NPC's channel would sleep as the NPC put it to sleep)
	for ( const auto& turn : ::TURNS ) npc::offer( self, npc::Bidder{ turn.name, turn.bid, turn.schedule, &turn == &::TURNS[0] ? &limen::DeployBehavior::tick : nullptr } );
	// closed as it starts, unless it has nothing to open
	::opened( self, !::opens( s ) );
	s.run.opened = s.run.slideTo = s.run.open ? 1.0f : 0.0f;
	self.wake();
}
// its slide toward where it goes
void limen::DeployBehavior::tick( limen::Object& self ) {
	auto& s = this->getComponent<State>();
	if ( s.slide.node.empty() ) return;
	const double at = common::now();
	const float dt = s.run.slid < 0.0 ? 0.0f : (float) std::min( 0.25, at - s.run.slid ), way = std::fabs( s.slide.open - s.slide.closed );
	s.run.slid = at;
	const float step = way > 1.0e-4f ? s.slide.speed / way * dt : 1.0f;
	s.run.opened = s.run.opened < s.run.slideTo ? std::min( s.run.slideTo, s.run.opened + step ) : std::max( s.run.slideTo, s.run.opened - step );
	limen::NpcBehavior::move( self, s.slide.node, pod::Vector3f{ 0, s.slide.closed + ( s.slide.open - s.slide.closed ) * s.run.opened, 0 } );
	if ( s.run.opened != s.run.slideTo ) self.wakeAt( at + 1.0 / 30.0 );
}
void limen::DeployBehavior::render( limen::Object& self ) {}
void limen::DeployBehavior::destroy( limen::Object& self ) { for ( const auto& turn : ::TURNS ) npc::withdraw( self, turn.name ); }
#undef this

void limen::DeployBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {
	writer.u8( 1 );
	writer.u8( run.open ? 1 : 0 );
}
void limen::DeployBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {
	if ( reader.u8() != 1 ) return;
	const bool open = reader.u8() != 0;
	if ( !reader.ok() ) return;
	::opened( self, open );
	run.opened = run.slideTo = open ? 1.0f : 0.0f;
	if ( auto idle = limen::npc::clipFor( self, open ? activities.openIdle : activities.closedIdle ); !idle.empty() && self.hasComponent<limen::AnimatedBehavior::State>() ) limen::AnimatedBehavior::setDefault( self, idle );
}

const limen::property::Table& limen::DeployBehavior::State::properties() {
	using Self = limen::DeployBehavior::State;
	static const auto table = limen::property::table<Self>( "deploy", {
		LIMEN_PROPERTY( wakes, "deploy.wakes", "the alertness that opens it; 0 one in sight" ),
		LIMEN_PROPERTY( activities.open, "deploy.activities.open", "its activity as it opens" ),
		LIMEN_PROPERTY( activities.openIdle, "deploy.activities.openIdle", "standing open" ),
		LIMEN_PROPERTY( activities.close, "deploy.activities.close", "as it closes" ),
		LIMEN_PROPERTY( activities.closedIdle, "deploy.activities.closedIdle", "standing closed" ),
		LIMEN_PROPERTY( slide.node, "deploy.slide.node", "a node of it slid out as it opens; none: none" ),
		LIMEN_PROPERTY( slide.closed, "deploy.slide.closed", "metres along its model's up it is closed" ),
		LIMEN_PROPERTY( slide.open, "deploy.slide.open", "and open" ),
		LIMEN_PROPERTY( slide.speed, "deploy.slide.speed", "metres a second" ).min( 0 ),
		LIMEN_PROPERTY( sounds.open, "deploy.sounds.open", "as it opens" ),
		LIMEN_PROPERTY( sounds.close, "deploy.sounds.close", "as it closes" ),
		LIMEN_PROPERTY( sounds.opened, "deploy.sounds.opened", "as it stands open" ),
	} );
	return table;
}
