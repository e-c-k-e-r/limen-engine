#include <limen/engine/record/entity.h>
#include <limen/engine/io/io.h>
#include <limen/engine/object/behavior.h>
#include <limen/engine/object/behaviors/lua.h>
#include <limen/engine/object/behaviors/graph.h>
#include <limen/engine/description/description.h>
#include <limen/engine/inventory/behavior.h>
#include <limen/engine/property/entity.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/animation/animator.h>
#include <limen/engine/object/freeze.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/property/declared.h>
#include <limen/engine/asset/asset.h>
#include <limen/ext/lua/record.h>
#include <limen/ext/lua/hook.h>
#include <limen/utils/hook/hook.h>
#include <limen/utils/time/time.h>
#include <limen/utils/math/physics.h>
#include "../audio/emitter/behavior.h"
#include <limen/engine/light/behavior.h>
#include <limen/utils/math/quaternion.h>

#include <algorithm>
#include <cmath>
#include <mutex>
#include <new>
#include <limen/utils/memory/unordered_set.h>

namespace {
	constexpr uint8_t VERSION = 5; // 1 had no properties, 2 packed struct values differently, 3 keyed sections by the state type's hash, 4 the queue's and the declared properties' still by theirs: all refused
	// REFERENCES: the persistent IDs of the entities its values refer to, read before them
	enum : uint8_t { POSE = 1, SCALE = 2, BODY = 4, SCRIPTS = 8, SECTIONS = 16, PROPERTIES = 32, GONE = 64, REFERENCES = 128 };

	// thresholds from the map's placement that count as a difference: metres, radians, per second
	constexpr float MOVED = 0.002f, TURNED = 1.0e-4f, SCALED = 1.0e-4f, MOVING = 0.02f, SPINNING = 0.02f;
	constexpr float VELOCITY_STEP = 1.0f / 128, SPIN_STEP = 1.0f / 256;

	// a node's is rebuilt with its node, a root's model with it; a sound restarts, a light relights
	limen::stl::unordered_set<TYPE_HASH_T>& allowedSet() {
		static auto* set = new limen::stl::unordered_set<TYPE_HASH_T>{ TYPE_HASH( limen::ObjectBehavior::State ), TYPE_HASH( limen::LuaBehavior::State ), TYPE_HASH( limen::GraphNodeBehavior::State ),
			TYPE_HASH( limen::GraphBehavior::State ), TYPE_HASH( limen::AudioEmitterBehavior::State ), TYPE_HASH( limen::LightBehavior::State ) };
		return *set;
	}
	std::mutex& allowedMutex() { static auto* mutex = new std::mutex; return *mutex; }

	limen::record::Capture complex( const limen::stl::string& why ) {
		limen::record::Capture capture;
		capture.kind = limen::record::Kind::COMPLEX;
		capture.why = why;
		return capture;
	}
	float apart( const pod::Quaternion<float>& a, const pod::Quaternion<float>& b ) {
		const float sign = limen::quaternion::dot( a, b ) < 0.0f ? -1.0f : 1.0f;
		return std::max( std::max( std::fabs( a.x - sign * b.x ), std::fabs( a.y - sign * b.y ) ), std::max( std::fabs( a.z - sign * b.z ), std::fabs( a.w - sign * b.w ) ) );
	}

	struct Parsed {
		uint8_t flags = 0;
		pod::Vector3f position = {}, scale = { 1, 1, 1 }, velocity = {}, spin = {};
		pod::Quaternion<float> orientation = { 0, 0, 0, 1 };
		bool awake = true;
		limen::record::References references;
		limen::record::Reader scripts, properties, sections; // reading its references
		bool ok = false;
	};
	bool parse( const limen::stl::vector<uint8_t>& bytes, Parsed& parsed ) {
		limen::record::Reader reader( bytes );
		if ( reader.u8() != VERSION ) return false;
		parsed.flags = reader.u8();
		if ( parsed.flags & POSE ) { parsed.position = reader.vec3(); parsed.orientation = reader.quat(); }
		if ( parsed.flags & SCALE ) parsed.scale = reader.vec3();
		if ( parsed.flags & BODY ) {
			parsed.velocity = { reader.quantized( VELOCITY_STEP ), reader.quantized( VELOCITY_STEP ), reader.quantized( VELOCITY_STEP ) };
			parsed.spin = { reader.quantized( SPIN_STEP ), reader.quantized( SPIN_STEP ), reader.quantized( SPIN_STEP ) };
			parsed.awake = reader.u8() != 0;
		}
		if ( parsed.flags & REFERENCES ) {
			const uint64_t count = reader.varint();
			if ( count > reader.remaining() ) return false; // an ID is more than a byte
			for ( uint64_t i = 0; i < count && reader.ok(); ++i ) parsed.references.ids.emplace_back( reader.string() );
		}
		if ( parsed.flags & SCRIPTS ) parsed.scripts = reader.window( (size_t) reader.varint() );
		if ( parsed.flags & PROPERTIES ) parsed.properties = reader.window( (size_t) reader.varint() );
		if ( parsed.flags & SECTIONS ) parsed.sections = reader.window( (size_t) reader.varint() );
		parsed.scripts.references = parsed.properties.references = parsed.sections.references = &parsed.references;
		parsed.ok = reader.ok();
		return parsed.ok;
	}
	// each referred entity's uid in the current scene now, 0 for one not in
	void resolve( limen::record::References& references ) {
		references.uids.assign( references.ids.size(), 0 );
		if ( references.ids.empty() || limen::scene::scenes.empty() ) return;
		limen::scene::current().process( [&]( limen::Entity* each ) {
			const auto id = limen::description::idOf( *each );
			if ( id.empty() ) return;
			for ( size_t i = 0; i < references.ids.size(); ++i ) if ( !references.uids[i] && references.ids[i] == id ) references.uids[i] = each->uid();
		} );
	}

