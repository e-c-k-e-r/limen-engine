// ambient light where an object stands, as common/ambient.slangh reads it
#include <uf/engine/graph/graph.h>
#include <uf/engine/asset/asset.h>
#include <uf/utils/math/quant.h>
#include <uf/utils/mesh/mesh.h>
#include <uf/utils/mesh/algorithms.h>

void uf::graph::setAmbient( pod::Instance::Object& object, const pod::Vector3f cube[6] ) {
#if UF_ENV_DREAMCAST
	for ( size_t i = 0; i < 6; ++i ) object.ambient[i] = uf::quant::encodeRGBE( cube[i] );
#else
	for ( size_t i = 0; i < 6; ++i ) object.ambient[i] = { cube[i].x, cube[i].y, cube[i].z, 1.0f };
#endif
}
bool uf::graph::ambientOf( const pod::Instance::Object& object, pod::Vector3f cube[6] ) {
#if UF_ENV_DREAMCAST
	bool any = false;
	for ( size_t i = 0; i < 6; ++i ) { cube[i] = uf::quant::decodeRGBE( object.ambient[i] ); any = any || object.ambient[i] != 0; }
	return any;
#else
	if ( object.ambient[0].w == 0.0f ) return false;
	for ( size_t i = 0; i < 6; ++i ) cube[i] = { object.ambient[i].x, object.ambient[i].y, object.ambient[i].z };
	return true;
#endif
}

namespace uf {
	namespace graph {
		namespace ambient {
			uint64_t keyOf( int64_t x, int64_t y, int64_t z ) {
				return ( (uint64_t) ( x + 1048576 ) & 0x1FFFFF ) | ( ( (uint64_t) ( y + 1048576 ) & 0x1FFFFF ) << 21 ) | ( ( (uint64_t) ( z + 1048576 ) & 0x1FFFFF ) << 42 );
			}
			int64_t cellOf( const pod::AmbientProbes& probes, float v ) {
				return (int64_t) std::floor( v / probes.cell );
			}
			uint64_t key( const pod::AmbientProbes& probes, const pod::Vector3f& position ) {
				return keyOf( cellOf( probes, position.x ), cellOf( probes, position.y ), cellOf( probes, position.z ) );
			}
			void add( pod::AmbientProbes& probes, const pod::Vector3f& position, const pod::Vector3f* cube, uint32_t owner ) {
				const uint32_t index = (uint32_t) probes.probes.size();
				probes.owners.resize( index, 0 );
				probes.owners.push_back( owner );
				auto& probe = probes.probes.emplace_back();
				probe.position = position;
				for ( size_t i = 0; i < 6; ++i ) probe.cube[i] = cube[i];
				probes.grid[key( probes, position )].push_back( index );
			}
			bool empty( const pod::AmbientProbes& probes ) { return probes.probes.empty(); }
			void clear( pod::AmbientProbes& probes ) {
				probes.probes.clear();
				probes.owners.clear();
				probes.grid.clear();
			}
			uint32_t ownerOf( const pod::AmbientProbes& probes, size_t index ) {
				return index < probes.owners.size() ? probes.owners[index] : 0;
			}
			size_t count( const pod::AmbientProbes& probes, uint32_t owner ) {
				size_t n = 0;
				for ( size_t i = 0; i < probes.probes.size(); ++i ) n += ownerOf( probes, i ) == owner;
				return n;
			}
			// returns how many were removed; later probes move so the grid is rebuilt
			size_t remove( pod::AmbientProbes& probes, uint32_t owner ) {
				if ( owner == 0 ) return 0;
				const size_t gone = count( probes, owner );
				if ( gone == 0 ) return 0;
				uf::stl::vector<pod::AmbientProbes::Probe> remaining;
				uf::stl::vector<uint32_t> remainingOwners;
				remaining.reserve( probes.probes.size() - gone );
				remainingOwners.reserve( probes.probes.size() - gone );
				for ( size_t i = 0; i < probes.probes.size(); ++i ) {
					if ( ownerOf( probes, i ) == owner ) continue;
					remaining.emplace_back( probes.probes[i] );
					remainingOwners.emplace_back( ownerOf( probes, i ) );
				}
				probes.probes = std::move( remaining );
				probes.owners = std::move( remainingOwners );
				probes.grid.clear();
				for ( uint32_t i = 0; i < (uint32_t) probes.probes.size(); ++i ) probes.grid[key( probes, probes.probes[i].position )].push_back( i );
				return gone;
			}
			bool sample( const pod::AmbientProbes& probes, const pod::Vector3f& position, pod::Vector3f* cube, float radius ) {
				if ( empty( probes ) ) return false;
				radius = std::min( radius, probes.cell );
				const int64_t cx = cellOf( probes, position.x ), cy = cellOf( probes, position.y ), cz = cellOf( probes, position.z );
				pod::Vector3f sum[6] = {};
				float weights = 0.0f;
				for ( int64_t x = cx - 1; x <= cx + 1; ++x ) for ( int64_t y = cy - 1; y <= cy + 1; ++y ) for ( int64_t z = cz - 1; z <= cz + 1; ++z ) {
					auto it = probes.grid.find( keyOf( x, y, z ) );
					if ( it == probes.grid.end() ) continue;
					for ( uint32_t index : it->second ) {
						const auto& probe = probes.probes[index];
						const pod::Vector3f delta = probe.position - position;
						const float distance2 = uf::vector::dot( delta, delta );
						if ( distance2 > radius * radius ) continue;
						const float weight = 1.0f / ( 0.25f + distance2 );
						for ( size_t i = 0; i < 6; ++i ) sum[i] += probe.cube[i] * weight;
						weights += weight;
					}
				}
				if ( weights <= 0.0f ) return false;
				for ( size_t i = 0; i < 6; ++i ) cube[i] = sum[i] / weights;
				return true;
			}
		}
	}
}

