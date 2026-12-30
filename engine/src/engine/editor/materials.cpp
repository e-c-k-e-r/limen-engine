#include "common.h"

#if LIMEN_USE_IMGUI
// the Materials page: the selection's materials and material assets
namespace limen::editor::internal {
	// the Materials tab: the selection's materials, all of a model's or a node mesh's, editable live
	// a model's own material saves as a graph delta (`materials.<index>`, applied over it at load); a standalone material asset, shared by every model using it,
	// is written into its pack by its button, since a delta on one model would change them all
	struct MaterialField { const char* tag; const char* title; int kind; size_t offset; }; // kind: 0 number, 1 colour, 2 emissive colour, 3 alpha mode, 4 mask source
	const MaterialField MATERIAL_FIELDS[] = {
		{ "base", "Colour", 1, offsetof( pod::Material, colorBase ) },
		{ "emissive", "Emissive", 2, offsetof( pod::Material, colorEmissive ) },
		{ "fMetallic", "Metallic", 0, offsetof( pod::Material, factorMetallic ) },
		{ "fRoughness", "Roughness", 0, offsetof( pod::Material, factorRoughness ) },
		{ "fOcclusion", "Occlusion", 0, offsetof( pod::Material, factorOcclusion ) },
		{ "modeAlpha", "Alpha", 3, offsetof( pod::Material, modeAlpha ) },
		{ "fAlphaCutoff", "Alpha cutoff", 0, offsetof( pod::Material, factorAlphaCutoff ) },
		{ "fTransmission", "Transmission", 0, offsetof( pod::Material, factorTransmission ) },
		{ "fIor", "IOR", 0, offsetof( pod::Material, factorIor ) },
		{ "fThickness", "Thickness", 0, offsetof( pod::Material, factorThickness ) },
		{ "fDetailScale", "Detail scale", 0, offsetof( pod::Material, factorDetailScale ) },
		{ "fDetail", "Detail", 0, offsetof( pod::Material, factorDetail ) },
		{ "mBlend", "Blend where", 4, offsetof( pod::Material, maskBlend ) },
		{ "mTint", "Tint where", 4, offsetof( pod::Material, maskTint ) },
		{ "mReflection", "Reflection where", 4, offsetof( pod::Material, maskReflection ) },
		{ "mGlow", "Glow where", 4, offsetof( pod::Material, maskGlow ) },
	};
	// mask sources in pod::Material::Mask order
	const char* const MASK_ITEMS = R"({ "kind": "dropdown", "dock": "fill", "items": [ "everywhere", "mask red", "mask green", "mask blue", "mask alpha", "albedo alpha", "normal alpha" ], "tooltip": "Everywhere, or by a mask, albedo or normal channel" })";
	struct { size_t uid = 0; size_t revision = 0; size_t asset = 0; } materialsFor;
	// the entity owning the graph (itself, or the model it is a node of); fills the material keys
	limen::Object* materialsOf( limen::Object& entity, limen::stl::vector<limen::stl::string>& keys ) {
		keys.clear();
		if ( limen::graph::instanceOf( entity ) ) {
			for ( const auto& key : limen::graph::modelOf( entity ).materials ) if ( std::find( keys.begin(), keys.end(), key ) == keys.end() ) keys.emplace_back( key );
			return &entity;
		}
		limen::Object* owner = NULL;
		int32_t index = -1;
		if ( !::nodeOf( entity, owner, index ) || !owner ) return NULL;
		const auto& model = limen::graph::modelOf( *owner );
		const auto& node = model.nodes[index];
		if ( node.mesh < 0 || node.mesh >= (int32_t) model.meshes.size() ) return owner;
		auto& resources = limen::graph::ofHolder<limen::graph::Resources>( *owner );
		auto it = resources.primitives.map.find( model.meshes[node.mesh] );
		if ( it == resources.primitives.map.end() ) return owner;
		for ( const auto& primitive : it->second ) {
			const auto id = primitive.instance.materialID;
			if ( id < 0 || id >= (int32_t) resources.materials.keys.size() ) continue;
			const auto& key = resources.materials.keys[id];
			if ( std::find( keys.begin(), keys.end(), key ) == keys.end() ) keys.emplace_back( key );
		}
		return owner;
	}
	// a model material's index in its graph, its delta's key in `graph.materials`; -1 if the graph doesn't own it
	int32_t materialIndex( limen::Object& owner, const limen::stl::string& key ) {
		const auto& materials = limen::graph::modelOf( owner ).materials;
		const auto found = std::find( materials.begin(), materials.end(), key );
		return found == materials.end() ? -1 : (int32_t) ( found - materials.begin() );
	}
	// the alpha modes by name, as a material delta says them, in the Alpha dropdown's order after "default"
	const char* const ALPHA_NAMES[] = { "opaque", "blend", "mask", "emissive", "additive" };
	// whether another instance in the scene draws with a material
	bool drawnByOthers( const limen::Object& owner, const limen::stl::string& key ) {
		bool others = false;
		limen::scene::current().process( [&]( limen::Entity* e ) {
			if ( others || e == (const limen::Entity*) &owner || !limen::graph::instanceOf( e->as<limen::Object>() ) ) return;
			const auto& materials = limen::graph::modelOf( e->as<limen::Object>() ).materials;
			others = std::find( materials.begin(), materials.end(), key ) != materials.end();
		} );
		const auto& scene = limen::scene::current();
		if ( !others && (const limen::Entity*) &scene != (const limen::Entity*) &owner && limen::graph::instanceOf( scene ) ) { const auto& materials = limen::graph::modelOf( scene ).materials; others = std::find( materials.begin(), materials.end(), key ) != materials.end(); }
		return others;
	}
	// a model material's field set in its graph's `materials` delta; its instance is made again with it once let go (a material it changed is its own), and
	// one only it draws with shows the change at once
	void materialChanged( size_t ownerUid, const limen::stl::string& key, const MaterialField& field, const ext::json::Value& value ) {
		auto* owner = ::inScene( ownerUid );
		if ( !owner || !limen::graph::instanceOf( *owner ) ) return;
		auto& resources = limen::graph::ofHolder<limen::graph::Resources>( *owner );
		auto it = resources.materials.map.find( key );
		if ( it == resources.materials.map.end() ) return;
		// a standalone material asset: changed in place, written into its pack by its button
		if ( key.find( "://" ) != limen::stl::string::npos ) {
			auto* bytes = (uint8_t*) &it->second + field.offset;
			if ( field.kind == 0 ) *(float*) bytes = value.as<float>( *(float*) bytes );
			else if ( field.kind == 3 ) *(int32_t*) bytes = value.as<int32_t>( 0 ) - 1; // item 0 is "default": -1
			else if ( field.kind == 4 ) *(int32_t*) bytes = std::clamp( value.as<int32_t>( 0 ), 0, 6 );
			else { auto& colour = *(pod::Vector4f*) bytes; colour = limen::vector::decode( value, colour ); }
			limen::graph::touch( limen::graph::ofHolder<limen::graph::Drawn>( *owner ) ); // re-uploaded next frame
			return;
		}
		const auto index = ::materialIndex( *owner, key );
		if ( index < 0 ) return; // drawn with but not the graph's own: not saved
		// its delta's field as `graph.materials` says it: a factor, a colour, an alpha mode or a mask source by name
		ext::json::Value deltaValue = value;
		if ( field.kind == 3 ) { const auto item = value.as<int32_t>( 0 ); deltaValue = limen::stl::string( item >= 1 && item <= (int32_t) std::size( ::ALPHA_NAMES ) ? ::ALPHA_NAMES[item - 1] : "" ); } // "default": unset
		else if ( field.kind == 4 ) deltaValue = limen::stl::string( limen::graph::maskName( std::clamp( value.as<int32_t>( 0 ), 0, 6 ) ) );
		// one change per drag, as with inspector fields; syncInspector commits it on release
		if ( !::open || ::pending.key != ::keyOf( *owner ) ) ::begin( *owner, NULL );
		if ( !::assign( *owner, { "metadata", "graph", "materials", FMT_FORMAT( "{}", index ), field.tag }, deltaValue ) || ::drawnByOthers( *owner, key ) ) return;
		const auto* importer = owner->getComponentPointer<limen::graph::Importer>();
		if ( !importer ) return;
		const auto part = importer->parts.materials.find( FMT_FORMAT( "{}", index ) );
		if ( part == importer->parts.materials.end() ) return;
		limen::graph::applyMaterial( it->second, part->second, resources );
		limen::graph::useImages( resources ); // (an image it now draws as a colour, or no longer does, made again at that)
		limen::graph::touch( limen::graph::ofHolder<limen::graph::Drawn>( *owner ) ); // re-uploaded next frame
	}
	// the material asset open in the material editor (the Materials tab's first section, `editor material`): a pack or folder, or a bare image to make one from
	// holds its slot images, fields and world texture size (pack.json `size`) until written
	struct {
		limen::stl::string path; // where it was read from; a bare image's material is written beside it as <stem>.pack
		pod::Material material;
		limen::stl::vector<std::pair<limen::stl::string, limen::stl::string>> slots; // slot -> image file, loose or in a pack
		pod::Vector2f size = { 1, 1 };
		bool unsaved = false, image = false;
	} materialAsset;
	size_t materialAssetRevision = 0; // the Materials tab rebuilds when this changes
	bool isImageFile( const limen::stl::string& path ) {
		const auto extension = limen::string::lowercase( limen::io::extension( path, -1 ) );
		return extension == "png" || extension == "jpg" || extension == "jpeg" || extension == "tga";
	}
	limen::stl::string materialAssetStatus() {
		const auto& a = ::materialAsset;
		if ( a.path.empty() ) return "no material open (editor material open <path>, or a double click on one of the Build tab's materials)";
		const auto& m = a.material;
		limen::stl::string out = FMT_FORMAT( "{}{}{}: size {:.4g},{:.4g} m", a.path, a.image ? " (an image: written as a material beside it)" : "", a.unsaved ? " (unsaved)" : "", a.size.x, a.size.y );
		for ( const auto& [ slot, file ] : a.slots ) out += FMT_FORMAT( "\n  map.{} = {}", slot, file );
		out += FMT_FORMAT( "\n  base = {:.3g},{:.3g},{:.3g},{:.3g}, emissive = {:.3g},{:.3g},{:.3g}, fMetallic = {:.3g}, fRoughness = {:.3g}, modeAlpha = {}, mTint = {}, mReflection = {}, mGlow = {}", m.colorBase.x, m.colorBase.y, m.colorBase.z, m.colorBase.w, m.colorEmissive.x, m.colorEmissive.y, m.colorEmissive.z, m.factorMetallic, m.factorRoughness, m.modeAlpha, limen::graph::maskName( m.maskTint ), limen::graph::maskName( m.maskReflection ), limen::graph::maskName( m.maskGlow ) );
		return out;
	}
	limen::stl::string openMaterialAsset( const limen::stl::string& path ) {
		auto& a = ::materialAsset;
		a = {};
		++::materialAssetRevision;
		limen::stl::vector<limen::graph::MaterialSlot> found;
		if ( !limen::graph::readMaterial( path, a.material, found ) ) return FMT_FORMAT( "error: {} is not a material (a pack or a folder of one, or an image)", path );
		a.path = path;
		for ( const auto& slot : found ) a.slots.emplace_back( slot.slot, slot.filename );
		a.size = limen::graph::materialSize( path );
		a.image = ::isImageFile( path );
		return ::materialAssetStatus();
	}
	// sets `map.<slot>=<image>` (none clears it), `size=<m>` or `<u>,<v>`, or a field by its tag (base=r,g,b[,a], fRoughness=0.5, ...;
	// modeAlpha by name: default, opaque, blend, mask, emissive, additive)
	limen::stl::string setMaterialAsset( const limen::stl::string& key, const limen::stl::string& value ) {
		auto& a = ::materialAsset;
		if ( a.path.empty() ) return "error: " + ::materialAssetStatus();
		limen::stl::vector<float> numbers;
		for ( const auto& part : limen::string::split( value, "," ) ) numbers.emplace_back( (float) std::atof( part.c_str() ) );
		if ( key.starts_with( "map." ) ) {
			const auto slot = key.substr( 4 );
			const auto& textures = limen::graph::materialTextures();
			if ( std::find_if( textures.begin(), textures.end(), [&]( const auto& t ) { return slot == t.name; } ) == textures.end() ) return FMT_FORMAT( "error: no slot {} (albedo, normal, emissive, occlusion, metallicRoughness, transmission, mask, blendAlbedo, blendNormal)", slot );
			if ( !value.empty() && value != "none" && !limen::vfs::exists( value ) ) return FMT_FORMAT( "error: {} is not there", value );
			a.slots.erase( std::remove_if( a.slots.begin(), a.slots.end(), [&]( const auto& s ) { return s.first == slot; } ), a.slots.end() );
			if ( !value.empty() && value != "none" ) a.slots.emplace_back( slot, value );
		} else if ( key == "size" ) {
			if ( numbers.empty() || !( numbers[0] > 0 ) || ( numbers.size() > 1 && !( numbers[1] > 0 ) ) ) return "error: a size is metres a repeat, more than 0 (<m> or <u>,<v>)";
			a.size = { numbers[0], numbers.size() > 1 ? numbers[1] : numbers[0] };
		} else {
			const MaterialField* field = NULL;
			for ( const auto& f : ::MATERIAL_FIELDS ) if ( key == f.tag ) field = &f;
			if ( !field ) return FMT_FORMAT( "error: {} is none of a material's (map.<slot>, size, or a field: base, emissive, fMetallic, fRoughness, fOcclusion, modeAlpha, fAlphaCutoff, fTransmission, fIor, fThickness, fDetailScale, fDetail, mBlend, mTint, mReflection, mGlow)", key );
			auto* bytes = (uint8_t*) &a.material + field->offset;
			if ( field->kind == 0 ) { if ( numbers.empty() ) return FMT_FORMAT( "error: {} is a number", key ); *(float*) bytes = numbers[0]; }
			else if ( field->kind == 3 ) {
				const char* modes[] = { "default", "opaque", "blend", "mask", "emissive", "additive" };
				int32_t mode = -2;
				for ( int32_t i = 0; i < 6; ++i ) if ( value == modes[i] ) mode = i - 1;
				if ( mode == -2 && !numbers.empty() ) mode = (int32_t) numbers[0];
				*(int32_t*) bytes = std::clamp( mode, -1, 4 );
			} else if ( field->kind == 4 ) {
				int32_t from = limen::graph::maskFrom( value );
				if ( from < 0 && !numbers.empty() && value.find_first_not_of( "0123456789" ) == limen::stl::string::npos ) from = (int32_t) numbers[0];
				if ( from < 0 || from > 6 ) return FMT_FORMAT( "error: {} is where a mask is read from: none, mask.r, mask.g, mask.b, mask.a, albedo.a, normal.a", key );
				*(int32_t*) bytes = from;
			} else {
				auto& colour = *(pod::Vector4f*) bytes;
				for ( size_t i = 0; i < numbers.size() && i < 4; ++i ) colour[i] = numbers[i];
			}
		}
		a.unsaved = true;
		++::materialAssetRevision;
		return ::materialAssetStatus();
	}
	// writes it to `to`, else where it was read from (a bare image's as <stem>.pack beside it), reading slot images now, even ones in the pack it overwrites;
	// then reopens it from there
	limen::stl::string writeMaterialAsset( limen::stl::string to ) {
		auto& a = ::materialAsset;
		if ( a.path.empty() ) return "error: " + ::materialAssetStatus();
		if ( to.empty() ) to = a.image ? limen::io::directory( a.path ) + ( limen::io::directory( a.path ).ends_with( "/" ) ? "" : "/" ) + limen::io::basename( a.path ) + LIMEN_PACK_SUFFIX : a.path;
		limen::stl::vector<pod::Image> images;
		images.reserve( a.slots.size() );
		limen::stl::vector<std::pair<limen::stl::string, const pod::Image*>> slots;
		for ( const auto& [ slot, file ] : a.slots ) {
			limen::stl::vector<uint8_t> bytes;
			auto& image = images.emplace_back();
			if ( !limen::vfs::read( file, bytes ) || !limen::image::open( image, bytes, limen::io::extension( file, -1 ), false ) ) return FMT_FORMAT( "error: {} (its {}) could not be read", file, slot );
			slots.emplace_back( slot, &image );
		}
		if ( !limen::graph::writeMaterial( to, a.material, slots, a.size ) ) return FMT_FORMAT( "error: {} could not be written", to );
		::openMaterialAsset( to );
		return FMT_FORMAT( "wrote {}", to );
	}
	// a new material asset: white and rough, with `settings` applied as key=value, then written
	limen::stl::string newMaterialAsset( const limen::stl::string& to, const limen::stl::vector<limen::stl::string>& settings ) {
		auto& a = ::materialAsset;
		a = {};
		++::materialAssetRevision;
		a.path = to;
		a.material.colorBase = { 1, 1, 1, 1 };
		a.material.factorRoughness = 0.9f;
		for ( const auto& line : settings ) {
			const auto at = line.find( '=' );
			if ( at == limen::stl::string::npos ) return FMT_FORMAT( "error: {} is not key=value", line );
			const auto result = ::setMaterialAsset( line.substr( 0, at ), line.substr( at + 1 ) );
			if ( result.starts_with( "error" ) ) return result;
		}
		return ::writeMaterialAsset( to );
	}
	// its section atop the Materials tab: slots (set from the image chosen among the Build tab's materials, or cleared), size, fields, and Write
	void materialAssetSection( limen::gui::Panel& list ) {
		auto& a = ::materialAsset;
		if ( a.path.empty() ) return;
		auto* section = (limen::gui::Section*) ::addPanel( list, R"({ "kind": "section", "padding": [ 8, 3, 0, 3 ], "margin": [ 0, 0, 0, 8 ] })" );
		section->title = FMT_FORMAT( "Material: {}{}", limen::io::filename( a.path ), a.unsaved ? " *" : "" );
		auto* about = ::addPanel( *section, R"({ "kind": "label", "dock": "top", "wrap": true, "textColor": [ 0.55, 0.57, 0.62, 1 ], "margin": [ 0, 0, 0, 4 ] })" );
		( (limen::gui::Label*) about )->text = a.image ? FMT_FORMAT( "{}\nan image: written as a material beside it", a.path ) : a.path;
		const auto chosenImage = []() -> limen::stl::string {
			return ::isImageFile( ::mapper.material ) ? ::mapper.material : limen::stl::string( "" ); // the image chosen among the Build tab's materials
		};
		for ( const auto& texture : limen::graph::materialTextures() ) {
			const char* slot = texture.name;
			auto* row = ::addPanel( *section, R"({ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ] })" );
			auto* label = ::addPanel( *row, R"({ "kind": "label", "dock": "left", "width": "38%", "clip": true })" );
			( (limen::gui::Label*) label )->text = slot;
			limen::stl::string file;
			for ( const auto& [ s, f ] : a.slots ) if ( s == slot ) file = f;
			auto* clear = ::addPanel( *row, R"({ "kind": "button", "text": "x", "dock": "right", "width": 26, "tooltip": "No image" })" );
			const limen::stl::string name = slot;
			clear->on( "click", [name]( limen::gui::Panel&, const limen::gui::Event& ) { ::saveStatus = ::setMaterialAsset( "map." + name, "none" ); } );
			auto* use = ::addPanel( *row, R"({ "kind": "button", "dock": "fill", "clip": true, "tooltip": "The image chosen among the Build tab's materials" })" );
			( (limen::gui::Button*) use )->text = file.empty() ? limen::stl::string( "(none)" ) : limen::io::filename( file );
			use->on( "click", [name, chosenImage]( limen::gui::Panel&, const limen::gui::Event& ) {
				const auto image = chosenImage();
				::saveStatus = image.empty() ? "error: choose an image among the Build tab's materials first" : ::setMaterialAsset( "map." + name, image );
			} );
		}
		{
			auto* row = ::addPanel( *section, R"({ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ] })" );
			auto* label = ::addPanel( *row, R"({ "kind": "label", "dock": "left", "width": "38%", "clip": true, "tooltip": "Metres per texture repeat, u and v" })" );
			( (limen::gui::Label*) label )->text = "Size (m)";
			for ( int axis = 1; axis >= 0; --axis ) {
				auto* number = ::addPanel( *row, axis ? R"({ "kind": "number", "dock": "right", "width": "30%", "speed": 0.01, "decimals": 3 })" : R"({ "kind": "number", "dock": "fill", "speed": 0.01, "decimals": 3 })" );
				ext::json::Value v; v = a.size[axis]; number->set( "value", v );
				number->on( "change", [axis]( limen::gui::Panel&, const limen::gui::Event& e ) {
					auto size = ::materialAsset.size;
					size[axis] = e.value.as<float>( size[axis] );
					if ( size[axis] > 0 ) ::setMaterialAsset( "size", FMT_FORMAT( "{},{}", size.x, size.y ) );
				} );
			}
		}
		for ( const auto& field : ::MATERIAL_FIELDS ) {
			auto* row = ::addPanel( *section, R"({ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ] })" );
			auto* label = ::addPanel( *row, R"({ "kind": "label", "dock": "left", "width": "38%", "clip": true })" );
			( (limen::gui::Label*) label )->text = field.title;
			const auto* bytes = (const uint8_t*) &a.material + field.offset;
			limen::gui::Panel* widget = NULL;
			if ( field.kind == 0 ) {
				widget = ::addPanel( *row, R"({ "kind": "number", "dock": "fill", "speed": 0.005, "decimals": 3 })" );
				ext::json::Value v; v = *(const float*) bytes; widget->set( "value", v );
			} else if ( field.kind == 3 ) {
				widget = ::addPanel( *row, R"({ "kind": "dropdown", "dock": "fill", "items": [ "default", "opaque", "blend", "mask", "emissive", "additive" ] })" );
				( (limen::gui::Dropdown*) widget )->choose( std::clamp( *(const int32_t*) bytes + 1, 0, 5 ), false );
			} else if ( field.kind == 4 ) {
				widget = ::addPanel( *row, ::MASK_ITEMS );
				( (limen::gui::Dropdown*) widget )->choose( std::clamp( *(const int32_t*) bytes, 0, 6 ), false );
			} else {
				widget = ::addPanel( *row, field.kind == 2 ? R"({ "kind": "colour", "hdr": true, "alpha": false, "dock": "fill" })" : R"({ "kind": "colour", "alpha": true, "dock": "fill" })" );
				widget->set( "value", limen::vector::encode( *(const pod::Vector4f*) bytes ) );
				row->size.y = 0.0f; row->fit = true;
			}
			const MaterialField* f = &field;
			widget->on( "change", [f]( limen::gui::Panel&, const limen::gui::Event& e ) {
				auto* bytes = (uint8_t*) &::materialAsset.material + f->offset;
				if ( f->kind == 0 ) *(float*) bytes = e.value.as<float>( *(float*) bytes );
				else if ( f->kind == 3 ) *(int32_t*) bytes = e.value.as<int32_t>( 0 ) - 1; // item 0 is "default": -1
				else if ( f->kind == 4 ) *(int32_t*) bytes = std::clamp( e.value.as<int32_t>( 0 ), 0, 6 );
				else { auto& colour = *(pod::Vector4f*) bytes; colour = limen::vector::decode( e.value, colour ); }
				::materialAsset.unsaved = true; // no revision bump: the field being edited already shows it
			} );
		}
		auto* write = ::addPanel( *section, R"({ "kind": "button", "dock": "top", "height": 30, "margin": [ 0, 4, 0, 4 ] })" );
		( (limen::gui::Button*) write )->text = a.image ? "Make a material of it" : "Write";
		write->on( "click", []( limen::gui::Panel&, const limen::gui::Event& ) { ::saveStatus = ::writeMaterialAsset(); } );
		section->arrange();
	}
	void buildMaterials( limen::Object* entity ) {
		auto* list = ::widget( "materials.list" );
		auto* none = ::widget( "materials.none" );
		if ( !list || !none ) return;
		const float scrolled = list->scrolled;
		list->clear();
		list->scrolled = entity && entity->uid() == ::materialsFor.uid ? scrolled : 0.0f; // same entity: keep the scroll
		::materialAssetSection( *list ); // the open material asset first
		limen::stl::vector<limen::stl::string> keys;
		auto* owner = entity ? ::materialsOf( *entity, keys ) : NULL;
		none->visible = ( !owner || keys.empty() ) && ::materialAsset.path.empty();
		if ( !owner ) return;
		auto& resources = limen::graph::ofHolder<limen::graph::Resources>( *owner );
		const size_t ownerUid = owner->uid();
		for ( const auto& key : keys ) {
			auto it = resources.materials.map.find( key );
			if ( it == resources.materials.map.end() ) continue;
			const auto& material = it->second;
			const bool apart = key.find( "://" ) != limen::stl::string::npos;
			const size_t place = resources.materials.indices.count( key ) ? resources.materials.indices.at( key ) : 0;
			const uint32_t shared = place < resources.materials.shares.size() ? resources.materials.shares[place] : 0;
			auto* section = (limen::gui::Section*) ::addPanel( *list, R"({ "kind": "section", "padding": [ 8, 3, 0, 3 ], "margin": [ 0, 0, 0, 4 ] })" );
			section->title = key.substr( key.find_last_of( ":/" ) == limen::stl::string::npos ? 0 : key.find_last_of( ":/" ) + 1 );
			auto* about = ::addPanel( *section, R"({ "kind": "label", "dock": "top", "wrap": true, "textColor": [ 0.55, 0.57, 0.62, 1 ], "margin": [ 0, 0, 0, 4 ] })" );
			limen::stl::string slots;
			for ( const auto& field : limen::graph::materialTextures() ) if ( material.*field.index >= 0 ) slots += ( slots.empty() ? "" : ", " ) + limen::stl::string( field.name );
			( (limen::gui::Label*) about )->text = FMT_FORMAT( "{}\n{}{}", key, slots.empty() ? limen::stl::string( "no textures" ) : "textures: " + slots, apart ? FMT_FORMAT( "\nan asset of its own{}", shared > 1 ? FMT_FORMAT( ", {} models use it", shared ) : limen::stl::string() ) : limen::stl::string() );
			for ( const auto& field : ::MATERIAL_FIELDS ) {
				auto* row = ::addPanel( *section, R"({ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ] })" );
				auto* label = ::addPanel( *row, R"({ "kind": "label", "dock": "left", "width": "38%", "clip": true })" );
				( (limen::gui::Label*) label )->text = field.title;
				const auto* bytes = (const uint8_t*) &material + field.offset;
				limen::gui::Panel* widget = NULL;
				if ( field.kind == 0 ) {
					widget = ::addPanel( *row, R"({ "kind": "number", "dock": "fill", "speed": 0.005, "decimals": 3 })" );
					ext::json::Value v; v = *(const float*) bytes; widget->set( "value", v );
				} else if ( field.kind == 3 ) {
					widget = ::addPanel( *row, R"({ "kind": "dropdown", "dock": "fill", "items": [ "default", "opaque", "blend", "mask", "emissive", "additive" ] })" );
					( (limen::gui::Dropdown*) widget )->choose( std::clamp( *(const int32_t*) bytes + 1, 0, 5 ), false );
				} else if ( field.kind == 4 ) {
					widget = ::addPanel( *row, ::MASK_ITEMS );
					( (limen::gui::Dropdown*) widget )->choose( std::clamp( *(const int32_t*) bytes, 0, 6 ), false );
				} else {
					widget = ::addPanel( *row, field.kind == 2 ? R"({ "kind": "colour", "hdr": true, "alpha": false, "dock": "fill" })" : R"({ "kind": "colour", "alpha": true, "dock": "fill" })" );
					widget->set( "value", limen::vector::encode( *(const pod::Vector4f*) bytes ) );
					row->size.y = 0.0f; row->fit = true;
				}
				widget->name = FMT_FORMAT( "material:{}:{}", key, field.tag );
				widget->on( "change", [ownerUid, key, &field]( limen::gui::Panel&, const limen::gui::Event& e ) { ::materialChanged( ownerUid, key, field, e.value ); } );
			}
			if ( apart ) {
				auto* write = ::addPanel( *section, R"({ "kind": "button", "text": "Write to pack", "dock": "top", "height": 30, "margin": [ 0, 4, 0, 4 ], "tooltip": "Applies to every model using it" })" );
				write->on( "click", [ownerUid, key]( limen::gui::Panel&, const limen::gui::Event& ) {
					auto* owner = ::inScene( ownerUid );
					if ( !owner || !limen::graph::instanceOf( *owner ) ) return;
					auto& resources = limen::graph::ofHolder<limen::graph::Resources>( *owner );
					auto it = resources.materials.map.find( key );
					if ( it == resources.materials.map.end() ) return;
					const bool ok = limen::graph::rewriteMaterial( key, it->second );
					::saveStatus = ok ? FMT_FORMAT( "wrote {}", key ) : FMT_FORMAT( "{} could not be written", key );
				} );
			}
			section->arrange();
		}
	}
	void syncMaterials() {
		auto* chosen = ::selection();
		const size_t uid = chosen ? chosen->uid() : 0;
		const size_t revision = ::edits.size() + ::undos.size() + ::rebuilt;
		if ( uid == ::materialsFor.uid && ::materialsFor.revision == revision && ::materialsFor.asset == ::materialAssetRevision ) return;
		if ( limen::gui::active() && uid == ::materialsFor.uid ) return; // don't rebuild under a field being edited
		::buildMaterials( chosen ); // before materialsFor updates, so the same uid keeps its scroll
		::materialsFor = { uid, revision, ::materialAssetRevision };
	}
}
#endif
