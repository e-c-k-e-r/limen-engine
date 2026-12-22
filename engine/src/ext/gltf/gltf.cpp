#include <limen/config.h>
#include <limen/engine/asset/asset.h>
#include <limen/utils/singletons/pre_main.h>
#if LIMEN_USE_GLTF
#define TINYGLTF_IMPLEMENTATION

#if LIMEN_JSON_USE_NLOHMANN
	#define TINYGLTF_NO_INCLUDE_JSON
#endif
#if LIMEN_USE_DRACO
	#define TINYGLTF_ENABLE_DRACO
#endif

#include <limen/utils/string/ext.h>

#include <limen/utils/thread/thread.h>
#include <limen/utils/serialize/serializer.h>
#include <limen/utils/image/atlas.h>
#include <limen/utils/string/hash.h>
#include <limen/utils/mesh/grid.h>
#include <limen/utils/mesh/algorithms.h>
#include <limen/utils/io/vfs.h>

#include <gltf/tiny_gltf.h>
#include <limen/ext/gltf/gltf.h>
#include "../../engine/light/behavior.h"

namespace {
	typedef limen::Meshlet_T<limen::graph::mesh::Skinned, uint32_t> Meshlet;

	limen::renderer::TextureAddress getWrapMode(int32_t wrapMode) {
		switch (wrapMode) {
			case 33071: return limen::renderer::TextureAddress::CLAMP_TO_EDGE;
			case 33648: return limen::renderer::TextureAddress::MIRRORED_REPEAT;
			default: return limen::renderer::TextureAddress::REPEAT;
		}
	}
	// a sampler filter's as a limen::renderer::TextureFilter, its base filter for a mipmapped one; 0xFF: none said
	uint8_t filterOf( int32_t filter ) {
		switch ( filter ) {
			case 9728: case 9984: case 9986: return (uint8_t) limen::renderer::TextureFilter::NEAREST; // NEAREST, NEAREST_MIPMAP_*
			case 9729: case 9985: case 9987: return (uint8_t) limen::renderer::TextureFilter::LINEAR; // LINEAR, LINEAR_MIPMAP_*
			default: return 0xFF;
		}
	}

	// a gltf value as json; blender's custom properties come as `extras`
	ext::json::Value jsonOf( const tinygltf::Value& v ) {
		ext::json::Value out;
		if ( v.IsBool() ) out = v.Get<bool>();
		else if ( v.IsInt() ) out = v.Get<int>();
		else if ( v.IsNumber() ) out = v.GetNumberAsDouble();
		else if ( v.IsString() ) out = v.Get<std::string>();
		else if ( v.IsArray() ) { out = ext::json::array(); for ( int i = 0; i < v.ArrayLen(); ++i ) out.emplace_back( ::jsonOf( v.Get( i ) ) ); }
		else if ( v.IsObject() ) for ( const auto& key : v.Keys() ) out[key] = ::jsonOf( v.Get( key ) );
		return out;
	}


	int32_t loadNode( const tinygltf::Model& model, limen::graph::ImportContext& import, limen::graph::Model& graphModel, int32_t nodeIndex, int32_t parentIndex );