bool uf::graph::followAmbient( const pod::AmbientProbes& probes, const pod::Vector3f& position, pod::Vector3f& at, bool& valid, pod::Instance::Object& object, float step ) {
	if ( uf::graph::ambient::empty( probes ) ) return false;
	if ( valid ) {
		const pod::Vector3f delta = position - at;
		if ( uf::vector::dot( delta, delta ) < step * step ) return false;
	}
	pod::Vector3f cube[6];
	if ( !uf::graph::ambient::sample( probes, position, cube ) ) return false;
	uf::graph::setAmbient( object, cube );
	at = position;
	valid = true;
	return true;
}

void uf::graph::AmbientBake::add( const pod::Vector3f& middle, const pod::Vector3f& normal, float area, const pod::Vector3f& light ) {
	if ( !( area > 0.0f ) ) return;
	static const pod::Vector3f AXES[6] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
	const pod::Vector3f at = middle + normal * 0.5f;
	const auto cellOf = [&]( float v ) { return (int64_t) std::floor( v / cell ); };
	auto& c = cells[uf::graph::ambient::keyOf( cellOf( at.x ), cellOf( at.y ), cellOf( at.z ) )];
	c.at += at * area; c.weight += area;
	// a cube side facing the surface takes its light, which travels along -normal
	for ( size_t i = 0; i < 6; ++i ) {
		const float facing = std::max( 0.0f, -uf::vector::dot( AXES[i], normal ) ) * area;
		if ( facing <= 0.0f ) continue;
		c.side[i] += light * facing; c.sides[i] += facing;
	}
}
size_t uf::graph::AmbientBake::into( pod::AmbientProbes& probes, uint32_t owner ) const {
	size_t added = 0;
	for ( const auto& [ key, c ] : cells ) {
		if ( !( c.weight > 0.0f ) ) continue;
		pod::Vector3f mean = {}; float weights = 0.0f;
		for ( size_t i = 0; i < 6; ++i ) { mean += c.side[i]; weights += c.sides[i]; }
		mean = weights > 0.0f ? mean / weights : pod::Vector3f{};
		pod::Vector3f cube[6];
		for ( size_t i = 0; i < 6; ++i ) cube[i] = c.sides[i] > 0.0f ? c.side[i] / c.sides[i] : mean;
		uf::graph::ambient::add( probes, c.at / c.weight, cube, owner );
		++added;
	}
	return added;
}
uf::stl::string uf::graph::probesOf( const uf::stl::string& of ) {
	// an export's graph.json uses its source's <name>.probes, beside the pack, not in it
	return uf::asset::exportBase( uf::io::uncompressed( of ) ) + ".probes";
}
size_t uf::graph::bakeAmbient( uf::Object& root, const uf::stl::vector<pod::Image>& layers ) {
	pod::AmbientProbes probes;
	const size_t baked = uf::graph::ambientFromLightmaps( root, layers, probes );
	uf::stl::vector<uint8_t> blob;
	if ( !baked || !uf::graph::packAmbientProbes( probes, blob ) ) return 0;
	const auto filename = uf::graph::probesOf( uf::graph::fileOf( root ) );
	if ( !uf::io::write( filename, blob.data(), blob.size() ) ) { UF_MSG_ERROR( "{} could not be written", filename ); return 0; }
	auto& used = uf::graph::ofHolder<pod::AmbientProbes>( root ); // the scene's, in use
	const uint32_t token = uf::graph::tokenOf( root );
	uf::graph::ambient::remove( used, token );
	uf::graph::unpackAmbientProbes( blob, used, token );
	UF_MSG_DEBUG_IN( Graph, "Writing to {}: {} ambient probes", filename, baked );
	return baked;
}
size_t uf::graph::bakeAmbient( uf::Object& root ) {
	const auto& model = uf::graph::modelOf( root );
	const size_t count = model.lightmaps.pages;
	uf::stl::vector<pod::Image> layers( count );
	for ( size_t i = 0; i < count; ++i ) {
		const auto file = uf::io::locate( uf::string::replace( uf::graph::lightmapsOf( root ), "%i", FMT_FORMAT( "{}", i ) ), uf::io::directory( uf::graph::fileOf( root ) ) ); // the baked RGBE page, whatever the renderer draws
		if ( !uf::io::exists( file ) || !uf::image::open( layers[i], file, false ) ) return 0;
	}
	return uf::graph::bakeAmbient( root, layers );
}
size_t uf::graph::readAmbient( uf::graph::ImportContext& import ) {
	auto& probes = uf::graph::ofHolder<pod::AmbientProbes>( import );
	const uint32_t token = uf::graph::tokenOf( import );
	if ( uf::graph::ambient::count( probes, token ) > 0 ) return 0;
	const auto file = uf::io::resolveURI( uf::graph::probesOf( uf::graph::fileOf( import ) ) );
	uf::stl::vector<uint8_t> blob;
	if ( !uf::io::exists( file ) || !uf::io::readAsBuffer( blob, file ) ) return 0;
	if ( !uf::graph::unpackAmbientProbes( blob, probes, token ) ) { UF_MSG_WARNING( "The ambient probes in {} are not whole", file ); return 0; }
	return uf::graph::ambient::count( probes, token );
}
size_t uf::graph::ambientFromLightmaps( uf::Object& root, const uf::stl::vector<pod::Image>& layers, pod::AmbientProbes& probes, uint32_t owner ) {
	auto& resources = uf::graph::ofHolder<uf::graph::Resources>( root );
	uf::graph::AmbientBake bake;
	bake.cell = probes.cell;
	// a lightmap's baked RGBE light at an st
	const auto lightAt = [&]( const pod::Image& image, const pod::Vector2f& st ) {
		const auto size = image.size;
		const auto& pixels = image.pixels;
		if ( size.x == 0 || size.y == 0 || pixels.size() < (size_t) size.x * size.y * 4 ) return pod::Vector3f{};
		const uint32_t x = std::min<uint32_t>( size.x - 1, (uint32_t) std::max( 0.0f, st.x * size.x ) ), y = std::min<uint32_t>( size.y - 1, (uint32_t) std::max( 0.0f, st.y * size.y ) );
		return uf::quant::decodeRGBE( &pixels[( (size_t) y * size.x + x ) * 4] );
	};
	const auto& graphModel = uf::graph::modelOf( root );
	for ( const auto& node : graphModel.nodes ) {
		if ( node.mesh < 0 || node.mesh >= (int32_t) graphModel.meshes.size() ) continue;
		auto mesh = resources.meshes.map.find( graphModel.meshes[node.mesh] );
		auto primitives = resources.primitives.map.find( graphModel.meshes[node.mesh] );
		if ( mesh == resources.meshes.map.end() || primitives == resources.primitives.map.end() ) continue;
		const int32_t index = (int32_t) ( &node - graphModel.nodes.data() );
		auto* entity = uf::graph::entityOf( root, index );
		const auto model = entity && entity->hasComponent<pod::Transform<>>() ? uf::transform::model( entity->getComponent<pod::Transform<>>(), true ) : uf::graph::placeOf( graphModel, index );
		for ( const auto& view : mesh->second.buffer_views ) {
			if ( !view.has( "position" ) || !view.has( "index" ) || !view.has( "st" ) || view.indirectIndex >= primitives->second.size() ) continue;
			const auto& instance = primitives->second[view.indirectIndex].instance;
			if ( instance.auxID >= layers.size() ) continue;
			const auto& image = layers[instance.auxID];
			const auto& positions = view["position"]; const auto& indices = view["index"]; const auto& sts = view["st"];
			const bool normals = view.has( "normal" ), strip = view.topology == uf::mesh::Topology::STRIP;
			const size_t slots = uf::mesh::triangleSlots( view );
			for ( size_t t = 0; t < slots; ++t ) {
				if ( !uf::mesh::isTriangle( view, indices, t ) ) continue;
				const size_t first = strip ? t : t * 3, odd = strip ? ( t & 1 ) : 0;
				const size_t at[3] = { uf::mesh::fetchIndex( view, indices, first + odd ), uf::mesh::fetchIndex( view, indices, first + 1 - odd ), uf::mesh::fetchIndex( view, indices, first + 2 ) };
				pod::Vector3f p[3]; pod::Vector3f light = {}; pod::Vector2f middleSt = {};
				for ( size_t k = 0; k < 3; ++k ) {
					p[k] = uf::matrix::multiply( model, uf::mesh::fetchVertex( view, positions, at[k] ), 1.0f );
					const auto st = uf::mesh::fetchVertexAttribute<pod::Vector2f>( view, sts, at[k] );
					light += lightAt( image, st ); middleSt += st;
				}
				light = ( light + lightAt( image, middleSt / 3.0f ) ) / 4.0f;
				pod::Vector3f n = uf::vector::cross( p[1] - p[0], p[2] - p[0] );
				const float twice = std::sqrt( uf::vector::dot( n, n ) );
				if ( !( twice > 1.0e-8f ) ) continue;
				n = n / twice;
				if ( normals ) { // face the way its normals point, whatever its winding
					pod::Vector3f vertexNormal = {};
					for ( size_t k = 0; k < 3; ++k ) vertexNormal += uf::mesh::fetchVertexAttribute<pod::Vector3f>( view, view["normal"], at[k] );
					vertexNormal = uf::matrix::multiply( model, vertexNormal, 0.0f );
					if ( uf::vector::dot( vertexNormal, n ) < 0.0f ) n = -n;
				}
				bake.add( ( p[0] + p[1] + p[2] ) / 3.0f, n, twice * 0.5f, light );
			}
		}
	}
	return bake.into( probes, owner );
}

