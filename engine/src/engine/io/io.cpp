#include <uf/engine/io/io.h>
#include <uf/engine/object/object.h>
#include <uf/engine/object/behavior.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/property/entity.h>
#include <uf/engine/description/description.h>
#include <uf/engine/record/record.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/utils/string/ext.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/camera/camera.h>
#include <uf/utils/time/time.h>
#include <uf/utils/io/fmt.h>
#include <uf/utils/singletons/pre_main.h>

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstdlib>
#include <cstring>

namespace {
	using Kind = uf::io::Kind;
	using Lock = std::lock_guard<std::recursive_mutex>;

	uf::stl::string lower( const uf::stl::string& s ) { return uf::string::lowercase( s ); }
	// the same, case aside
	bool alike( const uf::stl::string& a, const char* b ) {
		const size_t n = std::strlen( b );
		if ( a.size() != n ) return false;
		for ( size_t i = 0; i < n; ++i ) if ( std::tolower( (unsigned char) a[i] ) != std::tolower( (unsigned char) b[i] ) ) return false;
		return true;
	}
	bool alike( const uf::stl::string& a, const uf::stl::string& b ) { return a.size() == b.size() && alike( a, b.c_str() ); }
	// a name as a target says it (both lowercased): a trailing `*` is any rest
	bool matches( const uf::stl::string& pattern, const uf::stl::string& name ) {
		if ( !pattern.empty() && pattern.back() == '*' ) return name.size() + 1 >= pattern.size() && name.compare( 0, pattern.size() - 1, pattern, 0, pattern.size() - 1 ) == 0;
		return pattern == name;
	}
	// a number in a string, as Source reads one (what is not one is 0)
	double numberIn( const uf::stl::string& s, bool* ok = nullptr ) {
		const char* begin = s.c_str();
		char* end = nullptr;
		const double v = std::strtod( begin, &end );
		if ( ok ) *ok = end != begin;
		return end == begin ? 0.0 : v;
	}
	// a scalar as text: a string as it is, a number as it reads
	uf::stl::string textOf( const ext::json::Value& v ) {
		if ( v.is_string() ) return v.get<uf::stl::string>();
		if ( v.is_boolean() ) return v.get<bool>() ? "1" : "0";
		if ( v.is_number_integer() ) return FMT_FORMAT( "{}", v.get<int64_t>() );
		if ( v.is_number() ) return FMT_FORMAT( "{}", v.get<double>() );
		return "";
	}
	const ext::json::Value* member( const ext::json::Value& at, const char* key ) { return at.is_object() && at.contains( key ) ? &at[key] : nullptr; }

	void add( uf::stl::vector<size_t>& list, size_t uid ) { if ( std::find( list.begin(), list.end(), uid ) == list.end() ) list.emplace_back( uid ); }
	void take( uf::stl::unordered_map<uf::stl::string, uf::stl::vector<size_t>>& map, const uf::stl::string& key, size_t uid ) {
		auto it = map.find( key );
		if ( it == map.end() ) return;
		it->second.erase( std::remove( it->second.begin(), it->second.end(), uid ), it->second.end() );
		if ( it->second.empty() ) map.erase( it );
	}

	// the scenes'
	struct States { std::mutex mutex; uf::stl::unordered_map<size_t, uf::io::State*> map; uf::stl::vector<uf::io::State*> retired; }; // (a scene's let go of is freed at the next tick: a handler may have unloaded it during its own)
	States& states() { static auto* kept = new States; return *kept; }
	constexpr size_t NO_SCENE = (size_t) -1;
	size_t sceneOf( uf::Entity& entity ) {
		uf::Entity* at = &entity;
		while ( at->hasParent() ) at = &at->getParent();
		for ( auto* scene : uf::scene::scenes ) if ( scene == at ) return scene->getUid();
		return uf::scene::scenes.empty() ? NO_SCENE : uf::scene::getCurrentScene().getUid();
	}

	uf::stl::string fullId( const uf::io::Links& links ) { return links.scope ? uf::description::join( uf::io::scopeText( links.scope ), links.key.text() ) : uf::stl::string(); }
	// what an ID's key is in (a file, an instance's ID), and its key
	uf::stl::string fileOf( const uf::stl::string& id ) { return uf::description::split( id ).first; }
	// an ID as the scene's map has it: what it is in and its key (false: nothing has its scope)
	bool knownOf( const uf::stl::string& id, uint32_t& scope, uf::description::Id& key ) {
		const auto [ file, said ] = uf::description::split( id );
		scope = uf::io::scopeFound( file );
		key = uf::description::Id::of( said );
		return scope != 0 && ( said.empty() || key.said() );
	}
	// what has an ID in the scene (0: nothing here); under its lock
	uf::stl::vector<uf::io::State::Known>& sortedOf( uf::io::State& state ) {
		if ( !state.sorted ) { std::stable_sort( state.known.begin(), state.known.end() ); state.sorted = true; }
		return state.known;
	}
	size_t knownUid( uf::io::State& state, uint32_t scope, const uf::description::Id& key ) {
		const uf::io::State::Known look{ scope, key.kind, key.value, 0 };
		auto& known = ::sortedOf( state );
		for ( auto it = std::lower_bound( known.begin(), known.end(), look ); it != known.end() && !( look < *it ); ++it ) if ( it->uid ) return it->uid;
		return 0;
	}
	size_t knownUid( uf::io::State& state, const uf::stl::string& id ) {
		uint32_t scope = 0; uf::description::Id key;
		return id.empty() || !::knownOf( id, scope, key ) ? 0 : ::knownUid( state, scope, key );
	}
	// what has a key in any scope (the first)
	size_t anyUid( uf::io::State& state, const uf::description::Id& key ) {
		if ( !key.said() ) return 0;
		for ( const auto& k : state.known ) if ( k.uid && k.kind == key.kind && k.value == key.value ) return k.uid;
		return 0;
	}

	// what a link's target is in the incoming index: an ID whole, a name or a class lowercased (a special: none, but !self)
	uf::stl::string indexKeyOf( const uf::io::Links& links, const uf::stl::string& target ) {
		if ( target.empty() ) return "";
		if ( target[0] == '!' ) return alike( target, "!self" ) ? fullId( links ) : "";
		const auto hash = target.find( '#' );
		if ( hash == 0 ) return links.scope ? uf::description::join( uf::io::scopeText( links.scope ), target.substr( 1 ) ) : uf::stl::string();
		if ( hash != uf::stl::string::npos ) return target;
		return ::lower( target );
	}
	void indexLinks( uf::io::State& state, size_t uid, const uf::io::Links& links ) {
		for ( size_t i = 0; i < links.links.size(); ++i ) {
			const auto key = ::indexKeyOf( links, links.links[i].target );
			if ( !key.empty() ) state.incoming[key].push_back( { uid, (uint32_t) i } );
		}
	}
	void unindexLinks( uf::io::State& state, size_t uid, const uf::io::Links& links ) {
		for ( const auto& link : links.links ) {
			const auto key = ::indexKeyOf( links, link.target );
			auto it = key.empty() ? state.incoming.end() : state.incoming.find( key );
			if ( it == state.incoming.end() ) continue;
			auto& list = it->second;
			list.erase( std::remove_if( list.begin(), list.end(), [&]( const uf::io::State::Incoming& in ) { return in.source == uid; } ), list.end() );
			if ( list.empty() ) state.incoming.erase( it );
		}
	}

	// what its description says of it: its name, its links, what links to it from what may not be here (`from`: a map's, by the source's ID), its class
	// (not said: its name); its ID: a graph's node's (its file the graph's), or its own file's
	void said( uf::Entity& entity, uf::io::Links& links ) {
		uf::description::load( entity, uf::io::Links::properties(), &links );
		links.fired.assign( links.links.size(), 0 );
		if ( links.kind.empty() ) links.kind = entity.getName();
		// its persistent ID (none: one a script or the game made, but in a file its maker put it in: code's, a test's)
		if ( const auto id = uf::description::idOf( entity ); !id.empty() ) {
			const auto [ file, key ] = uf::description::split( id );
			links.scope = uf::io::scopeOf( file ); links.key = uf::description::Id::of( key );
		} else if ( links.scope ) {
			const auto* made = uf::description::madeOf( entity );
			if ( made && made->description && made->description->id.said() ) links.key = made->description->id;
		}
	}

