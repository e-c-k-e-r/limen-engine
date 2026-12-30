#if LIMEN_USE_OPENGL
#include <limen/ext/opengl/opengl.h>
#include "backend.h"
#include <limen/ext/opengl/rendermodes/rendertarget.h>
#include <limen/ext/opengl/rendermodes/deferred.h>
#include <limen/ext/opengl/commands.h>
#include <limen/utils/mesh/mesh.h>
#include <limen/utils/io/file.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/graph/graph.h>
#include <mutex>

// textures by id, and the 2d layer over everything: the gui's render mode, created with the renderer
// GL draws it with no shader: every vertex is a colour modulating a texture, the glyphs' (solids on its white tile) or an image's
namespace {
	struct Entry {
		ext::opengl::Texture2D texture;
		limen::stl::vector<ext::opengl::Texture2D> layers; // (a layered one's, a cube's faces: GL samples no cube map, they are drawn as textures of their own)
		limen::renderer::TextureDesc desc;
		bool live = false;
		pod::Vector4f average = { 1, 1, 1, 1 }; // its texels' (averageOf)
	};
	// every 7th texel's of 8-bit colour; else 1
	pod::Vector4f averageOf( const pod::Image& image ) {
		const size_t channels = image.channels;
		if ( ( channels != 3 && channels != 4 ) || image.bpp != 8 * channels || image.pixels.empty() ) return { 1, 1, 1, 1 };
		double sum[4] = {}; size_t n = 0;
		for ( size_t i = 0; i + channels <= image.pixels.size(); i += channels * 7, ++n ) for ( size_t c = 0; c < channels; ++c ) sum[c] += image.pixels[i + c];
		if ( !n ) return { 1, 1, 1, 1 };
		return { (float) ( sum[0] / n / 255.0 ), (float) ( sum[1] / n / 255.0 ), (float) ( sum[2] / n / 255.0 ), channels == 4 ? (float) ( sum[3] / n / 255.0 ) : 1.0f };
	}
	std::mutex texturesMutex;
	limen::stl::vector<Entry> textures( 1 ); // [0]: none
	limen::stl::vector<limen::renderer::TextureId> unused;
	bool valid( limen::renderer::TextureId id ) { return id > 0 && id < ::textures.size() && ::textures[id].live; }
	void unload( Entry& entry ) {
		entry.texture.destroy( false );
		for ( auto& layer : entry.layers ) layer.destroy( false );
		entry.layers.clear();
	}
	void load( Entry& entry, const pod::Image& image ) {
		entry.texture = ext::opengl::Texture2D{};
		if ( entry.desc.usage == limen::renderer::TextureUsage::DATA ) return; // (fixed function samples base colours, blend textures and lightmaps only: none made, drawn as no texture)
		const auto size = image.size;
		if ( entry.desc.layers > 1 && size.y % entry.desc.layers == 0 ) {
			// (its layers stacked down the image)
			const auto& pixels = image.pixels;
			const bool packed = limen::renderer::enums::Format::PVR_ARGB1555_TWID <= image.format && image.format <= limen::renderer::enums::Format::PVR_ARGB4444_VQ_MIPMAP; // (a PVR one's: twiddled or compressed, a layer is its share of the bytes)
			const size_t channels = std::max<size_t>( 1, image.channels ), height = size.y / entry.desc.layers, bytes = packed ? pixels.size() / entry.desc.layers : (size_t) size.x * height * image.bpp / 8;
			for ( uint32_t i = 0; i < entry.desc.layers && bytes * ( i + 1 ) <= pixels.size(); ++i ) {
				pod::Image layer;
				limen::image::load( layer, pod::Image::container_t( pixels.begin() + bytes * i, pixels.begin() + bytes * ( i + 1 ) ), { size.x, (uint32_t) height }, image.bpp / channels, channels );
				if ( packed ) layer.format = image.format;
				entry.layers.emplace_back().loadFromImage( layer );
			}
			return;
		}
		if ( entry.desc.usage != limen::renderer::TextureUsage::COVERAGE ) return entry.texture.loadFromImage( image );
		// white with its coverage (red: a glyph's signed distances are only that) in alpha, drawn modulated by the vertices' colour
		const auto& in = image.pixels;
		const size_t channels = std::max<size_t>( 1, image.channels ), count = (size_t) image.size.x * image.size.y;
		pod::Image::container_t out( count * 4, 255 );
		for ( size_t i = 0; i < count && i * channels < in.size(); ++i ) out[i * 4 + 3] = in[i * channels];
		pod::Image white;
		limen::image::load( white, out, image.size, 8, 4 );
		entry.texture.loadFromImage( white );
	}

