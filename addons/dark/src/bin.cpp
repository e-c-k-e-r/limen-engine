#if LIMEN_USE_LGS
#include <functional>
#include <cstring>
#include <limen/ext/lgs/bin.h>
#include <limen/ext/lgs/common.h>
#include <limen/utils/mesh/algorithms.h>
#include <limen/ext/zlib/zlib.h>
#include <limen/utils/memory/reader.h>

namespace impl {
#pragma pack(push, 1)
	struct BinMainHeader {
		char magic[4];
		uint32_t version;
	};

	struct BinHeader {
		char name[8];
		float sphere_rad;
		float max_poly_rad;

		pod::Vector3f bmax;
		pod::Vector3f bmin;
		pod::Vector3f parent_cen;

		uint16_t num_polys;
		uint16_t num_verts;
		uint16_t num_parms;

		uint8_t num_mats;
		uint8_t num_vcalls;
		uint8_t num_vhots;
		uint8_t num_objs;

		uint32_t offset_objs;
		uint32_t offset_mats;
		uint32_t offset_uv;
		uint32_t offset_vhots;
		uint32_t offset_verts;
		uint32_t offset_light;
		uint32_t offset_norms;
		uint32_t offset_poly_list;
		uint32_t offset_nodes;
		uint32_t model_size;

		// version 4 has extra properties
	};

	struct BinMaterial {
		char name[16];
		uint8_t type;
		uint8_t slot_num;
		uint32_t handle_or_color;
		float uvscale_or_ipal;
	};

	struct BinVertex {
		pod::Vector3f position;
	};

	struct BinUV {
		pod::Vector2f uv;
	};

	struct BinPolyHeader {
		uint16_t index;
		uint16_t data;
		uint8_t type;
		uint8_t num_verts;
		uint16_t norm_index;
		float d;
	};

	struct SubObjTransform {
		int32_t parent;
		float min_range;
		float max_range;
		float rot[9];
		pod::Vector3f axle_point;
	};

	struct SubObjectHeader {
		char name[8];
		uint8_t movement;
		SubObjTransform trans;
		int16_t child_sub_obj;
		int16_t next_sub_obj;
		int16_t vhot_start;
		int16_t sub_num_vhots;
		int16_t point_start;
		int16_t sub_num_points;
		int16_t light_start;
		int16_t sub_num_lights;
		int16_t norm_start;
		int16_t sub_num_norms;
		int16_t node_start;
		int16_t sub_num_nodes;
	};
#pragma pack(pop)
}

namespace impl {
	void computeTransforms( limen::stl::vector<impl::SubObjectHeader>& subObjects, limen::stl::vector<pod::Matrix4f>& transforms, limen::stl::vector<pod::Vector3f>& offsets, int16_t nodeIdx = 0, int16_t parentIdx = -1 ) {
		if ( nodeIdx < 0 || nodeIdx >= subObjects.size() ) return;

		const auto& subObj = subObjects[nodeIdx];
		pod::Vector3f offset = subObj.trans.axle_point;
		pod::Matrix4f rot = limen::matrix::identity();

		bool hasRot = false;
		for ( auto i = 0; i < 9; ++i) if ( std::abs(subObj.trans.rot[i]) > 0.0001f ) { hasRot = true; break; }
		// Dark's mxs_matrix holds its columns (mx_mat_mul_vec: x' = el[0] x + el[3] y + el[6] z): el[0..2] is where its x goes
		if ( hasRot ) {
			rot(0,0) = subObj.trans.rot[0]; rot(1,0) = subObj.trans.rot[1]; rot(2,0) = subObj.trans.rot[2];
			rot(0,1) = subObj.trans.rot[3]; rot(1,1) = subObj.trans.rot[4]; rot(2,1) = subObj.trans.rot[5];
			rot(0,2) = subObj.trans.rot[6]; rot(1,2) = subObj.trans.rot[7]; rot(2,2) = subObj.trans.rot[8];
		}

		if ( parentIdx >= 0 ) {
			transforms[nodeIdx] = transforms[parentIdx] * rot;
			offsets[nodeIdx] = limen::matrix::multiply<float>( transforms[parentIdx], offset, 1.0f ) + offsets[parentIdx];
		} else {
			transforms[nodeIdx] = rot;
			offsets[nodeIdx] = offset;
		}

		if ( subObj.child_sub_obj >= 0 ) computeTransforms( subObjects, transforms, offsets, subObj.child_sub_obj, nodeIdx );
		if ( subObj.next_sub_obj >= 0 ) computeTransforms( subObjects, transforms, offsets, subObj.next_sub_obj, parentIdx );
	};
}

limen::stl::string ext::lgs::Look::suffix() const {
	const limen::stl::string joints = jointed ? "#jointed" : "";
	if ( alpha >= 1.0f && !illumination && !unlit ) return joints;
	return FMT_FORMAT( "@a{:.2f}{}{}", alpha, illumination ? FMT_FORMAT( "i{:.2f}", *illumination ) : "", unlit ? "u" : "" ) + joints;
}

