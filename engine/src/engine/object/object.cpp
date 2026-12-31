#include <limen/engine/object/object.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/object/behavior.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/asset/asset.h>
#include <limen/engine/asset/pack.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/property/property.h>
#include <limen/engine/description/description.h>
#include <limen/utils/thread/thread.h>
#include <limen/utils/time/time.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/memory/unordered_set.h>
#include <limen/utils/memory/unordered_map.h>
#include <mutex>

/*
namespace {
	limen::Object null;
}
*/

pod::Timer<long long> limen::Object::timer(false);
bool limen::Object::assertionLoad = true;
bool limen::Object::deferLazyCalls = true;

limen::Entity::Entity() LIMEN_BEHAVIOR_ENTITY_CPP_ATTACH(limen::Object)
namespace {
	// a member's text, "" if absent or not a string; a const lookup of a missing key asserts
	limen::stl::string textAt( const ext::json::Value& json, const char* key ) { return ext::json::isObject( json ) && json.contains( key ) && json[key].is_string() ? json[key].get<limen::stl::string>() : limen::stl::string(); }
}
void limen::Object::queueDeletion() {
	// once is enough, destroying a parent queues its children and scripts may destroy them twice
	{
		auto& metadata = this->getComponent<limen::ObjectBehavior::State>();
		if ( metadata.system.markedForDeletion ) return;
		metadata.system.markedForDeletion = true;
	}
	// hidden from lookups now, even by a uid held since a frame drew it; freed a frame later
	this->hideUid();
	limen::scene::invalidateGraphs();
	// (what it drew of a graph its release lets go, asking for the renderer's record again; one that renders by its behaviours asks here)
	if ( !this->getGraph().render.empty() ) limen::renderer::states::rebuild = true;

	limen::graph::release( *this );
	limen::record::taken( *this ); // a placed one: its scene records it as removed

	auto children = this->getChildren();
	for ( limen::Entity* kv : children ) ((limen::Object*) kv)->queueDeletion();

	if ( this->hasParent() ) this->getParent().removeChild(*this);

	limen::instantiator::queueDeletion( *this );
	// stops colliding now, not when the GC frees it
	limen::physics::queueDestroy( *this );
	// dispatch deletion hooks
	this->callHook("entity:Destroy.%UID%");
	this->mute(); // out of the game: it hears nothing said to everyone while it waits to be freed
}

size_t limen::Object::addHook( const limen::stl::string& name, const pod::Hook::function_t& function, const pod::Hook::Type& type ) {
	const limen::hook::name_t hashed = this->formatHookName( name );
	return this->globalHook( name, hashed, this->bindHook( hashed, limen::hook::add( hashed, function, type ) ) );
}
size_t limen::Object::bindHook( size_t name, size_t id ) {
	if ( id ) this->getComponent<limen::ObjectBehavior::State>().hooks.bound[name].emplace_back( id );
	return id;
}
size_t limen::Object::globalHook( const limen::stl::string& name, const limen::hook::name_t& hashed, size_t id ) {
	if ( !id || name.ends_with( "%UID%" ) || name.ends_with( "%P-UID%" ) ) return id;
	auto& hooks = this->getComponent<limen::ObjectBehavior::State>().hooks;
	hooks.global.insert( hashed );
	if ( hooks.muted ) limen::hook::mute( hashed, id, true );
	return id;
}
void limen::Object::unhook() {
	if ( !this->hasComponent<limen::ObjectBehavior::State>() ) return;
	auto& hooks = this->getComponent<limen::ObjectBehavior::State>().hooks;
	for ( auto& [ name, ids ] : hooks.bound ) for ( auto id : ids ) limen::hook::remove( name, id );
	hooks.bound.clear();
	hooks.global.clear();
}
void limen::Object::mute( bool muted ) {
	if ( !this->hasComponent<limen::ObjectBehavior::State>() ) return;
	auto& hooks = this->getComponent<limen::ObjectBehavior::State>().hooks;
	if ( hooks.muted == muted ) return;
	hooks.muted = muted;
	// listed first: a notification said again as it is heard may bind hooks
	limen::stl::vector<std::pair<limen::hook::name_t, size_t>> each;
	for ( const auto& name : hooks.global ) if ( const auto found = hooks.bound.find( name ); found != hooks.bound.end() ) for ( auto id : found->second ) each.emplace_back( name, id );
	for ( const auto& [ name, id ] : each ) limen::hook::mute( name, id, muted );
}

bool limen::Object::load( const limen::stl::string& f, bool inheritRoot ) {
	limen::stl::string root = "";
	if ( inheritRoot && this->hasParent() ) root = this->getParent<limen::Object>().getComponent<limen::ObjectBehavior::State>().system.root;
	const auto* description = limen::description::load( limen::io::resolveURI( f, root ) );
	return description && this->load( *description );
}

