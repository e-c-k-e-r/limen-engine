#include "behavior.h"
#include <uf/engine/description/description.h>
#include "./chunk/behavior.h"

#include <uf/utils/hook/hook.h>
#include <uf/utils/time/time.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/utils/userdata/userdata.h>
#include <uf/utils/window/payloads.h>
#include <uf/ext/openvr/openvr.h>
#include <uf/spec/controller/controller.h>
#include <uf/utils/io/inputs.h>
#include <uf/utils/singletons/pre_main.h>
#include <uf/engine/property/entity.h>

#include <sstream>


UF_BEHAVIOR_REGISTER_CPP(ext::RegionBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::RegionBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

namespace {
	uf::region::Viewpoint viewpointOf( uf::Object& self ) {
		auto& controller = uf::scene::getCurrentScene().getController();
		uf::region::Viewpoint viewpoint;
		viewpoint.position = uf::transform::flatten( controller.getComponent<pod::Transform<>>() ).position - uf::transform::flatten( this->getComponent<pod::Transform<>>() ).position;
		return viewpoint;
	}
	uf::region::Grid gridOf( const ext::RegionBehavior::Metadata& metadata ) {
		uf::region::Grid grid;
		grid.size = { (float) metadata.settings.chunkSize.x, (float) metadata.settings.chunkSize.y, (float) metadata.settings.chunkSize.z };
		return grid;
	}

	// What a chunk is made of: an entity that is a child of the region, which says it is there at once
	struct ChunkProvider : uf::region::Provider {
		uf::Object& self;
		ext::RegionBehavior::Metadata& metadata;
		ChunkProvider( uf::Object& self, ext::RegionBehavior::Metadata& metadata ) : self( self ), metadata( metadata ) {}

		void load( uf::region::Id id ) override {
			if ( metadata.chunks.count( id ) > 0 ) { metadata.streamer.loaded( id ); return; }
			const auto grid = gridOf( metadata );
			const pod::Vector3i index = grid.cell( metadata.map.at( id ).key );

			auto& child = this->loadChild("/region-chunk.json", false);
			auto& chunkTransform = child.getComponent<pod::Transform<>>();

			child.getComponent<ext::RegionChunkBehavior::Metadata>().index = index;
			chunkTransform.position = index * metadata.settings.chunkSize;
			child.initialize();
			metadata.chunks[id] = child.getUid();
			metadata.streamer.loaded( id );

			UF_MSG_DEBUG_IN(Scene, "Generated chunk: {} ({})", uf::vector::toString( index ), child.getUid());
		}
		void unload( uf::region::Id id ) override {
			auto found = metadata.chunks.find( id );
			if ( found != metadata.chunks.end() ) {
				const auto uid = found->second;
				metadata.chunks.erase( found );
				auto* child = uf::Entity::find( uid ); // already gone: only the entry was left
				if ( child ) child->queueDeletion();
				UF_MSG_DEBUG_IN(Scene, "Degenerated chunk: {} ({})", uf::vector::toString( grid( id ) ), uid);
			}
			metadata.streamer.unloaded( id );
		}
		pod::Vector3i grid( uf::region::Id id ) const { return gridOf( metadata ).cell( metadata.map.at( id ).key ); }
	};

	// one look: wanted cells are loaded, chunks that are there and not wanted let go
	// a chunk freed without the region (its entity is gone) is forgotten and remade when wanted
	void update( uf::Object& self ) {
		auto& metadata = this->getComponent<ext::RegionBehavior::Metadata>();

		uf::stl::vector<uf::region::Id> lost;
		for ( auto& pair : metadata.chunks ) if ( !uf::Entity::find( pair.second ) ) lost.emplace_back( pair.first );
		for ( auto id : lost ) { metadata.chunks.erase( id ); metadata.streamer.forget( id ); }

		const auto grid = gridOf( metadata );
		const auto viewpoint = viewpointOf( self );
		const pod::Vector3f reach = { (float) metadata.settings.chunkRange.x * metadata.settings.chunkSize.x, (float) metadata.settings.chunkRange.y * metadata.settings.chunkSize.y, (float) metadata.settings.chunkRange.z * metadata.settings.chunkSize.z };
		metadata.streamer.settings.load = 1.0f;
		metadata.streamer.settings.keep = std::max( metadata.settings.keep, 1.0f );
		metadata.streamer.settings.maxLoads = metadata.settings.budget;

		uf::stl::vector<uf::region::Score> scores;
		uf::region::scoreGrid( metadata.map, grid, { viewpoint }, reach, metadata.streamer.settings.keep, scores );
		ChunkProvider provider( self, metadata );
		auto plan = metadata.streamer.update( scores, provider );

		metadata.last.pending = plan.more;
		metadata.last.controllerCell = grid.cellOf( viewpoint.position );
		metadata.last.checkTime = uf::time::current + ( plan.more ? 0.0f : metadata.settings.cooldown );
	}
	// every chunk let go
	void unloadAll( uf::Object& self, ext::RegionBehavior::Metadata& metadata ) {
		ChunkProvider provider( self, metadata );
		uf::stl::vector<uf::region::Id> ids; // unload erases from the map
		for ( auto& pair : metadata.chunks ) ids.emplace_back( pair.first );
		for ( auto id : ids ) provider.unload( id );
		metadata.chunks.clear();
	}
}

void ext::RegionBehavior::initialize( uf::Object& self ) {
	auto& metadata = this->getComponent<ext::RegionBehavior::Metadata>();

	uf::description::load( self, metadata );


	this->addHook( "region:GenerateChunks.%UID%", [&](){
		::update( self );
	});
	this->addHook( "region:DegenerateChunks.%UID%", [&](){
		::update( self );
	});
	this->addHook( "region:Update.%UID%", [&](){
		::update( self );
	});

	this->addHook( "controller:Ready", [&](ext::json::Value& payload){
		metadata.ready = true;
		UF_MSG_DEBUG_IN(Scene, "READY");
		this->queueHook( "region:GenerateChunks.%UID%" );
	});
}
void ext::RegionBehavior::tick( uf::Object& self ) {
	auto& metadata = this->getComponent<ext::RegionBehavior::Metadata>();
	
	if ( !metadata.ready ) return;
	if ( metadata.last.checkTime >= 0 && metadata.last.checkTime >= uf::time::current ) return;

	// controller moved cells, look again
	const auto cell = gridOf( metadata ).cellOf( viewpointOf( self ).position );
	if ( cell != metadata.last.controllerCell || metadata.last.pending || metadata.streamer.active().empty() ) ::update( self );
}
void ext::RegionBehavior::render( uf::Object& self ){}
void ext::RegionBehavior::destroy( uf::Object& self ){
	::unloadAll( self, this->getComponent<ext::RegionBehavior::Metadata>() );
}
const uf::property::Table& ext::RegionBehavior::Metadata::properties() {
	using Self = ext::RegionBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "region", {
		UF_PROPERTY( settings.chunkRange, "region.range", "chunks around the controller, each way" ),
		UF_PROPERTY( settings.chunkSize, "region.size", "chunk size, metres" ).effects( GRID ),
		UF_PROPERTY( settings.cooldown, "region.cooldown", "seconds between checks" ).min( 0 ),
		UF_PROPERTY( settings.keep, "region.keep", "keep distance, times the load range" ),
		UF_PROPERTY( settings.budget, "region.budget", "chunks made per check; 0 = all" ),
	} );
	return table;
}
namespace {
	// what a change of one of its properties makes again: its chunks on another grid, and a look
	void changed( uf::Entity& self, const uf::property::Property& property ) {
		auto& metadata = self.getComponent<ext::RegionBehavior::Metadata>();
		if ( property.changes & ext::RegionBehavior::GRID ) {
			::unloadAll( self, metadata );
			metadata.map = uf::region::Map();
			metadata.streamer = uf::region::Streamer();
		}
		metadata.last.pending = true;
		metadata.last.checkTime = 0.0f;
	}
	static uf::StaticInitialization regionProperties( []{ uf::property::bind<ext::RegionBehavior::Metadata>( ::changed ); } );
}
#undef this
