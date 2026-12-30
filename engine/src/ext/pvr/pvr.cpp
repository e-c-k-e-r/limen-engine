#if LIMEN_USE_PVR

#include "backend.h"
#include <limen/ext/pvr/reference.h>
#include <limen/utils/debug/profile.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/io/console.h>
#include <limen/utils/init/init.h>
#include <limen/spec/window/window.h>
#if LIMEN_ENV_DREAMCAST
#include <dc/pvr.h>
#include <dc/pvr/pvr_dma.h>
#include <dc/asic.h>
#include <arch/timer.h>
#endif

// the PVR backend: each frame, each view's draws as TA parameters; the PC draws them with its reference (its screenshot), the Dreamcast sends them to the PVR
bool ext::pvr::settings::strips = true;
bool ext::pvr::settings::dma = false;
uint32_t ext::pvr::settings::vertexBuffer = 640 * 1024;
uint8_t ext::pvr::settings::bins[5] = { 32, 16, 32, 0, 32 };
uint32_t ext::pvr::settings::binOverflow = 2;
bool ext::pvr::settings::tileCut = false;
uint32_t ext::pvr::settings::portals = 2;
uint32_t ext::pvr::settings::portalSide = 256;
ext::pvr::settings::Lighting ext::pvr::settings::lighting = ext::pvr::settings::Lighting::DIRECTIONAL;
ext::pvr::settings::Shadows ext::pvr::settings::shadows = ext::pvr::settings::Shadows::VOLUMES;

bool ext::pvr::settings::lightingOf( const limen::stl::string& name, Lighting& out ) {
	static const struct { const char* name; Lighting mode; } names[] = { { "flat", Lighting::FLAT }, { "ambient", Lighting::AMBIENT }, { "directional", Lighting::DIRECTIONAL }, { "vertex", Lighting::VERTEX } };
	for ( const auto& n : names ) if ( name == n.name ) { out = n.mode; return true; }
	if ( !name.empty() ) LIMEN_MSG_WARNING( "pvr: lighting \"{}\" is none of flat, ambient, directional, vertex", name );
	return false;
}
bool ext::pvr::settings::shadowsOf( const limen::stl::string& name, Shadows& out ) {
	static const struct { const char* name; Shadows mode; } names[] = { { "off", Shadows::OFF }, { "blob", Shadows::BLOB }, { "volumes", Shadows::VOLUMES }, { "projected", Shadows::PROJECTED }, { "maps", Shadows::MAPS } };
	for ( const auto& n : names ) if ( name == n.name ) { out = n.mode; return true; }
	if ( !name.empty() ) LIMEN_MSG_WARNING( "pvr: shadows \"{}\" is none of off, blob, volumes, projected, maps", name );
	return false;
}
float ext::pvr::settings::shadowScale = 0.5f;
uint32_t ext::pvr::settings::skinFarEvery = 1;
float ext::pvr::settings::skinFarDistance = 10.0f;

#if !LIMEN_ENV_DREAMCAST
namespace {
	// a frame drawn into its texture as the PVR writes one (16-bit rows)
	void drawTexture( const ext::pvr::Frame& frame, uint32_t memory ) {
		static limen::raster::Buffer<uint32_t> map;
		static limen::stl::vector<uint16_t> rows;
		ext::pvr::reference::draw( frame, ext::pvr::vram::memory(), map );
		rows.resize( map.data.size() );
		for ( size_t i = 0; i < rows.size(); ++i ) {
			const uint32_t c = map.data[i];
			rows[i] = (uint16_t) ( ( ( ( c >> 19 ) & 31 ) << 11 ) | ( ( ( c >> 10 ) & 63 ) << 5 ) | ( ( c >> 3 ) & 31 ) );
		}
		ext::pvr::vram::write( memory, rows.data(), rows.size() * 2 );
	}
}
// the shadow map and the portal views first, into their textures, then the frame that reads them
void ext::pvr::drawReference( State& s, const Frame& frame, limen::raster::Buffer<uint32_t>& image ) {
	if ( s.shadowMap.drawn ) ::drawTexture( s.shadowMap.frame, s.shadowMap.memory );
	for ( const auto& portal : s.portals ) if ( portal.drawn ) ::drawTexture( portal.frame, portal.memory );
	for ( const auto& [ id, feed ] : s.feeds ) {
		const auto* v = feed.drawn ? s.views.get( id ) : NULL;
		const auto* t = v ? s.textures.get( v->texture ) : NULL;
		if ( t && t->memory != vram::NONE ) ::drawTexture( feed.frame, t->memory );
	}
	reference::draw( frame, vram::memory(), image );
}
#endif

