#if LIMEN_USE_VULKAN
#include <limen/ext/vulkan/vulkan.h>
#include "backend.h"
#include <limen/ext/vulkan/graphic.h>
#include <limen/ext/vulkan/rendermodes/rendertarget.h>
#include <limen/utils/mesh/mesh.h>
#include <limen/utils/time/time.h>
#include <limen/utils/io/file.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/graph/graph.h>
#include <cstring>
#include <mutex>

// textures by id, and the 2d layer over everything: the gui's render mode, created with the renderer
namespace {
	struct ImmediateVertex {
		pod::Vector2f position;
		pod::Vector2f uv;
		pod::Vector4f color;
		pod::Vector2f style;
		pod::Vector4f shape; // a round box's half size, radius and edge
		static limen::stl::vector<limen::renderer::AttributeDescriptor> descriptor;
	};
}
LIMEN_VERTEX_DESCRIPTOR(ImmediateVertex,
	LIMEN_VERTEX_DESCRIPTION(ImmediateVertex, R32G32_SFLOAT, position)
	LIMEN_VERTEX_DESCRIPTION(ImmediateVertex, R32G32_SFLOAT, uv)
	LIMEN_VERTEX_DESCRIPTION(ImmediateVertex, R32G32B32A32_SFLOAT, color)
	LIMEN_VERTEX_DESCRIPTION(ImmediateVertex, R32G32_SFLOAT, style)
	LIMEN_VERTEX_DESCRIPTION(ImmediateVertex, R32G32B32A32_SFLOAT, shape)
)

namespace {
	struct Entry { ext::vulkan::Texture2D texture; limen::renderer::TextureDesc desc; uint32_t version = 0; bool live = false; };
	std::mutex texturesMutex;
	limen::stl::vector<Entry> textures( 1 ); // [0]: none
	limen::stl::vector<limen::renderer::TextureId> unused;
	bool valid( limen::renderer::TextureId id ) { return id > 0 && id < ::textures.size() && ::textures[id].live; }
	// layers, or a cube's 6 faces, are stacked down the image
	void load( Entry& entry, const pod::Image& image ) {
		const auto& desc = entry.desc;
		entry.texture = ext::vulkan::Texture2D{};
		const auto filter = desc.filter == limen::renderer::TextureFilter::NEAREST ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
		const auto address = desc.address == limen::renderer::TextureAddress::CLAMP_TO_EDGE ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE : desc.address == limen::renderer::TextureAddress::MIRRORED_REPEAT ? VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT : VK_SAMPLER_ADDRESS_MODE_REPEAT;
		entry.texture.sampler.descriptor.filter.min = entry.texture.sampler.descriptor.filter.mag = filter;
		entry.texture.sampler.descriptor.addressMode.u = entry.texture.sampler.descriptor.addressMode.v = entry.texture.sampler.descriptor.addressMode.w = address;
		entry.texture.srgb = desc.srgb;
		if ( !desc.mips ) entry.texture.mips = 0;
		const auto size = image.size;
		if ( desc.kind == limen::renderer::TextureKind::FLAT && desc.layers <= 1 && size.x > 1 && size.y == 1 ) {
			// a one-row image would load as 1d, which the table's 2d slots cannot hold; the row doubled samples the same
			auto pixels = image.pixels;
			pixels.insert( pixels.end(), image.pixels.begin(), image.pixels.end() );
			pod::Image twice;
			limen::image::load( twice, pixels, { size.x, 2 }, image.bpp / std::max<size_t>( 1, image.channels ), image.channels );
			return entry.texture.loadFromImage( twice );
		}
		if ( desc.layers <= 1 || size.y % desc.layers != 0 ) return entry.texture.loadFromImage( image );
		pod::Image layered; // one layer high; the texture takes desc.layers of them, 6 for a cube
		limen::image::load( layered, image.pixels, { size.x, size.y / desc.layers }, image.bpp / std::max<size_t>( 1, image.channels ), image.channels );
		entry.texture.layers = desc.layers;
		entry.texture.loadFromImage( layered );
	}

	ext::vulkan::RenderTargetRenderMode* gui = NULL;
	ext::vulkan::Graphic* immediate = NULL;
	limen::Mesh mesh;
	// the last upload: an identical frame is not uploaded again
	limen::stl::vector<ImmediateVertex> drawnVertices;
	limen::stl::vector<uint32_t> drawnIndices;
	limen::stl::vector<std::pair<limen::renderer::TextureId, uint32_t>> bound; // the graphic's textures, as they were when bound
	bool sameVertex( const ImmediateVertex& a, const ImmediateVertex& b ) { // (by its fields: the padding between them is anything)
		return !memcmp( &a.position, &b.position, sizeof( a.position ) ) && !memcmp( &a.uv, &b.uv, sizeof( a.uv ) ) && !memcmp( &a.color, &b.color, sizeof( a.color ) ) && !memcmp( &a.style, &b.style, sizeof( a.style ) ) && !memcmp( &a.shape, &b.shape, sizeof( a.shape ) );
	}
	bool boundAre( const limen::stl::vector<limen::renderer::TextureId>& ids ) {
		std::lock_guard<std::mutex> lock( ::texturesMutex );
		if ( ids.size() != ::bound.size() ) return false;
		for ( size_t i = 0; i < ids.size(); ++i ) if ( ::bound[i].first != ids[i] || ::bound[i].second != ::textures[ids[i] < ::textures.size() ? ids[i] : 0].version ) return false;
		return true;
	}
	void bindTextures( ext::vulkan::Graphic& graphic, const limen::stl::vector<limen::renderer::TextureId>& ids ) {
		std::lock_guard<std::mutex> lock( ::texturesMutex );
		graphic.material.textures.clear();
		::bound.clear();
		for ( auto id : ids ) {
			graphic.material.addTexture( "samplerTextures" ).aliasTexture( ::valid( id ) ? ::textures[id].texture : ext::vulkan::Texture2D::empty );
			::bound.emplace_back( id, ::textures[id < ::textures.size() ? id : 0].version );
		}
	}
}

// world text: a scene graphic for each way it is drawn (world or screen size, depth tested or not) in the forward pass, its shader turning each glyph to the eye
namespace {
	struct WorldVertex {
		pod::Vector3f position; // the anchor
		pod::Vector2f uv;
		pod::Vector4f color; // a negative alpha: the glyph's outline
		pod::Vector2f offset; // its corner from the anchor
		static limen::stl::vector<limen::renderer::AttributeDescriptor> descriptor;
	};
}
LIMEN_VERTEX_DESCRIPTOR(WorldVertex,
	LIMEN_VERTEX_DESCRIPTION(WorldVertex, R32G32B32_SFLOAT, position)
	LIMEN_VERTEX_DESCRIPTION(WorldVertex, R32G32_SFLOAT, uv)
	LIMEN_VERTEX_DESCRIPTION(WorldVertex, R32G32B32A32_SFLOAT, color)
	LIMEN_VERTEX_DESCRIPTION(WorldVertex, R32G32_SFLOAT, offset)
)
namespace {
	struct WorldBatch { limen::Mesh mesh; bool drawn = false; std::pair<limen::renderer::TextureId, uint32_t> bound = {}; };
	WorldBatch worldBatches[4];
	limen::stl::string worldKeyOf( size_t index ) { return FMT_FORMAT( "world:text:{}", index ); }
}