	int32_t loadNodes( const tinygltf::Model& model, limen::graph::ImportContext& import, limen::graph::Model& graphModel, const std::vector<int>& nodes, int32_t nodeIndex ) {
		graphModel.nodes[nodeIndex].children.reserve( nodes.size() );
		for ( auto i : nodes ) {
			int32_t childIndex = loadNode( model, import, graphModel, i, nodeIndex );
			if ( 0 <= childIndex && childIndex < graphModel.nodes.size() && childIndex != nodeIndex &&
				std::find( graphModel.nodes[nodeIndex].children.begin(), graphModel.nodes[nodeIndex].children.end(), childIndex ) == graphModel.nodes[nodeIndex].children.end()
			 ) {
				graphModel.nodes[nodeIndex].children.emplace_back(childIndex);
			}
		}
		return nodeIndex;
	}
	// local transform; x mirrored with `renderer.invert`
	pod::Transform<> transformOf( const tinygltf::Node& node, bool invert ) {
		pod::Transform<> transform;
		// a matrix instead of translation, rotation and scale
		if ( node.matrix.size() == 16 ) {
			pod::Matrix4f matrix;
			for ( size_t i = 0; i < 16; ++i ) matrix[i] = (float) node.matrix[i]; // column major, as glTF's
			transform.position = limen::matrix::extractTranslation( matrix );
			transform.orientation = limen::matrix::extractRotation( matrix );
			transform.scale = limen::matrix::extractScale( matrix );
			if ( invert ) transform.position.x *= -1;
			return transform;
		}
		if ( node.translation.size() == 3 ) {
			transform.position.x = node.translation[0];
			transform.position.y = node.translation[1];
			transform.position.z = node.translation[2];
		} else {
			transform.position = { 0, 0, 0 };
		}
		if ( invert ) {
			transform.position.x *= -1;
		}
		if ( node.rotation.size() == 4 ) {
			transform.orientation.x = node.rotation[0];
			transform.orientation.y = node.rotation[1];
			transform.orientation.z = node.rotation[2];
			transform.orientation.w = node.rotation[3];
		} else {
			transform.orientation = { 0, 0, 0, 1 };
		}
		if ( node.scale.size() == 3 ) {
			transform.scale.x = node.scale[0];
			transform.scale.y = node.scale[1];
			transform.scale.z = node.scale[2];
		} else {
			transform.scale = { 1, 1, 1 };
		}
		return transform;
	}
	int32_t loadNode( const tinygltf::Model& model, limen::graph::ImportContext& import, limen::graph::Model& graphModel, int32_t nodeIndex, int32_t parentIndex ) {
		if ( nodeIndex < 0 ) return nodeIndex;
		auto& node = model.nodes[nodeIndex];

		graphModel.nodes[nodeIndex].parent = parentIndex;
		graphModel.nodes[nodeIndex].skin = node.skin;

		const pod::Transform<> transform = ::transformOf( node, import.importer.invert );
		limen::graph::builderOf( import, nodeIndex ).name( node.name ).position( transform.position ).orientation( transform.orientation ).scale( transform.scale );
		if ( node.children.size() > 0 ) {
			loadNodes( model, import, graphModel, node.children, nodeIndex );
		}
		if ( node.mesh > -1 ) {
			graphModel.nodes[nodeIndex].mesh = node.mesh;
		}
		// extras are blender's custom properties: the node's description keys
		if ( node.extras.IsObject() ) limen::graph::describeKeys( import, nodeIndex, ::jsonOf( node.extras ) );
		// KHR_lights_punctual: cone angles are radians, the engine's degrees; range is for points and spots only
		if ( 0 <= node.light && node.light < (int) model.lights.size() ) {
			const auto& l = model.lights[node.light];
			if ( import.importer.print.lights ) LIMEN_MSG_DEBUG_IN(Asset, "Light: {}", l.name );
			using limen::LightBehavior::POINT, limen::LightBehavior::SPOT, limen::LightBehavior::DIRECTIONAL;
			constexpr double DEGREES = 180.0 / 3.14159265358979323846;
			const limen::LightBehavior::Type type = l.type == "spot" ? SPOT : l.type == "directional" ? DIRECTIONAL : POINT;
			auto& builder = limen::graph::builderOf( import, nodeIndex ).prefab( "/light.json" );
			builder.set( "light.type", type );
			builder.set( "light.color", l.color.size() >= 3 ? pod::Vector3f{ (float) l.color[0], (float) l.color[1], (float) l.color[2] } : pod::Vector3f{ 1, 1, 1 } );
			builder.set( "light.power", (float) l.intensity );
			if ( type != DIRECTIONAL && l.range > 0.0 ) builder.set( "light.range", (float) l.range );
			if ( type == SPOT ) {
				const float outer = (float) ( l.spot.outerConeAngle * DEGREES );
				builder.set( "light.cone.outer", outer );
				builder.set( "light.cone.inner", std::min( (float) ( l.spot.innerConeAngle * DEGREES ), outer ) );
			}
			// gltf lights face -z, the engine's +z: turned half about y only when nothing else on the node would turn with it
			if ( type != POINT && node.mesh < 0 && node.children.empty() ) builder.orientation( limen::quaternion::multiply( transform.orientation, pod::Quaternion<>{ 0, 1, 0, 0 } ) );
		}
		return nodeIndex;
	}
	// skin joints outside the scene and their ancestors: named and parented for the animator, never entities
	// other nodes outside the scene are not imported: gltf instances only its scene
	void describeJointsOutside( const tinygltf::Model& model, limen::graph::ImportContext& import, limen::graph::Model& graphModel, const tinygltf::Scene& scene ) {
		const int32_t count = (int32_t) model.nodes.size();
		limen::stl::vector<int32_t> parents( count, -1 );
		for ( int32_t index = 0; index < count; ++index ) for ( auto child : model.nodes[index].children ) if ( 0 <= child && child < count && child != index ) parents[child] = index;
		limen::stl::vector<uint8_t> reached( count, 0 ), described( count, 0 );
		limen::stl::vector<int32_t> stack( scene.nodes.begin(), scene.nodes.end() );
		while ( !stack.empty() ) {
			const int32_t at = stack.back();
			stack.pop_back();
			if ( at < 0 || at >= count || reached[at] ) continue;
			reached[at] = 1;
			for ( auto child : model.nodes[at].children ) stack.emplace_back( child );
		}
		// stops at a described node or a root, so a cycle ends
		for ( const auto& skin : model.skins ) for ( const auto joint : skin.joints ) {
			for ( int32_t at = joint; 0 <= at && at < count && !reached[at] && !described[at]; at = parents[at] ) {
				described[at] = 1;
				const auto& node = model.nodes[at];
				const int32_t parent = parents[at];
				graphModel.nodes[at].parent = parent;
				if ( 0 <= parent && !reached[parent] ) {
					auto& children = graphModel.nodes[parent].children;
					if ( std::find( children.begin(), children.end(), at ) == children.end() ) children.emplace_back( at );
				}
				const auto transform = ::transformOf( node, import.importer.invert );
				limen::graph::builderOf( import, at ).name( node.name ).position( transform.position ).orientation( transform.orientation ).scale( transform.scale );
			}
		}
	}

