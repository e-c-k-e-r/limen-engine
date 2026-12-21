#include <uf/engine/gi/static.h>
#include <uf/engine/scene/settings.h>

#if !UF_ENV_DREAMCAST
#include <uf/utils/mesh/mesh.h>
#include <uf/utils/mesh/algorithms.h>
#include <uf/engine/graph/residency.h>
#include <uf/engine/graph/spawn.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/math/matrix.h>
#include <uf/engine/ext.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/math/physics/common.h>
#include <uf/engine/object/behavior.h>
#include <cstring>
#include <climits>
#include <cmath>
#include <algorithm>
#include <chrono>
#include <atomic>
#include <uf/utils/time/time.h>
#include <uf/utils/io/file.h>
#if UF_USE_LZ4
#include <uf/ext/lz4/lz4.h>
#endif
#include <uf/engine/description/description.h>
#include <uf/utils/singletons/pre_main.h>
#include "../ext/light/behavior.h"

const uf::property::Table& uf::gi::Cache::properties() {
	using Self = uf::gi::Cache;
	static const auto table = uf::property::table<Self>( "gi cache", {
		UF_PROPERTY( name, "gi.cache", "static GI cache name; none = its graph's name" ),
	} );
	return table;
}

namespace {
	// path only: read from the graph's layers
	static uf::StaticInitialization giCache( []{ uf::property::bind( { &uf::gi::Cache::properties(), []( uf::Entity& ) -> void* { return nullptr; } } ); } );


	// voxelizes a draw's triangles into `grid` from triangle `at`; `done` is false if the deadline stopped it, `at` is where to go on
	// the box about the eye that is voxelized is set by `engine.scenes.gi.reach`
	struct Clip { bool on = false; pod::Vector3f lo = {}, hi = {}; };
	float reachOf() { return std::max( uf::scene::settings.gi.reach, 0.0f ); }
	// the box for a cell of the eye: the whole cell plus the reach about it
	Clip clipFor( const pod::Vector3i& cell, float reach ) {
		const float step = reach * 0.5f;
		Clip clip; clip.on = true;
		for ( size_t k = 0; k < 3; ++k ) { clip.lo[k] = cell[k] * step - reach; clip.hi[k] = ( cell[k] + 1 ) * step + reach; }
		return clip;
	}

	size_t addDraw( uf::gi::BrickGrid& grid, const uf::Mesh::View& view, const pod::Matrix4f& model, uint32_t material, int32_t lightmap, const Clip& clip, size_t& at, const std::chrono::steady_clock::time_point* deadline, bool& done ) {
		const auto& positions = view["position"]; const auto& indices = view["index"];
		const bool hasNormals = view.has( "normal" ) && view["normal"].valid();
		const bool hasSt = lightmap >= 0 && view.has( "st" ) && view["st"].valid();
		size_t added = 0;
		const size_t triangles = view.index.count / 3;
		done = true;
		for ( size_t t = at; t < triangles; ++t ) {
			if ( deadline && t > at && ( t & 15 ) == 0 && std::chrono::steady_clock::now() > *deadline ) { at = t; done = false; return added; }
			uf::gi::Triangle triangle;
			pod::Vector3f shading = {};
			for ( size_t i = 0; i < 3; ++i ) {
				const size_t index = uf::mesh::fetchIndex( view, indices, t * 3 + i );
				triangle.points[i] = uf::matrix::multiply<float>( model, uf::mesh::fetchVertex( view, positions, index ), 1.0f );
				if ( hasNormals ) shading += uf::mesh::fetchVertex( view, view["normal"], index );
				if ( hasSt ) triangle.st[i] = uf::mesh::fetchVertexAttribute<pod::Vector2f>( view, view["st"], index );
			}
			if ( clip.on ) {
				const pod::Vector3f lo = uf::vector::min( uf::vector::min( triangle.points[0], triangle.points[1] ), triangle.points[2] ), hi = uf::vector::max( uf::vector::max( triangle.points[0], triangle.points[1] ), triangle.points[2] );
				if ( hi.x < clip.lo.x || hi.y < clip.lo.y || hi.z < clip.lo.z || lo.x > clip.hi.x || lo.y > clip.hi.y || lo.z > clip.hi.z ) continue;
			}
			const pod::Vector3f geometric = uf::vector::cross( triangle.points[1] - triangle.points[0], triangle.points[2] - triangle.points[0] );
			if ( uf::vector::dot( geometric, geometric ) < 1.0e-12f ) continue; // a sliver: it is no surface
			shading = uf::matrix::multiply<float>( model, shading, 0.0f );
			triangle.normal = uf::vector::dot( shading, shading ) > 1.0e-8f ? uf::vector::normalize( shading ) : uf::vector::normalize( geometric );
			triangle.material = material;
			triangle.lightmap = hasSt ? lightmap : -1;
			grid.add( triangle );
			++added;
		}
		return added;
	}
}

bool uf::gi::stopsLight( const uf::graph::Resources& resources, int32_t materialID ) {
	if ( materialID < 0 || materialID >= (int32_t) resources.materials.keys.size() ) return true;
	const auto it = resources.materials.map.find( resources.materials.keys[materialID] );
	return it == resources.materials.map.end() || uf::renderer::stopsLight( it->second );
}