	struct FlatVertex { pod::Vector3f position; pod::Vector2f uv; pod::Vector4f color; };
	struct Run { limen::renderer::TextureId texture = 0; uint32_t first = 0, count = 0; }; // a draw: its indices
	ext::opengl::RenderTargetRenderMode* gui = NULL;
	limen::stl::vector<FlatVertex> flatVertices;
	limen::stl::vector<uint32_t> flatIndices;
	ext::opengl::CommandBuffer commands; // the frame's draws, which the Gui render mode's overlay runs
	bool overlaid = false;

	// world text without shaders: billboards built on the cpu as vulkan's vertex shader does, signed distances alpha tested, edges at EDGE then fills
	// drawn by the gui render mode's overlays after the scene, its depth still bound, before the gui's own
	const float EDGE = 0.30f, FILL = 0.5f;
	struct WorldRun { uint32_t first = 0, count = 0; bool depth = true, edge = false; };
	limen::stl::vector<FlatVertex> worldVertices;
	limen::stl::vector<uint32_t> worldIndices;
	ext::opengl::CommandBuffer worldCommands;
	pod::Matrix4f worldView = limen::matrix::identity(), worldProjection = limen::matrix::identity(); // the frame's eye's, which the draws point at
	bool worldOverlaid = false;

	// pictures in the world (limen::effect): their corners given, blended or added, drawn as world text is, before it
	limen::stl::vector<FlatVertex> spriteVertices;
	limen::stl::vector<uint32_t> spriteIndices;
	ext::opengl::CommandBuffer spriteCommands;
	pod::Matrix4f spriteView = limen::matrix::identity(), spriteProjection = limen::matrix::identity();
	pod::Matrix4f spriteViewProjection = limen::matrix::identity(); // (one in a view model's band: its depth as the view model's, its near 0.01 m)
	bool spritesOverlaid = false;
}

// debug lines and labels: scene graphics (labels as they are laid out, not turned to the eye)
namespace {
	struct DebugLineVertex {
		pod::Vector3f position;
		pod::Vector4f color;
		static limen::stl::vector<limen::renderer::AttributeDescriptor> descriptor;
	};
	struct DebugLabelVertex {
		pod::Vector3f position;
		pod::Vector2f uv;
		pod::Vector4ub color;
		static limen::stl::vector<limen::renderer::AttributeDescriptor> descriptor;
	};
}
LIMEN_VERTEX_DESCRIPTOR(DebugLineVertex,
	LIMEN_VERTEX_DESCRIPTION(DebugLineVertex, R32G32B32_SFLOAT, position)
	LIMEN_VERTEX_DESCRIPTION(DebugLineVertex, R32G32B32A32_SFLOAT, color)
)
LIMEN_VERTEX_DESCRIPTOR(DebugLabelVertex,
	LIMEN_VERTEX_DESCRIPTION(DebugLabelVertex, R32G32B32_SFLOAT, position)
	LIMEN_VERTEX_DESCRIPTION(DebugLabelVertex, R32G32_SFLOAT, uv)
	LIMEN_VERTEX_DESCRIPTION(DebugLabelVertex, R8G8B8A8_UNORM, color)
)
namespace {
	limen::Mesh debugLines, debugLabels;
	bool debugLinesNone = false, debugLabelsNone = true; // what their graphics last got was nothing (sent once)
	limen::renderer::TextureId debugBound = 0;
}

