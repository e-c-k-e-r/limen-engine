#if UF_USE_VULKAN
#include <uf/ext/vulkan/vulkan.h>
#include "backend.h"
#include <uf/ext/vulkan/graphic.h>
#include <uf/ext/vulkan/rendermodes/rendertarget.h>
#include <uf/utils/mesh/mesh.h>
#include <uf/utils/time/time.h>
#include <uf/utils/io/file.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/graph/graph.h>
#include <cstring>
#include <mutex>

// textures the engine asks for by id, and the 2D layer over everything (the Gui's render mode, made with the renderer)
namespace {
	struct ImmediateVertex {
		pod::Vector2f position;
		pod::Vector2f uv;
		pod::Vector4f color;
		pod::Vector2f style;
		pod::Vector4f shape; // a round box's half size, radius and edge
		static uf::stl::vector<uf::renderer::AttributeDescriptor> descriptor;
	};
}
UF_VERTEX_DESCRIPTOR(ImmediateVertex,
	UF_VERTEX_DESCRIPTION(ImmediateVertex, R32G32_SFLOAT, position)
	UF_VERTEX_DESCRIPTION(ImmediateVertex, R32G32_SFLOAT, uv)
	UF_VERTEX_DESCRIPTION(ImmediateVertex, R32G32B32A32_SFLOAT, color)
	UF_VERTEX_DESCRIPTION(ImmediateVertex, R32G32_SFLOAT, style)
	UF_VERTEX_DESCRIPTION(ImmediateVertex, R32G32B32A32_SFLOAT, shape)
)

namespace {
	struct Entry { ext::vulkan::Texture2D texture; uf::renderer::TextureDesc desc; uint32_t version = 0; bool live = false; };
	std::mutex texturesMutex;
	uf::stl::vector<Entry> textures( 1 ); // [0]: none
	uf::stl::vector<uf::renderer::TextureId> unused;
	bool valid( uf::renderer::TextureId id ) { return id > 0 && id < ::textures.size() && ::textures[id].live; }
	// what it is made of, as its description has it (its layers, a cube's 6 faces, stacked down the image)
	void load( Entry& entry, const uf::Image& image ) {
		const auto& desc = entry.desc;
		entry.texture = ext::vulkan::Texture2D{};
		const auto filter = desc.filter == uf::renderer::TextureFilter::NEAREST ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
		const auto address = desc.address == uf::renderer::TextureAddress::CLAMP_TO_EDGE ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE : desc.address == uf::renderer::TextureAddress::MIRRORED_REPEAT ? VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT : VK_SAMPLER_ADDRESS_MODE_REPEAT;
		entry.texture.sampler.descriptor.filter.min = entry.texture.sampler.descriptor.filter.mag = filter;
		entry.texture.sampler.descriptor.addressMode.u = entry.texture.sampler.descriptor.addressMode.v = entry.texture.sampler.descriptor.addressMode.w = address;
		entry.texture.srgb = desc.srgb;
		if ( !desc.mips ) entry.texture.mips = 0;
		const auto size = image.getDimensions();
		if ( desc.kind == uf::renderer::TextureKind::FLAT && desc.layers <= 1 && size.x > 1 && size.y == 1 ) {
			// (one row high an image is made 1D, which the table's 2D slots cannot hold: the row twice is the same texture as 2D)
			auto pixels = image.getPixels();
			pixels.insert( pixels.end(), image.getPixels().begin(), image.getPixels().end() );
			uf::Image twice;
			twice.loadFromBuffer( pixels, { size.x, 2 }, image.getBpp() / std::max<size_t>( 1, image.getChannels() ), image.getChannels() );
			return entry.texture.loadFromImage( twice );
		}
		if ( desc.layers <= 1 || size.y % desc.layers != 0 ) return entry.texture.loadFromImage( image );
		uf::Image layered; // (its pixels, a layer high: the texture is made of as many as it says, 6 a cube)
		layered.loadFromBuffer( image.getPixels(), { size.x, size.y / desc.layers }, image.getBpp() / std::max<size_t>( 1, image.getChannels() ), image.getChannels() );
		entry.texture.layers = desc.layers;
		entry.texture.loadFromImage( layered );
	}