// pictures in the world: a scene graphic in the forward pass for each texture and way it is drawn (depth tested or not), its shader turning each to the eye
namespace {
	// a batch's buffers held at a power of two of vertices and of indices (64 at least; zeros past its own, its draw of its own count, the
	// indirect made before): one a sprite larger than they held made them again, and every render mode recorded again for it (a turret's laser,
	// a muzzle flash, a portal's particles, every few frames); now only as it doubles
	template<typename V> void roomy( limen::Mesh& mesh ) {
		const auto round = []( size_t n ) { size_t r = 64; while ( r < n ) r <<= 1; return r; };
		const size_t vertices = mesh.vertex.count, indices = mesh.index.count;
		if ( round( vertices ) > vertices ) mesh.insertVertices( limen::stl::vector<V>( round( vertices ) - vertices ) );
		if ( round( indices ) > indices ) mesh.insertIndices( limen::stl::vector<uint32_t>( round( indices ) - indices ) );
	}
	struct SpriteVertex {
		pod::Vector3f position; // its corner (FIXED), else its middle
		pod::Vector2f uv;
		pod::Vector4f color;
		pod::Vector3f offset; // its corner from its middle (limen::renderer::WorldSprite::corners), z: its Facing
		pod::Vector3f axis;
		static limen::stl::vector<limen::renderer::AttributeDescriptor> descriptor;
	};
}
LIMEN_VERTEX_DESCRIPTOR(SpriteVertex,
	LIMEN_VERTEX_DESCRIPTION(SpriteVertex, R32G32B32_SFLOAT, position)
	LIMEN_VERTEX_DESCRIPTION(SpriteVertex, R32G32_SFLOAT, uv)
	LIMEN_VERTEX_DESCRIPTION(SpriteVertex, R32G32B32A32_SFLOAT, color)
	LIMEN_VERTEX_DESCRIPTION(SpriteVertex, R32G32B32_SFLOAT, offset)
	LIMEN_VERTEX_DESCRIPTION(SpriteVertex, R32G32B32_SFLOAT, axis)
)
namespace {
	struct SpriteBatch { limen::Mesh mesh; bool drawn = false; };
	limen::stl::unordered_map<limen::stl::string, SpriteBatch> spriteBatches;
}

// debug lines and labels: scene graphics in the forward pass (labels turned to the eye by their shader)
namespace {
	struct DebugLineVertex {
		pod::Vector3f position;
		pod::Vector4f color;
		static limen::stl::vector<limen::renderer::AttributeDescriptor> descriptor;
	};
}
LIMEN_VERTEX_DESCRIPTOR(DebugLineVertex,
	LIMEN_VERTEX_DESCRIPTION(DebugLineVertex, R32G32B32_SFLOAT, position)
	LIMEN_VERTEX_DESCRIPTION(DebugLineVertex, R32G32B32A32_SFLOAT, color)
)
namespace {
	limen::Mesh debugLines, debugLabels;
	bool debugLinesNone = false, debugLabelsNone = true; // what their graphics last got was nothing (sent once)
	std::pair<limen::renderer::TextureId, uint32_t> debugBound = {};
}

VkDescriptorImageInfo ext::vulkan::textureInfo( limen::renderer::TextureId id, limen::renderer::TextureKind kind ) {
	std::lock_guard<std::mutex> lock( ::texturesMutex );
	const bool cube = kind == limen::renderer::TextureKind::CUBE;
	const ext::vulkan::Texture* texture = cube ? (const ext::vulkan::Texture*) &ext::vulkan::TextureCube::empty : (const ext::vulkan::Texture*) &ext::vulkan::Texture2D::empty;
	if ( ::valid( id ) ) {
		const auto& entry = ::textures[id].texture;
		const auto wanted = cube ? ext::vulkan::enums::Image::VIEW_TYPE_CUBE : ext::vulkan::enums::Image::VIEW_TYPE_2D;
		if ( entry.view != VK_NULL_HANDLE && entry.viewType == wanted ) texture = &entry;
	}
	VkDescriptorImageInfo info = {};
	info.sampler = texture->sampler.sampler; info.imageView = texture->view; info.imageLayout = texture->layout;
	return info;
}
bool ext::vulkan::textureOf( limen::renderer::TextureId id, ext::vulkan::Texture& alias ) {
	std::lock_guard<std::mutex> lock( ::texturesMutex );
	if ( !::valid( id ) || !::textures[id].texture.generated() ) return false;
	alias.aliasTexture( ::textures[id].texture );
	return true;
}
limen::renderer::TextureId ext::vulkan::createTexture( const pod::Image& image, const limen::renderer::TextureDesc& desc ) {
	std::lock_guard<std::mutex> lock( ::texturesMutex );
	limen::renderer::TextureId id;
	if ( !::unused.empty() ) { id = ::unused.back(); ::unused.pop_back(); }
	else { id = (limen::renderer::TextureId) ::textures.size(); ::textures.emplace_back(); }
	auto& entry = ::textures[id];
	entry.desc = desc;
	::load( entry, image );
	entry.live = true;
	++entry.version;
	return id;
}
void ext::vulkan::updateTexture( limen::renderer::TextureId id, const pod::Image& image ) {
	std::lock_guard<std::mutex> lock( ::texturesMutex );
	if ( !::valid( id ) ) return;
	auto& entry = ::textures[id];
	entry.texture.destroy( true ); // (a frame in flight may still sample it)
	::load( entry, image );
	++entry.version;
}
void ext::vulkan::updateTextureRegion( limen::renderer::TextureId id, const pod::Image& image, const pod::Vector4ui& rect, uint32_t layer ) {
	std::lock_guard<std::mutex> lock( ::texturesMutex );
	if ( !::valid( id ) || !::textures[id].texture.generated() ) return;
	::textures[id].texture.updateRegion( image.pixels.data(), image.pixels.size(), rect.x, rect.y, rect.z, rect.w, layer ); // (in place: the same view, nothing to bind again)
}
void ext::vulkan::destroyTexture( limen::renderer::TextureId id ) {
	std::lock_guard<std::mutex> lock( ::texturesMutex );
	if ( !::valid( id ) ) return;
	auto& entry = ::textures[id];
	entry.texture.destroy( true );
	entry.texture = ext::vulkan::Texture2D{};
	entry.desc = {};
	entry.live = false;
	++entry.version;
	::unused.emplace_back( id );
}

