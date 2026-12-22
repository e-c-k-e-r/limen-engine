#include <uf/engine/sound/sound.h>
#include <uf/engine/graph/graph.h>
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
	ext::AudioEmitterBehavior::Stop payload;
	payload.filename = filename;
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
uf::stl::string uf::sound::surfaceOf( int32_t materialID ) {
	auto& resources = uf::graph::ofCurrentScene<uf::graph::Resources>();
	if ( materialID < 0 || (size_t) materialID >= resources.materials.keys.size() ) return "default";
	const auto& surfaces = uf::graph::ofCurrentScene<uf::sound::Surfaces>().byMaterial;
	auto found = surfaces.find( resources.materials.keys[materialID] );
	return found == surfaces.end() ? uf::stl::string( "default" ) : found->second;
}
const uf::property::Table& uf::sound::Wave::properties() {
	using Self = uf::sound::Wave;
	static const auto table = uf::property::table<Self>( "wave", {
		UF_PROPERTY( filename, "filename", "its file; \"\" none" ),
		UF_PROPERTY( volume, "volume", "how loud" ),
		UF_PROPERTY( pitch, "pitch", "its pitch" ),
	} );
	return table;
}
uf::sound::Wave uf::sound::waveOf( int32_t materialID, const uf::stl::string& event ) {
	auto& sounds = uf::graph::ofCurrentScene<uf::sound::Surfaces>().sounds;
	// the engine's own surface sounds, for surfaces no graph sets: read once
	static std::mutex mutex;
	static uf::sound::SurfaceSounds own;
	static bool read = false;
	static uf::stl::unordered_map<uf::stl::string, size_t> last;
	std::lock_guard<std::mutex> lock( mutex );
	if ( !read ) {
		read = true;
		uf::Serializer file;
		if ( uf::io::exists( "snd://surfaces.json" ) && file.readFromFile( "snd://surfaces.json" ) ) uf::property::codecOf<uf::sound::SurfaceSounds>().read( &own, file );
	}
	const auto surface = uf::sound::surfaceOf( materialID );
	const uf::sound::SurfaceSound* sound = NULL;
	for ( const auto* from : { &sounds, &own } ) {
		for ( const auto& name : { surface, uf::stl::string( "default" ) } ) {
			if ( sound ) continue;
			const auto events = from->find( name );
			if ( events == from->end() ) continue;
			const auto candidate = events->second.find( event );
			if ( candidate != events->second.end() && !candidate->second.waves.empty() ) sound = &candidate->second;
		}
	}
	uf::sound::Wave chosen;
	if ( !sound ) return chosen;
	const auto& waves = sound->waves;
	const size_t count = waves.size();
	const auto at = surface + "/" + event;
	size_t index = (size_t) std::rand() % count;
	if ( count > 1 && last.count( at ) && index == last[at] ) index = ( index + 1 ) % count;
	last[at] = index;
	chosen.filename = waves[index];
	const auto between = []( const pod::Vector2f& range ) { return range.x + ( range.y - range.x ) * ( (float) std::rand() / (float) RAND_MAX ); };
	chosen.volume = between( sound->volume );
	chosen.pitch = between( sound->pitch );
	return chosen;
}