namespace {
	using namespace ext::pvr;

#if LIMEN_ENV_DREAMCAST
	// the scenes sent and the renders done, counted by KallistiOS's render-done event (its handler hooked, and called): what is drawing is waited for by
	// polling these, where KallistiOS's own wait sleeps until its 100 Hz tick. Each render's region array is noted as it ends (KallistiOS renders through
	// two in turn, one a TA buffer)
	volatile uint32_t scenes = 0, rendered = 0;
	volatile uint32_t regionArrays[2] = {};
	asic_evt_handler_entry_t renderDone = {};
	void rendersDone( uint32_t code, void* data ) {
		const uint32_t table = PVR_GET( PVR_ISP_TILEMAT_ADDR ) & ( PVR_RAM_SIZE - 1 );
		if ( regionArrays[0] == 0 ) regionArrays[0] = table;
		else if ( regionArrays[1] == 0 && table != regionArrays[0] ) regionArrays[1] = table;
		rendered = rendered + 1;
		if ( renderDone.hdl ) renderDone.hdl( code, renderDone.data );
	}
	void sent() { scenes = scenes + 1; }
	// (a render that never ends is given up on after a while, and taken as done)
	void waitRendered() {
		const uint64_t until = timer_ms_gettime64() + 100;
		while ( rendered != scenes ) {
			if ( timer_ms_gettime64() > until ) { LIMEN_MSG_WARNING( "pvr: a render did not end ({} sent, {} done)", scenes, rendered ); rendered = scenes; break; }
			thd_pass();
		}
	}

	// a render target drawn through its own tiles alone (settings::tileCut): KallistiOS walks the screen's whole array of tiles whatever the target, a floor
	// of ~3 ms on the console. Each of the two region arrays is read once (video memory is slow to read), when both are known and are as KallistiOS lays
	// them out (a starting entry, then a column of tiles after another, six words each, the last marked); for the target's render, the entries of its
	// tiles are put first (each with its own lists), the last of them marked, in both (which one it renders through is KallistiOS's), and put back after
	struct RegionArray { uint32_t address = 0; limen::stl::vector<uint32_t> words; };
	struct { RegionArray arrays[2]; uint32_t columns = 0, rows = 0, cut = 0; bool read = false, refused = false; } tiles;
	constexpr uint32_t LAST_REGION = 1u << 31;
	volatile uint32_t* regionWords( uint32_t address ) { return (volatile uint32_t*) ( PVR_RAM_BASE + address ); }
	bool readRegions( uint32_t width, uint32_t height ) {
		if ( tiles.read ) return true;
		if ( tiles.refused || regionArrays[0] == 0 || regionArrays[1] == 0 ) return false;
		tiles.columns = ( width + 31 ) / 32; tiles.rows = ( height + 31 ) / 32;
		const uint32_t count = 6 + 6 * tiles.columns * tiles.rows;
		for ( int a = 0; a < 2; ++a ) {
			auto& array = tiles.arrays[a];
			array.address = regionArrays[a];
			array.words.resize( count );
			const volatile uint32_t* from = regionWords( array.address );
			for ( uint32_t i = 0; i < count; ++i ) array.words[i] = from[i];
			for ( uint32_t x = 0, k = 0; x < tiles.columns; ++x ) for ( uint32_t y = 0; y < tiles.rows; ++y, ++k ) {
				const uint32_t control = array.words[6 + 6 * k];
				const bool last = k + 1 == tiles.columns * tiles.rows;
				if ( ( control & 0x3FFCu ) != ( ( y << 8 ) | ( x << 2 ) ) || ( ( control & LAST_REGION ) != 0 ) != last ) {
					LIMEN_MSG_WARNING( "pvr: the region array at {:x} is not as KallistiOS lays it out (its tile {} {}): render targets are drawn through every tile", array.address, x, y );
					tiles.refused = true;
					return false;
				}
			}
		}
		tiles.read = true;
		return true;
	}
	void cutTiles( uint32_t width, uint32_t height ) {
		const uint32_t columns = std::min( ( width + 31 ) / 32, tiles.columns ), rows = std::min( ( height + 31 ) / 32, tiles.rows );
		tiles.cut = columns * rows;
		for ( const auto& array : tiles.arrays ) {
			volatile uint32_t* to = regionWords( array.address );
			for ( uint32_t x = 0, j = 0; x < columns; ++x ) for ( uint32_t y = 0; y < rows; ++y, ++j ) {
				const uint32_t* entry = &array.words[6 + 6 * ( x * tiles.rows + y )];
				for ( int w = 0; w < 6; ++w ) to[6 + 6 * j + w] = entry[w];
				to[6 + 6 * j] = ( entry[0] & ~LAST_REGION ) | ( j + 1 == tiles.cut ? LAST_REGION : 0 );
			}
		}
	}
	void uncutTiles() {
		for ( const auto& array : tiles.arrays ) {
			volatile uint32_t* to = regionWords( array.address );
			for ( uint32_t i = 6; i < 6 + 6 * tiles.cut; ++i ) to[i] = array.words[i];
		}
		tiles.cut = 0;
	}

