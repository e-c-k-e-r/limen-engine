#include <uf/engine/sound/sound.h>
#include <uf/engine/object/object.h>
#include <uf/utils/memory/unordered_map.h>
#include <uf/utils/string/ext.h>
#include <uf/engine/property/property.h>
#include <uf/utils/audio/audio.h>
#include "../ext/audio/emitter/behavior.h"

#include <algorithm>
#include <cstdlib>
#include <mutex>

namespace {
	struct Resolvers { std::mutex mutex; uf::stl::unordered_map<uf::stl::string, uf::sound::Resolver> map; };
	Resolvers& resolvers() { static auto* registry = new Resolvers; return *registry; }
	float pick( const pod::Vector2f& range ) { return range.x == range.y ? range.x : range.x + ( range.y - range.x ) * ( (float) std::rand() / (float) RAND_MAX ); }
}

void uf::sound::resolver( const uf::stl::string& scheme, Resolver resolver ) {
	auto& registry = ::resolvers();
	std::lock_guard<std::mutex> lock( registry.mutex );
	registry.map[uf::string::lowercase( scheme )] = resolver;
}
bool uf::sound::resolve( const uf::stl::string& ref, uf::Entity* at, Resolved& out ) {
	out = {};
	if ( ref.empty() ) return false;
	// `scheme:what`, not a file's `scheme://`
	const auto colon = ref.find( ':' );
	if ( colon == uf::stl::string::npos || ref.compare( colon, 3, "://" ) == 0 ) {
		out.name = ref;
		out.waves.emplace_back( ref );
		return true;
	}
	Resolver resolver = nullptr;
	{
		auto& registry = ::resolvers();
		std::lock_guard<std::mutex> lock( registry.mutex );
		auto it = registry.map.find( uf::string::lowercase( ref.substr( 0, colon ) ) );
		if ( it != registry.map.end() ) resolver = it->second;
	}
	auto rest = ref.substr( colon + 1 );
	while ( !rest.empty() && rest.front() == ' ' ) rest.erase( rest.begin() );
	return resolver && resolver( rest, at, out ) && !out.waves.empty();
}
uf::stl::string uf::sound::play( uf::Entity& entity, const Resolved& resolved, const Play& how ) {
	if ( resolved.waves.empty() ) return "";
	const auto& wave = resolved.waves[resolved.waves.size() == 1 ? 0 : (size_t) std::rand() % resolved.waves.size()];
	ext::AudioEmitterBehavior::Emit emit;
	emit.filename = entity.resolveURI( wave );
	emit.volume.mix = "sfx";
	emit.gain = ::pick( resolved.volume ) * how.volume;
	const float pitch = ::pick( resolved.pitch ) * how.pitch;
	if ( pitch != 1.0f ) emit.pitch = pitch;
	if ( !uf::property::isUnset( how.radius ) ) emit.maxDistance = how.radius;
	else if ( !uf::property::isUnset( resolved.radius ) ) emit.maxDistance = resolved.radius;
	if ( how.fileLoops ) emit.wantsLoop = 1; else emit.loop = how.loop;
	emit.spatial = how.spatial;
	emit.unique = how.unique;
	entity.callHook( "sound:Emit.%UID%", emit );
	return emit.filename;
}
uf::stl::string uf::sound::play( uf::Entity& entity, const uf::stl::string& ref, const Play& how ) {
	Resolved resolved;
	if ( !resolve( ref, &entity, resolved ) ) return "";
	return play( entity, resolved, how );
}
void uf::sound::stop( uf::Entity& entity, const uf::stl::string& filename ) {
	if ( filename.empty() ) return;
	ext::json::Value payload;
	payload["filename"] = filename;
	entity.callHook( "sound:Stop.%UID%", payload );
}
void uf::sound::adjust( uf::Entity& entity, const uf::stl::string& filename, float volume, float pitch ) {
	if ( filename.empty() || !entity.hasComponent<uf::AudioEmitter>() ) return;
	auto& pools = entity.getComponent<uf::AudioEmitter>().get();
	auto found = pools.find( filename );
	if ( found == pools.end() ) return;
#if UF_AUDIO_MAPPED_VOLUMES
	const float mix = uf::audio::volumes.count( "sfx" ) > 0 ? uf::audio::volumes.at( "sfx" ) : 1.0f;
#else
	const float mix = uf::audio::volumes::sfx;
#endif
	for ( auto& source : found->second ) { uf::audio::gain( source, mix * std::max( 0.0f, volume ) ); uf::audio::pitch( source, std::max( 0.01f, pitch ) ); }
}
