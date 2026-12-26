#pragma once

// Types bound by the Lua C API instead of Sol (smaller and faster), as Sol did them:
// a userdata holds a value or points at one (what a member or a T& hands out: a reference, writes go through),
// fields are data, methods live in plain tables, a function binds with bind<&f>, overload<&f, &g> picks by the
// arguments, and LIMEN_LUA_NATIVE( namespace, Type ) gives Sol's own bindings the type (its hooks: Sol takes and gives ours).
// Included by lua.h after Sol, so every file binding anything sees the same hooks.

#include <cstring>
#include <new>
#include <tuple>
#include <type_traits>
#include <utility>

namespace limen { class Entity; }

namespace ext {
	namespace lua {
		namespace native {
			template<typename T> inline constexpr bool is_native_v = false; // set per type by LIMEN_LUA_NATIVE

			// what is known of a bound type: its metatable, to tell its userdata from any other
			template<typename T> struct Type {
				static inline const void* meta = nullptr;
				static inline int ref = LUA_NOREF;
				static inline const char* name = "?";
			};
			// a userdata starts with the pointer to its object: a value lives after it (aligned by hand: Lua aligns a userdata
			// to 8 only, a Transform wants 16), a reference is only the pointer
			// (never an owned reference's size, by which ownerAt tells one: an 8-byte value, a Vector2f, would read as one)
			inline constexpr size_t ownedSize = sizeof(void*) + sizeof(size_t);
			template<typename T> inline constexpr size_t valueBase = sizeof(void*) + sizeof(T) + ( alignof(T) > alignof(void*) ? alignof(T) - alignof(void*) : 0 );
			template<typename T> inline constexpr size_t valueSize = valueBase<T> == ownedSize ? valueBase<T> + sizeof(void*) : valueBase<T>;
			inline void* valuePlace( void* block, size_t align ) { return reinterpret_cast<void*>( ( reinterpret_cast<uintptr_t>( block ) + sizeof(void*) + align - 1 ) & ~uintptr_t( align - 1 ) ); }

			// a reference into an entity (the entity, one of its components, a member of one) holds the entity's uid after the pointer: it stops
			// resolving once the entity is gone (limen::Entity::find misses from its queueDeletion on); 0: unchecked (one with no uid yet)
			bool LIMEN_API alive( size_t uid );
			size_t LIMEN_API uidOf( const limen::Entity* );
			void LIMEN_API markNative( const void* meta ); // a metatable of ours
			bool LIMEN_API isNative( const void* meta );
			// the owner uid a userdata of ours holds, 0 if none (a value, an unchecked reference, not ours)
			inline size_t ownerAt( lua_State* L, int i ) {
				void* block = lua_touserdata( L, i );
			#if LUA_VERSION_NUM >= 502
				const size_t length = block ? lua_rawlen( L, i ) : 0;
			#else
				const size_t length = block ? lua_objlen( L, i ) : 0;
			#endif
				if ( length != ownedSize || !lua_getmetatable( L, i ) ) return 0;
				const bool ours = isNative( lua_topointer( L, -1 ) );
				lua_pop( L, 1 );
				return ours ? *reinterpret_cast<size_t*>( static_cast<char*>( block ) + sizeof(void*) ) : 0;
			}
			// whether it is ours as T, and whether what it refers into is still there
			template<typename T> T* ofType( lua_State* L, int i, bool& gone ) {
				gone = false;
				void* p = lua_touserdata( L, i );
				if ( !p || !lua_getmetatable( L, i ) ) return nullptr;
				const bool ours = lua_topointer( L, -1 ) == Type<T>::meta;
				lua_pop( L, 1 );
				if ( !ours ) return nullptr;
				T* object = *static_cast<T**>( p );
				if ( static_cast<void*>( object ) != valuePlace( p, alignof(T) ) ) if ( const size_t owner = ownerAt( L, i ) ) gone = !alive( owner );
				return gone ? nullptr : object;
			}
			template<typename T> T* to( lua_State* L, int i ) { bool gone = false; return ofType<T>( L, i, gone ); }
			template<typename T> T& check( lua_State* L, int i ) {
				bool gone = false;
				T* p = ofType<T>( L, i, gone );
				if ( gone ) luaL_error( L, "bad argument #%d (a %s of an entity that is gone)", i, Type<T>::name );
				if ( !p ) luaL_error( L, "bad argument #%d (%s expected, got %s)", i, Type<T>::name, luaL_typename( L, i ) );
				return *p;
			}
			template<typename T, typename... V> T* push( lua_State* L, V&&... value ) { // (constructed in place: nothing default-constructed first)
				void* block = lua_newuserdata( L, valueSize<T> );
				T* object = ::new ( valuePlace( block, alignof(T) ) ) T( std::forward<V>( value )... ); // (::: a class's own operator new, as an entity has, hides placement)
				*static_cast<T**>( block ) = object;
				lua_rawgeti( L, LUA_REGISTRYINDEX, Type<T>::ref );
				lua_setmetatable( L, -2 );
				return object;
			}
			// a reference: an entity's checked by its own uid, else by `owner`'s, the entity it is of
			template<typename T> void pushRef( lua_State* L, T* p, size_t owner = 0 ) {
				if ( !p ) { lua_pushnil( L ); return; }
				if constexpr ( std::is_same_v<std::remove_cv_t<T>, limen::Entity> ) owner = uidOf( p );
				if ( owner ) {
					void* block = lua_newuserdata( L, ownedSize );
					*static_cast<T**>( block ) = p;
					*reinterpret_cast<size_t*>( static_cast<char*>( block ) + sizeof(void*) ) = owner;
				} else *static_cast<T**>( lua_newuserdata( L, sizeof(T*) ) ) = p;
				lua_rawgeti( L, LUA_REGISTRYINDEX, Type<T>::ref );
				lua_setmetatable( L, -2 );
			}