namespace impl {
	// a material as it is shown, `name@a0.39e1.00` when see-through or glowing (parsed by loadMaterials): its own, as a texture is shown many ways
	limen::stl::string shownAs( const limen::stl::string& name, float alpha, float glow ) {
		return alpha < 1.0f || glow > 0.0f ? name + FMT_FORMAT( "@a{:.2f}e{:.2f}", alpha, glow ) : name;
	}

	// a meshlet per material, merged into one mesh named after the file and look
	bool compileMeshlets( limen::graph::ImportContext& import, const limen::stl::string& meshName, limen::stl::unordered_map<int32_t, impl::Meshlet>& meshlets ) {
		auto& resources = limen::graph::ofHolder<limen::graph::Resources>( import );

		auto& model = limen::graph::ownModel( import );
		model.meshes.emplace_back(meshName);

		auto& mesh = resources.meshes[meshName];
		auto& primitives = resources.primitives[meshName];

		size_t primitiveID = 0;
		for ( auto& [matID, meshlet] : meshlets ) {
			meshlet.primitive.drawCommand.indices = meshlet.indices.size();
			meshlet.primitive.drawCommand.vertices = meshlet.vertices.size();
			meshlet.primitive.instance.materialID = matID;
			meshlet.primitive.instance.primitiveID = primitiveID++;
			meshlet.primitive.instance.bounds = limen::mesh::bounds( meshlet.vertices );

			limen::mesh::tangents( meshlet.vertices, meshlet.indices );
		}

		mesh.compile( meshlets, primitives );
		return true;
	}

	// "LGMM": creature models, vertices are in joint space, put together at rest with the .cal joints
#pragma pack(push, 1)
	struct MmHeader {
		char id[4];
		uint32_t version; // 1: materials of 40 bytes, 2: of 56
		float radius;
		uint32_t flags;
		uint32_t app_data;
		uint8_t layout, segs, smatrs, smatsegs;
		uint16_t pgons, verts, weights, pad;
		uint32_t map_off, seg_off, smatr_off, smatseg_off, pgon_off, norm_off, vert_vec_off, vert_uvn_off, weight_off;
	};
	struct MmSegment { uint32_t bbox; uint8_t joint, smatsegs, map_start, flags; uint16_t chunk[6]; };
	struct MmSmatSeg { uint16_t pgons, pgon_start, verts, vert_start, weight_start, pad, smatr, seg; };
	struct MmPgon { uint16_t v[3]; uint16_t smatr; float d; uint16_t norm; uint16_t pad; };
	struct MmUVN { float u, v; uint32_t norm; };
#pragma pack(pop)

	// a vertex's normal in a word: three signed 10 bit fields (libsrc/md/mds.h)
	inline pod::Vector3f unpackMmNormal( uint32_t n ) {
		auto field = []( uint32_t v ) { return (float) (int16_t) ( v & 0xFFC0 ) / 16384.0f; };
		return { field( n >> 16 ), field( n >> 6 ), field( n << 4 ) };
	}

	template<typename T>
	bool readAt( const limen::stl::vector<uint8_t>& buffer, size_t offset, size_t count, limen::stl::vector<T>& out ) {
		if ( offset > buffer.size() || count * sizeof(T) > buffer.size() - offset ) return false;
		out.resize( count );
		if ( count ) memcpy( out.data(), buffer.data() + offset, count * sizeof(T) );
		return true;
	}

