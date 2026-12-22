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
	struct UF_API Hook {
		typedef uf::PointeredUserdata userdata_t;
		typedef std::function<pod::Hook::userdata_t(const pod::Hook::userdata_t&)> function_t;

		// what a hook is given: nothing (a notification), a payload of one type, or any (a script's handler: whatever it is called with)
		struct Type {
			UF_USERDATA_CTTI_TYPE hash = UF_USERDATA_CTTI(void);
			size_t size = 0;
			bool any = false;

			bool none() const { return !any && size == 0; }
			bool same( const Type& other ) const { return hash == other.hash && size == other.size && any == other.any; }
		};
		// a described payload type (uf::property::Described): its table, and a default one, what a table or JSON is read into
		struct Described {
			const uf::property::Table* properties = nullptr;
			userdata_t (*make)() = nullptr;
		};

		size_t uid;
		Type type;
		function_t callback;
	};
}


namespace uf {
	class UF_API Hooks {
	public:
		typedef uf::hashed_string name_t;
		struct Entry {
			pod::Hook hook;
			std::atomic<bool> removed{ false };
			// muted: skipped by call(), its entity is out of the scene; missed: a notification (a call that says nothing) skipped meanwhile
			std::atomic<bool> muted{ false }, missed{ false };
		};
		typedef uf::stl::vector<std::shared_ptr<Entry>> entries_t;
		// what a name's hooks are given, one type a name: known from its first hook that takes a payload or nothing, or its declaration
		struct Payload {
			bool known = false;
			pod::Hook::Type type;
			const pod::Hook::Described* described = nullptr;
		};
		struct Name {
			std::shared_ptr<entries_t> entries;
			Payload payload;
			bool declared = false; // its payload is kept while it has no hooks
		};
		typedef uf::stl::unordered_map<name_t, Name> container_t;

		typedef pod::Hook::userdata_t argument_t;
		typedef uf::stl::vector<pod::Hook::userdata_t> return_t;

		// hook-call stream observer (headless push event stream); empty = zero cost (one predictable branch in call)
		// names are hashed at the call site, so whoever wants human-readable event names has to intern the text itself (console's headless watch/event does)
		std::function<void(const name_t&, const pod::Hook::userdata_t&)> callObserver;
	protected:
		static std::atomic<size_t> uids;
		uf::Hooks::container_t m_container;
		mutable std::shared_mutex m_mutex;
	public:
		bool exists( const name_t& name );
		void removeHook( const name_t& name, size_t uid );
		void removeHooks();
		// mutes a hook, or hears it again: then a notification it missed meanwhile is said to it once
		void mute( const name_t& name, size_t uid, bool muted );

		// 0: refused, the name's hooks take another type
		size_t addHook( const name_t& name, const pod::Hook::function_t& callback, const pod::Hook::Type& = {} );
		size_t addHook( const name_t& name, const std::function<void()>& callback );
		// a payload of another type than the name's is refused; a hook hears a payload of its type, nothing if it takes nothing, anything if it takes any
		return_t call( const name_t& name, const argument_t& payload = {} );

		// a name's payload type before a hook of it is added, kept while it has none (what a script or the console sends it is made as one); false: it has another
		bool declare( const name_t& name, const pod::Hook::Type& );
		template<typename T> bool declare( const name_t& name );
		Payload payloadOf( const name_t& name ) const;

		// described payload types by their hash, each registered as a hook takes it, declares it or is called with it; null: none, or not described
		static const pod::Hook::Described* described( UF_USERDATA_CTTI_TYPE );
		static const pod::Hook::Described* describe( UF_USERDATA_CTTI_TYPE, const pod::Hook::Described& );
		template<typename T> static const pod::Hook::Described* describe();
		template<typename T> static pod::Hook::Type typeOf();
		static uf::stl::string nameOf( const pod::Hook::Type& );

		// JSON as text is only read and written through a type's table: a payload of the name's type from JSON (the console's, a description's
		// action); "" or why not: a type with no table, a name of nothing given more than {}, a name of no type given any
		uf::stl::string fromJson( const name_t& name, const ext::json::Value&, pod::Hook::userdata_t& ) const;
		// a described payload's properties; false: it is not
		static bool toJson( const pod::Hook::userdata_t&, ext::json::Value& );
		// a copy of a payload to call with later (a queued one, a window's event), its type described
		template<typename T> static pod::Hook::userdata_t payload( const T& );

		template<typename Arg> size_t addHook( const name_t& name, const std::function<void(Arg)>& callback );
		template<typename R, typename Arg> size_t addHook( const name_t& name, const std::function<R(Arg)>& callback );
		template<typename Function> size_t addHook( const name_t& name, const Function& lambda );
		template<typename T> return_t call( const name_t& name, const T& payload );
	};

	extern UF_API uf::Hooks hooks;
}

#include "function_traits.inl"
#include "hook.inl"