// what GL draws of an image: a lightmap's RGBE as colour (fixed function does not decode it), the image itself otherwise
static const pod::Image& drawnOf( const limen::renderer::TextureDesc& desc, const pod::Image& image, pod::Image& converted ) {
	if ( !desc.rgbe ) return image;
	converted = image;
	limen::image::decodeRGBE( converted );
	return converted;
}
limen::renderer::TextureId ext::opengl::createTexture( const pod::Image& image, const limen::renderer::TextureDesc& desc ) {
	std::lock_guard<std::mutex> lock( ::texturesMutex );
	limen::renderer::TextureId id;
	if ( !::unused.empty() ) { id = ::unused.back(); ::unused.pop_back(); }
	else { id = (limen::renderer::TextureId) ::textures.size(); ::textures.emplace_back(); }
	auto& entry = ::textures[id];
	entry.desc = desc;
	entry.average = ::averageOf( image );
	pod::Image converted;
	::load( entry, ::drawnOf( desc, image, converted ) );
	entry.live = true;
	return id;
}
pod::Vector4f ext::opengl::averageOf( limen::renderer::TextureId id ) {
	std::lock_guard<std::mutex> lock( ::texturesMutex );
	return ::valid( id ) ? ::textures[id].average : pod::Vector4f{ 1, 1, 1, 1 };
}
bool ext::opengl::textureOf( limen::renderer::TextureId id, ext::opengl::Texture& alias ) {
	std::lock_guard<std::mutex> lock( ::texturesMutex );
	if ( !::valid( id ) || !::textures[id].layers.empty() || !::textures[id].texture.generated() ) return false; // (a layered one, a cube, is not drawn by fixed function)
	alias.aliasTexture( ::textures[id].texture );
	return true;
}
bool ext::opengl::textureOf( limen::renderer::TextureId id, uint32_t layer, ext::opengl::Texture::Descriptor& descriptor ) {
	std::lock_guard<std::mutex> lock( ::texturesMutex );
	if ( !::valid( id ) ) return false;
	const auto& entry = ::textures[id];
	const auto* texture = entry.layers.empty() ? ( layer == 0 ? &entry.texture : NULL ) : layer < entry.layers.size() ? &entry.layers[layer] : NULL;
	if ( !texture || !texture->generated() ) return false;
	descriptor = texture->descriptor;
	return true;
}
void ext::opengl::updateTexture( limen::renderer::TextureId id, const pod::Image& image ) {
	std::lock_guard<std::mutex> lock( ::texturesMutex );
	if ( !::valid( id ) ) return;
	auto& entry = ::textures[id];
	entry.average = ::averageOf( image );
	pod::Image converted;
	const auto& drawn = ::drawnOf( entry.desc, image, converted );
	// the same size and kind: in place, as what is bound to it (a graph's graphics) keeps its name
	const auto size = drawn.size;
	if ( entry.layers.empty() && entry.desc.usage == limen::renderer::TextureUsage::COLOR && entry.texture.generated() && entry.texture.width == size.x && entry.texture.height == size.y ) {
		auto& pixels = const_cast<pod::Image&>( drawn );
		return entry.texture.update( pixels );
	}
	::unload( entry ); // (the frame's draws are recorded again before they run)
	::load( entry, drawn );
}
void ext::opengl::destroyTexture( limen::renderer::TextureId id ) {
	std::lock_guard<std::mutex> lock( ::texturesMutex );
	if ( !::valid( id ) ) return;
	auto& entry = ::textures[id];
	::unload( entry );
	entry.texture = ext::opengl::Texture2D{};
	entry.desc = {};
	entry.live = false;
	::unused.emplace_back( id );
}

void ext::opengl::initializeOverlay() {
	if ( ::gui ) return;
	::gui = new ext::opengl::RenderTargetRenderMode(); // (value-initialized, as a component is)
	auto& renderMode = *::gui;
	renderMode.blitter.descriptor.renderMode = "Swapchain";
	renderMode.blitter.descriptor.subpass = 0;
	renderMode.metadata.type = "single";
	renderMode.metadata.name = "Gui";
	ext::opengl::addRenderMode( &renderMode, "Gui" );
}
void ext::opengl::destroyOverlay() {
	ext::opengl::tickImmediates( true );
	if ( ::overlaid ) ::commands.destroy();
	::overlaid = false; ::flatVertices.clear(); ::flatIndices.clear();
	if ( ::worldOverlaid ) ::worldCommands.destroy();
	::worldOverlaid = false; ::worldVertices.clear(); ::worldIndices.clear();
	if ( ::spritesOverlaid ) ::spriteCommands.destroy();
	::spritesOverlaid = false; ::spriteVertices.clear(); ::spriteIndices.clear();
	::debugLines.clear(); ::debugLabels.clear(); ::debugLinesNone = false; ::debugLabelsNone = true; ::debugBound = 0;
	{
		std::lock_guard<std::mutex> lock( ::texturesMutex );
		for ( auto& entry : ::textures ) if ( entry.live ) ::unload( entry );
		::textures.clear(); ::textures.resize( 1 ); ::unused.clear();
	}
	if ( ::gui ) ext::opengl::removeRenderMode( ::gui, true );
	::gui = NULL;
}

