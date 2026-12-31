#include <limen/engine/sound/sound.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/object/object.h>
#include <limen/utils/memory/unordered_map.h>
#include <limen/utils/math/random.h>
#include <limen/utils/string/ext.h>
#include <limen/engine/property/property.h>
#include <limen/utils/audio/audio.h>
#include <limen/utils/audio/emitter.h>
#include <limen/engine/asset/asset.h>
#include <limen/engine/scene/scene.h>
#include <limen/utils/math/transform.h>
#include "../audio/emitter/behavior.h"

#include <algorithm>
#include <cstdlib>
#include <mutex>

namespace {
	limen::sound::Heard heard = nullptr; // (limen::sound::listener)
	struct Resolvers { std::mutex mutex; limen::stl::unordered_map<limen::stl::string, limen::sound::Resolver> map; };
	Resolvers& resolvers() { static auto* registry = new Resolvers; return *registry; }
	// the listener's own entity: the player in control, whose sounds are heard as its own, before its ears (Source's: the view entity's, snd_dma.cpp's
	// SND_Spatialize), not from its middle under them, left and right of them as it turns
	bool listening( const limen::Entity& entity ) { return !limen::scene::scenes.empty() && &limen::scene::current().getController() == &entity; }
	float pick( const pod::Vector2f& range ) { return range.x == range.y ? range.x : limen::random::sound.between( range.x, range.y ); }
}