	// a frame's lists to the TA, by DMA (ch2) or through the store queues
	void sendLists( const Frame& frame, std::initializer_list<List> order ) {
		for ( List list : order ) {
			const auto& parameters = frame.lists[(uint8_t) list];
			pvr_list_begin( (pvr_list_t) list );
			if ( !parameters.empty() ) {
				if ( ext::pvr::settings::dma ) { if ( pvr_dma_load_ta( parameters.data(), parameters.size() * sizeof( Parameter ), true, NULL, NULL ) < 0 ) LIMEN_MSG_WARNING( "pvr: a list's DMA failed" ); }
				else pvr_prim( parameters.data(), parameters.size() * sizeof( Parameter ) );
			}
			pvr_list_finish();
		}
		pvr_scene_finish();
		sent();
	}
	// a frame drawn into a texture (16-bit rows at `address`), before the frame that reads it (the PVR draws the two in turn: the next scene sent waits
	// for the TA, so nothing waits here for it to begin). (A render writes its last 32 bytes a render late: the frame's last row must not change, as a shadow
	// map's white edge does not.) Cut to its tiles, the arrays are cut once what was drawing is drawn, and put back once it is
	void submitTexture( const Frame& frame, uint32_t address ) {
		pvr_wait_ready();
		const bool cutting = ext::pvr::settings::tileCut && ::readRegions( limen::renderer::settings::width, limen::renderer::settings::height );
		if ( cutting ) { ::waitRendered(); ::cutTiles( frame.width, frame.height ); }
		pvr_scene_begin_rtt( (pvr_ptr_t) ( PVR_RAM_INT_BASE + address ), frame.width, frame.height, frame.width );
		::sendLists( frame, { List::OP, List::OP_MODIFIER, List::PT, List::TR } );
		if ( cutting ) { ::waitRendered(); ::uncutTiles(); }
	}
	// what the chip reads as it draws, not a scene's own (the fog's table and colours, the punch-through's reference, the cheap shadow's scale): a frame still
	// drawing reads them as they are, so they are written only when they change, and then once what is drawing is drawn. The background is the scene's own
	// (KallistiOS lays it at the end of its vertices)
	struct Globals { FogTable fog; uint32_t punchThrough = 0, shadow = 0; bool valid = false; } globals;
	void writeGlobals( const Frame& frame ) {
		auto& g = globals;
		const auto& fog = frame.fog;
		const uint32_t shadow = ( frame.shadows ? 1u << 8 : 0u ) | frame.shadowScale; // (what a polygon with `modifier` is multiplied by inside a volume)
		const bool fogged = !g.valid || fog.color != g.fog.color || fog.vertexColor != g.fog.vertexColor || fog.density != g.fog.density || memcmp( fog.table, g.fog.table, sizeof( fog.table ) ) != 0;
		if ( !fogged && frame.punchThrough == g.punchThrough && shadow == g.shadow ) return;
		::waitRendered();
		PVR_SET( PVR_PT_ALPHA_REF, frame.punchThrough );
		PVR_SET( PVR_CHEAP_SHADOW, shadow );
		if ( fogged ) {
			PVR_SET( PVR_FOG_TABLE_COLOR, fog.color );
			PVR_SET( PVR_FOG_VERTEX_COLOR, fog.vertexColor );
			PVR_SET( PVR_FOG_DENSITY, fog.density );
			for ( uint32_t i = 0; i < 128; ++i ) PVR_SET( PVR_FOG_TABLE_BASE + i * 4, fog.table[i] );
		}
		g.fog = fog; g.punchThrough = frame.punchThrough; g.shadow = shadow; g.valid = true;
	}
	// the TA's and the ISP's faults (KallistiOS logs them in a debug build only): out of memory, a strip buffer's halt, the vertex buffer full (what was past
	// it lost), the object pointer buffer past its end, bad input, input faster than the TA takes it
	volatile uint32_t faults[6] = {};
	void faulted( uint32_t code, void* ) { auto& count = faults[code - ASIC_EVT_PVR_ISP_OUTOFMEM]; count = count + 1; } // (in its interrupt: no other writes it)
	// a frame to the PVR: what the chip reads, then each list in turn, drawn while the next is built; the translucent list first (the Gui's layer at its start:
	// a vertex buffer that fills loses what is sent last, and the PVR draws the lists in its own order)
	void submit( const Frame& frame ) {
		pvr_wait_ready();
		writeGlobals( frame );
		pvr_scene_begin();
		pvr_set_bg_color( ( ( frame.background >> 16 ) & 255 ) / 255.0f, ( ( frame.background >> 8 ) & 255 ) / 255.0f, ( frame.background & 255 ) / 255.0f );
		::sendLists( frame, { List::TR, List::OP, List::OP_MODIFIER, List::PT } );
	}
#endif