size_t uf::gi::meshChanged( uf::Object& root, int32_t meshID, double budgetMs ) {
	if ( !uf::renderer::caps().gi ) return 0;
	if ( !uf::scene::settings.gi.enabled ) return 0;
	const auto* instance = uf::graph::instanceOf( std::as_const( root ) );
	if ( !instance || instance->hold.released ) return 0;
	auto& grid = uf::graph::ofHolder<uf::gi::SceneGrid>( root );
	auto& resources = uf::graph::ofHolder<uf::graph::Resources>( root );
	const uint32_t token = uf::graph::tokenOf( root );
	const float voxelSize = uf::scene::settings.gi.voxel;
	const uint32_t band = uf::scene::settings.gi.band;
	if ( !grid.world ) grid.world = std::make_shared<StaticWorld>();
	auto& world = *grid.world;
	std::lock_guard<std::mutex> lock( world.mutex );
	const auto started = std::chrono::steady_clock::now();
	world.more = false;
	const auto deadline = started + std::chrono::microseconds( int64_t( budgetMs * 1000.0 ) );
	const float reach = reachOf();
	if ( reach > 0.0f && !world.centered ) return 0; // the eye is not known yet: see `follow`
	const Clip clip = reach > 0.0f ? clipFor( world.center, reach ) : Clip{};

	// masks are cached under the file's name, or the seed of a generated world
	const auto& graphModel = uf::graph::modelOf( root );
	auto& cacheName = world.caches[token];
	if ( cacheName.empty() ) {
		uf::gi::Cache cache;
		uf::description::load( uf::graph::layersOf( root ), uf::gi::Cache::properties(), &cache );
		const auto file = uf::graph::fileOf( root );
		cacheName = !cache.name.empty() ? file + "#" + cache.name : file;
	}
	// voxelized where it is: the shaders sample the grid at world positions
	const pod::Matrix4f placed = root.hasComponent<pod::Transform<>>() ? uf::transform::model( root.getComponent<pod::Transform<>>(), true ) : uf::matrix::identity();
	size_t rebuilt = 0;
	for ( size_t index = 0; index < graphModel.nodes.size(); ++index ) {
		const auto& node = graphModel.nodes[index];
		if ( !( 0 <= node.mesh && node.mesh < (int32_t) graphModel.meshes.size() ) ) continue;
		if ( 0 <= meshID && node.mesh != meshID ) continue;
		if ( uf::graph::despawned( root, (int32_t) index ) || uf::graph::gone( root, (int32_t) index ) ) continue;
		if ( !uf::graph::isStaticWorld( root, node ) ) continue;
		if ( world.name.empty() || cacheName < world.name ) world.name = cacheName;

		auto meshIt = resources.meshes.map.find( graphModel.meshes[node.mesh] );
		auto primitivesIt = resources.primitives.map.find( graphModel.meshes[node.mesh] );
		if ( meshIt == resources.meshes.map.end() ) continue;
		auto& mesh = meshIt->second;
		mesh.updateDescriptor();
		const uf::stl::vector<pod::Primitive>* primitives = primitivesIt == resources.primitives.map.end() ? NULL : &primitivesIt->second;
		const pod::Matrix4f model = placed * uf::graph::placeOf( graphModel, (int32_t) index );

		// the draws that are loaded, by the slice they are of
		uf::stl::unordered_map<uint32_t, uf::stl::vector<uint32_t>> draws;
		for ( size_t viewID = 0; viewID < mesh.buffer_views.size(); ++viewID ) {
			const auto& view = mesh.buffer_views[viewID];
			if ( !view.has( "position" ) || !view.has( "index" ) || !view["position"].valid() || !view["index"].valid() || view.index.count < 3 ) continue; // what is not loaded: a graph that streams
			if ( primitives && viewID < primitives->size() && !uf::gi::stopsLight( resources, (*primitives)[viewID].instance.materialID ) ) continue;
			draws[primitives && viewID < primitives->size() ? (*primitives)[viewID].instance.auxID : 0].emplace_back( (uint32_t) viewID );
		}

		// slices are by token, node, slice: two graphs in a scene have nodes of the same number
		const uf::stl::string prefix = FMT_FORMAT( "{}:{}:", token, index );
		for ( auto& [slice, ids] : draws ) {
			const uf::stl::string key = FMT_FORMAT( "{}{}", prefix, slice );
			uint64_t signature = uf::algo::fnv_constants<uint64_t>::basis;
			for ( uint32_t id : ids ) for ( uint32_t word : { id, (uint32_t) mesh.buffer_views[id].index.count, (uint32_t) mesh.buffer_views[id].index.first } ) signature = uf::algo::fnv1a<uint64_t>( word, signature );
			for ( size_t i = 0; i < 16; ++i ) { uint32_t word; std::memcpy( &word, &model[i], sizeof(word) ); signature = uf::algo::fnv1a<uint64_t>( word, signature ); } // its root moved: made again where it is
			if ( clip.on ) for ( uint32_t word : { (uint32_t) world.center.x, (uint32_t) world.center.y, (uint32_t) world.center.z } ) signature = uf::algo::fnv1a<uint64_t>( word, signature ); // another place of the eye is another box
			auto it = world.slices.find( key );
			if ( it != world.slices.end() && it->second.signature == signature ) continue;

			auto& target = world.slices[key];
			if ( target.building != signature ) {
				target.grid = BrickGrid( voxelSize, band );
				target.grid.owner = [slice]( const pod::Vector3f& ) { return (uint32_t) slice; };
				target.triangles = 0;
				target.signature = 0;
				target.building = signature; target.drawAt = 0; target.triangleAt = 0;
			}
			while ( target.drawAt < ids.size() ) {
				const uint32_t id = ids[target.drawAt];
				bool done = true;
				target.triangles += addDraw( target.grid, mesh.buffer_views[id], model, primitives && id < primitives->size() && 0 <= (*primitives)[id].instance.materialID ? (uint32_t) (*primitives)[id].instance.materialID : 0, primitives && id < primitives->size() ? (*primitives)[id].instance.lightmapID : -1, clip, target.triangleAt, budgetMs > 0.0 ? &deadline : NULL, done );
				if ( !done ) break;
				target.triangleAt = 0; ++target.drawAt;
			}
			++rebuilt;
			if ( target.drawAt < ids.size() ) { world.more = true; break; }
			target.signature = signature;
			if ( budgetMs > 0.0 && std::chrono::steady_clock::now() > deadline ) { world.more = true; break; }
		}
		uf::stl::vector<uf::stl::string> gone;
		for ( auto& [key, slice] : world.slices ) {
			if ( !key.starts_with( prefix ) ) continue;
			if ( draws.find( (uint32_t) std::strtoul( key.c_str() + prefix.size(), NULL, 10 ) ) == draws.end() ) gone.emplace_back( key );
		}
		for ( auto& key : gone ) { world.slices.erase( key ); ++rebuilt; }
		if ( world.more ) break;
	}
	if ( rebuilt > 0 ) grid.dirty = true;
	return rebuilt;
}

