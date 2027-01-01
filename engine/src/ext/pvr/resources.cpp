#if LIMEN_USE_PVR

#include "backend.h"
#include <limen/utils/renderer/enums.h>
#include <limen/utils/renderer/material.h>
#include <cstring>

ext::pvr::State& ext::pvr::state() {
	static State s;
	return s;
}

// textures: the PVR's own layouts as they are (a .dtex's), anything else converted to 16-bit and twiddled at a power of two from 8 to 1024; a data one
// (never sampled) not kept at all
namespace {
	using namespace ext::pvr;
	namespace Format = limen::renderer::enums::Format;

	uint32_t power( uint32_t n ) { uint32_t p = 8; while ( p < n && p < 1024 ) p <<= 1; return p; }
	// images held in main memory, more or fewer bytes (State::texels)
	void hold( State& s, ptrdiff_t bytes ) { s.texels.now += bytes; s.texels.most = std::max( s.texels.most, s.texels.now ); }
	struct Held {
		State& s;
		size_t bytes;
		Held( State& s, size_t bytes ) : s( s ), bytes( bytes ) { ::hold( s, (ptrdiff_t) bytes ); }
		~Held() { ::hold( s, -(ptrdiff_t) bytes ); }
	};

	void release( State& s, Texture& t ) {
		++s.textures.changed; // (what draws it is recorded again: Drawable::Item)
		if ( t.memory != vram::NONE ) s.retired.push_back( { t.memory } );
		t.memory = vram::NONE;
		t.layout = {};
		for ( int f = 0; f < 6; ++f ) {
			if ( t.faceMemory[f] != vram::NONE ) s.retired.push_back( { t.faceMemory[f] } );
			t.faceMemory[f] = vram::NONE;
			t.faces[f] = {};
		}
		::hold( s, -(ptrdiff_t) t.alpha.size() );
		limen::stl::vector<uint8_t>().swap( t.alpha );
	}

	// one flat image into video memory: a PVR layout as it is (a .dtex's), anything else 16-bit and twiddled at a power of two from 8 to `largest`
	// (8-bit RGB or RGBA; a coverage one white, its alpha kept when asked for)
	bool place( State& s, TextureLayout& layout, uint32_t& memory, const uint8_t* pixels, size_t bytes, pod::Vector2ui size, size_t format, size_t channels, const limen::renderer::TextureDesc& desc, uint32_t largest, limen::stl::vector<uint8_t>* alpha ) {
		if ( size.x == 0 || size.y == 0 || !pixels ) return false;
		if ( format >= Format::PVR_ARGB1555_TWID && format <= Format::PVR_ARGB4444_VQ_MIPMAP ) {
			const uint32_t f = (uint32_t) format - Format::PVR_ARGB1555_TWID;
			layout.pixel = (Pixel) ( f % 3 ); // (each kind in the order 1555, 565, 4444)
			layout.twiddled = true; // (a VQ texture's indices are twiddled, whatever its file's flag)
			layout.vq = format >= Format::PVR_ARGB1555_VQ_TWID;
			layout.mipmap = ( format >= Format::PVR_ARGB1555_VQ_MIPMAP_TWID && format <= Format::PVR_ARGB4444_VQ_MIPMAP_TWID ) || format >= Format::PVR_ARGB1555_VQ_MIPMAP;
			layout.width = (uint16_t) size.x; layout.height = (uint16_t) size.y;
			memory = vram::allocate( bytes );
			if ( memory == vram::NONE ) { LIMEN_MSG_ERROR( "pvr: no video memory for a {}x{} texture", size.x, size.y ); return false; }
			vram::write( memory, pixels, bytes & ~(size_t) 1 );
			layout.address = memory;
			return true;
		}
		if ( channels != 3 && channels != 4 ) { LIMEN_MSG_WARNING( "pvr: a texture of {} channels is not drawn", channels ); return false; }

		uint32_t w = ::power( size.x ), h = ::power( size.y );
		while ( w > largest ) w >>= 1;
		while ( h > largest ) h >>= 1;
		// (its conversion's scratch, let go once it is in video memory)
		limen::stl::vector<uint8_t> rgba( (size_t) w * h * 4 );
		limen::stl::vector<uint16_t> texels( (size_t) w * h );
		const Held scratch( s, rgba.size() + texels.size() * 2 );
		bool opaque = true;
		const bool coverage = desc.usage == limen::renderer::TextureUsage::COVERAGE;
		if ( alpha ) { ::hold( s, -(ptrdiff_t) alpha->size() ); alpha->resize( coverage ? (size_t) w * h : 0 ); ::hold( s, (ptrdiff_t) alpha->size() ); }
		for ( uint32_t y = 0; y < h; ++y ) for ( uint32_t x = 0; x < w; ++x ) {
			const uint8_t* p = pixels + ( (size_t) ( y * size.y / h ) * size.x + ( x * size.x / w ) ) * channels; // (nearest, to the power of two)
			uint8_t* q = &rgba[( (size_t) y * w + x ) * 4];
			if ( coverage ) { q[0] = q[1] = q[2] = 255; q[3] = channels == 4 ? p[3] : p[0]; if ( alpha ) (*alpha)[(size_t) y * w + x] = q[3]; }
			else { q[0] = p[0]; q[1] = p[1]; q[2] = p[2]; q[3] = channels == 4 ? p[3] : 255; }
			opaque = opaque && q[3] == 255;
		}
		layout.pixel = opaque ? Pixel::RGB565 : Pixel::ARGB4444;
		layout.twiddled = true;
		layout.width = (uint16_t) w; layout.height = (uint16_t) h;
		ext::pvr::convert( rgba.data(), w, h, layout.pixel, true, texels.data() );
		memory = vram::allocate( texels.size() * 2 );
		if ( memory == vram::NONE ) { LIMEN_MSG_ERROR( "pvr: no video memory for a {}x{} texture", w, h ); return false; }
		vram::write( memory, texels.data(), texels.size() * 2 );
		layout.address = memory;
		return true;
	}

