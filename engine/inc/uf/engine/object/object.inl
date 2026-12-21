template<typename T>
T uf::Object::loadChild( const uf::Serializer& json, bool initialize ) {
	// T is size_t
	if ( TYPE(T) == TYPE(size_t) ) return this->loadChildUid(json, initialize);
	// T is pointer
	if ( std::is_pointer<T>::value ) return this->loadChildPointer(json, initialize);
	// T is reference
	return this->loadChild(json, initialize);
}
template<typename T>
T uf::Object::loadChild( const uf::stl::string& filename, bool initialize ) {
	// T is size_t
	if ( TYPE(T) == TYPE(size_t) ) return this->loadChildUid(filename, initialize);
	// T is pointer
	if ( std::is_pointer<T>::value ) return this->loadChildPointer(filename, initialize);
	// T is reference
	return this->loadChild(filename, initialize);
}

template<typename T>
size_t uf::Object::addHook( const size_t& name, T callback ) {
	size_t id = uf::hooks.addHook( name, callback );
	auto& metadata = this->getComponent<uf::ObjectBehavior::Metadata>();
	metadata.hooks.bound[name].emplace_back(id);
	return id;
}
template<typename T>
size_t uf::Object::addHook( const uf::stl::string& name, T callback ) {
	const uf::Hooks::name_t hashed = this->formatHookName( name );
	const size_t id = this->addHook( (size_t) hashed, callback );
	if ( name.ends_with( "%UID%" ) || name.ends_with( "%P-UID%" ) ) return id;
	auto& hooks = this->getComponent<uf::ObjectBehavior::Metadata>().hooks;
	hooks.global.insert( hashed );
	if ( hooks.muted ) uf::hooks.mute( hashed, id, true );
	return id;
}

template<typename K> inline void uf::Object::queueHook( const K& name, float d ) {
	auto& metadata = this->getComponent<uf::ObjectBehavior::Metadata>();
	this->wake();
	auto& queue = metadata.hooks.queue.emplace_back(uf::ObjectBehavior::Metadata::Queued{
		.timeout = uf::time::simulation::current + d,
	});
	if constexpr ( std::is_same_v<std::decay_t<K>, size_t> ) {
		queue.hash = name;
	} else {
		queue.name = name;
	}
}

template<typename K, typename V>
void uf::Object::queueHook( const K& name, const V& p, float d ) {
	auto& metadata = this->getComponent<uf::ObjectBehavior::Metadata>();
	this->wake();
	auto& queue = metadata.hooks.queue.emplace_back(uf::ObjectBehavior::Metadata::Queued{
		.timeout = uf::time::simulation::current + d,
	});
	if constexpr ( std::is_same_v<std::decay_t<K>, size_t> ) {
		queue.hash = name;
	} else {
		queue.name = name;
	}
	if constexpr ( std::is_same_v<std::decay_t<V>, ext::json::Value> ) {
		queue.type = -1;
		queue.json = p;
	} else {
		queue.type = 1;
		queue.userdata.create<V>(p);
	}
}