	bool ready( uf::Entity& entity ) {
		if ( !entity.hasComponent<uf::ObjectBehavior::Metadata>() ) return true;
		const auto& load = entity.getComponent<uf::ObjectBehavior::Metadata>().system.load;
		return load.progress >= load.total;
	}
	bool before( const uf::io::Pending& a, const uf::io::Pending& b ) { return a.time != b.time ? a.time > b.time : a.sequence > b.sequence; } // (a heap's: the soonest first)
	void queued( uf::io::State& state, uf::io::Pending&& pending ) {
		state.queue.emplace_back( std::move( pending ) );
		std::push_heap( state.queue.begin(), state.queue.end(), &::before );
	}
	uf::io::Pending made( uf::io::State& state, double time ) {
		uf::io::Pending pending;
		pending.time = time;
		pending.sequence = state.sequence++;
		pending.serial = state.epoch + pending.sequence;
		return pending;
	}
	void dropped( uf::io::State& state, const uf::stl::string& what ) {
		UF_MSG_WARNING( "I/O: {}", what );
		state.dropped.emplace_back( what );
		if ( state.dropped.size() > 16 ) state.dropped.erase( state.dropped.begin() );
	}
	void mailed( uf::io::State& state, const uf::stl::string& id, const uf::io::Pending& pending ) {
		auto& box = state.mail[id];
		if ( box.size() >= state.mailbox ) return;
		auto& kept = box.emplace_back( pending );
		kept.to = 0; kept.target.clear(); kept.toId = id;
	}

	// what the player looks at (the ray its use is)
	size_t picked() {
		auto& scene = uf::scene::getCurrentScene();
		auto& player = scene.getPlayer();
		if ( player.getUid() == scene.getUid() || !player.hasComponent<pod::PhysicsBody>() || !player.hasComponent<uf::Camera>() ) return 0;
		const auto flattened = uf::transform::flatten( player.getComponent<uf::Camera>().getTransform() );
		const auto query = uf::physics::rayCast( pod::Ray{ flattened.position, uf::transform::axes( flattened ).forward }, player.getComponent<pod::PhysicsBody>(), 32.0f );
		return query.hit && query.body && query.body->object ? query.body->object->getUid() : 0;
	}

	// whom a target names: here (uids), or away (their IDs: their mail)
	void resolve( uf::io::State& state, const uf::stl::string& target, size_t source, const uf::stl::string& sourceId, const uf::io::Message& message, uf::stl::vector<size_t>& here, uf::stl::vector<uf::stl::string>& away ) {
		if ( target.empty() ) return;
		if ( target[0] == '!' ) {
			if ( ::alike( target, "!self" ) ) { if ( uf::Entity::find( source ) ) here.emplace_back( source ); else if ( !sourceId.empty() ) away.emplace_back( sourceId ); }
			else if ( ::alike( target, "!activator" ) ) { if ( message.activator ) here.emplace_back( message.activator ); }
			else if ( ::alike( target, "!caller" ) ) { if ( message.caller ) here.emplace_back( message.caller ); }
			else if ( ::alike( target, "!player" ) ) { auto& scene = uf::scene::getCurrentScene(); if ( scene.getPlayer().getUid() != scene.getUid() ) here.emplace_back( scene.getPlayer().getUid() ); }
			else if ( ::alike( target, "!picker" ) ) { if ( const size_t uid = ::picked() ) here.emplace_back( uid ); }
			return;
		}
		Lock lock( state.mutex );
		// an ID: "#key" in what its sender's key is in (its file, its instance), or one whole ("file#key", "file#7/key")
		const auto hash = target.find( '#' );
		if ( hash != uf::stl::string::npos ) {
			const auto file = hash == 0 ? ::fileOf( sourceId ) : uf::stl::string();
			if ( hash == 0 && file.empty() ) {
				if ( const size_t uid = ::anyUid( state, uf::description::Id::of( target.substr( 1 ) ) ) ) here.emplace_back( uid );
				return;
			}
			const auto id = hash == 0 ? uf::description::join( file, target.substr( 1 ) ) : target;
			if ( const size_t uid = ::knownUid( state, id ) ) here.emplace_back( uid ); else away.emplace_back( id );
			return;
		}
		// a name (a trailing `*` any rest), those of it taken out too; none: a class
		const auto name = ::lower( target );
		const bool pattern = name.back() == '*';
		const auto gather = [&]( const uf::stl::unordered_map<uf::stl::string, uf::stl::vector<size_t>>& map ) {
			if ( !pattern ) { if ( auto it = map.find( name ); it != map.end() ) for ( auto uid : it->second ) here.emplace_back( uid ); return; }
			for ( const auto& [ key, uids ] : map ) if ( ::matches( name, key ) ) for ( auto uid : uids ) here.emplace_back( uid );
		};
		gather( state.names );
		if ( !pattern ) { if ( auto it = state.away.find( name ); it != state.away.end() ) for ( const auto& id : it->second ) away.emplace_back( id ); }
		else for ( const auto& [ key, ids ] : state.away ) if ( ::matches( name, key ) ) for ( const auto& id : ids ) away.emplace_back( id );
		if ( here.empty() && away.empty() ) gather( state.classes );
	}

	bool engine( uf::Entity& entity, const uf::io::Message& message );
	// to its inputs that are said (its behaviors', then its scripts', as they said them), else the engine's; one that is neither is nothing to it
	void deliver( uf::Entity& entity, const uf::io::Message& message ) {
		if ( !entity.hasComponent<uf::io::Links>() ) { ::engine( entity, message ); return; }
		uf::stl::vector<std::pair<Kind, uf::io::Handler>> handlers; // (a handler may say another: its list is not walked while they run)
		for ( const auto& input : entity.getComponent<uf::io::Links>().inputs ) if ( input.handler && ::alike( input.name, message.input ) ) handlers.emplace_back( input.kind, input.handler );
		if ( handlers.empty() ) { ::engine( entity, message ); return; }
		for ( auto& [ kind, handler ] : handlers ) {
			uf::io::Message given = message;
			given.parameter = message.parameter.as( kind );
			handler( entity, given );
		}
	}

	// a value said as text (SetProperty's, AddOutput's): a number, true or false, a list or an object, else the text
	ext::json::Value valueOf( const uf::stl::string& text ) {
		ext::json::Value value;
		if ( text == "true" || text == "false" ) { value = text == "true"; return value; }
		bool ok = false;
		const char* begin = text.c_str(); char* end = nullptr;
		const double number = std::strtod( begin, &end );
		ok = end != begin && *end == '\0';
		if ( ok ) { value = number; return value; }
		if ( !text.empty() && ( text[0] == '[' || text[0] == '{' ) ) { ext::json::decode( value, text ); if ( !value.is_null() ) return value; }
		value = text;
		return value;
	}

