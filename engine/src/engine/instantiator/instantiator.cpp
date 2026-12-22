#include <uf/engine/instantiator/instantiator.h>
#include <uf/engine/object/behavior.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/memory/unordered_set.h>
#include <assert.h>

namespace {
	std::mutex queueMutex;
	uf::stl::vector<uf::Entity*> queued; // taken out since the last collect
	// taken out before it: the frame they were taken out in may have recorded and submitted draws of their buffers, the one after waited for those and recorded without them (queueDeletion asks for a rebuild)
	uf::stl::vector<uf::Entity*> held;
	struct Registry {
		uf::instantiator::NamedTypes<uf::instantiator::Instantiator> objects;
		uf::stl::unordered_map<uf::stl::string, pod::Behavior> behaviors;
	};
	Registry& registry() { static auto* instance = new Registry; return *instance; }
}

size_t uf::instantiator::collect( bool everything ) {
	uf::stl::vector<uf::Entity*> freeing;
	{
		std::lock_guard<std::mutex> lock( ::queueMutex );
		freeing = std::move( ::held );
		::held = std::move( ::queued );
		::queued.clear();
		if ( everything ) { freeing.insert( freeing.end(), ::held.begin(), ::held.end() ); ::held.clear(); }
	}
	// an entity must not be freed twice, however it ended up in the queue twice
	{
		uf::stl::unordered_set<uf::Entity*> seen;
		seen.reserve( freeing.size() );
		freeing.erase( std::remove_if( freeing.begin(), freeing.end(), [&]( uf::Entity* p ){ return !seen.insert( p ).second; } ), freeing.end() );
	}

	// scenes last, told apart before any is freed (a second pass asked the freed ones)
	std::stable_partition( freeing.begin(), freeing.end(), []( uf::Entity* p ){ return !p->hasComponent<uf::SceneBehavior::Metadata>(); } );
	for ( auto* p : freeing ) uf::instantiator::free( p );

	return freeing.size();
}

uf::Entity* uf::instantiator::alloc( size_t size ) {
#if UF_MEMORYPOOL_INVALID_MALLOC
	uf::MemoryPool& memoryPool = uf::Entity::memoryPool.size() > 0 ? uf::Entity::memoryPool : uf::memory_pool::global;
	return (uf::Entity*) memoryPool.alloc( size );
#else
	uf::Entity* pointer = NULL;
	uf::MemoryPool* memoryPool = NULL;
	if ( uf::Entity::memoryPool.size() > 0 ) memoryPool = &uf::Entity::memoryPool;
	else if ( uf::memory_pool::global.size() > 0 ) memoryPool = &uf::memory_pool::global;

	if ( memoryPool ) pointer = (uf::Entity*) memoryPool->alloc( size );
	else pointer = (uf::Entity*) uf::allocator::malloc_m( size );

	return pointer;
#endif
}
void uf::instantiator::free( uf::Entity* pointer ) {
	if ( !pointer ) return;
	if ( pointer->isValid() ) pointer->destroy();
	pointer->~Entity();
	uf::instantiator::release( pointer );
}
void uf::instantiator::release( uf::Entity* pointer ) {
	if ( !pointer ) return;
#if UF_MEMORYPOOL_INVALID_FREE
	uf::MemoryPool& memoryPool = uf::Entity::memoryPool.size() > 0 ? uf::Entity::memoryPool : uf::memory_pool::global;
	memoryPool.free( (void*) pointer );
#else
	uf::MemoryPool* memoryPool = NULL;
	if ( uf::Entity::memoryPool.size() > 0 ) memoryPool = &uf::Entity::memoryPool;
	else if ( uf::memory_pool::global.size() > 0 ) memoryPool = &uf::memory_pool::global;

	if ( memoryPool ) memoryPool->free( (void*) pointer );
	else uf::allocator::free_m( (void*) pointer );

#endif
}
bool uf::instantiator::valid( uf::Entity* pointer ) {
#if UF_MEMORYPOOL_INVALID_FREE
	uf::MemoryPool& memoryPool = uf::Entity::memoryPool.size() > 0 ? uf::Entity::memoryPool : uf::memory_pool::global;
	return memoryPool.exists( pointer );
#else
	uf::MemoryPool* memoryPool = NULL;
	if ( uf::Entity::memoryPool.size() > 0 ) memoryPool = &uf::Entity::memoryPool;
	else if ( uf::memory_pool::global.size() > 0 ) memoryPool = &uf::memory_pool::global;

	return memoryPool ? memoryPool->exists( pointer ) : pointer && pointer->isValid();
#endif
}