	// the hook queue's section and the scripts' declared properties', by names no behavior has, so renaming a type leaves them where they are
	uint32_t queueSection() { return limen::record::sectionOf( (TYPE_HASH_T) limen::hashed_string( "hook queue" ) ); }
	uint32_t declaredSection() { return limen::record::sectionOf( (TYPE_HASH_T) limen::hashed_string( "declared properties" ) ); }
	using Entity = pod::Resolvable<limen::Entity>;
	bool refers( const limen::property::Property& property ) { return property.codec->sameType( limen::property::codecOf<Entity>() ); } // (an add-on's table has its own codecs)

	// a described struct's properties, each its name's hash and its bytes, an entity by reference
	void packStruct( const limen::property::Table& table, const void* object, limen::record::Writer& out ) {
		out.varint( table.properties.size() );
		for ( const auto& property : table.properties ) {
			limen::record::Writer part;
			part.references = out.references;
			if ( ::refers( property ) ) part.entity( ( (const Entity*) property.in( object ) )->uid );
			else property.codec->pack( property.in( object ), part );
			out.u32( limen::description::hashOf( property.name ) );
			out.varint( part.size() ); out.bytes( part.data().data(), part.size() );
		}
	}
	// one this build lacks passed over
	bool unpackStruct( const limen::property::Table& table, void* object, limen::record::Reader& in ) {
		const uint64_t count = in.varint();
		for ( uint64_t i = 0; i < count && in.ok(); ++i ) {
			const uint32_t hash = in.u32();
			auto value = in.window( (size_t) in.varint() );
			for ( const auto& property : table.properties ) {
				if ( limen::description::hashOf( property.name ) != hash ) continue;
				if ( ::refers( property ) ) { const size_t uid = value.entity(); *(Entity*) property.in( object ) = Entity{ uid, uid ? limen::Entity::find( uid ) : nullptr }; }
				else if ( !property.codec->unpack( property.in( object ), value ) ) return false;
				break;
			}
		}
		return in.ok();
	}