			// an argument by its type: numbers (missing = 0, as Sol on the Dreamcast), strings, ours, else Sol's own
			template<typename T> using bare_t = std::remove_cv_t<std::remove_reference_t<T>>;
			template<typename T, typename = void> struct Arg { // (checked as Sol's safeties did on the PC: a wrong type is an error)
				static decltype(auto) get( lua_State* L, int i ) {
					if constexpr ( !std::is_same_v<bare_t<T>, sol::variadic_args> && !std::is_same_v<bare_t<T>, sol::this_state> )
						if ( !sol::stack::check<T>( L, i, sol::no_panic ) ) luaL_error( L, "bad argument #%d (got %s)", i, luaL_typename( L, i ) );
					return sol::stack::get<T>( L, i );
				}
				static bool is( lua_State* L, int i ) { return sol::stack::check<T>( L, i, sol::no_panic ); }
			};
			template<typename T> struct Arg<T, std::enable_if_t<std::is_same_v<bare_t<T>, bool>>> {
				static bool get( lua_State* L, int i ) { return lua_toboolean( L, i ); }
				static bool is( lua_State* L, int i ) { return lua_type( L, i ) == LUA_TBOOLEAN; }
			};
			template<typename T> struct Arg<T, std::enable_if_t<std::is_arithmetic_v<bare_t<T>> && !std::is_same_v<bare_t<T>, bool>>> {
				static bare_t<T> get( lua_State* L, int i ) {
					if ( lua_isnoneornil( L, i ) ) return bare_t<T>{};
				#if LUA_VERSION_NUM >= 503
					// (an integer as one: a float's 24 bits (LUA_32BITS, the Dreamcast's) would round one past 2^24)
					if constexpr ( std::is_integral_v<bare_t<T>> ) if ( lua_isinteger( L, i ) ) return (bare_t<T>) lua_tointeger( L, i );
				#endif
					return (bare_t<T>) luaL_checknumber( L, i );
				}
				static bool is( lua_State* L, int i ) { return lua_type( L, i ) == LUA_TNUMBER; }
			};
			template<typename T> struct Arg<T, std::enable_if_t<std::is_enum_v<bare_t<T>>>> {
				static bare_t<T> get( lua_State* L, int i ) { return (bare_t<T>) ( lua_isnoneornil( L, i ) ? 0 : luaL_checkinteger( L, i ) ); }
				static bool is( lua_State* L, int i ) { return lua_type( L, i ) == LUA_TNUMBER; }
			};
			template<typename T> struct Arg<T, std::enable_if_t<std::is_same_v<bare_t<T>, limen::stl::string>>> {
				static limen::stl::string get( lua_State* L, int i ) { size_t n = 0; const char* s = luaL_checklstring( L, i, &n ); return limen::stl::string( s, n ); }
				static bool is( lua_State* L, int i ) { return lua_type( L, i ) == LUA_TSTRING; }
			};
			template<typename T> struct Arg<T, std::enable_if_t<is_native_v<bare_t<T>>>> {
				static bare_t<T>& get( lua_State* L, int i ) { return check<bare_t<T>>( L, i ); }
				static bool is( lua_State* L, int i ) { return to<bare_t<T>>( L, i ) != nullptr; }
			};
			template<typename T> struct Arg<T*, std::enable_if_t<is_native_v<std::remove_cv_t<T>>>> {
				static T* get( lua_State* L, int i ) { return lua_isnoneornil( L, i ) ? nullptr : &check<std::remove_cv_t<T>>( L, i ); }
				static bool is( lua_State* L, int i ) { return lua_isnoneornil( L, i ) || to<std::remove_cv_t<T>>( L, i ); }
			};