	bool engine( uf::Entity& entity, const uf::io::Message& message ) {
		const auto& in = message.input;
		if ( ::alike( in, "Kill" ) || ::alike( in, "KillHierarchy" ) ) { entity.queueDeletion(); return true; }
		if ( ::alike( in, "CancelPending" ) ) { uf::io::cancel( entity ); return true; }
		if ( in.size() == 9 && ::alike( in.substr( 0, 8 ), "FireUser" ) && in[8] >= '1' && in[8] <= '4' ) { uf::io::fire( entity, uf::stl::string( "OnUser" ) + in[8], message.parameter, message.activator ); return true; }
		if ( ::alike( in, "AddOutput" ) ) { uf::io::addOutput( entity, message.parameter.string() ); return true; }
		if ( ::alike( in, "SetProperty" ) ) {
			const auto said = message.parameter.string();
			const auto space = said.find( ' ' );
			const auto name = said.substr( 0, space );
			const auto value = space == uf::stl::string::npos ? uf::stl::string() : said.substr( space + 1 );
			const auto why = uf::property::set( entity, name, ::valueOf( value ) );
			if ( !why.empty() ) UF_MSG_WARNING( "I/O: SetProperty {} of {}: {}", name, entity.getName(), why );
			return true;
		}
		return false;
	}
	// one taken off the queue: to whom it is (here: given, or held until it is ready; away: its mail), or (a name that is nothing yet) again soon
	void process( uf::io::State& state, uf::io::Pending& pending, double now ) {
		uf::stl::vector<size_t> here;
		uf::stl::vector<uf::stl::string> away;
		if ( pending.to ) here.emplace_back( pending.to );
		else if ( !pending.toId.empty() ) { Lock lock( state.mutex ); if ( const size_t uid = ::knownUid( state, pending.toId ) ) here.emplace_back( uid ); else away.emplace_back( pending.toId ); }
		else ::resolve( state, pending.target, pending.source, pending.sourceId, pending.message, here, away );
		if ( here.empty() && away.empty() ) {
			if ( pending.to || pending.target.empty() || pending.target[0] == '!' ) return; // (a special that is nothing: Source drops it)
			if ( pending.first < 0.0 ) pending.first = now;
			if ( now - pending.first >= state.patience ) { ::dropped( state, FMT_FORMAT( "{} names nothing: {} not delivered", pending.target, pending.message.input ) ); return; }
			Lock lock( state.mutex );
			pending.time = now + 0.1; // (an entity of its map may still be loading)
			::queued( state, std::move( pending ) );
			return;
		}
		{
			Lock lock( state.mutex );
			for ( const auto& id : away ) ::mailed( state, id, pending );
		}
		for ( size_t uid : here ) {
			uf::Entity* entity = uf::Entity::find( uid );
			if ( !entity ) continue;
			{
				Lock lock( state.mutex );
				auto held = state.held.find( uid );
				if ( held != state.held.end() || ( !pending.waited && !state.waited.count( uid ) && !::ready( *entity ) ) ) {
					auto& hold = state.held[uid];
					if ( hold.pending.empty() ) hold.since = now;
					auto& kept = hold.pending.emplace_back( pending );
					kept.to = uid;
					continue;
				}
			}
			::deliver( *entity, pending.message );
		}
	}

	// a parameter in a record
	void packed( uf::record::Writer& writer, const uf::io::Parameter& p ) {
		writer.u8( (uint8_t) p.kind );
		switch ( p.kind ) {
			case Kind::BOOL: writer.u8( p.boolean ); break;
			case Kind::INT: writer.zigzag( p.integer ); break;
			case Kind::FLOAT: writer.f32( p.number ); break;
			case Kind::VECTOR: writer.f32( p.vector.x ); writer.f32( p.vector.y ); writer.f32( p.vector.z ); break;
			case Kind::STRING: case Kind::ANY: writer.string( p.text ); break;
			default: break;
		}
	}
	uf::io::Parameter unpacked( uf::record::Reader& reader ) {
		uf::io::Parameter p;
		p.kind = (Kind) reader.u8();
		switch ( p.kind ) {
			case Kind::BOOL: p.boolean = reader.u8() != 0; break;
			case Kind::INT: p.integer = (int32_t) reader.zigzag(); break;
			case Kind::FLOAT: p.number = reader.f32(); break;
			case Kind::VECTOR: p.vector.x = reader.f32(); p.vector.y = reader.f32(); p.vector.z = reader.f32(); break;
			case Kind::STRING: case Kind::ANY: p.text = reader.string(); break;
			case Kind::NONE: break;
			default: p.kind = Kind::NONE; break;
		}
		return p;
	}
	// an entity as a record says it: its ID (a uid is not kept)
	uf::stl::string idIn( size_t uid ) { uf::Entity* e = uid ? uf::Entity::find( uid ) : nullptr; return e ? uf::io::idOf( *e ) : uf::stl::string(); }
	size_t uidOf( uf::io::State& state, const uf::stl::string& id ) { if ( id.empty() ) return 0; Lock lock( state.mutex ); return ::knownUid( state, id ); }
	// what waits, in a record: how long it has left, what it is to, what it says
	void packed( uf::record::Writer& writer, const uf::io::Pending& p, double now ) {
		writer.f32( (float) std::max( 0.0, p.time - now ) );
		writer.u64( p.serial );
		writer.string( p.target );
		writer.string( p.toId.empty() && p.to ? ::idIn( p.to ) : p.toId );
		writer.string( p.message.input );
		::packed( writer, p.message.parameter );
		writer.string( p.message.relation );
		writer.u8( p.message.broadcast );
		writer.string( ::idIn( p.message.activator ) );
		writer.string( p.message.from );
	}
	uf::io::Pending unpacked( uf::io::State& state, uf::record::Reader& reader, double now ) {
		uf::io::Pending p;
		p.time = now + reader.f32();
		p.serial = reader.u64();
		p.target = reader.string();
		p.toId = reader.string();
		p.message.input = reader.string();
		p.message.parameter = ::unpacked( reader );
		p.message.relation = reader.string();
		p.message.broadcast = reader.u8() != 0;
		p.message.activator = ::uidOf( state, reader.string() );
		p.message.from = reader.string();
		p.message.caller = ::uidOf( state, p.message.from );
		p.sequence = state.sequence++;
		return p;
	}
	bool known( const uf::io::State& state, uint64_t serial ) {
		for ( const auto& p : state.queue ) if ( p.serial == serial ) return true;
		for ( const auto& [ id, box ] : state.mail ) for ( const auto& p : box ) if ( p.serial == serial ) return true;
		for ( const auto& [ uid, held ] : state.held ) for ( const auto& p : held.pending ) if ( p.serial == serial ) return true;
		return false;
	}

	// a change of its properties: its name registered again, its links indexed again
	void changed( uf::Entity& entity, const uf::property::Property& property ) {
		auto& links = entity.getComponent<uf::io::Links>();
		auto* state = links.scene ? uf::io::stateOf( links.scene, false ) : nullptr;
		if ( property.name == "io.links" ) {
			links.fired.resize( links.links.size(), 0 );
			links.changed = true;
			if ( !state ) return;
			Lock lock( state->mutex );
			for ( auto& [ key, list ] : state->incoming ) list.erase( std::remove_if( list.begin(), list.end(), [&]( const uf::io::State::Incoming& in ) { return in.source == entity.getUid(); } ), list.end() );
			::indexLinks( *state, entity.getUid(), links );
		} else if ( property.name == "io.name" && state ) {
			Lock lock( state->mutex );
			for ( auto it = state->names.begin(); it != state->names.end(); ) {
				it->second.erase( std::remove( it->second.begin(), it->second.end(), entity.getUid() ), it->second.end() );
				it = it->second.empty() ? state->names.erase( it ) : std::next( it );
			}
			if ( !links.name.empty() ) ::add( state->names[::lower( links.name )], entity.getUid() );
		} else if ( property.name == "io.kind" && state ) {
			Lock lock( state->mutex );
			for ( auto it = state->classes.begin(); it != state->classes.end(); ) {
				it->second.erase( std::remove( it->second.begin(), it->second.end(), entity.getUid() ), it->second.end() );
				it = it->second.empty() ? state->classes.erase( it ) : std::next( it );
			}
			if ( links.kind.empty() ) links.kind = entity.getName(); // (none said: its name)
			::add( state->classes[::lower( links.kind )], entity.getUid() );
		}
	}
	// an older file's links: its `connections` (Source's outputs, as an import before its importer said them so)
	void upgrade( ext::json::Value& json ) {
		if ( !json.is_object() || !json.contains( "connections" ) ) return;
		const bool said = json.contains( "io" ) && json["io"].is_object() && json["io"].contains( "links" );
		if ( !said ) json["io"]["links"] = uf::io::jsonOf( uf::io::linksOf( json["connections"] ) );
		( (ext::json::base_value&) json ).erase( "connections" );
	}
	static uf::StaticInitialization ioProperties( []{ uf::property::bind<uf::io::Links>( &::changed, &::upgrade ); } );
}

