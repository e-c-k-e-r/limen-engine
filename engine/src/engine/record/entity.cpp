#include <uf/engine/record/entity.h>
#include <uf/engine/io/io.h>
#include <uf/engine/object/behavior.h>
#include <uf/engine/object/behaviors/lua.h>
#include <uf/engine/object/behaviors/graph.h>
#include <uf/engine/description/description.h>
#include <uf/engine/property/entity.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/animation/animator.h>
#include <uf/engine/object/freeze.h>
#include <uf/engine/scene/scene.h>
#include <uf/ext/lua/record.h>
#include <uf/utils/math/physics.h>
#include "../ext/audio/emitter/behavior.h"
#include "../ext/light/behavior.h"
#include <uf/utils/math/quaternion.h>

#include <algorithm>
#include <cmath>
#include <mutex>
#include <new>
#include <uf/utils/memory/unordered_set.h>

namespace {
	constexpr uint8_t VERSION = 3; // 1 had no properties and 2 packed struct values differently: both refused
	enum : uint8_t { POSE = 1, SCALE = 2, BODY = 4, SCRIPTS = 8, SECTIONS = 16, PROPERTIES = 32, GONE = 64 };

	// thresholds from the map's placement that count as a difference: metres, radians, per second
	constexpr float MOVED = 0.002f, TURNED = 1.0e-4f, SCALED = 1.0e-4f, MOVING = 0.02f, SPINNING = 0.02f;
	constexpr float VELOCITY_STEP = 1.0f / 128, SPIN_STEP = 1.0f / 256;

	// a node's is rebuilt with its node, a root's model with it; a sound restarts, a light relights
	uf::stl::unordered_set<TYPE_HASH_T>& allowedSet() {
		static auto* set = new uf::stl::unordered_set<TYPE_HASH_T>{ TYPE_HASH( uf::ObjectBehavior::Metadata ), TYPE_HASH( uf::LuaBehavior::Metadata ), TYPE_HASH( uf::GraphNodeBehavior::Metadata ),
			TYPE_HASH( uf::GraphBehavior::Metadata ), TYPE_HASH( ext::AudioEmitterBehavior::Metadata ), TYPE_HASH( ext::LightBehavior::Metadata ) };
		return *set;
	}
	std::mutex& allowedMutex() { static auto* mutex = new std::mutex; return *mutex; }

	uf::record::Capture complex( const uf::stl::string& why ) {
		uf::record::Capture capture;
		capture.kind = uf::record::Kind::COMPLEX;
		capture.why = why;
		return capture;
	}
	float apart( const pod::Quaternion<float>& a, const pod::Quaternion<float>& b ) {
		const float sign = uf::quaternion::dot( a, b ) < 0.0f ? -1.0f : 1.0f;
		return std::max( std::max( std::fabs( a.x - sign * b.x ), std::fabs( a.y - sign * b.y ) ), std::max( std::fabs( a.z - sign * b.z ), std::fabs( a.w - sign * b.w ) ) );
	}

	struct Parsed {
		uint8_t flags = 0;
		pod::Vector3f position = {}, scale = { 1, 1, 1 }, velocity = {}, spin = {};
		pod::Quaternion<float> orientation = { 0, 0, 0, 1 };
		bool awake = true;
		uf::record::Reader scripts, properties, sections;
		bool ok = false;
	};
	Parsed parse( const uf::stl::vector<uint8_t>& bytes ) {
		Parsed parsed;
		uf::record::Reader reader( bytes );
		if ( reader.u8() != VERSION ) return parsed;
		parsed.flags = reader.u8();
		if ( parsed.flags & POSE ) { parsed.position = reader.vec3(); parsed.orientation = reader.quat(); }
		if ( parsed.flags & SCALE ) parsed.scale = reader.vec3();
		if ( parsed.flags & BODY ) {
			parsed.velocity = { reader.quantized( VELOCITY_STEP ), reader.quantized( VELOCITY_STEP ), reader.quantized( VELOCITY_STEP ) };
			parsed.spin = { reader.quantized( SPIN_STEP ), reader.quantized( SPIN_STEP ), reader.quantized( SPIN_STEP ) };
			parsed.awake = reader.u8() != 0;
		}
		if ( parsed.flags & SCRIPTS ) parsed.scripts = reader.window( (size_t) reader.varint() );
		if ( parsed.flags & PROPERTIES ) parsed.properties = reader.window( (size_t) reader.varint() );
		if ( parsed.flags & SECTIONS ) parsed.sections = reader.window( (size_t) reader.varint() );
		parsed.ok = reader.ok();
		return parsed;
	}
}