	void upload( State& s, Texture& t, const pod::Image& source ) {
		++t.version;
		++s.textures.changed; // (what draws it is recorded again: Drawable::Item)
		// its average, every 7th texel's, of 8-bit colour (a .dtex's not read: 1): what a detail is drawn as, the PVR drawing one texture a pass
		t.average = { 1, 1, 1, 1 };
		if ( source.format < Format::PVR_ARGB1555_TWID && ( source.channels == 3 || source.channels == 4 ) && source.bpp == 8 * source.channels && !source.pixels.empty() ) {
			const auto& pixels = source.pixels;
			const size_t channels = source.channels;
			double sum[4] = {}; size_t n = 0;
			for ( size_t i = 0; i + channels <= pixels.size(); i += channels * 7, ++n ) for ( size_t c = 0; c < channels; ++c ) sum[c] += pixels[i + c];
			if ( n ) t.average = { (float) ( sum[0] / n / 255.0 ), (float) ( sum[1] / n / 255.0 ), (float) ( sum[2] / n / 255.0 ), channels == 4 ? (float) ( sum[3] / n / 255.0 ) : 1.0f };
		}
		if ( t.desc.usage == limen::renderer::TextureUsage::DATA ) return; // (never sampled: nothing kept, drawn as no texture)
		// a lightmap's RGBE as colour (the PVR does not decode it as it draws; its .dtex is colour already)
		const pod::Image* image = &source;
		pod::Image decoded;
		const bool packed = source.format >= Format::PVR_ARGB1555_TWID && source.format <= Format::PVR_ARGB4444_VQ_MIPMAP;
		if ( t.desc.rgbe && !packed ) { decoded = source; limen::image::decodeRGBE( decoded ); image = &decoded; }
		const Held decoding( s, decoded.pixels.size() );
		const auto size = image->size;
		const size_t format = image->format;
		const size_t channels = image->channels;
		if ( !packed && image->bpp != 8 * channels ) { LIMEN_MSG_WARNING( "pvr: a texture of {} bits a pixel is not drawn", image->bpp ); return; }
		const auto& pixels = image->pixels;

		switch ( t.desc.kind ) {
			case limen::renderer::TextureKind::FLAT:
				::place( s, t.layout, t.memory, pixels.data(), pixels.size(), size, format, channels, t.desc, 1024, &t.alpha );
				break;
			// six faces stacked down the image, each its own texture; on the PC no bigger than the Dreamcast's (the .dtex converter's 64), whose are read as .dtex
			case limen::renderer::TextureKind::CUBE: {
				const pod::Vector2ui face = { size.x, size.y / 6 };
				const size_t bytes = pixels.size() / 6;
			#if LIMEN_ENV_DREAMCAST
				const uint32_t largest = 1024;
			#else
				const uint32_t largest = 64;
			#endif
				for ( int f = 0; f < 6 && face.y > 0; ++f ) ::place( s, t.faces[f], t.faceMemory[f], pixels.data() + bytes * f, bytes, face, format, channels, t.desc, largest, NULL );
			} break;
			default: break; // (volumes, arrays: nothing the PVR draws yet)
		}
	}
}