const uf::property::Table& uf::io::Links::properties() {
	using Self = uf::io::Links;
	static const auto table = uf::property::table<Self>( "io", {
		UF_PROPERTY( name, "io.name", "target name (shared = a group)" ),
		UF_PROPERTY( links, "io.links", "links: relation, target (name, class, #id, !self, !activator, !caller, !player), payload" ),
		UF_PROPERTY( signals, "io.signals", "TurnOn/TurnOff relations (Dark's SwitchLink, ControlDevice)" ),
		UF_PROPERTY( kind, "io.kind", "class for targeting (classname, archetype); unset = name" ),
		UF_PROPERTY( from, "io.from", "incoming links from the map (Dark)" ),
	} );
	return table;
}

uf::io::Kind uf::io::kindOf( const uf::stl::string& name ) {
	const auto n = ::lower( name );
	if ( n == "none" || n == "void" ) return Kind::NONE;
	if ( n == "bool" || n == "boolean" ) return Kind::BOOL;
	if ( n == "int" || n == "integer" ) return Kind::INT;
	if ( n == "float" || n == "number" ) return Kind::FLOAT;
	if ( n == "string" || n == "text" ) return Kind::STRING;
	if ( n == "vector" || n == "vec3" ) return Kind::VECTOR;
	return Kind::ANY;
}
const char* uf::io::nameOf( Kind kind ) {
	switch ( kind ) {
		case Kind::NONE: return "none";
		case Kind::BOOL: return "bool";
		case Kind::INT: return "int";
		case Kind::FLOAT: return "float";
		case Kind::STRING: return "string";
		case Kind::VECTOR: return "vector";
		default: return "any";
	}
}

uf::io::Parameter uf::io::Parameter::of( bool v ) { Parameter p; p.kind = Kind::BOOL; p.boolean = v; return p; }
uf::io::Parameter uf::io::Parameter::of( int32_t v ) { Parameter p; p.kind = Kind::INT; p.integer = v; return p; }
uf::io::Parameter uf::io::Parameter::of( float v ) { Parameter p; p.kind = Kind::FLOAT; p.number = v; return p; }
uf::io::Parameter uf::io::Parameter::of( const pod::Vector3f& v ) { Parameter p; p.kind = Kind::VECTOR; p.vector = v; return p; }
uf::stl::string uf::io::Parameter::string() const {
	switch ( kind ) {
		case Kind::BOOL: return boolean ? "1" : "0";
		case Kind::INT: return FMT_FORMAT( "{}", integer );
		case Kind::FLOAT: return FMT_FORMAT( "{}", number );
		case Kind::VECTOR: return FMT_FORMAT( "{} {} {}", vector.x, vector.y, vector.z );
		case Kind::STRING: case Kind::ANY: return text;
		default: return "";
	}
}
uf::io::Parameter uf::io::Parameter::as( Kind to ) const {
	if ( to == Kind::ANY || to == Kind::NONE || to == kind ) return *this;
	if ( !said() ) return {};
	Parameter p;
	p.kind = to;
	double number = 0.0;
	switch ( kind ) {
		case Kind::BOOL: number = boolean; break;
		case Kind::INT: number = integer; break;
		case Kind::FLOAT: number = this->number; break;
		case Kind::VECTOR: number = vector.x; break;
		default: number = ::numberIn( text ); break;
	}
	switch ( to ) {
		case Kind::BOOL: {
			const auto t = ::lower( text );
			p.boolean = kind == Kind::STRING || kind == Kind::ANY ? ( t == "true" || t == "yes" || t == "on" || number != 0.0 ) : number != 0.0;
		} break;
		case Kind::INT: p.integer = (int32_t) number; break;
		case Kind::FLOAT: p.number = (float) number; break;
		case Kind::STRING: p.text = string(); break;
		case Kind::VECTOR: {
			if ( kind == Kind::STRING || kind == Kind::ANY ) {
				// (three numbers, by spaces or commas)
				const char* at = text.c_str();
				for ( size_t i = 0; i < 3 && *at; ++i ) {
					while ( *at == ' ' || *at == ',' || *at == '\t' ) ++at;
					char* end = nullptr;
					p.vector[i] = std::strtof( at, &end );
					if ( end == at ) break;
					at = end;
				}
			} else p.vector = { (float) number, (float) number, (float) number };
		} break;
		default: break;
	}
	return p;
}
bool uf::io::Parameter::operator==( const Parameter& o ) const {
	if ( kind != o.kind ) return false;
	switch ( kind ) {
		case Kind::BOOL: return boolean == o.boolean;
		case Kind::INT: return integer == o.integer;
		case Kind::FLOAT: return number == o.number;
		case Kind::VECTOR: return vector.x == o.vector.x && vector.y == o.vector.y && vector.z == o.vector.z;
		case Kind::STRING: case Kind::ANY: return text == o.text;
		default: return true;
	}
}

bool uf::io::Link::operator==( const Link& o ) const {
	return relation == o.relation && target == o.target && input == o.input && parameter == o.parameter && delay == o.delay && times == o.times && (const ext::json::base_value&) data == (const ext::json::base_value&) o.data;
}
bool uf::io::linkOf( const ext::json::Value& json, Link& link ) {
	if ( !json.is_object() ) return false;
	Link made;
	const ext::json::Value* found = nullptr;
	if ( ( found = ::member( json, "relation" ) ) || ( found = ::member( json, "output" ) ) || ( found = ::member( json, "flavor" ) ) ) made.relation = ::textOf( *found );
	if ( made.relation.empty() ) return false;
	if ( ( found = ::member( json, "target" ) ) ) made.target = ::textOf( *found ); // (Source's name; a number said is a name too)
	else if ( ( found = ::member( json, "target_id" ) ) ) made.target = "#" + ::textOf( *found ); // (Dark's: an object's ID)
	// what it delivers, its data's (or said beside it, an older file's); what else either says is its relation's own
	const auto take = [&]( const ext::json::Value& from, bool top ) {
		ext::json::forEach( from, [&]( const uf::stl::string& key, const ext::json::Value& value ) {
			if ( key == "input" ) made.input = ::textOf( value );
			else if ( key == "parameter" ) made.parameter = ::textOf( value );
			else if ( key == "delay" ) made.delay = std::max( 0.0f, (float) ( value.is_number() ? value.get<double>() : ::numberIn( ::textOf( value ) ) ) );
			else if ( key == "times" ) { bool ok = true; const double times = value.is_number() ? value.get<double>() : ::numberIn( ::textOf( value ), &ok ); made.times = ok ? (int32_t) times : -1; }
			else if ( top && ( key == "relation" || key == "output" || key == "flavor" || key == "target" || key == "target_id" || key == "data" ) ) return;
			else made.data[key] = value;
		} );
	};
	take( json, true );
	if ( ( found = ::member( json, "data" ) ) && found->is_object() ) take( *found, false );
	link = std::move( made );
	return true;
}
ext::json::Value uf::io::jsonOf( const Link& link ) {
	ext::json::Value json;
	json["relation"] = link.relation;
	json["target"] = link.target;
	ext::json::Value data = link.data.is_object() ? link.data : ext::json::Value();
	if ( !link.input.empty() ) data["input"] = link.input;
	if ( !link.parameter.empty() ) data["parameter"] = link.parameter;
	if ( link.delay != 0.0f ) data["delay"] = link.delay;
	if ( link.times != -1 ) data["times"] = link.times;
	if ( data.is_object() && !data.empty() ) json["data"] = data;
	return json;
}
uf::stl::vector<uf::io::Link> uf::io::linksOf( const ext::json::Value& json ) {
	uf::stl::vector<Link> links;
	if ( !json.is_array() ) return links;
	for ( size_t i = 0; i < json.size(); ++i ) { Link link; if ( linkOf( json[i], link ) ) links.emplace_back( std::move( link ) ); }
	return links;
}
ext::json::Value uf::io::jsonOf( const uf::stl::vector<Link>& links ) {
	ext::json::Value json;
	uf::property::emptyList( json );
	for ( const auto& link : links ) json.emplace_back( jsonOf( link ) );
	return json;
}