	// a queued hook as a record says it, its time aside: its name (its text, else its hash) and its payload (nothing, a described one's properties, a
	// script's value); false: a payload a record cannot say, C++'s with no property table
	using Queued = limen::ObjectBehavior::State::Queued;
	enum : uint8_t { BY_NAME = 1, DESCRIBED = 2, SCRIPTED = 4 };
	bool said( const Queued& q, limen::record::Writer& out ) {
		const auto& payload = q.userdata;
		const auto* described = payload.size() > 0 ? limen::hook::described( payload.type() ) : nullptr;
	#if LIMEN_USE_LUA
		const bool scripted = payload.size() > 0 && payload.is<ext::lua::Reference>();
	#else
		const bool scripted = false;
	#endif
		if ( payload.size() > 0 && !described && !scripted ) return false;
		out.u8( ( q.hash ? 0 : BY_NAME ) | ( described ? DESCRIBED : 0 ) | ( scripted ? SCRIPTED : 0 ) );
		if ( q.hash ) out.u64( q.hash ); else out.string( q.name );
		if ( described ) { out.u64( (uint64_t) payload.type() ); ::packStruct( *described->properties, payload.data().data, out ); }
	#if LIMEN_USE_LUA
		if ( scripted ) return ext::lua::pack( payload.get<ext::lua::Reference>( false ).value, out );
	#endif
		return true;
	}
	// what `said` wrote; false: a payload of a type this run has not described
	bool heard( limen::record::Reader& in, Queued& q ) {
		const uint8_t kind = in.u8();
		if ( kind & BY_NAME ) q.name = in.string(); else q.hash = (size_t) in.u64();
		if ( kind & DESCRIBED ) {
			const auto* described = limen::hook::described( (LIMEN_USERDATA_CTTI_TYPE) in.u64() );
			if ( !described ) return false;
			q.userdata = described->make();
			if ( !::unpackStruct( *described->properties, q.userdata.data().data, in ) ) return false;
		}
	#if LIMEN_USE_LUA
		if ( kind & SCRIPTED ) q.userdata.create<ext::lua::Reference>( ext::lua::Reference{ ext::lua::unpack( in, sol::state_view( ext::lua::state ) ) } );
	#endif
		return in.ok();
	}
	// what a queued hook says, the entities it names by ID: two that say the same are one
	bool keyOf( const Queued& q, limen::stl::vector<uint8_t>& key ) {
		limen::record::References references;
		limen::record::Writer out;
		out.references = &references;
		if ( !::said( q, out ) ) return false;
		for ( const auto& id : references.ids ) out.string( id );
		key = out.data();
		return true;
	}
	// its hook queue: each queued hook's time left and what it says; an asset's load is its making's, queued again as it is made. False: one says what
	// a record cannot (a spawned one's left out)
	bool packQueue( limen::Object& entity, limen::record::Writer& out, bool spawned ) {
		if ( !entity.hasComponent<limen::ObjectBehavior::State>() ) return true;
		const auto& queue = entity.getComponent<limen::ObjectBehavior::State>().hooks.queue;
		limen::record::Writer entries;
		entries.references = out.references;
		size_t count = 0;
		for ( const auto& q : queue ) {
			if ( q.userdata.is<limen::asset::Payload>() ) continue;
			limen::record::Writer entry;
			entry.references = out.references;
			if ( !::said( q, entry ) ) { if ( !spawned ) return false; continue; }
			entries.f32( (float) ( q.timeout - limen::time::simulation::current ) );
			entries.varint( entry.size() ); entries.bytes( entry.data().data(), entry.size() );
			++count;
		}
		if ( !count ) return true;
		out.varint( count );
		out.bytes( entries.data().data(), entries.size() );
		return true;
	}
	// a record's hook queue queued again, each with its time left; one it holds already (its making queued it again, or the record was given before)
	// is not queued twice
	void requeue( limen::Object& entity, limen::record::Reader& in ) {
		auto& queue = entity.getComponent<limen::ObjectBehavior::State>().hooks.queue;
		limen::stl::vector<limen::stl::vector<uint8_t>> held;
		for ( const auto& q : queue ) if ( limen::stl::vector<uint8_t> key; ::keyOf( q, key ) ) held.emplace_back( std::move( key ) );
		const uint64_t count = in.varint();
		bool any = false;
		for ( uint64_t i = 0; i < count && in.ok(); ++i ) {
			const float left = in.f32();
			auto entry = in.window( (size_t) in.varint() );
			Queued q;
			if ( !::heard( entry, q ) ) continue;
			if ( limen::stl::vector<uint8_t> key; ::keyOf( q, key ) ) if ( const auto at = std::find( held.begin(), held.end(), key ); at != held.end() ) { held.erase( at ); continue; }
			q.timeout = limen::time::simulation::current + left;
			queue.emplace_back( std::move( q ) );
			any = true;
		}
		if ( any ) entity.wake();
	}