size_t uf::gi::follow( uf::Object& root, const pod::Vector3f& eye, double budgetMs ) {
	if ( !uf::renderer::caps().gi ) return 0;
	const float reach = reachOf();
	const auto* instance = uf::graph::instanceOf( std::as_const( root ) );
	if ( reach <= 0.0f || !uf::scene::settings.gi.enabled || !instance || instance->hold.released ) return 0;
	auto& grid = uf::graph::ofHolder<uf::gi::SceneGrid>( root );
	{
		if ( !grid.world ) grid.world = std::make_shared<StaticWorld>();
		auto& world = *grid.world;
		std::lock_guard<std::mutex> lock( world.mutex );
		const float step = reach * 0.5f;
		const pod::Vector3i cell = { int32_t( std::floor( eye.x / step ) ), int32_t( std::floor( eye.y / step ) ), int32_t( std::floor( eye.z / step ) ) };
		if ( world.centered && cell.x == world.center.x && cell.y == world.center.y && cell.z == world.center.z && !world.more ) return 0; // the same cell, fully built
		world.center = cell; world.centered = true;
	}
	const auto started = std::chrono::steady_clock::now();
	const size_t rebuilt = uf::gi::meshChanged( root, -1, budgetMs );
	const double ms = std::chrono::duration<double, std::milli>( std::chrono::steady_clock::now() - started ).count();
	if ( ms > 30.0 ) UF_MSG_INFO( "GI static: the grid was made again for the eye in {:.0f} ms ({} slices): the frame waited for it (a larger slice than the budget)", ms, rebuilt );
	return rebuilt;
}
// `engine.scenes.gi.reach` makes the static grid follow the eye, the world ring tells it, else it's saved once
void uf::gi::followEye( uf::Scene& scene ) {
	if ( !uf::renderer::caps().gi || uf::gi::reach() <= 0.0f ) return;
	auto& controller = scene.getController();
	if ( !controller.hasComponent<pod::Transform<>>() ) return;
	const pod::Vector3f eye = uf::transform::flatten( controller.getComponent<pod::Transform<>>() ).position;
	for ( auto entity : scene.getGraph() ) {
		const auto* instance = uf::graph::instanceOf( std::as_const( *entity ) );
		if ( !instance ) continue;
		const auto& model = *instance->model;
		if ( model.nodes.empty() || instance->hold.released ) continue;
		// asked each time: a node's `gi.static` may change
		if ( std::none_of( model.nodes.begin(), model.nodes.end(), [&]( const pod::Node& node ) { return 0 <= node.mesh && uf::graph::isStaticWorld( *entity, node ); } ) ) continue;
		uf::gi::follow( *entity, eye ); // its grid is in world space
	}
}

float uf::gi::reach() { return reachOf(); }

size_t uf::gi::dropSlices( uf::gi::SceneGrid& grid, uint32_t token, int32_t node ) {
	if ( !uf::renderer::caps().gi ) return 0;
	if ( !grid.world || token == 0 ) return 0;
	const uf::stl::string prefix = node < 0 ? FMT_FORMAT( "{}:", token ) : FMT_FORMAT( "{}:{}:", token, node );
	std::lock_guard<std::mutex> lock( grid.world->mutex );
	if ( node < 0 ) grid.world->caches.erase( token );
	size_t dropped = 0;
	for ( auto it = grid.world->slices.begin(); it != grid.world->slices.end(); ) {
		if ( !it->first.starts_with( prefix ) ) { ++it; continue; }
		it = grid.world->slices.erase( it );
		++dropped;
	}
	if ( dropped > 0 ) grid.dirty = true;
	return dropped;
}

bool uf::gi::cascadesOn() {
	if ( !uf::renderer::caps().gi ) return false;
	return uf::scene::settings.gi.enabled && uf::scene::settings.gi.cascades;
}

uint32_t uf::gi::screenFactor() {
	if ( !uf::renderer::caps().gi ) return 1;
	if ( !cascadesOn() || uf::renderer::settings::msaa > 1 ) return 1;
	return std::clamp( uf::scene::settings.gi.screen, 1u, 8u );
}
bool uf::gi::screenOn() {
	if ( !uf::renderer::caps().gi ) return false;
	// the pass replaces the shading shader's gather, which msaa still uses
	return uf::renderer::settings::msaa <= 1 && uf::scene::settings.gi.enabled;
}

uint32_t uf::gi::warmFrames = 0;

namespace {
	std::atomic<uint32_t> lightWordsAsked{ 1 };
	uint64_t lightMaskBytes( uint64_t bricks, uint32_t words ) { return ( uf::gi::GI_LIGHT_MASK_HEADER + bricks * uf::gi::BRICK_VOXELS * ( uint64_t( words ) + 1 ) ) * sizeof(uint32_t); }
}

namespace {
	// the epoch of masks read from the cache, waited for until a frame
	std::atomic<uint32_t> cachedEpoch{ 0 };
	std::atomic<size_t> cachedUntil{ 0 };
	constexpr size_t CACHE_WAIT_FRAMES = 600;
	// a brick's mask key: its cell and its voxels' surface distances
	uint64_t brickKeyOf( const uf::gi::Brick& brick ) {
		uint64_t hash = uf::algo::fnv1a_bytes<uint64_t>( &brick.cell, sizeof(brick.cell) );
		int16_t distances[uf::gi::BRICK_VOXELS];
		for ( uint32_t v = 0; v < uf::gi::BRICK_VOXELS; ++v ) distances[v] = brick.voxels[v].distance;
		hash = uf::algo::fnv1a_bytes<uint64_t>( distances, sizeof(distances), hash );
		return hash ? hash : 1ull;
	}
	// cached masks per graph: each brick's key and block, an epoch word then mask words per voxel
	struct MaskFile { uint32_t words = 0, epoch = 0; uf::stl::vector<uint64_t> keys; uf::stl::vector<uint32_t> blocks; };
	struct MaskHeader { uint32_t magic, version, words, epoch, bricks, pad; };
	constexpr uint32_t MASK_MAGIC = 0x4B53414D;
	uf::stl::string maskPath( const uf::stl::string& name ) { return FMT_FORMAT( "user://cache/gi/masks.{:016x}.lz4", uf::algo::fnv1a<uint64_t>( name ) ); }
	bool readMasks( const uf::stl::string& name, MaskFile& out ) {
	#if UF_USE_LZ4
		if ( name.empty() ) return false;
		const auto path = maskPath( name );
		if ( !uf::io::exists( path ) ) return false;
		uf::stl::vector<uint8_t> bytes;
		if ( !ext::lz4::decompressFromFile( bytes, path ) || bytes.size() < sizeof(MaskHeader) ) return false;
		MaskHeader header; std::memcpy( &header, bytes.data(), sizeof(header) );
		const size_t block = size_t( uf::gi::BRICK_VOXELS ) * ( header.words + 1 );
		if ( header.magic != MASK_MAGIC || header.version != 4 || !header.words || bytes.size() != sizeof(header) + size_t( header.bricks ) * ( sizeof(uint64_t) + block * sizeof(uint32_t) ) ) return false;
		out.words = header.words; out.epoch = header.epoch;
		out.keys.resize( header.bricks ); out.blocks.resize( header.bricks * block );
		std::memcpy( out.keys.data(), bytes.data() + sizeof(header), header.bricks * sizeof(uint64_t) );
		std::memcpy( out.blocks.data(), bytes.data() + sizeof(header) + header.bricks * sizeof(uint64_t), out.blocks.size() * sizeof(uint32_t) );
		return true;
	#else
		return false;
	#endif
	}
	void writeMasks( const uf::stl::string& name, uint32_t words, uint32_t epoch, const uf::stl::vector<uint64_t>& keys, const uf::stl::vector<uint32_t>& masks ) {
	#if UF_USE_LZ4
		const size_t block = size_t( uf::gi::BRICK_VOXELS ) * ( words + 1 );
		MaskHeader header = { MASK_MAGIC, 4, words, epoch, uint32_t( keys.size() ), 0 };
		uf::stl::vector<uint8_t> bytes( sizeof(header) + keys.size() * ( sizeof(uint64_t) + block * sizeof(uint32_t) ) );
		std::memcpy( bytes.data(), &header, sizeof(header) );
		std::memcpy( bytes.data() + sizeof(header), keys.data(), keys.size() * sizeof(uint64_t) );
		std::memcpy( bytes.data() + sizeof(header) + keys.size() * sizeof(uint64_t), masks.data() + uf::gi::GI_LIGHT_MASK_HEADER, keys.size() * block * sizeof(uint32_t) );
		uf::io::mkdir( "user://cache/gi" );
		ext::lz4::compressToFile( maskPath( name ), bytes.data(), bytes.size() );
	#endif
	}
}