	// vrm spring bones, 0.x `VRM` and 1.0 `VRMC_springBone`, as the rig's `colliders` and `springChains`
	// 0.x vectors are unity's, z flipped; x in a node's space is mirrored with `renderer.invert`
	// a 0.x bone group lists chain roots, every node below is a spring bone; `center` is unused
	namespace vrm {
		double number( const tinygltf::Value& v, double fallback = 0.0 ) { return v.IsNumber() ? v.GetNumberAsDouble() : fallback; }
		const tinygltf::Value& member( const tinygltf::Value& v, const char* key ) {
			static const tinygltf::Value none;
			return v.IsObject() && v.Has( key ) ? v.Get( key ) : none;
		}
		ext::json::Value vector( const tinygltf::Value& v, bool unity, bool invert ) { // {x, y, z} or [x, y, z]
			double x = 0, y = 0, z = 0;
			if ( v.IsArray() && v.ArrayLen() >= 3 ) { x = number( v.Get( 0 ) ); y = number( v.Get( 1 ) ); z = number( v.Get( 2 ) ); }
			else if ( v.IsObject() ) { x = number( member( v, "x" ) ); y = number( member( v, "y" ) ); z = number( member( v, "z" ) ); }
			if ( unity ) z = -z;
			if ( invert ) x = -x;
			ext::json::Value out = ext::json::array();
			out.emplace_back( x ); out.emplace_back( y ); out.emplace_back( z );
			return out;
		}
		void subtree( const tinygltf::Model& model, int node, limen::stl::vector<int>& out, size_t depth = 0 ) {
			if ( node < 0 || node >= (int) model.nodes.size() || depth > 64 ) return;
			out.emplace_back( node );
			for ( auto child : model.nodes[node].children ) subtree( model, child, out, depth + 1 );
		}
	}

