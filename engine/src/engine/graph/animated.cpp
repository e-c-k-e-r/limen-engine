// animated textures: frames and scroll picked on the CPU each tick, written into the registry's textures the renderers read
#include <limen/engine/graph/animated.h>
#include <limen/engine/graph/residency.h>
#include <limen/utils/init/init.h>

#include <cmath>
#include <cstring>

const limen::property::Table& limen::graph::TextureAnimation::properties() {
	using Self = limen::graph::TextureAnimation;
	static const auto table = limen::property::table<Self>( "texture animation", {
		LIMEN_PROPERTY( texture, "texture", "the texture's key" ),
		LIMEN_PROPERTY( frames, "frames", "image keys in order, the first the texture's own" ),
		LIMEN_PROPERTY( seconds, "seconds", "a frame's" ).min( 0 ),
		LIMEN_PROPERTY( mode, "mode", "how it plays" ).named( { { "loop", Self::LOOP }, { "bounce", Self::BOUNCE }, { "once", Self::ONCE } } ),
		LIMEN_PROPERTY( reverse, "reverse", "last frame first" ),
		LIMEN_PROPERTY( scroll, "scroll", "uv a second" ),
		LIMEN_PROPERTY( frame, "frame", "the frame it shows until told another; -1: it plays" ),
	} );
	return table;
}
const limen::property::Table& limen::graph::TextureAnimations::properties() {
	using Self = limen::graph::TextureAnimations;
	static const auto table = limen::property::table<Self>( "texture animations", {
		LIMEN_PROPERTY( list, "textures.animated", "textures whose image changes as they play" ),
	} );
	return table;
}
const limen::property::Table& limen::graph::ImageFeeds::properties() {
	using Self = limen::graph::ImageFeeds;
	static const auto table = limen::property::table<Self>( "image feeds", {
		LIMEN_PROPERTY( shows, "images.feeds", "images that show what a feed draws: an image's key, the feed's texture key (a camera's, limen::FeedBehavior)" ),
	} );
	return table;
}
namespace {
	// paths only: read from the graph's layers as it is built and enters
	static limen::init::Registration animationProperties( []{ limen::property::bind( { &limen::graph::TextureAnimations::properties(), []( limen::Entity& ) -> void* { return nullptr; } } ); } );
	static limen::init::Registration feedProperties( []{ limen::property::bind( { &limen::graph::ImageFeeds::properties(), []( limen::Entity& ) -> void* { return nullptr; } } ); } );
}

size_t limen::graph::frameAt( const TextureAnimation& animation, double time ) {
	const size_t count = animation.frames.size();
	if ( count < 2 || !( animation.seconds > 0.0f ) || !( time > 0.0 ) ) return animation.reverse && count ? count - 1 : 0;
	const uint64_t step = (uint64_t) ( time / animation.seconds );
	size_t frame = 0;
	switch ( animation.mode ) {
		case TextureAnimation::BOUNCE: { const uint64_t at = step % ( 2 * count - 2 ); frame = (size_t) ( at < count ? at : 2 * count - 2 - at ); } break;
		case TextureAnimation::ONCE: frame = (size_t) std::min<uint64_t>( step, count - 1 ); break;
		default: frame = (size_t) ( step % count ); break;
	}
	return animation.reverse ? count - 1 - frame : frame;
}
void limen::graph::addAnimations( TextureAnimations& to, const TextureAnimations& from ) {
	for ( const auto& animation : from.list ) {
		if ( animation.texture.empty() || animation.frames.empty() || to.played.count( animation.texture ) ) continue; // (another instance of its model's: playing)
		auto& played = to.played[animation.texture];
		played.animation = animation;
		played.held = animation.frame;
		to.images = SIZE_MAX;
	}
}
const limen::graph::TextureAnimation* limen::graph::animationOf( const TextureAnimations& animations, const limen::stl::string& texture ) {
	auto found = animations.played.find( texture );
	return found != animations.played.end() ? &found->second.animation : NULL;
}
bool limen::graph::animateTextures( TextureAnimations& animations, limen::graph::Resources& resources, double time ) {
	if ( animations.played.empty() ) return false;
	// the frames' slots among the flat images, found again as images come and go (a hole keeps its slot)
	if ( animations.images != resources.images.keys.size() ) {
		animations.images = resources.images.keys.size();
		const auto slots = limen::graph::textureSlots( resources );
		limen::stl::unordered_map<limen::stl::string, int32_t> slotOf;
		for ( size_t i = 0; i < slots.flat.size(); ++i ) slotOf[slots.flat[i]] = (int32_t) i;
		for ( auto& [ key, played ] : animations.played ) {
			played.slots.clear();
			for ( const auto& frame : played.animation.frames ) {
				auto found = slotOf.find( frame );
				played.slots.emplace_back( found != slotOf.end() ? found->second : -1 );
			}
		}
	}
	bool changed = false;
	for ( auto it = animations.played.begin(); it != animations.played.end(); ) {
		auto& played = it->second;
		auto texture = resources.textures.map.find( it->first );
		if ( texture == resources.textures.map.end() ) { it = animations.played.erase( it ); continue; } // given back
		if ( !played.ready ) { played.own = texture->second; played.ready = true; }
		pod::Texture value = played.own;
		const size_t frame = played.held >= 0 ? std::min<size_t>( (size_t) played.held, played.animation.frames.empty() ? 0 : played.animation.frames.size() - 1 ) : limen::graph::frameAt( played.animation, time );
		if ( frame < played.slots.size() && played.slots[frame] >= 0 ) value.index = played.slots[frame];
		const auto& scroll = played.animation.scroll;
		if ( scroll.x != 0.0f || scroll.y != 0.0f ) {
			const float u = (float) std::fmod( scroll.x * time, 1.0 ), v = (float) std::fmod( scroll.y * time, 1.0 );
			value.lerp = played.own.lerp + pod::Vector4f{ u, v, u, v };
		}
		if ( std::memcmp( &value, &texture->second, sizeof( pod::Texture ) ) != 0 ) {
			texture->second = value;
			changed = true;
		}
		++it;
	}
	return changed;
}
void limen::graph::sendTextures( limen::graph::Drawn& drawn, limen::graph::Resources& resources ) {
	static thread_local limen::stl::vector<pod::Texture> textures;
	textures.clear();
	for ( auto& key : resources.textures.keys ) textures.emplace_back( resources.textures.map[key] );
	limen::renderer::setTextures( drawn.scene, textures );
}
void limen::graph::holdFrame( TextureAnimations& animations, const limen::stl::string& texture, int32_t frame ) {
	auto found = animations.played.find( texture );
	if ( found != animations.played.end() ) found->second.held = frame;
}
size_t limen::graph::framesOf( const TextureAnimations& animations, const limen::stl::string& texture ) {
	auto found = animations.played.find( texture );
	return found != animations.played.end() ? found->second.animation.frames.size() : 0;
}