	// its scripts' declared properties that differ from how it was made (their defaults under its description's keys), by table; an entity by reference
	void packDeclared( limen::Object& entity, limen::record::Writer& out ) {
		auto* declarations = limen::property::declarationsOf( entity );
		if ( !declarations || declarations->tables.empty() ) return;
		const auto keys = limen::description::pendingOf( entity );
		limen::record::Writer tables;
		tables.references = out.references;
		size_t count = 0;
		for ( const auto& values : declarations->tables ) {
			if ( !values.declared ) continue;
			const auto& declared = *values.declared;
			limen::property::Values made( declared, &declared.defaults );
			limen::property::load( declared.table, made.object(), keys );
			limen::record::Writer changed;
			changed.references = out.references;
			size_t changes = 0;
			for ( size_t i = 0; i < declared.table.properties.size(); ++i ) {
				const auto& property = declared.table.properties[i];
				if ( property.codec->equal( property.in( values.object() ), property.in( made.object() ) ) ) continue;
				limen::record::Writer part;
				part.references = out.references;
				if ( declared.types[i] == limen::property::Type::ENTITY ) part.entity( ( (const Entity*) property.in( values.object() ) )->uid );
				else property.codec->pack( property.in( values.object() ), part );
				changed.u32( limen::description::hashOf( property.name ) );
				changed.varint( part.size() ); changed.bytes( part.data().data(), part.size() );
				++changes;
			}
			if ( !changes ) continue;
			tables.string( declared.table.name );
			tables.varint( changes );
			tables.bytes( changed.data().data(), changed.size() );
			++count;
		}
		if ( !count ) return;
		out.varint( count );
		out.bytes( tables.data().data(), tables.size() );
	}
	// set as the script would, its change callback told
	void unpackDeclared( limen::Object& entity, limen::record::Reader& in ) {
		auto* declarations = limen::property::declarationsOf( entity );
		const uint64_t count = in.varint();
		for ( uint64_t t = 0; t < count && in.ok(); ++t ) {
			const auto name = in.string();
			const uint64_t changes = in.varint();
			for ( uint64_t c = 0; c < changes && in.ok(); ++c ) {
				const uint32_t hash = in.u32();
				auto value = in.window( (size_t) in.varint() );
				auto* values = declarations ? declarations->find( name ) : nullptr; // (found again: a change callback may add a table)
				if ( !values || !values->declared ) continue;
				const auto& declared = *values->declared;
				for ( size_t i = 0; i < declared.table.properties.size(); ++i ) {
					const auto& property = declared.table.properties[i];
					if ( limen::description::hashOf( property.name ) != hash ) continue;
					if ( declared.types[i] == limen::property::Type::ENTITY ) { const size_t uid = value.entity(); *(Entity*) property.in( values->object() ) = Entity{ uid, uid ? limen::Entity::find( uid ) : nullptr }; }
					else if ( !property.codec->unpack( property.in( values->object() ), value ) ) break;
					if ( declared.binding.changed ) declared.binding.changed( entity, property );
					break;
				}
			}
		}
	}
}

void limen::record::allow( TYPE_HASH_T type ) { std::lock_guard<std::mutex> lock( allowedMutex() ); allowedSet().insert( type ); }
void limen::record::disallow( TYPE_HASH_T type ) { std::lock_guard<std::mutex> lock( allowedMutex() ); allowedSet().erase( type ); }
bool limen::record::allowed( TYPE_HASH_T type ) { std::lock_guard<std::mutex> lock( allowedMutex() ); return allowedSet().count( type ) > 0; }
uint32_t limen::record::sectionOf( TYPE_HASH_T type ) { return (uint32_t) ( (uint64_t) type ^ ( (uint64_t) type >> 32 ) ); }

