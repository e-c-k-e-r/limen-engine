#if UF_USE_OPENGL
#include <uf/ext/opengl/opengl.h>
#include "backend.h"
#include <uf/ext/opengl/rendermodes/deferred.h>
#include <mutex>

// a scene's view: its deferred render mode (registered as "", which is what the rest of the renderer looks it up by), created and given back here
namespace {
	std::mutex viewsMutex;
	// GL samples no cube map: the sky box's faces are six quads round the eye, drawn first (the render mode's underlay) with the camera's turn and no depth
	struct Sky {
		struct Vertex { pod::Vector3f position; pod::Vector2f uv; pod::Vector4f color; };
		uf::stl::vector<Vertex> vertices;
		uf::stl::vector<uint32_t> indices;
		ext::opengl::CommandBuffer commands;
		pod::Matrix4f view = uf::matrix::identity(), projection = uf::matrix::identity(); // the frame's, which its draws point at
	};
	struct View {
		ext::opengl::DeferredRenderMode* mode = NULL;
		uf::renderer::ViewSettings settings;
		uf::renderer::Camera camera;
		Sky* sky = NULL;
		uf::renderer::SceneId scene = 0; // what it draws (setScene)
	};
	uf::stl::vector<View> views( 1 ); // [0]: none
	View* viewOf( uf::renderer::ViewId id ) { return id && id < ::views.size() && ::views[id].mode ? &::views[id] : NULL; }
	uf::stl::vector<uf::renderer::ViewId> unusedViews;
	// given back: not drawn from at once, destroyed a tick on (the frames in flight done with it)
	struct Retired { ext::opengl::DeferredRenderMode* mode = NULL; Sky* sky = NULL; uint8_t ticks = 1; };
	uf::stl::vector<Retired> retired;

	void destroySky( Sky* sky ) {
		if ( !sky ) return;
		sky->commands.destroy();
		delete sky;
	}
	// the cube's faces in its order (+x -x +y -y +z -z), each a quad where the deferred shader's ray would sample it: the face's middle along its axis, its s and t along
	// the cube map's (as the spec has them)
	Sky* makeSky( uf::renderer::TextureId cube ) {
		const pod::Vector3f axes[6][3] = {
			{ { 1, 0, 0 }, { 0, 0, -1 }, { 0, -1, 0 } }, { { -1, 0, 0 }, { 0, 0, 1 }, { 0, -1, 0 } },
			{ { 0, 1, 0 }, { 1, 0, 0 }, { 0, 0, 1 } }, { { 0, -1, 0 }, { 1, 0, 0 }, { 0, 0, -1 } },
			{ { 0, 0, 1 }, { 1, 0, 0 }, { 0, -1, 0 } }, { { 0, 0, -1 }, { -1, 0, 0 }, { 0, -1, 0 } },
		};
		ext::opengl::Texture::Descriptor faces[6];
		auto* sky = new Sky(); // (value-initialized: the command buffer's mutex pointer is created only when it starts null)
		for ( uint32_t i = 0; i < 6; ++i ) {
			if ( !ext::opengl::textureOf( cube, i, faces[i] ) ) continue;
			const uint32_t at = (uint32_t) sky->vertices.size();
			for ( const pod::Vector2f st : { pod::Vector2f{ 0, 0 }, pod::Vector2f{ 1, 0 }, pod::Vector2f{ 1, 1 }, pod::Vector2f{ 0, 1 } } ) {
				sky->vertices.emplace_back( Sky::Vertex{ axes[i][0] + axes[i][1] * ( st.x * 2 - 1 ) + axes[i][2] * ( st.y * 2 - 1 ), st, { 1, 1, 1, 1 } } );
			}
			sky->indices.insert( sky->indices.end(), { at, at + 1, at + 2, at, at + 2, at + 3 } );
		}
		if ( sky->vertices.empty() ) { delete sky; return NULL; }
		// recorded once: it is the same each frame but for the camera, whose matrices it points at
		sky->commands.initialize( ext::opengl::device );
		sky->commands.start();
		ext::opengl::CommandBuffer::InfoDraw base = {};
		base.type = ext::opengl::enums::Command::DRAW;
		base.descriptor.depth.test = false;
		base.descriptor.depth.write = false;
		base.descriptor.cullMode = ext::opengl::enums::CullMode::NONE;
		base.descriptor.inputs.vertex.count = sky->vertices.size();
		const auto attribute = [&]( const char* name, size_t components, size_t offset ) {
			uf::Mesh::Attribute a;
			a.descriptor.name = name; a.descriptor.components = components; a.descriptor.type = uf::renderer::enums::Type::FLOAT;
			a.descriptor.size = components * sizeof( float ); a.descriptor.offset = offset;
			a.stride = sizeof( Sky::Vertex ); a.length = sky->vertices.size() * sizeof( Sky::Vertex );
			a.pointer = (uint8_t*) sky->vertices.data() + offset;
			return a;
		};
		base.attributes.position = attribute( "position", 3, offsetof( Sky::Vertex, position ) );
		base.attributes.uv = attribute( "uv", 2, offsetof( Sky::Vertex, uv ) );
		base.attributes.color = attribute( "color", 4, offsetof( Sky::Vertex, color ) );
		base.attributes.index.pointer = (uint8_t*) sky->indices.data();
		base.attributes.index.stride = sizeof( uint32_t );
		base.attributes.index.length = sky->indices.size() * sizeof( uint32_t );
		base.matrices.view = &sky->view;
		base.matrices.projection = &sky->projection;
		for ( uint32_t i = 0, quad = 0; i < 6; ++i ) {
			if ( !faces[i].image ) continue;
			auto draw = base;
			draw.descriptor.inputs.index.first = quad++ * 6;
			draw.descriptor.inputs.index.count = 6;
			draw.textures.primary = faces[i];
			sky->commands.record( draw );
		}
		sky->commands.end();
		return sky;
	}
}