			// a result: a T& or a T* of ours is a reference (as Sol hands them out), of the entity `owner` when it is in one; a T a value; tuples are several
			template<typename T> struct is_tuple : std::false_type {};
			template<typename... A> struct is_tuple<std::tuple<A...>> : std::true_type {};
			template<typename R> int put( lua_State* L, R&& r, size_t owner = 0 ) {
				using U = bare_t<R>;
				if constexpr ( std::is_same_v<U, bool> ) { lua_pushboolean( L, r ); return 1; }
				else if constexpr ( std::is_integral_v<U> || std::is_enum_v<U> ) { lua_pushinteger( L, (lua_Integer) r ); return 1; } // (an integer in Lua 5.4, as Sol pushed it)
				else if constexpr ( std::is_arithmetic_v<U> ) { lua_pushnumber( L, (lua_Number) r ); return 1; }
				else if constexpr ( std::is_same_v<U, limen::stl::string> ) { lua_pushlstring( L, r.data(), r.size() ); return 1; }
				else if constexpr ( is_native_v<U> ) {
					if constexpr ( std::is_lvalue_reference_v<R> ) pushRef<U>( L, const_cast<U*>( &r ), owner );
					else push<U>( L, std::move( r ) );
					return 1;
				}
				else if constexpr ( std::is_pointer_v<U> && is_native_v<std::remove_cv_t<std::remove_pointer_t<U>>> ) { pushRef( L, const_cast<std::remove_cv_t<std::remove_pointer_t<U>>*>( r ), owner ); return 1; }
				else if constexpr ( is_tuple<U>::value ) return std::apply( [L, owner]( auto&&... v ) { return ( 0 + ... + put<decltype(v)>( L, std::forward<decltype(v)>( v ), owner ) ); }, std::forward<R>( r ) );
				else if constexpr ( std::is_lvalue_reference_v<R> ) return sol::stack::push_reference( L, r ); // (a Sol type returned by reference stays one, as Sol's own call did)
				else return sol::stack::push( L, std::forward<R>( r ) );
			}