namespace {
	// a root's instance tables, recorded whatever runs on it
	const limen::stl::vector<const limen::property::Table*>& rootTables() {
		static const limen::stl::vector<const limen::property::Table*> tables{ &limen::Animator::Rigging::properties(), &limen::graph::DrawDefaults::properties() };
		return tables;
	}
	// properties that differ from its description's layers over each table's defaults, as limen::description::Values; derived ones skipped
	// a root's instance tables compare against its imported model's layers too, else every imported rig is a change
	// I/O links have their own record; `only` limits it to those tables
	limen::description::Values propertiesOf( limen::Object& entity, const limen::stl::vector<const limen::property::Table*>* only = nullptr ) {
		limen::description::Values values;
		const auto* origin = limen::description::originOf( entity );
		const auto layers = origin ? origin->layers() : limen::stl::vector<const limen::description::Description*>{};
		const auto rooted = limen::graph::instanceOf( std::as_const( entity ) ) ? limen::graph::layersOf( entity ) : layers;
		const auto& tables = ::rootTables();
		for ( const auto& bound : limen::property::of( entity ) ) {
			const auto& table = *bound.binding->table;
			if ( !table.construct || !bound.binding->recorded || &table == &limen::io::Links::properties() ) continue;
			if ( only && std::find( only->begin(), only->end(), &table ) == only->end() ) continue;
			const size_t align = std::max<size_t>( table.align, alignof( std::max_align_t ) );
			void* as = ::operator new( table.size, std::align_val_t( align ) );
			table.construct( as );
			limen::description::load( std::find( tables.begin(), tables.end(), &table ) != tables.end() ? rooted : layers, table, as );
			for ( const auto& property : table.properties ) {
				if ( property.derived || property.codec->equal( property.in( bound.object ), property.in( as ) ) ) continue;
				if ( const auto* path = limen::description::path( property.name ) ) limen::description::put( values, *path, property.in( bound.object ) );
			}
			table.destroy( as );
			::operator delete( as, std::align_val_t( align ) );
		}
		return values;
	}
}
bool limen::record::ofPlayer( limen::Entity& entity ) {
	if ( limen::scene::scenes.empty() ) return false;
	auto& scene = limen::scene::current();
	limen::Entity* player = &scene.getPlayer();
	if ( player == (limen::Entity*) &scene ) return false; // no player
	// its own: what its file made under it (its HUD, its menus, its body), down to an item it carries (a weapon: a spawn or a map's), which is saved as
	// itself, with what is under it
	for ( limen::Entity* at = &entity; at; at = at->hasParent() ? &at->getParent() : nullptr ) {
		if ( at == player ) return true;
		if ( at->hasComponent<limen::ItemBehavior::State>() ) return false;
	}
	return false;
}
void limen::record::taken( limen::Object& entity ) {
	const auto* origin = limen::description::originOf( entity );
	if ( !origin || !entity.hasParent() ) return;
	limen::Entity* scene = &entity;
	while ( scene->hasParent() ) scene = &scene->getParent();
	// a spawn: a save leaves it out once it is gone, and what of it the game removed with it
	if ( origin->spawn ) {
		const auto spawn = limen::description::idOf( entity );
		if ( spawn.empty() || !scene->hasComponent<Gone>() ) return;
		std::erase_if( scene->getComponent<Gone>().ids, [&]( const limen::stl::string& id ) { return id.size() > spawn.size() && id.starts_with( spawn ) && id[spawn.size()] == '/'; } );
		return;
	}
	if ( !origin->fromFile ) return; // a graph node's is its node's; a scripted one has nothing to record
	// a spawn's part going with it
	for ( limen::Entity* at = &entity.getParent(); at; at = at->hasParent() ? &at->getParent() : nullptr ) {
		const auto* above = limen::description::originOf( *at );
		if ( !above || !above->spawn ) continue;
		if ( at->hasComponent<limen::ObjectBehavior::State>() && at->getComponent<limen::ObjectBehavior::State>().system.markedForDeletion ) return;
		break;
	}
	const auto id = limen::description::idOf( entity );
	if ( id.empty() || limen::record::ofPlayer( entity ) ) return; // the player's HUD or menu closing is not a removal
	mark( *scene, id );
}
void limen::record::mark( limen::Entity& scene, const limen::stl::string& id ) { scene.getComponent<Gone>().ids.insert( id ); }
void limen::record::unmark( limen::Entity& scene, const limen::stl::string& id ) { if ( scene.hasComponent<Gone>() ) scene.getComponent<Gone>().ids.erase( id ); }
const limen::stl::unordered_set<limen::stl::string>& limen::record::goneOf( limen::Entity& scene ) {
	static const limen::stl::unordered_set<limen::stl::string> none;
	return scene.hasComponent<Gone>() ? scene.getComponent<Gone>().ids : none;
}
limen::stl::vector<uint8_t> limen::record::gone() { Writer out; out.u8( VERSION ); out.u8( GONE ); return out.data(); }
bool limen::record::isGone( const limen::stl::vector<uint8_t>& bytes ) { return bytes.size() >= 2 && bytes[0] == VERSION && ( bytes[1] & GONE ); }
bool limen::record::readable( const limen::stl::vector<uint8_t>& bytes ) { return !bytes.empty() && bytes[0] == VERSION; }
limen::stl::vector<limen::stl::string> limen::record::changedOf( limen::Object& entity ) {
	limen::stl::vector<limen::stl::string> names;
	const auto values = ::propertiesOf( entity );
	for ( const auto& value : limen::description::valuesOf( values ) ) {
		const auto paths = limen::description::paths( value.hash );
		if ( !paths.empty() ) names.emplace_back( paths.front()->property->name );
	}
	return names;
}
limen::record::Capture limen::record::captureRoot( limen::Object& root ) {
	Capture capture;
	capture.kind = Kind::PRISTINE;
	const auto values = ::propertiesOf( root, &::rootTables() );
	if ( values.empty() ) return capture;
	Writer out;
	out.u8( VERSION ); out.u8( PROPERTIES );
	out.varint( values.bytes.size() ); out.bytes( values.bytes.data(), values.bytes.size() );
	capture.kind = Kind::DIRTY;
	capture.bytes = out.data();
	return capture;
}
limen::stl::vector<std::pair<limen::stl::string, limen::Object*>> limen::record::rootsOf( limen::Object& scene ) {
	limen::stl::vector<std::pair<limen::stl::string, limen::Object*>> roots;
	scene.process( [&]( limen::Entity* entity ) {
		auto& object = entity->as<limen::Object>();
		if ( !limen::graph::instanceOf( std::as_const( object ) ) || limen::graph::nodeOf( object ) || limen::object::persists( object ) ) return;
		auto id = limen::description::idOf( object );
		if ( id.empty() || id.find( '#' ) != limen::stl::string::npos || limen::record::ofPlayer( object ) ) return;
		for ( const auto& [ seen, other ] : roots ) if ( seen == id ) return; // a file listed twice: the first
		roots.emplace_back( std::move( id ), &object );
	} );
	return roots;
}