	void initialize() {
	#if LIMEN_ENV_DREAMCAST
		// GLdc's sizes (opaque, translucent and punch-through bins of 32, two overflow bins; the translucent list sorted), bins of 16 for the opaque modifier
		// volumes, and the vertex buffer settings::vertexBuffer
		const auto& bins = ext::pvr::settings::bins;
		pvr_init_params_t params = { { bins[0], bins[1], bins[2], bins[3], bins[4] }, (int) ext::pvr::settings::vertexBuffer, 0, 0, 0, (int) ext::pvr::settings::binOverflow, 0 };
		if ( pvr_init( &params ) < 0 ) LIMEN_MSG_ERROR( "pvr: pvr_init failed (initialized already?)" );
		pvr_set_zclip( 0.0f ); // (the background's 1/w, KallistiOS's 0.0001: what is past 10 km, and the sky, would be behind it; the reference's is 0)
		globals = {};
		scenes = rendered = 0; regionArrays[0] = regionArrays[1] = 0; tiles.read = tiles.refused = false; tiles.cut = 0;
		renderDone = asic_evt_set_handler( ASIC_EVT_PVR_RENDERDONE_TSP, rendersDone, NULL );
		for ( uint16_t code = ASIC_EVT_PVR_ISP_OUTOFMEM; code <= ASIC_EVT_PVR_TA_INPUT_OVERFLOW; ++code ) {
			faults[code - ASIC_EVT_PVR_ISP_OUTOFMEM] = 0;
			asic_evt_set_handler( code, faulted, NULL );
			asic_evt_enable( code, ASIC_IRQ_DEFAULT );
		}
	#endif
		vram::initialize();
	}
	void tick() {
		auto& s = state();
		std::lock_guard<std::mutex> lock( s.mutex );
		tickRetired( false );
	}
	void render() {
		auto& s = state();
		std::lock_guard<std::mutex> lock( s.mutex );
		// the last view with a scene that is not a feed (one draws at a time: the engine's scene)
		const View* drawn = NULL;
		s.views.each( [&]( uint32_t, View& v ) { if ( s.scenes.get( v.scene ) && !v.feed ) drawn = &v; } );
		{
			LIMEN_PROFILE_ZONE( "pvr encode" );
			begin( s, s.frame );
			{
				LIMEN_PROFILE_ZONE( "pvr: overlay" );
				encodeOverlay( s, s.frame ); // (first in its list: see submit)
			}
			// the views through portals first: on the Dreamcast each is sent to be drawn into its texture at once, which the PVR draws once it has drawn the
			// last frame, while the frame's own view is encoded (sent with it at the end, the CPU waited out the last frame's drawing for it)
			if ( drawn ) {
				LIMEN_PROFILE_ZONE( "pvr: portals" );
				encodePortals( s, *drawn, s.frame );
			#if LIMEN_ENV_DREAMCAST
				for ( const auto& portal : s.portals ) if ( portal.drawn ) submitTexture( portal.frame, portal.layout.address );
			#endif
			}
			// the feeds, a frame of its own each into its texture (as a portal's view: no shadows, no view model), drawn before the frame that shows them
			{
				LIMEN_PROFILE_ZONE( "pvr: feeds" );
				for ( auto& [ id, feed ] : s.feeds ) feed.drawn = false;
				s.views.each( [&]( uint32_t id, View& v ) {
					const auto* texture = v.feed ? s.textures.get( v.texture ) : NULL;
					if ( !texture || texture->memory == vram::NONE || !s.scenes.get( v.scene ) || v.camera.count == 0 ) return;
					auto& feed = s.feeds[id];
					auto& f = feed.frame;
					f.clear();
					f.width = f.height = v.feed;
					f.background = 0xFF000000;
					f.punchThrough = 128;
					encode( s, v, f, &v.camera.eyes[0].projection );
					feed.drawn = true;
				#if LIMEN_ENV_DREAMCAST
					submitTexture( f, texture->layout.address );
				#endif
				} );
			}
			if ( drawn ) encode( s, *drawn, s.frame );
			{
				LIMEN_PROFILE_ZONE( "pvr: world text and lines" );
				encodeWorld( s, drawn, s.frame );
			}
		}
	#if LIMEN_ENV_DREAMCAST
		{
			LIMEN_PROFILE_ZONE( "pvr submit" );
			if ( s.shadowMap.drawn ) submitTexture( s.shadowMap.frame, s.shadowMap.layout.address );
			submit( s.frame );
		}
	#else
		{
			LIMEN_PROFILE_ZONE( "pvr reference" );
			drawReference( s, s.frame, s.image );
			if ( limen::renderer::window ) limen::renderer::window->blit( s.image.data.data(), { (int32_t) s.image.width, (int32_t) s.image.height } );
		}
	#endif
	}
	// (what the PVR may still be drawing is let go once it is drawn, and the PVR is shut down: a restarted renderer initializes it again)
	void destroy() {
		auto& s = state();
		std::lock_guard<std::mutex> lock( s.mutex );
	#if LIMEN_ENV_DREAMCAST
		::waitRendered();
		if ( tiles.cut ) ::uncutTiles();
		for ( uint16_t code = ASIC_EVT_PVR_ISP_OUTOFMEM; code <= ASIC_EVT_PVR_TA_INPUT_OVERFLOW; ++code ) { asic_evt_disable( code, ASIC_IRQ_DEFAULT ); asic_evt_remove_handler( code ); }
		asic_evt_set_handler( ASIC_EVT_PVR_RENDERDONE_TSP, renderDone.hdl, renderDone.data );
	#endif
		releaseAll();
		vram::destroy();
	#if LIMEN_ENV_DREAMCAST
		pvr_shutdown();
	#endif
	}
	pod::Image screenshot( limen::renderer::Capture kind ) {
		auto& s = state();
		std::lock_guard<std::mutex> lock( s.mutex );
		pod::Image image;
		// the first feed's, as the reference draws its frame
		static limen::raster::Buffer<uint32_t> feed;
		const limen::raster::Buffer<uint32_t>* from = &s.image;
		if ( kind == limen::renderer::Capture::FEED ) {
			from = NULL;
		#if !LIMEN_ENV_DREAMCAST
			for ( const auto& [ id, f ] : s.feeds ) if ( f.drawn ) { reference::draw( f.frame, vram::memory(), feed ); from = &feed; break; }
		#endif
			if ( !from ) return image;
		}
		if ( from->data.empty() ) return image;
		limen::stl::vector<uint8_t> pixels( from->data.size() * 4 );
		for ( size_t i = 0; i < from->data.size(); ++i ) {
			const uint32_t c = from->data[i];
			pixels[i * 4 + 0] = ( c >> 16 ) & 255; pixels[i * 4 + 1] = ( c >> 8 ) & 255; pixels[i * 4 + 2] = c & 255; pixels[i * 4 + 3] = 255;
		}
		limen::image::load( image, pixels, { from->width, from->height }, 8, 4 );
		return image;
	}
	limen::stl::string describe() {
		auto& s = state();
		std::lock_guard<std::mutex> lock( s.mutex );
		size_t resident = 0; // (the textures in video memory: not a data one's)
		s.textures.each( [&]( uint32_t, Texture& t ) { resident += t.memory != vram::NONE || std::any_of( std::begin( t.faceMemory ), std::end( t.faceMemory ), []( uint32_t m ) { return m != vram::NONE; } ); } );
		limen::stl::string out = FMT_FORMAT( "drawables={} textures={} ({} in video memory) video memory free={} KB, texels in main memory {:.1f} KB (most {:.1f} KB), last frame: draws={} headers={} vertices={} (opaque {}, punch-through {}, translucent {} parameters; {} transformed, {} lit, {} skinned)",
			s.drawables.size(), s.textures.size(), resident, vram::available() / 1024, s.texels.now / 1024.0, s.texels.most / 1024.0, s.counts.items, s.counts.headers, s.counts.vertices,
			s.frame.lists[(uint8_t) List::OP].size(), s.frame.lists[(uint8_t) List::PT].size(), s.frame.lists[(uint8_t) List::TR].size(), s.counts.prepared, s.counts.lit, s.counts.skinned );
	#if LIMEN_ENV_DREAMCAST
		// (the PVR's own times, not a timer about a pass; the vertex buffer's use is set when a registration ends, so the last is a frame behind)
		pvr_stats_t stats;
		if ( pvr_get_stats( &stats ) == 0 ) out += FMT_FORMAT( "; pvr: frame {:.2f} ms, registration {:.2f} ms, render {:.2f} ms, {:.1f} fps, vertex buffer {} KB (most {} of {} KB)",
			stats.frame_last_time / 1.0e6, stats.reg_last_time / 1.0e6, stats.rnd_last_time / 1.0e6, stats.frame_rate,
			stats.vtx_buffer_used / 1024, stats.vtx_buffer_used_max / 1024, ext::pvr::settings::vertexBuffer / 1024 );
		out += FMT_FORMAT( "; faults: ISP memory {}, strip halt {}, vertex buffer full {}, object pointers {}, input {}, input overflow {}", faults[0], faults[1], faults[2], faults[3], faults[4], faults[5] );
	#endif
		return out;
	}

