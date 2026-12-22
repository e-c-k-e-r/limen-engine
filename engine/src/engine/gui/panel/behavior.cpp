#include "behavior.h"
#include <limen/engine/description/description.h>

#include <limen/engine/gui/panel.h>
#include <limen/engine/object/behavior.h>
#include <limen/utils/serialize/serializer.h>
#include <limen/utils/io/file.h>
#include <limen/engine/asset/asset.h>
#include <limen/utils/singletons/pre_main.h>
#include <limen/engine/property/entity.h>

LIMEN_OBJECT_REGISTER_BEGIN(limen::Panel)
	LIMEN_OBJECT_REGISTER_BEHAVIOR(limen::ObjectBehavior)
	LIMEN_OBJECT_REGISTER_BEHAVIOR(limen::PanelBehavior)
LIMEN_OBJECT_REGISTER_END()

LIMEN_BEHAVIOR_REGISTER_CPP(limen::PanelBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::PanelBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	// each file a definition names, its images and a button's icon, and its children's
	template<typename Json, typename Each> void forFiles( Json& definition, Each&& each ) {
		if ( !definition.is_object() ) return;
		for ( const char* key : { "image", "icon" } ) if ( definition.contains( key ) && definition[key].is_string() ) each( definition[key] );
		if ( definition.contains( "children" ) && definition["children"].is_array() ) for ( size_t i = 0; i < definition["children"].size(); ++i ) forFiles( definition["children"][i], each );
	}
	// they resolve against its entity's root; the renderer picks the file's format when drawn
	void resolve( ext::json::Value& definition, const limen::stl::string& root ) { ::forFiles( definition, [&]( ext::json::Value& name ) { name = limen::io::locate( name.as<limen::stl::string>(), root ); } ); }
	void filesOf( const void* field, const limen::property::Found& found ) { ::forFiles( *(const ext::json::Value*) field, [&]( const ext::json::Value& name ) { found( name.as<limen::stl::string>() ); } ); }
}

void limen::PanelBehavior::initialize( limen::Object& self ) {
	auto& metadata = this->getComponent<limen::PanelBehavior::State>();
	limen::description::load( self, metadata );

	auto& root = this->getComponent<limen::gui::Root>();
	ext::json::Value definition = std::move( metadata.panel );
	metadata.panel = ext::json::Value(); // the panels are the truth from here
	::resolve( definition, this->getComponent<limen::ObjectBehavior::State>().system.root );
	root.panel = definition.is_object() ? limen::gui::make( definition ) : NULL;
	if ( !root.panel ) root.panel = limen::gui::make( "panel" );
	root.layer = metadata.layer;
	root.modal = metadata.modal;
	// a definition closes its Gui with this, a window's `close`
	this->addHook( "gui:Close.%UID%", [&](){ self.queueDeletion(); } );
	// a definition's action: a hook name, or { name, payload, delay }, called on this %UID%; what its hooks take is read from its payload
	// through their type's table, and the panel's name, the event and its value where the type has them
	root.hook = [&self]( limen::gui::Panel& panel, const limen::gui::Event& event, const ext::json::Value& spec ) {
		const bool full = spec.is_object();
		const auto name = full ? ( spec.contains( "name" ) ? spec["name"].as<limen::stl::string>( "" ) : limen::stl::string() ) : spec.as<limen::stl::string>( "" );
		if ( name.empty() ) return;
		const auto hashed = self.formatHookName( name );
		pod::Hook::userdata_t payload;
		if ( const auto* described = limen::hook::payloadOf( hashed ).described ) {
			ext::json::Value json = full && spec.contains( "payload" ) ? (ext::json::Value) spec["payload"] : ext::json::Value();
			const auto& table = *described->properties;
			if ( json.is_null() || json.is_object() ) {
				if ( table.find( "panel" ) ) json["panel"] = panel.name;
				if ( table.find( "event" ) ) json["event"] = event.type;
				if ( table.find( "value" ) && !event.value.is_null() ) json["value"] = event.value;
			}
			const auto why = limen::hook::fromJson( hashed, json, payload );
			if ( !why.empty() ) { LIMEN_MSG_ERROR( "{}: {}", name, why ); return; }
		}
		if ( full && spec.contains( "delay" ) && spec["delay"].is_number() ) self.queueHook( name, payload, spec["delay"].as<float>() ); // (by its text: a save's load formats it for the entity then)
		else self.callHook( (size_t) hashed, payload );
	};
	// shown once its loads, its scripts, are in, so one that starts faded out has done so before its first frame
	const auto& load = this->getComponent<limen::ObjectBehavior::State>().system.load;
	if ( load.progress >= load.total ) limen::gui::attach( root );
	else this->addHook( "asset:Parsed.%UID%", [&]( pod::payloads::assetLoad& ){
		const auto& load = self.getComponent<limen::ObjectBehavior::State>().system.load;
		if ( load.progress >= load.total ) limen::gui::attach( self.getComponent<limen::gui::Root>() );
	});
}
void limen::PanelBehavior::tick( limen::Object& self ) {}
void limen::PanelBehavior::render( limen::Object& self ) {}
void limen::PanelBehavior::destroy( limen::Object& self ) {
	if ( !this->hasComponent<limen::gui::Root>() ) return;
	auto& root = this->getComponent<limen::gui::Root>();
	limen::gui::detach( root );
	delete root.panel;
	root.panel = NULL;
	root.hook = {};
}
#undef this
const limen::property::Table& limen::PanelBehavior::State::properties() {
	using Self = limen::PanelBehavior::State;
	static const auto table = limen::property::table<Self>( "panel", {
		LIMEN_PROPERTY( layer, "layer", "draw order; higher over lower" ),
		LIMEN_PROPERTY( modal, "modal", "takes Up, Down, Enter, Escape while shown" ),
		LIMEN_PROPERTY( panel, "panel", "panel definition (limen::gui::make)" ).derive().file( &::filesOf ),
	} );
	return table;
}
namespace {
	// copies its settings to its Gui root
	void given( limen::Entity& self ) {
		if ( !self.hasComponent<limen::gui::Root>() ) return;
		const auto& metadata = self.getComponent<limen::PanelBehavior::State>();
		auto& root = self.getComponent<limen::gui::Root>();
		root.layer = metadata.layer;
		root.modal = metadata.modal;
	}
	// a property change updates its Gui
	void changed( limen::Entity& self, const limen::property::Property& ) { ::given( self ); }
	static limen::StaticInitialization panelProperties( []{ limen::property::bind<limen::PanelBehavior::State>( ::changed ); } );
}