	void describeSpringBones( const tinygltf::Model& model, limen::graph::ImportContext& import ) {
		const bool invert = import.importer.invert;
		ext::json::Value keys;
		auto& colliders = keys["graph"]["colliders"] = ext::json::array();
		auto& chains = keys["graph"]["springChains"] = ext::json::array();
		// the rig finds nodes by name
		const auto nameOf = [&]( int index ) { return limen::graph::nameOf( import, index ); };

		// VRM 0.x
		if ( auto found = model.extensions.find( "VRM" ); found != model.extensions.end() ) {
			const auto& secondary = vrm::member( found->second, "secondaryAnimation" );
			const auto& groups = vrm::member( secondary, "colliderGroups" );
			limen::stl::vector<limen::stl::vector<limen::stl::string>> named( groups.IsArray() ? groups.ArrayLen() : 0 );
			for ( size_t g = 0; g < named.size(); ++g ) {
				const auto& group = groups.Get( (int) g );
				const auto& list = vrm::member( group, "colliders" );
				for ( int c = 0; list.IsArray() && c < list.ArrayLen(); ++c ) {
					auto& entry = colliders.emplace_back();
					entry["name"] = FMT_FORMAT( "vrm:{}:{}", g, c );
					entry["node"] = nameOf( (int) vrm::number( vrm::member( group, "node" ), -1 ) );
					entry["shape"] = "sphere";
					entry["offset"] = vrm::vector( vrm::member( list.Get( c ), "offset" ), true, invert );
					entry["radius"] = (float) vrm::number( vrm::member( list.Get( c ), "radius" ) );
					named[g].emplace_back( entry["name"].as<limen::stl::string>( "" ) );
				}
			}
			const auto& boneGroups = vrm::member( secondary, "boneGroups" );
			for ( int b = 0; boneGroups.IsArray() && b < boneGroups.ArrayLen(); ++b ) {
				const auto& group = boneGroups.Get( b );
				const auto& roots = vrm::member( group, "bones" );
				limen::stl::vector<int> nodes;
				for ( int r = 0; roots.IsArray() && r < roots.ArrayLen(); ++r ) vrm::subtree( model, (int) vrm::number( roots.Get( r ), -1 ), nodes );
				if ( nodes.empty() ) continue;
				auto& entry = chains.emplace_back();
				entry["name"] = FMT_FORMAT( "vrm:{}", b );
				entry["bones"] = ext::json::array();
				for ( auto node : nodes ) entry["bones"].emplace_back()["node"] = nameOf( node );
				entry["stiffness"] = (float) vrm::number( vrm::member( group, "stiffiness" ), vrm::number( vrm::member( group, "stiffness" ), 1.0 ) );
				entry["gravity"] = (float) vrm::number( vrm::member( group, "gravityPower" ) );
				entry["gravityDir"] = vrm::vector( vrm::member( group, "gravityDir" ), true, false );
				entry["drag"] = (float) vrm::number( vrm::member( group, "dragForce" ), 0.4 );
				entry["radius"] = (float) vrm::number( vrm::member( group, "hitRadius" ) );
				entry["colliders"] = ext::json::array();
				const auto& used = vrm::member( group, "colliderGroups" );
				for ( int u = 0; used.IsArray() && u < used.ArrayLen(); ++u ) {
					const int index = (int) vrm::number( used.Get( u ), -1 );
					if ( 0 <= index && index < (int) named.size() ) for ( auto& name : named[index] ) entry["colliders"].emplace_back( name );
				}
			}
		}

		// VRM 1.0
		if ( auto found = model.extensions.find( "VRMC_springBone" ); found != model.extensions.end() ) {
			const auto& spec = found->second;
			const auto& shapes = vrm::member( spec, "colliders" );
			for ( int c = 0; shapes.IsArray() && c < shapes.ArrayLen(); ++c ) {
				const auto& collider = shapes.Get( c );
				const auto& shape = vrm::member( collider, "shape" );
				const auto& sphere = vrm::member( shape, "sphere" );
				const auto& capsule = vrm::member( shape, "capsule" );
				const auto& body = capsule.IsObject() ? capsule : sphere;
				if ( !body.IsObject() ) continue;
				auto& entry = colliders.emplace_back();
				entry["name"] = FMT_FORMAT( "vrm:collider{}", c );
				entry["node"] = nameOf( (int) vrm::number( vrm::member( collider, "node" ), -1 ) );
				entry["shape"] = capsule.IsObject() ? "capsule" : "sphere";
				entry["offset"] = vrm::vector( vrm::member( body, "offset" ), false, invert );
				if ( capsule.IsObject() ) entry["tail"] = vrm::vector( vrm::member( body, "tail" ), false, invert );
				entry["radius"] = (float) vrm::number( vrm::member( body, "radius" ) );
				entry["inside"] = body.IsObject() && vrm::member( body, "inside" ).IsBool() && vrm::member( body, "inside" ).Get<bool>();
			}
			const auto& groups = vrm::member( spec, "colliderGroups" );
			const auto& springs = vrm::member( spec, "springs" );
			for ( int s = 0; springs.IsArray() && s < springs.ArrayLen(); ++s ) {
				const auto& spring = springs.Get( s );
				const auto& joints = vrm::member( spring, "joints" );
				if ( !joints.IsArray() || joints.ArrayLen() < 2 ) continue;
				auto& entry = chains.emplace_back();
				entry["name"] = vrm::member( spring, "name" ).IsString() ? vrm::member( spring, "name" ).Get<std::string>() : FMT_FORMAT( "vrm:spring{}", s );
				entry["bones"] = ext::json::array();
				// a joint's parameters are those of the bone from it to the next joint, the last joint is only where the one before ends
				for ( int j = 0; j + 1 < joints.ArrayLen(); ++j ) {
					const auto& joint = joints.Get( j );
					auto& bone = entry["bones"].emplace_back();
					bone["node"] = nameOf( (int) vrm::number( vrm::member( joint, "node" ), -1 ) );
					bone["stiffness"] = (float) vrm::number( vrm::member( joint, "stiffness" ), 1.0 );
					bone["gravity"] = (float) vrm::number( vrm::member( joint, "gravityPower" ) );
					if ( vrm::member( joint, "gravityDir" ).IsArray() ) bone["gravityDir"] = vrm::vector( vrm::member( joint, "gravityDir" ), false, false );
					else { bone["gravityDir"] = ext::json::array(); bone["gravityDir"].emplace_back( 0.0f ); bone["gravityDir"].emplace_back( -1.0f ); bone["gravityDir"].emplace_back( 0.0f ); }
					bone["drag"] = (float) vrm::number( vrm::member( joint, "dragForce" ), 0.5 );
					bone["radius"] = (float) vrm::number( vrm::member( joint, "hitRadius" ) );
				}
				entry["colliders"] = ext::json::array();
				const auto& used = vrm::member( spring, "colliderGroups" );
				for ( int u = 0; used.IsArray() && u < used.ArrayLen(); ++u ) {
					const auto& group = groups.IsArray() ? groups.Get( (int) vrm::number( used.Get( u ), -1 ) ) : tinygltf::Value();
					const auto& list = vrm::member( group, "colliders" );
					for ( int c = 0; list.IsArray() && c < list.ArrayLen(); ++c ) entry["colliders"].emplace_back( FMT_FORMAT( "vrm:collider{}", (int) vrm::number( list.Get( c ), -1 ) ) );
				}
			}
		}
		if ( !colliders.empty() || !chains.empty() ) limen::graph::builderOf( import ).keys( keys, import.model->uri );
	}

