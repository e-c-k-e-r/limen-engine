#include "behavior.h"
#include <uf/engine/description/description.h>

#include <uf/engine/gui/panel.h>
#include <uf/engine/object/behavior.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/utils/io/file.h>
#include <uf/engine/asset/asset.h>
#include <uf/utils/singletons/pre_main.h>
#include <uf/engine/property/entity.h>

UF_OBJECT_REGISTER_BEGIN(ext::Panel)
	UF_OBJECT_REGISTER_BEHAVIOR(uf::ObjectBehavior)
	UF_OBJECT_REGISTER_BEHAVIOR(ext::PanelBehavior)
UF_OBJECT_REGISTER_END()

UF_BEHAVIOR_REGISTER_CPP(ext::PanelBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::PanelBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	// each file a definition names, its images and a button's icon, and its children's
	template<typename Json, typename Each> void forFiles( Json& definition, Each&& each ) {
		if ( !definition.is_object() ) return;
		for ( const char* key : { "image", "icon" } ) if ( definition.contains( key ) && definition[key].is_string() ) each( definition[key] );
		if ( definition.contains( "children" ) && definition["children"].is_array() ) for ( size_t i = 0; i < definition["children"].size(); ++i ) forFiles( definition["children"][i], each );
	}
	// they resolve against its entity's root; the renderer picks the file's format when drawn
	void resolve( ext::json::Value& definition, const uf::stl::string& root ) { ::forFiles( definition, [&]( ext::json::Value& name ) { name = uf::io::locate( name.as<uf::stl::string>(), root ); } ); }
	void filesOf( const void* field, const uf::property::Found& found ) { ::forFiles( *(const ext::json::Value*) field, [&]( const ext::json::Value& name ) { found( name.as<uf::stl::string>() ); } ); }
}

void ext::PanelBehavior::initialize( uf::Object& self ) {
	auto& metadata = this->getComponent<ext::PanelBehavior::Metadata>();
	uf::description::load( self, metadata );

	auto& root = this->getComponent<uf::gui::Root>();
	ext::json::Value definition = std::move( metadata.panel );
	metadata.panel = ext::json::Value(); // the panels are the truth from here
	::resolve( definition, this->getComponent<uf::ObjectBehavior::Metadata>().system.root );
	root.panel = definition.is_object() ? uf::gui::make( definition ) : NULL;
	if ( !root.panel ) root.panel = uf::gui::make( "panel" );
	root.layer = metadata.layer;
	root.modal = metadata.modal;
	// a definition closes its Gui with this, a window's `close`
	this->addHook( "gui:Close.%UID%", [&](){ self.queueDeletion(); } );
	// a definition's action: a hook name, or { name, payload, delay }, called on this %UID%; what its hooks take is read from its payload
	// through their type's table, and the panel's name, the event and its value where the type has them
	root.hook = [&self]( uf::gui::Panel& panel, const uf::gui::Event& event, const ext::json::Value& spec ) {
		const bool full = spec.is_object();
		const auto name = full ? ( spec.contains( "name" ) ? spec["name"].as<uf::stl::string>( "" ) : uf::stl::string() ) : spec.as<uf::stl::string>( "" );
		if ( name.empty() ) return;
		const auto hashed = self.formatHookName( name );
		pod::Hook::userdata_t payload;
		if ( const auto* described = uf::hook::payloadOf( hashed ).described ) {
			ext::json::Value json = full && spec.contains( "payload" ) ? (ext::json::Value) spec["payload"] : ext::json::Value();
			const auto& table = *described->properties;
			if ( json.is_null() || json.is_object() ) {
				if ( table.find( "panel" ) ) json["panel"] = panel.name;
				if ( table.find( "event" ) ) json["event"] = event.type;
				if ( table.find( "value" ) && !event.value.is_null() ) json["value"] = event.value;
			}
			const auto why = uf::hook::fromJson( hashed, json, payload );
			if ( !why.empty() ) { UF_MSG_ERROR( "{}: {}", name, why ); return; }
		}
		if ( full && spec.contains( "delay" ) && spec["delay"].is_number() ) self.queueHook( name, payload, spec["delay"].as<float>() ); // (by its text: a save's load formats it for the entity then)
		else self.callHook( (size_t) hashed, payload );
	};
	// shown once its loads, its scripts, are in, so one that starts faded out has done so before its first frame
	const auto& load = this->getComponent<uf::ObjectBehavior::Metadata>().system.load;
	if ( load.progress >= load.total ) uf::gui::attach( root );
	else this->addHook( "asset:Parsed.%UID%", [&]( pod::payloads::assetLoad& ){
		const auto& load = self.getComponent<uf::ObjectBehavior::Metadata>().system.load;
		if ( load.progress >= load.total ) uf::gui::attach( self.getComponent<uf::gui::Root>() );
	});
}
void ext::PanelBehavior::tick( uf::Object& self ) {}
void ext::PanelBehavior::render( uf::Object& self ) {}
void ext::PanelBehavior::destroy( uf::Object& self ) {
	if ( !this->hasComponent<uf::gui::Root>() ) return;
	auto& root = this->getComponent<uf::gui::Root>();
	uf::gui::detach( root );
	delete root.panel;
	root.panel = NULL;
	root.hook = {};
}
#undef this
const uf::property::Table& ext::PanelBehavior::Metadata::properties() {
	using Self = ext::PanelBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "panel", {
		UF_PROPERTY( layer, "layer", "draw order; higher over lower" ),
		UF_PROPERTY( modal, "modal", "takes Up, Down, Enter, Escape while shown" ),
		UF_PROPERTY( panel, "panel", "panel definition (uf::gui::make)" ).derive().file( &::filesOf ),
	} );
	return table;
}
namespace {
	// copies its settings to its Gui root
	void given( uf::Entity& self ) {
		if ( !self.hasComponent<uf::gui::Root>() ) return;
		const auto& metadata = self.getComponent<ext::PanelBehavior::Metadata>();
		auto& root = self.getComponent<uf::gui::Root>();
		root.layer = metadata.layer;
		root.modal = metadata.modal;
	}
	// a property change updates its Gui
	void changed( uf::Entity& self, const uf::property::Property& ) { ::given( self ); }
	static uf::StaticInitialization panelProperties( []{ uf::property::bind<ext::PanelBehavior::Metadata>( ::changed ); } );
}