			// a function (free, or a member: self is argument 1) as a lua_CFunction: one small function per binding; what it hands out by reference
			// is of the entity argument 1 is of
			template<auto F, typename R, typename... A, size_t... I>
			int invoke( lua_State* L, R(*)(A...), std::index_sequence<I...> ) {
				if constexpr ( std::is_void_v<R> ) { F( Arg<A>::get( L, int( I ) + 1 )... ); return 0; }
				else { const size_t owner = ownerAt( L, 1 ); return put<R>( L, F( Arg<A>::get( L, int( I ) + 1 )... ), owner ); }
			}
			template<auto F, typename R, typename C, typename... A, size_t... I>
			int invoke( lua_State* L, R(C::*)(A...), std::index_sequence<I...> ) {
				C& self = check<C>( L, 1 );
				if constexpr ( std::is_void_v<R> ) { (self.*F)( Arg<A>::get( L, int( I ) + 2 )... ); return 0; }
				else { const size_t owner = ownerAt( L, 1 ); return put<R>( L, (self.*F)( Arg<A>::get( L, int( I ) + 2 )... ), owner ); }
			}
			template<auto F, typename R, typename C, typename... A, size_t... I>
			int invoke( lua_State* L, R(C::*)(A...) const, std::index_sequence<I...> ) {
				const C& self = check<C>( L, 1 );
				if constexpr ( std::is_void_v<R> ) { (self.*F)( Arg<A>::get( L, int( I ) + 2 )... ); return 0; }
				else { const size_t owner = ownerAt( L, 1 ); return put<R>( L, (self.*F)( Arg<A>::get( L, int( I ) + 2 )... ), owner ); }
			}
			template<typename F> struct Arity;
			template<typename R, typename... A> struct Arity<R(*)(A...)> { static constexpr int args = sizeof...(A), self = 0; };
			template<typename R, typename C, typename... A> struct Arity<R(C::*)(A...)> { static constexpr int args = sizeof...(A), self = 1; };
			template<typename R, typename C, typename... A> struct Arity<R(C::*)(A...) const> { static constexpr int args = sizeof...(A), self = 1; };
			template<auto F> int bind( lua_State* L ) { return invoke<F>( L, F, std::make_index_sequence<Arity<decltype(F)>::args>{} ); }

			// whether these arguments are F's: count, then each by its type
			template<typename R, typename... A, size_t... I> bool takes( lua_State* L, int first, R(*)(A...), std::index_sequence<I...> ) { return ( true && ... && Arg<A>::is( L, first + int( I ) ) ); }
			template<typename R, typename C, typename... A, size_t... I> bool takes( lua_State* L, int first, R(C::*)(A...), std::index_sequence<I...> ) { return to<C>( L, first ) && ( true && ... && Arg<A>::is( L, first + 1 + int( I ) ) ); }
			template<typename R, typename C, typename... A, size_t... I> bool takes( lua_State* L, int first, R(C::*)(A...) const, std::index_sequence<I...> ) { return to<C>( L, first ) && ( true && ... && Arg<A>::is( L, first + 1 + int( I ) ) ); }
			template<auto F> bool takes( lua_State* L ) {
				using A = Arity<decltype(F)>;
				return lua_gettop( L ) == A::args + A::self && takes( L, 1, F, std::make_index_sequence<A::args>{} );
			}
			// the first of F... that takes the arguments
			template<auto... F> int overload( lua_State* L ) {
				int pushed = -1;
				( void ) ( ( takes<F>( L ) ? ( pushed = bind<F>( L ), true ) : false ) || ... );
				if ( pushed < 0 ) return luaL_error( L, "no overload takes these arguments" );
				return pushed;
			}
			// one function as is, several as an overload
			template<auto F, auto... G> constexpr lua_CFunction function() { if constexpr ( sizeof...(G) == 0 ) return &bind<F>; else return &overload<F, G...>; }
			// a function into a table Sol created (the engine's global tables: entities, io, settings...)
			template<auto... F> void set( const sol::table& table, const char* name ) {
				lua_State* L = table.lua_state();
				table.push();
				lua_pushcfunction( L, function<F...>() );
				lua_setfield( L, -2, name );
				lua_pop( L, 1 );
			}
			// T default-constructed (Sol gave a type registered without constructors a `new` doing this)
			template<typename T> T make() { return T{}; }
			// a class table called: argument 1 is the table
			template<auto... F> int construct( lua_State* L ) { lua_remove( L, 1 ); return overload<F...>( L ); }

