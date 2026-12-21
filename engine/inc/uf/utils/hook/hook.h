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


namespace pod {
	struct UF_API Hook {
		typedef uf::PointeredUserdata userdata_t;
		typedef std::function<pod::Hook::userdata_t(const pod::Hook::userdata_t&)> function_t;

		size_t uid;
		struct Type {
			UF_USERDATA_CTTI_TYPE hash;
			size_t size;
		} type;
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
		typedef uf::stl::unordered_map<name_t, std::shared_ptr<entries_t>> container_t;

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

		size_t addHook( const name_t& name, const pod::Hook::function_t& callback, const pod::Hook::Type& = {UF_USERDATA_CTTI(void), 0} );
		size_t addHook( const name_t& name, const std::function<void()>& callback );
		return_t call( const name_t& name, const argument_t& payload = {} );
		
		template<typename Arg> size_t addHook( const name_t& name, const std::function<void(Arg)>& callback );
		template<typename R, typename Arg> size_t addHook( const name_t& name, const std::function<R(Arg)>& callback );
		template<typename Function> size_t addHook( const name_t& name, const Function& lambda );
		template<typename T> return_t call( const name_t& name, const T& payload );
	};
	
	extern UF_API uf::Hooks hooks;
}

#include "function_traits.inl"
#include "hook.inl"