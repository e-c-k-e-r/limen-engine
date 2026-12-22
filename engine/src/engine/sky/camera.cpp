#include "camera.h"
#include <limen/engine/description/description.h>

#include <limen/engine/property/entity.h>
#include <limen/utils/memory/vector.h>
#include <limen/utils/singletons/pre_main.h>

#include <algorithm>
#include <mutex>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::SkyCameraBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::SkyCameraBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	// live ones by uid: a scene asks every frame, so no tree walk
	std::mutex mutex;
	limen::stl::vector<size_t> cameras;

	static limen::StaticInitialization skyCameraProperties( []{ limen::property::bind<limen::SkyCameraBehavior::State>(); } );
}

limen::Entity* limen::SkyCameraBehavior::of( limen::Entity& scene ) {
	std::lock_guard<std::mutex> lock( ::mutex );
	for ( size_t uid : ::cameras ) {
		auto* entity = limen::Entity::find( uid );
		if ( !entity ) continue;
		limen::Entity* root = entity;
		while ( root->hasParent() ) root = &root->getParent();
		if ( root == &scene ) return entity;
	}
	return NULL;
}

void limen::SkyCameraBehavior::initialize( limen::Object& self ) {
	auto& metadata = this->getComponent<limen::SkyCameraBehavior::State>();
	limen::description::load( self, metadata );
	std::lock_guard<std::mutex> lock( ::mutex );
	if ( std::find( ::cameras.begin(), ::cameras.end(), self.uid() ) == ::cameras.end() ) ::cameras.emplace_back( self.uid() );
}
void limen::SkyCameraBehavior::tick( limen::Object& self ) {}
void limen::SkyCameraBehavior::render( limen::Object& self ) {}
void limen::SkyCameraBehavior::destroy( limen::Object& self ) {
	std::lock_guard<std::mutex> lock( ::mutex );
	::cameras.erase( std::remove( ::cameras.begin(), ::cameras.end(), self.uid() ), ::cameras.end() );
}
#undef this

const limen::property::Table& limen::SkyCameraBehavior::State::properties() {
	using Self = limen::SkyCameraBehavior::State;
	static const auto table = limen::property::table<Self>( "skyCamera", {
		LIMEN_PROPERTY( scale, "skyCamera.scale", "sky room scale vs the world" ).min( 0.001 ),
	} );
	return table;
}