	// joints with all unturned, from the torsos' fixed points and limbs' segments (mpupdate.c)
	bool readMmJoints( const limen::stl::vector<uint8_t>& cal, limen::stl::vector<pod::Vector3f>& joints, limen::stl::vector<bool>& known, limen::stl::vector<int32_t>& parentOf ) {
		joints.assign( 256, pod::Vector3f{ 0, 0, 0 } );
		known.assign( 256, false );
		parentOf.assign( 256, -1 );
		if ( cal.size() < 12 ) return false;
		auto i32 = [&]( size_t o ) { int32_t v = 0; if ( o + 4 <= cal.size() ) memcpy( &v, &cal[o], 4 ); return v; };
		auto i16 = [&]( size_t o ) { int16_t v = 0; if ( o + 2 <= cal.size() ) memcpy( &v, &cal[o], 2 ); return v; };
		auto f32 = [&]( size_t o ) { float v = 0; if ( o + 4 <= cal.size() ) memcpy( &v, &cal[o], 4 ); return v; };
		const int32_t torsos = i32( 4 ), limbs = i32( 8 );
		const size_t torsoSize = 268, limbSize = 302, first = 12;
		if ( torsos <= 0 || limbs < 0 || first + torsos * torsoSize + limbs * limbSize > cal.size() ) return false;
		const size_t limbsAt = first + torsos * torsoSize;

		auto valid = []( int32_t id ) { return 0 <= id && id < 256; };
		if ( !valid( i32( first ) ) ) return false;
		known[i32( first )] = true;

		for ( int pass = 0; pass < 8; ++pass ) {
			bool changed = false;
			for ( int32_t t = 0; t < torsos; ++t ) {
				const size_t o = first + t * torsoSize;
				const int32_t joint = i32( o ), fixed = std::min<int32_t>( i32( o + 8 ), 16 );
				if ( !valid( joint ) || !known[joint] ) continue;
				for ( int32_t k = 0; k < fixed; ++k ) {
					const int32_t id = i32( o + 12 + 4 * k );
					if ( !valid( id ) || known[id] ) continue;
					joints[id] = joints[joint] + pod::Vector3f{ f32( o + 76 + 12 * k ), f32( o + 80 + 12 * k ), f32( o + 84 + 12 * k ) };
					parentOf[id] = joint;
					known[id] = changed = true;
				}
			}
			for ( int32_t l = 0; l < limbs; ++l ) {
				const size_t o = limbsAt + l * limbSize;
				const int32_t segments = std::min<int32_t>( i32( o + 8 ), 16 );
				for ( int32_t s = 0; s < segments; ++s ) {
					const int32_t from = i16( o + 12 + 2 * s ), to = i16( o + 14 + 2 * s );
					if ( !valid( from ) || !valid( to ) || !known[from] || known[to] ) continue;
					const float length = f32( o + 238 + 4 * s );
					joints[to] = joints[from] + pod::Vector3f{ f32( o + 46 + 12 * s ), f32( o + 50 + 12 * s ), f32( o + 54 + 12 * s ) } * length;
					parentOf[to] = from;
					known[to] = changed = true;
				}
			}
			if ( !changed ) break;
		}
		return true;
	}