void uf::gi::maskTick( uf::gi::SceneGrid& grid, uf::renderer::SceneId scene ) {
#if UF_USE_LZ4
	if ( !uf::renderer::caps().gi ) return;
	if ( grid.maskState != 1 || grid.brickKeys.size() != grid.pass.bricks || grid.lightWords == 0 || !grid.world ) return;
	if ( ++grid.maskTicks < GI_LIGHT_SPREAD * 2 + 60 ) return;
	const uint32_t epoch = currentLightEpoch();
	if ( !epoch ) return;
	grid.maskTicks = GI_LIGHT_SPREAD;
	uf::stl::vector<uint32_t> masks( lightMaskBytes( grid.pass.bricks, grid.lightWords ) / sizeof(uint32_t), 0u );
	if ( !uf::renderer::downloadArray( scene, uf::renderer::SceneArray::GI_LIGHT_MASK, masks.data(), masks.size() * sizeof(uint32_t) ) ) { grid.maskState = 0; return; }
	const uint32_t words = grid.lightWords;
	size_t ready = 0;
	for ( size_t base = GI_LIGHT_MASK_HEADER; base < masks.size(); base += words + 1 ) ready += masks[base] == epoch;
	if ( ready < grid.pass.surface ) {
		if ( ++grid.maskTries >= 3 ) grid.maskState = 0; // never completes: not cached
		return;
	}
	writeMasks( grid.world->name, words, epoch, grid.brickKeys, masks );
	grid.maskState = 2;
	UF_MSG_INFO( "GI static: the masks of the lights were saved to the cache ({} voxels of {} at the surface made, {:.1f} MiB)", ready, grid.pass.surface, double( masks.size() * sizeof(uint32_t) ) / ( 1024.0 * 1024.0 ) );
#endif
}

