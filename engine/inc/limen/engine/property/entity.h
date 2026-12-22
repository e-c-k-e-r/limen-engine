#pragma once

#include <limen/engine/property/property.h>
#include <limen/engine/entity/entity.h>

namespace limen {
	namespace property {
		// binds a component's table to the entities that have it, once per behavior metadata; `changed` applies a property change
		template<Described C> void bind( void (*changed)( limen::Entity&, const Property& ) = nullptr, void (*upgrade)( ext::json::Value& ) = nullptr ) {
			limen::property::bind( Binding{ &C::properties(), []( limen::Entity& entity ) -> void* { return entity.hasComponent<C>() ? (void*) &entity.getComponent<C>() : nullptr; }, changed, upgrade } );
		}
	}
}
