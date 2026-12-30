#include "behavior.h"
#include "../sky/camera.h"
#include <limen/engine/description/description.h>
#include <limen/engine/io/io.h>
#include <limen/engine/object/object.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/graph/animated.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/camera/camera.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/init/init.h>

#include <algorithm>
#include <mutex>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::FeedBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::FeedBehavior, ticks = false, renders = false, thread = "")
LIMEN_BEHAVIOR_REGISTER_CPP(limen::ScreenBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::ScreenBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::FeedBehavior::State;
	using Screen = limen::ScreenBehavior::State;
	using Kind = limen::io::Kind;
	// live ones and the screens, and the views of those drawn, by uid (a view is the renderer's: not the entity's state, not recorded)
	std::mutex mutex;
	limen::stl::vector<size_t> feeds, screens;
	struct Drawn { limen::renderer::ViewId view = 0; pod::Vector2ui size = {}; limen::stl::string texture; size_t scene = 0; };
	limen::stl::unordered_map<size_t, Drawn> drawn;

	limen::Entity* sceneOf( limen::Entity& entity ) {
		limen::Entity* root = &entity;
		while ( root->hasParent() ) root = &root->getParent();
		return root;
	}
	// its view given back, the image it drew taken from what shows it
	void stop( size_t uid ) {
		auto found = ::drawn.find( uid );
		if ( found == ::drawn.end() ) return;
		limen::renderer::destroyView( found->second.view );
		if ( auto* scene = limen::Entity::find( found->second.scene ); scene && scene->hasComponent<limen::graph::ImageFeeds>() ) {
			auto& feeds = scene->getComponent<limen::graph::ImageFeeds>();
			if ( auto it = feeds.drawn.find( found->second.texture ); it != feeds.drawn.end() ) feeds.drawn.erase( it );
		}
		::drawn.erase( found );
	}
	// the others that draw into its texture turned off (Source's SetOnAndTurnOthersOff: one camera to _rt_Camera at a time)
	void othersOff( limen::Entity& self ) {
		const auto& texture = self.getComponent<State>().texture;
		for ( size_t uid : ::feeds ) {
			if ( uid == self.uid() ) continue;
			auto* other = limen::Entity::find( uid );
			if ( other && other->hasComponent<State>() && other->getComponent<State>().texture == texture ) other->getComponent<State>().on = false;
		}
	}
	pod::Vector3f placeOf( limen::Entity& e ) { return e.hasComponent<pod::Transform<>>() ? limen::transform::flatten( e.getComponent<pod::Transform<>>() ).position : pod::Vector3f{}; }
	// the camera a screen shows, by its name in its scene; none: NULL
	limen::Entity* shown( limen::Entity& screen ) {
		const auto& name = screen.getComponent<Screen>().camera;
		if ( name.empty() ) return nullptr;
		auto* state = limen::io::stateOf( screen );
		if ( !state ) return nullptr;
		for ( auto* found : limen::io::targets( *state, name, &screen ) ) if ( found && found->hasComponent<State>() ) return found;
		return nullptr;
	}
	static limen::init::Registration feedProperties( []{ limen::property::bind<State>(); limen::property::bind<Screen>(); } );
}

void limen::FeedBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	limen::io::attach( self );
	limen::io::declare( self, limen::io::Input{ "SetOn", Kind::NONE, "it draws what it sees for its screens", []( limen::Entity& e, const limen::io::Message& ) { e.getComponent<State>().on = true; } } );
	limen::io::declare( self, limen::io::Input{ "SetOff", Kind::NONE, "it draws nothing", []( limen::Entity& e, const limen::io::Message& ) { e.getComponent<State>().on = false; } } );
	limen::io::declare( self, limen::io::Input{ "SetOnAndTurnOthersOff", Kind::NONE, "it draws, the others into its texture stop", []( limen::Entity& e, const limen::io::Message& ) {
		std::lock_guard<std::mutex> lock( ::mutex );
		e.getComponent<State>().on = true;
		::othersOff( e );
	} } );
	limen::io::declare( self, limen::io::Input{ "ChangeFOV", Kind::FLOAT, "its field of view, degrees", []( limen::Entity& e, const limen::io::Message& msg ) { if ( msg.parameter.number > 0.0 ) e.getComponent<State>().fov = (float) msg.parameter.number; } } );
	std::lock_guard<std::mutex> lock( ::mutex );
	if ( std::find( ::feeds.begin(), ::feeds.end(), self.uid() ) == ::feeds.end() ) ::feeds.emplace_back( self.uid() );
}
void limen::FeedBehavior::tick( limen::Object& self ) {}
void limen::FeedBehavior::render( limen::Object& self ) {}
void limen::FeedBehavior::destroy( limen::Object& self ) {
	std::lock_guard<std::mutex> lock( ::mutex );
	::feeds.erase( std::remove( ::feeds.begin(), ::feeds.end(), self.uid() ), ::feeds.end() );
	::stop( self.uid() );
}
#undef this