limen::renderer::TextureId ext::pvr::createTexture( const pod::Image& image, const limen::renderer::TextureDesc& desc ) {
	auto& s = state();
	std::lock_guard<std::mutex> lock( s.mutex );
	Texture t;
	t.desc = desc;
	::upload( s, t, image );
	return s.textures.add( t );
}
void ext::pvr::updateTexture( limen::renderer::TextureId id, const pod::Image& image ) {
	auto& s = state();
	std::lock_guard<std::mutex> lock( s.mutex );
	auto* t = s.textures.get( id );
	if ( !t ) return;
	::release( s, *t );
	::upload( s, *t, image );
}
void ext::pvr::destroyTexture( limen::renderer::TextureId id ) {
	auto& s = state();
	std::lock_guard<std::mutex> lock( s.mutex );
	auto* t = s.textures.get( id );
	if ( !t ) return;
	::release( s, *t );
	s.textures.remove( id );
}
// video memory let go of a while ago (the frames the PVR may still draw done with it); at the end, all of it
void ext::pvr::tickRetired( bool all ) {
	auto& s = state();
	for ( size_t i = 0; i < s.retired.size(); ) {
		auto& r = s.retired[i];
		if ( !all && r.ticks-- > 0 ) { ++i; continue; }
		vram::release( r.memory );
		r = s.retired.back(); s.retired.pop_back();
	}
}
void ext::pvr::releaseAll() {
	auto& s = state();
	s.textures.each( [&]( uint32_t, Texture& t ) { ::release( s, t ); } );
	if ( s.textMasks.edgeMemory != vram::NONE ) s.retired.push_back( { s.textMasks.edgeMemory } );
	if ( s.textMasks.fillMemory != vram::NONE ) s.retired.push_back( { s.textMasks.fillMemory } );
	s.textMasks = {};
	if ( s.blob.memory != vram::NONE ) s.retired.push_back( { s.blob.memory } );
	s.blob = {};
	if ( s.shadowMap.memory != vram::NONE ) s.retired.push_back( { s.shadowMap.memory } );
	s.shadowMap.memory = vram::NONE; s.shadowMap.drawn = false; s.shadowMap.frame.clear();
	for ( auto& portal : s.portals ) {
		if ( portal.memory != vram::NONE ) s.retired.push_back( { portal.memory } );
		portal.memory = vram::NONE; portal.drawn = false; portal.frame.clear();
	}
	s.overlay = {}; s.worldText = {}; s.debug = {};
	ext::pvr::tickRetired( true );
	ext::pvr::forgetMaps();
	s.textures.clear(); s.scenes.clear(); s.meshes.clear(); s.drawables.clear(); s.views.clear(); s.feeds.clear();
	s.frame.clear();
	s.image = {};
}

