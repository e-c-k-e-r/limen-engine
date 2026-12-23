#include <limen/engine/instantiator/instantiator.h>
#include <limen/engine/object/behavior.h>
#include <limen/engine/scene/scene.h>
#include <limen/utils/memory/unordered_set.h>
#include <assert.h>

namespace {
	std::mutex queueMutex;
	limen::stl::vector<limen::Entity*> queued; // taken out since the last collect
	// taken out before it: the frame they were taken out in may have recorded and submitted draws of their buffers, the one after waited for those and recorded without them (queueDeletion asks for a rebuild)
	limen::stl::vector<limen::Entity*> held;
	struct Registry {
		limen::instantiator::NamedTypes<limen::instantiator::Instantiator> objects;
		limen::stl::unordered_map<limen::stl::string, pod::Behavior> behaviors;
	};
	Registry& registry() { static auto* instance = new Registry; return *instance; }
}

size_t limen::instantiator::collect( bool everything ) {
	limen::stl::vector<limen::Entity*> freeing;
	{
		std::lock_guard<std::mutex> lock( ::queueMutex );
		freeing = std::move( ::held );
		::held = std::move( ::queued );
		::queued.clear();
		if ( everything ) { freeing.insert( freeing.end(), ::held.begin(), ::held.end() ); ::held.clear(); }
	}
	// an entity must not be freed twice, however it ended up in the queue twice
	{
		limen::stl::unordered_set<limen::Entity*> seen;
		seen.reserve( freeing.size() );
		freeing.erase( std::remove_if( freeing.begin(), freeing.end(), [&]( limen::Entity* p ){ return !seen.insert( p ).second; } ), freeing.end() );
	}

	// scenes last, told apart before any is freed (a second pass asked the freed ones)
	std::stable_partition( freeing.begin(), freeing.end(), []( limen::Entity* p ){ return !p->hasComponent<limen::SceneBehavior::State>(); } );
	for ( auto* p : freeing ) limen::instantiator::free( p );

	return freeing.size();
}

limen::Entity* limen::instantiator::alloc( size_t size ) {
#if LIMEN_MEMORYPOOL_INVALID_MALLOC
	limen::MemoryPool& memoryPool = limen::memory_pool::size( limen::Entity::memoryPool ) > 0 ? limen::Entity::memoryPool : limen::memory_pool::global;
	return (limen::Entity*) limen::memory_pool::alloc( memoryPool,  size );
#else
	limen::Entity* pointer = NULL;
	limen::MemoryPool* memoryPool = NULL;
	if ( limen::memory_pool::size( limen::Entity::memoryPool ) > 0 ) memoryPool = &limen::Entity::memoryPool;
	else if ( limen::memory_pool::size( limen::memory_pool::global ) > 0 ) memoryPool = &limen::memory_pool::global;

	if ( memoryPool ) pointer = (limen::Entity*) limen::memory_pool::alloc( *memoryPool,  size );
	else pointer = (limen::Entity*) limen::allocator::malloc_m( size );

	return pointer;
#endif
}
void limen::instantiator::free( limen::Entity* pointer ) {
	if ( !pointer ) return;
	if ( pointer->isValid() ) pointer->destroy();
	pointer->~Entity();
	limen::instantiator::release( pointer );
}
void limen::instantiator::release( limen::Entity* pointer ) {
	if ( !pointer ) return;
#if LIMEN_MEMORYPOOL_INVALID_FREE
	limen::MemoryPool& memoryPool = limen::memory_pool::size( limen::Entity::memoryPool ) > 0 ? limen::Entity::memoryPool : limen::memory_pool::global;
	limen::memory_pool::free( memoryPool,  (void*) pointer );
#else
	limen::MemoryPool* memoryPool = NULL;
	if ( limen::memory_pool::size( limen::Entity::memoryPool ) > 0 ) memoryPool = &limen::Entity::memoryPool;
	else if ( limen::memory_pool::size( limen::memory_pool::global ) > 0 ) memoryPool = &limen::memory_pool::global;

	if ( memoryPool ) limen::memory_pool::free( *memoryPool,  (void*) pointer );
	else limen::allocator::free_m( (void*) pointer );

#endif
}
bool limen::instantiator::valid( limen::Entity* pointer ) {
#if LIMEN_MEMORYPOOL_INVALID_FREE
	limen::MemoryPool& memoryPool = limen::memory_pool::size( limen::Entity::memoryPool ) > 0 ? limen::Entity::memoryPool : limen::memory_pool::global;
	return limen::memory_pool::exists( memoryPool,  pointer );
#else
	limen::MemoryPool* memoryPool = NULL;
	if ( limen::memory_pool::size( limen::Entity::memoryPool ) > 0 ) memoryPool = &limen::Entity::memoryPool;
	else if ( limen::memory_pool::size( limen::memory_pool::global ) > 0 ) memoryPool = &limen::memory_pool::global;

	return memoryPool ? limen::memory_pool::exists( *memoryPool,  pointer ) : pointer && pointer->isValid();
#endif
}