	// expanded to rgba, flipped per `renderer.flip textures`
	void toImage( const tinygltf::Image& i, pod::Image& image, bool flip ) {
		if ( i.component == 4 ) {
			limen::image::load( image, &i.image[0], {i.width, i.height}, 8, i.component, flip );
			return;
		}
		const uint8_t* buffer = &i.image[0];
		pod::Image::container_t pixels;
		size_t len = i.width * i.height;
		pixels.resize(len * 4);
		for ( auto p = 0; p < len; ++p ) {
			if ( i.component == 1 ) {
				pixels[p * 4 + 0] = buffer[p]; // R
				pixels[p * 4 + 1] = buffer[p]; // G
				pixels[p * 4 + 2] = buffer[p]; // B
				pixels[p * 4 + 3] = 255; // A
			} else if ( i.component == 2 ) {
				pixels[p * 4 + 0] = buffer[p * 2 + 0];			   // R
				pixels[p * 4 + 1] = buffer[p * 2 + 0];			   // G
				pixels[p * 4 + 2] = buffer[p * 2 + 0];			   // B
				pixels[p * 4 + 3] = buffer[p * 2 + 1]; // A
			} else if ( i.component == 3 ) {
				pixels[p * 4 + 0] = buffer[p * 3 + 0]; // R
				pixels[p * 4 + 1] = buffer[p * 3 + 1]; // G
				pixels[p * 4 + 2] = buffer[p * 3 + 2]; // B
				pixels[p * 4 + 3] = 255;			   // A
			}
		}
		limen::image::load( image, &pixels[0], { i.width, i.height }, 8, 4, flip );
	}
	// .glb binary or .gltf text
	bool openModel( tinygltf::Model& model, const limen::stl::string& filename ) { // not `open`: mingw puts the c library's in the global namespace, which `::open` finds first
		tinygltf::TinyGLTF loader;
		limen::stl::string warn, err;
		const bool ret = limen::io::extension( filename ) == "glb" ? loader.LoadBinaryFromFile(&model, &err, &warn, limen::vfs::resolveBase(filename)) : loader.LoadASCIIFromFile(&model, &err, &warn, limen::vfs::resolveBase(filename));
		if ( !warn.empty() ) LIMEN_MSG_WARNING("glTF warning: {}", warn);
		if ( !err.empty() ) LIMEN_MSG_ERROR("glTF error: {}", err);
		if ( !ret ) LIMEN_MSG_ERROR("glTF error: failed to parse file: {}", filename);
		return ret;
	}

	pod::Vector3f computeTangent( const pod::Vector3f& normal ) {
		pod::Vector3f up = ( std::fabs(normal.y) < 0.999f ) ? pod::Vector3f{0,1,0} : pod::Vector3f{1,0,0}; // pick a vector not parallel to normal
		pod::Vector3f tangent = limen::vector::normalize( limen::vector::cross( up, normal ) );
		return tangent;
	}
}

