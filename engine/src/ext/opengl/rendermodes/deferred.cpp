#if LIMEN_USE_OPENGL

#include <limen/ext/opengl/opengl.h>
#include <limen/ext/opengl/rendermodes/deferred.h>
#include <limen/ext/opengl/rendermodes/rendertarget.h>
#include <limen/ext/opengl/initializers.h>
#include <limen/ext/opengl/graphic.h>
#include <limen/utils/camera/camera.h>
#include <limen/utils/math/transform.h>


namespace {
#if !LIMEN_ENV_DREAMCAST
	// an opening's oval (or its whole rectangle: its centre's w) in the camera's world, a little in front of what it is on (portals.slangh's PORTAL_SKIN), as a fan
	void oval( const ext::opengl::DeferredRenderMode::Portal& p ) {
		constexpr int SIDES = 32;
		constexpr float SKIN = 0.01f;
		const pod::Vector3f centre = { p.centre.x + p.normal.x * SKIN, p.centre.y + p.normal.y * SKIN, p.centre.z + p.normal.z * SKIN };
		glBegin( GL_TRIANGLE_FAN );
		glVertex3f( centre.x, centre.y, centre.z );
		for ( int i = 0; i <= SIDES; ++i ) {
			const float a = 6.2831853f * (float) i / (float) SIDES, square = p.centre.w > 0.5f ? 1.0f / std::max( std::fabs( std::cos( a ) ), std::fabs( std::sin( a ) ) ) : 1.0f;
			const float c = std::cos( a ) * square, s = std::sin( a ) * square;
			glVertex3f( centre.x + p.right.x * c + p.up.x * s, centre.y + p.right.y * c + p.up.y * s, centre.z + p.right.z * c + p.up.z * s );
		}
		glEnd();
	}
	// GL as the commands left it around what is set by hand (their state cache stays true): the stencil's test is what is left set
	void byHand( const ext::opengl::DeferredRenderMode& mode, const std::function<void( bool reverse )>& draw ) {
		GLint matrixMode = GL_MODELVIEW;
		glGetIntegerv( GL_MATRIX_MODE, &matrixMode );
		glPushAttrib( GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_ENABLE_BIT | GL_VIEWPORT_BIT | GL_CURRENT_BIT | GL_FOG_BIT | GL_LIGHTING_BIT | GL_TEXTURE_BIT );
		glMatrixMode( GL_PROJECTION ); glPushMatrix(); glLoadMatrixf( &mode.projection[0] );
		glMatrixMode( GL_MODELVIEW ); glPushMatrix(); glLoadMatrixf( &mode.view[0] );
		glDisable( GL_TEXTURE_2D ); glDisable( GL_LIGHTING ); glDisable( GL_FOG ); glDisable( GL_BLEND ); glDisable( GL_ALPHA_TEST ); glDisable( GL_CULL_FACE );
		glColorMask( GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE );
		glEnable( GL_DEPTH_TEST );
		// (a reversed depth's projection: nearer is more, the far plane 0)
		draw( mode.projection(2,2) <= 0.0f && mode.projection(2,3) > 0.0f );
		glMatrixMode( GL_MODELVIEW ); glPopMatrix();
		glMatrixMode( GL_PROJECTION ); glPopMatrix();
		glMatrixMode( matrixMode );
		glPopAttrib();
	}
	// where its opening is seen: the stencil marked (what is in front of it hides it), and nothing there yet (its depth the farthest)
	void markPortal( const ext::opengl::DeferredRenderMode& mode, uint32_t k ) {
		::byHand( mode, [&]( bool reverse ) {
			glEnable( GL_STENCIL_TEST ); glStencilMask( 0xFF );
			glDepthMask( GL_FALSE ); glDepthFunc( reverse ? GL_GEQUAL : GL_LEQUAL ); glDepthRange( 0.0, 1.0 );
			glStencilFunc( GL_ALWAYS, k + 1, 0xFF ); glStencilOp( GL_KEEP, GL_KEEP, GL_REPLACE );
			::oval( mode.portals[k] );
			glStencilFunc( GL_EQUAL, k + 1, 0xFF ); glStencilOp( GL_KEEP, GL_KEEP, GL_KEEP );
			glDepthMask( GL_TRUE ); glDepthFunc( GL_ALWAYS ); glDepthRange( reverse ? 0.0 : 1.0, reverse ? 0.0 : 1.0 );
			::oval( mode.portals[k] );
		} );
		glEnable( GL_STENCIL_TEST ); glStencilFunc( GL_EQUAL, k + 1, 0xFF ); glStencilOp( GL_KEEP, GL_KEEP, GL_KEEP );
	}
	// nothing there again (after its sky's room)
	void clearPortal( const ext::opengl::DeferredRenderMode& mode, uint32_t k ) {
		::byHand( mode, [&]( bool reverse ) {
			glDepthMask( GL_TRUE ); glDepthFunc( GL_ALWAYS ); glDepthRange( reverse ? 0.0 : 1.0, reverse ? 0.0 : 1.0 );
			::oval( mode.portals[k] );
		} );
	}
	// what is drawn after kept to what is in front of a plane of a world (ax + by + cz + d >= 0), given through the view of that world (as GL keeps it)
	void clip( const pod::Matrix4f& view, const pod::Vector4f& c ) {
		GLint matrixMode = GL_MODELVIEW;
		glGetIntegerv( GL_MATRIX_MODE, &matrixMode );
		glMatrixMode( GL_MODELVIEW ); glPushMatrix(); glLoadMatrixf( &view[0] );
		const GLdouble plane[4] = { c.x, c.y, c.z, c.w };
		glClipPlane( GL_CLIP_PLANE0, plane ); glEnable( GL_CLIP_PLANE0 );
		glPopMatrix(); glMatrixMode( matrixMode );
	}
	// the camera's side of an opening's plane
	pod::Vector4f front( const ext::opengl::DeferredRenderMode::Portal& p ) { return { p.normal.x, p.normal.y, p.normal.z, -( p.normal.x * p.centre.x + p.normal.y * p.centre.y + p.normal.z * p.centre.z ) }; }
	// and to where the stencil is this (0: no opening's)
	void stencilled( uint32_t value ) { glEnable( GL_STENCIL_TEST ); glStencilFunc( GL_EQUAL, value, 0xFF ); glStencilOp( GL_KEEP, GL_KEEP, GL_KEEP ); }
#endif
}

