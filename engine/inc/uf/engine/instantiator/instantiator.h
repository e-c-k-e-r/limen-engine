#pragma once

#include <uf/config.h>
#include <uf/engine/entity/entity.h>
#include <uf/utils/singletons/pre_main.h>
#include <uf/utils/string/ext.h>
#include <uf/utils/memory/unordered_map.h>
#include <typeindex>
#include <functional>

#define UF_INSTANTIATOR_ANNOUNCE 0

namespace uf {
	namespace instantiator {
		class UF_API Instantiator {
		public:
			typedef std::function<uf::Entity*()> function_t;
			typedef uf::stl::vector<uf::stl::string> behaviors_t;
			function_t function;
			behaviors_t behaviors;
		};

		template<typename C>
		class UF_API NamedTypes {
		public:
			typedef TYPE_INDEX_T type_t;
			typedef uf::stl::unordered_map<type_t, uf::stl::string> container_t;
			typedef uf::stl::unordered_map<uf::stl::string, C> map_t;

			type_t getType( const uf::stl::string& name );
			template<typename T> type_t getType();
			template<typename T> uf::stl::string getName();

			bool has( const uf::stl::string& name, bool = true );
			template<typename T> bool has( bool = true );

			template<typename T> void add( const uf::stl::string& name, const C& c );
			void addByType( type_t type, const uf::stl::string& name, const C& c );

			C& get( const uf::stl::string& name );
			template<typename T> C& get();
			C& getByType( type_t type );

			C& operator[]( const uf::stl::string& name );
		private:
			container_t names;
			uf::stl::unordered_map<uf::stl::string, type_t> types; // names' types (looked up by name was a walk of every type)
			map_t map;
		};
	}
}

namespace uf {
	namespace instantiator {
		uf::Entity* UF_API alloc( size_t );
		template<typename T> T* alloc();
		void UF_API free( uf::Entity* ); // destroyed, destructed, its memory given back
		void UF_API release( uf::Entity* ); // its memory alone (operator delete's: the destructor has run)
		bool UF_API valid( uf::Entity* );

		size_t UF_API collect( bool everything = false ); // frees what was queued before the last collect (everything: all of it)

		void UF_API addObject( TYPE_INDEX_T type, const uf::stl::string& name, const Instantiator& instantiator );
		template<typename T> void registerObject( const uf::stl::string& name );
		template<typename T> void registerBinding( const uf::stl::string& name );
		void UF_API registerBehavior( const uf::stl::string& name, const pod::Behavior& );
		void UF_API registerBinding( const uf::stl::string& object, const uf::stl::string& behavior );

		bool UF_API hasObject( const uf::stl::string& name, bool byName = true );
		bool UF_API objectBehaviors( const uf::stl::string& name, uf::stl::vector<uf::stl::string>& out );
		const pod::Behavior* UF_API behaviorOf( const uf::stl::string& name );
		uf::stl::string UF_API behaviorNameOf( const pod::Behavior* behavior );
		size_t UF_API behaviorCount();

		Instantiator& UF_API objectOf( TYPE_INDEX_T type );
		Instantiator& UF_API objectOf( const uf::stl::string& name );
		template<typename T> Instantiator& objectOf();

		uf::Entity& UF_API instantiate( const uf::stl::string& );
		template<typename T> T& instantiate();
		template<typename T> T* _instantiate();

		void UF_API queueDeletion( uf::Entity& );

		void UF_API attach( const uf::stl::string&, uf::Entity& );
		template<typename T> void attach( uf::Entity& );

		void UF_API detach( const uf::stl::string&, uf::Entity& );
		template<typename T> void detach( uf::Entity& );
	};
}

#include "instantiator.inl"
#include "macros.inl"