void ext::gltf::load( limen::graph::ImportContext& import, const limen::stl::string& filename ) {
	limen::stl::string extension = limen::io::extension( filename );
	if ( extension != "glb" && extension != "gltf" ) {
		return limen::graph::load( import, filename );
	}

	tinygltf::Model model;
	if ( !::openModel( model, filename ) ) return;

	limen::graph::preprocess( import, filename );
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( import );
	auto& graphModel = limen::graph::ownModel( import );

	limen::stl::string key = import.model->key;
	const auto& importer = import.importer;
	if ( key != "" ) key += ":";

	// a part's name, else when unnamed or an earlier part of its kind has it, its kind and place: names are what the registry keeps parts by
	const auto partName = [&]( const limen::stl::vector<limen::stl::string>& taken, const limen::stl::string& named, const char* kind ) -> limen::stl::string {
		if ( named != key && std::find( taken.begin(), taken.end(), named ) == taken.end() ) return named;
		return key + FMT_FORMAT( "{}/{}", kind, taken.size() );
	};
	// load images
	{
		graphModel.images.reserve(model.images.size());
		resources.images.reserve(model.images.size());

		for ( auto& i : model.images ) {
			auto imageID = graphModel.images.size();
			auto keyName = graphModel.images.emplace_back( partName( graphModel.images, key + i.name, "image" ) );
			auto& image = resources.images[keyName].data;
			if ( importer.print.images ) {
				LIMEN_MSG_DEBUG_IN(Asset, "Image: {}", i.name );
			}

			::toImage( i, image, import.importer.flipTextures );
		}
	}
	// load textures
	{
		graphModel.textures.reserve(model.textures.size());
		resources.textures.reserve(model.textures.size());

		for ( auto& t : model.textures ) {
			auto textureID = graphModel.textures.size();
			const bool imaged = 0 <= t.source && t.source < (int) graphModel.images.size();
			auto keyName = graphModel.textures.emplace_back( partName( graphModel.textures, t.name.empty() && imaged ? graphModel.images[t.source] : key + t.name, "texture" ) ); // unnamed: its image's
			auto& texture = resources.textures[keyName];
			if ( importer.print.textures ) {
				LIMEN_MSG_DEBUG_IN(Asset, "Texture: {}", t.name );
			}

			texture.index = t.source;
			// its sampler's wrap on its image, one address for u and v, and its filter, under the graph's `renderer.filter` where one is said
			if ( 0 <= t.sampler && t.sampler < (int) model.samplers.size() && imaged ) {
				const auto& sampler = model.samplers[t.sampler];
				auto& image = resources.images[graphModel.images[t.source]];
				image.desc.address = getWrapMode( sampler.wrapS );
				image.filter = filterOf( sampler.magFilter >= 0 ? sampler.magFilter : sampler.minFilter );
			}
		}
	}
	// load materials
	{
		graphModel.materials.reserve(model.materials.size());
		resources.materials.reserve(model.materials.size());

		for ( auto& m : model.materials ) {
			auto materialID = graphModel.materials.size();
			auto keyName = graphModel.materials.emplace_back( partName( graphModel.materials, key + m.name, "material" ) );
			auto& material = resources.materials[keyName];
			if ( importer.print.materials ) {
				LIMEN_MSG_DEBUG_IN(Asset, "Material: {}", m.name );
			}

			material.indexAlbedo = m.pbrMetallicRoughness.baseColorTexture.index;
			material.indexNormal = m.normalTexture.index;
			material.indexEmissive = m.emissiveTexture.index;
			material.indexOcclusion = m.occlusionTexture.index;
			material.indexMetallicRoughness = m.pbrMetallicRoughness.metallicRoughnessTexture.index;
			material.colorBase = {
				m.pbrMetallicRoughness.baseColorFactor[0],
				m.pbrMetallicRoughness.baseColorFactor[1],
				m.pbrMetallicRoughness.baseColorFactor[2],
				m.pbrMetallicRoughness.baseColorFactor[3],
			};
			material.colorEmissive = {
				m.emissiveFactor[0],
				m.emissiveFactor[1],
				m.emissiveFactor[2],
				0
			};

			material.factorMetallic = m.pbrMetallicRoughness.metallicFactor;
			material.factorRoughness = m.pbrMetallicRoughness.roughnessFactor;
			material.factorOcclusion = m.occlusionTexture.strength;
			material.factorAlphaCutoff = m.alphaCutoff;

			if ( auto found = m.extensions.find( "KHR_materials_transmission" ); found != m.extensions.end() && found->second.IsObject() ) {
				const auto& extension = found->second;
				if ( extension.Has( "transmissionFactor" ) ) material.factorTransmission = (float) extension.Get( "transmissionFactor" ).GetNumberAsDouble();
				if ( extension.Has( "transmissionTexture" ) && extension.Get( "transmissionTexture" ).Has( "index" ) ) material.indexTransmission = extension.Get( "transmissionTexture" ).Get( "index" ).GetNumberAsInt();
			}
			if ( auto found = m.extensions.find( "KHR_materials_ior" ); found != m.extensions.end() && found->second.IsObject() && found->second.Has( "ior" ) ) {
				material.factorIor = (float) found->second.Get( "ior" ).GetNumberAsDouble();
			}
			if ( auto found = m.extensions.find( "KHR_materials_volume" ); found != m.extensions.end() && found->second.IsObject() ) {
				const auto& extension = found->second;
				if ( extension.Has( "thicknessFactor" ) ) material.factorThickness = (float) extension.Get( "thicknessFactor" ).GetNumberAsDouble();
				// absorption per metre is the log of the colour over the distance, none without one
				if ( extension.Has( "attenuationDistance" ) ) {
					const float distance = (float) extension.Get( "attenuationDistance" ).GetNumberAsDouble();
					float color[3] = { 1.0f, 1.0f, 1.0f };
					if ( extension.Has( "attenuationColor" ) && extension.Get( "attenuationColor" ).IsArray() && extension.Get( "attenuationColor" ).ArrayLen() >= 3 ) for ( int i = 0; i < 3; ++i ) color[i] = (float) extension.Get( "attenuationColor" ).Get( i ).GetNumberAsDouble();
					if ( distance > 0.0f && std::isfinite( distance ) ) material.factorAbsorption = { -std::log( std::max( color[0], 1.0e-4f ) ) / distance, -std::log( std::max( color[1], 1.0e-4f ) ) / distance, -std::log( std::max( color[2], 1.0e-4f ) ) / distance, 0.0f };
				}
			}
			if ( auto found = m.extensions.find( "KHR_materials_emissive_strength" ); found != m.extensions.end() && found->second.IsObject() && found->second.Has( "emissiveStrength" ) ) {
				const float strength = (float) found->second.Get( "emissiveStrength" ).GetNumberAsDouble();
				material.colorEmissive.x *= strength; material.colorEmissive.y *= strength; material.colorEmissive.z *= strength;
			}

			const auto mode = limen::string::lowercase( import.importer.alphaMode.empty() ? m.alphaMode : import.importer.alphaMode );
			if ( mode == "opaque" ) material.modeAlpha = 0;
			else if ( mode == "blend" ) material.modeAlpha = 1;
			else if ( mode == "mask" ) material.modeAlpha = 2;
			else LIMEN_MSG_WARNING("Invalid AlphaMode enum string specified: {}", mode);

			// extras are a material delta: base, emissive, fRoughness...; a placer's delta by index overrides it
			if ( m.extras.IsObject() ) {
				limen::graph::Importer::Material extras;
				limen::property::load( limen::graph::Importer::Material::properties(), &extras, ::jsonOf( m.extras ) );
				limen::graph::applyMaterial( material, extras, resources );
			}
		}
	}
	// load meshes
	{
		size_t masterInstanceID = 0;

		graphModel.meshes.reserve(model.meshes.size());
		resources.meshes.reserve(model.meshes.size());

		for ( auto& m : model.meshes ) {
			auto meshID = graphModel.meshes.size();
			auto keyName = graphModel.meshes.emplace_back( partName( graphModel.meshes, key + m.name, "mesh" ) );
			if ( importer.print.meshes ) {
				LIMEN_MSG_DEBUG_IN(Asset, "Mesh: {}", m.name );
			}

			auto& primitives = resources.primitives[keyName];
			auto& mesh = resources.meshes[keyName];
			
			struct {
				limen::meshgrid::Grid grid;
				float eps = std::numeric_limits<float>::epsilon();
				bool print = false;
				bool clip = true;
				bool cleanup = true;
			} meshgrid;

			struct {
				bool should = false;
				bool print = false;
				bool lods = false;
				size_t level = SIZE_MAX;
				float simplify = 1.0f;
			} meshopt;

			// the model's `grid`, overridden by the mesh's `meshes.<id>.grid`
			if ( const auto& size = import.importer.grid.size; size.x || size.y || size.z ) {
				meshgrid.grid.divisions = limen::vector::max( size, pod::Vector3ui{ 1, 1, 1 } );
				meshgrid.eps = importer.grid.epsilon;
				meshgrid.print = importer.grid.print;
				meshgrid.clip = importer.grid.clip;
				meshgrid.cleanup = importer.grid.cleanup;
			}
			if ( const auto* delta = limen::graph::meshDeltaOf( import, (int32_t) meshID ); delta && ( delta->grid.size.x || delta->grid.size.y || delta->grid.size.z ) ) {
				const auto& own = delta->grid;
				meshgrid.grid.divisions = own.size;
				if ( !std::isnan( own.epsilon ) ) meshgrid.eps = own.epsilon;
				if ( own.print != limen::property::Toggle::AUTO ) meshgrid.print = own.print == limen::property::Toggle::ON;
				if ( own.clip != limen::property::Toggle::AUTO ) meshgrid.clip = own.clip == limen::property::Toggle::ON;
				if ( own.cleanup != limen::property::Toggle::AUTO ) meshgrid.cleanup = own.cleanup == limen::property::Toggle::ON;
			}

			{
				#include "processPrimitives.inl"
			}
		}
	}
	// load skins
	{
		graphModel.skins.reserve( model.skins.size() );
		resources.skins.reserve( model.skins.size() );

		for ( auto& s : model.skins ) {
			auto skinID = graphModel.skins.size();
			auto keyName = graphModel.skins.emplace_back( partName( graphModel.skins, key + s.name, "skin" ) );
			auto& skin = resources.skins[keyName];
			if ( importer.print.skins ) {
				LIMEN_MSG_DEBUG_IN(Asset, "Skin: {}", s.name );
			}

			skin.name = s.name;			
			if ( s.inverseBindMatrices > -1 ) {
				const tinygltf::Accessor& accessor = model.accessors[s.inverseBindMatrices];
				const tinygltf::BufferView& view = model.bufferViews[accessor.bufferView];
				const tinygltf::Buffer& buffer = model.buffers[view.buffer];
				const void* dataPtr = &buffer.data[accessor.byteOffset + view.byteOffset];

				skin.inverseBindMatrices.reserve(accessor.count);
				const pod::Matrix4f* buf = static_cast<const pod::Matrix4f*>(dataPtr);
				for ( size_t i = 0; i < accessor.count; ++i ) skin.inverseBindMatrices.emplace_back( buf[i] );
			}

			skin.joints.reserve( s.joints.size() );
			for ( auto& joint : s.joints ) skin.joints.emplace_back( joint );
		}
	}
	// load animations
	{
		graphModel.animations.reserve( model.animations.size() );
		resources.animations.reserve( model.animations.size() );

		for ( auto& a : model.animations ) {
			auto animationID = graphModel.animations.size();
			auto keyName = graphModel.animations.emplace_back( partName( graphModel.animations, key + a.name, "animation" ) );
			auto& animation = resources.animations[keyName];
			if ( importer.print.animations ) {
				LIMEN_MSG_DEBUG_IN(Asset, "Animation: {}", a.name );
			}

			animation.name = a.name;

			// load samplers
			animation.samplers.reserve( a.samplers.size() );
			for ( auto& s : a.samplers ) {
				auto& sampler = animation.samplers.emplace_back();
				sampler.interpolator = s.interpolation;
				{
					const tinygltf::Accessor& accessor = model.accessors[s.input];
					const tinygltf::BufferView& view = model.bufferViews[accessor.bufferView];
					const tinygltf::Buffer& buffer = model.buffers[view.buffer];
					const void* dataPtr = &buffer.data[accessor.byteOffset + view.byteOffset];
					const float* buf = static_cast<const float*>(dataPtr);
					
					sampler.inputs.reserve( accessor.count );
					for ( size_t i = 0; i < accessor.count; ++i )
						sampler.inputs.emplace_back( buf[i] );

					for ( auto& input : sampler.inputs ) {
						if ( input < animation.start ) animation.start = input;
						else if ( input > animation.end ) animation.end = input;
					}
				}
				{
					const tinygltf::Accessor& accessor = model.accessors[s.output];
					const tinygltf::BufferView& view = model.bufferViews[accessor.bufferView];
					const tinygltf::Buffer& buffer = model.buffers[view.buffer];
					const void* dataPtr = &buffer.data[accessor.byteOffset + view.byteOffset];
					const float* buf = static_cast<const float*>(dataPtr);

					sampler.outputs.reserve( accessor.count );
					size_t components = accessor.ByteStride(view) / sizeof(float);

					for ( size_t i = 0; i < accessor.count; ++i ) {
						auto& output = sampler.outputs.emplace_back(pod::Vector4f{0, 0, 0, 0});
						for ( size_t j = 0; j < components; ++j ) {
							output[j] = buf[i * components + j];
						}
					}
				}
			}

			// load channels
			animation.channels.reserve( a.channels.size() );
			for ( auto& c : a.channels ) {
				auto& channel = animation.channels.emplace_back();
				channel.path = c.target_path;
				channel.sampler = c.sampler;
				channel.node = c.target_node;
			}
		}
	}
	// load node information/meshes
	{
		const auto& scene = model.scenes[model.defaultScene > -1 ? model.defaultScene : 0];
		graphModel.nodes.resize( model.nodes.size() );
		graphModel.root.children.reserve( scene.nodes.size() );
		for ( auto i : scene.nodes ) {
			size_t childIndex = loadNode( model, import, graphModel, i, -1 );
			graphModel.root.children.emplace_back(childIndex);
		}
		::describeJointsOutside( model, import, graphModel, scene );
		::describeSpringBones( model, import );
	}
	// generate atlas
	if ( import.importer.atlas ) {
		auto atlasName = filename + "/" + "atlas";
		auto& atlas = import.atlases[atlasName];
		auto atlasImageIndex = graphModel.images.size();
		auto atlasTextureIndex = graphModel.textures.size();
	
		for ( auto& keyName : graphModel.images ) limen::atlas::add( atlas, resources.images[keyName].data );
		limen::atlas::generate( atlas );

		for ( auto& keyName : graphModel.images ) {
			auto& texture = resources.textures[keyName];
			if ( texture.index < 0 ) continue;
			auto& image = resources.images[keyName].data;

			const auto& hash = limen::image::hash( image );
			auto min = limen::atlas::mapUv( atlas, {0, 0}, hash );
			auto max = limen::atlas::mapUv( atlas, {1, 1}, hash );
			
			texture.lerp = pod::Vector4f{ min.x, min.y, max.x, max.y, };
			texture.index = atlasImageIndex;
		}

		{
			graphModel.images.emplace_back(atlasName);
			auto& image = resources.images[atlasName].data;
			image = atlas.image;

			graphModel.textures.emplace_back(atlasName);
			auto& texture = resources.textures[atlasName];
			texture.index = atlasImageIndex;
		}
	}

	limen::graph::postprocess( import );
}
// read as a graph by limen::graph::load and the asset system
static limen::StaticInitialization gltfGraphReader( []{ limen::graph::registerReader( { "glb", "gltf" }, []( limen::graph::ImportContext& import, const limen::stl::string& filename ) { ext::gltf::load( import, filename ); } ); } );
// one image of a file: `model.glb#image/<index or name>`, flipped unless `#image/<n>/unflipped`
// registered after the graph reader, so a model without a selector is still a graph
static limen::StaticInitialization gltfImageLoader( []{
	limen::asset::registerLoader<pod::Image>( limen::asset::Type::IMAGE, { "glb", "gltf" }, []( pod::Image& image, limen::asset::Payload& payload ) {
		const auto parts = limen::string::split( payload.selector, "/" );
		if ( parts.size() < 2 || parts[0] != "image" ) return false;
		tinygltf::Model model;
		if ( !::openModel( model, payload.filename ) ) return false;
		int index = -1;
		for ( size_t n = 0; n < model.images.size() && index < 0; ++n ) if ( model.images[n].name == parts[1] ) index = (int) n;
		if ( index < 0 && !parts[1].empty() && std::all_of( parts[1].begin(), parts[1].end(), ::isdigit ) ) index = std::stoi( parts[1] );
		if ( index < 0 || index >= (int) model.images.size() || model.images[index].image.empty() ) return false;
		::toImage( model.images[index], image, !( parts.size() > 2 && parts[2] == "unflipped" ) );
		return true;
	} );
} );
#endif