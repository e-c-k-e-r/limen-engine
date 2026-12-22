template<typename T> pod::Component::id_t limen::component::type() {
	return TYPE_HASH(T);
}
//
//
/*
template<typename T>
bool limen::Component::hasAlias() const {
	return this->m_aliases.count(limen::component::type<T>()) != 0;
}
template<typename T, typename U>
bool limen::Component::addAlias() {
	if ( this->hasAlias<T>() ) return false;
	this->m_aliases[limen::component::type<T>()] = this->getType<U>();
	return true;
}
*/
template<typename T>
pod::Component::id_t limen::Component::getType() const {
//	if ( this->hasAlias<T>() ) return this->m_aliases.at(limen::component::type<T>());
	return limen::component::type<T>();
}

template<typename T>
bool limen::Component::hasComponent() const {
	return !this->m_container.empty() && this->m_container.count(this->getType<T>()) != 0;
}
template<typename T>
pod::Component* limen::Component::getRawComponentPointer() {
	auto found = this->m_container.find( this->getType<T>() );
	if ( found == this->m_container.end() ) {
		this->addComponent<T>();
		found = this->m_container.find( this->getType<T>() );
	}
	return &found->second;
}
template<typename T>
const pod::Component* limen::Component::getRawComponentPointer() const {
	auto found = this->m_container.find( this->getType<T>() );
	return found != this->m_container.end() ? &found->second : NULL;
}
template<typename T>
T* limen::Component::getComponentPointer() {
	auto found = this->m_container.find( this->getType<T>() );
	if ( found == this->m_container.end() ) return &this->addComponent<T>();

	return &limen::userdata::get<T>(found->second.userdata);
}
template<typename T>
const T* limen::Component::getComponentPointer() const {
	auto found = this->m_container.find( this->getType<T>() );
	if ( found == this->m_container.end() ) return (const T*) NULL;

	return &limen::userdata::get<T>(found->second.userdata);
}
template<typename T>
T& limen::Component::getComponent() {
	return *this->getComponentPointer<T>();
}
// a const component cannot add one; a missing const read yields a default value rather than creating
template<typename T>
const T& limen::Component::getComponent() const {
	static T null;
	const T* pointer = this->getComponentPointer<T>();
	return (pointer) ? *pointer : null;
}
template<typename T> T& limen::Component::addComponent() {
	pod::Component::id_t id = this->getType<T>();
	auto emplaced = this->m_container.try_emplace( id );
	pod::Component& component = emplaced.first->second;
	if ( !emplaced.second ) return *this->getComponentPointer<T>(); // already there
	componentsChanged();
	component.id = id;
	component.userdata = limen::userdata::create<T>( limen::component::memoryPool );
	return limen::userdata::get<T>( component.userdata );
}
template<typename T> T& limen::Component::addComponent( const T& data ) {
	pod::Component::id_t id = this->getType<T>();
	auto emplaced = this->m_container.try_emplace( id );
	pod::Component& component = emplaced.first->second;
	if ( !emplaced.second ) return *this->getComponentPointer<T>(); // already there
	componentsChanged();
	component.id = id;
	component.userdata = limen::userdata::create<T>( limen::component::memoryPool, data );
	return limen::userdata::get<T>( component.userdata );
}
template<typename T> T& limen::Component::addComponent( T&& data ) {
	pod::Component::id_t id = this->getType<T>();
	auto emplaced = this->m_container.try_emplace( id );
	pod::Component& component = emplaced.first->second;
	if ( !emplaced.second ) return *this->getComponentPointer<T>(); // already there
	componentsChanged();
	component.id = id;
	component.userdata = limen::userdata::create<T>( limen::component::memoryPool, std::move( data ) );
	return limen::userdata::get<T>( component.userdata );
}
template<typename T> void limen::Component::deleteComponent() {
	auto found = this->m_container.find( this->getType<T>() );
	if ( found == this->m_container.end() ) return;
	pod::Component& component = found->second;

	limen::userdata::destroy(limen::component::memoryPool, component.userdata);
	this->m_container.erase( found );
	componentsChanged(); // the entry is gone; a later getComponent adds a fresh one
}