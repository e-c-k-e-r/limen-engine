template<typename T>
T limen::Object::loadChild( const limen::Serializer& json, bool initialize ) {
	// T is size_t
	if ( TYPE(T) == TYPE(size_t) ) return this->loadChildUid(json, initialize);
	// T is pointer
	if ( std::is_pointer<T>::value ) return this->loadChildPointer(json, initialize);
	// T is reference
	return this->loadChild(json, initialize);
}
template<typename T>
T limen::Object::loadChild( const limen::stl::string& filename, bool initialize ) {
	// T is size_t
	if ( TYPE(T) == TYPE(size_t) ) return this->loadChildUid(filename, initialize);
	// T is pointer
	if ( std::is_pointer<T>::value ) return this->loadChildPointer(filename, initialize);
	// T is reference
	return this->loadChild(filename, initialize);
}

template<typename T>
size_t limen::Object::addHook( const size_t& name, T callback ) {
	return this->bindHook( name, limen::hook::add( name, callback ) );
}
template<typename T>
size_t limen::Object::addHook( const limen::stl::string& name, T callback ) {
	const limen::hook::name_t hashed = this->formatHookName( name );
	return this->globalHook( name, hashed, this->addHook( (size_t) hashed, callback ) );
}

template<typename K> inline void limen::Object::queueHook( const K& name, float d ) {
	auto& metadata = this->getComponent<limen::ObjectBehavior::State>();
	this->wake();
	auto& queue = metadata.hooks.queue.emplace_back(limen::ObjectBehavior::State::Queued{
		.timeout = limen::time::simulation::current + d,
	});
	if constexpr ( std::is_same_v<std::decay_t<K>, size_t> ) {
		queue.hash = name;
	} else {
		queue.name = name;
	}
}

template<typename K, typename V>
void limen::Object::queueHook( const K& name, const V& p, float d ) {
	auto& metadata = this->getComponent<limen::ObjectBehavior::State>();
	this->wake();
	auto& queue = metadata.hooks.queue.emplace_back(limen::ObjectBehavior::State::Queued{
		.timeout = limen::time::simulation::current + d,
	});
	if constexpr ( std::is_same_v<std::decay_t<K>, size_t> ) {
		queue.hash = name;
	} else {
		queue.name = name;
	}
	if constexpr ( std::is_same_v<std::decay_t<V>, pod::Hook::userdata_t> ) queue.userdata = p; // made already (a script's, a description's)
	else queue.userdata = limen::hook::payload( p );
}