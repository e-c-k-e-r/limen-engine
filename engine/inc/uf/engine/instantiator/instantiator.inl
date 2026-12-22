template<typename C>
typename uf::instantiator::NamedTypes<C>::type_t uf::instantiator::NamedTypes<C>::getType( const uf::stl::string& name ) {
	auto it = types.find( name );
	return it != types.end() ? it->second : getType<void>();
}
template<typename C>
template<typename T> typename uf::instantiator::NamedTypes<C>::type_t uf::instantiator::NamedTypes<C>::getType() {
	return TYPE(T);
}
template<typename C>
template<typename T> uf::stl::string uf::instantiator::NamedTypes<C>::getName() {
	return names[getType<T>()];
}
template<typename C>
bool uf::instantiator::NamedTypes<C>::has( const uf::stl::string& name, bool useNames ) {
	return useNames ? names.count(getType(name)) > 0 : map.count(name) > 0;
}
template<typename C>
template<typename T> bool uf::instantiator::NamedTypes<C>::has( bool useNames ) {
	return useNames ? names.count(getType<T>()) > 0 : map.count(getName<T>()) > 0;
}
template<typename C>
template<typename T> void uf::instantiator::NamedTypes<C>::add( const uf::stl::string& name, const C& c ) {
	addByType( getType<T>(), name, c );
}
template<typename C>
void uf::instantiator::NamedTypes<C>::addByType( type_t type, const uf::stl::string& name, const C& c ) {
	if ( auto was = names.find( type ); was != names.end() ) types.erase( was->second ); // (a type named again: its old name is no longer it)
	names[type] = name;
	types[name] = type;
	map[name] = c;
}
template<typename C>
C& uf::instantiator::NamedTypes<C>::get( const uf::stl::string& name ) {
	return map[name];
}
template<typename C>
template<typename T>
C& uf::instantiator::NamedTypes<C>::get() {
	return map[getName<T>()];
}
template<typename C>
C& uf::instantiator::NamedTypes<C>::getByType( type_t type ) {
	auto it = names.find( type );
	return map[it != names.end() ? it->second : uf::stl::string()];
}
template<typename C>
C& uf::instantiator::NamedTypes<C>::operator[]( const uf::stl::string& name ) {
	return get(name);
}

template<typename T>
T* uf::instantiator::alloc() {
	return (T*) alloc( sizeof(T) );
}

template<typename T> void uf::instantiator::registerObject( const uf::stl::string& name ) {
	uf::instantiator::addObject( TYPE(T), name, uf::instantiator::Instantiator{
		.function = _instantiate<T>,
		.behaviors = {}
	});
}

template<typename T> void uf::instantiator::registerBinding( const uf::stl::string& name ) {
	auto& instantiator = uf::instantiator::objectOf<T>();
	instantiator.behaviors.emplace_back( name );
}

template<typename T> uf::instantiator::Instantiator& uf::instantiator::objectOf() {
	return objectOf( TYPE(T) );
}

template<typename T>
T& uf::instantiator::instantiate() {
	T* entity = alloc<T>();
	::new (entity) T();
	T& object = *entity;
	uf::instantiator::attach<T>( object );
	return object;
}
template<typename T>
T* uf::instantiator::_instantiate() {
	return &instantiate<T>();
}

template<typename T>
void uf::instantiator::attach( uf::Entity& entity ) {
	auto& instantiator = uf::instantiator::objectOf<T>();
	for ( auto& name : instantiator.behaviors ) {
		const auto* behavior = uf::instantiator::behaviorOf( name );
		if ( behavior ) entity.addBehavior( *behavior );
	}
}

template<typename T>
void uf::instantiator::detach( uf::Entity& entity ) {
	auto& instantiator = uf::instantiator::objectOf<T>();
	for ( auto& name : instantiator.behaviors ) {
		const auto* behavior = uf::instantiator::behaviorOf( name );
		if ( behavior ) entity.removeBehavior( *behavior );
	}
}