double uf::io::State::now() const { return clock ? *clock : uf::time::simulation::current; }

uf::io::State* uf::io::stateOf( size_t scene, bool make ) {
	auto& kept = ::states();
	std::lock_guard<std::mutex> lock( kept.mutex );
	auto it = kept.map.find( scene );
	if ( it != kept.map.end() ) return it->second;
	if ( !make ) return nullptr;
	auto* state = new State;
	state->epoch = (uint64_t) std::chrono::system_clock::now().time_since_epoch().count() << 8; // (a record's serial is never one of this run's)
	state->key = scene;
	kept.map[scene] = state;
	return state;
}
uf::io::State* uf::io::stateOf( uf::Entity& entity ) {
	if ( !entity.hasComponent<Links>() || !entity.getComponent<Links>().scene ) return nullptr;
	return stateOf( entity.getComponent<Links>().scene, false );
}
void uf::io::forget( size_t scene ) {
	auto& kept = ::states();
	State* state = nullptr;
	{
		std::lock_guard<std::mutex> lock( kept.mutex );
		auto it = kept.map.find( scene );
		if ( it == kept.map.end() ) return;
		state = it->second;
		kept.map.erase( it );
		kept.retired.emplace_back( state );
	}
}

bool uf::io::attached( const uf::Entity& entity ) { return entity.hasComponent<Links>() && entity.getComponent<Links>().scene != 0; }

uf::io::Links& uf::io::attach( uf::Entity& entity, size_t scene ) {
	auto& links = entity.getComponent<Links>();
	if ( links.scene ) return links;
	if ( !scene ) scene = ::sceneOf( entity );
	auto& state = *stateOf( scene );
	::said( entity, links );
	links.fired.resize( links.links.size(), 0 );
	const size_t uid = entity.getUid();
	const auto id = ::fullId( links );
	{
		Lock lock( state.mutex );
		state.members.insert( uid );
		if ( !links.name.empty() ) {
			const auto name = ::lower( links.name );
			::add( state.names[name], uid );
			if ( auto it = state.away.find( name ); it != state.away.end() && !id.empty() ) { it->second.erase( id ); if ( it->second.empty() ) state.away.erase( it ); }
		}
		if ( !links.kind.empty() ) ::add( state.classes[::lower( links.kind )], uid );
		if ( links.scope && !::knownUid( state, links.scope, links.key ) ) { state.known.push_back( { links.scope, links.key.kind, links.key.value, uid } ); state.sorted = false; } // (the first of an ID is it: what else says it is not)
		::indexLinks( state, uid, links );
		// what was sent to it while it was not here: given when it is ready
		if ( auto it = id.empty() ? state.mail.end() : state.mail.find( id ); it != state.mail.end() ) {
			auto& hold = state.held[uid];
			if ( hold.pending.empty() ) hold.since = state.now();
			for ( auto& pending : it->second ) { pending.to = uid; hold.pending.emplace_back( std::move( pending ) ); }
			state.mail.erase( it );
		}
	}
	links.scene = scene;
	return links;
}
namespace {
	void unregister( uf::io::State& state, uf::Entity& entity, uf::io::Links& links ) {
		const size_t uid = entity.getUid();
		const auto id = ::fullId( links );
		state.members.erase( uid );
		if ( !links.name.empty() ) ::take( state.names, ::lower( links.name ), uid );
		if ( !links.kind.empty() ) ::take( state.classes, ::lower( links.kind ), uid );
		if ( links.scope ) {
			// (left out: let go of once a fourth are)
			const uf::io::State::Known look{ links.scope, links.key.kind, links.key.value, 0 };
			auto& known = ::sortedOf( state );
			for ( auto it = std::lower_bound( known.begin(), known.end(), look ); it != known.end() && !( look < *it ); ++it ) if ( it->uid == uid ) { it->uid = 0; ++state.gone; break; }
			if ( state.gone * 4 > known.size() ) { known.erase( std::remove_if( known.begin(), known.end(), []( const uf::io::State::Known& k ) { return !k.uid; } ), known.end() ); state.gone = 0; }
		}
		::unindexLinks( state, uid, links );
	}
}
void uf::io::detach( uf::Entity& entity ) {
	if ( !entity.hasComponent<Links>() ) return;
	auto& links = entity.getComponent<Links>();
	if ( !links.scene ) return;
	auto* state = stateOf( links.scene, false );
	links.scene = 0;
	if ( !state ) return;
	Lock lock( state->mutex );
	::unregister( *state, entity, links );
	state->held.erase( entity.getUid() );
	state->waited.erase( entity.getUid() );
}
void uf::io::away( uf::Entity& entity ) {
	if ( !entity.hasComponent<Links>() ) return;
	auto& links = entity.getComponent<Links>();
	if ( !links.scene ) return;
	auto* state = stateOf( links.scene, false );
	links.scene = 0;
	if ( !state ) return;
	const auto id = ::fullId( links );
	Lock lock( state->mutex );
	::unregister( *state, entity, links );
	// what is sent to it by name or ID is kept for it, and what it was not ready for
	if ( !id.empty() ) {
		if ( !links.name.empty() ) state->away[::lower( links.name )].insert( id );
		if ( auto it = state->held.find( entity.getUid() ); it != state->held.end() ) for ( auto& pending : it->second.pending ) ::mailed( *state, id, pending );
	}
	state->held.erase( entity.getUid() );
	state->waited.erase( entity.getUid() );
}

uf::stl::string uf::io::idOf( uf::Entity& entity ) { return entity.hasComponent<Links>() ? ::fullId( entity.getComponent<Links>() ) : ""; }
uf::stl::string uf::io::idOf( const pod::Graph& graph, int32_t index ) { return uf::description::idOf( graph, index ); }
namespace {
	// the scopes said this run: their numbers, kept (few: a file, an instance each)
	struct Scopes { std::mutex mutex; uf::stl::vector<uf::stl::string> texts = { "" }; uf::stl::unordered_map<uf::stl::string, uint32_t> numbers; };
	Scopes& scopes() { static auto* made = new Scopes; return *made; }
}
uint32_t uf::io::scopeOf( const uf::stl::string& text ) {
	if ( text.empty() ) return 0;
	auto& s = ::scopes();
	std::lock_guard<std::mutex> lock( s.mutex );
	auto [ it, made ] = s.numbers.emplace( text, (uint32_t) s.texts.size() );
	if ( made ) s.texts.emplace_back( text );
	return it->second;
}
uint32_t uf::io::scopeFound( const uf::stl::string& text ) {
	if ( text.empty() ) return 0;
	auto& s = ::scopes();
	std::lock_guard<std::mutex> lock( s.mutex );
	const auto it = s.numbers.find( text );
	return it == s.numbers.end() ? 0 : it->second;
}
uf::stl::string uf::io::scopeText( uint32_t number ) {
	auto& s = ::scopes();
	std::lock_guard<std::mutex> lock( s.mutex );
	return number < s.texts.size() ? s.texts[number] : s.texts.front();
}
uf::Entity* uf::io::byId( State& state, const uf::stl::string& id, const uf::stl::string& file ) {
	Lock lock( state.mutex );
	const auto hash = id.find( '#' );
	size_t uid = 0;
	if ( hash == uf::stl::string::npos || ( hash == 0 && file.empty() ) ) uid = ::anyUid( state, uf::description::Id::of( hash == 0 ? id.substr( 1 ) : id ) );
	else uid = ::knownUid( state, hash == 0 ? uf::description::join( file, id.substr( 1 ) ) : id );
	return uid ? uf::Entity::find( uid ) : nullptr;
}
uf::stl::vector<uf::Entity*> uf::io::targets( State& state, const uf::stl::string& target, uf::Entity* source, const Message& message ) {
	uf::stl::vector<size_t> here;
	uf::stl::vector<uf::stl::string> away;
	::resolve( state, target, source ? source->getUid() : 0, source ? idOf( *source ) : "", message, here, away );
	uf::stl::vector<uf::Entity*> found;
	for ( size_t uid : here ) if ( auto* e = uf::Entity::find( uid ); e && std::find( found.begin(), found.end(), e ) == found.end() ) found.emplace_back( e );
	return found;
}
uf::stl::vector<uf::Entity*> uf::io::find( State& state, const uf::stl::string& name, const uf::stl::string& kind, const pod::Vector3f& at, float radius ) {
	uf::stl::vector<size_t> uids;
	{
		Lock lock( state.mutex );
		const auto gather = [&]( const uf::stl::unordered_map<uf::stl::string, uf::stl::vector<size_t>>& map, const uf::stl::string& said ) {
			const auto n = ::lower( said );
			if ( n.back() != '*' ) { if ( auto it = map.find( n ); it != map.end() ) uids = it->second; return; }
			for ( const auto& [ key, list ] : map ) if ( ::matches( n, key ) ) uids.insert( uids.end(), list.begin(), list.end() );
		};
		if ( !name.empty() ) gather( state.names, name );
		else if ( !kind.empty() ) gather( state.classes, kind );
		else uids.assign( state.members.begin(), state.members.end() );
	}
	std::sort( uids.begin(), uids.end() );
	uids.erase( std::unique( uids.begin(), uids.end() ), uids.end() );
	const auto kindSaid = ::lower( kind );
	uf::stl::vector<uf::Entity*> found;
	for ( size_t uid : uids ) {
		auto* entity = uf::Entity::find( uid );
		if ( !entity ) continue;
		if ( !name.empty() && !kind.empty() && !( entity->hasComponent<Links>() && ::matches( kindSaid, ::lower( entity->getComponent<Links>().kind ) ) ) ) continue;
		if ( radius >= 0.0f ) {
			if ( !entity->hasComponent<pod::Transform<>>() ) continue;
			const auto d = uf::transform::flatten( entity->getComponent<pod::Transform<>>() ).position - at;
			if ( d.x * d.x + d.y * d.y + d.z * d.z > radius * radius ) continue;
		}
		found.emplace_back( entity );
	}
	return found;
}

