template<typename C>
typename limen::instantiator::NamedTypes<C>::type_t limen::instantiator::NamedTypes<C>::getType( const limen::stl::string& name ) {
	auto it = types.find( name );
	return it != types.end() ? it->second : getType<void>();
}
template<typename C>
template<typename T> typename limen::instantiator::NamedTypes<C>::type_t limen::instantiator::NamedTypes<C>::getType() {
	return TYPE(T);
}
template<typename C>
template<typename T> limen::stl::string limen::instantiator::NamedTypes<C>::getName() {
	return names[getType<T>()];
}
template<typename C>
bool limen::instantiator::NamedTypes<C>::has( const limen::stl::string& name, bool useNames ) {
	return useNames ? names.count(getType(name)) > 0 : map.count(name) > 0;
}
template<typename C>
template<typename T> bool limen::instantiator::NamedTypes<C>::has( bool useNames ) {
	return useNames ? names.count(getType<T>()) > 0 : map.count(getName<T>()) > 0;
}
template<typename C>
template<typename T> void limen::instantiator::NamedTypes<C>::add( const limen::stl::string& name, const C& c ) {
	addByType( getType<T>(), name, c );
}
template<typename C>
void limen::instantiator::NamedTypes<C>::addByType( type_t type, const limen::stl::string& name, const C& c ) {
	if ( auto was = names.find( type ); was != names.end() ) types.erase( was->second ); // (a type named again: its old name is no longer it)
	names[type] = name;
	types[name] = type;
	map[name] = c;
}
template<typename C>
bool limen::instantiator::NamedTypes<C>::remove( const limen::stl::string& name ) {
	auto it = map.find( name );
	if ( it == map.end() ) return false;
	auto type = types.find( name );
	if ( type != types.end() ) { names.erase( type->second ); types.erase( type ); }
	map.erase( it );
	return true;
}
template<typename C>
C& limen::instantiator::NamedTypes<C>::get( const limen::stl::string& name ) {
	return map[name];
}
template<typename C>
template<typename T>
C& limen::instantiator::NamedTypes<C>::get() {
	return map[getName<T>()];
}
template<typename C>
C& limen::instantiator::NamedTypes<C>::getByType( type_t type ) {
	auto it = names.find( type );
	return map[it != names.end() ? it->second : limen::stl::string()];
}
template<typename C>
C& limen::instantiator::NamedTypes<C>::operator[]( const limen::stl::string& name ) {
	return get(name);
}

template<typename T>
T* limen::instantiator::alloc() {
	return (T*) alloc( sizeof(T) );
}

template<typename T> void limen::instantiator::registerObject( const limen::stl::string& name ) {
	limen::instantiator::addObject( TYPE(T), name, limen::instantiator::Instantiator{
		.function = _instantiate<T>,
		.behaviors = {}
	});
}

template<typename T> void limen::instantiator::registerBinding( const limen::stl::string& name ) {
	auto& instantiator = limen::instantiator::objectOf<T>();
	instantiator.behaviors.emplace_back( name );
}

template<typename T> limen::instantiator::Instantiator& limen::instantiator::objectOf() {
	return objectOf( TYPE(T) );
}

template<typename T>
T& limen::instantiator::instantiate() {
	T* entity = alloc<T>();
	::new (entity) T();
	T& object = *entity;
	limen::instantiator::attach<T>( object );
	return object;
}
template<typename T>
T* limen::instantiator::_instantiate() {
	return &instantiate<T>();
}

template<typename T>
void limen::instantiator::attach( limen::Entity& entity ) {
	auto& instantiator = limen::instantiator::objectOf<T>();
	for ( auto& name : instantiator.behaviors ) {
		const auto* behavior = limen::instantiator::behaviorOf( name );
		if ( behavior ) entity.addBehavior( *behavior );
	}
}

template<typename T>
void limen::instantiator::detach( limen::Entity& entity ) {
	auto& instantiator = limen::instantiator::objectOf<T>();
	for ( auto& name : instantiator.behaviors ) {
		const auto* behavior = limen::instantiator::behaviorOf( name );
		if ( behavior ) entity.removeBehavior( *behavior );
	}
}