uf::renderer::ViewId ext::opengl::createView( const uf::renderer::ViewDesc& desc ) {
	auto* mode = new ext::opengl::DeferredRenderMode(); // (value-initialized, as the component it was)
	auto& renderMode = *mode;
	renderMode.blitter.descriptor.renderMode = "Swapchain";
	renderMode.blitter.descriptor.subpass = 0;
	renderMode.scale = desc.scale;
	renderMode.metadata.eyes = desc.eyes;
	UF_MSG_DEBUG_IN(Render, "Geometry render scale: {:.3f}", renderMode.scale);
	renderMode.metadata.name = "";
	if ( ext::opengl::settings::experimental::registerRenderMode ) {
		ext::opengl::addRenderMode( &renderMode, "" );
	} else {
		renderMode.initialize( ext::opengl::device );
		renderMode.tick();
	}
	ext::opengl::states::rebuild = true;

	std::lock_guard<std::mutex> lock( ::viewsMutex );
	uf::renderer::ViewId id;
	if ( !::unusedViews.empty() ) { id = ::unusedViews.back(); ::unusedViews.pop_back(); }
	else { id = (uf::renderer::ViewId) ::views.size(); ::views.emplace_back(); }
	::views[id] = View{};
	::views[id].mode = mode;
	return id;
}
void ext::opengl::destroyView( uf::renderer::ViewId id ) {
	std::lock_guard<std::mutex> lock( ::viewsMutex );
	auto* view = ::viewOf( id );
	if ( !view ) return;
	ext::opengl::unregisterRenderMode( view->mode ); // (the next scene's makes its own: it finds none)
	::retired.emplace_back( Retired{ view->mode, view->sky } );
	*view = View{};
	::unusedViews.emplace_back( id );
}
void ext::opengl::setSky( uf::renderer::ViewId id, uf::renderer::TextureId cube ) {
	std::lock_guard<std::mutex> lock( ::viewsMutex );
	auto* view = ::viewOf( id );
	if ( !view ) return;
	if ( view->sky ) { UF_MSG_WARNING( "a view's sky is only set once" ); return; } // (its underlay points at it)
	view->sky = ::makeSky( cube );
	if ( !view->sky ) return;
	Sky* drawn = view->sky;
	view->mode->underlays.emplace_back( [drawn]{ drawn->commands.submit(); } );
	ext::opengl::states::rebuild = true;
}
void ext::opengl::setScene( uf::renderer::ViewId id, uf::renderer::SceneId scene ) {
	std::lock_guard<std::mutex> lock( ::viewsMutex );
	if ( auto* view = ::viewOf( id ) ) view->scene = scene;
}
void ext::opengl::setScale( uf::renderer::ViewId id, float scale ) {
	std::lock_guard<std::mutex> lock( ::viewsMutex );
	if ( auto* view = ::viewOf( id ) ) view->mode->scale = scale;
}
void ext::opengl::setSettings( uf::renderer::ViewId id, const uf::renderer::ViewSettings& settings ) {
	std::lock_guard<std::mutex> lock( ::viewsMutex );
	if ( auto* view = ::viewOf( id ) ) {
		view->settings = settings;
		view->mode->fog.distance = settings.fog.distance;
		view->mode->fog.color = settings.fog.distanceColor;
	}
}
void ext::opengl::setCamera( uf::renderer::ViewId id, const uf::renderer::Camera& camera ) {
	std::lock_guard<std::mutex> lock( ::viewsMutex );
	auto* view = ::viewOf( id );
	if ( !view ) return;
	view->camera = camera;
	{
		// the camera its scene's draws read: the eyes, then the sky's camera's (a map's 3D skybox) with their projections
		pod::Camera::Viewports viewport;
		for ( size_t i = 0; i < 2; ++i ) {
			const auto& eye = camera.eyes[i < camera.count ? i : 0];
			viewport.matrices[i] = { eye.view, eye.projection };
			viewport.matrices[2 + i] = { camera.sky[i < camera.count ? i : 0], eye.projection };
			viewport.matrices[4 + i] = { eye.view, eye.projection };
		}
		ext::opengl::uploadArray( view->scene, uf::renderer::SceneArray::CAMERA, (const void*) &viewport, sizeof( viewport ), {} );
	}
	if ( view->sky && camera.count > 0 ) {
		view->sky->view = camera.eyes[0].view;
		view->sky->view(0,3) = view->sky->view(1,3) = view->sky->view(2,3) = 0; // (its turn only: the sky is as far as anything)
		view->sky->projection = camera.eyes[0].projection;
	}
}
// the given back ones a tick on; at the end, every one
void ext::opengl::tickViews( bool all ) {
	std::lock_guard<std::mutex> lock( ::viewsMutex );
	for ( size_t i = 0; i < ::retired.size(); ) {
		auto& r = ::retired[i];
		if ( !all && r.ticks-- > 0 ) { ++i; continue; }
		ext::opengl::removeRenderMode( r.mode, true );
		::destroySky( r.sky );
		r = ::retired.back(); ::retired.pop_back();
	}
	if ( all ) ext::opengl::tickDrawables( true ); // (each tick's is before the backend's tick records: the table's tick)
	ext::opengl::tickScenes( all );
	if ( !all ) return;
	for ( auto& view : ::views ) if ( view.mode ) { ext::opengl::removeRenderMode( view.mode, true ); ::destroySky( view.sky ); view = View{}; }
	::views.resize( 1 ); ::unusedViews.clear();
}
#endif