			// a field is data: where it is and how its type is read and written (one pair per type, not per field)
			struct Field {
				void (*get)( lua_State*, void*, size_t owner );
				void (*set)( lua_State*, int, void* );
				uint32_t offset;
			};
			template<typename M> void getField( lua_State* L, void* p, size_t owner ) { put<M&>( L, *static_cast<M*>( p ), owner ); }
			template<typename M> void setField( lua_State* L, int i, void* p ) { *static_cast<M*>( p ) = Arg<M>::get( L, i ); }
			template<typename> struct Member;
			template<typename C, typename M> struct Member<M C::*> { using type = M; using owner = C; };
			template<auto P> uint32_t offsetOf() {
				static_assert( sizeof( P ) == sizeof( std::ptrdiff_t ), "a data member pointer is its offset (Itanium ABI)" );
				auto p = P; std::ptrdiff_t offset; std::memcpy( &offset, &p, sizeof( offset ) );
				return uint32_t( offset );
			}

			// index and newindex share a table (upvalue 1): name -> method, or -> Field (light userdata)
			int index( lua_State* L );
			int newindex( lua_State* L );
			template<typename T> int gc( lua_State* L ) { // (a value's object is in its own block; a reference's is not)
				void* block = lua_touserdata( L, 1 );
				T* object = block ? *static_cast<T**>( block ) : nullptr;
				if ( object && object == valuePlace( block, alignof(T) ) ) object->~T();
				return 0;
			}
			template<typename T> int equals( lua_State* L ) { T* a = to<T>( L, 1 ); T* b = to<T>( L, 2 ); lua_pushboolean( L, a && b && *a == *b ); return 1; }
			template<typename T> int same( lua_State* L ) { T* a = to<T>( L, 1 ); lua_pushboolean( L, a && a == to<T>( L, 2 ) ); return 1; } // (Sol's == without an operator==: the same object)
			template<typename T> int less( lua_State* L ) { lua_pushboolean( L, check<T>( L, 1 ) < check<T>( L, 2 ) ); return 1; }
			template<typename T> int lessEqual( lua_State* L ) { lua_pushboolean( L, check<T>( L, 1 ) <= check<T>( L, 2 ) ); return 1; }

			// Class<T>( L, "Name" ).field<&T::x>( "x" ).method<&f>( "f" ).meta( "__add", bind<&g> ).global( "Name", construct<...> ).done()
			template<typename T> struct Class {
				lua_State* L;
				int table, metatable;
				Class( lua_State* L, const char* name ) : L( L ) {
					Type<T>::name = name;
					lua_newtable( L ); table = lua_gettop( L );
					lua_newtable( L ); metatable = lua_gettop( L );
					lua_pushvalue( L, table ); lua_pushcclosure( L, &native::index, 1 ); lua_setfield( L, metatable, "__index" );
					lua_pushvalue( L, table ); lua_pushcclosure( L, &native::newindex, 1 ); lua_setfield( L, metatable, "__newindex" );
					// what Sol added on its own from T's operators (automagic)
					if constexpr ( requires( const T& a, const T& b ) { bool( a == b ); } ) meta( "__eq", &equals<T> ); else meta( "__eq", &same<T> );
					if constexpr ( requires( const T& a, const T& b ) { bool( a < b ); } ) meta( "__lt", &less<T> );
					if constexpr ( requires( const T& a, const T& b ) { bool( a <= b ); } ) meta( "__le", &lessEqual<T> );
					if constexpr ( !std::is_trivially_destructible_v<T> ) meta( "__gc", &gc<T> );
					Type<T>::meta = lua_topointer( L, metatable );
					markNative( Type<T>::meta );
					lua_pushvalue( L, metatable ); Type<T>::ref = luaL_ref( L, LUA_REGISTRYINDEX );
				}
				template<auto... F> Class& method( const char* name ) {
					lua_pushcfunction( L, function<F...>() );
					lua_setfield( L, table, name );
					return *this;
				}
				template<auto P> Class& field( const char* name ) {
					using M = typename Member<decltype(P)>::type;
					static const Field f{ &getField<M>, &setField<M>, offsetOf<P>() };
					lua_pushlightuserdata( L, const_cast<Field*>( &f ) ); lua_setfield( L, table, name );
					return *this;
				}
				Class& meta( const char* name, lua_CFunction f ) { lua_pushcfunction( L, f ); lua_setfield( L, metatable, name ); return *this; }
				// a hand-written method, its upvalues the top `upvalues` values of the stack
				Class& closure( const char* name, lua_CFunction f, int upvalues = 0 ) { lua_pushcclosure( L, f, upvalues ); lua_setfield( L, table, name ); return *this; }
				// a global class table: the methods (Name.f( a, b ) as with Sol), called to construct (none: calling it is an error, as with Sol)
				Class& global( const char* name, lua_CFunction constructor = nullptr ) {
					lua_newtable( L ); const int global = lua_gettop( L );
					lua_pushnil( L );
					while ( lua_next( L, table ) ) {
						if ( lua_type( L, -1 ) == LUA_TFUNCTION ) { lua_pushvalue( L, -2 ); lua_insert( L, -2 ); lua_rawset( L, global ); }
						else lua_pop( L, 1 );
					}
					if ( constructor ) { lua_newtable( L ); lua_pushcfunction( L, constructor ); lua_setfield( L, -2, "__call" ); lua_setmetatable( L, global ); }
					lua_setglobal( L, name );
					return *this;
				}
				void done() { lua_settop( L, table - 1 ); }
			};
		}
	}
}

