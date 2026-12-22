#include <uf/utils/math/hash.h>
#include <uf/utils/string/hash.h>

template<typename T> T& uf::Entity::as() {
	return *((T*) this);
}
template<typename T> const T& uf::Entity::as() const {
	return *((T*) this);
}
template<typename T> T& uf::Entity::getParent() {
//	static T null;
//	return this->m_parent ? *(T*)this->m_parent : null;
	if ( this->hasParent() ) return *(T*) this->m_parent;
	return uf::Entity::null.as<T>();
}
template<typename T> T& uf::Entity::getRootParent() {
//	static T null;
	uf::Entity* last = this;
	uf::Entity* pointer = this->m_parent;
	while ( pointer != NULL ) {
		last = pointer;
		pointer = pointer->m_parent;
	}
	return *(T*) last;
}
template<typename T> const T& uf::Entity::getParent() const {
//	static const T null;
//	return this->m_parent ? *(T*)this->m_parent : null;
	if ( this->hasParent() ) return *(const T*) this->m_parent;
	return uf::Entity::null.as<T>();
}
template<typename T> const T& uf::Entity::getRootParent() const {
//	static const T null;
	const uf::Entity* last = this;
	const uf::Entity* pointer = this->m_parent;
	while ( pointer != NULL ) {
		last = pointer;
		pointer = pointer->m_parent;
	}
	return *(const T*) last;
}

template<typename T> pod::Resolvable<T> uf::Entity::resolvable() {
	return pod::Resolvable<T>{
		.uid = this->m_uid,
		.pointer = (T*) this,
	};
}
template<typename T> T& uf::Entity::resolve( const pod::Resolvable<T>& resolvable ) {
	if ( resolvable.uid ) {
		// the uid is the authority, the pointer dangles once nothing has it
		uf::Entity* entity = uf::Entity::find( resolvable.uid );
		return entity ? entity->as<T>() : uf::Entity::null.as<T>();
	}
	if ( resolvable.pointer ) return ((uf::Entity*) resolvable.pointer)->as<T>();
	return uf::Entity::null.as<T>();
}
/*
template<typename T> void uf::Entity::initialize() {
	static_cast<T*>(this)->initialize();
	this->initialize();
}
template<typename T> void uf::Entity::destroy() {
	static_cast<T*>(this)->destroy();
	this->destroy();
}
template<typename T> void uf::Entity::tick() {
	static_cast<T*>(this)->tick();
	this->tick();
}
template<typename T> void uf::Entity::render() {
	static_cast<T*>(this)->render();
	this->render();
}
*/

// hook names of an entity, here so files with just entity.h don't get an undefined inline
namespace uf {
	namespace detail {
		// uid digits on the stack, formatting "{}" for every hook name was costly
		struct UidDigits {
			char text[24];
			size_t begin = sizeof(text);
			UidDigits( size_t uid ) { do { text[--begin] = (char) ( '0' + uid % 10 ); uid /= 10; } while ( uid ); }
			uf::stl::string_view view() const { return uf::stl::string_view( text + begin, sizeof(text) - begin ); }
		};
	}
}

uf::hashed_string uf::Entity::formatHookName( const uf::stl::string_view& n ) {
	constexpr uf::stl::string_view PARENT_UID_SUFFIX = "%P-UID%";
	constexpr uf::stl::string_view UID_SUFFIX = "%UID%";

	if ( n.ends_with(PARENT_UID_SUFFIX) ) {
		size_t uid = this->hasParent() ? this->getParent().uid() : this->uid();
		uf::hashed_string hash{uf::stl::string_view(n).substr(0, n.size() - PARENT_UID_SUFFIX.size())};
		return uf::algo::fnv1a( uf::detail::UidDigits( uid ).view(), hash );
	}
	if ( n.ends_with(UID_SUFFIX) ) {
		size_t uid = this->uid();
		uf::hashed_string hash{uf::stl::string_view(n).substr(0, n.size() - UID_SUFFIX.size())};
		return uf::algo::fnv1a( uf::detail::UidDigits( uid ).view(), hash );
	}

	return n;
}
uf::hashed_string uf::Entity::formatHookName( const uf::stl::string_view& n, size_t uid, bool fetch ) {
	if ( fetch ) {
		auto* object = (uf::Object*) uf::Entity::globalFindByUid( uid );
		if ( object ) return object->formatHookName( n );
	}

	constexpr uf::stl::string_view UID_SUFFIX = "%UID%";

	if ( n.ends_with(UID_SUFFIX) ) {
		uf::hashed_string hash = uf::stl::string_view(n).substr(0, n.size() - UID_SUFFIX.size());
		return uf::algo::fnv1a( uf::detail::UidDigits( uid ).view(), hash );
	}

	return n;
}
