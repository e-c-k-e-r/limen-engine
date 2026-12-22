#include <uf/engine/object/object.h>
#include <uf/engine/record/entity.h>
#include <uf/engine/object/behavior.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/asset/asset.h>
#include <uf/engine/asset/pack.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/property/property.h>
#include <uf/engine/description/description.h>
#include <uf/utils/thread/thread.h>
#include <uf/utils/time/time.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/memory/unordered_set.h>
#include <uf/utils/memory/unordered_map.h>
#include <mutex>

/*
namespace {
	uf::Object null;
}
*/

uf::Timer<long long> uf::Object::timer(false);
bool uf::Object::assertionLoad = true;
bool uf::Object::deferLazyCalls = true;

uf::Entity::Entity() UF_BEHAVIOR_ENTITY_CPP_ATTACH(uf::Object)
namespace {
	// a member's text, "" if absent or not a string; a const lookup of a missing key asserts
	uf::stl::string textAt( const ext::json::Value& json, const char* key ) { return ext::json::isObject( json ) && json.contains( key ) && json[key].is_string() ? json[key].get<uf::stl::string>() : uf::stl::string(); }
}
void uf::Object::queueDeletion() {
	// once is enough, destroying a parent queues its children and scripts may destroy them twice
	{
		auto& metadata = this->getComponent<uf::ObjectBehavior::Metadata>();
		if ( metadata.system.markedForDeletion ) return;
		metadata.system.markedForDeletion = true;
	}
	// hidden from lookups now, even by a uid held since a frame drew it; freed a frame later
	this->hideUid();
	uf::scene::invalidateGraphs();
	uf::renderer::states::rebuild = true;

	uf::graph::release( *this );
	uf::record::taken( *this ); // a placed one: its scene records it as removed

	auto children = this->getChildren();
	for ( uf::Entity* kv : children ) ((uf::Object*) kv)->queueDeletion();

	if ( this->hasParent() ) this->getParent().removeChild(*this);

	uf::instantiator::queueDeletion( *this );
	// stops colliding now, not when the GC frees it
	uf::physics::queueDestroy( *this );
	// dispatch deletion hooks
	this->callHook("entity:Destroy.%UID%");
	this->mute(); // out of the game: it hears nothing said to everyone while it waits to be freed
}

size_t uf::Object::addHook( const uf::stl::string& name, const pod::Hook::function_t& function, const pod::Hook::Type& type ) {
	const uf::Hooks::name_t hashed = this->formatHookName( name );
	return this->globalHook( name, hashed, this->bindHook( hashed, uf::hooks.addHook( hashed, function, type ) ) );
}
size_t uf::Object::bindHook( size_t name, size_t id ) {
	if ( id ) this->getComponent<uf::ObjectBehavior::Metadata>().hooks.bound[name].emplace_back( id );
	return id;
}
size_t uf::Object::globalHook( const uf::stl::string& name, const uf::Hooks::name_t& hashed, size_t id ) {
	if ( !id || name.ends_with( "%UID%" ) || name.ends_with( "%P-UID%" ) ) return id;
	auto& hooks = this->getComponent<uf::ObjectBehavior::Metadata>().hooks;
	hooks.global.insert( hashed );
	if ( hooks.muted ) uf::hooks.mute( hashed, id, true );
	return id;
}
void uf::Object::unhook() {
	if ( !this->hasComponent<uf::ObjectBehavior::Metadata>() ) return;
	auto& hooks = this->getComponent<uf::ObjectBehavior::Metadata>().hooks;
	for ( auto& [ name, ids ] : hooks.bound ) for ( auto id : ids ) uf::hooks.removeHook( name, id );
	hooks.bound.clear();
	hooks.global.clear();
}
void uf::Object::mute( bool muted ) {
	if ( !this->hasComponent<uf::ObjectBehavior::Metadata>() ) return;
	auto& hooks = this->getComponent<uf::ObjectBehavior::Metadata>().hooks;
	if ( hooks.muted == muted ) return;
	hooks.muted = muted;
	// listed first: a notification said again as it is heard may bind hooks
	uf::stl::vector<std::pair<uf::Hooks::name_t, size_t>> each;
	for ( const auto& name : hooks.global ) if ( const auto found = hooks.bound.find( name ); found != hooks.bound.end() ) for ( auto id : found->second ) each.emplace_back( name, id );
	for ( const auto& [ name, id ] : each ) uf::hooks.mute( name, id, muted );
}

bool uf::Object::load( const uf::stl::string& f, bool inheritRoot ) {
	uf::stl::string root = "";
	if ( inheritRoot && this->hasParent() ) root = this->getParent<uf::Object>().getComponent<uf::ObjectBehavior::Metadata>().system.root;
	const auto* description = uf::description::load( uf::io::resolveURI( f, root ) );
	return description && this->load( *description );
}