void uf::instantiator::registerBehavior( const uf::stl::string& name, const pod::Behavior& behavior ) {
	registry().behaviors[name] = behavior;
#if UF_INSTANTIATOR_ANNOUNCE
	UF_MSG_DEBUG_IN(Engine, "Registered behavior for {} | {}", name, behavior.type.name().str());
#endif
}
void uf::instantiator::registerBinding( const uf::stl::string& object, const uf::stl::string& behavior ) {
	auto& instantiator = uf::instantiator::objectOf( object );
	instantiator.behaviors.emplace_back( behavior );

#if UF_INSTANTIATOR_ANNOUNCE
	UF_MSG_DEBUG_IN(Engine, "Registered binding: {} and {}: {}", object, behavior, instantiator.behaviors.size());
#endif
}

void uf::instantiator::addObject( TYPE_INDEX_T type, const uf::stl::string& name, const uf::instantiator::Instantiator& instantiator ) {
	registry().objects.addByType( type, name, instantiator );
}
bool uf::instantiator::hasObject( const uf::stl::string& name, bool byName ) {
	return registry().objects.has( name, byName );
}
bool uf::instantiator::objectBehaviors( const uf::stl::string& name, uf::stl::vector<uf::stl::string>& out ) {
	auto& objects = registry().objects;
	if ( !objects.has( name, false ) ) return false;
	out = objects.get( name ).behaviors;
	return true;
}
const pod::Behavior* uf::instantiator::behaviorOf( const uf::stl::string& name ) {
	auto& behaviors = registry().behaviors;
	auto it = behaviors.find( name );
	return it == behaviors.end() ? nullptr : &it->second;
}
uf::stl::string uf::instantiator::behaviorNameOf( const pod::Behavior* behavior ) {
	for ( const auto& [ name, registered ] : registry().behaviors ) if ( &registered == behavior ) return name;
	return "";
}
size_t uf::instantiator::behaviorCount() {
	return registry().behaviors.size();
}
uf::instantiator::Instantiator& uf::instantiator::objectOf( TYPE_INDEX_T type ) {
	return registry().objects.getByType( type );
}
uf::instantiator::Instantiator& uf::instantiator::objectOf( const uf::stl::string& name ) {
	return registry().objects.get( name );
}

uf::Entity& uf::instantiator::instantiate( const uf::stl::string& name ) {
	if ( !uf::instantiator::hasObject( name ) ) {
		auto& object = uf::instantiator::instantiate<uf::Object>();
		return *((uf::Entity*) &object);
	}
	auto& instantiator = uf::instantiator::objectOf( name );
	auto& entity = *instantiator.function();
	attach( name, entity );
	return entity;
}

void UF_API uf::instantiator::queueDeletion( uf::Entity& entity ) {
	std::lock_guard<std::mutex> lock( ::queueMutex );
	::queued.emplace_back( &entity );
}

void uf::instantiator::attach( const uf::stl::string& name, uf::Entity& entity ) {
	// was actually a behavior name, single attach
	if ( !uf::instantiator::hasObject( name, false ) ) {
		const auto* behavior = uf::instantiator::behaviorOf( name );
		if ( !behavior ) return;
	#if UF_INSTANTIATOR_ANNOUNCE
		UF_MSG_DEBUG_IN(Engine, "Attaching {} | {} to {}", name, behavior->type.name().str(), entity.name());
	#endif
		entity.addBehavior( *behavior );
		return;
	}
	auto& instantiator = uf::instantiator::objectOf( name );
	for ( auto& each : instantiator.behaviors ) {
		const auto* behavior = uf::instantiator::behaviorOf( each );
		if ( !behavior ) continue;
	#if UF_INSTANTIATOR_ANNOUNCE
		UF_MSG_DEBUG_IN(Engine, "Attaching {} | {} to {}", each, behavior->type.name().str(), entity.name());
	#endif
		entity.addBehavior( *behavior );
	}
}

void uf::instantiator::detach( const uf::stl::string& name, uf::Entity& entity ) {
	// was actually a behavior name, single attach
	if ( !uf::instantiator::hasObject( name, false ) ) {
		const auto* behavior = uf::instantiator::behaviorOf( name );
		if ( !behavior ) return;
		entity.removeBehavior( *behavior );
		return;
	}
	auto& instantiator = uf::instantiator::objectOf( name );
	for ( auto& each : instantiator.behaviors ) {
		const auto* behavior = uf::instantiator::behaviorOf( each );
		if ( behavior ) entity.removeBehavior( *behavior );
	}
}