	ext::vulkan::RenderTargetRenderMode* gui = NULL;
	ext::vulkan::Graphic* immediate = NULL;
	uf::Mesh mesh;
	// what its buffers have: a frame the same as the one before is not uploaded again
	uf::stl::vector<ImmediateVertex> drawnVertices;
	uf::stl::vector<uint32_t> drawnIndices;
	uf::stl::vector<std::pair<uf::renderer::TextureId, uint32_t>> bound; // the graphic's textures, as they were when bound
	bool sameVertex( const ImmediateVertex& a, const ImmediateVertex& b ) { // (by its fields: the padding between them is anything)
		return !memcmp( &a.position, &b.position, sizeof( a.position ) ) && !memcmp( &a.uv, &b.uv, sizeof( a.uv ) ) && !memcmp( &a.color, &b.color, sizeof( a.color ) ) && !memcmp( &a.style, &b.style, sizeof( a.style ) ) && !memcmp( &a.shape, &b.shape, sizeof( a.shape ) );
	}
	bool boundAre( const uf::stl::vector<uf::renderer::TextureId>& ids ) {
		std::lock_guard<std::mutex> lock( ::texturesMutex );
		if ( ids.size() != ::bound.size() ) return false;
		for ( size_t i = 0; i < ids.size(); ++i ) if ( ::bound[i].first != ids[i] || ::bound[i].second != ::textures[ids[i] < ::textures.size() ? ids[i] : 0].version ) return false;
		return true;
	}
	void bindTextures( ext::vulkan::Graphic& graphic, const uf::stl::vector<uf::renderer::TextureId>& ids ) {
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
		static uf::stl::vector<uf::renderer::AttributeDescriptor> descriptor;
	};
}
UF_VERTEX_DESCRIPTOR(WorldVertex,
	UF_VERTEX_DESCRIPTION(WorldVertex, R32G32B32_SFLOAT, position)
	UF_VERTEX_DESCRIPTION(WorldVertex, R32G32_SFLOAT, uv)
	UF_VERTEX_DESCRIPTION(WorldVertex, R32G32B32A32_SFLOAT, color)
	UF_VERTEX_DESCRIPTION(WorldVertex, R32G32_SFLOAT, offset)
)
namespace {
	struct WorldBatch { uf::Mesh mesh; bool drawn = false; std::pair<uf::renderer::TextureId, uint32_t> bound = {}; };
	WorldBatch worldBatches[4];
	uf::stl::string worldKeyOf( size_t index ) { return FMT_FORMAT( "world:text:{}", index ); }
}

// debug lines and labels: scene graphics in the forward pass (labels turned to the eye by their shader)
namespace {
	struct DebugLineVertex {
		pod::Vector3f position;
		pod::Vector4f color;
		static uf::stl::vector<uf::renderer::AttributeDescriptor> descriptor;
	};
}
UF_VERTEX_DESCRIPTOR(DebugLineVertex,
	UF_VERTEX_DESCRIPTION(DebugLineVertex, R32G32B32_SFLOAT, position)
	UF_VERTEX_DESCRIPTION(DebugLineVertex, R32G32B32A32_SFLOAT, color)
)
namespace {
	uf::Mesh debugLines, debugLabels;
	bool debugLinesNone = false, debugLabelsNone = true; // what their graphics last got was nothing (sent once)
	std::pair<uf::renderer::TextureId, uint32_t> debugBound = {};
}