// Sol's hooks for a type of ours (found by ADL in its namespace): Sol's bindings take it, and give it as Sol gave its own
// usertype: a T* or std::ref is a reference, a plain push of a T or a T& a copy (Sol makes a T& that a function returns or a
// member read into a pointer itself: a reference; a container's elements pushed as T& are copies, else they would dangle)
#define LIMEN_LUA_NATIVE( NS, TYPE ) \
	template<> inline constexpr bool ext::lua::native::is_native_v<NS::TYPE> = true;\
	namespace NS {\
		template<typename Handler> inline bool sol_lua_check( sol::types<TYPE>, lua_State* L, int i, Handler&& handler, sol::stack::record& tracking ) {\
			tracking.use( 1 );\
			if ( ext::lua::native::to<TYPE>( L, i ) ) return true;\
			handler( L, i, sol::type::userdata, sol::type_of( L, i ), "" );\
			return false;\
		}\
		inline TYPE sol_lua_get( sol::types<TYPE>, lua_State* L, int i, sol::stack::record& tracking ) { tracking.use( 1 ); return ext::lua::native::check<TYPE>( L, i ); }\
		inline TYPE& sol_lua_get( sol::types<TYPE&>, lua_State* L, int i, sol::stack::record& tracking ) { tracking.use( 1 ); return ext::lua::native::check<TYPE>( L, i ); }\
		inline const TYPE& sol_lua_get( sol::types<const TYPE&>, lua_State* L, int i, sol::stack::record& tracking ) { tracking.use( 1 ); return ext::lua::native::check<TYPE>( L, i ); }\
		inline TYPE* sol_lua_get( sol::types<TYPE*>, lua_State* L, int i, sol::stack::record& tracking ) { tracking.use( 1 ); return lua_isnoneornil( L, i ) ? nullptr : &ext::lua::native::check<TYPE>( L, i ); }\
		inline int sol_lua_push( sol::types<TYPE>, lua_State* L, const TYPE& v ) { ext::lua::native::push<TYPE>( L, v ); return 1; }\
		inline int sol_lua_push( sol::types<TYPE&>, lua_State* L, TYPE& v ) { ext::lua::native::push<TYPE>( L, v ); return 1; }\
		inline int sol_lua_push( sol::types<const TYPE&>, lua_State* L, const TYPE& v ) { ext::lua::native::push<TYPE>( L, v ); return 1; }\
		inline int sol_lua_push( sol::types<TYPE*>, lua_State* L, TYPE* v ) { ext::lua::native::pushRef<TYPE>( L, v ); return 1; }\
		inline int sol_lua_push( sol::types<const TYPE*>, lua_State* L, const TYPE* v ) { ext::lua::native::pushRef<TYPE>( L, const_cast<TYPE*>( v ) ); return 1; }\
		inline int sol_lua_push( sol::types<std::reference_wrapper<TYPE>>, lua_State* L, std::reference_wrapper<TYPE> v ) { ext::lua::native::pushRef<TYPE>( L, &v.get() ); return 1; }\
	}

