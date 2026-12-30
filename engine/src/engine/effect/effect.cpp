#include <limen/engine/effect/effect.h>
#include <limen/utils/debug/profile.h>
#include <cstdlib>
#include <limen/engine/particles/behavior.h>
#include <limen/engine/portal/behavior.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/asset/asset.h>
#include <limen/utils/renderer/backend.h>
#include <limen/utils/camera/camera.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/math/quaternion.h>
#include <limen/utils/image/image.h>
#include <limen/utils/io/file.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/math/physics.h>

#include <algorithm>
#include <cmath>
#include <mutex>

namespace {
	// a held one's path: where it was by its age then; one it came to by a portal, that portal's way through (its step drawn into the one and
	// out of the other, not across between them)
	struct Point { float age = 0.0f; pod::Vector3f at = {}; bool passed = false; pod::Transform<> through; };
	struct Shown { limen::effect::Sprite sprite; float age = 0.0f; bool streak = false; pod::Vector3f to = {}; float seen = 0.0f; bool drawn = false;
		limen::stl::vector<Point> path; uint32_t passes = 0; };
	constexpr float GLOW_FADE = 8.0f; // a glow's alpha a second as it is seen or hidden
	constexpr float GLOW_NEAR = 0.3f; // metres before a glow's middle what is there does not hide it (its lamp)
	limen::stl::vector<Shown> shown;
	limen::stl::unordered_map<size_t, Shown> held; // on entities, by their uid
	limen::stl::unordered_map<size_t, limen::effect::Strip> strips; // likewise
	size_t scene = 0; // whose they are
	// a picture's frames as textures, made the first time it is shown (after a restart, again: lost)
	using Picture = limen::effect::Picture;
	limen::stl::unordered_map<limen::stl::string, Picture> pictures;

