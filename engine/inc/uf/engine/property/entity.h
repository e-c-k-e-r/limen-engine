#pragma once

#include <uf/engine/property/property.h>
#include <uf/engine/entity/entity.h>

namespace uf {
	namespace property {
		// binds a component's table to the entities that have it, once per behavior metadata; `changed` applies a property change
		template<Described C> void bind( void (*changed)( uf::Entity&, const Property& ) = nullptr, void (*upgrade)( ext::json::Value& ) = nullptr ) {
			uf::property::bind( Binding{ &C::properties(), []( uf::Entity& entity ) -> void* { return entity.hasComponent<C>() ? (void*) &entity.getComponent<C>() : nullptr; }, changed, upgrade } );
		}
	}
}