bool uf::gi::upload( uf::gi::SceneGrid& grid, uf::renderer::SceneId scene ) {
	if ( !uf::renderer::caps().gi ) return false;
	if ( !grid.dirty || !grid.world ) return false;
	grid.dirty = false;
	// the shaders read the slices merged into one grid, a shared brick once
	const auto started = std::chrono::steady_clock::now();
	{
		std::lock_guard<std::mutex> lock( grid.world->mutex );
		auto merged = std::make_shared<BrickGrid>( uf::scene::settings.gi.voxel, uf::scene::settings.gi.band );
		for ( auto& [key, slice] : grid.world->slices ) merged->merge( slice.grid );
		grid.merged = merged;
	}
	const double mergeMs = std::chrono::duration<double, std::milli>( std::chrono::steady_clock::now() - started ).count();
	const auto& merged = *grid.merged;
	const auto& bricks = merged.bricks();
	if ( bricks.empty() ) {
		UF_MSG_INFO( "GI static: no bricks ({} slices): the shaders are told there is no grid", grid.world->slices.size() );
		static const uint32_t nothing[GI_HEADER_WORDS] = {};
		const bool changed = grid.pass.surface != 0 || grid.pass.bricks != 0;
		grid.pass = {};
		grid.lightWords = 0;
		return uf::renderer::uploadArray( scene, uf::renderer::SceneArray::GI_PAGES, (const void*) nothing, sizeof(nothing) ) || changed;
	}

	pod::Vector3i lo = { INT_MAX, INT_MAX, INT_MAX }, hi = { INT_MIN, INT_MIN, INT_MIN };
	for ( const auto& brick : bricks ) for ( size_t k = 0; k < 3; ++k ) { lo[k] = std::min( lo[k], brick.cell[k] ); hi[k] = std::max( hi[k], brick.cell[k] ); }
	const pod::Vector3ui dims = { uint32_t( hi.x - lo.x + 1 ), uint32_t( hi.y - lo.y + 1 ), uint32_t( hi.z - lo.z + 1 ) };
	const uint64_t cells = uint64_t( dims.x ) * dims.y * dims.z;
	const uint64_t voxelBytes = uint64_t( bricks.size() ) * BRICK_VOXELS * sizeof(Voxel);
	const uint64_t radianceBytes = uint64_t( bricks.size() ) * GI_ENTRIES_PER_BRICK * 8;
	const uint64_t limit = uf::renderer::arrayLimit();
	// a cell for every lattice point suits a building, go sparse when huge
	if ( cells > 0x4000000ull || ( cells + GI_HEADER_WORDS + bricks.size() * 3 ) * sizeof(uint32_t) > limit || voxelBytes > limit || radianceBytes > limit ) {
		UF_MSG_ERROR( "GI static: {} bricks in {} x {} x {} cells ({} MiB of voxels) do not fit the buffers (the largest a shader can read is {} MiB): not uploaded", bricks.size(), dims.x, dims.y, dims.z, voxelBytes >> 20, limit >> 20 );
		return false;
	}

	// coarser lattice levels of 2, 4, 8, 16 bricks a cell, radiance for cones too wide for the bricks
	uint32_t latticeOffset[GI_LATTICE_LEVELS] = {}; uint32_t latticeCells[GI_LATTICE_LEVELS] = {}; uint64_t latticeEntries = 0;
	for ( uint32_t k = 0; k < GI_LATTICE_LEVELS; ++k ) {
		const uint64_t n = uint64_t( ( dims.x + ( 1u << ( k + 1 ) ) - 1 ) >> ( k + 1 ) ) * uint64_t( ( dims.y + ( 1u << ( k + 1 ) ) - 1 ) >> ( k + 1 ) ) * uint64_t( ( dims.z + ( 1u << ( k + 1 ) ) - 1 ) >> ( k + 1 ) );
		latticeOffset[k] = uint32_t( latticeEntries ); latticeCells[k] = uint32_t( n ); latticeEntries += n;
	}

	// voxels at the surface bounce light, their radiance is updated every frame
	const int16_t surfaceLimit = int16_t( std::lround( 0.75f * merged.voxelSize() / merged.bandSize() * 32766.0f ) );
	uf::stl::vector<uint32_t> surface;
	uf::stl::vector<Voxel> voxels( bricks.size() * BRICK_VOXELS );
	for ( size_t b = 0; b < bricks.size(); ++b ) {
		std::memcpy( &voxels[b * BRICK_VOXELS], bricks[b].voxels, BRICK_VOXELS * sizeof(Voxel) );
		for ( uint32_t v = 0; v < BRICK_VOXELS; ++v ) {
			const int16_t d = bricks[b].voxels[v].distance;
			if ( d != VOXEL_UNKNOWN && std::abs( d ) <= surfaceLimit ) surface.emplace_back( uint32_t( b * BRICK_VOXELS + v ) );
		}
	}

	uf::gi::warmFrames = 300;
	uf::stl::vector<uint32_t> pages( GI_HEADER_WORDS + cells + bricks.size() * 3, 0xFFFFFFFFu );
	auto bits = []( auto value ) { uint32_t out; static_assert( sizeof(out) == sizeof(value) ); std::memcpy( &out, &value, sizeof(out) ); return out; };
	for ( uint32_t i = 0; i < GI_HEADER_WORDS; ++i ) pages[i] = 0;
	pages[0] = 1;
	pages[1] = bits( lo.x ); pages[2] = bits( lo.y ); pages[3] = bits( lo.z );
	pages[4] = dims.x; pages[5] = dims.y; pages[6] = dims.z;
	pages[7] = bits( merged.voxelSize() ); pages[8] = bits( merged.brickSize() ); pages[9] = bits( merged.bandSize() );
	pages[10] = uint32_t( bricks.size() );
	pages[11] = uint32_t( surface.size() );
	pages[18] = cascadesOn() ? 1u : 0u;
	pages[19] = bits( std::max( uf::scene::settings.gi.spacing, 0.05f ) );
	pages[20] = bits( std::clamp( uf::scene::settings.gi.feedback, 0.0f, 1.0f ) );
	pages[23] = screenOn() ? screenFactor() : 0u;
	pages[24] = bits( std::max( uf::scene::settings.gi.distance, 0.0f ) );
	pages[22] = dynamicOn() ? 1u : 0u;
	pages[21] = std::clamp( uf::scene::settings.gi.spread, 1u, 64u );
	pages[17] = bits( std::clamp( uf::scene::settings.gi.lightmapped, 0.0f, 1.0f ) );
	for ( uint32_t k = 0; k < GI_LATTICE_LEVELS; ++k ) pages[12 + k] = latticeOffset[k];
	pages[16] = uint32_t( GI_HEADER_WORDS + cells );
	for ( size_t b = 0; b < bricks.size(); ++b ) {
		const auto& brick = bricks[b];
		pages[GI_HEADER_WORDS + uint64_t( brick.cell.x - lo.x ) + uint64_t( dims.x ) * ( uint64_t( brick.cell.y - lo.y ) + uint64_t( dims.y ) * uint64_t( brick.cell.z - lo.z ) )] = uint32_t( b );
		pages[GI_HEADER_WORDS + cells + b * 3 + 0] = bits( brick.cell.x ); pages[GI_HEADER_WORDS + cells + b * 3 + 1] = bits( brick.cell.y ); pages[GI_HEADER_WORDS + cells + b * 3 + 2] = bits( brick.cell.z );
	}

	uf::stl::vector<uint64_t> radiance( bricks.size() * GI_ENTRIES_PER_BRICK, 0 ), lattice( latticeEntries, 0 );
	if ( surface.empty() ) surface.emplace_back( 0 );

	bool rebuild = false;
	rebuild = uf::renderer::uploadArray( scene, uf::renderer::SceneArray::GI_PAGES, (const void*) pages.data(), pages.size() * sizeof(uint32_t) ) || rebuild;
	rebuild = uf::renderer::uploadArray( scene, uf::renderer::SceneArray::GI_VOXELS, (const void*) voxels.data(), voxels.size() * sizeof(Voxel) ) || rebuild;
	rebuild = uf::renderer::uploadArray( scene, uf::renderer::SceneArray::GI_RADIANCE, (const void*) radiance.data(), radiance.size() * sizeof(uint64_t) ) || rebuild;
	rebuild = uf::renderer::uploadArray( scene, uf::renderer::SceneArray::GI_LATTICE, (const void*) lattice.data(), lattice.size() * sizeof(uint64_t) ) || rebuild;
	rebuild = uf::renderer::uploadArray( scene, uf::renderer::SceneArray::GI_SURFACE, (const void*) surface.data(), surface.size() * sizeof(uint32_t) ) || rebuild;
	{
		uint32_t words = lightMasksOn() ? lightWordsAsked.load( std::memory_order_relaxed ) : 0u;
		MaskFile cached;
		grid.maskState = 0; grid.maskTries = 0; grid.maskTicks = 0; grid.brickKeys.clear();
		if ( words && reach() <= 0.0f && !grid.world->name.empty() ) {
			grid.brickKeys.resize( bricks.size() );
			for ( size_t b = 0; b < bricks.size(); ++b ) grid.brickKeys[b] = brickKeyOf( bricks[b] );
			if ( readMasks( grid.world->name, cached ) ) words = std::max( words, cached.words );
			grid.maskState = 1; // saved once built
		}
		while ( words > 1 && lightMaskBytes( bricks.size(), words ) > limit ) words >>= 1;
		if ( words == 1 && lightMaskBytes( bricks.size(), words ) > limit ) words = 0;
		grid.lightWords = words;
		uf::stl::vector<uint32_t> masks( words ? lightMaskBytes( bricks.size(), words ) / sizeof(uint32_t) : 4, 0u );
		if ( words && cached.words == words ) {
			uf::stl::unordered_map<uint64_t, uint32_t> where;
			for ( size_t i = 0; i < cached.keys.size(); ++i ) where.emplace( cached.keys[i], uint32_t( i ) );
			const size_t block = size_t( BRICK_VOXELS ) * ( words + 1 );
			size_t found = 0;
			for ( size_t b = 0; b < bricks.size(); ++b ) {
				auto it = where.find( grid.brickKeys[b] );
				if ( it == where.end() ) continue;
				std::memcpy( &masks[GI_LIGHT_MASK_HEADER + b * block], &cached.blocks[size_t( it->second ) * block], block * sizeof(uint32_t) ); ++found;
			}
			if ( found == bricks.size() ) grid.maskState = 2; // all of them: nothing to save
			// masks hold the epoch they were built for, wait for the scene's lights
			if ( found ) { cachedEpoch.store( cached.epoch, std::memory_order_relaxed ); cachedUntil.store( uf::time::frame + CACHE_WAIT_FRAMES, std::memory_order_relaxed ); }
			UF_MSG_INFO( "GI static: {} of {} bricks have their masks of the lights from the cache (made for the lights' epoch {:08X})", found, bricks.size(), cached.epoch );
		}
		masks[0] = words;
		rebuild = uf::renderer::uploadArray( scene, uf::renderer::SceneArray::GI_LIGHT_MASK, (const void*) masks.data(), masks.size() * sizeof(uint32_t) ) || rebuild;
	}
	{
		uf::stl::vector<uint64_t> cascades( cascadesOn() ? GI_CASCADE_ENTRIES : GI_PROXY_ENTRIES, 0 );
		rebuild = uf::renderer::uploadArray( scene, uf::renderer::SceneArray::GI_CASCADES, (const void*) cascades.data(), cascades.size() * sizeof(uint64_t) ) || rebuild;
	}

	uf::gi::SceneGrid::Pass pass;
	pass.surface = pages[11]; pass.bricks = uint32_t( bricks.size() );
	for ( uint32_t k = 0; k < GI_LATTICE_LEVELS; ++k ) pass.lattice[k] = latticeCells[k];
	rebuild = std::memcmp( &pass, &grid.pass, sizeof(pass) ) != 0 || rebuild;
	grid.pass = pass;

	UF_MSG_INFO( "GI static: {} slices, {} bricks, {} known voxels ({} at the surface), a lattice of {} x {} x {} cells, {:.1f} MiB of voxels and {:.1f} MiB of radiance (merged in {:.0f} ms)", grid.world->slices.size(), bricks.size(), merged.known(), pages[11], dims.x, dims.y, dims.z, voxelBytes / 1048576.0, radianceBytes / 1048576.0, mergeMs );
	return rebuild;
}
bool uf::gi::lightMasksOn() {
	if ( !uf::renderer::caps().gi ) return false;
	return uf::scene::settings.gi.enabled && uf::scene::settings.gi.lightmasks;
}
uint32_t uf::gi::lightWordsMax() {
	// 256 is what a tile lists, `lights.max` counts only lights that are on
	return 256u / 32u;
}
uint32_t uf::gi::lightWordsFor( size_t lights ) {
	const uint32_t needed = uint32_t( std::min<size_t>( ( lights + 31u ) / 32u, 256u ) );
	uint32_t words = 1;
	while ( words < needed ) words <<= 1;
	return std::min( words, lightWordsMax() );
}
namespace {
	std::atomic<uint32_t> lightEpochNow{ 0 };
}
void uf::gi::wantLightWords( size_t lights ) { lightWordsAsked.store( lightWordsFor( lights ), std::memory_order_relaxed ); }
uint32_t uf::gi::lightWordsToGrow( uint32_t current, uint64_t bricks, uint32_t wanted, uint64_t limit ) {
	if ( wanted <= current ) return current;
	uint32_t words = wanted;
	while ( words > current && lightMaskBytes( bricks, words ) > limit ) words >>= 1;
	return std::max( words, current );
}
bool uf::gi::growLightMasks( uf::gi::SceneGrid& grid, uf::renderer::SceneId scene ) {
	if ( !uf::renderer::caps().gi ) return false;
	if ( grid.lightWords == 0 || grid.pass.bricks == 0 ) return false;
	const uint32_t words = lightWordsToGrow( grid.lightWords, grid.pass.bricks, lightWordsAsked.load( std::memory_order_relaxed ), uf::renderer::arrayLimit() );
	if ( words == grid.lightWords ) return false;
	uf::stl::vector<uint32_t> masks( lightMaskBytes( grid.pass.bricks, words ) / sizeof(uint32_t), 0u );
	masks[0] = words;
	const bool another = uf::renderer::uploadArray( scene, uf::renderer::SceneArray::GI_LIGHT_MASK, (const void*) masks.data(), masks.size() * sizeof(uint32_t) );
	UF_MSG_INFO( "GI static: the masks of the lights have room for {} lights where they had {} ({:.1f} MiB)", words * 32, grid.lightWords * 32, double( masks.size() * sizeof(uint32_t) ) / ( 1024.0 * 1024.0 ) );
	grid.lightWords = words;
	return another;
}
uint32_t uf::gi::lightEpoch( const pod::Light* lights, size_t count ) {
	uint64_t hash = uf::algo::fnv_constants<uint64_t>::basis;
	const auto feed = [&]( const void* data, size_t size ) { hash = uf::algo::fnv1a_bytes<uint64_t>( data, size, hash ); };
	for ( size_t i = 0; i < count; ++i ) {
		const pod::Light& light = lights[i];
		// a moving light is a candidate for every voxel, end of the buffer is none
		// a sun is placed by its static shadow's direction, not its frustum which follows the eye
		if ( light.type <= ext::LightBehavior::NONE ) continue;
		feed( &i, sizeof(i) ); feed( &light.type, sizeof(light.type) ); feed( &light.direction, sizeof(light.direction) );
		if ( light.type == ext::LightBehavior::DIRECTIONAL ) continue;
		feed( &light.position, sizeof(light.position) ); feed( &light.range, sizeof(light.range) ); feed( &light.cosOuter, sizeof(light.cosOuter) );
	}
	hash ^= hash >> 33; hash *= 0xFF51AFD7ED558CCDull; hash ^= hash >> 33;
	const uint32_t epoch = uint32_t( hash ) ^ uint32_t( hash >> 32 );
	return epoch ? epoch : 1u;
}
uint32_t uf::gi::LightEpochGuard::update( uint32_t raw ) {
	if ( raw != epoch ) {
		const bool first = epoch == 0;
		epoch = raw;
		changes = first ? 0 : ( since < 60 ? changes + 1 : 1 );
		since = 0;
	} else if ( since < 0xFFFFu ) ++since;
	if ( since >= 120 ) changes = 0;
	return changes >= 3 ? 0u : raw;
}
void uf::gi::setLightEpoch( uint32_t epoch ) { lightEpochNow.store( epoch, std::memory_order_relaxed ); }
uint32_t uf::gi::currentLightEpoch() {
	static LightEpochGuard guard;
	static size_t guardFrame = size_t( -1 );
	static uint32_t guarded = 0;
	if ( guardFrame != uf::time::frame ) { guardFrame = uf::time::frame; guarded = guard.update( lightEpochNow.load( std::memory_order_relaxed ) ); }
	// cached masks are waited for a few seconds instead of overwritten
	const uint32_t cached = cachedEpoch.load( std::memory_order_relaxed );
	if ( cached ) {
		if ( guarded == cached || uf::time::frame >= cachedUntil.load( std::memory_order_relaxed ) ) cachedEpoch.store( 0, std::memory_order_relaxed );
		else return 0;
	}
	return guarded;
}
bool uf::gi::dynamicActive = false;
uint32_t uf::gi::dynamicTriangles = 0;

