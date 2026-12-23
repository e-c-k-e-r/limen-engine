#pragma once

#include <limen/config.h>
#include <limen/engine/entity/entity.h>
#include <limen/utils/init/init.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/memory/unordered_map.h>
#include <typeindex>
#include <functional>

#define LIMEN_INSTANTIATOR_ANNOUNCE 0

namespace limen {
	namespace instantiator {
		class LIMEN_API Instantiator {
		public:
			typedef std::function<limen::Entity*()> function_t;
			typedef limen::stl::vector<limen::stl::string> behaviors_t;
			function_t function;
			behaviors_t behaviors;
		};

		template<typename C>
		class LIMEN_API NamedTypes {
		public:
			typedef TYPE_INDEX_T type_t;
			typedef limen::stl::unordered_map<type_t, limen::stl::string> container_t;
			typedef limen::stl::unordered_map<limen::stl::string, C> map_t;

			type_t getType( const limen::stl::string& name );
			template<typename T> type_t getType();
			template<typename T> limen::stl::string getName();

			bool has( const limen::stl::string& name, bool = true );
			template<typename T> bool has( bool = true );

			template<typename T> void add( const limen::stl::string& name, const C& c );
			void addByType( type_t type, const limen::stl::string& name, const C& c );
			bool remove( const limen::stl::string& name );

			C& get( const limen::stl::string& name );
			template<typename T> C& get();
			C& getByType( type_t type );

			C& operator[]( const limen::stl::string& name );
		private:
			container_t names;
			limen::stl::unordered_map<limen::stl::string, type_t> types; // names' types (looked up by name was a walk of every type)
			map_t map;
		};
	}
}

namespace limen {
	namespace instantiator {
		limen::Entity* LIMEN_API alloc( size_t );
		template<typename T> T* alloc();
		void LIMEN_API free( limen::Entity* ); // destroyed, destructed, its memory given back
		void LIMEN_API release( limen::Entity* ); // its memory alone (operator delete's: the destructor has run)
		bool LIMEN_API valid( limen::Entity* );

		size_t LIMEN_API collect( bool everything = false ); // frees what was queued before the last collect (everything: all of it)

		void LIMEN_API addObject( TYPE_INDEX_T type, const limen::stl::string& name, const Instantiator& instantiator );
		template<typename T> void registerObject( const limen::stl::string& name );
		template<typename T> void registerBinding( const limen::stl::string& name );
		void LIMEN_API registerBehavior( const limen::stl::string& name, const pod::Behavior& );
		bool LIMEN_API unregisterBehavior( const limen::stl::string& name );
		void LIMEN_API registerBinding( const limen::stl::string& object, const limen::stl::string& behavior );
		bool LIMEN_API unregisterBinding( const limen::stl::string& object, const limen::stl::string& behavior );
		bool LIMEN_API unregisterObject( const limen::stl::string& name );

		bool LIMEN_API hasObject( const limen::stl::string& name, bool byName = true );
		bool LIMEN_API objectBehaviors( const limen::stl::string& name, limen::stl::vector<limen::stl::string>& out );
		const pod::Behavior* LIMEN_API behaviorOf( const limen::stl::string& name );
		limen::stl::string LIMEN_API behaviorNameOf( const pod::Behavior* behavior );
		size_t LIMEN_API behaviorCount();

		Instantiator& LIMEN_API objectOf( TYPE_INDEX_T type );
		Instantiator& LIMEN_API objectOf( const limen::stl::string& name );
		template<typename T> Instantiator& objectOf();

		limen::Entity& LIMEN_API instantiate( const limen::stl::string& );
		template<typename T> T& instantiate();
		template<typename T> T* _instantiate();

		void LIMEN_API queueDeletion( limen::Entity& );

		void LIMEN_API attach( const limen::stl::string&, limen::Entity& );
		template<typename T> void attach( limen::Entity& );

		void LIMEN_API detach( const limen::stl::string&, limen::Entity& );
		template<typename T> void detach( limen::Entity& );
	};
}

#include "instantiator.inl"
#include "macros.inl"
