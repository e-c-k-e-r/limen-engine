// The ambient light of the place an object stands in (see common/ambient.slangh)
#include <uf/engine/graph/graph.h>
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

bool uf::graph::ambientFromMetadata( ext::json::Value& metadata, pod::Instance::Object& object ) {
	// `valve.ambient` is where graphs made before the key was the node's own have it
	ext::json::Value* cube = nullptr;
	if ( ext::json::isArray( metadata["ambient"] ) ) cube = &metadata["ambient"];
	else if ( ext::json::isObject( metadata["valve"] ) && ext::json::isArray( metadata["valve"]["ambient"] ) ) cube = &metadata["valve"]["ambient"];
	if ( !cube || cube->size() != 6 ) return false;

	pod::Vector3f colors[6];
	for ( size_t i = 0; i < 6; ++i ) {
		auto& color = (*cube)[i];
		if ( !ext::json::isArray( color ) || color.size() < 3 ) return false;
		colors[i] = uf::vector::decode( color, pod::Vector3f{} );
	}
	uf::graph::setAmbient( object, colors );
	return true;
}

bool pod::AmbientProbes::sample( const pod::Vector3f& position, pod::Vector3f* cube, float radius ) const {
	if ( probes.empty() ) return false;
	radius = std::min( radius, cell );
	const int64_t cx = cellOf( position.x ), cy = cellOf( position.y ), cz = cellOf( position.z );
	pod::Vector3f sum[6] = {};
	float weights = 0.0f;
	for ( int64_t x = cx - 1; x <= cx + 1; ++x ) for ( int64_t y = cy - 1; y <= cy + 1; ++y ) for ( int64_t z = cz - 1; z <= cz + 1; ++z ) {
		auto it = grid.find( key( x, y, z ) );
		if ( it == grid.end() ) continue;
		for ( uint32_t index : it->second ) {
			const auto& probe = probes[index];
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

bool uf::graph::followAmbient( const pod::AmbientProbes& probes, const pod::Vector3f& position, pod::Vector3f& at, bool& valid, pod::Instance::Object& object, float step ) {
	if ( probes.empty() ) return false;
	if ( valid ) {
		const pod::Vector3f delta = position - at;
		if ( uf::vector::dot( delta, delta ) < step * step ) return false;
	}
	pod::Vector3f cube[6];
	if ( !probes.sample( position, cube ) ) return false;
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
	auto& c = cells[pod::AmbientProbes::key( cellOf( at.x ), cellOf( at.y ), cellOf( at.z ) )];
	c.at += at * area; c.weight += area;
	// (the side of the cube that faces the surface: light from it comes the way it faces, -normal)
	for ( size_t i = 0; i < 6; ++i ) {
		const float facing = std::max( 0.0f, -uf::vector::dot( AXES[i], normal ) ) * area;
		if ( facing <= 0.0f ) continue;
		c.side[i] += light * facing; c.sides[i] += facing;
	}
}
size_t uf::graph::AmbientBake::into( pod::AmbientProbes& probes, uint32_t owner ) const {
	size_t made = 0;
	for ( const auto& [ key, c ] : cells ) {
		if ( !( c.weight > 0.0f ) ) continue;
		pod::Vector3f mean = {}; float weights = 0.0f;
		for ( size_t i = 0; i < 6; ++i ) { mean += c.side[i]; weights += c.sides[i]; }
		mean = weights > 0.0f ? mean / weights : pod::Vector3f{};
		pod::Vector3f cube[6];
		for ( size_t i = 0; i < 6; ++i ) cube[i] = c.sides[i] > 0.0f ? c.side[i] / c.sides[i] : mean;
		probes.add( c.at / c.weight, cube, owner );
		++made;
	}
	return made;
}
uf::stl::string uf::graph::probesOf( const pod::Graph& graph ) {
	auto file = uf::io::filename( graph.name );
	auto directory = uf::io::directory( graph.name );
	// (an export's, `<name>.pack/graph.json` or `<name>/graph.json`: its source's, `<name>.probes` beside it, not in it)
	if ( file.starts_with( "graph." ) ) {
		auto folder = directory;
		while ( folder.ends_with( "/" ) ) folder.pop_back();
		auto name = uf::io::filename( folder );
		if ( uf::string::lowercase( name ).ends_with( ".pack" ) ) name.resize( name.size() - 5 );
		if ( !name.empty() && name.find( "://" ) == uf::stl::string::npos ) { file = name; directory = uf::io::directory( folder ); }
	}
	if ( const size_t dot = file.find( '.' ); dot != uf::stl::string::npos && dot > 0 ) file = file.substr( 0, dot );
	if ( !directory.ends_with( "/" ) ) directory += "/";
	return directory + file + ".probes";
}
size_t uf::graph::bakeAmbient( pod::Graph& graph, const uf::stl::vector<uf::Image>& layers ) {
	pod::AmbientProbes probes;
	const size_t made = uf::graph::ambientFromLightmaps( graph, layers, probes );
	uf::stl::vector<uint8_t> blob;
	if ( !made || !uf::graph::packAmbientProbes( probes, blob ) ) return 0;
	const auto filename = uf::graph::probesOf( graph );
	if ( !uf::io::write( filename, blob.data(), blob.size() ) ) { UF_MSG_ERROR( "{} could not be written", filename ); return 0; }
	auto& storage = uf::graph::getStorage( graph );
	const uint32_t token = uf::graph::tokenOf( graph );
	storage.ambientProbes.remove( token );
	uf::graph::unpackAmbientProbes( blob, storage.ambientProbes, token );
	UF_MSG_DEBUG_IN( Graph, "Writing to {}: {} ambient probes", filename, made );
	return made;
}
size_t uf::graph::bakeAmbient( pod::Graph& graph ) {
	const size_t count = graph.settings.baking.layers;
	uf::stl::vector<uf::Image> layers( count );
	for ( size_t i = 0; i < count; ++i ) {
		const auto file = uf::io::locate( FMT_FORMAT( "./lightmap.{}.png", i ), uf::io::directory( graph.name ) ); // (the baked one: RGBE, whatever draws)
		if ( !uf::io::exists( file ) || !layers[i].open( file, false ) ) return 0;
	}
	return uf::graph::bakeAmbient( graph, layers );
}
size_t uf::graph::readAmbient( pod::Graph& graph ) {
	auto& storage = uf::graph::getStorage( graph );
	const uint32_t token = uf::graph::tokenOf( graph );
	if ( storage.ambientProbes.count( token ) > 0 ) return 0;
	const auto file = uf::io::resolveURI( uf::graph::probesOf( graph ) );
	uf::stl::vector<uint8_t> blob;
	if ( !uf::io::exists( file ) || !uf::io::readAsBuffer( blob, file ) ) return 0;
	if ( !uf::graph::unpackAmbientProbes( blob, storage.ambientProbes, token ) ) { UF_MSG_WARNING( "The ambient probes in {} are not whole", file ); return 0; }
	return storage.ambientProbes.count( token );
}
size_t uf::graph::ambientFromLightmaps( pod::Graph& graph, const uf::stl::vector<uf::Image>& layers, pod::AmbientProbes& probes, uint32_t owner ) {
	auto& storage = uf::graph::getStorage( graph );
	uf::graph::AmbientBake bake;
	bake.cell = probes.cell;
	// a lightmap's light at an st (RGBE, as baked)
	const auto lightAt = [&]( const uf::Image& image, const pod::Vector2f& st ) {
		const auto size = image.getDimensions();
		const auto& pixels = image.getPixels();
		if ( size.x == 0 || size.y == 0 || pixels.size() < (size_t) size.x * size.y * 4 ) return pod::Vector3f{};
		const uint32_t x = std::min<uint32_t>( size.x - 1, (uint32_t) std::max( 0.0f, st.x * size.x ) ), y = std::min<uint32_t>( size.y - 1, (uint32_t) std::max( 0.0f, st.y * size.y ) );
		return uf::quant::decodeRGBE( &pixels[( (size_t) y * size.x + x ) * 4] );
	};
	for ( auto& node : graph.nodes ) {
		if ( node.mesh < 0 || node.mesh >= (int32_t) graph.meshes.size() || node.mesh >= (int32_t) graph.primitives.size() ) continue;
		auto mesh = storage.meshes.map.find( graph.meshes[node.mesh] );
		auto primitives = storage.primitives.map.find( graph.primitives[node.mesh] );
		if ( mesh == storage.meshes.map.end() || primitives == storage.primitives.map.end() ) continue;
		const auto model = node.entity && node.entity->hasComponent<pod::Transform<>>() ? uf::transform::model( node.entity->getComponent<pod::Transform<>>(), true ) : uf::transform::model( node.transform );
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
				if ( normals ) { // (which way it faces as its normals say, whichever way it winds)
					pod::Vector3f said = {};
					for ( size_t k = 0; k < 3; ++k ) said += uf::mesh::fetchVertexAttribute<pod::Vector3f>( view, view["normal"], at[k] );
					said = uf::matrix::multiply( model, said, 0.0f );
					if ( uf::vector::dot( said, n ) < 0.0f ) n = -n;
				}
				bake.add( ( p[0] + p[1] + p[2] ) / 3.0f, n, twice * 0.5f, light );
			}
		}
	}
	return bake.into( probes, owner );
}

bool uf::graph::packAmbientProbes( const pod::AmbientProbes& probes, uf::stl::vector<uint8_t>& blob, uint32_t owner ) {
	if ( probes.empty() ) return false;
	static_assert( sizeof(pod::AmbientProbes::Probe) == 21 * sizeof(float), "a probe is its position and its cube, nothing else: it is saved as it is" );
	blob.clear();
	for ( size_t i = 0; i < probes.probes.size(); ++i ) {
		if ( owner != 0 && probes.ownerOf( i ) != owner ) continue;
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
		probes.add( probe.position, probe.cube, owner );
	}
	return true;
}