	bool loadMm( limen::graph::ImportContext& import, const limen::stl::string& filename, const limen::stl::vector<uint8_t>& buffer, ext::lgs::Skeleton* skeleton, const ext::lgs::Look& look ) {
		impl::MmHeader header;
		if ( buffer.size() < sizeof(header) ) { LIMEN_MSG_ERROR("Failed to parse LGMM header: {}", filename); return false; }
		memcpy( &header, buffer.data(), sizeof(header) );

		limen::stl::vector<impl::MmSegment> segments;
		limen::stl::vector<impl::MmSmatSeg> smatsegs;
		limen::stl::vector<impl::MmPgon> pgons;
		limen::stl::vector<pod::Vector3f> positions;
		limen::stl::vector<impl::MmUVN> uvns;
		limen::stl::vector<float> stretch;
		if ( header.smatrs == 0 || header.smatseg_off <= header.smatr_off
			|| !impl::readAt( buffer, header.seg_off, header.segs, segments )
			|| !impl::readAt( buffer, header.smatseg_off, header.smatsegs, smatsegs )
			|| !impl::readAt( buffer, header.pgon_off, header.pgons, pgons )
			|| !impl::readAt( buffer, header.vert_vec_off, header.verts, positions )
			|| !impl::readAt( buffer, header.vert_uvn_off, header.verts, uvns )
			|| !impl::readAt( buffer, header.weight_off, header.weights, stretch ) ) {
			LIMEN_MSG_ERROR("Invalid LGMM file (a section is out of bounds): {}", filename);
			return false;
		}

		// the skeleton, next to it
		limen::stl::vector<pod::Vector3f> joints( 256, pod::Vector3f{ 0, 0, 0 } );
		limen::stl::vector<bool> known( 256, false );
		limen::stl::vector<int32_t> parentOf( 256, -1 );
		bool skeletal = false;
		{
			limen::stl::string calName = filename;
			size_t dot = calName.find_last_of('.');
			if ( dot != limen::stl::string::npos ) calName = calName.substr( 0, dot );
			calName += ".cal";
			limen::stl::vector<uint8_t> cal;
			if ( limen::io::exists( calName ) && limen::io::readAsBuffer( cal, calName ) ) skeletal = impl::readMmJoints( cal, joints, known, parentOf );
		}
		for ( const auto& segment : segments ) if ( skeletal ) known[segment.joint] = true;
		ext::lgs::Skeleton bones;
		limen::stl::vector<int32_t> indexOf( 256, -1 );
		limen::stl::vector<std::array<int32_t, 2>> knots;
		if ( skeletal ) {
			for ( int32_t id = 0; id < 256; ++id ) if ( known[id] ) { indexOf[id] = (int32_t) bones.ids.size(); bones.ids.emplace_back( id ); }
			for ( int32_t id : bones.ids ) {
				bones.parents.emplace_back( parentOf[id] >= 0 && known[parentOf[id]] ? indexOf[parentOf[id]] : -1 );
				bones.positions.emplace_back( joints[id] );
			}
			bones.fractions.assign( bones.ids.size(), 1.0f );
			knots.assign( bones.ids.size(), std::array<int32_t, 2>{ -1, -1 } );
			for ( const auto& segment : segments ) {
				const int32_t index = indexOf[segment.joint];
				if ( !( segment.flags & 1 ) || index < 0 || bones.parents[index] < 0 || knots[index][0] >= 0 ) continue;
				const int32_t id = bones.ids[index], parent = bones.parents[index];
				const pod::Vector3f position = bones.positions[index];
				for ( int k = 0; k < 2; ++k ) {
					knots[index][k] = (int32_t) bones.ids.size();
					bones.ids.emplace_back( id ); bones.parents.emplace_back( parent ); bones.positions.emplace_back( position ); bones.fractions.emplace_back( ( k + 1 ) / 3.0f );
				}
			}
		}

		limen::stl::vector<pod::Vector4us> vertexJoints( positions.size(), pod::Vector4us{} );
		limen::stl::vector<pod::Vector4f> vertexWeights( positions.size(), pod::Vector4f{} );
		for ( const auto& smatseg : smatsegs ) {
			if ( smatseg.seg >= segments.size() ) continue;
			const auto& segment = segments[smatseg.seg];
			const auto& joint = joints[segment.joint];
			const int32_t index = indexOf[segment.joint], parent = index >= 0 ? bones.parents[index] : -1;
			const bool stretchy = ( segment.flags & 1 ) && parent >= 0;
			for ( uint32_t i = 0; i < smatseg.verts && smatseg.vert_start + i < positions.size(); ++i ) {
				const size_t v = smatseg.vert_start + i;
				positions[v] += joint;
				if ( index < 0 ) continue;
				if ( stretchy && smatseg.weight_start + i < stretch.size() ) {
					const float along = std::clamp( stretch[smatseg.weight_start + i], 0.0f, 1.0f ) * 3.0f;
					const int32_t between = std::min( (int32_t) along, 2 ), chain[4] = { parent, knots[index][0], knots[index][1], index };
					const float u = along - (float) between;
					vertexJoints[v] = { (uint16_t) chain[between], (uint16_t) chain[between + 1], 0, 0 };
					vertexWeights[v] = { 1.0f - u, u, 0.0f, 0.0f };
				} else {
					vertexJoints[v] = { (uint16_t) index, 0, 0, 0 };
					vertexWeights[v] = { 1.0f, 0.0f, 0.0f, 0.0f };
				}
			}
		}

		auto& resources = limen::graph::ofHolder<limen::graph::Resources>( import );
		auto& model = limen::graph::ownModel( import );
		const size_t smatrSize = ( header.smatseg_off - header.smatr_off ) / header.smatrs;
		limen::stl::vector<int32_t> textureToMaterialId( header.smatrs, -1 );
		for ( uint32_t i = 0; i < header.smatrs; ++i ) {
			const size_t at = header.smatr_off + smatrSize * i;
			if ( smatrSize < 16 || at + 16 > buffer.size() ) break;
			limen::stl::string matName( (const char*) &buffer[at], strnlen( (const char*) &buffer[at], 16 ) );
			if ( matName.empty() ) {
				matName = "missing_texture";
			} else {
				std::transform( matName.begin(), matName.end(), matName.begin(), ::tolower );
				std::replace( matName.begin(), matName.end(), '\\', '/' );
			}
			// version 2: alpha and glow when its caps flag them (a model may use one texture twice); the object's alpha scales them, its glow adds to them (mm.h)
			float usedAlpha = 1.0f, usedGlow = 0.0f;
			if ( header.version == 2 && smatrSize >= 28 && at + 28 <= buffer.size() ) {
				uint32_t caps; float alpha, illumination;
				memcpy( &caps, &buffer[at + 16], 4 ); memcpy( &alpha, &buffer[at + 20], 4 ); memcpy( &illumination, &buffer[at + 24], 4 );
				if ( caps & 0x1 ) usedAlpha = alpha;
				if ( caps & 0x2 ) usedGlow = illumination;
			}
			matName = impl::shownAs( matName, usedAlpha * look.alpha, look.unlit ? 1.0f : usedGlow + look.illumination.value_or( 0.0f ) );
			auto it = std::find( model.materials.begin(), model.materials.end(), matName );
			if ( it != model.materials.end() ) {
				textureToMaterialId[i] = (int32_t) std::distance( model.materials.begin(), it );
			} else {
				textureToMaterialId[i] = (int32_t) model.materials.size();
				model.materials.emplace_back( matName );
				resources.materials[matName].indexAlbedo = -1;
			}
		}

		limen::stl::unordered_map<int32_t, impl::Meshlet> meshlets;
		for ( const auto& pgon : pgons ) {
			if ( pgon.v[0] >= positions.size() || pgon.v[1] >= positions.size() || pgon.v[2] >= positions.size() ) continue;
			const int32_t matID = pgon.smatr < textureToMaterialId.size() && textureToMaterialId[pgon.smatr] >= 0 ? textureToMaterialId[pgon.smatr] : 0;
			auto& meshlet = meshlets[matID];
			meshlet.primitive.instance.materialID = matID;

			const uint32_t start = meshlet.vertices.size();
			for ( int k = 0; k < 3; ++k ) {
				auto& vert = meshlet.vertices.emplace_back();
				vert.position = impl::convertPos_NewDark( positions[pgon.v[k]] );
				vert.normal = impl::convertPos_NewDark( impl::unpackMmNormal( uvns[pgon.v[k]].norm ), 1.0f );
				vert.uv = { uvns[pgon.v[k]].u, uvns[pgon.v[k]].v };
				vert.color = { 255, 255, 255, 255 };
				vert.joints = vertexJoints[pgon.v[k]];
				vert.weights = vertexWeights[pgon.v[k]];
			}
			// winding is counter clockwise from outside in the game's space, opposite the rigid models
			meshlet.indices.emplace_back( start );
			meshlet.indices.emplace_back( start + 2 );
			meshlet.indices.emplace_back( start + 1 );
		}

		if ( meshlets.empty() ) {
			LIMEN_MSG_WARNING("LGMM file contained no valid polygons: {}", filename);
			return false;
		}
		if ( skeleton && skeletal ) *skeleton = std::move( bones );
		return impl::compileMeshlets( import, filename + look.suffix(), meshlets );
	}
}