void ext::vulkan::initializeOverlay() {
	if ( ::gui ) return;
	::gui = new ext::vulkan::RenderTargetRenderMode(); // (value-initialized, as a component is)
	auto& renderMode = *::gui;
	renderMode.blitter.descriptor.renderMode = "Swapchain";
	renderMode.blitter.descriptor.subpass = 0;
	renderMode.metadata.type = "single";
	renderMode.metadata.name = "Gui";
	renderMode.metadata.vr = true;
	ext::vulkan::addRenderMode( &renderMode, "Gui" );
}
void ext::vulkan::destroyOverlay() {
	ext::vulkan::tickImmediates( true );
	delete ::immediate; ::immediate = NULL;
	::drawnVertices.clear(); ::drawnIndices.clear(); ::bound.clear(); ::mesh.clear();
	for ( auto& batch : ::worldBatches ) batch = WorldBatch{}; // (their graphics are the scene's)
	::spriteBatches.clear();
	::debugLines.clear(); ::debugLabels.clear(); ::debugLinesNone = false; ::debugLabelsNone = true; ::debugBound = {};
	{
		std::lock_guard<std::mutex> lock( ::texturesMutex );
		for ( auto& entry : ::textures ) if ( entry.live ) entry.texture.destroy( false );
		::textures.clear(); ::textures.resize( 1 ); ::unused.clear();
	}
	if ( ::gui ) ext::vulkan::removeRenderMode( ::gui, true );
	::gui = NULL;
}

void ext::vulkan::overlay( const limen::renderer::Overlay& frame ) {
	if ( !::gui ) return;
	// the Gui layer's blitter (display() in the shaders' functions: its sRGB values, not tone mapped, for the swapchain's encoding)
	if ( ::gui->blitter.material.hasShader( "fragment" ) ) {
		struct {
			float time = 0;
			float gamma = 1.0f;
			float exposure = 1.0f;
			uint32_t flags = 0;
			float white = 80.0f; // (as the shaders' UBO: 20 bytes, no padding, a copy each frame in flight at that stride)
			
		} uniforms = {
			.time = (float) limen::time::current,
			.gamma = limen::renderer::settings::display.gamma,
			.flags = ext::vulkan::settings::formats::encoding() << 1,
			.white = limen::renderer::settings::display.white,
		};
		auto& shader = ::gui->blitter.material.getShader( "fragment" );
		shader.updateBuffer( (const void*) &uniforms, sizeof( uniforms ), shader.getUniformBuffer( "UBO" ) );
	}
	const bool initialized = ::immediate && ::immediate->initialized;
	if ( frame.vertices.empty() && !initialized ) return;

	const pod::Vector2f size = { (float) ext::vulkan::settings::width, (float) ext::vulkan::settings::height };
	limen::stl::vector<ImmediateVertex> vertices;
	vertices.reserve( frame.vertices.size() );
	for ( const auto& v : frame.vertices ) vertices.emplace_back( ImmediateVertex{ { v.position.x / size.x * 2.0f - 1.0f, v.position.y / size.y * 2.0f - 1.0f }, v.uv, v.color, v.style, v.shape } );
	limen::stl::vector<uint32_t> indices = frame.indices;
	// an empty frame is a zero-size quad: a draw with no buffers bound must not be recorded
	const bool none = vertices.empty();
	if ( none ) { vertices.resize( 4 ); indices = { 0, 1, 2, 0, 2, 3 }; }
	const bool unchanged = initialized && indices == ::drawnIndices && std::equal( vertices.begin(), vertices.end(), ::drawnVertices.begin(), ::drawnVertices.end(), ::sameVertex );
	if ( !unchanged ) {
		::mesh.clear();
		::mesh.bind<ImmediateVertex, uint32_t>();
		::mesh.insertVertices( vertices );
		::mesh.insertIndices( indices );
		::mesh.generateIndirect();
	}

	if ( !::immediate ) ::immediate = new ext::vulkan::Graphic;
	auto& graphic = *::immediate;
	if ( !graphic.initialized ) {
		if ( none ) return;
		if ( !::gui->device || ::gui->renderTarget.passes.empty() ) return; // the render mode exists from the renderer's first tick; first-frame draws like the start menu wait
		graphic.device = &ext::vulkan::device;
		graphic.material.device = &ext::vulkan::device;
		graphic.descriptor.depth.test = false;
		graphic.descriptor.depth.write = false;
		graphic.descriptor.blend.enabled = true;
		graphic.descriptor.cullMode = ext::vulkan::enums::CullMode::NONE;
		graphic.material.metadata.autoInitializeUniformBuffers = false;
		graphic.material.attachShader( limen::io::resolveURI( limen::io::root + "/shaders/gui/immediate/vert.spv" ), ext::vulkan::enums::Shader::VERTEX );
		graphic.material.attachShader( limen::io::resolveURI( limen::io::root + "/shaders/gui/immediate/frag.spv" ), ext::vulkan::enums::Shader::FRAGMENT );
		graphic.material.metadata.autoInitializeUniformBuffers = true;
		::bindTextures( graphic, frame.textures );
		graphic.initialize( "Gui" );
		graphic.initializeMesh( ::mesh );
		::drawnVertices.swap( vertices ); ::drawnIndices.swap( indices );
		graphic.update(); // its pipeline (the renderer's tick makes a scene's)
		::gui->overlays.emplace_back( &graphic );
		ext::vulkan::states::rebuild = true;
	} else {
		if ( !::boundAre( frame.textures ) ) {
			::bindTextures( graphic, frame.textures );
			graphic.updateAllDescriptorSets(); // the sets hold the old images' views, not the textures
		}
		if ( !unchanged ) {
			if ( graphic.updateMesh( ::mesh ) ) ext::vulkan::rerecordGraphic( graphic );
			::drawnVertices.swap( vertices ); ::drawnIndices.swap( indices );
		}
	}
}
void ext::vulkan::worldText( const limen::renderer::WorldText& frame ) {
	bool any = !frame.glyphs.empty();
	for ( const auto& batch : ::worldBatches ) any = any || batch.drawn;
	if ( !any || limen::scene::scenes.empty() ) return;

	limen::stl::vector<WorldVertex> vertices[4];
	limen::stl::vector<uint32_t> indices[4];
	// every edge under every fill (an edge drawn with its own glyph covers the neighbour's fill)
	for ( bool edge : { true, false } ) for ( const auto& g : frame.glyphs ) {
		const size_t index = ( g.screen ? 2 : 0 ) + ( g.depth ? 0 : 1 );
		auto& v = vertices[index];
		pod::Vector4f color = g.color;
		if ( edge ) color.w = -std::max( color.w, 1.0e-3f );
		const uint32_t at = (uint32_t) v.size();
		v.emplace_back( WorldVertex{ g.anchor, { g.uv.x, g.uv.w }, color, { g.box.x, g.box.y + g.box.w } } );
		v.emplace_back( WorldVertex{ g.anchor, { g.uv.x, g.uv.y }, color, { g.box.x, g.box.y } } );
		v.emplace_back( WorldVertex{ g.anchor, { g.uv.z, g.uv.y }, color, { g.box.x + g.box.z, g.box.y } } );
		v.emplace_back( WorldVertex{ g.anchor, { g.uv.z, g.uv.w }, color, { g.box.x + g.box.z, g.box.y + g.box.w } } );
		indices[index].insert( indices[index].end(), { at, at + 1, at + 2, at, at + 2, at + 3 } );
	}

	const auto graphScene = limen::graph::ofCurrentScene<limen::graph::Drawn>().scene;
	auto* held = ext::vulkan::immediatesOf( graphScene );
	if ( !held ) return;
	auto& graphics = *held;
	for ( size_t index = 0; index < 4; ++index ) {
		auto& batch = ::worldBatches[index];
		if ( vertices[index].empty() && !batch.drawn ) continue;
		const bool screenSize = index >= 2, depth = ( index & 1 ) == 0;
		batch.mesh.clear();
		batch.mesh.bind<WorldVertex, uint32_t>();
		batch.mesh.insertVertices( vertices[index] );
		batch.mesh.insertIndices( indices[index] );
		batch.mesh.generateIndirect();
		::roomy<WorldVertex>( batch.mesh );

		// (one not made yet is made only to draw something: an empty one in the scene's graphics is no graphic, and nothing would ever make it one)
		if ( vertices[index].empty() && !graphics.count( ::worldKeyOf( index ) ) ) { batch.drawn = false; continue; }
		auto& graphic = graphics[::worldKeyOf( index )];
		std::lock_guard<std::mutex> lock( ::texturesMutex );
		const std::pair<limen::renderer::TextureId, uint32_t> atlas = { frame.atlas, ::textures[frame.atlas < ::textures.size() ? frame.atlas : 0].version };
		const auto& texture = ::valid( frame.atlas ) ? ::textures[frame.atlas].texture : ext::vulkan::Texture2D::empty;
		if ( !graphic.initialized ) {
			if ( vertices[index].empty() ) continue;
			graphic.device = &ext::vulkan::device;
			graphic.material.device = &ext::vulkan::device;
			graphic.descriptor.depth.test = depth;
			graphic.descriptor.depth.write = false;
			graphic.descriptor.renderTarget = 1; // "forward"
			graphic.descriptor.blend.enabled = true;
			graphic.descriptor.cullMode = ext::vulkan::enums::CullMode::NONE;

			graphic.material.metadata.autoInitializeUniformBuffers = false;
			graphic.material.attachShader( limen::io::resolveURI( limen::io::root + "/shaders/base/worldtext/vert.spv" ), ext::vulkan::enums::Shader::VERTEX );
			graphic.material.attachShader( limen::io::resolveURI( limen::io::root + "/shaders/base/worldtext/frag.spv" ), ext::vulkan::enums::Shader::FRAGMENT );
			graphic.material.metadata.autoInitializeUniformBuffers = true;
			{
				auto& shader = graphic.material.getShader( "vertex" );
				shader.aliasBuffer( "camera", ext::vulkan::sceneArray( graphScene, limen::renderer::SceneArray::CAMERA ) );
				shader.aliasBuffer( "portals", ext::vulkan::sceneArray( graphScene, limen::renderer::SceneArray::PORTALS ) );
				shader.setSpecializationConstants({ { "PASSES", (uint32_t) 6 }, { "SCREEN", (uint32_t) ( screenSize ? 1 : 0 ) } });
			}
			graphic.material.getShader( "fragment" ).aliasBuffer( "portals", ext::vulkan::sceneArray( graphScene, limen::renderer::SceneArray::PORTALS ) );
			graphic.material.addTexture( "samplerTexture" ).aliasTexture( texture );
			graphic.initialize();
			graphic.initializeMesh( batch.mesh );
			batch.bound = atlas;
			batch.drawn = true;
		} else {
			if ( batch.bound != atlas ) {
				graphic.material.textures.clear();
				graphic.material.addTexture( "samplerTexture" ).aliasTexture( texture );
				graphic.updateAllDescriptorSets(); // the sets hold the old image's view, not the texture
				batch.bound = atlas;
			}
			if ( graphic.updateMesh( batch.mesh ) ) ext::vulkan::rerecordGraphic( graphic );
		}
	}
}