bool uf::gi::DynamicStill::update( bool changed, const pod::Vector3f& eye, float voxelSize, bool warm ) {
	const float step = std::max( voxelSize, 1.0e-3f ) * 16.0f;
	const pod::Vector3i now = { int32_t( std::floor( eye.x / step ) ), int32_t( std::floor( eye.y / step ) ), int32_t( std::floor( eye.z / step ) ) };
	if ( changed || warm || !valid || now.x != cell.x || now.y != cell.y || now.z != cell.z ) frames = 0;
	else if ( frames < STILL_FRAMES ) ++frames;
	cell = now; valid = true;
	return frames >= STILL_FRAMES;
}

namespace {
	std::atomic<uint64_t> drawnVersion{ 1 }, litVersion{ 1 };
	uint64_t stillSeen = 0;
	uf::gi::DynamicStill still;
	size_t stillFrame = size_t( -1 );
	bool stillNow = false;
	uint64_t idleDrawnSeen = 0, idleLitSeen = 0, idleInputs = 0;
	uf::gi::FieldIdle idle;
	size_t idleFrame = size_t( -1 );
	bool idleNow = false;
	uint64_t mix( uint64_t hash ) { hash ^= hash >> 33; hash *= 0xFF51AFD7ED558CCDull; hash ^= hash >> 33; hash *= 0xC4CEB9FE1A85EC53ull; hash ^= hash >> 33; return hash; }
}
void uf::gi::dynamicTouched() { drawnVersion.fetch_add( 1, std::memory_order_relaxed ); }
uint64_t uf::gi::dynamicVersion() { return drawnVersion.load( std::memory_order_relaxed ); }
void uf::gi::fieldTouched() { litVersion.fetch_add( 1, std::memory_order_relaxed ); }
bool uf::gi::dynamicFrozen( const pod::Vector3f& eye, bool warm ) {
	if ( !uf::renderer::caps().gi ) return false;
	if ( !dynamicOn() || !dynamicActive || !uf::scene::settings.gi.freeze ) { still.frames = 0; return false; }
	if ( stillFrame == uf::time::frame ) return stillNow;
	stillFrame = uf::time::frame;
	const uint64_t version = drawnVersion.load( std::memory_order_relaxed );
	stillNow = still.update( version != stillSeen, eye, uf::scene::settings.gi.voxel, warm );
	stillSeen = version;
	return stillNow;
}