// against where it was placed; a spawned one (`at` null) against nothing, and what it holds that is not said is left out
static limen::record::Capture take( limen::Object& entity, const pod::Transform<>* at ) {
	using namespace limen::record;
	const bool spawned = !at;
	const pod::Transform<> baseline = at ? *at : pod::Transform<>{};
	// a behavior not allowed as stateless may hold state
	if ( !spawned ) for ( auto& behavior : entity.getBehaviors() ) {
		if ( allowed( hashOf( behavior.type ) ) ) continue;
		const auto name = behavior.type.name();
		return complex( "behavior " + limen::stl::string( name.begin(), name.end() ) );
	}

	uint8_t flags = 0;
	References references; // what its values refer to
	Writer pose, motion, scripts, sections;
	scripts.references = sections.references = &references;
	if ( entity.hasComponent<pod::Transform<>>() ) {
		auto& transform = entity.getComponent<pod::Transform<>>();
		const auto delta = transform.position - baseline.position;
		if ( spawned || std::fabs( delta.x ) > MOVED || std::fabs( delta.y ) > MOVED || std::fabs( delta.z ) > MOVED || apart( transform.orientation, baseline.orientation ) > TURNED ) {
			flags |= POSE;
			pose.vec3( transform.position ); pose.quat( transform.orientation );
		}
		const auto scaled = transform.scale - baseline.scale;
		if ( std::fabs( scaled.x ) > SCALED || std::fabs( scaled.y ) > SCALED || std::fabs( scaled.z ) > SCALED ) { flags |= SCALE; }
	}
	if ( entity.hasComponent<pod::PhysicsBody>() ) {
		auto& body = entity.getComponent<pod::PhysicsBody>();
		const auto& v = body.velocity; const auto& w = body.angularVelocity;
		if ( std::fabs( v.x ) > MOVING || std::fabs( v.y ) > MOVING || std::fabs( v.z ) > MOVING || std::fabs( w.x ) > SPINNING || std::fabs( w.y ) > SPINNING || std::fabs( w.z ) > SPINNING ) {
			flags |= BODY;
			motion.quantized( v.x, VELOCITY_STEP ); motion.quantized( v.y, VELOCITY_STEP ); motion.quantized( v.z, VELOCITY_STEP );
			motion.quantized( w.x, SPIN_STEP ); motion.quantized( w.y, SPIN_STEP ); motion.quantized( w.z, SPIN_STEP );
			motion.u8( body.activity.awake ? 1 : 0 );
		}
	}
#if LIMEN_USE_LUA
	if ( entity.hasComponent<limen::LuaBehavior::State>() ) {
		auto& lua = entity.getComponent<limen::LuaBehavior::State>();
		// every script that ran must pack its state, or the record is incomplete (a spawned one's: what they say is said)
		if ( lua.packs.size() < lua.scripts && !spawned ) return complex( "a script that does not say what it holds" );
		bool any = false, said = true;
		Writer values;
		values.references = &references;
		for ( auto& pack : lua.packs ) {
			auto result = pack.pack();
			if ( !result.valid() ) { if ( !spawned ) return complex( "a script whose pack failed" ); said = false; break; }
			if ( result.return_count() == 0 ) { values.u8( 0 ); continue; }
			sol::object value = result.get<sol::object>();
			if ( value.get_type() == sol::type::lua_nil || value.get_type() == sol::type::none ) { values.u8( 0 ); continue; }
			values.u8( 1 );
			if ( !ext::lua::pack( value, values ) ) { if ( !spawned ) return complex( "a script that holds what a record cannot" ); said = false; break; }
			any = true;
		}
		if ( any && said ) { flags |= SCRIPTS; scripts.varint( lua.packs.size() ); scripts.bytes( values.data().data(), values.size() ); }
	}
#endif
	// properties changed since load, like a light switched off or a counter's value
	Writer properties;
	if ( const auto values = ::propertiesOf( entity ); !values.empty() ) { flags |= PROPERTIES; properties.bytes( values.bytes.data(), values.bytes.size() ); }
	{
		Payload payload;
		payload.writer = &sections;
		// changed links and pending sends, limen::io
		if ( limen::io::dirty( entity ) ) payload.write( limen::io::section(), [&]( Writer& writer ){ limen::io::pack( entity, writer ); } );
		// its scripts' declared properties as changed, and its hook queue
		payload.write( ::declaredSection(), [&]( Writer& writer ){ ::packDeclared( entity, writer ); } );
		bool queueSaid = true;
		payload.write( ::queueSection(), [&]( Writer& writer ){ queueSaid = ::packQueue( entity, writer, spawned ); } );
		if ( !queueSaid ) return complex( "a queued hook whose payload a record cannot say" );
		entity.callHook( "record:Pack.%UID%", payload );
		if ( payload.refused && !spawned ) return complex( "a behavior that holds what a record cannot" );
		if ( payload.written > 0 ) flags |= SECTIONS;
	}
	// an entity it refers to that has no persistent ID: a load could not find it (a spawned one's left out, as none)
	if ( !references.unsaid.empty() && !spawned ) return complex( references.unsaid );
	if ( !references.ids.empty() ) flags |= REFERENCES;

	Capture capture;
	if ( flags == 0 ) { capture.kind = Kind::PRISTINE; return capture; }
	capture.kind = Kind::DIRTY;
	Writer out;
	out.u8( VERSION ); out.u8( flags );
	if ( flags & POSE ) out.bytes( pose.data().data(), pose.size() );
	if ( flags & SCALE ) out.vec3( entity.getComponent<pod::Transform<>>().scale );
	if ( flags & BODY ) out.bytes( motion.data().data(), motion.size() );
	if ( flags & REFERENCES ) { out.varint( references.ids.size() ); for ( const auto& id : references.ids ) out.string( id ); }
	if ( flags & SCRIPTS ) { out.varint( scripts.size() ); out.bytes( scripts.data().data(), scripts.size() ); }
	if ( flags & PROPERTIES ) { out.varint( properties.size() ); out.bytes( properties.data().data(), properties.size() ); }
	if ( flags & SECTIONS ) { out.varint( sections.size() ); out.bytes( sections.data().data(), sections.size() ); }
	capture.bytes = out.data();
	return capture;
}
limen::record::Capture limen::record::capture( limen::Object& entity, const pod::Transform<>& baseline ) { return ::take( entity, &baseline ); }
limen::record::Capture limen::record::captureSpawned( limen::Object& entity ) { return ::take( entity, nullptr ); }

