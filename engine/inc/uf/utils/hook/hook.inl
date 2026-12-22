template<typename T>
pod::Hook::Type uf::Hooks::typeOf() {
	if constexpr ( std::is_void_v<T> ) return pod::Hook::Type{};
	else return pod::Hook::Type{ UF_USERDATA_CTTI(T), sizeof(T) };
}
template<typename T>
const pod::Hook::Described* uf::Hooks::describe() {
	static_assert( !std::is_base_of_v<ext::json::Value, T>, "a hook's payload is a struct (described by its property table), not JSON" );
	static const pod::Hook::Described* described = []() -> const pod::Hook::Described* {
		uf::userdata::registerTrait<T>(); // (an aliased payload registers none, and a script's copy of one needs them)
		if constexpr ( requires { T::properties(); } ) return uf::Hooks::describe( UF_USERDATA_CTTI(T), pod::Hook::Described{ &T::properties(), []() -> pod::Hook::userdata_t { pod::Hook::userdata_t made; made.create<T>(); return made; } } );
		else return nullptr;
	}();
	return described;
}
template<typename T>
pod::Hook::userdata_t uf::Hooks::payload( const T& p ) {
	describe<T>();
	pod::Hook::userdata_t made;
	made.create<T>( p );
	return made;
}
template<typename T>
bool uf::Hooks::declare( const uf::Hooks::name_t& name ) {
	if constexpr ( !std::is_void_v<T> ) describe<T>();
	return declare( name, typeOf<T>() );
}

template<typename Arg>
size_t uf::Hooks::addHook( const uf::Hooks::name_t& name, const std::function<void(Arg)>& callback ) {
	typedef TYPE_SANITIZE(Arg) Argument;
	describe<Argument>();

	// the caller's own payload: what a hook writes in it is seen by the caller
	return addHook(name, [=]( const pod::Hook::userdata_t& userdata ){
		pod::Hook::userdata_t ret;
		if ( userdata.is<Argument>() ) callback( const_cast<Argument&>( userdata.get<Argument>( false ) ) );
		return ret;
	}, typeOf<Argument>());
}
template<typename R, typename Arg>
size_t uf::Hooks::addHook( const uf::Hooks::name_t& name, const std::function<R(Arg)>& callback ) {
	typedef TYPE_SANITIZE(Arg) Argument;
	describe<Argument>();
	describe<TYPE_SANITIZE(R)>();

	return addHook(name, [=]( const pod::Hook::userdata_t& userdata ){
		pod::Hook::userdata_t ret;
		if ( userdata.is<Argument>() ) ret.create<R>( callback( const_cast<Argument&>( userdata.get<Argument>( false ) ) ) );
		return ret;
	}, typeOf<Argument>());
}

template<typename Function>
size_t uf::Hooks::addHook( const uf::Hooks::name_t& name, const Function& lambda ) {
	typedef function_traits<Function> Traits;
	typename Traits::type function = lambda;
	return addHook(name, function);
}
template<typename T>
uf::Hooks::return_t uf::Hooks::call( const uf::Hooks::name_t& name, const T& p ) {
	describe<T>();
	// aliased, not copied: what a hook writes in it is the caller's
	pod::Hook::userdata_t payload;
	payload.alias<T>(const_cast<T&>(p));
	return call( name, payload );
}