void ext::vulkan::worldSprites( const limen::renderer::WorldSprites& frame ) {
	if ( frame.sprites.empty() && ::spriteBatches.empty() ) return;
	if ( limen::scene::scenes.empty() ) return;
	// each texture's and way's, theirs in the order given
	// (a portal's frame: its own shader, its ramp beside its noise)
	struct Group { limen::renderer::TextureId texture, ramp = 0; bool depth; uint32_t blend; bool view = false; limen::stl::vector<SpriteVertex> vertices; limen::stl::vector<uint32_t> indices; };
	limen::stl::unordered_map<limen::stl::string, Group> groups;
	for ( const auto& sprite : frame.sprites ) {
		auto& group = groups[FMT_FORMAT( "world:sprites:{}:{}:{}:{}:{}", sprite.texture, sprite.depth ? 1 : 0, (int) sprite.blend, sprite.view ? 1 : 0, sprite.ramp )];
		group.texture = sprite.texture; group.depth = sprite.depth; group.blend = sprite.blend; group.view = sprite.view; group.ramp = sprite.ramp;
		const pod::Vector4f color = sprite.color;
		const uint32_t at = (uint32_t) group.vertices.size();
		const pod::Vector2f uvs[4] = { { sprite.uv.x, sprite.uv.w }, { sprite.uv.x, sprite.uv.y }, { sprite.uv.z, sprite.uv.y }, { sprite.uv.z, sprite.uv.w } };
		const bool fixed = sprite.facing == limen::renderer::WorldSprite::FIXED;
		for ( int i = 0; i < 4; ++i ) {
			const auto& c = sprite.corners[i];
			group.vertices.emplace_back( SpriteVertex{ fixed ? c : sprite.at, uvs[i], color, fixed ? pod::Vector3f{} : pod::Vector3f{ c.x, c.y, (float) sprite.facing }, sprite.axis } );
		}
		group.indices.insert( group.indices.end(), { at, at + 1, at + 2, at, at + 2, at + 3 } );
	}
	const auto graphScene = limen::graph::ofCurrentScene<limen::graph::Drawn>().scene;
	auto* held = ext::vulkan::immediatesOf( graphScene );
	if ( !held ) return;
	auto& graphics = *held;
	// what was drawn and has none now: drawn as nothing (a quad of no size)
	for ( auto& [ key, batch ] : ::spriteBatches ) if ( batch.drawn && !groups.count( key ) ) {
		auto& group = groups[key];
		group.texture = 0; group.depth = true; group.blend = 0;
		group.vertices.resize( 4 ); group.indices = { 0, 1, 2, 0, 2, 3 };
	}
	static limen::stl::vector<ext::vulkan::BufferWrite> writes;
	writes.clear();
	for ( auto& [ key, group ] : groups ) {
		auto& batch = ::spriteBatches[key];
		batch.mesh.clear();
		batch.mesh.bind<SpriteVertex, uint32_t>();
		batch.mesh.insertVertices( group.vertices );
		batch.mesh.insertIndices( group.indices );
		batch.mesh.generateIndirect();
		::roomy<SpriteVertex>( batch.mesh );
		// (drawn in a scene before this one: this scene's has none to draw as nothing; one is made only to draw something)
		if ( !group.texture && !graphics.count( key ) ) { batch.drawn = false; continue; }
		auto& graphic = graphics[key];
		// (what fits where it is: written with the others' in one copy after)
		if ( graphic.initialized ) { if ( graphic.updateMesh( batch.mesh, &writes ) ) ext::vulkan::rerecordGraphic( graphic ); batch.drawn = group.texture != 0; continue; }
		if ( !group.texture ) continue;
		std::lock_guard<std::mutex> lock( ::texturesMutex );
		const auto& texture = ::valid( group.texture ) ? ::textures[group.texture].texture : ext::vulkan::Texture2D::empty;
		const auto& ramp = ::valid( group.ramp ) ? ::textures[group.ramp].texture : ext::vulkan::Texture2D::empty;
		graphic.device = &ext::vulkan::device;
		graphic.material.device = &ext::vulkan::device;
		graphic.descriptor.depth.test = group.depth;
		graphic.descriptor.depth.write = false;
		graphic.descriptor.renderTarget = 1; // "forward"
		if ( group.view ) graphic.descriptor.aux = 2; // (in the view models' band of depth: the forward pass draws it there)
		graphic.descriptor.blend.enabled = true;
		// one that multiplies what is behind twice by its texel (Source's DecalModulate: grey leaves it, darker darkens, lighter lightens: a
		// window's cracks), which the forward pass's premultiplied blend cannot: what is drawn times what is behind, twice over
		if ( group.blend == limen::renderer::WorldSprite::MODULATE ) {
			auto& blend = graphic.descriptor.blend;
			blend.own = true;
			blend.srcColorBlendFactor = VK_BLEND_FACTOR_DST_COLOR; blend.dstColorBlendFactor = VK_BLEND_FACTOR_SRC_COLOR; blend.colorBlendOp = VK_BLEND_OP_ADD;
			blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO; blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE; blend.alphaBlendOp = VK_BLEND_OP_ADD;
		}
		graphic.descriptor.cullMode = ext::vulkan::enums::CullMode::NONE;
		graphic.material.metadata.autoInitializeUniformBuffers = false;
		graphic.material.attachShader( limen::io::resolveURI( limen::io::root + "/shaders/base/sprite/vert.spv" ), ext::vulkan::enums::Shader::VERTEX );
		graphic.material.attachShader( limen::io::resolveURI( limen::io::root + ( group.ramp ? "/shaders/base/sprite/frame.spv" : "/shaders/base/sprite/frag.spv" ) ), ext::vulkan::enums::Shader::FRAGMENT );
		graphic.material.metadata.autoInitializeUniformBuffers = true;
		{
			auto& shader = graphic.material.getShader( "vertex" );
			shader.aliasBuffer( "camera", ext::vulkan::sceneArray( graphScene, limen::renderer::SceneArray::CAMERA ) );
			shader.aliasBuffer( "portals", ext::vulkan::sceneArray( graphScene, limen::renderer::SceneArray::PORTALS ) );
			shader.setSpecializationConstants({ { "PASSES", (uint32_t) 6 } });
		}
		if ( !group.ramp ) graphic.material.getShader( "fragment" ).setSpecializationConstants({ { "BLEND", group.blend } });
		graphic.material.getShader( "fragment" ).aliasBuffer( "portals", ext::vulkan::sceneArray( graphScene, limen::renderer::SceneArray::PORTALS ) );
		graphic.material.addTexture( "samplerTexture" ).aliasTexture( texture );
		if ( group.ramp ) graphic.material.addTexture( "samplerRamp" ).aliasTexture( ramp );
		graphic.initialize();
		graphic.initializeMesh( batch.mesh );
		batch.drawn = true;
	}
	ext::vulkan::updateBuffers( writes );
}
// particles moved on the GPU: an emitter a scene graphic in the forward pass, its cap's quads drawn from its places (base/particles/vert), which its compute
// pipeline ("particles", dispatched before the frame's passes) sends out and moves each frame by what its emitter's buffer says
namespace {
	struct ParticleVertex {
		pod::Vector3f position; // its corner (x, y), its place (z)
		static limen::stl::vector<limen::renderer::AttributeDescriptor> descriptor;
	};
}
LIMEN_VERTEX_DESCRIPTOR(ParticleVertex,
	LIMEN_VERTEX_DESCRIPTION(ParticleVertex, R32G32B32_SFLOAT, position)
)
namespace {
	// its emitter's buffer, as common/particles.slangh reads it
	struct GpuAttractor { pod::Matrix4f inverse; pod::Vector4f middle, axis, extents, rest; };
	struct GpuEmitter {
		pod::Matrix4f model, inverse;
		pod::Vector4f velocity, extents, direction, gravity, motion, size, colorStart, colorEnd, sheet;
		uint32_t spawn[4] = {}, flags[4] = {};
		pod::Vector4f time, region;
		GpuAttractor attractors[8];
	};
	static_assert( sizeof( GpuAttractor ) == 8 * 16 && offsetof( GpuEmitter, attractors ) == 21 * 16, "common/particles.slangh's rows" );
	// an emitter's graphic (by its key among the scene's) and its buffers: its places, its frame's emitter. Its emitter gone, it is told so once (its
	// particles go) and kept for the next emitter of its shape (its cap, picture and blend) from the frame after: an effect played again (a portal's,
	// a shot's) makes no graphic, so no pipelines and no recording of every draw again
	struct ParticleBatch {
		limen::Mesh mesh;
		size_t emitterBuffer = 0, placesBuffer = 0;
		size_t owner = 0; // its emitter's uid, 0 none
		uint32_t cap = 0; uint64_t texture = 0; int blend = 0; // its shape
		bool seen = false;
		uint64_t told = 0; // the frame its particles were told gone in (0: not told)
	};
	limen::stl::unordered_map<limen::stl::string, ParticleBatch> particleBatches;
	limen::stl::unordered_map<size_t, limen::stl::string> particleOwners; // an emitter's batch's key
	uint64_t particleFrames = 0, particleKeys = 0;