VkDescriptorImageInfo ext::vulkan::textureInfo( uf::renderer::TextureId id, uf::renderer::TextureKind kind ) {
	std::lock_guard<std::mutex> lock( ::texturesMutex );
	const bool cube = kind == uf::renderer::TextureKind::CUBE;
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
bool ext::vulkan::textureOf( uf::renderer::TextureId id, ext::vulkan::Texture& alias ) {
	std::lock_guard<std::mutex> lock( ::texturesMutex );
	if ( !::valid( id ) || !::textures[id].texture.generated() ) return false;
	alias.aliasTexture( ::textures[id].texture );
	return true;
}
uf::renderer::TextureId ext::vulkan::createTexture( const uf::Image& image, const uf::renderer::TextureDesc& desc ) {
	std::lock_guard<std::mutex> lock( ::texturesMutex );
	uf::renderer::TextureId id;
	if ( !::unused.empty() ) { id = ::unused.back(); ::unused.pop_back(); }
	else { id = (uf::renderer::TextureId) ::textures.size(); ::textures.emplace_back(); }
	auto& entry = ::textures[id];
	entry.desc = desc;
	::load( entry, image );
	entry.live = true;
	++entry.version;
	return id;
}
void ext::vulkan::updateTexture( uf::renderer::TextureId id, const uf::Image& image ) {
	std::lock_guard<std::mutex> lock( ::texturesMutex );
	if ( !::valid( id ) ) return;
	auto& entry = ::textures[id];
	entry.texture.destroy( true ); // (a frame in flight may still sample it)
	::load( entry, image );
	++entry.version;
}
void ext::vulkan::updateTextureRegion( uf::renderer::TextureId id, const uf::Image& image, const pod::Vector4ui& rect, uint32_t layer ) {
	std::lock_guard<std::mutex> lock( ::texturesMutex );
	if ( !::valid( id ) || !::textures[id].texture.generated() ) return;
	::textures[id].texture.updateRegion( image.getPixelsPtr(), image.getPixels().size(), rect.x, rect.y, rect.z, rect.w, layer ); // (in place: the same view, nothing to bind again)
}
void ext::vulkan::destroyTexture( uf::renderer::TextureId id ) {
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
	::debugLines.clear(); ::debugLabels.clear(); ::debugLinesNone = false; ::debugLabelsNone = true; ::debugBound = {};
	{
		std::lock_guard<std::mutex> lock( ::texturesMutex );
		for ( auto& entry : ::textures ) if ( entry.live ) entry.texture.destroy( false );
		::textures.clear(); ::textures.resize( 1 ); ::unused.clear();
	}
	if ( ::gui ) ext::vulkan::removeRenderMode( ::gui, true );
	::gui = NULL;
}

void ext::vulkan::overlay( const uf::renderer::Overlay& frame ) {
	if ( !::gui ) return;
	// the Gui layer's blitter (it is not tonemapped)
	if ( ::gui->blitter.material.hasShader( "fragment" ) ) {
		struct {
			float time = 0;
			float gamma = 1.0f;
			float exposure = 1.0f;
			uint32_t padding = 0;
		} uniforms = { .time = (float) uf::time::current };
		auto& shader = ::gui->blitter.material.getShader( "fragment" );
		shader.updateBuffer( (const void*) &uniforms, sizeof( uniforms ), shader.getUniformBuffer( "UBO" ) );
	}
	const bool made = ::immediate && ::immediate->initialized;
	if ( frame.vertices.empty() && !made ) return;

	const pod::Vector2f size = { (float) ext::vulkan::settings::width, (float) ext::vulkan::settings::height };
	uf::stl::vector<ImmediateVertex> vertices;
	vertices.reserve( frame.vertices.size() );
	for ( const auto& v : frame.vertices ) vertices.emplace_back( ImmediateVertex{ { v.position.x / size.x * 2.0f - 1.0f, v.position.y / size.y * 2.0f - 1.0f }, v.uv, v.color, v.style, v.shape } );
	uf::stl::vector<uint32_t> indices = frame.indices;
	// (a frame with nothing is a quad of no size: a draw with no buffers bound is not one to record)
	const bool none = vertices.empty();
	if ( none ) { vertices.resize( 4 ); indices = { 0, 1, 2, 0, 2, 3 }; }
	const bool unchanged = made && indices == ::drawnIndices && std::equal( vertices.begin(), vertices.end(), ::drawnVertices.begin(), ::drawnVertices.end(), ::sameVertex );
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
		if ( !::gui->device || ::gui->renderTarget.passes.empty() ) return; // (its render mode is made on the renderer's first tick: something drawn from the first frame, the start menu, waits for it)
		graphic.device = &ext::vulkan::device;
		graphic.material.device = &ext::vulkan::device;
		graphic.descriptor.depth.test = false;
		graphic.descriptor.depth.write = false;
		graphic.descriptor.blend.enabled = true;
		graphic.descriptor.cullMode = ext::vulkan::enums::CullMode::NONE;
		graphic.material.metadata.autoInitializeUniformBuffers = false;
		graphic.material.attachShader( uf::io::resolveURI( uf::io::root + "/shaders/gui/immediate/vert.spv" ), ext::vulkan::enums::Shader::VERTEX );
		graphic.material.attachShader( uf::io::resolveURI( uf::io::root + "/shaders/gui/immediate/frag.spv" ), ext::vulkan::enums::Shader::FRAGMENT );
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
			if ( graphic.updateMesh( ::mesh ) ) ext::vulkan::states::rebuild = true;
			::drawnVertices.swap( vertices ); ::drawnIndices.swap( indices );
		}
	}
}
void ext::vulkan::worldText( const uf::renderer::WorldText& frame ) {
	bool any = !frame.glyphs.empty();
	for ( const auto& batch : ::worldBatches ) any = any || batch.drawn;
	if ( !any || uf::scene::scenes.empty() ) return;

	uf::stl::vector<WorldVertex> vertices[4];
	uf::stl::vector<uint32_t> indices[4];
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

	auto& scene = uf::scene::getCurrentScene();
	auto* held = ext::vulkan::immediatesOf( uf::graph::getStorage( scene ).scene );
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

		auto& graphic = graphics[::worldKeyOf( index )];
		std::lock_guard<std::mutex> lock( ::texturesMutex );
		const std::pair<uf::renderer::TextureId, uint32_t> atlas = { frame.atlas, ::textures[frame.atlas < ::textures.size() ? frame.atlas : 0].version };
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
			graphic.material.attachShader( uf::io::resolveURI( uf::io::root + "/shaders/base/worldtext/vert.spv" ), ext::vulkan::enums::Shader::VERTEX );
			graphic.material.attachShader( uf::io::resolveURI( uf::io::root + "/shaders/base/worldtext/frag.spv" ), ext::vulkan::enums::Shader::FRAGMENT );
			graphic.material.metadata.autoInitializeUniformBuffers = true;
			{
				auto& shader = graphic.material.getShader( "vertex" );
				shader.aliasBuffer( "camera", ext::vulkan::sceneArray( uf::graph::getStorage( scene ).scene, uf::renderer::SceneArray::CAMERA ) );
				shader.setSpecializationConstants({ { "PASSES", (uint32_t) 6 }, { "SCREEN", (uint32_t) ( screenSize ? 1 : 0 ) } });
			}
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
			if ( graphic.updateMesh( batch.mesh ) ) ext::vulkan::states::rebuild = true;
		}
	}
}