	const limen::renderer::Backend backend = {
		.name = "pvr",
		.configure = []( ext::json::Value& json ) {
			ext::pvr::settings::strips = json["strips"].as<bool>( ext::pvr::settings::strips );
			ext::pvr::settings::dma = json["dma"].as<bool>( ext::pvr::settings::dma );
			ext::pvr::settings::vertexBuffer = std::max<uint32_t>( 64, json["vertexBuffer"].as<uint32_t>( ext::pvr::settings::vertexBuffer / 1024 ) ) * 1024; // (KB)
			ext::pvr::settings::tileCut = json["tileCut"].as<bool>( ext::pvr::settings::tileCut );
			ext::pvr::settings::portals = std::min<uint32_t>( json["portals"].as<uint32_t>( ext::pvr::settings::portals ), ext::pvr::State::PORTALS );
			ext::pvr::settings::portalSide = json["portalSide"].as<uint32_t>( ext::pvr::settings::portalSide );
			if ( json["bins"].is_array() && json["bins"].size() == 5 ) for ( uint32_t i = 0; i < 5; ++i ) {
				const uint32_t words = json["bins"][i].as<uint32_t>( ext::pvr::settings::bins[i] );
				if ( words == 0 || words == 8 || words == 16 || words == 32 ) ext::pvr::settings::bins[i] = (uint8_t) words;
				else LIMEN_MSG_WARNING( "pvr: a bin of {} words is none of 0, 8, 16, 32", words );
			}
			ext::pvr::settings::binOverflow = std::min<uint32_t>( 16, json["binOverflow"].as<uint32_t>( ext::pvr::settings::binOverflow ) );
			ext::pvr::settings::lightingOf( json["lighting"].as<limen::stl::string>( "" ), ext::pvr::settings::lighting );
			ext::pvr::settings::shadowsOf( json["shadows"].as<limen::stl::string>( "" ), ext::pvr::settings::shadows );
			ext::pvr::settings::shadowScale = std::clamp( json["shadowScale"].as<float>( ext::pvr::settings::shadowScale ), 0.0f, 1.0f );
			ext::pvr::settings::skinFarEvery = std::max<uint32_t>( 1, json["skin"]["farEvery"].as<uint32_t>( ext::pvr::settings::skinFarEvery ) );
			ext::pvr::settings::skinFarDistance = std::max( 0.0f, json["skin"]["farDistance"].as<float>( ext::pvr::settings::skinFarDistance ) );
		},
		.initialize = initialize,
		.tick = tick,
		.render = render,
		.synchronize = []( uint8_t ) {},
		.flush = []{},
		.destroy = destroy,
		.screenshot = screenshot,
		.describe = describe,
		.caps = {
			.lights = ext::pvr::LIGHTS,
			.streams = true,
			.minified = true,
			.strips = true,
			.dtex = true,
		},
		.createTexture = ext::pvr::createTexture,
		.updateTexture = ext::pvr::updateTexture,
		.destroyTexture = ext::pvr::destroyTexture,
		.overlay = []( const limen::renderer::Overlay& frame ) {
			auto& s = state();
			std::lock_guard<std::mutex> lock( s.mutex );
			s.overlay.vertices = frame.vertices; s.overlay.indices = frame.indices; s.overlay.textures = frame.textures;
		},
		.worldText = []( const limen::renderer::WorldText& frame ) {
			auto& s = state();
			std::lock_guard<std::mutex> lock( s.mutex );
			s.worldText.glyphs = frame.glyphs; s.worldText.atlas = frame.atlas; s.worldText.view = frame.view; s.worldText.projection = frame.projection;
		},
		.debug = []( const limen::renderer::Debug& frame ) {
			auto& s = state();
			std::lock_guard<std::mutex> lock( s.mutex );
			s.debug.lines = frame.lines; s.debug.labels = frame.labels; s.debug.atlas = frame.atlas; s.debug.depth = frame.depth; s.debug.width = frame.width;
		},
		.worldSprites = []( const limen::renderer::WorldSprites& frame ) {
			auto& s = state();
			std::lock_guard<std::mutex> lock( s.mutex );
			s.worldSprites.sprites = frame.sprites; s.worldSprites.view = frame.view; s.worldSprites.projection = frame.projection;
		},
		.createView = ext::pvr::createView,
		.destroyView = ext::pvr::destroyView,
		.setScale = []( limen::renderer::ViewId, float ) {},
		.setCamera = ext::pvr::setCamera,
		.setSettings = ext::pvr::setSettings,
		.setSky = ext::pvr::setSky,
		.setScene = ext::pvr::setScene,
		.setPortals = ext::pvr::setPortals,
		.setSeen = ext::pvr::setSeen,
		.viewTexture = ext::pvr::viewTexture,
		.createScene = ext::pvr::createScene,
		.destroyScene = ext::pvr::destroyScene,
		.uploadArray = ext::pvr::uploadArray,
		.setImages = ext::pvr::setImages,
		.registerMesh = ext::pvr::registerMesh,
		.updateMesh = ext::pvr::updateMesh,
		.destroyMesh = ext::pvr::destroyMesh,
		.addDrawable = ext::pvr::addDrawable,
		.removeDrawable = ext::pvr::removeDrawable,
		.updateDraws = ext::pvr::updateDraws,
	};
	[[maybe_unused]] const bool registered = limen::renderer::registerBackend( backend );