// rereads its file: changed values are set and their behaviors apply them
bool limen::Object::reload() {
	auto& metadata = this->getComponent<limen::ObjectBehavior::State>();
	if ( metadata.system.filename == "" ) return false;
	const auto* description = limen::description::load( metadata.system.filename );
	if ( !description ) return false;
	limen::description::reload( *this, *description );
	return true;
}

bool limen::Object::load( const ext::json::Value& json ) {
	const auto source = ::textAt( json, "source" ), root = ::textAt( json, "root" );
	return this->load( std::make_shared<const limen::description::Description>( limen::description::fromJson( json, source, root ) ), { .root = root } );
}
limen::Object& limen::Object::createChild( bool initialize ) {
	auto& entity = limen::instantiator::instantiate("Object");
	this->addChild( entity );
	return entity;
}

limen::Object& limen::Object::loadChild( const limen::stl::string& f, bool initialize ) {
	auto& metadata = this->getComponent<limen::ObjectBehavior::State>();
	const limen::stl::string filename = limen::io::resolveURI( f, metadata.system.root );
	if ( const auto* description = limen::description::load( filename ) ) return this->makeChild( *description, initialize );
	if ( !limen::Object::assertionLoad ) {
		LIMEN_MSG_ERROR("assertionLoad is unset, loading empty entity");
	} else {
		LIMEN_EXCEPTION("Failed to load file: {}", filename);
	}
	return this->makeChild( std::make_shared<const limen::description::Description>(), initialize );
}
limen::Object& limen::Object::loadChild( const ext::json::Value& json, bool initialize ) {
	const auto source = ::textAt( json, "source" );
	auto root = ::textAt( json, "root" );
	if ( root.empty() && source.empty() ) root = this->getComponent<limen::ObjectBehavior::State>().system.root; // code-built: resolve from its parent's root
	return this->makeChild( std::make_shared<const limen::description::Description>( limen::description::fromJson( json, source, root ) ), initialize );
}
limen::Object& limen::Object::makeChild( const limen::description::Description& description, bool initialize ) {
	return this->makeChild( std::shared_ptr<const limen::description::Description>( std::shared_ptr<const limen::description::Description>(), &description ), initialize );
}
limen::Object& limen::Object::makeChild( std::shared_ptr<const limen::description::Description> description, bool initialize ) {
	auto type = description->typed();
	if ( type == "" ) type = "Object";
	limen::Entity& entity = limen::instantiator::instantiate( type );
	limen::Object& object = entity.as<limen::Object>();
	this->addChild( entity );
	if ( description->ignored() ) return object;
	const auto root = this->getComponent<limen::ObjectBehavior::State>().system.root;
	if ( !object.load( std::move( description ), { .root = root } ) ) {
		if ( !limen::Object::assertionLoad ) {
			LIMEN_MSG_ERROR("assertionLoad is unset, loading empty entity");
			entity.getComponent<limen::ObjectBehavior::State>().system.invalid = true;
		} else {
			LIMEN_EXCEPTION("Failed to make {}", object.name());
		}
	}
	if ( initialize ) entity.initialize();
	return object;
}
limen::Object* limen::Object::loadChildPointer( const limen::stl::string& f, bool initialize ) {
	limen::Object* pointer = &this->loadChild(f, initialize);
	return pointer;
//	return pointer != &::null ? pointer : NULL;
}
limen::Object* limen::Object::loadChildPointer( const ext::json::Value& json, bool initialize ) {
	limen::Object* pointer = &this->loadChild(json, initialize);
	return pointer;
//	return pointer != &::null ? pointer : NULL;
}
size_t limen::Object::loadChildUid( const limen::stl::string& f, bool initialize ) {
	limen::Object* pointer = this->loadChildPointer(f, initialize);
	return pointer ? pointer->uid() : 0;
}
size_t limen::Object::loadChildUid( const ext::json::Value& json, bool initialize ) {
	limen::Object* pointer = this->loadChildPointer(json, initialize);
	return pointer ? pointer->uid() : 0;
}

limen::stl::string limen::Object::resolveURI( const limen::stl::string& filename, const limen::stl::string& root  ) {
	return limen::io::resolveURI( filename, root == "" ? this->getComponent<limen::ObjectBehavior::State>().system.root : root );
}

limen::asset::Payload limen::Object::resolveToPayload( const limen::stl::string& filename, const limen::stl::string& mime ) {
	auto payload = limen::asset::resolveToPayload( limen::asset::readable( this->resolveURI( filename ) ), mime );
	payload.uri = filename;
	payload.object = this->resolvable<>();
	if ( payload.type == limen::asset::Type::GRAPH ) limen::property::get( limen::scene::current(), "light.lightmaps", payload.sceneLightmaps );
	return payload;
}


/*
limen::stl::string limen::string::toString( const limen::Object& object ) {
	return FMT_FORMAT("{} ({}): {}", object.name(), object.uid(), (void*) &object);
}
*/