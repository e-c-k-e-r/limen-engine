template<typename T> pod::Component::id_t uf::component::type() {
	return TYPE_HASH(T);
}
//
//
/*
template<typename T>
bool uf::Component::hasAlias() const {
	return this->m_aliases.count(uf::component::type<T>()) != 0;
}
template<typename T, typename U>
bool uf::Component::addAlias() {
	if ( this->hasAlias<T>() ) return false;
	this->m_aliases[uf::component::type<T>()] = this->getType<U>();
	return true;
}
*/
template<typename T>
pod::Component::id_t uf::Component::getType() const {
//	if ( this->hasAlias<T>() ) return this->m_aliases.at(uf::component::type<T>());
	return uf::component::type<T>();
}

template<typename T>
bool uf::Component::hasComponent() const {
	return !this->m_container.empty() && this->m_container.count(this->getType<T>()) != 0;
}
template<typename T>
pod::Component* uf::Component::getRawComponentPointer() {
	auto found = this->m_container.find( this->getType<T>() );
	if ( found == this->m_container.end() ) {
		this->addComponent<T>();
		found = this->m_container.find( this->getType<T>() );
	}
	return &found->second;
}
template<typename T>
const pod::Component* uf::Component::getRawComponentPointer() const {
	auto found = this->m_container.find( this->getType<T>() );
	return found != this->m_container.end() ? &found->second : NULL;
}
template<typename T>
T* uf::Component::getComponentPointer() {
	auto found = this->m_container.find( this->getType<T>() );
	if ( found == this->m_container.end() ) return &this->addComponent<T>();

	return &uf::userdata::get<T>(found->second.userdata);
}
template<typename T>
const T* uf::Component::getComponentPointer() const {
	auto found = this->m_container.find( this->getType<T>() );
	if ( found == this->m_container.end() ) return (const T*) NULL;

	return &uf::userdata::get<T>(found->second.userdata);
}
template<typename T>
T& uf::Component::getComponent() {
	return *this->getComponentPointer<T>();
}
// a const component cannot add one; a missing const read yields a default value rather than creating
template<typename T>
const T& uf::Component::getComponent() const {
	static T null;
	const T* pointer = this->getComponentPointer<T>();
	return (pointer) ? *pointer : null;
}
template<typename T> T& uf::Component::addComponent( const T& data ) {
	pod::Component::id_t id = this->getType<T>();
	auto emplaced = this->m_container.try_emplace( id );
	pod::Component& component = emplaced.first->second;
	if ( !emplaced.second ) return *this->getComponentPointer<T>(); // already there
	componentsChanged();
	component.id = id;
	component.userdata = uf::userdata::create(uf::component::memoryPool, data);
	T* pointer = &uf::userdata::get<T>(component.userdata);
	return *pointer;
}
template<typename T> void uf::Component::deleteComponent() {
	auto found = this->m_container.find( this->getType<T>() );
	if ( found == this->m_container.end() ) return;
	pod::Component& component = found->second;

	uf::userdata::destroy(uf::component::memoryPool, component.userdata);
	this->m_container.erase( found );
	componentsChanged(); // the entry is gone; a later getComponent adds a fresh one
}