#include "camera.h"
#include <uf/engine/description/description.h>

#include <uf/engine/property/entity.h>
#include <uf/utils/memory/vector.h>
#include <uf/utils/singletons/pre_main.h>

#include <algorithm>
#include <mutex>

UF_BEHAVIOR_REGISTER_CPP(ext::SkyCameraBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::SkyCameraBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	// what there is of them, by uid (a scene asks for its own every frame: not a walk of its tree)
	std::mutex mutex;
	uf::stl::vector<size_t> cameras;

	static uf::StaticInitialization skyCameraProperties( []{ uf::property::bind<ext::SkyCameraBehavior::Metadata>(); } );
}

uf::Entity* ext::SkyCameraBehavior::of( uf::Entity& scene ) {
	std::lock_guard<std::mutex> lock( ::mutex );
	for ( size_t uid : ::cameras ) {
		auto* entity = uf::Entity::find( uid );
		if ( !entity ) continue;
		uf::Entity* root = entity;
		while ( root->hasParent() ) root = &root->getParent();
		if ( root == &scene ) return entity;
	}
	return NULL;
}

void ext::SkyCameraBehavior::initialize( uf::Object& self ) {
	auto& metadata = this->getComponent<ext::SkyCameraBehavior::Metadata>();
	uf::description::load( self, metadata );
	std::lock_guard<std::mutex> lock( ::mutex );
	if ( std::find( ::cameras.begin(), ::cameras.end(), self.getUid() ) == ::cameras.end() ) ::cameras.emplace_back( self.getUid() );
}
void ext::SkyCameraBehavior::tick( uf::Object& self ) {}
void ext::SkyCameraBehavior::render( uf::Object& self ) {}
void ext::SkyCameraBehavior::destroy( uf::Object& self ) {
	std::lock_guard<std::mutex> lock( ::mutex );
	::cameras.erase( std::remove( ::cameras.begin(), ::cameras.end(), self.getUid() ), ::cameras.end() );
}
#undef this

const uf::property::Table& ext::SkyCameraBehavior::Metadata::properties() {
	using Self = ext::SkyCameraBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "skyCamera", {
		UF_PROPERTY( scale, "skyCamera.scale", "sky room scale vs the world" ).min( 0.001 ),
	} );
	return table;
}