void uf::io::declare( uf::Entity& entity, const Input& input ) { entity.getComponent<Links>().inputs.emplace_back( input ); }
void uf::io::declare( uf::Entity& entity, const Output& output ) {
	auto& links = entity.getComponent<Links>();
	for ( auto& said : links.outputs ) if ( ::alike( said.name, output.name ) ) { said = output; return; }
	links.outputs.emplace_back( output );
}
bool uf::io::takes( uf::Entity& entity, const uf::stl::string& name ) {
	if ( !entity.hasComponent<Links>() ) return false;
	for ( const auto& input : entity.getComponent<Links>().inputs ) if ( input.handler && ::alike( input.name, name ) ) return true;
	return false;
}
const uf::io::Input* uf::io::inputOf( uf::Entity& entity, const uf::stl::string& name ) {
	if ( entity.hasComponent<Links>() ) for ( const auto& input : entity.getComponent<Links>().inputs ) if ( ::alike( input.name, name ) ) return &input;
	for ( const auto& input : engineInputs() ) if ( ::alike( input.name, name ) ) return &input;
	return nullptr;
}
const uf::stl::vector<uf::io::Input>& uf::io::engineInputs() {
	static const uf::stl::vector<Input> inputs = {
		{ "Kill", Kind::NONE, "takes it out of the world", {} },
		{ "KillHierarchy", Kind::NONE, "takes it and what is under it out of the world", {} },
		{ "CancelPending", Kind::NONE, "what it sent that waits is not delivered", {} },
		{ "FireUser1", Kind::ANY, "fires its OnUser1", {} },
		{ "FireUser2", Kind::ANY, "fires its OnUser2", {} },
		{ "FireUser3", Kind::ANY, "fires its OnUser3", {} },
		{ "FireUser4", Kind::ANY, "fires its OnUser4", {} },
		{ "AddOutput", Kind::STRING, "\"OnX target:input:parameter:delay:times\" links it; \"key value\" sets a property", {} },
		{ "SetProperty", Kind::STRING, "\"name value\": one of its properties set", {} },
	};
	return inputs;
}
const uf::stl::vector<uf::io::Output>& uf::io::engineOutputs() {
	static const uf::stl::vector<Output> outputs = {
		{ "OnUser1", Kind::ANY, "FireUser1" }, { "OnUser2", Kind::ANY, "FireUser2" }, { "OnUser3", Kind::ANY, "FireUser3" }, { "OnUser4", Kind::ANY, "FireUser4" },
		{ "OnPlayerUse", Kind::NONE, "the player uses it" }, { "OnUse", Kind::NONE, "it is used (where its class says no use of its own)" },
	};
	return outputs;
}

