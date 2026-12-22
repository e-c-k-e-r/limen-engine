#include <limen/engine/entity/entity.h>

#include <limen/engine/scene/scene.h>
#include <limen/engine/instantiator/instantiator.h>
#include <limen/utils/io/fmt.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/memory/unordered_map.h>

#include <shared_mutex>

namespace {
	// uid -> entity, never destroyed since entities are freed in static destruction
	struct UidIndex {
		std::shared_mutex mutex;
		limen::stl::unordered_map<size_t, limen::Entity*> map;
	};
	UidIndex& uidIndex() {
		static UidIndex* index = new UidIndex;
		return *index;
	}
}

limen::Entity limen::Entity::null;
std::size_t limen::Entity::uids = 0;
limen::MemoryPool limen::Entity::memoryPool;
limen::Entity::~Entity(){
	this->destroy();
}
bool limen::Entity::isValid() const {
	if ( (uintptr_t)(this) == 0x0 ) return false; // technically this == NULL is UB
	return (0 < this->m_uid && this->m_uid <= limen::Entity::uids);
}
bool limen::Entity::operator==( const limen::Entity& e ) const {
	return this == &e;
}
void limen::Entity::setUid() {
	limen::scene::invalidateGraphs();
	auto& index = uidIndex();
	std::unique_lock lock( index.mutex );
	if ( this->m_uid ) index.map.erase( this->m_uid );
	this->m_uid = ++limen::Entity::uids;
	index.map[this->m_uid] = this;
}
void limen::Entity::unsetUid() {
	limen::scene::invalidateGraphs();
	if ( !this->m_uid ) return;
	auto& index = uidIndex();
	std::unique_lock lock( index.mutex );
	index.map.erase( this->m_uid );
	this->m_uid = 0;
}
void limen::Entity::hideUid() {
	if ( !this->m_uid ) return;
	auto& index = uidIndex();
	std::unique_lock lock( index.mutex );
	auto it = index.map.find( this->m_uid );
	if ( it != index.map.end() && it->second == this ) index.map.erase( it );
}
limen::Entity* limen::Entity::find( size_t uid ) {
	if ( !uid ) return NULL;
	auto& index = uidIndex();
	std::shared_lock lock( index.mutex );
	auto it = index.map.find( uid );
	return it != index.map.end() ? it->second : NULL;
}
bool limen::Entity::alive( const limen::Entity* pointer, size_t uid ) {
	return pointer && uid && limen::Entity::find( uid ) == pointer;
}
bool limen::Entity::hasParent() const {
	return this->m_parent;
}
void limen::Entity::setParent() {
	this->m_parent = NULL;
}
void limen::Entity::setParent( limen::Entity& parent ) {
	this->m_parent = &parent == &limen::Entity::null ? NULL : &parent;
}
limen::Entity& limen::Entity::addChild( limen::Entity& child ) {
	this->m_children.emplace_back(&child);
	child.setParent(*this);
	return child;
}
void limen::Entity::addChild( limen::Entity* child ) {
	if ( !child ) return;
	this->m_children.emplace_back(child);
	child->setParent(*this);
}
void limen::Entity::removeChild( limen::Entity& child ) {
	auto it = std::find( this->m_children.begin(), this->m_children.end(), &child );
	if ( it == this->m_children.end() ) return;
	this->m_children.erase(it);
	child.setParent();
}
void limen::Entity::moveChild( limen::Entity& child ) {
	if ( !child.m_parent ) return;
	limen::Entity& parent = *child.m_parent;
	parent.removeChild( child );
	this->addChild( child );
}
limen::Entity::container_t& limen::Entity::getChildren() {
	return this->m_children;
}
const limen::Entity::container_t& limen::Entity::getChildren() const {
	return this->m_children;
}
const limen::stl::string& limen::Entity::name() const {
	return this->m_name;
}
void limen::Entity::setName( const limen::stl::string& name ) {
	this->m_name = name;
}
std::size_t limen::Entity::uid() const {
	return this->m_uid;
}

void* limen::Entity::operator new(size_t size, const limen::stl::string& type ) {
	return type != "" && size == sizeof(limen::Entity) ? &limen::instantiator::instantiate( type ) : limen::instantiator::alloc( size );
}
void limen::Entity::operator delete( void* pointer ) {
	limen::instantiator::release( (limen::Entity*) pointer ); // (`delete` ran the destructor: free() ran it again, on what it had given back)
}

limen::Entity* limen::Entity::findByName( const limen::stl::string& name ) {
	for ( limen::Entity* entity : this->m_children ) {
		if ( entity->name() == name ) return entity;
		limen::Entity* p = entity->findByName(name);
		if ( p ) return p;
	}
	return (limen::Entity*) NULL;
};
limen::Entity* limen::Entity::findByUid( std::size_t id ) {
	for ( limen::Entity* entity : this->m_children ) {
		if ( entity->uid() == id ) return entity;
		limen::Entity* p = entity->findByUid(id);
		if ( p ) return p;
	}
	return (limen::Entity*) NULL;
};

const limen::Entity* limen::Entity::findByName( const limen::stl::string& name ) const {
	for ( limen::Entity* entity : this->m_children ) {
		if ( entity->name() == name ) return entity;
		limen::Entity* p = entity->findByName(name);
		if ( p ) return p;
	}
	return (limen::Entity*) NULL;
};
const limen::Entity* limen::Entity::findByUid( std::size_t id ) const {
	for ( const limen::Entity* entity : this->m_children ) {
		if ( entity->uid() == id ) return entity;
		const limen::Entity* p = entity->findByUid(id);
		if ( p ) return p;
	}
	return (const limen::Entity*) NULL;
};

void limen::Entity::process( std::function<void(limen::Entity*)> fn ) {
	fn(this);
	for ( limen::Entity* entity : this->m_children ) {
		if ( !entity ) continue;
		entity->process(fn);
	}
}
void limen::Entity::process( std::function<void(limen::Entity*, int)> fn, int depth ) {
	fn(this, depth);
	for ( limen::Entity* entity : this->m_children ) {
		if ( !entity ) continue;
		entity->process(fn, depth + 1);
	}
}
limen::Entity* limen::Entity::globalFindByUid( size_t uid ) {
	return limen::Entity::find( uid );
}
limen::Entity* limen::Entity::globalFindByName( const limen::stl::string& name ) {
	{
		auto& scene = limen::scene::current();
		auto graph = scene.getGraph();
		for ( limen::Entity* entity : graph ) {
			if ( entity->name() == name ) return entity;
		}
	}
	return NULL;
}

limen::stl::string limen::string::toString( const limen::Entity& entity ) {
	return FMT_FORMAT("({}): {}", entity.uid(), entity.name());
}