bool uf::gi::FieldIdle::update( bool changed, bool warm, uint32_t needed ) {
	if ( changed || warm || needed == 0 ) { frames = 0; return false; }
	if ( frames < needed ) ++frames;
	return frames >= needed;
}
uint64_t uf::gi::lightsHash( const pod::Light* lights, size_t count ) {
	uint64_t sum = 0;
	for ( size_t i = 0; i < count; ++i ) {
		pod::Light light = lights[i];
		const bool shadowed = 0 <= light.indexMap;
		// the map's index follows the eye's order, so only whether it has one is a light's
		light.indexMap = shadowed ? 1 : -1;
		light.view = {}; light.projection = {};
		sum += mix( uf::algo::fnv1a_bytes<uint64_t>( &light, sizeof(light) ) );
	}
	return sum ^ mix( count );
}
uint64_t uf::gi::proxiesHash( const pod::Vector4f* center, const pod::Vector4f* extent, const pod::Vector4f* rotation, const pod::Vector4f* albedo, uint32_t count ) {
	uint64_t sum = 0;
	for ( uint32_t i = 0; i < count; ++i ) {
		uint64_t hash = uf::algo::fnv1a_bytes<uint64_t>( &center[i], sizeof(center[i]) );
		for ( const pod::Vector4f* more : { &extent[i], &rotation[i], &albedo[i] } ) hash = uf::algo::fnv1a_bytes<uint64_t>( more, sizeof(*more), hash );
		sum += mix( hash );
	}
	return sum ^ mix( count );
}
bool uf::gi::fieldIdle( uint64_t inputs, bool warm ) {
	if ( !uf::renderer::caps().gi ) return false;
	const uint32_t needed = uf::scene::settings.gi.idle;
	if ( !uf::scene::settings.gi.enabled || needed == 0 ) { idle.frames = 0; return false; }
	if ( idleFrame == uf::time::frame ) return idleNow;
	idleFrame = uf::time::frame;
	const uint64_t drawn = drawnVersion.load( std::memory_order_relaxed ), lit = litVersion.load( std::memory_order_relaxed );
	idleNow = idle.update( drawn != idleDrawnSeen || lit != idleLitSeen || inputs != idleInputs, warm, needed );
	idleDrawnSeen = drawn; idleLitSeen = lit; idleInputs = inputs;
	return idleNow;
}

bool uf::gi::dynamicOn() {
	return uf::scene::settings.gi.enabled && uf::scene::settings.gi.dynamic;
}