// for a type that is only ever handed out by reference (an entity), declared where its header cannot be included (lua.h) and
// defined beside its binding: Sol's bindings take a T& / T* and give a T* or std::ref as a reference; no copy is offered
#define LIMEN_LUA_NATIVE_REFERENCES( NS, TYPE ) \
	template<> inline constexpr bool ext::lua::native::is_native_v<NS::TYPE> = true;\
	namespace NS {\
		template<typename Handler> inline bool sol_lua_check( sol::types<TYPE>, lua_State* L, int i, Handler&& handler, sol::stack::record& tracking ) {\
			tracking.use( 1 );\
			if ( ext::lua::native::to<TYPE>( L, i ) ) return true;\
			handler( L, i, sol::type::userdata, sol::type_of( L, i ), "" );\
			return false;\
		}\
		LIMEN_API TYPE& sol_lua_get( sol::types<TYPE&>, lua_State* L, int i, sol::stack::record& tracking );\
		LIMEN_API const TYPE& sol_lua_get( sol::types<const TYPE&>, lua_State* L, int i, sol::stack::record& tracking );\
		LIMEN_API TYPE* sol_lua_get( sol::types<TYPE*>, lua_State* L, int i, sol::stack::record& tracking );\
		LIMEN_API int sol_lua_push( sol::types<TYPE*>, lua_State* L, TYPE* v );\
		LIMEN_API int sol_lua_push( sol::types<const TYPE*>, lua_State* L, const TYPE* v );\
		LIMEN_API int sol_lua_push( sol::types<std::reference_wrapper<TYPE>>, lua_State* L, std::reference_wrapper<TYPE> v );\
	}
#define LIMEN_LUA_NATIVE_REFERENCES_DEFINE( NS, TYPE ) \
	NS::TYPE& NS::sol_lua_get( sol::types<NS::TYPE&>, lua_State* L, int i, sol::stack::record& tracking ) { tracking.use( 1 ); return ext::lua::native::check<NS::TYPE>( L, i ); }\
	const NS::TYPE& NS::sol_lua_get( sol::types<const NS::TYPE&>, lua_State* L, int i, sol::stack::record& tracking ) { tracking.use( 1 ); return ext::lua::native::check<NS::TYPE>( L, i ); }\
	NS::TYPE* NS::sol_lua_get( sol::types<NS::TYPE*>, lua_State* L, int i, sol::stack::record& tracking ) { tracking.use( 1 ); return lua_isnoneornil( L, i ) ? nullptr : &ext::lua::native::check<NS::TYPE>( L, i ); }\
	int NS::sol_lua_push( sol::types<NS::TYPE*>, lua_State* L, NS::TYPE* v ) { ext::lua::native::pushRef<NS::TYPE>( L, v ); return 1; }\
	int NS::sol_lua_push( sol::types<const NS::TYPE*>, lua_State* L, const NS::TYPE* v ) { ext::lua::native::pushRef<NS::TYPE>( L, const_cast<NS::TYPE*>( v ) ); return 1; }\
	int NS::sol_lua_push( sol::types<std::reference_wrapper<NS::TYPE>>, lua_State* L, std::reference_wrapper<NS::TYPE> v ) { ext::lua::native::pushRef<NS::TYPE>( L, &v.get() ); return 1; }