void limen::instantiator::registerBehavior( const limen::stl::string& name, const pod::Behavior& behavior ) {
	registry().behaviors[name] = behavior;
#if LIMEN_INSTANTIATOR_ANNOUNCE
	LIMEN_MSG_DEBUG_IN(Engine, "Registered behavior for {} | {}", name, behavior.type.name().str());
#endif
}
bool limen::instantiator::unregisterBehavior( const limen::stl::string& name ) {
	auto& behaviors = registry().behaviors;
	auto it = behaviors.find( name );
	if ( it == behaviors.end() ) return false;
	const pod::Behavior behavior = it->second;
	behaviors.erase( it );

	// live entities holding it let it go first, so a later module unload cannot leave their behavior pointers dangling
	for ( auto* scene : limen::scene::scenes ) if ( scene ) {
		scene->process( [&]( limen::Entity* entity ) {
			for ( const auto& attached : entity->getBehaviors() ) {
				if ( attached.type != behavior.type ) continue;
				pod::Behavior copy = attached;
				if ( copy.destroy ) copy.destroy( *entity );
				break;
			}
			pod::Behavior key;
			key.type = behavior.type;
			entity->removeBehavior( key );
		} );
	}
	return true;
}
void limen::instantiator::registerBinding( const limen::stl::string& object, const limen::stl::string& behavior ) {
	auto& instantiator = limen::instantiator::objectOf( object );
	instantiator.behaviors.emplace_back( behavior );

#if LIMEN_INSTANTIATOR_ANNOUNCE
	LIMEN_MSG_DEBUG_IN(Engine, "Registered binding: {} and {}: {}", object, behavior, instantiator.behaviors.size());
#endif
}
bool limen::instantiator::unregisterBinding( const limen::stl::string& object, const limen::stl::string& behavior ) {
	auto& objects = registry().objects;
	if ( !objects.has( object, false ) ) return false;
	auto& instantiator = objects.get( object );
	const size_t before = instantiator.behaviors.size();
	instantiator.behaviors.erase( std::remove( instantiator.behaviors.begin(), instantiator.behaviors.end(), behavior ), instantiator.behaviors.end() );
	return instantiator.behaviors.size() != before;
}
bool limen::instantiator::unregisterObject( const limen::stl::string& name ) {
	return registry().objects.remove( name );
}

void limen::instantiator::addObject( TYPE_INDEX_T type, const limen::stl::string& name, const limen::instantiator::Instantiator& instantiator ) {
	registry().objects.addByType( type, name, instantiator );
}
bool limen::instantiator::hasObject( const limen::stl::string& name, bool byName ) {
	return registry().objects.has( name, byName );
}
bool limen::instantiator::objectBehaviors( const limen::stl::string& name, limen::stl::vector<limen::stl::string>& out ) {
	auto& objects = registry().objects;
	if ( !objects.has( name, false ) ) return false;
	out = objects.get( name ).behaviors;
	return true;
}
const pod::Behavior* limen::instantiator::behaviorOf( const limen::stl::string& name ) {
	auto& behaviors = registry().behaviors;
	auto it = behaviors.find( name );
	return it == behaviors.end() ? nullptr : &it->second;
}
limen::stl::string limen::instantiator::behaviorNameOf( const pod::Behavior* behavior ) {
	for ( const auto& [ name, registered ] : registry().behaviors ) if ( &registered == behavior ) return name;
	return "";
}
size_t limen::instantiator::behaviorCount() {
	return registry().behaviors.size();
}
limen::instantiator::Instantiator& limen::instantiator::objectOf( TYPE_INDEX_T type ) {
	return registry().objects.getByType( type );
}
limen::instantiator::Instantiator& limen::instantiator::objectOf( const limen::stl::string& name ) {
	return registry().objects.get( name );
}

limen::Entity& limen::instantiator::instantiate( const limen::stl::string& name ) {
	if ( !limen::instantiator::hasObject( name ) ) {
		auto& object = limen::instantiator::instantiate<limen::Object>();
		return *((limen::Entity*) &object);
	}
	auto& instantiator = limen::instantiator::objectOf( name );
	auto& entity = *instantiator.function();
	attach( name, entity );
	return entity;
}

void LIMEN_API limen::instantiator::queueDeletion( limen::Entity& entity ) {
	std::lock_guard<std::mutex> lock( ::queueMutex );
	::queued.emplace_back( &entity );
}

void limen::instantiator::attach( const limen::stl::string& name, limen::Entity& entity ) {
	// was actually a behavior name, single attach
	if ( !limen::instantiator::hasObject( name, false ) ) {
		const auto* behavior = limen::instantiator::behaviorOf( name );
		if ( !behavior ) return;
	#if LIMEN_INSTANTIATOR_ANNOUNCE
		LIMEN_MSG_DEBUG_IN(Engine, "Attaching {} | {} to {}", name, behavior->type.name().str(), entity.name());
	#endif
		entity.addBehavior( *behavior );
		return;
	}
	auto& instantiator = limen::instantiator::objectOf( name );
	for ( auto& each : instantiator.behaviors ) {
		const auto* behavior = limen::instantiator::behaviorOf( each );
		if ( !behavior ) continue;
	#if LIMEN_INSTANTIATOR_ANNOUNCE
		LIMEN_MSG_DEBUG_IN(Engine, "Attaching {} | {} to {}", each, behavior->type.name().str(), entity.name());
	#endif
		entity.addBehavior( *behavior );
	}
}

void limen::instantiator::detach( const limen::stl::string& name, limen::Entity& entity ) {
	// was actually a behavior name, single attach
	if ( !limen::instantiator::hasObject( name, false ) ) {
		const auto* behavior = limen::instantiator::behaviorOf( name );
		if ( !behavior ) return;
		entity.removeBehavior( *behavior );
		return;
	}
	auto& instantiator = limen::instantiator::objectOf( name );
	for ( auto& each : instantiator.behaviors ) {
		const auto* behavior = limen::instantiator::behaviorOf( each );
		if ( behavior ) entity.removeBehavior( *behavior );
	}
}