bool uf::gi::dynamics( uf::renderer::SceneId scene, const uf::stl::vector<uint32_t>& instances, const uf::stl::vector<uint32_t>& triangles ) {
	if ( !uf::renderer::caps().gi ) return false;
	bool rebuild = false;
	if ( !dynamicOn() ) return false;
	uf::stl::vector<uint32_t> list( 4, 0 );
	uint32_t total = 0, count = 0;
	for ( size_t i = 0; i < instances.size() && count < GI_DYNAMIC_INSTANCES; ++i ) {
		if ( GI_DYNAMIC_TRIANGLES < total + triangles[i] ) continue; // what does not fit is not voxelized
		list.emplace_back( instances[i] ); list.emplace_back( total );
		total += triangles[i]; ++count;
	}
	list[0] = count; list[1] = total;
	if ( ( 0 < count ) != dynamicActive ) UF_MSG_DEBUG( "gi: what moves: {} instances, {} triangles", count, total );
	rebuild = ( 0 < count ) != dynamicActive || rebuild;
	rebuild = total != dynamicTriangles || rebuild;
	if ( total != dynamicTriangles ) warmFrames = std::max<uint32_t>( warmFrames, 120 );
	dynamicActive = 0 < count;
	dynamicTriangles = total;
	rebuild = uf::renderer::uploadArray( scene, uf::renderer::SceneArray::GI_DYN_DRAWS, (const void*) list.data(), list.size() * sizeof(uint32_t) ) || rebuild;
	static uf::stl::vector<uint32_t> field;
	if ( uf::renderer::arrayBytes( scene, uf::renderer::SceneArray::GI_DYNAMIC ) < GI_DYNAMIC_FIELD_WORDS * sizeof(uint32_t) ) {
		field.assign( GI_DYNAMIC_FIELD_WORDS, 0u );
		std::fill( field.begin(), field.begin() + GI_DYNAMIC_VOXELS, 0xFFFFFFFFu );
		rebuild = uf::renderer::uploadArray( scene, uf::renderer::SceneArray::GI_DYNAMIC, (const void*) field.data(), field.size() * sizeof(uint32_t) ) || rebuild;
		field.assign( GI_DYNAMIC_RADIANCE * 2u, 0u );
		rebuild = uf::renderer::uploadArray( scene, uf::renderer::SceneArray::GI_DYN_RADIANCE, (const void*) field.data(), field.size() * sizeof(uint32_t) ) || rebuild;
		field.clear(); field.shrink_to_fit();
	}
	return rebuild;
}

uint32_t uf::gi::gatherProxies( pod::Vector4f* center, pod::Vector4f* extent, pod::Vector4f* rotation, pod::Vector4f* albedo, uint32_t maxCount, const pod::Vector3f& eye ) {
	struct Proxy { pod::Vector4f center, extent, rotation, albedo; float distance; };
	STATIC_THREAD_LOCAL(uf::stl::vector<Proxy>, list);
	if ( !uf::scene::settings.gi.debug.proxies ) return 0;
	const auto& world = uf::physics::getWorld();
	for ( const pod::PhysicsBody* body : world.bodies ) {
		if ( !body || !body->entityTransform ) continue;
		// movers: simulated or driven bodies, not the world, triggers or the player
		const auto category = body->collider.category;
		if ( ( category & ( pod::Collider::CATEGORY_STATIC | pod::Collider::CATEGORY_TRIGGER | pod::Collider::CATEGORY_PLAYER ) ) && !( category & pod::Collider::CATEGORY_RAGDOLL ) ) continue;
		if ( body->inverseMass <= 0.0f && !body->activity.kinematic ) continue;
		pod::Transform<> t = { .position = body->offsetPosition, .orientation = body->offsetOrientation, .scale = { 1, 1, 1 }, .reference = body->entityTransform };
		t = uf::transform::flatten( t );
		Proxy p;
		switch ( body->collider.type ) {
			case pod::ShapeType::SPHERE: {
				const float r = impl::scaledRadius( body->collider.sphere.radius, t.scale );
				p.center = { t.position.x, t.position.y, t.position.z, 1.0f };
				p.extent = { r, r, r, r };
				p.rotation = { t.orientation.x, t.orientation.y, t.orientation.z, t.orientation.w };
			} break;
			case pod::ShapeType::CAPSULE: {
				const auto& capsule = body->collider.capsule;
				const pod::Vector3f up = uf::quaternion::rotate( t.orientation, capsule.up * t.scale );
				const float half = std::sqrt( uf::vector::magnitude( up ) ), radius = impl::scaledRadius( capsule.radius, t.scale );
				if ( half < 1.0e-5f ) continue;
				const pod::Vector3f axis = up / half;
				// the shortest turn from y to the axis: the quaternion (cross( y, axis ), 1 + dot( y, axis ))
				pod::Quaternion<> q = { axis.z, 0.0f, -axis.x, 1.0f + axis.y };
				const float n = std::sqrt( q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w );
				if ( n < 1.0e-5f ) q = { 1.0f, 0.0f, 0.0f, 0.0f }; else q = { q.x / n, q.y / n, q.z / n, q.w / n };
				p.center = { t.position.x, t.position.y, t.position.z, 3.0f };
				p.extent = { radius, half, radius, half + radius };
				p.rotation = { q.x, q.y, q.z, q.w };
			} break;
			case pod::ShapeType::OBB: {
				const auto obb = impl::worldObb( body->collider.obb, t );
				const pod::Vector3f c = obb.center;
				p.center = { c.x, c.y, c.z, 2.0f };
				p.extent = { obb.extent.x, obb.extent.y, obb.extent.z, std::sqrt( uf::vector::magnitude( obb.extent ) ) };
				p.rotation = { t.orientation.x, t.orientation.y, t.orientation.z, t.orientation.w };
			} break;
			default: {
				const pod::Vector3f c = ( body->bounds.min + body->bounds.max ) * 0.5f, e = ( body->bounds.max - body->bounds.min ) * 0.5f;
				p.center = { c.x, c.y, c.z, 2.0f };
				p.extent = { e.x, e.y, e.z, std::sqrt( uf::vector::magnitude( e ) ) };
				p.rotation = { 0.0f, 0.0f, 0.0f, 1.0f };
			} break;
		}
		p.albedo = { 0.5f, 0.5f, 0.5f, 1.0f };
		if ( body->object && body->object->hasComponent<uf::ObjectBehavior::Metadata>() ) {
			const auto& declared = body->object->getComponent<uf::ObjectBehavior::Metadata>().gi.albedo; // unset channels stay grey
			for ( size_t i = 0; i < 3; ++i ) if ( !uf::property::isUnset( declared[i] ) ) p.albedo[i] = declared[i];
		}
		const pod::Vector3f d = { p.center.x - eye.x, p.center.y - eye.y, p.center.z - eye.z };
		p.distance = d.x * d.x + d.y * d.y + d.z * d.z;
		list.emplace_back( p );
	}
	std::stable_sort( list.begin(), list.end(), []( const Proxy& a, const Proxy& b ) { return a.distance < b.distance; } );
	const uint32_t count = (uint32_t) std::min<size_t>( list.size(), maxCount );
	for ( uint32_t i = 0; i < count; ++i ) { center[i] = list[i].center; extent[i] = list[i].extent; rotation[i] = list[i].rotation; albedo[i] = list[i].albedo; }
	return count;
}
#endif
