// reflection probes: a cube map at a place, the nearest of which a drawn object reflects (common/reflection.slangh)
#include <limen/engine/graph/graph.h>
#include <limen/utils/init/init.h>
#include <limits>

const limen::property::Table& limen::graph::reflection::Described::properties() {
	using Self = limen::graph::reflection::Described;
	static const auto table = limen::property::table<Self>( "reflection probe", {
		LIMEN_PROPERTY( position, "position", "where its cube map was made" ),
		LIMEN_PROPERTY( texture, "texture", "its cube map, a texture's key" ),
	} );
	return table;
}
const limen::property::Table& limen::graph::reflection::Probes::properties() {
	using Self = limen::graph::reflection::Probes;
	static const auto table = limen::property::table<Self>( "reflection probes", {
		LIMEN_PROPERTY( probes, "reflection.probes", "cube maps at places, the nearest of which a drawn object reflects" ),
	} );
	return table;
}
namespace {
	// paths only: read from the graph's layers as it enters the scene
	static limen::init::Registration reflectionProperties( []{ limen::property::bind( { &limen::graph::reflection::Probes::properties(), []( limen::Entity& ) -> void* { return nullptr; } } ); } );
}

void limen::graph::reflection::add( pod::ReflectionProbes& probes, const pod::Vector3f& position, int32_t texture, uint32_t owner ) {
	if ( texture < 0 ) return;
	probes.probes.emplace_back( pod::ReflectionProbes::Probe{ position, texture, owner } );
	++probes.revision;
}
size_t limen::graph::reflection::remove( pod::ReflectionProbes& probes, uint32_t owner ) {
	if ( owner == 0 ) return 0;
	const size_t gone = std::erase_if( probes.probes, [&]( const auto& probe ) { return probe.owner == owner; } );
	if ( gone > 0 ) ++probes.revision;
	return gone;
}
int32_t limen::graph::reflection::nearest( const pod::ReflectionProbes& probes, const pod::Vector3f& position ) {
	int32_t texture = -1;
	float best = std::numeric_limits<float>::max();
	for ( const auto& probe : probes.probes ) {
		const float distance = limen::vector::distanceSquared( position, probe.position );
		if ( distance < best ) { best = distance; texture = probe.texture; }
	}
	return texture;
}
