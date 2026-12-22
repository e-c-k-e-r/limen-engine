#pragma once

#include <uf/config.h>

#include <uf/utils/userdata/userdata.h>

#include <uf/utils/memory/string.h>
#include <uf/utils/memory/vector.h>
#include <uf/utils/memory/unordered_map.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/utils/string/hash.h>

#include <functional>
#include <type_traits>
#include <atomic>
#include <memory>
#include <shared_mutex>

#include "payloads.h"

namespace uf { namespace property { struct Table; } }

namespace pod {
	namespace Hook {
		typedef uf::Userdata userdata_t;
		typedef std::function<userdata_t(const userdata_t&)> function_t;

		// what a hook is given: nothing (a notification), a payload of one type, or any (a script's handler: whatever it is called with)
		struct UF_API Type {
			UF_USERDATA_CTTI_TYPE hash = UF_USERDATA_CTTI(void);
			size_t size = 0;
			bool any = false;

			bool none() const { return !any && size == 0; }
			bool same( const Type& other ) const { return hash == other.hash && size == other.size && any == other.any; }
		};
		// a described payload type (uf::property::Described): its table, and a default one, what a table or JSON is read into
		struct UF_API Described {
			const uf::property::Table* properties = nullptr;
			userdata_t (*make)() = nullptr;
		};
		// what a name's hooks are given, one type a name: known from its first hook that takes a payload or nothing, or its declaration
		struct UF_API Payload {
			bool known = false;
			Type type;
			const Described* described = nullptr;
		};
	}
}

namespace uf {
	namespace hook {
		// a hook: an id, what it is given, and the callable it owns; the registry keeps these
		class UF_API Hook {
		public:
			size_t uid = 0;
			pod::Hook::Type type;
			pod::Hook::function_t callback;
		};

		typedef uf::hashed_string name_t;
		typedef pod::Hook::userdata_t argument_t;
		typedef uf::stl::vector<pod::Hook::userdata_t> return_t;

		bool UF_API exists( const name_t& name );
		void UF_API remove( const name_t& name, size_t uid );
		void UF_API removeAll();
		// mutes a hook, or hears it again: then a notification it missed meanwhile is said to it once
		void UF_API mute( const name_t& name, size_t uid, bool muted );

		// 0: refused, the name's hooks take another type
		size_t UF_API add( const name_t& name, const pod::Hook::function_t& callback, const pod::Hook::Type& = {} );
		size_t UF_API add( const name_t& name, const std::function<void()>& callback );
		// a payload of another type than the name's is refused; a hook hears a payload of its type, nothing if it takes nothing, anything if it takes any
		return_t UF_API call( const name_t& name, const argument_t& payload = {} );

		// a name's payload type before a hook of it is added, kept while it has none (what a script or the console sends it is made as one); false: it has another
		bool UF_API declare( const name_t& name, const pod::Hook::Type& );
		template<typename T> bool declare( const name_t& name );
		pod::Hook::Payload UF_API payloadOf( const name_t& name );

		// described payload types by their hash, each registered as a hook takes it, declares it or is called with it; null: none, or not described
		const pod::Hook::Described* UF_API described( UF_USERDATA_CTTI_TYPE );
		const pod::Hook::Described* UF_API describe( UF_USERDATA_CTTI_TYPE, const pod::Hook::Described& );
		template<typename T> const pod::Hook::Described* describe();
		template<typename T> pod::Hook::Type typeOf();
		uf::stl::string UF_API nameOf( const pod::Hook::Type& );

		// JSON as text is only read and written through a type's table: a payload of the name's type from JSON (the console's, a description's
		// action); "" or why not: a type with no table, a name of nothing given more than {}, a name of no type given any
		uf::stl::string UF_API fromJson( const name_t& name, const ext::json::Value&, pod::Hook::userdata_t& );
		// a described payload's properties; false: it is not
		bool UF_API toJson( const pod::Hook::userdata_t&, ext::json::Value& );
		// a copy of a payload to call with later (a queued one, a window's event), its type described
		template<typename T> pod::Hook::userdata_t payload( const T& );

		// hook-call stream observer (headless push event stream); empty = zero cost (one predictable branch in call)
		// names are hashed at the call site, so whoever wants human-readable event names has to intern the text itself (console's headless watch/event does)
		void UF_API observe( std::function<void(const name_t&, const pod::Hook::userdata_t&)> callback );

		template<typename Arg> size_t add( const name_t& name, const std::function<void(Arg)>& callback );
		template<typename R, typename Arg> size_t add( const name_t& name, const std::function<R(Arg)>& callback );
		template<typename Function> size_t add( const name_t& name, const Function& lambda );
		template<typename T> return_t call( const name_t& name, const T& payload );
	}
}

#include "function_traits.inl"
#include "hook.inl"