bool ext::lgs::binInfo( const limen::stl::string& filename, BinInfo& out ) {
	limen::stl::vector<uint8_t> buffer;
	if ( !limen::io::exists( filename ) || !limen::io::readAsBuffer( buffer, filename ) ) return false;
	limen::stl::reader reader( buffer, 0, buffer.size() );
	const auto* main = reader.read<impl::BinMainHeader>();
	if ( !main || strncmp( main->magic, "LGMD", 4 ) != 0 ) return false; // (a rigid one's)
	const auto* header = reader.read<impl::BinHeader>();
	if ( !header ) return false;
	// each its id and where on the model (the game's axes and units; its offsets from the file's start)
	for ( uint32_t i = 0; i < header->num_vhots; ++i ) {
		const size_t at = (size_t) header->offset_vhots + i * ( sizeof( uint32_t ) + sizeof( pod::Vector3f ) );
		if ( at + sizeof( uint32_t ) + sizeof( pod::Vector3f ) > buffer.size() ) break;
		uint32_t id = 0;
		pod::Vector3f position;
		limen::stl::memcpy( &id, buffer.data() + at, sizeof( id ) );
		limen::stl::memcpy( &position, buffer.data() + at + sizeof( id ), sizeof( position ) );
		out.vhots.emplace_back( id, impl::convertPos_NewDark( position ) );
	}
	for ( uint32_t i = 0; i < header->num_mats; ++i ) {
		const size_t at = (size_t) header->offset_mats + i * sizeof( impl::BinMaterial );
		if ( at + sizeof( impl::BinMaterial ) > buffer.size() ) break;
		const char* name = (const char*) buffer.data() + at;
		out.materials.emplace_back( name, strnlen( name, 16 ) );
	}
	const auto a = impl::convertPos_NewDark( header->bmin ), b = impl::convertPos_NewDark( header->bmax );
	out.min = limen::vector::min( a, b ); out.max = limen::vector::max( a, b );
	return true;
}
bool ext::lgs::loadBin( limen::graph::ImportContext& import, const limen::stl::string& filename, ext::lgs::Skeleton* skeleton, const ext::lgs::Look& look, pod::Vector3f* facing ) {
	if ( facing ) *facing = {};
	limen::stl::vector<uint8_t> buffer;
	if ( !limen::io::exists( filename ) ) {
		LIMEN_MSG_ERROR("BIN does not exist: {}", filename);
		return false;
	}
	if ( !limen::io::readAsBuffer( buffer, filename ) ) {
		LIMEN_MSG_ERROR("Failed to read BIN data: {}", filename);
		return false;
	}

	limen::stl::reader reader(buffer, 0, buffer.size());

	const auto* pMainHeader = reader.read<impl::BinMainHeader>();
	if ( !pMainHeader ) {
		LIMEN_MSG_ERROR("Failed to read BIN header: {}", filename);
		return false;
	}
	impl::BinMainHeader mainHeader = *pMainHeader;

	if ( strncmp(mainHeader.magic, "LGMM", 4) == 0 ) return impl::loadMm( import, filename, buffer, skeleton, look );

	if ( strncmp(mainHeader.magic, "LGMD", 4) != 0 ) {
		LIMEN_MSG_ERROR("Invalid BIN file magic (Expected LGMD): {}", filename);
		return false;
	}

	const auto* pHeader = reader.read<impl::BinHeader>();
	if ( !pHeader ) {
		LIMEN_MSG_ERROR("Failed to parse BIN header: {}", filename);
		return false;
	}
	impl::BinHeader header = *pHeader;

	// version 4: whether its materials are see-through or glow, and where their values are (mds.h: mat_flags, amat_off, amat_size)
	uint32_t matFlags = 0, auxOffset = 0, auxSize = 0;
	if ( mainHeader.version == 4 ) {
		const auto* extra = reader.read<std::array<uint32_t, 3>>();
		if ( extra ) { matFlags = (*extra)[0]; auxOffset = (*extra)[1]; auxSize = (*extra)[2]; }
	}

	if ( header.offset_poly_list == 0 || header.offset_poly_list >= buffer.size() ) {
		LIMEN_MSG_ERROR("Invalid BIN file (poly list offset out of bounds): {}", filename);
		return false;
	}

	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( import );
	auto& model = limen::graph::ownModel( import );
	limen::stl::unordered_map<int32_t, impl::Meshlet> meshlets;
	limen::stl::vector<int32_t> textureToMaterialId( header.num_mats, -1 );

	limen::stl::vector<impl::BinVertex> vertices;
	limen::stl::vector<impl::BinUV> uvs;
	limen::stl::vector<pod::Vector3f> normals;
	limen::stl::vector<impl::SubObjectHeader> subObjects;
	limen::stl::vector<limen::stl::vector<uint16_t>> subObjectPolys;

	size_t numUVs = 0;
	size_t numNormals = 0;

	// read materials
	if ( header.num_mats > 0 && header.offset_mats > 0 && header.offset_mats < buffer.size() ) {
		limen::stl::reader matReader(buffer, header.offset_mats, buffer.size() - header.offset_mats);
		limen::stl::vector<impl::BinMaterial> binMats;

		if ( matReader.read(header.num_mats, binMats ) ) {
			for ( uint32_t i = 0; i < header.num_mats; ++i ) {
				limen::stl::string matName = limen::stl::string( binMats[i].name, strnlen( binMats[i].name, sizeof(binMats[i].name) ) );
				// a colour, not a texture: `#rrggbb` of its 0RGB (mds.h's MD_MAT_COLOR), made by loadMaterials
				if ( binMats[i].type == 1 ) {
					matName = FMT_FORMAT( "#{:06x}", binMats[i].handle_or_color & 0xFFFFFF );
				} else if ( matName.empty() ) {
					matName = "missing_texture";
				} else {
					std::transform(matName.begin(), matName.end(), matName.begin(), ::tolower);
					std::replace(matName.begin(), matName.end(), '\\', '/');

					size_t dotPos = matName.find_last_of('.');
					if ( dotPos != limen::stl::string::npos ) matName = matName.substr(0, dotPos);
				}
				// its alpha, `trans` when over 0, else the object's; its glow scaled by the object's SelfIllum (rendobj.cpp, mlight.c)
				float alpha = look.alpha, glow = 0.0f;
				if ( auxSize >= 8 && auxOffset > 0 && auxOffset + auxSize * ( i + 1 ) <= buffer.size() ) {
					float trans, illumination;
					memcpy( &trans, &buffer[auxOffset + auxSize * i], 4 ); memcpy( &illumination, &buffer[auxOffset + auxSize * i + 4], 4 );
					if ( ( matFlags & 0x1 ) && trans > 0.0f ) alpha = trans;
					if ( matFlags & 0x2 ) glow = illumination * look.illumination.value_or( 1.0f );
				}
				matName = impl::shownAs( matName, alpha, look.unlit ? 1.0f : glow );

				auto it = std::find(model.materials.begin(), model.materials.end(), matName);
				int32_t matIndex = (mainHeader.version == 4) ? i : binMats[i].slot_num;
				if ( matIndex < 0 || matIndex >= (int32_t) textureToMaterialId.size() ) continue;

				if ( it != model.materials.end() ) {
					textureToMaterialId[matIndex] = (int32_t)(std::distance(model.materials.begin(), it));
				} else {
					textureToMaterialId[matIndex] = model.materials.size();
					model.materials.emplace_back(matName);
					resources.materials[matName].indexAlbedo = -1;
				}
			}
		}
	}

	// read vertices
	if ( header.num_verts > 0 && header.offset_verts > 0 && header.offset_verts < buffer.size() ) {
		limen::stl::reader vertReader(buffer, header.offset_verts, buffer.size() - header.offset_verts);
		vertReader.read(header.num_verts, vertices);
	}
	// read UVs
	if ( header.offset_uv > 0 && header.offset_uv < buffer.size() ) {
		numUVs = (buffer.size() - header.offset_uv) / sizeof(impl::BinUV);
	}
	if ( numUVs > 0 ) {
		limen::stl::reader uvReader(buffer, header.offset_uv, buffer.size() - header.offset_uv);
		uvReader.read(numUVs, uvs);
	}
	// read normals
	if ( header.offset_norms > 0 && header.offset_norms < buffer.size() ) {
		numNormals = (buffer.size() - header.offset_norms) / sizeof(pod::Vector3f);
	}
	if ( numNormals > 0 ) {
		limen::stl::reader normReader(buffer, header.offset_norms, buffer.size() - header.offset_norms);
		normReader.read(numNormals, normals);
	}
	// read subobject information
	if ( header.num_objs > 0 && header.offset_objs > 0 && header.offset_objs < buffer.size() ) {
		limen::stl::reader objReader(buffer, header.offset_objs, buffer.size() - header.offset_objs);
		objReader.read(header.num_objs, subObjects);
	}

	limen::stl::vector<pod::Matrix4f> transforms( subObjects.size(), limen::matrix::identity() );
	limen::stl::vector<pod::Vector3f> offsets( subObjects.size() );

	// read transforms
	if ( !subObjects.empty() ) impl::computeTransforms( subObjects, transforms, offsets );

	// read subobject faces
	if ( header.offset_nodes > 0 && header.offset_nodes < buffer.size() ) {
		limen::stl::reader nodeReader(buffer, header.offset_nodes, buffer.size() - header.offset_nodes);
		limen::stl::vector<uint16_t> faces;

		while ( !nodeReader.eof() ) {
			faces.clear();

			const auto* pNodeType = nodeReader.peek<uint8_t>();
			if (!pNodeType) break;
			uint8_t nodeType = *pNodeType;

			if ( nodeType == 4 ) {
				subObjectPolys.emplace_back();
				nodeReader.skip(3);
			} else if ( nodeType == 3 ) {
				nodeReader.skip(19);
			} else if ( nodeType == 2 ) {
				nodeReader.skip(17);

				const auto* pNf1 = nodeReader.read<uint16_t>();
				if (!pNf1) break;
				uint16_t nf1 = *pNf1;

				nodeReader.skip(2);
				const auto* pNf2 = nodeReader.read<uint16_t>();
				if (!pNf2) break;
				uint16_t nf2 = *pNf2;

				if ( nodeReader.read(nf1 + nf2, faces) && !subObjectPolys.empty() ) {
					subObjectPolys.back().insert( subObjectPolys.back().end(), faces.begin(), faces.end() );
				}
			} else if (nodeType == 1) {
				nodeReader.skip(17);

				const auto* pNf1 = nodeReader.read<uint16_t>();
				if (!pNf1) break;
				uint16_t nf1 = *pNf1;

				nodeReader.skip(10);
				const auto* pNf2 = nodeReader.read<uint16_t>();
				if (!pNf2) break;
				uint16_t nf2 = *pNf2;

				if ( nodeReader.read(nf1 + nf2, faces) && !subObjectPolys.empty() ) {
					subObjectPolys.back().insert( subObjectPolys.back().end(), faces.begin(), faces.end() );
				}
			} else if (nodeType == 0) {
				nodeReader.skip(17);

				const auto* pNf = nodeReader.read<uint16_t>();
				if (!pNf) break;
				uint16_t nf = *pNf;

				if ( nodeReader.read(nf, faces) && !subObjectPolys.empty() ) {
					subObjectPolys.back().insert(subObjectPolys.back().end(), faces.begin(), faces.end());
				}
			} else {
				break;
			}
		}
	}

	// a jointed one's skeleton: each sub-object a joint at its axle, under its parent in the tree (child, then its next siblings)
	if ( look.jointed && skeleton && !subObjects.empty() ) {
		skeleton->ids.clear(); skeleton->parents.assign( subObjects.size(), -1 ); skeleton->positions.clear(); skeleton->names.clear(); skeleton->parms.clear(); skeleton->movements.clear();
		std::function<void( int16_t, int16_t )> walk = [&]( int16_t at, int16_t parent ) {
			for ( int16_t i = at, guard = 0; 0 <= i && i < (int16_t) subObjects.size() && guard < 256; i = subObjects[i].next_sub_obj, ++guard ) {
				skeleton->parents[i] = parent;
				if ( subObjects[i].child_sub_obj >= 0 ) walk( subObjects[i].child_sub_obj, i );
			}
		};
		walk( 0, -1 );
		for ( size_t i = 0; i < subObjects.size(); ++i ) {
			skeleton->ids.emplace_back( (int32_t) i );
			skeleton->positions.emplace_back( offsets[i] );
			skeleton->fractions.emplace_back( 1.0f );
			skeleton->names.emplace_back( limen::stl::string( subObjects[i].name, strnlen( subObjects[i].name, 8 ) ) );
			skeleton->movements.emplace_back( subObjects[i].movement );
			skeleton->parms.emplace_back( subObjects[i].movement ? subObjects[i].trans.parent : -1 );
		}
		// its vhots, each in its sub-object's space: turned and moved as that sub-object's vertices are
		skeleton->places.clear();
		for ( size_t i = 0; i < subObjects.size(); ++i ) for ( int16_t v = subObjects[i].vhot_start; v >= 0 && v < subObjects[i].vhot_start + subObjects[i].sub_num_vhots && v < header.num_vhots; ++v ) {
			const size_t at = (size_t) header.offset_vhots + (size_t) v * ( sizeof( uint32_t ) + sizeof( pod::Vector3f ) );
			if ( at + sizeof( uint32_t ) + sizeof( pod::Vector3f ) > buffer.size() ) break;
			ext::lgs::Skeleton::Place place;
			pod::Vector3f local;
			limen::stl::memcpy( &place.id, buffer.data() + at, sizeof( place.id ) );
			limen::stl::memcpy( &local, buffer.data() + at + sizeof( place.id ), sizeof( local ) );
			place.position = limen::matrix::multiply<float>( transforms[i], local, 1.0f ) + offsets[i];
			place.joint = (int32_t) i;
			skeleton->places.emplace_back( place );
		}
	}

	// iterate subobjects
	size_t numParsedSubs = std::min(subObjects.size(), subObjectPolys.size());
	for ( size_t objIdx = 0; objIdx < numParsedSubs; ++objIdx ) {
		const auto& subObj = subObjects[objIdx];
		const auto& polyOffsets = subObjectPolys[objIdx];

		pod::Matrix4f transform = transforms[objIdx];
		pod::Vector3f offsetPos = offsets[objIdx];

		for ( uint16_t polyOffset : polyOffsets ) {
			uint32_t absolutePolyOffset = header.offset_poly_list + polyOffset;
			if (absolutePolyOffset >= buffer.size()) continue;

			limen::stl::reader polyReader(buffer, absolutePolyOffset, buffer.size() - absolutePolyOffset);

			const auto* pPolyHeader = polyReader.read<impl::BinPolyHeader>();
			if (!pPolyHeader) continue;
			impl::BinPolyHeader polyHeader = *pPolyHeader;

			limen::stl::vector<uint16_t> vertIndices;
			polyReader.read(polyHeader.num_verts, vertIndices);

			limen::stl::vector<uint16_t> normIndices;
			polyReader.read(polyHeader.num_verts, normIndices);

			limen::stl::vector<uint16_t> uvIndices;
			bool hasUVs = ((polyHeader.type & 3) == 3);
			if (hasUVs) polyReader.read(polyHeader.num_verts, uvIndices);

			uint32_t localMatID = 0;
			if ( mainHeader.version == 4 ) {
				const auto* matByte = polyReader.read<uint8_t>();
				if (matByte) localMatID = *matByte;
			} else {
				localMatID = polyHeader.data;
			}

			int32_t graphMatID = -1;
			if ( localMatID < textureToMaterialId.size() ) {
				graphMatID = textureToMaterialId[localMatID];
			}
			if ( graphMatID == -1 ) {
				graphMatID = 0;
			}

			auto& meshlet = meshlets[graphMatID];
			meshlet.primitive.instance.materialID = graphMatID;

			uint32_t startVertIdx = meshlet.vertices.size();
			pod::Vector3f polyNormal = {0.f, 1.f, 0.f};
			if (polyHeader.norm_index < normals.size()) polyNormal = normals[polyHeader.norm_index];
			polyNormal = limen::matrix::multiply<float>(transforms[objIdx], polyNormal, 0.0f);

			for (uint8_t v = 0; v < polyHeader.num_verts; ++v) {
				auto& vert = meshlet.vertices.emplace_back();

				uint16_t vIdx = 0;
				if (v < vertIndices.size()) vIdx = vertIndices[v]; // Bounds safety

				if ( vIdx < vertices.size() ) {
					vert.position = impl::convertPos_NewDark( limen::matrix::multiply<float>(transforms[objIdx], vertices[vIdx].position, 1.0f) + offsets[objIdx] );
				}
				vert.normal = impl::convertPos_NewDark(polyNormal, 1.0f);
				if ( look.jointed ) { vert.joints = pod::Vector4us{ (uint16_t) objIdx, 0, 0, 0 }; vert.weights = pod::Vector4f{ 1.0f, 0.0f, 0.0f, 0.0f }; }
				if ( facing && v == 0 ) *facing += vert.normal;
				vert.color = { 255, 255, 255, 255 };

				if ( hasUVs && v < uvIndices.size() ) {
					uint16_t uvIdx = uvIndices[v];
					if ( uvIdx < uvs.size() ) vert.uv = uvs[uvIdx].uv;
				}
			}

			// triangle fan => triangles
			if (polyHeader.num_verts >= 3) {
				for ( uint8_t v = 1; v < polyHeader.num_verts - 1; ++v ) {
					meshlet.indices.emplace_back(startVertIdx);
					meshlet.indices.emplace_back(startVertIdx + v);
					meshlet.indices.emplace_back(startVertIdx + v + 1);
				}
			}
		}
	}

	if ( meshlets.empty() ) {
		if ( header.num_vhots > 0 || header.num_objs > 0 || header.num_polys == 0 ) {
			LIMEN_MSG_DEBUG_IN(Asset, "BIN file acts as a dummy node (no polygons, but has VHOTs/Objs): {}", filename);
		} else {
			LIMEN_MSG_WARNING("BIN file contained no valid polygons: {}", filename);
		}
		return false;
	}

	return impl::compileMeshlets( import, filename + look.suffix(), meshlets );
}
#endif