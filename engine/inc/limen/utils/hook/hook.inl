namespace limen {
	namespace hook {
		template<typename T>
		pod::Hook::Type typeOf() {
			if constexpr ( std::is_void_v<T> ) return pod::Hook::Type{};
			else return pod::Hook::Type{ LIMEN_USERDATA_CTTI(T), sizeof(T) };
		}
		template<typename T>
		const pod::Hook::Described* describe() {
			static_assert( !std::is_base_of_v<ext::json::Value, T>, "a hook's payload is a struct (described by its property table), not JSON" );
			static const pod::Hook::Described* described = []() -> const pod::Hook::Described* {
				limen::userdata::registerTrait<T>(); // (an aliased payload registers none, and a script's copy of one needs them)
				if constexpr ( requires { T::properties(); } ) return limen::hook::describe( LIMEN_USERDATA_CTTI(T), pod::Hook::Described{ &T::properties(), []() -> pod::Hook::userdata_t { pod::Hook::userdata_t made; made.create<T>(); return made; } } );
				else return nullptr;
			}();
			return described;
		}
		template<typename T>
		pod::Hook::userdata_t payload( const T& p ) {
			describe<T>();
			pod::Hook::userdata_t made;
			made.create<T>( p );
			return made;
		}
		template<typename T>
		bool declare( const name_t& name ) {
			if constexpr ( !std::is_void_v<T> ) describe<T>();
			return declare( name, typeOf<T>() );
		}

		template<typename Arg>
		size_t add( const name_t& name, const std::function<void(Arg)>& callback ) {
			typedef TYPE_SANITIZE(Arg) Argument;
			describe<Argument>();

			// the caller's own payload: what a hook writes in it is seen by the caller
			return add(name, [=]( const pod::Hook::userdata_t& userdata ){
				pod::Hook::userdata_t ret;
				if ( userdata.is<Argument>() ) callback( const_cast<Argument&>( userdata.get<Argument>( false ) ) );
				return ret;
			}, typeOf<Argument>());
		}
		template<typename R, typename Arg>
		size_t add( const name_t& name, const std::function<R(Arg)>& callback ) {
			typedef TYPE_SANITIZE(Arg) Argument;
			describe<Argument>();
			describe<TYPE_SANITIZE(R)>();

			return add(name, [=]( const pod::Hook::userdata_t& userdata ){
				pod::Hook::userdata_t ret;
				if ( userdata.is<Argument>() ) ret.create<R>( callback( const_cast<Argument&>( userdata.get<Argument>( false ) ) ) );
				return ret;
			}, typeOf<Argument>());
		}
		template<typename Function>
		size_t add( const name_t& name, const Function& lambda ) {
			typedef function_traits<Function> Traits;
			typename Traits::type function = lambda;
			return add(name, function);
		}
		template<typename T>
		return_t call( const name_t& name, const T& p ) {
			describe<T>();
			// aliased, not copied: what a hook writes in it is the caller's
			pod::Hook::userdata_t payload;
			payload.alias<T>(const_cast<T&>(p));
			return call( name, payload );
		}
	}
}
