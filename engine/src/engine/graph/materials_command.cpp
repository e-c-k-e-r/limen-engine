// the console's `materials`: what each material draws with, and which have nothing
#include <uf/engine/graph/graph.h>
#include <uf/engine/scene/settings.h>
#include <uf/engine/graph/residency.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/io/console.h>
#include <uf/utils/memory/string.h>
#include <uf/utils/memory/vector.h>
#include <uf/utils/time/time.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/engine/ext.h>

#include <algorithm>
#include <sstream>

namespace {
	// "<image key> WxH" for a texture place, or why it has none
	uf::stl::string describeTexture( const uf::graph::Resources& resources, const uf::graph::TextureSlots& slots, int32_t place, bool& problem ) {
		if ( place < 0 ) return "-";
		const auto key = uf::graph::imageOf( resources, slots, place, false );
		if ( key.empty() ) { problem = true; return "NO IMAGE (place " + std::to_string( place ) + ")"; }
		// shader arrays are `engine.scenes.textures.max.2D` long, an image past it draws as the empty (white) texture
		const size_t limit = uf::scene::settings.max.textures2D;
		const size_t slot = size_t( std::find( slots.flat.begin(), slots.flat.end(), key ) - slots.flat.begin() );
		if ( slot >= limit ) problem = true;
		const uf::stl::string where = " [slot " + std::to_string( slot ) + ( slot >= limit ? ", PAST THE " + std::to_string( limit ) + " THE SHADERS HAVE" : "" ) + "]";
		auto it = resources.images.map.find( key );
		if ( it == resources.images.map.end() ) { problem = true; return key + " (not in the registry)"; }
		const auto size = it->second.data.getDimensions();
		if ( it->second.data.getPixels().empty() ) return key + where + " (no pixels here: not read, or streamed)";
		return key + " " + std::to_string( size.x ) + "x" + std::to_string( size.y ) + where;
	}
	// `materials draws <graph name part>`: material each draw of matching graphs is given
	uf::stl::string draws( const uf::stl::string& filter ) {
		const auto slots = uf::graph::textureSlots( uf::graph::ofCurrentScene<uf::graph::Resources>() );
		std::ostringstream out;
		for ( auto* entity : uf::scene::getCurrentScene().getGraph() ) {
			if ( !entity->hasComponent<pod::Graph>() ) continue;
			auto& graph = entity->getComponent<pod::Graph>();
			if ( graph.name.find( filter ) == uf::stl::string::npos ) continue;
			auto& own = uf::graph::ofGraph<uf::graph::Resources>( graph );
			const auto& model = *graph.model;
			for ( const auto& node : model.nodes ) {
				if ( node.mesh < 0 || node.mesh >= (int32_t) model.primitives.size() ) continue;
				auto it = own.primitives.map.find( model.primitives[node.mesh] );
				if ( it == own.primitives.map.end() ) continue;
				for ( size_t d = 0; d < it->second.size(); ++d ) {
					const int32_t place = it->second[d].instance.materialID;
					bool problem = false;
					uf::stl::string name = "(none)", albedo = "-";
					if ( 0 <= place && place < (int32_t) own.materials.keys.size() ) {
						name = own.materials.keys[place];
						auto m = own.materials.map.find( name );
						if ( m != own.materials.map.end() ) albedo = describeTexture( own, slots, m->second.indexAlbedo, problem );
					}
					out << graph.name << " node " << uf::graph::nameOf( graph, (int32_t) ( &node - model.nodes.data() ) ) << " draw " << d << " (" << it->second[d].drawCommand.indices << " indices): material place " << place << " " << name << ", albedo " << albedo << "\n";
				}
			}
		}
		return out.str();
	}
	uf::stl::string materials( const uf::stl::vector<uf::stl::string>& arguments ) {
		if ( arguments.size() >= 2 && arguments[0] == "draws" ) return draws( arguments[1] );
		const auto& resources = uf::graph::ofCurrentScene<uf::graph::Resources>();
		const auto slots = uf::graph::textureSlots( resources );
		const uf::stl::string filter = arguments.empty() ? uf::stl::string() : arguments[0];
		std::ostringstream out;
		size_t total = 0, problems = 0, untextured = 0;
		for ( size_t place = 0; place < resources.materials.keys.size(); ++place ) {
			auto& name = resources.materials.keys[place];
			auto it = resources.materials.map.find( name );
			if ( it == resources.materials.map.end() ) continue; // a hole of the list
			++total;
			const auto& material = it->second;
			bool problem = false;
			const auto albedo = describeTexture( resources, slots, material.indexAlbedo, problem );
			const auto normal = describeTexture( resources, slots, material.indexNormal, problem );
			const auto emissive = describeTexture( resources, slots, material.indexEmissive, problem );
			const auto occlusion = describeTexture( resources, slots, material.indexOcclusion, problem );
			const auto mask = describeTexture( resources, slots, material.indexMask, problem );
			const auto blendAlbedo = describeTexture( resources, slots, material.indexBlendAlbedo, problem );
			const auto blendNormal = describeTexture( resources, slots, material.indexBlendNormal, problem );
			const bool empty = material.indexAlbedo < 0;
			untextured += empty; problems += problem;
			if ( filter.empty() ? !problem : name.find( filter ) == uf::stl::string::npos ) continue;
			out << "#" << place << " " << name << ": albedo " << albedo << ", normal " << normal;
			if ( 0 <= material.indexEmissive ) out << ", emissive " << emissive;
			if ( 0 <= material.indexOcclusion ) out << ", occlusion " << occlusion;
			if ( 0 <= material.indexMask ) out << ", mask " << mask;
			if ( 0 <= material.indexBlendAlbedo ) out << ", blend " << blendAlbedo;
			if ( 0 <= material.indexBlendNormal ) out << ", blend normal " << blendNormal;
			out << ( empty ? "  [no albedo: it draws as its colour]" : "" ) << ( problem ? "  [PROBLEM]" : "" );
			if ( !filter.empty() ) out << "\n    colour " << material.colorBase[0] << " " << material.colorBase[1] << " " << material.colorBase[2] << " " << material.colorBase[3] << ", metallic " << material.factorMetallic << ", roughness " << material.factorRoughness << ", occlusion " << material.factorOcclusion << ", alpha mode " << (int) material.modeAlpha << " cutoff " << material.factorAlphaCutoff << ", cull " << (int) material.modeCull << ", emissive colour " << material.colorEmissive[0] << " " << material.colorEmissive[1] << " " << material.colorEmissive[2] << ", transmission " << material.factorTransmission << ", cubemap " << material.indexCubemap << ", mr " << material.indexMetallicRoughness
				<< ", masks: blend " << uf::graph::maskName( material.maskBlend ) << ", tint " << uf::graph::maskName( material.maskTint ) << ", reflection " << uf::graph::maskName( material.maskReflection ) << ", glow " << uf::graph::maskName( material.maskGlow );
			out << "\n";
		}
		out << slots.flat.size() << " 2D image slots (the shaders have " << uf::scene::settings.max.textures2D << "), " << total << " materials, " << problems << " with a texture that has no image, " << untextured << " with no albedo texture\n";
		return out.str();
	}
	static uf::StaticInitialization MaterialsCommand( []{
		uf::console::registerCommand( "materials", "The scene's materials: `materials` (the ones whose texture has no image), `materials <part of a name>` (those, all of what they draw with)", []( const uf::stl::vector<uf::stl::string>& arguments ) -> uf::stl::string { return materials( arguments ); });
	});
}