// views: a camera and what it draws
limen::renderer::ViewId ext::pvr::createView( const limen::renderer::ViewDesc& desc ) {
	View view;
	// (the scene's own modes, over the settings')
	view.ownLighting = !desc.pvr.lighting.empty() && settings::lightingOf( desc.pvr.lighting, view.lighting );
	view.ownShadows = !desc.pvr.shadows.empty() && settings::shadowsOf( desc.pvr.shadows, view.shadows );
	auto& s = state();
	std::lock_guard<std::mutex> lock( s.mutex );
	// a feed: its texture, a square as wide as its widest side (a power of two, no wider than a portal's), RGB565 as a portal's, repeated as the
	// materials that show it read it (Vulkan's: a screen's UVs run a little past its edges); none: not drawn
	if ( desc.feed.x > 0 && desc.feed.y > 0 ) {
		uint32_t side = 32;
		while ( side < std::min<uint32_t>( std::max( desc.feed.x, desc.feed.y ), std::min<uint32_t>( settings::portalSide, 1024 ) ) ) side <<= 1;
		Texture texture;
		texture.memory = vram::allocate( side * side * 2 );
		if ( texture.memory != vram::NONE ) {
			texture.layout = { texture.memory, (uint16_t) side, (uint16_t) side, Pixel::RGB565, false };
			view.feed = side;
			view.texture = s.textures.add( texture );
		}
	}
	return s.views.add( view );
}
limen::renderer::TextureId ext::pvr::viewTexture( limen::renderer::ViewId id ) {
	auto& s = state();
	std::lock_guard<std::mutex> lock( s.mutex );
	const auto* v = s.views.get( id );
	return v ? v->texture : 0;
}
void ext::pvr::setSky( limen::renderer::ViewId id, limen::renderer::TextureId cube ) {
	auto& s = state();
	std::lock_guard<std::mutex> lock( s.mutex );
	if ( auto* v = s.views.get( id ) ) v->sky = cube;
}
void ext::pvr::destroyView( limen::renderer::ViewId id ) {
	auto& s = state();
	std::lock_guard<std::mutex> lock( s.mutex );
	// (a feed's texture with it)
	if ( auto* v = s.views.get( id ); v && v->texture ) {
		if ( auto* t = s.textures.get( v->texture ) ) ::release( s, *t );
		s.textures.remove( v->texture );
	}
	s.feeds.erase( id );
	s.views.remove( id );
}
void ext::pvr::setCamera( limen::renderer::ViewId id, const limen::renderer::Camera& camera ) {
	auto& s = state();
	std::lock_guard<std::mutex> lock( s.mutex );
	if ( auto* v = s.views.get( id ) ) v->camera = camera;
}
void ext::pvr::setSettings( limen::renderer::ViewId id, const limen::renderer::ViewSettings& settings ) {
	auto& s = state();
	std::lock_guard<std::mutex> lock( s.mutex );
	if ( auto* v = s.views.get( id ) ) v->settings = settings;
}
void ext::pvr::setPortals( limen::renderer::ViewId id, const limen::renderer::ViewPortals& portals ) {
	auto& s = state();
	std::lock_guard<std::mutex> lock( s.mutex );
	if ( auto* v = s.views.get( id ) ) v->portals = portals;
}
void ext::pvr::setSeen( limen::renderer::ViewId id, const limen::renderer::ViewSeen& seen ) {
	auto& s = state();
	std::lock_guard<std::mutex> lock( s.mutex );
	auto* v = s.views.get( id );
	if ( !v ) return;
	v->seen.assign( seen.bits.begin(), seen.bits.end() );
	v->words = seen.words; v->eyes = seen.bits.size() >= (size_t) seen.words * seen.eyes ? seen.eyes : 0;
	auto* scene = s.scenes.get( v->scene );
	if ( !scene || scene->boxes.version == seen.version ) return;
	scene->boxes.version = seen.lo && seen.hi && seen.lo->size() == seen.hi->size() ? seen.version : 0;
	if ( scene->boxes.version ) { scene->boxes.lo = *seen.lo; scene->boxes.hi = *seen.hi; }
	else { scene->boxes.lo.clear(); scene->boxes.hi.clear(); }
}
void ext::pvr::setScene( limen::renderer::ViewId id, limen::renderer::SceneId scene ) {
	auto& s = state();
	std::lock_guard<std::mutex> lock( s.mutex );
	if ( auto* v = s.views.get( id ) ) v->scene = scene;
}