const limen::stl::string ext::opengl::DeferredRenderMode::getType() const {
	return "Deferred";
}

void ext::opengl::DeferredRenderMode::initialize( Device& device ) {
	ext::opengl::RenderMode::initialize( device );
}
void ext::opengl::DeferredRenderMode::tick() {
	ext::opengl::RenderMode::tick();
}
const ext::opengl::DeferredRenderMode* ext::opengl::DeferredRenderMode::drawn = NULL;
void ext::opengl::DeferredRenderMode::render() {
	ext::opengl::RenderMode::render();
	drawn = this;
}
void ext::opengl::DeferredRenderMode::destroy() {
	if ( drawn == this ) drawn = NULL;
	ext::opengl::RenderMode::destroy();
}
void ext::opengl::DeferredRenderMode::overPortals( const std::function<void()>& draw ) {
#if !LIMEN_ENV_DREAMCAST
	const auto* mode = drawn;
	if ( !mode || mode->portalCount == 0 ) return draw();
	for ( uint32_t k = 0; k <= mode->portalCount; ++k ) {
		::stencilled( k ); // (no opening's, then view k - 1's)
		if ( k > 0 ) ::clip( mode->view, ::front( mode->portals[k - 1] ) );
		draw();
	}
	glDisable( GL_CLIP_PLANE0 ); glDisable( GL_STENCIL_TEST );
#else
	draw();
#endif
}
ext::opengl::GraphicDescriptor ext::opengl::DeferredRenderMode::bindGraphicDescriptor( const ext::opengl::GraphicDescriptor& reference, size_t pass ) {
	ext::opengl::GraphicDescriptor descriptor = ext::opengl::RenderMode::bindGraphicDescriptor(reference, pass);
	if ( descriptor.renderMode != "" ) descriptor.invalidated = true;
	descriptor.depth.min = 0.0f;
	descriptor.depth.max = 1.0f;
	descriptor.depth.operation = GL_LEQUAL;
	descriptor.depth.write = true;
	descriptor.depth.test = true;
	return descriptor;
}
void ext::opengl::DeferredRenderMode::createCommandBuffers( const limen::stl::vector<ext::opengl::Graphic*>& graphics ) {
	float width = this->width > 0 ? this->width : ext::opengl::settings::width;
	float height = this->height > 0 ? this->height : ext::opengl::settings::height;

	auto& commands = getCommands();	
	commands.start(); {
	#if !LIMEN_USE_OPENGL_GLDC
		// its scene's camera feeds: each its sky's room and its world from its eye in a corner of the frame, its rows copied into its texture top first
		// (the texture's rows from the top, as an image's), before the frame is cleared for its own
		for ( uint32_t k = 0; k < this->feedCount; ++k ) {
			const uint32_t side = this->feeds[k].side;
			CommandBuffer::InfoViewport viewportCommandInfo = {};
			viewportCommandInfo.type = enums::Command::VIEWPORT;
			viewportCommandInfo.corner = pod::Vector2ui{0, 0};
			viewportCommandInfo.size = pod::Vector2ui{side, side};
			commands.record(viewportCommandInfo);
			CommandBuffer::InfoClear clearCommandInfo = {};
			clearCommandInfo.type = enums::Command::CLEAR;
			clearCommandInfo.color = {0.0f, 0.0f, 0.0f, 0.0f};
			clearCommandInfo.bits = GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT;
			clearCommandInfo.depth = 1.0f;
			commands.record(clearCommandInfo);
			size_t subpass = 0, pass = 0, draw = 0;
			bool sky = false;
			for ( auto graphic : graphics ) {
				if ( graphic->descriptor.renderMode != this->getName() || graphic->descriptor.aux != 1 ) continue;
				GraphicDescriptor descriptor = bindGraphicDescriptor(graphic->descriptor, subpass);
				descriptor.view = &this->feeds[k].sky; descriptor.projection = &this->feeds[k].projection;
				graphic->record( commands, descriptor, pass, draw++ );
				sky = true;
			}
			if ( sky ) {
				CommandBuffer::InfoClear depthCommandInfo = {};
				depthCommandInfo.type = enums::Command::CLEAR;
				depthCommandInfo.bits = GL_DEPTH_BUFFER_BIT;
				depthCommandInfo.depth = 1.0f;
				commands.record(depthCommandInfo);
			}
			commands.record( [this]{ CommandBuffer::fog( this->fog.distance, this->fog.color ); } );
			for ( uint32_t target : { 0u, 1u } ) for ( auto graphic : graphics ) {
				if ( graphic->descriptor.renderMode != this->getName() || graphic->descriptor.aux != 0 || graphic->descriptor.renderTarget != target ) continue;
				GraphicDescriptor descriptor = bindGraphicDescriptor(graphic->descriptor, subpass);
				descriptor.view = &this->feeds[k].view; descriptor.projection = &this->feeds[k].projection;
				graphic->record( commands, descriptor, pass, draw++ );
			}
			commands.record( [this, k]{
				CommandBuffer::fog( {}, {} );
				const auto& feed = this->feeds[k];
				if ( !feed.image ) return;
				// (the unit and the texture bound left as they were: the commands keep track of them)
				GLint unit = GL_TEXTURE0, was = 0;
				glGetIntegerv( GL_ACTIVE_TEXTURE, &unit );
				glActiveTexture( GL_TEXTURE0 );
				glGetIntegerv( GL_TEXTURE_BINDING_2D, &was );
				glBindTexture( GL_TEXTURE_2D, feed.image );
				for ( uint32_t row = 0; row < feed.side; ++row ) glCopyTexSubImage2D( GL_TEXTURE_2D, 0, 0, (GLint) row, 0, (GLint) ( feed.side - 1 - row ), (GLsizei) feed.side, 1 );
				glBindTexture( GL_TEXTURE_2D, (GLuint) was );
				glActiveTexture( (GLenum) unit );
			} );
		}
	#endif
		{
			CommandBuffer::InfoViewport viewportCommandInfo = {};
			viewportCommandInfo.type = enums::Command::VIEWPORT;
			viewportCommandInfo.corner = pod::Vector2ui{0, 0};
			viewportCommandInfo.size = pod::Vector2ui{width, height};
			commands.record(viewportCommandInfo);
		}
		{
			CommandBuffer::InfoClear clearCommandInfo = {};
			clearCommandInfo.type = enums::Command::CLEAR;
			clearCommandInfo.color = {0.0f, 0.0f, 0.0f, 0.0f};
			clearCommandInfo.bits = GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT;
		#if !LIMEN_ENV_DREAMCAST
			if ( this->portalCount > 0 ) clearCommandInfo.bits |= GL_STENCIL_BUFFER_BIT; // (the openings' marks)
		#endif
			clearCommandInfo.depth = 1.0f;
			commands.record(clearCommandInfo);
		}
		
		size_t currentSubpass = 0;
		size_t currentPass = 0;
		size_t currentDraw = 0;
		for ( auto& underlay : underlays ) commands.record( underlay );
		// draw skybox'd geometry
		for ( auto graphic : graphics ) {
			if ( graphic->descriptor.renderMode != this->getName() ) continue;
			if ( graphic->descriptor.aux != 1 ) continue;
			GraphicDescriptor descriptor = bindGraphicDescriptor(graphic->descriptor, currentSubpass);
			graphic->record( commands, descriptor, currentPass, currentDraw++ );
		}
		// clear depth
		if ( currentDraw > 0 ) {
			CommandBuffer::InfoClear clearCommandInfo = {};
			clearCommandInfo.type = enums::Command::CLEAR;
			clearCommandInfo.bits = GL_DEPTH_BUFFER_BIT;
			clearCommandInfo.depth = 1.0f;
			commands.record(clearCommandInfo);
		}
		// the world is fogged, as it is now (read as it is drawn: setSettings changes it without remaking these)
		commands.record( [this]{ CommandBuffer::fog( this->fog.distance, this->fog.color ); } );
		// draw normal geometry
		for ( auto graphic : graphics ) {
			if ( graphic->descriptor.renderMode != this->getName() ) continue;
			if ( graphic->descriptor.aux != 0 ) continue;
			if ( graphic->descriptor.renderTarget != 0 ) continue;
			GraphicDescriptor descriptor = bindGraphicDescriptor(graphic->descriptor, currentSubpass);
			graphic->record( commands, descriptor, currentPass, currentDraw++ );
		}
	#if !LIMEN_ENV_DREAMCAST
		// the views through portals, each where its opening is seen (the stencil's mark, depth there the farthest): its sky's cube turned as its
		// eye is, its sky's room from its sky camera, then the world from its eye in front of the portal it comes out of
		for ( uint32_t k = 0; k < this->portalCount; ++k ) {
			commands.record( [this, k]{ ::markPortal( *this, k ); } );
			commands.record( [this, k]{ if ( this->skyThrough ) this->skyThrough( this->portals[k].view ); } );
			bool sky = false;
			for ( auto graphic : graphics ) {
				if ( graphic->descriptor.renderMode != this->getName() ) continue;
				if ( graphic->descriptor.aux != 1 ) continue;
				GraphicDescriptor descriptor = bindGraphicDescriptor(graphic->descriptor, currentSubpass);
				descriptor.view = &this->portals[k].sky;
				graphic->record( commands, descriptor, currentPass, currentDraw++ );
				sky = true;
			}
			if ( sky ) commands.record( [this, k]{ ::clearPortal( *this, k ); } );
			commands.record( [this, k]{ ::clip( this->portals[k].view, this->portals[k].clip ); } );
			for ( uint32_t target : { 0u, 1u } ) for ( auto graphic : graphics ) {
				if ( graphic->descriptor.renderMode != this->getName() ) continue;
				if ( graphic->descriptor.aux != 0 ) continue;
				if ( graphic->descriptor.renderTarget != target ) continue;
				GraphicDescriptor descriptor = bindGraphicDescriptor(graphic->descriptor, currentSubpass);
				descriptor.view = &this->portals[k].view;
				graphic->record( commands, descriptor, currentPass, currentDraw++ );
			}
			commands.record( []{ glDisable( GL_CLIP_PLANE0 ); glDisable( GL_STENCIL_TEST ); } );
		}
	#endif
		// draw transparency: where an opening is seen, only what is in front of it (what is behind it is not seen there: its depth is its view's)
		for ( uint32_t k = 0; k <= this->portalCount; ++k ) {
		#if !LIMEN_ENV_DREAMCAST
			if ( this->portalCount > 0 ) commands.record( [this, k]{
				::stencilled( k ); // (no opening's, then view k - 1's)
				if ( k > 0 ) ::clip( this->view, ::front( this->portals[k - 1] ) );
			} );
		#endif
			for ( auto graphic : graphics ) {
				if ( graphic->descriptor.renderMode != this->getName() ) continue;
				if ( graphic->descriptor.aux != 0 ) continue;
				if ( graphic->descriptor.renderTarget != 1 ) continue;
				GraphicDescriptor descriptor = bindGraphicDescriptor(graphic->descriptor, currentSubpass);
				graphic->record( commands, descriptor, currentPass, currentDraw++ );
			}
		}
	#if !LIMEN_ENV_DREAMCAST
		if ( this->portalCount > 0 ) commands.record( []{ glDisable( GL_CLIP_PLANE0 ); glDisable( GL_STENCIL_TEST ); } );
	#endif
		commands.record( []{ CommandBuffer::fog( {}, {} ); } );
	} commands.end();
}

#endif