	GpuEmitter gpuEmitterOf( const limen::renderer::ParticleEmitterFrame& e, const limen::stl::vector<pod::ParticleAttractor>& attractors, float dt ) {
		const auto& s = e.settings;
		GpuEmitter g;
		g.model = e.model;
		g.inverse = limen::matrix::inverse( e.model );
		g.velocity = { e.velocity.x, e.velocity.y, e.velocity.z, s.inherit };
		g.extents = { s.extents.x, s.extents.y, s.extents.z, (float) s.shape };
		g.direction = { s.direction.x, s.direction.y, s.direction.z, s.spread };
		pod::Vector3f gravity = s.gravity;
		if ( s.local ) { const auto turned = limen::matrix::multiply( g.inverse, pod::Vector4f{ gravity.x, gravity.y, gravity.z, 0.0f } ); gravity = { turned.x, turned.y, turned.z }; }
		g.gravity = { gravity.x, gravity.y, gravity.z, s.damping };
		g.motion = { s.speed.x, s.speed.y, s.lifetime.x, s.lifetime.y };
		g.size = { s.size.x, s.size.y, s.stretch, s.facing == pod::ParticleSettings::VELOCITY ? 1.0f : s.facing == pod::ParticleSettings::LEVEL ? 2.0f : 0.0f };
		g.colorStart = s.colorStart; g.colorEnd = s.colorEnd;
		g.sheet = { (float) std::max<uint32_t>( e.columns, 1 ), (float) std::max<uint32_t>( e.rows, 1 ), e.fps, e.aspect };
		g.spawn[0] = (uint32_t) e.spawned; g.spawn[1] = e.count; g.spawn[2] = std::max<uint32_t>( s.cap, 1 ); g.spawn[3] = s.seed;
		uint32_t pulling = 0;
		for ( const auto& a : attractors ) {
			if ( pulling >= 8 ) break;
			if ( !( a.mask & s.mask ) || a.strength == 0.0f ) continue;
			auto& to = g.attractors[pulling++];
			to.inverse = limen::matrix::inverse( a.model );
			to.middle = { a.model(0,3), a.model(1,3), a.model(2,3), a.shape == pod::ParticleAttractor::BOX ? 1.0f : 0.0f };
			pod::Vector3f axis = { -a.model(0,2), -a.model(1,2), -a.model(2,2) };
			const float length = limen::vector::norm( axis );
			axis = length > 1.0e-12f ? axis / length : pod::Vector3f{};
			to.axis = { axis.x, axis.y, axis.z, 0.0f };
			to.extents = { a.extents.x, a.extents.y, a.extents.z, a.strength };
			uint32_t mask = a.mask;
			float maskBits; std::memcpy( &maskBits, &mask, sizeof( maskBits ) );
			to.rest = { a.attenuation, a.directionality, maskBits, 0.0f };
		}
		g.flags[0] = ( s.surface ? 1u : 0u ) | ( s.local ? 2u : 0u ); g.flags[1] = s.mask; g.flags[2] = pulling;
		g.time = { dt, s.radial.x, s.radial.y, 0 };
		g.region = e.region;
		return g;
	}
}
void ext::vulkan::particles( const limen::renderer::Particles& frame ) {
	if ( frame.emitters.empty() && ::particleBatches.empty() ) return;
	if ( limen::scene::scenes.empty() ) return;
	const auto graphScene = limen::graph::ofCurrentScene<limen::graph::Drawn>().scene;
	auto* held = ext::vulkan::immediatesOf( graphScene );
	if ( !held ) return;
	auto& graphics = *held;
	// (another scene's graphics: its batches went with it)
	static limen::renderer::SceneId batchesScene = 0;
	if ( batchesScene != graphScene ) { ::particleBatches.clear(); ::particleOwners.clear(); batchesScene = graphScene; }
	++::particleFrames;
	for ( auto& [ key, batch ] : ::particleBatches ) batch.seen = false;
	// the frame's emitters' buffers written together, one copy (each its own copy was a staging buffer and a submission an emitter a frame)
	static limen::stl::vector<GpuEmitter> written;
	static limen::stl::vector<ext::vulkan::BufferWrite> writes;
	written.clear(); writes.clear();
	written.reserve( 2 * frame.emitters.size() + ::particleBatches.size() ); // (what writes point at does not move)
	for ( const auto& e : frame.emitters ) {
		// its batch: its own while its shape holds, else one of its shape another emitter left, else a new one
		const uint32_t cap = std::max<uint32_t>( e.settings.cap, 1 );
		const auto fits = [&]( const ParticleBatch& b ) { return b.cap == cap && b.texture == (uint64_t) e.texture && b.blend == (int) e.blend; };
		limen::stl::string key;
		if ( auto own = ::particleOwners.find( e.owner ); own != ::particleOwners.end() ) {
			if ( fits( ::particleBatches[own->second] ) ) key = own->second;
			else { ::particleBatches[own->second].owner = 0; ::particleOwners.erase( own ); }
		}
		if ( key.empty() ) {
			for ( auto& [ k, b ] : ::particleBatches ) if ( !b.owner && b.told && b.told < ::particleFrames && fits( b ) ) { key = k; break; }
			if ( key.empty() ) key = FMT_FORMAT( "particles:{}:{}:{}:{}", ++::particleKeys, cap, e.texture, (int) e.blend );
			::particleOwners[e.owner] = key;
		}
		auto& batch = ::particleBatches[key];
		batch.seen = true; batch.owner = e.owner; batch.told = 0;
		batch.cap = cap; batch.texture = (uint64_t) e.texture; batch.blend = (int) e.blend;
		const GpuEmitter gpu = ::gpuEmitterOf( e, frame.attractors, frame.dt );
		auto& graphic = graphics[key];
		if ( graphic.initialized ) { writes.emplace_back( ext::vulkan::BufferWrite{ &graphic.buffers.at( batch.emitterBuffer ), &written.emplace_back( gpu ), sizeof( GpuEmitter ) } ); continue; }
		// its quads, each a place's
		limen::stl::vector<ParticleVertex> vertices;
		limen::stl::vector<uint32_t> indices;
		vertices.reserve( cap * 4 ); indices.reserve( cap * 6 );
		for ( uint32_t i = 0; i < cap; ++i ) {
			const uint32_t at = (uint32_t) vertices.size();
			for ( const pod::Vector2f c : { pod::Vector2f{ -1, -1 }, pod::Vector2f{ -1, 1 }, pod::Vector2f{ 1, 1 }, pod::Vector2f{ 1, -1 } } ) vertices.emplace_back( ParticleVertex{ { c.x, c.y, (float) i } } );
			indices.insert( indices.end(), { at, at + 1, at + 2, at, at + 2, at + 3 } );
		}
		batch.mesh.bind<ParticleVertex, uint32_t>();
		batch.mesh.insertVertices( vertices );
		batch.mesh.insertIndices( indices );
		batch.mesh.generateIndirect();
		std::lock_guard<std::mutex> lock( ::texturesMutex );
		const auto& texture = ::valid( e.texture ) ? ::textures[e.texture].texture : ext::vulkan::Texture2D::empty;
		graphic.device = &ext::vulkan::device;
		graphic.material.device = &ext::vulkan::device;
		graphic.descriptor.depth.test = true;
		graphic.descriptor.depth.write = false;
		graphic.descriptor.renderTarget = 1; // "forward"
		graphic.descriptor.blend.enabled = true;
		if ( e.blend == limen::renderer::WorldSprite::MODULATE ) {
			auto& blend = graphic.descriptor.blend;
			blend.own = true;
			blend.srcColorBlendFactor = VK_BLEND_FACTOR_DST_COLOR; blend.dstColorBlendFactor = VK_BLEND_FACTOR_SRC_COLOR; blend.colorBlendOp = VK_BLEND_OP_ADD;
			blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO; blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE; blend.alphaBlendOp = VK_BLEND_OP_ADD;
		}
		graphic.descriptor.cullMode = ext::vulkan::enums::CullMode::NONE;
		// its places (two float4s each, none alive) and its emitter's buffer, read by the compute and the vertex shader
		const limen::stl::vector<pod::Vector4f> places( cap * 2, pod::Vector4f{ 0, 0, 0, 0 } );
		batch.placesBuffer = graphic.initializeBuffer( (const void*) places.data(), places.size() * sizeof( pod::Vector4f ), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT );
		batch.emitterBuffer = graphic.initializeBuffer( (const void*) &gpu, sizeof( gpu ), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT );
		graphic.material.metadata.autoInitializeUniformBuffers = false;
		graphic.material.attachShader( limen::io::resolveURI( limen::io::root + "/shaders/base/particles/vert.spv" ), ext::vulkan::enums::Shader::VERTEX );
		graphic.material.attachShader( limen::io::resolveURI( limen::io::root + "/shaders/base/sprite/frag.spv" ), ext::vulkan::enums::Shader::FRAGMENT );
		graphic.material.attachShader( limen::io::resolveURI( limen::io::root + "/shaders/base/particles/comp.spv" ), ext::vulkan::enums::Shader::COMPUTE, "particles" );
		graphic.material.metadata.autoInitializeUniformBuffers = true;
		{
			auto& shader = graphic.material.getShader( "vertex" );
			shader.aliasBuffer( "camera", ext::vulkan::sceneArray( graphScene, limen::renderer::SceneArray::CAMERA ) );
			shader.aliasBuffer( "portals", ext::vulkan::sceneArray( graphScene, limen::renderer::SceneArray::PORTALS ) );
			shader.aliasBuffer( "emitter", graphic.buffers.at( batch.emitterBuffer ) );
			shader.aliasBuffer( "particles", graphic.buffers.at( batch.placesBuffer ) );
			shader.setSpecializationConstants({ { "PASSES", (uint32_t) 6 } });
		}
		{
			auto& shader = graphic.material.getShader( "compute", "particles" );
			shader.aliasBuffer( "emitter", graphic.buffers.at( batch.emitterBuffer ) );
			shader.aliasBuffer( "particles", graphic.buffers.at( batch.placesBuffer ) );
		}
		graphic.material.getShader( "fragment" ).setSpecializationConstants({ { "BLEND", (uint32_t) e.blend } });
		graphic.material.getShader( "fragment" ).aliasBuffer( "portals", ext::vulkan::sceneArray( graphScene, limen::renderer::SceneArray::PORTALS ) );
		graphic.material.addTexture( "samplerTexture" ).aliasTexture( texture );
		graphic.initialize();
		graphic.initializeMesh( batch.mesh );
		ext::vulkan::adoptGraphic( graphic );
	}
	// one whose emitter is gone: its particles gone too, told once, and it free for another of its shape
	for ( auto& [ key, batch ] : ::particleBatches ) {
		if ( batch.seen || batch.told ) continue;
		if ( batch.owner ) { if ( auto own = ::particleOwners.find( batch.owner ); own != ::particleOwners.end() && own->second == key ) ::particleOwners.erase( own ); batch.owner = 0; }
		auto found = graphics.find( key );
		if ( found == graphics.end() || !found->second.initialized ) continue;
		GpuEmitter gone;
		gone.spawn[2] = batch.cap; gone.flags[0] = 4u; // (all its places: the compute goes no further than its cap)
		writes.emplace_back( ext::vulkan::BufferWrite{ &found->second.buffers.at( batch.emitterBuffer ), &written.emplace_back( gone ), sizeof( GpuEmitter ) } );
		batch.told = ::particleFrames;
	}
	ext::vulkan::updateBuffers( writes );
}
void ext::vulkan::debug( const limen::renderer::Debug& frame ) {
	if ( limen::scene::scenes.empty() ) return;
	const auto graphScene = limen::graph::ofCurrentScene<limen::graph::Drawn>().scene;
	auto* held = ext::vulkan::immediatesOf( graphScene );
	if ( !held ) return;
	auto& graphics = *held;

	if ( !( frame.lines.empty() && ::debugLinesNone ) ) {
		::debugLinesNone = frame.lines.empty();
		limen::stl::vector<DebugLineVertex> vertices;
		vertices.reserve( std::max<size_t>( 2, frame.lines.size() ) );
		for ( const auto& v : frame.lines ) vertices.emplace_back( DebugLineVertex{ v.position, v.color } );
		if ( vertices.empty() ) vertices.resize( 2 ); // (a line of no length: a draw with nothing bound is not one to record)
		::debugLines.clear();
		::debugLines.bind<DebugLineVertex>();
		::debugLines.insertVertices<DebugLineVertex>( vertices );
		::debugLines.generateIndirect();

		auto& graphic = graphics["immediate:lines"];
		if ( !graphic.initialized ) {
			graphic.device = &ext::vulkan::device;
			graphic.material.device = &ext::vulkan::device;
			// to-do: bin by descriptor instead of one global set
			graphic.descriptor.depth.test = frame.depth;
			graphic.descriptor.depth.write = false;
			graphic.descriptor.renderTarget = 1; // "forward"
			graphic.descriptor.topology = ext::vulkan::enums::PrimitiveTopology::LINE_LIST;
			graphic.descriptor.fill = ext::vulkan::enums::PolygonMode::LINE;
			graphic.descriptor.lineWidth = frame.width; // fixed at creation: a later scale change applies to the next scene
			graphic.material.metadata.autoInitializeUniformBuffers = false;
			graphic.material.attachShader( limen::io::resolveURI( limen::io::root + "/shaders/base/line/vert.spv" ), ext::vulkan::enums::Shader::VERTEX );
			graphic.material.attachShader( limen::io::resolveURI( limen::io::root + "/shaders/base/line/frag.spv" ), ext::vulkan::enums::Shader::FRAGMENT );
			graphic.material.metadata.autoInitializeUniformBuffers = true;
			{
				auto& shader = graphic.material.getShader( "vertex" );
				shader.aliasBuffer( "camera", ext::vulkan::sceneArray( graphScene, limen::renderer::SceneArray::CAMERA ) );
				shader.setSpecializationConstants({ { "PASSES", (uint32_t) 6 } });
			}
			graphic.initialize();
			graphic.initializeMesh( ::debugLines );
		} else if ( graphic.updateMesh( ::debugLines ) ) ext::vulkan::rerecordGraphic( graphic );
	}

	if ( !( frame.labels.empty() && ::debugLabelsNone ) ) {
		::debugLabelsNone = frame.labels.empty();
		limen::stl::vector<WorldVertex> vertices;
		limen::stl::vector<uint32_t> indices;
		for ( const auto& g : frame.labels ) {
			const uint32_t at = (uint32_t) vertices.size();
			vertices.emplace_back( WorldVertex{ g.anchor, { g.uv.x, g.uv.w }, g.color, { g.box.x, g.box.y + g.box.w } } );
			vertices.emplace_back( WorldVertex{ g.anchor, { g.uv.x, g.uv.y }, g.color, { g.box.x, g.box.y } } );
			vertices.emplace_back( WorldVertex{ g.anchor, { g.uv.z, g.uv.y }, g.color, { g.box.x + g.box.z, g.box.y } } );
			vertices.emplace_back( WorldVertex{ g.anchor, { g.uv.z, g.uv.w }, g.color, { g.box.x + g.box.z, g.box.y + g.box.w } } );
			indices.insert( indices.end(), { at, at + 1, at + 2, at, at + 2, at + 3 } );
		}
		if ( vertices.empty() ) { vertices.resize( 4 ); indices = { 0, 1, 2, 0, 2, 3 }; } // (a glyph of no size)
		::debugLabels.clear();
		::debugLabels.bind<WorldVertex, uint32_t>();
		::debugLabels.insertVertices( vertices );
		::debugLabels.insertIndices( indices );
		::debugLabels.generateIndirect();

		auto& graphic = graphics["immediate:texts"];
		std::lock_guard<std::mutex> lock( ::texturesMutex );
		const std::pair<limen::renderer::TextureId, uint32_t> atlas = { frame.atlas, ::textures[frame.atlas < ::textures.size() ? frame.atlas : 0].version };
		const auto& texture = ::valid( frame.atlas ) ? ::textures[frame.atlas].texture : ext::vulkan::Texture2D::empty;
		if ( !graphic.initialized ) {
			graphic.device = &ext::vulkan::device;
			graphic.material.device = &ext::vulkan::device;
			graphic.descriptor.depth.test = frame.depth;
			graphic.descriptor.depth.write = false;
			graphic.descriptor.renderTarget = 1; // "forward"
			graphic.descriptor.blend.enabled = true;
			graphic.descriptor.cullMode = ext::vulkan::enums::CullMode::NONE;
			graphic.material.metadata.autoInitializeUniformBuffers = false;
			graphic.material.attachShader( limen::io::resolveURI( limen::io::root + "/shaders/base/textured/vert.spv" ), ext::vulkan::enums::Shader::VERTEX );
			graphic.material.attachShader( limen::io::resolveURI( limen::io::root + "/shaders/base/textured/frag.spv" ), ext::vulkan::enums::Shader::FRAGMENT );
			graphic.material.metadata.autoInitializeUniformBuffers = true;
			{
				auto& shader = graphic.material.getShader( "vertex" );
				shader.aliasBuffer( "camera", ext::vulkan::sceneArray( graphScene, limen::renderer::SceneArray::CAMERA ) );
				shader.setSpecializationConstants({ { "PASSES", (uint32_t) 6 } });
			}
			graphic.material.addTexture( "samplerTexture" ).aliasTexture( texture );
			graphic.initialize();
			graphic.initializeMesh( ::debugLabels );
			::debugBound = atlas;
		} else {
			if ( ::debugBound != atlas ) {
				graphic.material.textures.clear();
				graphic.material.addTexture( "samplerTexture" ).aliasTexture( texture );
				graphic.updateAllDescriptorSets(); // the sets hold the old image's view, not the texture
				::debugBound = atlas;
			}
			if ( graphic.updateMesh( ::debugLabels ) ) ext::vulkan::rerecordGraphic( graphic );
		}
	}
}
// the world text's and the debug's graphics: the backend's, a set for each scene whose camera they read; a scene let go of takes its set with it, a few ticks on (frames in flight)
namespace {
	limen::stl::unordered_map<limen::renderer::SceneId, ext::vulkan::Graphics> immediates;
	struct Gone { ext::vulkan::Graphics graphics; uint8_t ticks = 8; };
	limen::stl::vector<Gone> gone;
}
ext::vulkan::Graphics* ext::vulkan::immediatesOf( limen::renderer::SceneId scene ) { return scene ? &::immediates[scene] : NULL; }
void ext::vulkan::immediateGraphics( limen::stl::vector<ext::vulkan::Graphic*>& out, bool initialized ) {
	for ( auto& [ scene, graphics ] : ::immediates ) {
		if ( !ext::vulkan::sceneLive( scene ) ) continue;
		for ( auto& [ _, graphic ] : graphics ) if ( graphic.initialized == initialized && graphic.process ) out.emplace_back( &graphic );
	}
}
void ext::vulkan::tickImmediates( bool all ) {
	for ( auto it = ::immediates.begin(); it != ::immediates.end(); ) {
		if ( !all && ext::vulkan::sceneLive( it->first ) ) { ++it; continue; }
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