// rereads its file: changed values are set and their behaviors apply them
bool uf::Object::reload() {
	auto& metadata = this->getComponent<uf::ObjectBehavior::Metadata>();
	if ( metadata.system.filename == "" ) return false;
	const auto* description = uf::description::load( metadata.system.filename );
	if ( !description ) return false;
	uf::description::reload( *this, *description );
	return true;
}

bool uf::Object::load( const uf::Serializer& json ) {
	const auto source = ::textAt( json, "source" ), root = ::textAt( json, "root" );
	return this->load( std::make_shared<const uf::description::Description>( uf::description::fromJson( json, source, root ) ), { .root = root } );
}
uf::Object& uf::Object::createChild( bool initialize ) {
	auto& entity = uf::instantiator::instantiate("Object");
	this->addChild( entity );
	return entity;
}

uf::Object& uf::Object::loadChild( const uf::stl::string& f, bool initialize ) {
	auto& metadata = this->getComponent<uf::ObjectBehavior::Metadata>();
	const uf::stl::string filename = uf::io::resolveURI( f, metadata.system.root );
	if ( const auto* description = uf::description::load( filename ) ) return this->makeChild( *description, initialize );
	if ( !uf::Object::assertionLoad ) {
		UF_MSG_ERROR("assertionLoad is unset, loading empty entity");
	} else {
		UF_EXCEPTION("Failed to load file: {}", filename);
	}
	return this->makeChild( std::make_shared<const uf::description::Description>(), initialize );
}
uf::Object& uf::Object::loadChild( const uf::Serializer& json, bool initialize ) {
	const auto source = ::textAt( json, "source" );
	auto root = ::textAt( json, "root" );
	if ( root.empty() && source.empty() ) root = this->getComponent<uf::ObjectBehavior::Metadata>().system.root; // code-built: resolve from its parent's root
	return this->makeChild( std::make_shared<const uf::description::Description>( uf::description::fromJson( json, source, root ) ), initialize );
}
uf::Object& uf::Object::makeChild( const uf::description::Description& description, bool initialize ) {
	return this->makeChild( std::shared_ptr<const uf::description::Description>( std::shared_ptr<const uf::description::Description>(), &description ), initialize );
}
uf::Object& uf::Object::makeChild( std::shared_ptr<const uf::description::Description> description, bool initialize ) {
	auto type = description->typed();
	if ( type == "" ) type = "Object";
	uf::Entity& entity = uf::instantiator::instantiate( type );
	uf::Object& object = entity.as<uf::Object>();
	this->addChild( entity );
	if ( description->ignored() ) return object;
	const auto root = this->getComponent<uf::ObjectBehavior::Metadata>().system.root;
	if ( !object.load( std::move( description ), { .root = root } ) ) {
		if ( !uf::Object::assertionLoad ) {
			UF_MSG_ERROR("assertionLoad is unset, loading empty entity");
			entity.getComponent<uf::ObjectBehavior::Metadata>().system.invalid = true;
		} else {
			UF_EXCEPTION("Failed to make {}", object.getName());
		}
	}
	if ( initialize ) entity.initialize();
	return object;
}
uf::Object* uf::Object::loadChildPointer( const uf::stl::string& f, bool initialize ) {
	uf::Object* pointer = &this->loadChild(f, initialize);
	return pointer;
//	return pointer != &::null ? pointer : NULL;
}
uf::Object* uf::Object::loadChildPointer( const uf::Serializer& json, bool initialize ) {
	uf::Object* pointer = &this->loadChild(json, initialize);
	return pointer;
//	return pointer != &::null ? pointer : NULL;
}
size_t uf::Object::loadChildUid( const uf::stl::string& f, bool initialize ) {
	uf::Object* pointer = this->loadChildPointer(f, initialize);
	return pointer ? pointer->getUid() : 0;
}
size_t uf::Object::loadChildUid( const uf::Serializer& json, bool initialize ) {
	uf::Object* pointer = this->loadChildPointer(json, initialize);
	return pointer ? pointer->getUid() : 0;
}

uf::stl::string uf::Object::resolveURI( const uf::stl::string& filename, const uf::stl::string& root  ) {
	return uf::io::resolveURI( filename, root == "" ? this->getComponent<uf::ObjectBehavior::Metadata>().system.root : root );
}

uf::asset::Payload uf::Object::resolveToPayload( const uf::stl::string& filename, const uf::stl::string& mime ) {
	auto payload = uf::asset::resolveToPayload( uf::asset::readable( this->resolveURI( filename ) ), mime );
	payload.uri = filename;
	payload.object = this->resolvable<>();
	if ( payload.type == uf::asset::Type::GRAPH ) uf::property::get( uf::scene::getCurrentScene(), "light.lightmaps", payload.sceneLightmaps );
	return payload;
}


/*
uf::stl::string uf::string::toString( const uf::Object& object ) {
	return FMT_FORMAT("{} ({}): {}", object.getName(), object.getUid(), (void*) &object);
}
*/