bool limen::record::apply( limen::Object& entity, const limen::stl::vector<uint8_t>& bytes ) {
	Parsed parsed;
	if ( !::parse( bytes, parsed ) ) return false;
	if ( entity.hasComponent<pod::Transform<>>() ) {
		auto& transform = entity.getComponent<pod::Transform<>>();
		if ( parsed.flags & POSE ) { transform.position = parsed.position; transform.orientation = parsed.orientation; }
		if ( parsed.flags & SCALE ) transform.scale = parsed.scale;
	}
	if ( ( parsed.flags & BODY ) && entity.hasComponent<pod::PhysicsBody>() ) {
		auto& body = entity.getComponent<pod::PhysicsBody>();
		limen::physics::setVelocity( body, parsed.velocity );
		limen::physics::setAngularVelocity( body, parsed.spin );
		if ( !parsed.awake ) body.activity.awake = false;
	}
	return true;
}

bool limen::record::ready( limen::Object& entity ) {
#if LIMEN_USE_LUA
	if ( entity.hasComponent<limen::LuaBehavior::State>() ) {
		auto& lua = entity.getComponent<limen::LuaBehavior::State>();
		return lua.scripts > 0 && lua.packs.size() >= lua.scripts;
	}
#endif
	return true;
}

bool limen::record::settle( limen::Object& entity, const limen::stl::vector<uint8_t>& bytes ) {
	Parsed parsed;
	if ( !::parse( bytes, parsed ) ) return false;
	::resolve( parsed.references );
#if LIMEN_USE_LUA
	if ( parsed.flags & SCRIPTS ) {
		if ( !entity.hasComponent<limen::LuaBehavior::State>() ) return false;
		auto& lua = entity.getComponent<limen::LuaBehavior::State>();
		const uint64_t count = parsed.scripts.varint();
		for ( uint64_t i = 0; i < count && parsed.scripts.ok(); ++i ) {
			if ( parsed.scripts.u8() == 0 ) continue;
			sol::object value = ext::lua::unpack( parsed.scripts, sol::state_view( ext::lua::state ) );
			if ( i >= lua.packs.size() || !lua.packs[i].unpack.valid() ) continue;
			auto result = lua.packs[i].unpack( value );
			if ( !result.valid() ) { sol::error err = result; LIMEN_MSG_ERROR( "{}", err.what() ); }
		}
	}
#endif
	// properties first, then the classes' own sections
	if ( parsed.flags & PROPERTIES ) {
		limen::description::Values values;
		values.bytes.resize( parsed.properties.remaining() );
		parsed.properties.bytes( values.bytes.data(), values.bytes.size() );
		for ( const auto& value : limen::description::valuesOf( values ) ) {
			if ( limen::description::paths( value.hash ).empty() ) continue; // property gone from this build
			if ( const auto why = limen::description::set( entity, value ); !why.empty() ) LIMEN_MSG_WARNING( "{}: record not restored: {}", entity.name(), why );
		}
	}
	if ( parsed.flags & SECTIONS ) {
		Payload payload;
		while ( parsed.sections.remaining() > 0 && parsed.sections.ok() ) {
			const uint32_t id = parsed.sections.u32();
			payload.sections.emplace_back( id, parsed.sections.window( (size_t) parsed.sections.varint() ) );
		}
		// its I/O, including mail sent to it while away, and its scripts' declared properties
		for ( auto& [ id, reader ] : payload.sections ) {
			Reader copy = reader;
			if ( id == limen::io::section() ) limen::io::unpack( entity, copy );
			else if ( id == ::declaredSection() ) ::unpackDeclared( entity, copy );
		}
		entity.callHook( "record:Unpack.%UID%", payload );
		// its hook queue, once its behaviors have what they hold
		for ( auto& [ id, reader ] : payload.sections ) if ( id == ::queueSection() ) { Reader copy = reader; ::requeue( entity, copy ); }
	}
	return true;
}

