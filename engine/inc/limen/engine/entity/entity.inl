#include <limen/utils/math/hash.h>
#include <limen/utils/string/hash.h>

template<typename T> T& limen::Entity::as() {
	return *((T*) this);
}
template<typename T> const T& limen::Entity::as() const {
	return *((T*) this);
}
template<typename T> T& limen::Entity::getParent() {
//	static T null;
//	return this->m_parent ? *(T*)this->m_parent : null;
	if ( this->hasParent() ) return *(T*) this->m_parent;
	return limen::Entity::null.as<T>();
}
template<typename T> T& limen::Entity::getRootParent() {
//	static T null;
	limen::Entity* last = this;
	limen::Entity* pointer = this->m_parent;
	while ( pointer != NULL ) {
		last = pointer;
		pointer = pointer->m_parent;
	}
	return *(T*) last;
}
template<typename T> const T& limen::Entity::getParent() const {
//	static const T null;
//	return this->m_parent ? *(T*)this->m_parent : null;
	if ( this->hasParent() ) return *(const T*) this->m_parent;
	return limen::Entity::null.as<T>();
}
template<typename T> const T& limen::Entity::getRootParent() const {
//	static const T null;
	const limen::Entity* last = this;
	const limen::Entity* pointer = this->m_parent;
	while ( pointer != NULL ) {
		last = pointer;
		pointer = pointer->m_parent;
	}
	return *(const T*) last;
}

template<typename T> pod::Resolvable<T> limen::Entity::resolvable() {
	return pod::Resolvable<T>{
		.uid = this->m_uid,
		.pointer = (T*) this,
	};
}
template<typename T> T& limen::Entity::resolve( const pod::Resolvable<T>& resolvable ) {
	if ( resolvable.uid ) {
		// the uid is the authority, the pointer dangles once nothing has it
		limen::Entity* entity = limen::Entity::find( resolvable.uid );
		return entity ? entity->as<T>() : limen::Entity::null.as<T>();
	}
	if ( resolvable.pointer ) return ((limen::Entity*) resolvable.pointer)->as<T>();
	return limen::Entity::null.as<T>();
}
/*
template<typename T> void limen::Entity::initialize() {
	static_cast<T*>(this)->initialize();
	this->initialize();
}
template<typename T> void limen::Entity::destroy() {
	static_cast<T*>(this)->destroy();
	this->destroy();
}
template<typename T> void limen::Entity::tick() {
	static_cast<T*>(this)->tick();
	this->tick();
}
template<typename T> void limen::Entity::render() {
	static_cast<T*>(this)->render();
	this->render();
}
*/

// hook names of an entity, here so files with just entity.h don't get an undefined inline
namespace limen {
	namespace detail {
		// uid digits on the stack, formatting "{}" for every hook name was costly
		struct UidDigits {
			char text[24];
			size_t begin = sizeof(text);
			UidDigits( size_t uid ) { do { text[--begin] = (char) ( '0' + uid % 10 ); uid /= 10; } while ( uid ); }
			limen::stl::string_view view() const { return limen::stl::string_view( text + begin, sizeof(text) - begin ); }
		};
	}
}

limen::hashed_string limen::Entity::formatHookName( const limen::stl::string_view& n ) {
	constexpr limen::stl::string_view PARENT_UID_SUFFIX = "%P-UID%";
	constexpr limen::stl::string_view UID_SUFFIX = "%UID%";

	if ( n.ends_with(PARENT_UID_SUFFIX) ) {
		size_t uid = this->hasParent() ? this->getParent().uid() : this->uid();
		limen::hashed_string hash{limen::stl::string_view(n).substr(0, n.size() - PARENT_UID_SUFFIX.size())};
		return limen::algo::fnv1a( limen::detail::UidDigits( uid ).view(), hash );
	}
	if ( n.ends_with(UID_SUFFIX) ) {
		size_t uid = this->uid();
		limen::hashed_string hash{limen::stl::string_view(n).substr(0, n.size() - UID_SUFFIX.size())};
		return limen::algo::fnv1a( limen::detail::UidDigits( uid ).view(), hash );
	}

	return n;
}
limen::hashed_string limen::Entity::formatHookName( const limen::stl::string_view& n, size_t uid, bool fetch ) {
	if ( fetch ) {
		auto* object = (limen::Object*) limen::Entity::globalFindByUid( uid );
		if ( object ) return object->formatHookName( n );
	}

	constexpr limen::stl::string_view UID_SUFFIX = "%UID%";

	if ( n.ends_with(UID_SUFFIX) ) {
		limen::hashed_string hash = limen::stl::string_view(n).substr(0, n.size() - UID_SUFFIX.size());
		return limen::algo::fnv1a( limen::detail::UidDigits( uid ).view(), hash );
	}

	return n;
}