void ext::vulkan::debug( const uf::renderer::Debug& frame ) {
	if ( uf::scene::scenes.empty() ) return;
	auto& scene = uf::scene::getCurrentScene();
	auto* held = ext::vulkan::immediatesOf( uf::graph::getStorage( scene ).scene );
	if ( !held ) return;
	auto& graphics = *held;

	if ( !( frame.lines.empty() && ::debugLinesNone ) ) {
		::debugLinesNone = frame.lines.empty();
		uf::stl::vector<DebugLineVertex> vertices;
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
			graphic.descriptor.lineWidth = frame.width; // (made with the scene's lines: a scale changed later is taken by the next scene)
			graphic.material.metadata.autoInitializeUniformBuffers = false;
			graphic.material.attachShader( uf::io::resolveURI( uf::io::root + "/shaders/base/line/vert.spv" ), ext::vulkan::enums::Shader::VERTEX );
			graphic.material.attachShader( uf::io::resolveURI( uf::io::root + "/shaders/base/line/frag.spv" ), ext::vulkan::enums::Shader::FRAGMENT );
			graphic.material.metadata.autoInitializeUniformBuffers = true;
			{
				auto& shader = graphic.material.getShader( "vertex" );
				shader.aliasBuffer( "camera", ext::vulkan::sceneArray( uf::graph::getStorage( scene ).scene, uf::renderer::SceneArray::CAMERA ) );
				shader.setSpecializationConstants({ { "PASSES", (uint32_t) 6 } });
			}
			graphic.initialize();
			graphic.initializeMesh( ::debugLines );
		} else if ( graphic.updateMesh( ::debugLines ) ) ext::vulkan::states::rebuild = true; // to-do: rebuild the deferred mode only
	}

	if ( !( frame.labels.empty() && ::debugLabelsNone ) ) {
		::debugLabelsNone = frame.labels.empty();
		uf::stl::vector<WorldVertex> vertices;
		uf::stl::vector<uint32_t> indices;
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
		const std::pair<uf::renderer::TextureId, uint32_t> atlas = { frame.atlas, ::textures[frame.atlas < ::textures.size() ? frame.atlas : 0].version };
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
			graphic.material.attachShader( uf::io::resolveURI( uf::io::root + "/shaders/base/textured/vert.spv" ), ext::vulkan::enums::Shader::VERTEX );
			graphic.material.attachShader( uf::io::resolveURI( uf::io::root + "/shaders/base/textured/frag.spv" ), ext::vulkan::enums::Shader::FRAGMENT );
			graphic.material.metadata.autoInitializeUniformBuffers = true;
			{
				auto& shader = graphic.material.getShader( "vertex" );
				shader.aliasBuffer( "camera", ext::vulkan::sceneArray( uf::graph::getStorage( scene ).scene, uf::renderer::SceneArray::CAMERA ) );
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
			if ( graphic.updateMesh( ::debugLabels ) ) ext::vulkan::states::rebuild = true;
		}
	}
}
// the world text's and the debug's graphics: the backend's, a set for each scene whose camera they read; a scene let go of takes its set with it, a few ticks on (frames in flight)
namespace {
	uf::stl::unordered_map<uf::renderer::SceneId, ext::vulkan::Graphics> immediates;
	struct Gone { ext::vulkan::Graphics graphics; uint8_t ticks = 8; };
	uf::stl::vector<Gone> gone;
}
ext::vulkan::Graphics* ext::vulkan::immediatesOf( uf::renderer::SceneId scene ) { return scene ? &::immediates[scene] : NULL; }
void ext::vulkan::immediateGraphics( uf::stl::vector<ext::vulkan::Graphic*>& out, bool initialized ) {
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
