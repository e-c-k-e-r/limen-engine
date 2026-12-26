#pragma once

// an importer's own settings: its table of paths under `graph.` in a graph's description (`graph.valve.lod`), read as the engine's own
// limen::graph::Importer is. registered, they are bound to the root (the console and the editor get and set them, a change rebuilds the
// instance), a copy kept on the root as it enters, part of what a built model is shared by, written back where an edit changed them, and
// their older forms brought up to date. an importer reads them with importerSettings<T>( import )

#include <limen/engine/graph/graph.h>
#include <limen/engine/description/description.h>
#include <limen/engine/property/property.h>
#include <limen/utils/memory/writer.h>

namespace limen {
	namespace graph {
		struct LIMEN_API ImporterSettings {
			const limen::property::Table* table = nullptr; // under `graph.`
			void* (*of)( limen::Entity& ) = nullptr; // an instance root's copy, or null
			void (*keep)( const ImportContext&, limen::Entity& root ) = nullptr;
			void (*forget)( limen::Entity& root ) = nullptr;
			void (*key)( const ImportContext&, limen::stl::writer& ) = nullptr;
			void (*changes)( limen::Entity& root, const limen::stl::vector<const limen::description::Description*>& layers, limen::description::Builder& changed ) = nullptr;
			void (*upgrade)( ext::json::Value& ) = nullptr;
		};
		void LIMEN_API registerImporterSettings( const ImporterSettings& );
		bool LIMEN_API unregisterImporterSettings( const limen::property::Table* );
		const limen::stl::vector<ImporterSettings>& LIMEN_API registeredImporterSettings();
		// the engine's own importer table or a registered one: changing it builds the instance again
		bool LIMEN_API isImporterTable( const limen::property::Table* );

		template<typename T> const limen::property::Table& importerTableOf() {
			static const auto table = limen::property::prefixed( T::properties(), "graph", T::properties().name );
			return table;
		}
		template<typename T> T importerSettings( const ImportContext& import ) {
			T read;
			limen::description::load( limen::graph::layersOf( import ), importerTableOf<T>(), &read );
			return read;
		}
		template<typename T> void registerImporterSettings( void (*upgrade)( ext::json::Value& ) = nullptr ) {
			ImporterSettings settings;
			settings.table = &importerTableOf<T>();
			settings.of = []( limen::Entity& e ) -> void* { return e.hasComponent<limen::graph::Instance>() && e.hasComponent<T>() ? (void*) &e.getComponent<T>() : nullptr; };
			settings.keep = []( const ImportContext& import, limen::Entity& root ) { root.getComponent<T>() = importerSettings<T>( import ); };
			settings.forget = []( limen::Entity& root ) { root.deleteComponent<T>(); };
			settings.key = []( const ImportContext& import, limen::stl::writer& out ) { const T read = importerSettings<T>( import ); limen::property::packAll( T::properties(), &read, out ); };
			settings.changes = []( limen::Entity& root, const limen::stl::vector<const limen::description::Description*>& layers, limen::description::Builder& changed ) {
				if ( !root.hasComponent<T>() ) return;
				const auto& table = importerTableOf<T>();
				const auto& now = root.getComponent<T>();
				T layered;
				limen::description::load( layers, table, &layered );
				for ( const auto& property : table.properties ) if ( !property.derived && !property.codec->equal( property.in( &now ), property.in( &layered ) ) ) changed.set( property.name, *property.codec, property.in( &now ) );
			};
			settings.upgrade = upgrade;
			registerImporterSettings( settings );
		}
		template<typename T> bool unregisterImporterSettings() { return unregisterImporterSettings( &importerTableOf<T>() ); }
	}
}