namespace {
	// along its links of these relations; `message` the input of those that name none
	void along( uf::Entity& source, const uf::stl::vector<uf::stl::string>& relations, const uf::io::Message& message, float delay = 0.0f ) {
		auto& links = uf::io::attach( source );
		if ( links.links.empty() ) return;
		auto* state = uf::io::stateOf( links.scene, false );
		if ( !state ) return;
		const auto id = ::fullId( links );
		Lock lock( state->mutex );
		const double now = state->now();
		links.fired.resize( links.links.size(), 0 );
		for ( size_t i = 0; i < links.links.size(); ++i ) {
			const auto& link = links.links[i];
			if ( std::none_of( relations.begin(), relations.end(), [&]( const uf::stl::string& r ) { return ::alike( r, link.relation ); } ) ) continue;
			if ( link.input.empty() && message.input.empty() ) continue; // (nothing to deliver)
			if ( link.times >= 0 && links.fired[i] >= link.times ) continue;
			++links.fired[i];
			auto pending = ::made( *state, now + link.delay + std::max( 0.0f, delay ) );
			pending.target = link.target;
			pending.source = source.getUid();
			pending.sourceId = id;
			pending.message = message;
			pending.message.caller = source.getUid();
			pending.message.from = id;
			pending.message.relation = link.relation;
			pending.message.broadcast = link.input.empty();
			if ( !link.input.empty() ) {
				pending.message.input = link.input;
				if ( !link.parameter.empty() ) pending.message.parameter = uf::io::Parameter( link.parameter ); // (none: the output's)
			}
			::queued( *state, std::move( pending ) );
		}
	}
}
void uf::io::fire( uf::Entity& source, const uf::stl::string& output, const Parameter& parameter, size_t activator ) {
	Message message;
	message.parameter = parameter;
	message.activator = activator;
	::along( source, { output }, message );
}
void uf::io::broadcast( uf::Entity& source, const uf::stl::vector<uf::stl::string>& relations, const uf::stl::string& said, const Parameter& parameter, size_t activator, float delay ) {
	Message message;
	message.input = said;
	message.parameter = parameter;
	message.activator = activator;
	::along( source, relations, message, delay );
}
void uf::io::signal( uf::Entity& source, bool on, size_t activator ) {
	if ( !source.hasComponent<Links>() ) return;
	const auto relations = source.getComponent<Links>().signals; // (a copy: what it is sent along may change them)
	if ( relations.empty() ) return;
	broadcast( source, relations, on ? "TurnOn" : "TurnOff", {}, activator );
}
void uf::io::input( uf::Entity& target, const Message& message, float delay ) {
	auto& links = attach( target );
	auto* state = stateOf( links.scene, false );
	if ( !state ) return;
	Lock lock( state->mutex );
	auto pending = ::made( *state, state->now() + std::max( 0.0f, delay ) );
	pending.to = target.getUid();
	pending.source = message.caller;
	pending.sourceId = ::idIn( message.caller );
	pending.message = message;
	if ( pending.message.from.empty() ) pending.message.from = pending.sourceId;
	::queued( *state, std::move( pending ) );
}
size_t uf::io::cancel( uf::Entity& source ) {
	auto* state = stateOf( source );
	if ( !state ) return 0;
	Lock lock( state->mutex );
	const size_t uid = source.getUid(), before = state->queue.size();
	state->queue.erase( std::remove_if( state->queue.begin(), state->queue.end(), [&]( const Pending& p ) { return p.source == uid && !p.to; } ), state->queue.end() );
	std::make_heap( state->queue.begin(), state->queue.end(), &::before );
	return before - state->queue.size();
}
namespace {
	// its start, once everything in it is made and loaded (its scene's assets, its members' own; what was not waited for again aside), or what waits for
	// it has waited its patience: what waits for it done, in the order it was asked for
	void start( uf::io::State& state, double now ) {
		uf::stl::vector<std::pair<size_t, std::function<void( uf::Entity& )>>> due;
		{
			Lock lock( state.mutex );
			if ( state.onStart.empty() ) return;
			if ( !state.started ) {
				if ( state.starting < 0.0 ) state.starting = now;
				uf::Entity* loading = nullptr;
				if ( auto* scene = uf::Entity::find( state.key ); scene && !::ready( *scene ) ) loading = scene;
				for ( auto it = state.members.begin(); !loading && it != state.members.end(); ++it ) {
					if ( state.waited.count( *it ) ) continue;
					if ( auto* entity = uf::Entity::find( *it ); entity && !::ready( *entity ) ) loading = entity;
				}
				if ( loading && now - state.starting < state.patience ) return;
				if ( loading ) UF_MSG_WARNING( "I/O: the scene starts with {} still loading after {} s", loading->getName(), state.patience );
				state.started = true;
			}
			due.swap( state.onStart );
		}
		for ( auto& [ uid, then ] : due ) if ( auto* entity = uf::Entity::find( uid ) ) then( *entity );
	}
}
void uf::io::atStart( uf::Entity& entity, std::function<void( uf::Entity& )> then ) {
	auto& links = attach( entity );
	auto* state = stateOf( links.scene, false );
	if ( !state ) return;
	Lock lock( state->mutex );
	state->onStart.emplace_back( entity.getUid(), std::move( then ) );
}
void uf::io::tick( State& state ) {
	{
		auto& kept = ::states();
		std::lock_guard<std::mutex> lock( kept.mutex );
		for ( auto* retired : kept.retired ) if ( retired != &state ) delete retired;
		kept.retired.erase( std::remove_if( kept.retired.begin(), kept.retired.end(), [&]( uf::io::State* s ) { return s != &state; } ), kept.retired.end() );
	}
	const double now = state.now();
	::start( state, now );
	// what waited for its entity: given once it is ready (its scripts have run), or has waited long enough, in the order it came
	{
		Lock lock( state.mutex );
		for ( auto it = state.held.begin(); it != state.held.end(); ) {
			auto* entity = uf::Entity::find( it->first );
			const bool ready = entity && ::ready( *entity );
			if ( entity && !ready && now - it->second.since < state.patience ) { ++it; continue; }
			if ( entity && !ready ) state.waited.insert( it->first ); // (what it waits for is not coming)
			if ( entity ) for ( auto& pending : it->second.pending ) { pending.time = std::min( pending.time, now ); pending.waited = true; ::queued( state, std::move( pending ) ); }
			it = state.held.erase( it );
		}
	}
	// what is due, the soonest first; what it sends that is due now is given in this tick too, up to the cap
	for ( size_t delivered = 0; delivered < state.cap; ++delivered ) {
		Pending pending;
		{
			Lock lock( state.mutex );
			if ( state.queue.empty() || state.queue.front().time > now ) return;
			std::pop_heap( state.queue.begin(), state.queue.end(), &::before );
			pending = std::move( state.queue.back() );
			state.queue.pop_back();
		}
		::process( state, pending, now );
	}
}

void uf::io::addLink( uf::Entity& entity, const Link& link ) {
	auto& links = attach( entity );
	auto* state = stateOf( links.scene, false );
	if ( state ) { Lock lock( state->mutex ); ::unindexLinks( *state, entity.getUid(), links ); }
	links.links.emplace_back( link );
	links.fired.resize( links.links.size(), 0 );
	links.changed = true;
	if ( state ) { Lock lock( state->mutex ); ::indexLinks( *state, entity.getUid(), links ); }
}
size_t uf::io::removeLinks( uf::Entity& entity, const uf::stl::string& relation, const uf::stl::string& target ) {
	if ( !entity.hasComponent<Links>() ) return 0;
	auto& links = entity.getComponent<Links>();
	auto* state = links.scene ? stateOf( links.scene, false ) : nullptr;
	if ( state ) { Lock lock( state->mutex ); ::unindexLinks( *state, entity.getUid(), links ); }
	size_t taken = 0;
	links.fired.resize( links.links.size(), 0 );
	for ( size_t i = links.links.size(); i-- > 0; ) {
		const auto& link = links.links[i];
		if ( !::alike( link.relation, relation ) || ( !target.empty() && !::alike( link.target, target ) ) ) continue;
		links.links.erase( links.links.begin() + i );
		links.fired.erase( links.fired.begin() + i );
		++taken;
	}
	if ( taken ) links.changed = true;
	if ( state ) { Lock lock( state->mutex ); ::indexLinks( *state, entity.getUid(), links ); }
	return taken;
}
uf::stl::vector<const uf::io::Link*> uf::io::linksOf( uf::Entity& entity, const uf::stl::string& relation ) {
	uf::stl::vector<const Link*> found;
	if ( !entity.hasComponent<Links>() ) return found;
	for ( const auto& link : entity.getComponent<Links>().links ) if ( relation.empty() || ::alike( link.relation, relation ) ) found.emplace_back( &link );
	return found;
}
uf::stl::vector<uf::io::Linked> uf::io::incoming( uf::Entity& entity, const uf::stl::string& relation ) {
	uf::stl::vector<Linked> found;
	auto* state = stateOf( entity );
	if ( !state ) return found;
	auto& links = entity.getComponent<Links>();
	const auto id = ::fullId( links ), name = ::lower( links.name ), kind = ::lower( links.kind );
	Lock lock( state->mutex );
	const auto gather = [&]( const uf::stl::vector<State::Incoming>& list ) {
		for ( const auto& in : list ) {
			auto* source = uf::Entity::find( in.source );
			if ( !source || !source->hasComponent<Links>() ) continue;
			const auto& theirs = source->getComponent<Links>().links;
			if ( in.link >= theirs.size() ) continue;
			const auto& link = theirs[in.link];
			if ( !relation.empty() && !::alike( link.relation, relation ) ) continue;
			if ( std::any_of( found.begin(), found.end(), [&]( const Linked& l ) { return l.link == &link; } ) ) continue;
			found.push_back( { source, &link, idOf( *source ) } );
		}
	};
	if ( !id.empty() ) if ( auto it = state->incoming.find( id ); it != state->incoming.end() ) gather( it->second );
	if ( !name.empty() ) {
		if ( auto it = state->incoming.find( name ); it != state->incoming.end() ) gather( it->second );
		for ( const auto& [ key, list ] : state->incoming ) if ( !key.empty() && key.back() == '*' && ::matches( key, name ) ) gather( list );
	}
	// (a class: what a target names when no name is it)
	if ( !kind.empty() && !state->names.count( kind ) ) if ( auto it = state->incoming.find( kind ); it != state->incoming.end() ) gather( it->second );
	// what its map says links to it, from what is not here
	for ( const auto& link : links.from ) {
		if ( !relation.empty() && !::alike( link.relation, relation ) ) continue;
		const auto from = link.target.starts_with( "#" ) && links.scope ? uf::description::join( uf::io::scopeText( links.scope ), link.target.substr( 1 ) ) : link.target;
		if ( std::any_of( found.begin(), found.end(), [&]( const Linked& l ) { return l.from == from && ::alike( l.link->relation, link.relation ); } ) ) continue;
		found.push_back( { nullptr, &link, from } );
	}
	return found;
}
bool uf::io::addOutput( uf::Entity& entity, const uf::stl::string& said, Link* made ) {
	auto text = said;
	while ( !text.empty() && ( text.front() == ' ' || text.front() == '\t' ) ) text.erase( text.begin() );
	const auto space = text.find_first_of( " \t" );
	if ( text.empty() || space == uf::stl::string::npos ) return false;
	const auto name = text.substr( 0, space );
	auto rest = text.substr( space + 1 );
	while ( !rest.empty() && ( rest.front() == ' ' || rest.front() == '\t' ) ) rest.erase( rest.begin() );
	// "OnX target:input:parameter:delay:times" (or by ESC, as a map's are)
	const char delimiter = rest.find( '\x1b' ) != uf::stl::string::npos ? '\x1b' : ':';
	if ( rest.find( delimiter ) == uf::stl::string::npos ) {
		const auto why = uf::property::set( entity, name, ::valueOf( rest ) );
		if ( !why.empty() ) { UF_MSG_WARNING( "I/O: AddOutput {} of {}: {}", name, entity.getName(), why ); return false; }
		return true;
	}
	uf::stl::vector<uf::stl::string> fields;
	size_t at = 0;
	while ( true ) {
		const auto next = rest.find( delimiter, at );
		fields.emplace_back( rest.substr( at, next == uf::stl::string::npos ? uf::stl::string::npos : next - at ) );
		if ( next == uf::stl::string::npos ) break;
		at = next + 1;
	}
	fields.resize( std::max<size_t>( fields.size(), 5 ) );
	Link link;
	link.relation = name;
	link.target = fields[0];
	link.input = fields[1];
	link.parameter = fields[2];
	link.delay = std::max( 0.0f, (float) ::numberIn( fields[3] ) );
	bool ok = false;
	const double times = ::numberIn( fields[4], &ok );
	link.times = ok ? (int32_t) times : -1;
	if ( made ) *made = link;
	uf::io::addLink( entity, link );
	return true;
}
void uf::io::use( uf::Entity& entity, size_t user ) {
	if ( user == entity.getUid() ) return;
	fire( entity, "OnPlayerUse", {}, user );
	if ( !takes( entity, "Use" ) ) { fire( entity, "OnUse", {}, user ); return; }
	Message message;
	message.input = "Use";
	message.activator = message.caller = user;
	input( entity, message );
}