	// the modes a frame reads, switched as it runs (a renderer made again loses what it streamed: no comparison by it on a Dreamcast)
	limen::stl::string command( const limen::stl::vector<limen::stl::string>& arguments ) {
		if ( arguments.empty() || arguments[0].empty() ) return describe();
		const auto& what = arguments[0];
		if ( what == "textures" ) { // each one's place and form (what decides how the chip reads it)
			auto& s = state();
			limen::stl::string out;
			s.textures.each( [&]( uint32_t id, Texture& t ) {
				const auto& l = t.layout;
				out += FMT_FORMAT( "\n{}: {}x{} {}{}{} at {:#x} (memory {}{})", id, l.width, l.height, l.vq ? "vq " : "", l.twiddled ? "twiddled " : "", l.mipmap ? "mipmapped" : "",
					l.address, t.memory == vram::NONE ? "none" : FMT_FORMAT( "{:#x}", t.memory ), l.vq ? FMT_FORMAT( ", codebook {} of 2 KB", l.address % 2048 ) : "" );
			} );
			return FMT_FORMAT( "{} textures:{}", s.textures.size(), out );
		}
		const limen::stl::string value = arguments.size() > 1 ? arguments[1] : "";
		if ( what == "shadows" ) return ext::pvr::settings::shadowsOf( value, ext::pvr::settings::shadows ) ? "shadows " + value : "error: shadows are off, blob, volumes, projected or maps";
		if ( what == "lighting" ) return ext::pvr::settings::lightingOf( value, ext::pvr::settings::lighting ) ? "lighting " + value : "error: lighting is flat, ambient, directional or vertex";
		if ( what == "scale" && !value.empty() ) { ext::pvr::settings::shadowScale = std::clamp( (float) std::atof( value.c_str() ), 0.0f, 1.0f ); return FMT_FORMAT( "shadow scale {}", ext::pvr::settings::shadowScale ); }
		if ( what == "skin" && !value.empty() ) {
			ext::pvr::settings::skinFarEvery = (uint32_t) std::max( 1, std::atoi( value.c_str() ) );
			if ( arguments.size() > 2 ) ext::pvr::settings::skinFarDistance = std::max( 0.0f, (float) std::atof( arguments[2].c_str() ) );
			return FMT_FORMAT( "skinned past {} m every {} frames", ext::pvr::settings::skinFarDistance, ext::pvr::settings::skinFarEvery );
		}
		return "usage: pvr [shadows <mode> | lighting <mode> | scale <0..1> | skin <every> [<distance>]]";
	}
	static limen::init::Registration pvrCommand( []{
		limen::console::registerCommand( "pvr", "The PVR backend: `pvr` (what it holds and its last frame), `pvr shadows off|blob|volumes|projected|maps`, `pvr lighting flat|ambient|directional|vertex`, `pvr scale <0..1>` (a shadow's darkness), `pvr skin <every> [<metres>]` (a skinned model past the metres skinned every so many frames): the next frame's", []( const limen::stl::vector<limen::stl::string>& arguments ) -> limen::stl::string { return ::command( arguments ); } );
	} );
}

#endif