void ext::opengl::overlay( const limen::renderer::Overlay& frame ) {
	if ( !::gui ) return;
	if ( frame.vertices.empty() && !::overlaid ) return;
	if ( !::overlaid ) {
		if ( !::gui->device ) return; // the render mode exists from the renderer's first tick
		::commands.initialize( ext::opengl::device );
		::gui->overlays.emplace_back( []{ ::commands.submit(); } );
		::overlaid = true;
		ext::opengl::states::rebuild = true;
	}

	const pod::Vector2f size = { (float) ext::opengl::settings::width, (float) ext::opengl::settings::height };
	::flatVertices.clear(); ::flatIndices.clear();
	::flatVertices.reserve( frame.vertices.size() );
	for ( const auto& v : frame.vertices ) ::flatVertices.emplace_back( FlatVertex{ { v.position.x / size.x * 2.0f - 1.0f, 1.0f - v.position.y / size.y * 2.0f, 0.0f }, v.uv, v.color } ); // (GL's y is up)
	::flatIndices = frame.indices;
	// a draw for each texture in a row: an image's (style 4, its slot) or the glyphs'
	limen::stl::vector<Run> runs;
	for ( size_t t = 0; t + 2 < ::flatIndices.size(); t += 3 ) {
		const auto& style = frame.vertices[::flatIndices[t]].style;
		const size_t slot = style.x > 3.5f && style.x < 4.5f ? (size_t) ( style.y + 0.5f ) : 0;
		const limen::renderer::TextureId texture = slot < frame.textures.size() ? frame.textures[slot] : 0;
		if ( runs.empty() || runs.back().texture != texture ) runs.emplace_back( Run{ texture, (uint32_t) t } );
	}
	for ( size_t r = 0; r < runs.size(); ++r ) runs[r].count = ( r + 1 < runs.size() ? runs[r + 1].first : (uint32_t) ::flatIndices.size() ) - runs[r].first;

	// recorded again each frame (what the overlay runs): their pointers are into the vertices above, kept until the next frame
	::commands.start();
	if ( !::flatIndices.empty() ) {
		ext::opengl::CommandBuffer::InfoDraw base = {};
		base.type = ext::opengl::enums::Command::DRAW;
		base.descriptor.depth.test = false;
		base.descriptor.depth.write = false;
		base.descriptor.cullMode = ext::opengl::enums::CullMode::NONE;
		base.descriptor.inputs.vertex.count = ::flatVertices.size();
		const auto attribute = []( const char* name, size_t components, size_t offset ) {
			limen::Mesh::Attribute a;
			a.descriptor.name = name; a.descriptor.components = components; a.descriptor.type = limen::renderer::enums::Type::FLOAT;
			a.descriptor.size = components * sizeof( float ); a.descriptor.offset = offset;
			a.stride = sizeof( FlatVertex ); a.length = ::flatVertices.size() * sizeof( FlatVertex );
			a.pointer = (uint8_t*) ::flatVertices.data() + offset;
			return a;
		};
		base.attributes.position = attribute( "position", 3, offsetof( FlatVertex, position ) );
		base.attributes.uv = attribute( "uv", 2, offsetof( FlatVertex, uv ) );
		base.attributes.color = attribute( "color", 4, offsetof( FlatVertex, color ) );
		base.attributes.index.pointer = (uint8_t*) ::flatIndices.data();
		base.attributes.index.stride = sizeof( uint32_t );
		base.attributes.index.length = ::flatIndices.size() * sizeof( uint32_t );
		base.blend.modeAlpha = 1;
		std::lock_guard<std::mutex> lock( ::texturesMutex );
		for ( const auto& run : runs ) {
			if ( !run.count || !::valid( run.texture ) ) continue;
			auto draw = base;
			draw.descriptor.inputs.index.first = run.first;
			draw.descriptor.inputs.index.count = run.count;
			draw.textures.primary = ::textures[run.texture].texture.descriptor;
			::commands.record( draw );
		}
	}
	::commands.end();
}
void ext::opengl::worldText( const limen::renderer::WorldText& frame ) {
	if ( frame.glyphs.empty() && !::worldOverlaid ) return;
	if ( !::gui || !::gui->device ) return;
	if ( !::worldOverlaid ) {
		::worldCommands.initialize( ext::opengl::device );
		::gui->overlays.insert( ::gui->overlays.begin(), []{ ext::opengl::DeferredRenderMode::overPortals( []{ ::worldCommands.submit(); } ); } );
		::worldOverlaid = true;
		ext::opengl::states::rebuild = true;
	}
	::worldView = frame.view;
	::worldProjection = frame.projection;
	// (the view's rows are the eye's axes in the world: as the vertex shader takes them)
	const pod::Vector3f right = { ::worldView(0,0), ::worldView(0,1), ::worldView(0,2) }, up = { ::worldView(1,0), ::worldView(1,1), ::worldView(1,2) };

	// depth tested ones first, each kind's edges under its fills
	::worldVertices.clear(); ::worldIndices.clear();
	limen::stl::vector<WorldRun> runs;
	for ( bool depth : { true, false } ) for ( bool edge : { true, false } ) {
		WorldRun run; run.first = (uint32_t) ::worldIndices.size(); run.depth = depth; run.edge = edge;
		for ( const auto& g : frame.glyphs ) {
			if ( g.depth != depth ) continue;
			// where an offset (the glyph's corner, its y down) puts it: along the eye's axes in metres, or as far on the screen whatever the distance
			const float w = ::worldView(2,0) * g.anchor.x + ::worldView(2,1) * g.anchor.y + ::worldView(2,2) * g.anchor.z + ::worldView(2,3); // (its depth in front of the eye)
			auto at = [&]( const pod::Vector2f& o ) {
				if ( !g.screen ) return g.anchor + right * o.x - up * o.y;
				return g.anchor + right * ( o.x * w / ::worldProjection(0,0) ) - up * ( o.y * w / std::abs( ::worldProjection(1,1) ) );
			};
			const pod::Vector4f color = edge ? pod::Vector4f{ 0, 0, 0, 1 } : pod::Vector4f{ g.color.x, g.color.y, g.color.z, 1 };
			const uint32_t i = (uint32_t) ::worldVertices.size();
			::worldVertices.emplace_back( FlatVertex{ at( { g.box.x, g.box.y + g.box.w } ), { g.uv.x, g.uv.w }, color } );
			::worldVertices.emplace_back( FlatVertex{ at( { g.box.x, g.box.y } ), { g.uv.x, g.uv.y }, color } );
			::worldVertices.emplace_back( FlatVertex{ at( { g.box.x + g.box.z, g.box.y } ), { g.uv.z, g.uv.y }, color } );
			::worldVertices.emplace_back( FlatVertex{ at( { g.box.x + g.box.z, g.box.y + g.box.w } ), { g.uv.z, g.uv.w }, color } );
			::worldIndices.insert( ::worldIndices.end(), { i, i + 1, i + 2, i, i + 2, i + 3 } );
		}
		run.count = (uint32_t) ::worldIndices.size() - run.first;
		if ( run.count ) runs.emplace_back( run );
	}

	// recorded again each frame: their pointers are into the vertices above, kept until the next
	::worldCommands.start();
	std::lock_guard<std::mutex> lock( ::texturesMutex );
	if ( !runs.empty() && ::valid( frame.atlas ) ) {
		ext::opengl::CommandBuffer::InfoDraw base = {};
		base.type = ext::opengl::enums::Command::DRAW;
		base.descriptor.depth.write = false;
		base.descriptor.depth.min = 0.0f;
		base.descriptor.depth.max = 1.0f;
		base.descriptor.depth.operation = ext::opengl::enums::Compare::LESS_OR_EQUAL; // the command buffer flips it for reverse depth, as the scene's
		base.descriptor.cullMode = ext::opengl::enums::CullMode::NONE;
		base.descriptor.inputs.vertex.count = ::worldVertices.size();
		const auto attribute = []( const char* name, size_t components, size_t offset ) {
			limen::Mesh::Attribute a;
			a.descriptor.name = name; a.descriptor.components = components; a.descriptor.type = limen::renderer::enums::Type::FLOAT;
			a.descriptor.size = components * sizeof( float ); a.descriptor.offset = offset;
			a.stride = sizeof( FlatVertex ); a.length = ::worldVertices.size() * sizeof( FlatVertex );
			a.pointer = (uint8_t*) ::worldVertices.data() + offset;
			return a;
		};
		base.attributes.position = attribute( "position", 3, offsetof( FlatVertex, position ) );
		base.attributes.uv = attribute( "uv", 2, offsetof( FlatVertex, uv ) );
		base.attributes.color = attribute( "color", 4, offsetof( FlatVertex, color ) );
		base.attributes.index.pointer = (uint8_t*) ::worldIndices.data();
		base.attributes.index.stride = sizeof( uint32_t );
		base.attributes.index.length = ::worldIndices.size() * sizeof( uint32_t );
		base.matrices.view = &::worldView;
		base.matrices.projection = &::worldProjection;
		base.textures.primary = ::textures[frame.atlas].texture.descriptor;
		base.blend.modeAlpha = 2; // (a mask: cut at the alpha, drawn opaque)
		for ( const auto& run : runs ) {
			auto draw = base;
			draw.descriptor.depth.test = run.depth;
			draw.descriptor.inputs.index.first = run.first;
			draw.descriptor.inputs.index.count = run.count;
			draw.blend.alphaCutoff = run.edge ? ::EDGE : ::FILL;
			::worldCommands.record( draw );
		}
	}
	::worldCommands.end();
}
void ext::opengl::worldSprites( const limen::renderer::WorldSprites& frame ) {
	if ( frame.sprites.empty() && !::spritesOverlaid ) return;
	if ( !::gui || !::gui->device ) return;
	if ( !::spritesOverlaid ) {
		::spriteCommands.initialize( ext::opengl::device );
		::gui->overlays.insert( ::gui->overlays.begin(), []{ ext::opengl::DeferredRenderMode::overPortals( []{ ::spriteCommands.submit(); } ); } );
		::spritesOverlaid = true;
		ext::opengl::states::rebuild = true;
	}
	::spriteView = frame.view;
	::spriteProjection = frame.projection;
	::spriteViewProjection = frame.projection;
	if ( ::spriteViewProjection(2,2) == 0.0f ) ::spriteViewProjection(2,3) = 0.01f; // (graphic.cpp's view model's: the gun hides what is behind its front)
	::spriteVertices.clear(); ::spriteIndices.clear();
	struct Run { uint32_t first = 0, count = 0; limen::renderer::TextureId texture = 0; bool additive = false, depth = true, view = false; };
	limen::stl::vector<Run> runs;
	for ( const auto& given : frame.sprites ) {
		// (a portal's frame: its fire is a shader's; here its ring in its colour, added)
		if ( given.ramp && !given.ring ) continue;
		limen::renderer::WorldSprite ringed;
		if ( given.ramp ) { ringed = given; ringed.texture = given.ring; ringed.color = given.tint; ringed.blend = limen::renderer::WorldSprite::ADDITIVE; ringed.ramp = 0; }
		const auto& sprite = given.ramp ? ringed : given;
		if ( sprite.blend == limen::renderer::WorldSprite::MODULATE ) continue; // (fixed function blends no product: not drawn, rather than grey)
		const bool additive = sprite.blend == limen::renderer::WorldSprite::ADDITIVE;
		if ( runs.empty() || runs.back().texture != sprite.texture || runs.back().additive != additive || runs.back().depth != sprite.depth || runs.back().view != sprite.view ) runs.emplace_back( Run{ (uint32_t) ::spriteIndices.size(), 0, sprite.texture, additive, sprite.depth, sprite.view } );
		const pod::Vector2f uvs[4] = { { sprite.uv.x, sprite.uv.w }, { sprite.uv.x, sprite.uv.y }, { sprite.uv.z, sprite.uv.y }, { sprite.uv.z, sprite.uv.w } };
		const uint32_t i = (uint32_t) ::spriteVertices.size();
		pod::Vector3f corners[4];
		limen::renderer::cornersOf( sprite, frame.view, corners );
		for ( int k = 0; k < 4; ++k ) ::spriteVertices.emplace_back( FlatVertex{ corners[k], uvs[k], sprite.color } );
		::spriteIndices.insert( ::spriteIndices.end(), { i, i + 1, i + 2, i, i + 2, i + 3 } );
		runs.back().count += 6;
	}
	// recorded again each frame: their pointers are into the vertices above, kept until the next
	::spriteCommands.start();
	std::lock_guard<std::mutex> lock( ::texturesMutex );
	if ( !runs.empty() ) {
		ext::opengl::CommandBuffer::InfoDraw base = {};
		base.type = ext::opengl::enums::Command::DRAW;
		base.descriptor.depth.write = false;
		base.descriptor.depth.min = 0.0f;
		base.descriptor.depth.max = 1.0f;
		base.descriptor.depth.operation = ext::opengl::enums::Compare::LESS_OR_EQUAL; // the command buffer flips it for reverse depth, as the scene's
		base.descriptor.cullMode = ext::opengl::enums::CullMode::NONE;
		base.descriptor.inputs.vertex.count = ::spriteVertices.size();
		const auto attribute = []( const char* name, size_t components, size_t offset ) {
			limen::Mesh::Attribute a;
			a.descriptor.name = name; a.descriptor.components = components; a.descriptor.type = limen::renderer::enums::Type::FLOAT;
			a.descriptor.size = components * sizeof( float ); a.descriptor.offset = offset;
			a.stride = sizeof( FlatVertex ); a.length = ::spriteVertices.size() * sizeof( FlatVertex );
			a.pointer = (uint8_t*) ::spriteVertices.data() + offset;
			return a;
		};
		base.attributes.position = attribute( "position", 3, offsetof( FlatVertex, position ) );
		base.attributes.uv = attribute( "uv", 2, offsetof( FlatVertex, uv ) );
		base.attributes.color = attribute( "color", 4, offsetof( FlatVertex, color ) );
		base.attributes.index.pointer = (uint8_t*) ::spriteIndices.data();
		base.attributes.index.stride = sizeof( uint32_t );
		base.attributes.index.length = ::spriteIndices.size() * sizeof( uint32_t );
		base.matrices.view = &::spriteView;
		base.matrices.projection = &::spriteProjection;
		for ( const auto& run : runs ) {
			if ( !::valid( run.texture ) ) continue;
			auto draw = base;
			draw.textures.primary = ::textures[run.texture].texture.descriptor;
			draw.blend.modeAlpha = run.additive ? 4 : 1; // (added by its alpha, or blended)
			draw.descriptor.depth.test = run.depth;
			if ( run.view ) { draw.descriptor.aux = 2; draw.descriptor.depth.max = 0.01f; draw.matrices.projection = &::spriteViewProjection; } // (a view model's band, as its gun's: patch_commands keeps it reversed)
			draw.descriptor.inputs.index.first = run.first;
			draw.descriptor.inputs.index.count = run.count;
			::spriteCommands.record( draw );
		}
	}
	::spriteCommands.end();
}
void ext::opengl::debug( const limen::renderer::Debug& frame ) {
	if ( limen::scene::scenes.empty() ) return;
	const auto graphScene = limen::graph::ofCurrentScene<limen::graph::Drawn>().scene;
	auto* held = ext::opengl::immediatesOf( graphScene );
	if ( !held ) return;
	auto& graphics = *held;

	if ( !( frame.lines.empty() && ::debugLinesNone ) ) {
		::debugLinesNone = frame.lines.empty();
		limen::stl::vector<DebugLineVertex> vertices;
		vertices.reserve( std::max<size_t>( 2, frame.lines.size() ) );
		for ( const auto& v : frame.lines ) vertices.emplace_back( DebugLineVertex{ v.position, v.color } );
		if ( vertices.empty() ) vertices.resize( 2 ); // (a line of no length)
		::debugLines.clear();
		::debugLines.bind<DebugLineVertex>();
		::debugLines.insertVertices<DebugLineVertex>( vertices );

		auto& graphic = graphics["immediate:lines"];
		if ( !graphic.initialized ) {
			graphic.device = &ext::opengl::device;
			graphic.material.device = &ext::opengl::device;
			graphic.descriptor.depth.test = frame.depth;
			graphic.descriptor.depth.write = false;
			graphic.descriptor.renderTarget = 1; // "forward"
			graphic.descriptor.topology = ext::opengl::enums::PrimitiveTopology::LINE_LIST;
			graphic.descriptor.fill = ext::opengl::enums::PolygonMode::LINE;
			graphic.descriptor.lineWidth = frame.width; // fixed at creation: a later scale change applies to the next scene
			graphic.material.metadata.autoInitializeUniformBuffers = false;
			graphic.material.attachShader( limen::io::resolveURI( limen::io::root + "/shaders/base/line/vert.spv" ), ext::opengl::enums::Shader::VERTEX );
			graphic.material.attachShader( limen::io::resolveURI( limen::io::root + "/shaders/base/line/frag.spv" ), ext::opengl::enums::Shader::FRAGMENT );
			graphic.material.metadata.autoInitializeUniformBuffers = true;
			graphic.material.getShader( "vertex" ).aliasBuffer( "camera", ext::opengl::sceneArray( graphScene, limen::renderer::SceneArray::CAMERA ) );
			graphic.initialize();
			graphic.initializeMesh( ::debugLines );
		} else if ( graphic.updateMesh( ::debugLines ) ) ext::opengl::states::rebuild = true;
	}

	if ( !( frame.labels.empty() && ::debugLabelsNone ) ) {
		::debugLabelsNone = frame.labels.empty();
		limen::stl::vector<DebugLabelVertex> vertices;
		limen::stl::vector<uint32_t> indices;
		for ( const auto& g : frame.labels ) {
			const pod::Vector4ub color = { (uint8_t) ( std::clamp( g.color.x, 0.0f, 1.0f ) * 255 ), (uint8_t) ( std::clamp( g.color.y, 0.0f, 1.0f ) * 255 ), (uint8_t) ( std::clamp( g.color.z, 0.0f, 1.0f ) * 255 ), (uint8_t) ( std::clamp( g.color.w, 0.0f, 1.0f ) * 255 ) };
			auto at = [&]( float x, float y ) { return pod::Vector3f{ g.anchor.x + x, g.anchor.y + y, g.anchor.z }; };
			const uint32_t i = (uint32_t) vertices.size();
			vertices.emplace_back( DebugLabelVertex{ at( g.box.x, g.box.y + g.box.w ), { g.uv.x, g.uv.w }, color } );
			vertices.emplace_back( DebugLabelVertex{ at( g.box.x, g.box.y ), { g.uv.x, g.uv.y }, color } );
			vertices.emplace_back( DebugLabelVertex{ at( g.box.x + g.box.z, g.box.y ), { g.uv.z, g.uv.y }, color } );
			vertices.emplace_back( DebugLabelVertex{ at( g.box.x + g.box.z, g.box.y + g.box.w ), { g.uv.z, g.uv.w }, color } );
			indices.insert( indices.end(), { i, i + 1, i + 2, i, i + 2, i + 3 } );
		}
		if ( vertices.empty() ) { vertices.resize( 4 ); indices = { 0, 1, 2, 0, 2, 3 }; } // (a glyph of no size)
		::debugLabels.clear();
		::debugLabels.bind<DebugLabelVertex, uint32_t>();
		::debugLabels.insertVertices( vertices );
		::debugLabels.insertIndices( indices );

		auto& graphic = graphics["immediate:texts"];
		std::lock_guard<std::mutex> lock( ::texturesMutex );
		const auto& texture = ::valid( frame.atlas ) ? ::textures[frame.atlas].texture : ext::opengl::Texture2D::empty;
		if ( !graphic.initialized ) {
			graphic.device = &ext::opengl::device;
			graphic.material.device = &ext::opengl::device;
			graphic.descriptor.depth.test = frame.depth;
			graphic.descriptor.depth.write = false;
			graphic.descriptor.renderTarget = 1; // "forward"
			graphic.descriptor.blend.enabled = true;
			graphic.descriptor.cullMode = ext::opengl::enums::CullMode::NONE;
			graphic.material.metadata.autoInitializeUniformBuffers = false;
			graphic.material.attachShader( limen::io::resolveURI( limen::io::root + "/shaders/base/textured/vert.spv" ), ext::opengl::enums::Shader::VERTEX );
			graphic.material.attachShader( limen::io::resolveURI( limen::io::root + "/shaders/base/textured/frag.spv" ), ext::opengl::enums::Shader::FRAGMENT );
			graphic.material.metadata.autoInitializeUniformBuffers = true;
			graphic.material.getShader( "vertex" ).aliasBuffer( "camera", ext::opengl::sceneArray( graphScene, limen::renderer::SceneArray::CAMERA ) );
			graphic.material.textures.emplace_back().aliasTexture( texture );
			graphic.initialize();
			graphic.initializeMesh( ::debugLabels );
			::debugBound = frame.atlas;
		} else {
			bool rebuild = graphic.updateMesh( ::debugLabels );
			// draws record the texture they bind: one recreated under the same id is recorded again
			if ( frame.atlas != ::debugBound || graphic.material.textures.empty() || graphic.material.textures[0].image != texture.image ) {
				graphic.material.textures.clear();
				graphic.material.textures.emplace_back().aliasTexture( texture );
				::debugBound = frame.atlas;
				rebuild = true;
			}
			if ( rebuild ) ext::opengl::states::rebuild = true;
		}
	}
}
// the world text's and the debug's graphics: the backend's, a set for each scene whose camera they read; a scene let go of takes its set with it, a few ticks on (frames in flight)
namespace {
	limen::stl::unordered_map<limen::renderer::SceneId, ext::opengl::Graphics> immediates;
	struct Gone { ext::opengl::Graphics graphics; uint8_t ticks = 8; };
	limen::stl::vector<Gone> gone;
}
ext::opengl::Graphics* ext::opengl::immediatesOf( limen::renderer::SceneId scene ) { return scene ? &::immediates[scene] : NULL; }
void ext::opengl::immediateGraphics( limen::stl::vector<ext::opengl::Graphic*>& out, bool initialized ) {
	for ( auto& [ scene, graphics ] : ::immediates ) {
		if ( !ext::opengl::sceneLive( scene ) ) continue;
		for ( auto& [ _, graphic ] : graphics ) if ( graphic.initialized == initialized && graphic.process ) out.emplace_back( &graphic );
	}
}
void ext::opengl::tickImmediates( bool all ) {
	for ( auto it = ::immediates.begin(); it != ::immediates.end(); ) {
		if ( !all && ext::opengl::sceneLive( it->first ) ) { ++it; continue; }
		::gone.emplace_back( Gone{ std::move( it->second ) } );
		it = ::immediates.erase( it );
	}
	for ( size_t i = 0; i < ::gone.size(); ) {
		auto& g = ::gone[i];
		if ( !all && g.ticks-- > 0 ) { ++i; continue; }
		for ( auto& [ _, graphic ] : g.graphics ) graphic.destroy();
		g = std::move( ::gone.back() ); ::gone.pop_back();
	}
}

#endif