	const Picture* pictureOf( const limen::stl::string& file ) {
		auto& picture = ::pictures[file];
		if ( picture.tried ) return picture.frames.empty() ? nullptr : &picture;
		picture.tried = true;
		// the engine's own: a white disk, soft to its edge (a Dark particle's, tinted by its colour)
		if ( file == "effect://disk" ) {
			constexpr uint32_t SIDE = 64;
			pod::Image disk;
			limen::stl::vector<uint8_t> pixels( SIDE * SIDE * 4 );
			for ( uint32_t y = 0; y < SIDE; ++y ) for ( uint32_t x = 0; x < SIDE; ++x ) {
				const float dx = ( x + 0.5f ) / SIDE * 2.0f - 1.0f, dy = ( y + 0.5f ) / SIDE * 2.0f - 1.0f;
				const float r = std::sqrt( dx * dx + dy * dy ), a = std::clamp( 1.0f - r, 0.0f, 1.0f );
				uint8_t* p = &pixels[( y * SIDE + x ) * 4];
				// (its light falls off as its cover does: added, as a cloud or a glow is, it is round too, not its square)
				p[0] = p[1] = p[2] = p[3] = (uint8_t) ( a * a * ( 3.0f - 2.0f * a ) * 255.0f );
			}
			limen::image::load( disk, pixels, { SIDE, SIDE }, 8, 4 );
			picture.frames.emplace_back( limen::renderer::createTexture( disk ) );
			picture.width = (float) SIDE;
			return &picture;
		}
		// the engine's ring: soft white round just inside an opening's edge, its frame's quad (the fire's, inside it as Portal's), for a renderer without
		// the frame's fire
		if ( file == "effect://ring" ) {
			constexpr uint32_t SIDE = 128;
			pod::Image ring;
			limen::stl::vector<uint8_t> pixels( SIDE * SIDE * 4 );
			for ( uint32_t y = 0; y < SIDE; ++y ) for ( uint32_t x = 0; x < SIDE; ++x ) {
				const float dx = ( x + 0.5f ) / SIDE * 2.0f - 1.0f, dy = ( y + 0.5f ) / SIDE * 2.0f - 1.0f;
				const float r = std::sqrt( dx * dx + dy * dy ), edge = 0.93f;
				const float a = r < edge ? std::clamp( ( r - edge * 0.72f ) / ( edge * 0.28f ), 0.0f, 1.0f ) : std::clamp( 1.0f - ( r - edge ) / ( 1.0f - edge ), 0.0f, 1.0f );
				uint8_t* p = &pixels[( y * SIDE + x ) * 4];
				p[0] = p[1] = p[2] = p[3] = (uint8_t) ( a * a * 255.0f );
			}
			limen::image::load( ring, pixels, { SIDE, SIDE }, 8, 4 );
			picture.frames.emplace_back( limen::renderer::createTexture( ring ) );
			picture.width = (float) SIDE;
			return &picture;
		}
		// the engine's noise: a blurred one that tiles, its channels apart (a portal's frame's: scrolled two ways, each read through the other)
		if ( file == "effect://noise" ) {
			constexpr uint32_t SIDE = 256, CELLS = 16;
			limen::stl::vector<uint8_t> pixels( SIDE * SIDE * 4 );
			auto hash = []( uint32_t x, uint32_t y, uint32_t k ) { uint32_t h = x * 0x8DA6B343u ^ y * 0xD8163841u ^ k * 0xCB1AB31Fu; h ^= h >> 13; h *= 0x5BD1E995u; h ^= h >> 15; return ( h & 0xFFFFu ) / 65535.0f; };
			for ( uint32_t y = 0; y < SIDE; ++y ) for ( uint32_t x = 0; x < SIDE; ++x ) for ( uint32_t k = 0; k < 4; ++k ) {
				// two octaves of smooth value noise over cells that wrap
				float sum = 0.0f, weight = 0.0f;
				for ( uint32_t octave = 0, cells = CELLS; octave < 2; ++octave, cells *= 2 ) {
					const float fx = ( x + 0.5f ) / SIDE * cells, fy = ( y + 0.5f ) / SIDE * cells;
					const uint32_t x0 = (uint32_t) fx % cells, y0 = (uint32_t) fy % cells, x1 = ( x0 + 1 ) % cells, y1 = ( y0 + 1 ) % cells;
					float tx = fx - std::floor( fx ), ty = fy - std::floor( fy );
					tx = tx * tx * ( 3.0f - 2.0f * tx ); ty = ty * ty * ( 3.0f - 2.0f * ty );
					const float a = hash( x0, y0, k + octave * 4 ), b = hash( x1, y0, k + octave * 4 ), c = hash( x0, y1, k + octave * 4 ), d = hash( x1, y1, k + octave * 4 );
					const float w = octave == 0 ? 1.0f : 0.5f;
					sum += w * ( a + ( b - a ) * tx + ( c - a ) * ty + ( a - b - c + d ) * tx * ty );
					weight += w;
				}
				pixels[( y * SIDE + x ) * 4 + k] = (uint8_t) std::clamp( sum / weight * 255.0f, 0.0f, 255.0f );
			}
			pod::Image noise;
			limen::image::load( noise, pixels, { SIDE, SIDE }, 8, 4 );
			picture.frames.emplace_back( limen::renderer::createTexture( noise ) );
			picture.width = (float) SIDE;
			return &picture;
		}
		// a ramp of a colour (`effect://ramp/r,g,b`): dark to it, then to white (a portal's frame's flames, where it has no ramp of its own)
		if ( file.starts_with( "effect://ramp/" ) ) {
			const auto parts = limen::string::split( file.substr( 14 ), "," );
			const pod::Vector3f color = { parts.size() > 0 ? (float) std::atof( parts[0].c_str() ) : 1.0f, parts.size() > 1 ? (float) std::atof( parts[1].c_str() ) : 1.0f, parts.size() > 2 ? (float) std::atof( parts[2].c_str() ) : 1.0f };
			constexpr uint32_t SIDE = 64;
			limen::stl::vector<uint8_t> pixels( SIDE * 4 );
			for ( uint32_t x = 0; x < SIDE; ++x ) {
				const float t = ( x + 0.5f ) / SIDE, dark = std::min( 1.0f, t * 1.6f ), white = std::clamp( ( t - 0.7f ) / 0.3f, 0.0f, 1.0f );
				for ( uint32_t k = 0; k < 3; ++k ) {
					const float c = color[k] * dark * dark;
					pixels[x * 4 + k] = (uint8_t) std::clamp( ( c + ( 1.0f - c ) * white * white * 0.6f ) * 255.0f, 0.0f, 255.0f );
				}
				pixels[x * 4 + 3] = 255;
			}
			pod::Image ramp;
			limen::image::load( ramp, pixels, { SIDE, 1 }, 8, 4 );
			picture.frames.emplace_back( limen::renderer::createTexture( ramp ) );
			picture.width = (float) SIDE;
			return &picture;
		}
		// (`file#selector`: a part its importer reads alone, a Dark bitmap animation's frames; kept under the whole name)
		auto payload = limen::asset::resolvePart( file );
		payload.type = limen::asset::Type::IMAGE;
		auto loaded = limen::asset::load( payload );
		if ( !loaded.empty() && !payload.selector.empty() ) loaded += "#" + payload.selector;
		if ( loaded.empty() || !limen::asset::has( loaded ) ) { LIMEN_MSG_WARNING( "effect: no picture at {}", file ); return nullptr; }
		const auto& image = limen::asset::get<pod::Image>( loaded );
		// its frames, one after another in its pixels (a VTF's)
		const uint32_t frames = std::max<uint32_t>( 1, image.layers ), height = image.size.y; // (a VTF's frames follow one another in its pixels)
		const size_t bytes = (size_t) image.size.x * height * ( image.bpp / 8 );
		// (none to make a texture of: an empty or unread picture would fail its renderer's texture)
		if ( image.size.x == 0 || height == 0 || bytes == 0 || image.pixels.empty() ) { LIMEN_MSG_WARNING( "effect: {} is a picture of nothing ({}x{}, {} bits)", file, image.size.x, height, image.bpp ); limen::asset::remove( loaded ); return nullptr; }
		for ( uint32_t f = 0; f < frames && bytes * ( f + 1 ) <= image.pixels.size(); ++f ) {
			pod::Image frame = image;
			frame.layers = 1;
			frame.pixels.assign( image.pixels.begin() + bytes * f, image.pixels.begin() + bytes * ( f + 1 ) );
			frame.size = { image.size.x, height };
			picture.frames.emplace_back( limen::renderer::createTexture( frame ) );
		}
		picture.aspect = height > 0 ? (float) image.size.x / (float) height : 1.0f;
		picture.width = (float) image.size.x;
		limen::asset::remove( loaded ); // (its frames are textures now)
		return picture.frames.empty() ? nullptr : &picture;
	}
	// a new scene: what the last one showed is gone
	void own() {
		const size_t uid = limen::scene::scenes.empty() ? 0 : limen::scene::current().uid();
		if ( uid == ::scene ) return;
		::scene = uid;
		::shown.clear();
		::held.clear();
		::strips.clear();
	}
}

