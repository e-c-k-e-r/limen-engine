#include "behavior.h"
#include <limen/engine/description/description.h>
#include "./chunk/behavior.h"

#include <limen/utils/hook/hook.h>
#include <limen/utils/time/time.h>
#include <limen/utils/serialize/serializer.h>
#include <limen/utils/userdata/userdata.h>
#include <limen/utils/window/payloads.h>
#include <limen/ext/openvr/openvr.h>
#include <limen/spec/controller/controller.h>
#include <limen/utils/io/inputs.h>
#include <limen/utils/singletons/pre_main.h>
#include <limen/engine/property/entity.h>

#include <sstream>


LIMEN_BEHAVIOR_REGISTER_CPP(limen::RegionBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::RegionBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

namespace {
	limen::region::Viewpoint viewpointOf( limen::Object& self ) {
		auto& controller = limen::scene::current().getController();
		limen::region::Viewpoint viewpoint;
		viewpoint.position = limen::transform::flatten( controller.getComponent<pod::Transform<>>() ).position - limen::transform::flatten( this->getComponent<pod::Transform<>>() ).position;
		return viewpoint;
	}
	limen::region::Grid gridOf( const limen::RegionBehavior::State& metadata ) {
		limen::region::Grid grid;
		grid.size = { (float) metadata.settings.chunkSize.x, (float) metadata.settings.chunkSize.y, (float) metadata.settings.chunkSize.z };
		return grid;
	}

	// a chunk is a child entity of the region, reported loaded at once
	struct ChunkProvider : limen::region::Provider {
		limen::Object& self;
		limen::RegionBehavior::State& metadata;
		ChunkProvider( limen::Object& self, limen::RegionBehavior::State& metadata ) : self( self ), metadata( metadata ) {}

		void load( limen::region::Id id ) override {
			if ( metadata.chunks.count( id ) > 0 ) { metadata.streamer.loaded( id ); return; }
			const auto grid = gridOf( metadata );
			const pod::Vector3i index = grid.cell( metadata.map.at( id ).key );

			auto& child = this->loadChild("/region-chunk.json", false);
			auto& chunkTransform = child.getComponent<pod::Transform<>>();

			child.getComponent<limen::RegionChunkBehavior::State>().index = index;
			chunkTransform.position = index * metadata.settings.chunkSize;
			child.initialize();
			metadata.chunks[id] = child.uid();
			metadata.streamer.loaded( id );

			LIMEN_MSG_DEBUG_IN(Scene, "Generated chunk: {} ({})", limen::vector::toString( index ), child.uid());
		}
		void unload( limen::region::Id id ) override {
			auto found = metadata.chunks.find( id );
			if ( found != metadata.chunks.end() ) {
				const auto uid = found->second;
				metadata.chunks.erase( found );
				auto* child = limen::Entity::find( uid ); // already gone: only the entry was left
				if ( child ) child->queueDeletion();
				LIMEN_MSG_DEBUG_IN(Scene, "Degenerated chunk: {} ({})", limen::vector::toString( grid( id ) ), uid);
			}
			metadata.streamer.unloaded( id );
		}
		pod::Vector3i grid( limen::region::Id id ) const { return gridOf( metadata ).cell( metadata.map.at( id ).key ); }
	};

	// one look: loads wanted cells, releases unwanted chunks
	// a chunk whose entity was freed elsewhere is forgotten and recreated when wanted
	void update( limen::Object& self ) {
		auto& metadata = this->getComponent<limen::RegionBehavior::State>();

		limen::stl::vector<limen::region::Id> lost;
		for ( auto& pair : metadata.chunks ) if ( !limen::Entity::find( pair.second ) ) lost.emplace_back( pair.first );
		for ( auto id : lost ) { metadata.chunks.erase( id ); metadata.streamer.forget( id ); }

		const auto grid = gridOf( metadata );
		const auto viewpoint = viewpointOf( self );
		const pod::Vector3f reach = { (float) metadata.settings.chunkRange.x * metadata.settings.chunkSize.x, (float) metadata.settings.chunkRange.y * metadata.settings.chunkSize.y, (float) metadata.settings.chunkRange.z * metadata.settings.chunkSize.z };
		metadata.streamer.settings.load = 1.0f;
		metadata.streamer.settings.keep = std::max( metadata.settings.keep, 1.0f );
		metadata.streamer.settings.maxLoads = metadata.settings.budget;

		limen::stl::vector<limen::region::Score> scores;
		limen::region::scoreGrid( metadata.map, grid, { viewpoint }, reach, metadata.streamer.settings.keep, scores );
		ChunkProvider provider( self, metadata );
		auto plan = metadata.streamer.update( scores, provider );

		metadata.last.pending = plan.more;
		metadata.last.controllerCell = grid.cellOf( viewpoint.position );
		metadata.last.checkTime = limen::time::current + ( plan.more ? 0.0f : metadata.settings.cooldown );
	}
	void unloadAll( limen::Object& self, limen::RegionBehavior::State& metadata ) {
		ChunkProvider provider( self, metadata );
		limen::stl::vector<limen::region::Id> ids; // unload erases from the map
		for ( auto& pair : metadata.chunks ) ids.emplace_back( pair.first );
		for ( auto id : ids ) provider.unload( id );
		metadata.chunks.clear();
	}
}

void limen::RegionBehavior::initialize( limen::Object& self ) {
	auto& metadata = this->getComponent<limen::RegionBehavior::State>();

	limen::description::load( self, metadata );


	this->addHook( "region:GenerateChunks.%UID%", [&](){
		::update( self );
	});
	this->addHook( "region:DegenerateChunks.%UID%", [&](){
		::update( self );
	});
	this->addHook( "region:Update.%UID%", [&](){
		::update( self );
	});

	this->addHook( "controller:Ready", [&](pod::payloads::Entity&){
		metadata.ready = true;
		LIMEN_MSG_DEBUG_IN(Scene, "READY");
		this->queueHook( "region:GenerateChunks.%UID%" );
	});
}
void limen::RegionBehavior::tick( limen::Object& self ) {
	auto& metadata = this->getComponent<limen::RegionBehavior::State>();
	
	if ( !metadata.ready ) return;
	if ( metadata.last.checkTime >= 0 && metadata.last.checkTime >= limen::time::current ) return;

	// controller moved cells, look again
	const auto cell = gridOf( metadata ).cellOf( viewpointOf( self ).position );
	if ( cell != metadata.last.controllerCell || metadata.last.pending || metadata.streamer.active().empty() ) ::update( self );
}
void limen::RegionBehavior::render( limen::Object& self ){}
void limen::RegionBehavior::destroy( limen::Object& self ){
	::unloadAll( self, this->getComponent<limen::RegionBehavior::State>() );
}
const limen::property::Table& limen::RegionBehavior::State::properties() {
	using Self = limen::RegionBehavior::State;
	static const auto table = limen::property::table<Self>( "region", {
		LIMEN_PROPERTY( settings.chunkRange, "region.range", "chunks around the controller, each way" ),
		LIMEN_PROPERTY( settings.chunkSize, "region.size", "chunk size, metres" ).effects( GRID ),
		LIMEN_PROPERTY( settings.cooldown, "region.cooldown", "seconds between checks" ).min( 0 ),
		LIMEN_PROPERTY( settings.keep, "region.keep", "keep distance, times the load range" ),
		LIMEN_PROPERTY( settings.budget, "region.budget", "chunks made per check; 0 = all" ),
	} );
	return table;
}
namespace {
	// a grid change rebuilds its chunks; any change looks again
	void changed( limen::Entity& self, const limen::property::Property& property ) {
		auto& metadata = self.getComponent<limen::RegionBehavior::State>();
		if ( property.changes & limen::RegionBehavior::GRID ) {
			::unloadAll( self, metadata );
			metadata.map = limen::region::Map();
			metadata.streamer = limen::region::Streamer();
		}
		metadata.last.pending = true;
		metadata.last.checkTime = 0.0f;
	}
	static limen::StaticInitialization regionProperties( []{ limen::property::bind<limen::RegionBehavior::State>( ::changed ); } );
}
#undef this