// as LIMEN_LUA_NATIVE, for a type whose header lua.h does not include: declared there (the type forward declared), defined beside
// its binding (where it is complete)
#define LIMEN_LUA_NATIVE_DECLARE( NS, TYPE ) \
	template<> inline constexpr bool ext::lua::native::is_native_v<NS::TYPE> = true;\
	namespace NS {\
		template<typename Handler> inline bool sol_lua_check( sol::types<TYPE>, lua_State* L, int i, Handler&& handler, sol::stack::record& tracking ) {\
			tracking.use( 1 );\
			if ( ext::lua::native::to<TYPE>( L, i ) ) return true;\
			handler( L, i, sol::type::userdata, sol::type_of( L, i ), "" );\
			return false;\
		}\
		LIMEN_API TYPE sol_lua_get( sol::types<TYPE>, lua_State* L, int i, sol::stack::record& tracking );\
		LIMEN_API TYPE& sol_lua_get( sol::types<TYPE&>, lua_State* L, int i, sol::stack::record& tracking );\
		LIMEN_API const TYPE& sol_lua_get( sol::types<const TYPE&>, lua_State* L, int i, sol::stack::record& tracking );\
		LIMEN_API TYPE* sol_lua_get( sol::types<TYPE*>, lua_State* L, int i, sol::stack::record& tracking );\
		LIMEN_API int sol_lua_push( sol::types<TYPE>, lua_State* L, const TYPE& v );\
		LIMEN_API int sol_lua_push( sol::types<TYPE&>, lua_State* L, TYPE& v );\
		LIMEN_API int sol_lua_push( sol::types<const TYPE&>, lua_State* L, const TYPE& v );\
		LIMEN_API int sol_lua_push( sol::types<TYPE*>, lua_State* L, TYPE* v );\
		LIMEN_API int sol_lua_push( sol::types<const TYPE*>, lua_State* L, const TYPE* v );\
		LIMEN_API int sol_lua_push( sol::types<std::reference_wrapper<TYPE>>, lua_State* L, std::reference_wrapper<TYPE> v );\
	}
#define LIMEN_LUA_NATIVE_DEFINE( NS, TYPE ) \
	NS::TYPE NS::sol_lua_get( sol::types<NS::TYPE>, lua_State* L, int i, sol::stack::record& tracking ) { tracking.use( 1 ); return ext::lua::native::check<NS::TYPE>( L, i ); }\
	NS::TYPE& NS::sol_lua_get( sol::types<NS::TYPE&>, lua_State* L, int i, sol::stack::record& tracking ) { tracking.use( 1 ); return ext::lua::native::check<NS::TYPE>( L, i ); }\
	const NS::TYPE& NS::sol_lua_get( sol::types<const NS::TYPE&>, lua_State* L, int i, sol::stack::record& tracking ) { tracking.use( 1 ); return ext::lua::native::check<NS::TYPE>( L, i ); }\
	NS::TYPE* NS::sol_lua_get( sol::types<NS::TYPE*>, lua_State* L, int i, sol::stack::record& tracking ) { tracking.use( 1 ); return lua_isnoneornil( L, i ) ? nullptr : &ext::lua::native::check<NS::TYPE>( L, i ); }\
	int NS::sol_lua_push( sol::types<NS::TYPE>, lua_State* L, const NS::TYPE& v ) { ext::lua::native::push<NS::TYPE>( L, v ); return 1; }\
	int NS::sol_lua_push( sol::types<NS::TYPE&>, lua_State* L, NS::TYPE& v ) { ext::lua::native::push<NS::TYPE>( L, v ); return 1; }\
	int NS::sol_lua_push( sol::types<const NS::TYPE&>, lua_State* L, const NS::TYPE& v ) { ext::lua::native::push<NS::TYPE>( L, v ); return 1; }\
	int NS::sol_lua_push( sol::types<NS::TYPE*>, lua_State* L, NS::TYPE* v ) { ext::lua::native::pushRef<NS::TYPE>( L, v ); return 1; }\
	int NS::sol_lua_push( sol::types<const NS::TYPE*>, lua_State* L, const NS::TYPE* v ) { ext::lua::native::pushRef<NS::TYPE>( L, const_cast<NS::TYPE*>( v ) ); return 1; }\
	int NS::sol_lua_push( sol::types<std::reference_wrapper<NS::TYPE>>, lua_State* L, std::reference_wrapper<NS::TYPE> v ) { ext::lua::native::pushRef<NS::TYPE>( L, &v.get() ); return 1; }