const limen::effect::Picture* limen::effect::picture( const limen::stl::string& image ) { return image.empty() ? nullptr : ::pictureOf( image ); }
void limen::effect::add( const Sprite& sprite ) {
	::own();
	if ( sprite.image.empty() || sprite.seconds < 0.0f || ( sprite.size <= 0.0f && sprite.texel <= 0.0f ) ) return; // (0: the next frame only)
	// a decal over the most: the oldest goes
	if ( limen::vector::dot( sprite.normal, sprite.normal ) > 0.0f ) {
		size_t decals = 0, oldest = ::shown.size();
		for ( size_t i = 0; i < ::shown.size(); ++i ) {
			if ( limen::vector::dot( ::shown[i].sprite.normal, ::shown[i].sprite.normal ) <= 0.0f || ::shown[i].streak ) continue;
			++decals;
			if ( oldest == ::shown.size() || ::shown[i].age > ::shown[oldest].age ) oldest = i;
		}
		if ( decals >= DECALS && oldest < ::shown.size() ) ::shown.erase( ::shown.begin() + oldest );
	}
	::shown.emplace_back( Shown{ sprite } );
}
void limen::effect::streak( const pod::Vector3f& from, const pod::Vector3f& to, const limen::stl::string& image, float width, const pod::Vector4f& color, float seconds ) {
	::own();
	if ( image.empty() || seconds < 0.0f ) return; // (0: the next frame only)
	Shown s;
	s.sprite.image = image; s.sprite.at = from; s.sprite.size = width; s.sprite.color = color; s.sprite.seconds = seconds; s.sprite.blend = limen::renderer::WorldSprite::ADDITIVE;
	s.streak = true; s.to = to;
	::shown.emplace_back( s );
}
void limen::effect::hold( size_t uid, const Sprite& sprite ) {
	::own();
	if ( !uid || sprite.image.empty() ) return;
	auto& s = ::held[uid];
	const float age = s.age, seen = s.seen;
	const uint32_t passes = s.passes;
	auto path = std::move( s.path );
	s = Shown{ sprite };
	s.age = age;
	s.seen = seen;
	s.passes = passes;
	s.path = std::move( path );
}
void limen::effect::holdStrip( size_t uid, Strip&& strip ) {
	::own();
	if ( !uid || strip.image.empty() || strip.points.size() < 2 ) { ::strips.erase( uid ); return; }
	::strips[uid] = std::move( strip );
}
void limen::effect::release( size_t uid ) { ::held.erase( uid ); ::strips.erase( uid ); }
size_t limen::effect::count() { return ::shown.size() + ::held.size() + ::strips.size(); }
void limen::effect::lost() { ::pictures.clear(); }
void limen::effect::draw( float dt ) {
	::own();
	if ( ::shown.empty() && ::strips.empty() && ::scene == 0 ) return;
	for ( auto& s : ::shown ) if ( s.drawn ) s.age += dt; // (each is drawn a frame at least: a long frame does not lose a muzzle's flash)
	::shown.erase( std::remove_if( ::shown.begin(), ::shown.end(), []( const Shown& s ) { return s.drawn && s.age >= s.sprite.seconds; } ), ::shown.end() ); // (one of 0 s: once drawn)
	if ( limen::scene::scenes.empty() ) return;
	auto& scene = limen::scene::current();
	auto& camera = scene.getCamera( scene.getController() );
	const auto view = limen::camera::view( camera ), projection = limen::camera::projection( camera );
	const auto eye = limen::transform::flatten( camera.transform );
	limen::stl::vector<limen::renderer::WorldSprite> sprites;
	sprites.reserve( ::shown.size() + ::held.size() );
	// those held: where their entities are, their frames round and round; one whose entity is gone, gone; a glow over all while its middle is seen
	limen::stl::vector<Shown> placed;
	auto& controller = scene.getController();
	const pod::PhysicsBody* eyeBody = controller.hasComponent<pod::PhysicsBody>() ? &controller.getComponent<pod::PhysicsBody>() : nullptr;
	{ LIMEN_PROFILE_ZONE( "effects: held" );
	for ( auto it = ::held.begin(); it != ::held.end(); ) {
		auto* entity = limen::Entity::find( it->first );
		if ( !entity ) { it = ::held.erase( it ); continue; }
		auto& held = it->second;
		held.age += dt;
		Shown s = held;
		s.sprite.at = limen::transform::flatten( entity->getComponent<pod::Transform<>>() ).position + s.sprite.at;
		s.sprite.seconds = 0.0f; // (held: no fade)
		// its trail: where it was, the last `seconds` of it, each step a streak fading to the tail
		if ( !s.sprite.trail.image.empty() && s.sprite.trail.seconds > 0.0f ) {
			auto& path = held.path;
			Point point{ held.age, s.sprite.at };
			// (gone through a portal since: by its body's last pass, the way through the pair)
			if ( entity->hasComponent<pod::PhysicsBody>() ) {
				const auto& body = entity->getComponent<pod::PhysicsBody>();
				if ( body.portalPasses != held.passes && !path.empty() && body.world ) {
					pod::Portal from, to;
					if ( limen::physics::getPortal( *body.world, body.portalFrom, from ) && limen::physics::getPortal( *body.world, body.portalTo, to ) ) { point.passed = true; point.through = limen::physics::through( from, to ); }
				}
				held.passes = body.portalPasses;
			}
			path.emplace_back( point );
			std::erase_if( path, [&]( const Point& at ) { return held.age - at.age > s.sprite.trail.seconds; } );
			const auto streak = [&]( const pod::Vector3f& a, const pod::Vector3f& b, float age ) {
				Shown step;
				step.streak = true;
				step.sprite.image = s.sprite.trail.image;
				step.sprite.at = a; step.to = b;
				step.sprite.size = s.sprite.trail.width;
				step.sprite.color = s.sprite.color;
				step.sprite.color.w *= 1.0f - ( held.age - age ) / s.sprite.trail.seconds;
				step.sprite.blend = s.sprite.blend;
				step.sprite.seconds = 0.0f;
				placed.emplace_back( step );
			};
			for ( size_t i = 1; i < path.size(); ++i ) {
				if ( !path[i].passed ) { streak( path[i - 1].at, path[i].at, path[i].age ); continue; }
				// into the one (where it came out brought back) and out of the other (where it went in carried through)
				const auto& t = path[i].through;
				const auto back = limen::transform::inverse( t );
				streak( path[i - 1].at, limen::transform::apply( back, path[i].at ), path[i].age );
				streak( limen::transform::apply( t, path[i - 1].at ), path[i].at, path[i].age );
			}
		}
		if ( s.sprite.glow ) {
			const pod::Vector3f to = s.sprite.at - eye.position;
			const float distance = limen::vector::norm( to );
			bool seen = true;
			if ( distance > GLOW_NEAR ) {
				pod::Ray ray; ray.origin = eye.position; ray.direction = to / distance;
				const auto query = limen::physics::rayCast( ray, limen::physics::getWorld(), eyeBody, distance - GLOW_NEAR );
				seen = !( query.hit && query.contact.penetration < distance - GLOW_NEAR );
			}
			held.seen = std::clamp( held.seen + ( seen ? dt : -dt ) * GLOW_FADE, 0.0f, 1.0f );
			if ( held.seen <= 0.0f ) { ++it; continue; }
			s.sprite.color.w *= held.seen;
			s.sprite.depth = false;
		}
		placed.emplace_back( s );
		++it;
	}
	}
	for ( auto& s : ::shown ) { s.drawn = true; if ( s.sprite.follow ) s.sprite.follow( s.sprite.at ); }
	for ( const auto* list : { &::shown, &placed } ) for ( const auto& s : *list ) {
		const auto* picture = ::pictureOf( s.sprite.image );
		if ( !picture ) continue;
		const bool kept = s.sprite.seconds <= 0.0f;
		const float t = kept ? 0.0f : s.age / s.sprite.seconds;
		const size_t frame = kept ? ( s.sprite.fps > 0.0f ? (size_t) ( s.age * s.sprite.fps ) % picture->frames.size() : 0 ) : std::min( picture->frames.size() - 1, (size_t) ( t * picture->frames.size() ) );
		limen::renderer::WorldSprite sprite;
		sprite.texture = picture->frames[frame];
		sprite.color = s.sprite.color;
		sprite.color.w *= t > 0.75f ? ( 1.0f - t ) / 0.25f : 1.0f; // (its last quarter fades)
		sprite.blend = (limen::renderer::WorldSprite::Blend) s.sprite.blend;
		sprite.depth = s.sprite.depth;
		sprite.view = s.sprite.view;
		if ( s.streak ) {
			// along it, as wide as it is, its face to the eye (each eye's: the renderer's)
			const pod::Vector3f along = s.to - s.sprite.at;
			const float length = limen::vector::norm( along );
			if ( length < 1.0e-6f ) continue;
			const float x = s.sprite.size * 0.5f, y = length * 0.5f;
			sprite.facing = limen::renderer::WorldSprite::AXIS;
			sprite.at = ( s.sprite.at + s.to ) * 0.5f;
			sprite.axis = along / length;
			sprite.corners[0] = { -x, -y, 0 }; sprite.corners[1] = { -x, y, 0 }; sprite.corners[2] = { x, y, 0 }; sprite.corners[3] = { x, -y, 0 };
			sprites.emplace_back( sprite );
			continue;
		}
		float across = s.sprite.size > 0.0f ? s.sprite.size : picture->width * s.sprite.texel;
		if ( s.sprite.grow > 0.0f && !kept ) across += ( s.sprite.grow - across ) * t; // (a ring as it spreads)
		const float half = across * 0.5f;
		// its corners about its middle, along its right and up, turned by its roll
		pod::Vector3f right = { 1, 0, 0 }, up = { 0, 1, 0 };
		if ( s.sprite.roll != 0.0f ) {
			const float c = std::cos( s.sprite.roll ), r = std::sin( s.sprite.roll );
			const pod::Vector3f turned = right * c + up * r;
			up = up * c - right * r;
			right = turned;
		}
		right = right * ( half * picture->aspect ); up = up * half;
		const pod::Vector3f corners[4] = { right * -1.0f - up, up - right, right + up, right - up };
		sprite.at = s.sprite.at;
		if ( limen::vector::dot( s.sprite.normal, s.sprite.normal ) > 0.0f ) {
			// on its surface: any axis across its normal, a little off it
			const pod::Vector3f n = limen::vector::normalize( s.sprite.normal );
			const pod::Vector3f helper = std::abs( n.y ) < 0.9f ? pod::Vector3f{ 0, 1, 0 } : pod::Vector3f{ 1, 0, 0 };
			const pod::Vector3f x = limen::vector::normalize( limen::vector::cross( helper, n ) ), y = limen::vector::cross( n, x );
			const pod::Vector3f at = s.sprite.at + n * 0.004f;
			for ( int k = 0; k < 4; ++k ) sprite.corners[k] = at + x * corners[k].x + y * corners[k].y;
		} else {
			// to the eye (each eye's: the renderer's)
			sprite.facing = limen::renderer::WorldSprite::EYE;
			for ( int k = 0; k < 4; ++k ) sprite.corners[k] = corners[k];
		}
		sprites.emplace_back( sprite );
	}
	// strips: a quad a step, along each, its picture's texels along it by length; one whose entity is gone, gone
	for ( auto it = ::strips.begin(); it != ::strips.end(); ) {
		if ( !limen::Entity::find( it->first ) ) { it = ::strips.erase( it ); continue; }
		const auto& strip = it->second;
		const auto* picture = ::pictureOf( strip.image );
		++it;
		if ( !picture || picture->frames.empty() ) continue;
		const float tall = picture->aspect > 0.0f ? picture->width / picture->aspect : picture->width;
		const float perMetre = strip.texel > 0.0f && tall > 0.0f ? 1.0f / ( strip.texel * tall ) : 0.0f;
		float v = 0.0f;
		for ( size_t i = 0; i + 1 < strip.points.size(); ++i ) {
			const pod::Vector3f from = strip.points[i], to = strip.points[i + 1], along = to - from;
			const float length = limen::vector::norm( along );
			if ( length < 1.0e-6f ) continue;
			limen::renderer::WorldSprite sprite;
			sprite.texture = picture->frames.front();
			const auto colorAt = [&]( size_t k ) { return k < strip.colors.size() ? strip.colors[k] : pod::Vector4f{ 1, 1, 1, 1 }; };
			sprite.color = ( colorAt( i ) + colorAt( i + 1 ) ) * 0.5f;
			sprite.blend = limen::renderer::WorldSprite::ALPHA;
			sprite.facing = limen::renderer::WorldSprite::AXIS;
			sprite.at = ( from + to ) * 0.5f;
			sprite.axis = along / length;
			const float x = strip.width * 0.5f, y = length * 0.5f;
			sprite.corners[0] = { -x, -y, 0 }; sprite.corners[1] = { -x, y, 0 }; sprite.corners[2] = { x, y, 0 }; sprite.corners[3] = { x, -y, 0 };
			const float next = perMetre > 0.0f ? v + length * perMetre : 1.0f;
			sprite.uv = { 0.0f, perMetre > 0.0f ? v : 0.0f, 1.0f, next };
			v = perMetre > 0.0f ? next : 0.0f;
			sprites.emplace_back( sprite );
		}
	}
	limen::particles::sprites( sprites ); // (the CPU's particles)
	limen::portal::frames( sprites ); // (the portals' frames)
	LIMEN_PROFILE_ZONE( "effects: to the renderer" );
	limen::renderer::worldSprites( limen::renderer::WorldSprites{ sprites, view, projection } );
}
