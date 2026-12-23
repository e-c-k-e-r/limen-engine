#pragma once

#include <limen/config.h>
#include <limen/engine/behavior/behavior.h>
#include <limen/ext/json/json.h>
#include <limen/utils/memory/vector.h>
#include <limen/utils/resolvable/resolvable.h>
#include <limen/engine/asset/payload.h>
#include <limen/utils/hook/hook.h>
#include <limen/utils/time/time.h>

#include <limen/utils/memory/pool.h>

#include <functional>
#include <memory>

namespace limen {
	namespace description { struct Description; struct Placement; }

	class LIMEN_API Entity : public limen::Behaviors {
	public:
		typedef limen::stl::vector<limen::Entity*> container_t;
		static limen::Entity null;

		static pod::Timer<long long> timer;
		static bool assertionLoad;
		static bool deferLazyCalls;

	protected:
		static std::size_t uids;

		limen::Entity* m_parent = NULL;
		limen::Entity::container_t m_children;

		std::size_t m_uid = 0;
		limen::stl::string m_name = "Entity";

	public:
		static limen::MemoryPool memoryPool;

		Entity();
		Entity( const Entity& ) = delete;
		Entity& operator=( const Entity& ) = delete;
		Entity( Entity&& ) = delete;
		Entity& operator=( Entity&& ) = delete;
		~Entity();
		// identifiers
		bool isValid() const;
		const limen::stl::string& name() const;
		std::size_t uid() const;
		void setName( const limen::stl::string& );
		// cast to other Entity classes, avoid nasty shit like *((limen::Object*) &entity)
		template<typename T> T& as();
		template<typename T> const T& as() const;
		// parent-child relationship
		bool hasParent() const;
		template<typename T=limen::Entity> T& getParent();
		template<typename T=limen::Entity> T& getRootParent();
		template<typename T=limen::Entity> const T& getParent() const;
		template<typename T=limen::Entity> const T& getRootParent() const;

		template<typename T=limen::Entity> pod::Resolvable<T> resolvable();

		bool operator==( const limen::Entity& ) const ;

		void setUid();
		void unsetUid();
		void hideUid(); // find() skips it but its uid stays: removed, not yet freed

		void setParent();
		void setParent( limen::Entity& parent );

		limen::Entity& addChild( limen::Entity& child );
		void addChild( limen::Entity* child );
		void moveChild( limen::Entity& child );
		void removeChild( limen::Entity& child );

		limen::Entity::container_t& getChildren();
		const limen::Entity::container_t& getChildren() const;
		// use instantiate to allocate
		void* operator new(size_t, const limen::stl::string& = "");
		void operator delete(void*);
		// search
		limen::Entity* findByName( const limen::stl::string& name );
		limen::Entity* findByUid( std::size_t id );
		const limen::Entity* findByName( const limen::stl::string& name ) const;
		const limen::Entity* findByUid( std::size_t id ) const;
		// filters
		void process( std::function<void(limen::Entity*)> );
		void process( std::function<void(limen::Entity*, int)>, int depth = 0 );
		// globals
		static limen::Entity* globalFindByUid( size_t id );
		// uid -> live entity, nullptr if none; uids are never reused so a stale uid is safe
		static limen::Entity* find( size_t uid );
		static bool alive( const limen::Entity* pointer, size_t uid );
		static limen::Entity* globalFindByName( const limen::stl::string& name );

		template<typename T=limen::Entity> static T& resolve( const pod::Resolvable<T>& );

		//
		bool reload();
		bool load( const limen::stl::string&, bool = false );
		bool load( const ext::json::Value& );
		// instantiates a description under its parent: name, transform replacing the current one, behaviors of its class, itself and its prefabs,
		// queued assets and children; behaviors read their values from it as they initialize
		// the description is the cache's, not owned, or its own; limen::description::Placement is applied over it
		bool load( const limen::description::Description& );
		bool load( const limen::description::Description&, limen::description::Placement&& );
		bool load( std::shared_ptr<const limen::description::Description>, limen::description::Placement&& );