void uf::record::allow( TYPE_HASH_T type ) { std::lock_guard<std::mutex> lock( allowedMutex() ); allowedSet().insert( type ); }
void uf::record::disallow( TYPE_HASH_T type ) { std::lock_guard<std::mutex> lock( allowedMutex() ); allowedSet().erase( type ); }
bool uf::record::allowed( TYPE_HASH_T type ) { std::lock_guard<std::mutex> lock( allowedMutex() ); return allowedSet().count( type ) > 0; }
uint32_t uf::record::sectionOf( TYPE_HASH_T type ) { return (uint32_t) ( (uint64_t) type ^ ( (uint64_t) type >> 32 ) ); }

namespace {
	// a root's instance tables, recorded whatever runs on it
	const uf::stl::vector<const uf::property::Table*>& rootTables() {
		static const uf::stl::vector<const uf::property::Table*> tables{ &uf::Animator::Rigging::properties(), &uf::graph::DrawDefaults::properties(), &uf::graph::LightDefaults::properties() };
		return tables;
	}
	// properties that differ from its description's layers over each table's defaults, as uf::description::Values; derived ones skipped
	// a root's instance tables compare against its imported model's layers too, else every imported rig is a change
	// I/O links have their own record; `only` limits it to those tables
	uf::description::Values propertiesOf( uf::Object& entity, const uf::stl::vector<const uf::property::Table*>* only = nullptr ) {
		uf::description::Values values;
		const auto* origin = uf::description::originOf( entity );
		const auto layers = origin ? origin->layers() : uf::stl::vector<const uf::description::Description*>{};
		const auto rooted = uf::graph::instanceOf( std::as_const( entity ) ) ? uf::graph::layersOf( entity ) : layers;
		const auto& tables = ::rootTables();
		for ( const auto& bound : uf::property::of( entity ) ) {
			const auto& table = *bound.binding->table;
			if ( !table.construct || !bound.binding->recorded || &table == &uf::io::Links::properties() ) continue;
			if ( only && std::find( only->begin(), only->end(), &table ) == only->end() ) continue;
			const size_t align = std::max<size_t>( table.align, alignof( std::max_align_t ) );
			void* as = ::operator new( table.size, std::align_val_t( align ) );
			table.construct( as );
			uf::description::load( std::find( tables.begin(), tables.end(), &table ) != tables.end() ? rooted : layers, table, as );
			for ( const auto& property : table.properties ) {
				if ( property.derived || property.codec->equal( property.in( bound.object ), property.in( as ) ) ) continue;
				if ( const auto* path = uf::description::path( property.name ) ) uf::description::put( values, *path, property.in( bound.object ) );
			}
			table.destroy( as );
			::operator delete( as, std::align_val_t( align ) );
		}
		return values;
	}
}
bool uf::record::ofPlayer( uf::Entity& entity ) {
	if ( uf::scene::scenes.empty() ) return false;
	auto& scene = uf::scene::getCurrentScene();
	const uf::Entity* player = &scene.getPlayer();
	if ( player == (const uf::Entity*) &scene ) return false; // no player
	for ( uf::Entity* at = &entity; at; at = at->hasParent() ? &at->getParent() : nullptr ) if ( at == player ) return true;
	return false;
}
void uf::record::taken( uf::Object& entity ) {
	const auto* origin = uf::description::originOf( entity );
	if ( !origin || !origin->fromFile || !entity.hasParent() ) return; // a graph node's is its node's; a scripted one has nothing to record
	const auto id = uf::description::idOf( entity );
	if ( id.empty() || uf::record::ofPlayer( entity ) ) return; // the player's HUD or menu closing is not a removal
	uf::Entity* scene = &entity;
	while ( scene->hasParent() ) scene = &scene->getParent();
	mark( *scene, id );
}
void uf::record::mark( uf::Entity& scene, const uf::stl::string& id ) { scene.getComponent<Gone>().ids.insert( id ); }
void uf::record::unmark( uf::Entity& scene, const uf::stl::string& id ) { if ( scene.hasComponent<Gone>() ) scene.getComponent<Gone>().ids.erase( id ); }
const uf::stl::unordered_set<uf::stl::string>& uf::record::goneOf( uf::Entity& scene ) {
	static const uf::stl::unordered_set<uf::stl::string> none;
	return scene.hasComponent<Gone>() ? scene.getComponent<Gone>().ids : none;
}
uf::stl::vector<uint8_t> uf::record::gone() { Writer out; out.u8( VERSION ); out.u8( GONE ); return out.data(); }
bool uf::record::isGone( const uf::stl::vector<uint8_t>& bytes ) { return bytes.size() >= 2 && bytes[0] == VERSION && ( bytes[1] & GONE ); }
uf::stl::vector<uf::stl::string> uf::record::changedOf( uf::Object& entity ) {
	uf::stl::vector<uf::stl::string> names;
	const auto values = ::propertiesOf( entity );
	for ( const auto& value : uf::description::valuesOf( values ) ) {
		const auto paths = uf::description::paths( value.hash );
		if ( !paths.empty() ) names.emplace_back( paths.front()->property->name );
	}
	return names;
}
uf::record::Capture uf::record::captureRoot( uf::Object& root ) {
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
uf::stl::vector<std::pair<uf::stl::string, uf::Object*>> uf::record::rootsOf( uf::Object& scene ) {
	uf::stl::vector<std::pair<uf::stl::string, uf::Object*>> roots;
	scene.process( [&]( uf::Entity* entity ) {
		auto& object = entity->as<uf::Object>();
		if ( !uf::graph::instanceOf( std::as_const( object ) ) || uf::graph::nodeOf( object ) || uf::object::persists( object ) ) return;
		auto id = uf::description::idOf( object );
		if ( id.empty() || id.find( '#' ) != uf::stl::string::npos || uf::record::ofPlayer( object ) ) return;
		for ( const auto& [ seen, other ] : roots ) if ( seen == id ) return; // a file listed twice: the first
		roots.emplace_back( std::move( id ), &object );
	} );
	return roots;
}

uf::record::Capture uf::record::capture( uf::Object& entity, const pod::Transform<>& baseline ) {
	// a behavior not allowed as stateless may hold state
	for ( auto& behavior : entity.getBehaviors() ) {
		if ( allowed( hashOf( behavior.type ) ) ) continue;
		const auto name = behavior.type.name();
		return complex( "behavior " + uf::stl::string( name.begin(), name.end() ) );
	}

	uint8_t flags = 0;
	Writer pose, motion, scripts, sections;
	if ( entity.hasComponent<pod::Transform<>>() ) {
		auto& transform = entity.getComponent<pod::Transform<>>();
		const auto delta = transform.position - baseline.position;
		if ( std::fabs( delta.x ) > MOVED || std::fabs( delta.y ) > MOVED || std::fabs( delta.z ) > MOVED || apart( transform.orientation, baseline.orientation ) > TURNED ) {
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
#if UF_USE_LUA
	if ( entity.hasComponent<uf::LuaBehavior::Metadata>() ) {
		auto& lua = entity.getComponent<uf::LuaBehavior::Metadata>();
		// every script that ran must pack its state, or the record is incomplete
		if ( lua.packs.size() < lua.scripts ) return complex( "a script that does not say what it holds" );
		bool any = false;
		Writer values;
		for ( auto& pack : lua.packs ) {
			auto result = pack.pack();
			if ( !result.valid() ) return complex( "a script whose pack failed" );
			if ( result.return_count() == 0 ) { values.u8( 0 ); continue; }
			sol::object value = result.get<sol::object>();
			if ( value.get_type() == sol::type::lua_nil || value.get_type() == sol::type::none ) { values.u8( 0 ); continue; }
			values.u8( 1 );
			if ( !ext::lua::pack( value, values ) ) return complex( "a script that holds what a record cannot" );
			any = true;
		}
		if ( any ) { flags |= SCRIPTS; scripts.varint( lua.packs.size() ); scripts.bytes( values.data().data(), values.size() ); }
	}
#endif
	// properties changed since load, like a light switched off or a counter's value
	Writer properties;
	if ( const auto values = ::propertiesOf( entity ); !values.empty() ) { flags |= PROPERTIES; properties.bytes( values.bytes.data(), values.bytes.size() ); }
	{
		Payload payload;
		payload.writer = &sections;
		// changed links and pending sends, uf::io
		if ( uf::io::dirty( entity ) ) payload.write( uf::io::section(), [&]( Writer& writer ){ uf::io::pack( entity, writer ); } );
		entity.callHook( "record:Pack.%UID%", payload );
		if ( payload.refused ) return complex( "a behavior that holds what a record cannot" );
		if ( payload.written > 0 ) flags |= SECTIONS;
	}

	Capture capture;
	if ( flags == 0 ) { capture.kind = Kind::PRISTINE; return capture; }
	capture.kind = Kind::DIRTY;
	Writer out;
	out.u8( VERSION ); out.u8( flags );
	if ( flags & POSE ) out.bytes( pose.data().data(), pose.size() );
	if ( flags & SCALE ) out.vec3( entity.getComponent<pod::Transform<>>().scale );
	if ( flags & BODY ) out.bytes( motion.data().data(), motion.size() );
	if ( flags & SCRIPTS ) { out.varint( scripts.size() ); out.bytes( scripts.data().data(), scripts.size() ); }
	if ( flags & PROPERTIES ) { out.varint( properties.size() ); out.bytes( properties.data().data(), properties.size() ); }
	if ( flags & SECTIONS ) { out.varint( sections.size() ); out.bytes( sections.data().data(), sections.size() ); }
	capture.bytes = out.data();
	return capture;
}

bool uf::record::apply( uf::Object& entity, const uf::stl::vector<uint8_t>& bytes ) {
	const auto parsed = parse( bytes );
	if ( !parsed.ok ) return false;
	if ( entity.hasComponent<pod::Transform<>>() ) {
		auto& transform = entity.getComponent<pod::Transform<>>();
		if ( parsed.flags & POSE ) { transform.position = parsed.position; transform.orientation = parsed.orientation; }
		if ( parsed.flags & SCALE ) transform.scale = parsed.scale;
	}
	if ( ( parsed.flags & BODY ) && entity.hasComponent<pod::PhysicsBody>() ) {
		auto& body = entity.getComponent<pod::PhysicsBody>();
		uf::physics::setVelocity( body, parsed.velocity );
		uf::physics::setAngularVelocity( body, parsed.spin );
		if ( !parsed.awake ) body.activity.awake = false;
	}
	return true;
}

bool uf::record::ready( uf::Object& entity ) {
#if UF_USE_LUA
	if ( entity.hasComponent<uf::LuaBehavior::Metadata>() ) {
		auto& lua = entity.getComponent<uf::LuaBehavior::Metadata>();
		return lua.scripts > 0 && lua.packs.size() >= lua.scripts;
	}
#endif
	return true;
}

bool uf::record::settle( uf::Object& entity, const uf::stl::vector<uint8_t>& bytes ) {
	auto parsed = parse( bytes );
	if ( !parsed.ok ) return false;
#if UF_USE_LUA
	if ( parsed.flags & SCRIPTS ) {
		if ( !entity.hasComponent<uf::LuaBehavior::Metadata>() ) return false;
		auto& lua = entity.getComponent<uf::LuaBehavior::Metadata>();
		const uint64_t count = parsed.scripts.varint();
		for ( uint64_t i = 0; i < count && parsed.scripts.ok(); ++i ) {
			if ( parsed.scripts.u8() == 0 ) continue;
			sol::object value = ext::lua::unpack( parsed.scripts, sol::state_view( ext::lua::state ) );
			if ( i >= lua.packs.size() || !lua.packs[i].unpack.valid() ) continue;
			auto result = lua.packs[i].unpack( value );
			if ( !result.valid() ) { sol::error err = result; UF_MSG_ERROR( "{}", err.what() ); }
		}
	}
#endif
	// properties first, then the classes' own sections
	if ( parsed.flags & PROPERTIES ) {
		uf::description::Values values;
		values.bytes.resize( parsed.properties.remaining() );
		parsed.properties.bytes( values.bytes.data(), values.bytes.size() );
		for ( const auto& value : uf::description::valuesOf( values ) ) {
			if ( uf::description::paths( value.hash ).empty() ) continue; // property gone from this build
			if ( const auto why = uf::description::set( entity, value ); !why.empty() ) UF_MSG_WARNING( "{}: record not restored: {}", entity.getName(), why );
		}
	}
	if ( parsed.flags & SECTIONS ) {
		Payload payload;
		while ( parsed.sections.remaining() > 0 && parsed.sections.ok() ) {
			const uint32_t id = parsed.sections.u32();
			payload.sections.emplace_back( id, parsed.sections.window( (size_t) parsed.sections.varint() ) );
		}
		// its I/O, including mail sent to it while away
		for ( auto& [ id, reader ] : payload.sections ) if ( id == uf::io::section() ) { Reader copy = reader; uf::io::unpack( entity, copy ); }
		entity.callHook( "record:Unpack.%UID%", payload );
	}
	return true;
}

uf::stl::vector<uint8_t> uf::record::withSection( const uf::stl::vector<uint8_t>& bytes, uint32_t id, const uf::stl::vector<uint8_t>& section ) {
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
	if ( flags & SCRIPTS ) reader.skip( (size_t) reader.varint() );
	if ( flags & PROPERTIES ) reader.skip( (size_t) reader.varint() );
	const size_t head = reader.offset();
	uf::stl::vector<uint8_t> sections;
	if ( flags & SECTIONS ) { sections.resize( (size_t) reader.varint() ); reader.bytes( sections.data(), sections.size() ); }
	if ( !reader.ok() ) return bytes;
	out.u8( flags | SECTIONS );
	out.bytes( bytes.data() + 2, head - 2 );
	out.varint( sections.size() + added.size() );
	out.bytes( sections.data(), sections.size() );
	out.bytes( added.data().data(), added.size() );
	return out.data();
}