void limen::FeedBehavior::draw( limen::Object& scene, limen::renderer::SceneId graphScene, const limen::renderer::ViewSettings& settings, const limen::renderer::ViewGI& gi, const pod::Vector3f& eye ) {
	std::lock_guard<std::mutex> lock( ::mutex );
	// which draw: of the cameras that are on, into each texture the one whose screen is nearest the eye, within its reach
	limen::stl::unordered_map<limen::stl::string, std::pair<size_t, float>> chosen; // a texture's: its camera, how far its screen is
	if ( graphScene && limen::renderer::drawsFeeds() ) for ( size_t uid : ::screens ) {
		auto* screen = limen::Entity::find( uid );
		if ( !screen || ::sceneOf( *screen ) != &scene ) continue;
		auto* camera = ::shown( *screen );
		if ( !camera || !camera->getComponent<State>().on ) continue;
		const auto& m = camera->getComponent<State>();
		const float far = limen::vector::norm( ::placeOf( *screen ) - eye );
		if ( far > m.reach ) continue;
		auto& best = chosen[m.texture];
		if ( !best.first || far < best.second ) best = { camera->uid(), far };
	}
	const auto draws = [&]( size_t uid ) {
		auto* entity = limen::Entity::find( uid );
		if ( !entity || !entity->hasComponent<State>() ) return false;
		const auto found = chosen.find( entity->getComponent<State>().texture );
		return found != chosen.end() && found->second.first == uid;
	};
	// (gone, off, not chosen, or another scene's that is not drawn now: given back)
	for ( auto it = ::drawn.begin(); it != ::drawn.end(); ) {
		const size_t uid = it->first; ++it;
		if ( !draws( uid ) ) ::stop( uid );
	}
	if ( chosen.empty() ) return;
	auto& images = scene.getComponent<limen::graph::ImageFeeds>();
	for ( const auto& [ texture, pick ] : chosen ) {
		const size_t uid = pick.first;
		auto* entity = limen::Entity::find( uid );
		if ( !entity ) continue;
		const auto& m = entity->getComponent<State>();
		if ( m.size.x == 0 || m.size.y == 0 || m.texture.empty() ) continue;
		// (a new size or texture: a new view)
		if ( const auto had = ::drawn.find( uid ); had != ::drawn.end() && had->second.view && ( had->second.size != m.size || had->second.texture != m.texture ) ) ::stop( uid );
		auto& now = ::drawn[uid];
		if ( !now.view ) {
			limen::renderer::ViewDesc desc;
			desc.feed = m.size;
			now.view = limen::renderer::createView( desc );
			now.size = m.size; now.texture = m.texture; now.scene = scene.uid();
		}
		if ( !now.view ) continue;
		limen::renderer::setScene( now.view, graphScene );
		auto own = settings;
		own.water = {}; own.dof = {}; // (what the eye is in and focuses on is the window's)
		limen::renderer::setSettings( now.view, own );
		limen::renderer::setGI( now.view, gi ); // (the field and what moves in it are the scene's)
		// its eye: where it is, looking along its +z as a camera does
		pod::Camera camera;
		camera.transform = limen::transform::flatten( entity->getComponent<pod::Transform<>>() );
		camera.stereoscopic = false;
		limen::camera::projection( camera, limen::matrix::perspective( m.fov * ( 3.14159265358f / 180.0f ), (float) m.size.x / (float) m.size.y, m.clip.x, m.clip.y ) );
		limen::camera::update( camera );
		limen::renderer::Camera eyes;
		eyes.count = 1;
		for ( auto i = 0; i < 2; ++i ) {
			eyes.eyes[i] = { limen::camera::view( camera, 0 ), limen::camera::projection( camera, 0 ) };
			eyes.sky[i] = limen::camera::view( camera, 0 );
		}
		eyes.position = camera.transform.position;
		// the 3D sky as its sky camera sees it from where the feed is (limen::Scene::getCamera's for the eye)
		if ( auto* sky = limen::SkyCameraBehavior::of( scene ) ) {
			const float scale = std::max( sky->getComponent<limen::SkyCameraBehavior::State>().scale, 0.001f );
			pod::Camera skyCamera = camera;
			skyCamera.transform.position = sky->getComponent<pod::Transform<>>().position + camera.transform.position / scale;
			limen::camera::update( skyCamera );
			for ( auto i = 0; i < 2; ++i ) eyes.sky[i] = limen::camera::view( skyCamera, 0 );
		}
		limen::renderer::setCamera( now.view, eyes );
		images.drawn[m.texture] = limen::renderer::viewTexture( now.view );
	}
}
void limen::FeedBehavior::lost() {
	std::lock_guard<std::mutex> lock( ::mutex );
	for ( auto& [ uid, feed ] : ::drawn ) {
		if ( auto* scene = limen::Entity::find( feed.scene ); scene && scene->hasComponent<limen::graph::ImageFeeds>() ) scene->getComponent<limen::graph::ImageFeeds>().drawn.clear();
	}
	::drawn.clear();
}
void limen::FeedBehavior::release( limen::Object& scene ) {
	std::lock_guard<std::mutex> lock( ::mutex );
	for ( auto it = ::drawn.begin(); it != ::drawn.end(); ) {
		const size_t uid = it->first; const bool ours = it->second.scene == scene.uid(); ++it;
		if ( ours ) ::stop( uid );
	}
}

