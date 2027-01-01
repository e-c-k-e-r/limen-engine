// the console's `materials`: what each material draws with, and which have nothing
#include <limen/engine/graph/graph.h>
#include <limen/engine/graph/animated.h>
#include <limen/engine/scene/settings.h>
#include <limen/engine/graph/residency.h>
#include <limen/engine/scene/scene.h>
#include <limen/utils/io/console.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/vector.h>
#include <limen/utils/time/time.h>
#include <limen/ext/json/json.h>
#include <limen/engine/ext.h>

#include <algorithm>
#include <sstream>

namespace {
	// "<image key> WxH" for a texture place, or why it has none
	limen::stl::string describeTexture( const limen::graph::Resources& resources, const limen::graph::TextureSlots& slots, int32_t place, bool& problem ) {
		if ( place < 0 ) return "-";
		const auto key = limen::graph::imageOf( resources, slots, place, false );
		if ( key.empty() ) { problem = true; return "NO IMAGE (place " + std::to_string( place ) + ")"; }
		// shader arrays are `engine.scenes.textures.max.2D` long, an image past it draws as the empty white texture
		const size_t limit = limen::scene::settings.max.textures2D;
		const size_t slot = size_t( std::find( slots.flat.begin(), slots.flat.end(), key ) - slots.flat.begin() );
		if ( slot >= limit ) problem = true;
		const limen::stl::string where = " [slot " + std::to_string( slot ) + ( slot >= limit ? ", PAST THE " + std::to_string( limit ) + " THE SHADERS HAVE" : "" ) + "]";
		auto it = resources.images.map.find( key );
		if ( it == resources.images.map.end() ) { problem = true; return key + " (not in the registry)"; }
		const auto size = it->second.data.size;
		// an animated one's frames, its image the one it shows now
		limen::stl::string animated;
		if ( const auto* animation = limen::graph::animationOf( limen::graph::ofCurrentScene<limen::graph::TextureAnimations>(), resources.textures.keys[place] ) ) {
			animated = FMT_FORMAT( " (animated: {} frames of {} s, {} to {}", animation->frames.size(), animation->seconds, animation->frames.front(), animation->frames.back() );
			if ( animation->scroll.x != 0.0f || animation->scroll.y != 0.0f ) animated += FMT_FORMAT( ", scrolled {} {} a second", animation->scroll.x, animation->scroll.y );
			animated += ")";
		}
		if ( it->second.data.pixels.empty() ) return key + where + " (no pixels here: not read, or streamed)" + animated;
		return key + " " + std::to_string( size.x ) + "x" + std::to_string( size.y ) + where + animated;
	}
	// `materials draws <graph name part>`: material each draw of matching graphs is given
	limen::stl::string draws( const limen::stl::string& filter ) {
		const auto slots = limen::graph::textureSlots( limen::graph::ofCurrentScene<limen::graph::Resources>() );
		limen::string::Builder out;
		for ( auto* entity : limen::scene::current().getGraph() ) {
			if ( !entity->hasComponent<limen::graph::Instance>() ) continue;
			const auto& model = limen::graph::modelOf( *entity );
			if ( model.uri.find( filter ) == limen::stl::string::npos ) continue;
			auto& own = limen::graph::ofHolder<limen::graph::Resources>( *entity );
			for ( const auto& node : model.nodes ) {
				if ( node.mesh < 0 || node.mesh >= (int32_t) model.meshes.size() ) continue;
				auto it = own.primitives.map.find( model.meshes[node.mesh] );
				if ( it == own.primitives.map.end() ) continue;
				for ( size_t d = 0; d < it->second.size(); ++d ) {
					const int32_t place = it->second[d].instance.materialID;
					bool problem = false;
					limen::stl::string name = "(none)", albedo = "-";
					if ( 0 <= place && place < (int32_t) own.materials.keys.size() ) {
						name = own.materials.keys[place];
						auto m = own.materials.map.find( name );
						if ( m != own.materials.map.end() ) albedo = describeTexture( own, slots, m->second.indexAlbedo, problem );
					}
					out << model.uri << " node " << limen::graph::nameOf( model, (int32_t) ( &node - model.nodes.data() ) ) << " draw " << d << " (" << it->second[d].drawCommand.indices << " indices): material place " << place << " " << name << ", albedo " << albedo << "\n";
				}
			}
		}
		return out.str();
	}
	limen::stl::string materials( const limen::stl::vector<limen::stl::string>& arguments ) {
		if ( arguments.size() >= 2 && arguments[0] == "draws" ) return draws( arguments[1] );
		const auto& resources = limen::graph::ofCurrentScene<limen::graph::Resources>();
		const auto slots = limen::graph::textureSlots( resources );
		const limen::stl::string filter = arguments.empty() ? limen::stl::string() : arguments[0];
		limen::string::Builder out;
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
			const auto detail = describeTexture( resources, slots, material.indexDetail, problem );
			const bool empty = material.indexAlbedo < 0;
			untextured += empty; problems += problem;
			if ( filter.empty() ? !problem : name.find( filter ) == limen::stl::string::npos ) continue;
			out << "#" << place << " " << name << ": albedo " << albedo << ", normal " << normal;
			if ( 0 <= material.indexEmissive ) out << ", emissive " << emissive;
			if ( 0 <= material.indexOcclusion ) out << ", occlusion " << occlusion;
			if ( 0 <= material.indexMask ) out << ", mask " << mask;
			if ( 0 <= material.indexBlendAlbedo ) out << ", blend " << blendAlbedo;
			if ( 0 <= material.indexBlendNormal ) out << ", blend normal " << blendNormal;
			if ( 0 <= material.indexDetail ) {
				out << ", detail " << detail;
				if ( material.flags & pod::Material::Flags::DETAIL_AT_ST ) out << " at st"; else out << " x" << material.factorDetailScale;
				out << " by " << material.factorDetail << " mode " << material.modeDetail;
			}
			out << ( empty ? "  [no albedo: it draws as its colour]" : "" ) << ( problem ? "  [PROBLEM]" : "" );
			if ( !filter.empty() ) out << "\n    colour " << material.colorBase[0] << " " << material.colorBase[1] << " " << material.colorBase[2] << " " << material.colorBase[3] << ", metallic " << material.factorMetallic << ", roughness " << material.factorRoughness << ", occlusion " << material.factorOcclusion << ", alpha mode " << (int) material.modeAlpha << ( ( material.flags & pod::Material::Flags::UNLIT ) ? " unlit" : "" ) << " cutoff " << material.factorAlphaCutoff << ", cull " << (int) material.modeCull << ", emissive colour " << material.colorEmissive[0] << " " << material.colorEmissive[1] << " " << material.colorEmissive[2] << ", transmission " << material.factorTransmission << ", cubemap " << material.indexCubemap << ", mr " << material.indexMetallicRoughness
				<< ( ( material.flags & pod::Material::Flags::TINTED_REFLECTION ) ? FMT_FORMAT( ", reflects its cube map at {:.3g} {:.3g} {:.3g} contrast {:.3g}", material.colorReflection[0], material.colorReflection[1], material.colorReflection[2], material.colorReflection[3] ) : limen::stl::string() )
				<< ( material.colorLight[0] + material.colorLight[1] + material.colorLight[2] > 0.0f ? FMT_FORMAT( ", a light of {:.3g} {:.3g} {:.3g}", material.colorLight[0], material.colorLight[1], material.colorLight[2] ) : limen::stl::string() )
				<< ", masks: blend " << limen::graph::maskName( material.maskBlend ) << ", tint " << limen::graph::maskName( material.maskTint ) << ", reflection " << limen::graph::maskName( material.maskReflection ) << ", glow " << limen::graph::maskName( material.maskGlow );
			out << "\n";
		}
		out << slots.flat.size() << " 2D image slots (the shaders have " << limen::scene::settings.max.textures2D << "), " << total << " materials, " << problems << " with a texture that has no image, " << untextured << " with no albedo texture\n";
		return out.str();
	}
	static limen::init::Registration MaterialsCommand( []{
		limen::console::registerCommand( "materials", "The scene's materials: `materials` (the ones whose texture has no image), `materials <part of a name>` (those, all of what they draw with)", []( const limen::stl::vector<limen::stl::string>& arguments ) -> limen::stl::string { return materials( arguments ); });
	});
}