bool uf::graph::packAmbientProbes( const pod::AmbientProbes& probes, uf::stl::vector<uint8_t>& blob, uint32_t owner ) {
	if ( uf::graph::ambient::empty( probes ) ) return false;
	static_assert( sizeof(pod::AmbientProbes::Probe) == 21 * sizeof(float), "a probe is its position and its cube, nothing else: it is saved as it is" );
	blob.clear();
	for ( size_t i = 0; i < probes.probes.size(); ++i ) {
		if ( owner != 0 && uf::graph::ambient::ownerOf( probes, i ) != owner ) continue;
		const auto* bytes = reinterpret_cast<const uint8_t*>( &probes.probes[i] );
		blob.insert( blob.end(), bytes, bytes + sizeof(pod::AmbientProbes::Probe) );
	}
	return !blob.empty();
}
bool uf::graph::unpackAmbientProbes( const uf::stl::vector<uint8_t>& blob, pod::AmbientProbes& probes, uint32_t owner ) {
	constexpr size_t size = sizeof(pod::AmbientProbes::Probe);
	if ( blob.empty() || blob.size() % size != 0 ) return false;
	for ( size_t at = 0; at < blob.size(); at += size ) {
		pod::AmbientProbes::Probe probe;
		std::memcpy( &probe, blob.data() + at, size );
		uf::graph::ambient::add( probes, probe.position, probe.cube, owner );
	}
	return true;
}