void limen::sound::resolver( const limen::stl::string& scheme, Resolver resolver ) {
	auto& registry = ::resolvers();
	std::lock_guard<std::mutex> lock( registry.mutex );
	if ( resolver ) registry.map[limen::string::lowercase( scheme )] = resolver;
	else registry.map.erase( limen::string::lowercase( scheme ) );
}
bool limen::sound::resolve( const limen::stl::string& ref, limen::Entity* at, Resolved& out ) {
	out = {};
	if ( ref.empty() ) return false;
	// `scheme:what`, not a file's `scheme://`
	const auto colon = ref.find( ':' );
	if ( colon == limen::stl::string::npos || ref.compare( colon, 3, "://" ) == 0 ) {
		out.name = ref;
		out.waves.emplace_back( ref );
		return true;
	}
	Resolver resolver = nullptr;
	{
		auto& registry = ::resolvers();
		std::lock_guard<std::mutex> lock( registry.mutex );
		auto it = registry.map.find( limen::string::lowercase( ref.substr( 0, colon ) ) );
		if ( it != registry.map.end() ) resolver = it->second;
	}
	auto rest = ref.substr( colon + 1 );
	while ( !rest.empty() && rest.front() == ' ' ) rest.erase( rest.begin() );
	return resolver && resolver( rest, at, out ) && !out.waves.empty();
}
limen::stl::string limen::sound::play( limen::Entity& entity, const Resolved& resolved, const Play& how ) {
	if ( resolved.waves.empty() ) return "";
	const auto& wave = resolved.waves[limen::random::sound.below( resolved.waves.size() )];
	limen::AudioEmitterBehavior::Emit emit;
	emit.filename = entity.resolveURI( wave );
	emit.volume.mix = !how.mix.empty() ? how.mix : !resolved.mix.empty() ? resolved.mix : "sfx";
	emit.gain = ::pick( resolved.volume ) * how.volume;
	const float pitch = ::pick( resolved.pitch ) * how.pitch;
	if ( pitch != 1.0f ) emit.pitch = pitch;
	if ( !limen::property::isUnset( how.radius ) ) emit.maxDistance = how.radius;
	else if ( !limen::property::isUnset( resolved.radius ) ) emit.maxDistance = resolved.radius;
	if ( !limen::property::isUnset( how.reference ) ) emit.referenceDistance = how.reference;
	else if ( !limen::property::isUnset( resolved.reference ) ) emit.referenceDistance = resolved.reference;
	emit.channel = resolved.channel;
	if ( how.fileLoops ) emit.wantsLoop = 1; else emit.loop = how.loop;
	emit.spatial = how.spatial && !resolved.everywhere && !::listening( entity );
	emit.unique = how.unique;
	// (on its emitter: one that no AudioEmitterBehavior hears, as a model's clips' sounds and a script's on any entity, plays on it all the same)
	if ( entity.callHook( "sound:Emit.%UID%", emit ).empty() ) limen::AudioEmitterBehavior::emit( entity.as<limen::Object>(), emit );
	// (heard where it is: what listens there)
	if ( ::heard && emit.spatial && entity.hasComponent<pod::Transform<>>() ) ::heard( limen::transform::flatten( entity.getComponent<pod::Transform<>>() ).position, limen::sound::Wave{ emit.filename, emit.gain, pitch } );
	return emit.filename;
}
limen::stl::string limen::sound::play( limen::Entity& entity, const limen::stl::string& ref, const Play& how ) {
	Resolved resolved;
	if ( !resolve( ref, &entity, resolved ) ) return "";
	return play( entity, resolved, how );
}
void limen::sound::stop( limen::Entity& entity, const limen::stl::string& filename ) {
	if ( filename.empty() ) return;
	limen::AudioEmitterBehavior::Stop payload;
	payload.filename = filename;
	// (on its emitter: one that no AudioEmitterBehavior hears stops all the same, as it played)
	if ( entity.callHook( "sound:Stop.%UID%", payload ).empty() ) limen::AudioEmitterBehavior::stop( entity.as<limen::Object>(), filename );
}
void limen::sound::adjust( limen::Entity& entity, const limen::stl::string& filename, float volume, float pitch ) {
	if ( filename.empty() || !entity.hasComponent<limen::AudioEmitter>() ) return;
	auto& pools = entity.getComponent<limen::AudioEmitter>().get();
	auto found = pools.find( filename );
	if ( found == pools.end() ) return;
	for ( auto& source : found->second ) { limen::audio::level( source, source.level.mix.empty() ? "sfx" : source.level.mix, std::max( 0.0f, volume ) ); limen::audio::pitch( source, std::max( 0.01f, pitch ) ); }
}
limen::stl::string limen::sound::surfaceOf( int32_t materialID ) {
	auto& resources = limen::graph::ofCurrentScene<limen::graph::Resources>();
	if ( materialID < 0 || (size_t) materialID >= resources.materials.keys.size() ) return "default";
	const auto& surfaces = limen::graph::ofCurrentScene<limen::sound::Surfaces>().byMaterial;
	auto found = surfaces.find( resources.materials.keys[materialID] );
	return found == surfaces.end() ? limen::stl::string( "default" ) : found->second;
}
namespace {
	// the scene's sounds played at a place: their emitter is moved by nothing, each source stays where it was played
	struct Points { limen::AudioEmitter emitter; };
}
void limen::sound::listener( Heard heard ) { ::heard = heard; }
void limen::sound::remix( const limen::stl::string& mix ) {
	const auto level = [&]( limen::AudioEmitter& emitter ) {
		for ( auto& [ key, sources ] : emitter.get() ) for ( auto& source : sources ) if ( source.level.mix == mix ) limen::audio::level( source, mix, source.level.share );
	};
	for ( auto* scene : limen::scene::scenes ) {
		if ( !scene ) continue;
		if ( scene->hasComponent<::Points>() ) level( scene->getComponent<::Points>().emitter );
		scene->process( [&]( limen::Entity* entity ) { if ( entity->hasComponent<limen::AudioEmitter>() ) level( entity->getComponent<limen::AudioEmitter>() ); } );
	}
}
limen::stl::string limen::sound::playAt( const pod::Vector3f& at, const Wave& wave, float radius ) {
	if ( wave.filename.empty() || limen::scene::scenes.empty() ) return "";
	limen::stl::string filename = wave.filename;
	if ( !limen::asset::has( filename ) ) {
		auto payload = limen::asset::resolveToPayload( filename, "" );
		payload.type = limen::asset::Type::AUDIO;
		payload.audio.streamed = 0;
		filename = limen::asset::load( payload );
		if ( filename.empty() ) return "";
	}
	auto& points = limen::scene::current().getComponent<::Points>();
	auto& source = points.emitter.emit( filename, &limen::asset::get<limen::audio::Clip>( filename ), false );
	limen::audio::spatial( source, true );
	limen::audio::loop( source, false );
	limen::audio::position( source, at );
	limen::audio::pitch( source, wave.pitch );
	limen::audio::level( source, wave.mix.empty() ? "sfx" : wave.mix, wave.volume );
	if ( !limen::property::isUnset( radius ) ) limen::audio::maxDistance( source, radius );
	limen::audio::play( source );
	if ( ::heard ) ::heard( at, limen::sound::Wave{ filename, wave.volume, wave.pitch } );
	return filename;
}
limen::stl::string limen::sound::playAt( const pod::Vector3f& at, const limen::stl::string& ref, const Play& how, limen::Entity* from, limen::Entity* also ) {
	Resolved resolved;
	if ( !resolve( ref, from, resolved ) && ( !also || !resolve( ref, also, resolved ) ) ) return "";
	Wave wave;
	wave.filename = resolved.waves[limen::random::sound.below( resolved.waves.size() )];
	wave.volume = ::pick( resolved.volume ) * how.volume;
	wave.pitch = ::pick( resolved.pitch ) * how.pitch;
	wave.mix = !how.mix.empty() ? how.mix : resolved.mix;
	return playAt( at, wave, !limen::property::isUnset( how.radius ) ? how.radius : resolved.radius );
}
const limen::property::Table& limen::sound::Wave::properties() {
	using Self = limen::sound::Wave;
	static const auto table = limen::property::table<Self>( "wave", {
		LIMEN_PROPERTY( filename, "filename", "its file; \"\" none" ),
		LIMEN_PROPERTY( volume, "volume", "how loud" ),
		LIMEN_PROPERTY( pitch, "pitch", "its pitch" ),
	} );
	return table;
}
limen::sound::Wave limen::sound::waveOf( int32_t materialID, const limen::stl::string& event ) {
	auto& sounds = limen::graph::ofCurrentScene<limen::sound::Surfaces>().sounds;
	// the engine's own surface sounds, for surfaces no graph sets: read once
	static std::mutex mutex;
	static limen::sound::SurfaceSounds own;
	static bool read = false;
	static limen::stl::unordered_map<limen::stl::string, size_t> last;
	std::lock_guard<std::mutex> lock( mutex );
	if ( !read ) {
		read = true;
		ext::json::Value file;
		if ( limen::io::exists( "snd://surfaces.json" ) && ext::json::read( "snd://surfaces.json", file ) ) limen::property::codecOf<limen::sound::SurfaceSounds>().read( &own, file );
	}
	const auto surface = limen::sound::surfaceOf( materialID );
	const limen::sound::SurfaceSound* sound = NULL;
	for ( const auto* from : { &sounds, &own } ) {
		for ( const auto& name : { surface, limen::stl::string( "default" ) } ) {
			if ( sound ) continue;
			const auto events = from->find( name );
			if ( events == from->end() ) continue;
			const auto candidate = events->second.find( event );
			if ( candidate != events->second.end() && !candidate->second.waves.empty() ) sound = &candidate->second;
		}
	}
	limen::sound::Wave chosen;
	if ( !sound ) return chosen;
	const auto& waves = sound->waves;
	const size_t count = waves.size();
	const auto at = surface + "/" + event;
	size_t index = limen::random::sound.below( count );
	if ( count > 1 && last.count( at ) && index == last[at] ) index = ( index + 1 ) % count;
	last[at] = index;
	chosen.filename = waves[index];
	const auto between = []( const pod::Vector2f& range ) { return limen::random::sound.between( range.x, range.y ); };
	chosen.volume = between( sound->volume );
	chosen.pitch = between( sound->pitch );
	return chosen;
}