uint32_t uf::io::section() { return 0x494F4C4Bu; } // ("IOLK")
namespace { enum : uint8_t { FIRED = 1, WAITING = 2, LINKED = 4, MAIL = 8 }; }
bool uf::io::dirty( uf::Entity& entity ) {
	if ( !entity.hasComponent<Links>() ) return false;
	auto& links = entity.getComponent<Links>();
	if ( links.changed || std::any_of( links.fired.begin(), links.fired.end(), []( int32_t n ) { return n != 0; } ) ) return true;
	auto* state = stateOf( entity );
	if ( !state ) return false;
	Lock lock( state->mutex );
	const size_t uid = entity.getUid();
	return std::any_of( state->queue.begin(), state->queue.end(), [&]( const Pending& p ) { return p.source == uid && !p.to; } );
}
void uf::io::pack( uf::Entity& entity, uf::record::Writer& writer ) {
	auto& links = entity.getComponent<Links>();
	auto* state = stateOf( entity );
	uf::stl::vector<const Pending*> waiting;
	const double now = state ? state->now() : 0.0;
	if ( state ) { Lock lock( state->mutex ); for ( const auto& p : state->queue ) if ( p.source == entity.getUid() && !p.to ) waiting.emplace_back( &p ); }
	uint8_t flags = 0;
	if ( std::any_of( links.fired.begin(), links.fired.end(), []( int32_t n ) { return n != 0; } ) ) flags |= FIRED;
	if ( !waiting.empty() ) flags |= WAITING;
	if ( links.changed ) flags |= LINKED;
	writer.u8( flags );
	// (its links first: what the counts are of)
	if ( flags & LINKED ) writer.string( ext::json::encode( jsonOf( links.links ) ) );
	if ( flags & FIRED ) {
		size_t count = 0;
		for ( auto n : links.fired ) count += n != 0;
		writer.varint( count );
		for ( size_t i = 0; i < links.fired.size(); ++i ) if ( links.fired[i] ) { writer.varint( i ); writer.varint( (uint64_t) links.fired[i] ); }
	}
	if ( flags & WAITING ) {
		std::sort( waiting.begin(), waiting.end(), []( const Pending* a, const Pending* b ) { return a->time != b->time ? a->time < b->time : a->sequence < b->sequence; } );
		writer.varint( waiting.size() );
		for ( auto* p : waiting ) ::packed( writer, *p, now );
	}
}
void uf::io::unpack( uf::Entity& entity, uf::record::Reader& reader ) {
	auto& links = attach( entity );
	auto* state = stateOf( links.scene, false );
	const uint8_t flags = reader.u8();
	if ( flags & LINKED ) {
		ext::json::Value json;
		ext::json::decode( json, reader.string() );
		if ( state ) { Lock lock( state->mutex ); ::unindexLinks( *state, entity.getUid(), links ); }
		links.links = linksOf( json );
		links.fired.assign( links.links.size(), 0 );
		links.changed = true;
		if ( state ) { Lock lock( state->mutex ); ::indexLinks( *state, entity.getUid(), links ); }
	}
	if ( flags & FIRED ) {
		const uint64_t count = reader.varint();
		for ( uint64_t i = 0; i < count && reader.ok(); ++i ) {
			const uint64_t at = reader.varint(), n = reader.varint();
			if ( at < links.fired.size() ) links.fired[at] = (int32_t) n;
		}
	}
	if ( !state ) return;
	const double now = state->now();
	if ( flags & ( WAITING | MAIL ) ) {
		const uint64_t count = reader.varint();
		Lock lock( state->mutex );
		for ( uint64_t i = 0; i < count && reader.ok(); ++i ) {
			auto pending = ::unpacked( *state, reader, now );
			if ( !reader.ok() || ::known( *state, pending.serial ) ) continue; // (it is here already: the record of one taken out a while)
			pending.source = entity.getUid();
			pending.sourceId = ::fullId( links );
			if ( flags & MAIL ) { pending.to = entity.getUid(); pending.toId.clear(); auto& hold = state->held[entity.getUid()]; if ( hold.pending.empty() ) hold.since = now; hold.pending.emplace_back( std::move( pending ) ); }
			else ::queued( *state, std::move( pending ) );
		}
	}
}
bool uf::io::packMail( State& state, const uf::stl::string& id, uf::record::Writer& writer ) {
	Lock lock( state.mutex );
	auto it = state.mail.find( id );
	if ( it == state.mail.end() || it->second.empty() ) return false;
	writer.u8( MAIL );
	writer.varint( it->second.size() );
	for ( const auto& p : it->second ) ::packed( writer, p, state.now() );
	return true;
}
void uf::io::unpackMail( State& state, const uf::stl::string& id, uf::record::Reader& reader ) {
	const uint8_t flags = reader.u8();
	if ( !( flags & MAIL ) ) return;
	const uint64_t count = reader.varint();
	Lock lock( state.mutex );
	const double now = state.now();
	for ( uint64_t i = 0; i < count && reader.ok(); ++i ) {
		auto pending = ::unpacked( state, reader, now );
		if ( !reader.ok() || ::known( state, pending.serial ) ) continue;
		auto& box = state.mail[id];
		if ( box.size() < state.mailbox ) { pending.toId = id; box.emplace_back( std::move( pending ) ); }
	}
}
int32_t uf::io::quest( State& state, const uf::stl::string& name ) {
	Lock lock( state.mutex );
	auto it = state.quests.find( name );
	return it == state.quests.end() ? 0 : it->second;
}
void uf::io::quest( State& state, const uf::stl::string& name, int32_t value ) {
	Lock lock( state.mutex );
	if ( value ) state.quests[name] = value; else state.quests.erase( name );
}