limen::stl::vector<limen::stl::string> limen::record::referencesOf( const limen::stl::vector<uint8_t>& bytes ) {
	Parsed parsed;
	if ( !::parse( bytes, parsed ) ) return {};
	return std::move( parsed.references.ids );
}

limen::stl::vector<uint8_t> limen::record::withSection( const limen::stl::vector<uint8_t>& bytes, uint32_t id, const limen::stl::vector<uint8_t>& section ) {
	Writer added;
	added.u32( id ); added.varint( section.size() ); added.bytes( section.data(), section.size() );
	Writer out;
	out.u8( VERSION );
	if ( bytes.empty() ) {
		out.u8( SECTIONS ); out.varint( added.size() ); out.bytes( added.data().data(), added.size() );
		return out.data();
	}
	// sections are last: everything before them is copied as is
	Reader reader( bytes );
	if ( reader.u8() != VERSION ) return bytes;
	const uint8_t flags = reader.u8();
	if ( flags & POSE ) { reader.vec3(); reader.quat(); }
	if ( flags & SCALE ) reader.vec3();
	if ( flags & BODY ) { for ( size_t i = 0; i < 6; ++i ) reader.zigzag(); reader.u8(); }
	if ( flags & REFERENCES ) for ( uint64_t i = 0, count = reader.varint(); i < count && reader.ok(); ++i ) reader.string();
	if ( flags & SCRIPTS ) reader.skip( (size_t) reader.varint() );
	if ( flags & PROPERTIES ) reader.skip( (size_t) reader.varint() );
	const size_t head = reader.offset();
	limen::stl::vector<uint8_t> sections;
	if ( flags & SECTIONS ) { sections.resize( (size_t) reader.varint() ); reader.bytes( sections.data(), sections.size() ); }
	if ( !reader.ok() ) return bytes;
	out.u8( flags | SECTIONS );
	out.bytes( bytes.data() + 2, head - 2 );
	out.varint( sections.size() + added.size() );
	out.bytes( sections.data(), sections.size() );
	out.bytes( added.data().data(), added.size() );
	return out.data();
}

limen::stl::vector<uint8_t> limen::record::withReferences( const limen::stl::vector<uint8_t>& bytes, const limen::stl::unordered_map<limen::stl::string, limen::stl::string>& to ) {
	Reader reader( bytes );
	if ( to.empty() || reader.u8() != VERSION ) return bytes;
	const uint8_t flags = reader.u8();
	if ( !( flags & REFERENCES ) ) return bytes;
	if ( flags & POSE ) { reader.vec3(); reader.quat(); }
	if ( flags & SCALE ) reader.vec3();
	if ( flags & BODY ) { for ( size_t i = 0; i < 6; ++i ) reader.zigzag(); reader.u8(); }
	const size_t head = reader.offset();
	limen::stl::vector<limen::stl::string> ids( (size_t) reader.varint() );
	for ( auto& id : ids ) if ( reader.ok() ) id = reader.string();
	if ( !reader.ok() ) return bytes;
	const size_t tail = reader.offset();
	Writer out;
	out.bytes( bytes.data(), head );
	out.varint( ids.size() );
	for ( const auto& id : ids ) { const auto found = to.find( id ); out.string( found != to.end() ? found->second : id ); }
	out.bytes( bytes.data() + tail, bytes.size() - tail );
	return out.data();
}