// scenes: copies of the arrays the frame reads (the rest, the GI's and the like, are not kept)
limen::renderer::SceneId ext::pvr::createScene() {
	auto& s = state();
	std::lock_guard<std::mutex> lock( s.mutex );
	return s.scenes.add( Scene{} );
}
void ext::pvr::destroyScene( limen::renderer::SceneId id ) {
	auto& s = state();
	std::lock_guard<std::mutex> lock( s.mutex );
	s.scenes.remove( id );
}
bool ext::pvr::uploadArray( limen::renderer::SceneId id, limen::renderer::SceneArray array, const void* data, size_t bytes, const limen::stl::vector<limen::renderer::ByteRange>& changed ) {
	using A = limen::renderer::SceneArray;
	if ( array != A::INSTANCES && array != A::OBJECTS && array != A::MATERIALS && array != A::TEXTURES && array != A::JOINTS && array != A::LIGHTS ) return false;
	auto& s = state();
	std::lock_guard<std::mutex> lock( s.mutex );
	auto* scene = s.scenes.get( id );
	if ( !scene || !data ) return false;
	auto& copy = scene->arrays[(size_t) array];
	// what draws are recorded with, or lit by, changed: they are recorded again (Drawable::Item), their lights chosen again (Drawable::Chosen)
	if ( array == A::MATERIALS || array == A::TEXTURES || array == A::LIGHTS ) {
		bool differs = copy.size() != bytes;
		const auto compare = [&]( size_t from, size_t to ) {
			if ( differs ) return;
			if ( array == A::LIGHTS ) { differs = std::memcmp( copy.data() + from, (const uint8_t*) data + from, to - from ) != 0; return; }
			const size_t size = array == A::MATERIALS ? sizeof( pod::Material ) : sizeof( pod::Texture );
			for ( size_t at = from / size * size; at < to && at + size <= bytes && !differs; at += size ) { // (each one the range reaches into)
				if ( array == A::TEXTURES ) { differs = ( (const pod::Texture*) ( copy.data() + at ) )->index != ( (const pod::Texture*) ( (const uint8_t*) data + at ) )->index; continue; }
				const auto& a = *(const pod::Material*) ( copy.data() + at ); const auto& b = *(const pod::Material*) ( (const uint8_t*) data + at );
				differs = a.indexAlbedo != b.indexAlbedo || a.modeAlpha != b.modeAlpha || a.factorAlphaCutoff != b.factorAlphaCutoff || a.flags != b.flags || a.modeDetail != b.modeDetail
					|| a.indexDetail != b.indexDetail || a.factorDetail != b.factorDetail || a.indexBlendAlbedo != b.indexBlendAlbedo;
			}
		};
		if ( changed.empty() ) compare( 0, bytes );
		else for ( auto& range : changed ) if ( range.offset < bytes ) compare( range.offset, std::min( bytes, range.offset + range.length ) );
		if ( differs ) ++( array == A::LIGHTS ? scene->lit : scene->recorded );
	}
	const bool whole = changed.empty() || copy.size() != bytes;
	copy.resize( bytes );
	if ( whole ) { memcpy( copy.data(), data, bytes ); return false; }
	for ( auto& range : changed ) {
		if ( range.offset >= bytes ) continue;
		memcpy( copy.data() + range.offset, (const uint8_t*) data + range.offset, std::min( range.length, bytes - range.offset ) );
	}
	return false; // (nothing is bound to it that would need binding again)
}
void ext::pvr::setImages( limen::renderer::SceneId id, const limen::stl::vector<limen::renderer::TextureId>& flat, const limen::stl::vector<limen::renderer::TextureId>& cubes, int32_t sky ) {
	auto& s = state();
	std::lock_guard<std::mutex> lock( s.mutex );
	auto* scene = s.scenes.get( id );
	if ( !scene ) return;
	if ( scene->flat != flat || scene->cubes != cubes || scene->sky != sky ) ++scene->recorded;
	scene->flat = flat;
	scene->cubes = cubes;
	scene->sky = sky;
}

// meshes (the engine's, by reference) and what draws them
limen::renderer::MeshId ext::pvr::registerMesh( const limen::Mesh& mesh ) {
	auto& s = state();
	std::lock_guard<std::mutex> lock( s.mutex );
	return s.meshes.add( Mesh{ &mesh } );
}
bool ext::pvr::updateMesh( limen::renderer::MeshId id, const limen::Mesh& mesh ) {
	auto& s = state();
	std::lock_guard<std::mutex> lock( s.mutex );
	if ( auto* m = s.meshes.get( id ) ) { m->mesh = &mesh; m->reached.clear(); m->normals.clear(); m->strips.clear(); m->narrow.clear(); m->silhouettes.clear(); m->draws.clear(); m->skinning = {}; ++m->version; ++s.drawn; }
	return false; // (each frame reads it as it is: nothing recorded)
}
void ext::pvr::destroyMesh( limen::renderer::MeshId id ) {
	auto& s = state();
	std::lock_guard<std::mutex> lock( s.mutex );
	s.meshes.remove( id );
}
limen::renderer::DrawableId ext::pvr::addDrawable( limen::renderer::SceneId scene, limen::renderer::MeshId mesh, const limen::renderer::DrawState& drawState ) {
	auto& s = state();
	std::lock_guard<std::mutex> lock( s.mutex );
	if ( !s.meshes.get( mesh ) ) return 0;
	Drawable d;
	d.scene = scene; d.mesh = mesh; d.state = drawState;
	++s.drawn;
	return s.drawables.add( d );
}
void ext::pvr::removeDrawable( limen::renderer::DrawableId id ) {
	auto& s = state();
	std::lock_guard<std::mutex> lock( s.mutex );
	if ( s.drawables.remove( id ) ) ++s.drawn;
}
void ext::pvr::updateDraws( limen::renderer::DrawableId id, const pod::DrawCommand* commands, size_t count ) {
	auto& s = state();
	std::lock_guard<std::mutex> lock( s.mutex );
	auto* d = s.drawables.get( id );
	if ( !d ) return;
	d->commands.assign( commands, commands + count );
	++s.drawn;
}

#endif