#define this (&self)
void limen::ScreenBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<Screen>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	limen::io::attach( self );
	limen::io::declare( self, limen::io::Input{ "SetCamera", Kind::STRING, "the camera it shows, by name", []( limen::Entity& e, const limen::io::Message& msg ) { e.getComponent<Screen>().camera = msg.parameter.text; } } );
	std::lock_guard<std::mutex> lock( ::mutex );
	if ( std::find( ::screens.begin(), ::screens.end(), self.uid() ) == ::screens.end() ) ::screens.emplace_back( self.uid() );
}
void limen::ScreenBehavior::tick( limen::Object& self ) {}
void limen::ScreenBehavior::render( limen::Object& self ) {}
void limen::ScreenBehavior::destroy( limen::Object& self ) {
	std::lock_guard<std::mutex> lock( ::mutex );
	::screens.erase( std::remove( ::screens.begin(), ::screens.end(), self.uid() ), ::screens.end() );
}
#undef this
// (what they are is their properties: nothing more to keep)
void limen::FeedBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
void limen::FeedBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {}
void limen::ScreenBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
void limen::ScreenBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {}
const limen::property::Table& limen::ScreenBehavior::State::properties() {
	using Self = limen::ScreenBehavior::State;
	static const auto table = limen::property::table<Self>( "screen", {
		LIMEN_PROPERTY( camera, "screen.camera", "the camera whose feed it shows, by name" ),
	} );
	return table;
}

const limen::property::Table& limen::FeedBehavior::State::properties() {
	using Self = limen::FeedBehavior::State;
	static const auto table = limen::property::table<Self>( "feed", {
		LIMEN_PROPERTY( texture, "feed.texture", "the graph image key its screens show it by (Source's _rt_camera)" ),
		LIMEN_PROPERTY( fov, "feed.fov", "its field of view, degrees" ).min( 1 ).max( 179 ),
		LIMEN_PROPERTY( size, "feed.size", "its texture's size, pixels" ),
		LIMEN_PROPERTY( clip, "feed.clip", "its near and far planes (m); far 0: none, as the player's" ),
		LIMEN_PROPERTY( reach, "feed.reach", "how near the eye one of its screens is for it to draw (m)" ).min( 0 ),
		LIMEN_PROPERTY( on, "feed.on", "it draws what it sees" ),
	} );
	return table;
}