		limen::Entity& createChild( bool = true );

		limen::Entity& loadChild( const ext::json::Value&, bool = true );
		limen::Entity* loadChildPointer( const ext::json::Value&, bool = true );
		std::size_t loadChildUid( const ext::json::Value&, bool = true );

		limen::Entity& loadChild( const limen::stl::string&, bool = true );
		limen::Entity* loadChildPointer( const limen::stl::string&, bool = true );
		std::size_t loadChildUid( const limen::stl::string&, bool = true );
		// a file's name as text (a JSON value can be made from text too)
		limen::Entity& loadChild( const char* filename, bool initialize = true ) { return loadChild( limen::stl::string( filename ), initialize ); }
		limen::Entity* loadChildPointer( const char* filename, bool initialize = true ) { return loadChildPointer( limen::stl::string( filename ), initialize ); }
		std::size_t loadChildUid( const char* filename, bool initialize = true ) { return loadChildUid( limen::stl::string( filename ), initialize ); }

		// a child instantiated from a description, the cache's and not owned, or its own
		limen::Entity& makeChild( const limen::description::Description&, bool = true );
		limen::Entity& makeChild( std::shared_ptr<const limen::description::Description>, bool = true );
		
		template<typename T> T loadChild( const ext::json::Value&, bool = true );
		template<typename T> T loadChild( const limen::stl::string&, bool = true );
		template<typename T> T loadChild( const char* filename, bool initialize = true ) { return loadChild<T>( limen::stl::string( filename ), initialize ); }

		inline limen::hashed_string formatHookName( const limen::stl::string_view& n );
		static inline limen::hashed_string formatHookName( const limen::stl::string_view& n, size_t uid, bool fetch = false );

		inline size_t resolveHookKey( size_t hash ) const { return hash; }
		inline size_t resolveHookKey( const limen::stl::string& name ) { return this->formatHookName(name); }
	
		template<typename T> size_t addHook( const size_t& name, T function );
		// a name without %UID% (or %P-UID%) is said to everyone: muted while it is out of the scene, mute
		template<typename T> size_t addHook( const limen::stl::string& name, T function );
		// a hook of a given type: a script's, of any
		size_t addHook( const limen::stl::string& name, const pod::Hook::function_t& function, const pod::Hook::Type& type );
		// its hook's id kept to take it away (unhook), and one said to everyone muted as it is; 0 (refused) as it is
		size_t bindHook( size_t name, size_t id );
		size_t globalHook( const limen::stl::string& name, const limen::hook::name_t& hashed, size_t id );

		template<typename K> inline void queueHook( const K& name, float timeout = 0 );
		template<typename K, typename V> inline void queueHook( const K& name, const V&, float = 0 );
		
		template<typename K, typename... Args> inline limen::hook::return_t lazyCallHook(const K& name, Args&&... args) {
			if ( limen::Object::deferLazyCalls ) {
				this->queueHook(name, std::forward<Args>(args)..., 0.0f);
				return {};
			}
			return this->callHook( name, std::forward<Args>(args)... );
		}

		template<typename K, typename... Args> inline limen::hook::return_t callHook( const K& name, Args&&... args ) {
			return limen::hook::call( this->resolveHookKey(name), std::forward<Args>(args)... );
		}

		limen::stl::string resolveURI( const limen::stl::string& filename, const limen::stl::string& root = "" );
		limen::asset::Payload resolveToPayload( const limen::stl::string& filename, const limen::stl::string& mime = "" );

		void queueDeletion();
		void unhook(); // the hooks it bound (addHook) taken away
		// its hooks said to everyone, muted as it leaves the scene (taken away by its region, queued for deletion) or heard again as it returns
		void mute( bool muted = true );
	};

	typedef limen::Entity Object;
}

namespace limen {
	namespace string {
		limen::stl::string LIMEN_API toString( const limen::Entity& object );
	}
}

#include "entity.inl"