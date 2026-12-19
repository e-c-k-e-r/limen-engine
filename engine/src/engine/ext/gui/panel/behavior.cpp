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
	// a definition's images (a button's icon) are where its entity's file says (the file named: what the renderer reads of it is chosen as it is drawn)
	void resolve( ext::json::Value& definition, const uf::stl::string& root ) {
		if ( !definition.is_object() ) return;
		for ( const char* key : { "image", "icon" } ) if ( definition.contains( key ) && definition[key].is_string() ) definition[key] = uf::io::locate( definition[key].as<uf::stl::string>(), root );
		if ( definition.contains( "children" ) && definition["children"].is_array() ) for ( size_t i = 0; i < definition["children"].size(); ++i ) resolve( definition["children"][i], root );
	}
}

void ext::PanelBehavior::initialize( uf::Object& self ) {
	auto& metadata = this->getComponent<ext::PanelBehavior::Metadata>();
	uf::description::load( self, metadata );

	auto& root = this->getComponent<uf::gui::Root>();
	ext::json::Value definition = std::move( metadata.panel );
	metadata.panel = ext::json::Value(); // (its panels are what it is from here)
	::resolve( definition, this->getComponent<uf::ObjectBehavior::Metadata>().system.root );
	root.panel = definition.is_object() ? uf::gui::make( definition ) : NULL;
	if ( !root.panel ) root.panel = uf::gui::make( "panel" );
	root.layer = metadata.layer;
	root.modal = metadata.modal;
	// a definition closes its Gui with this (a window's `close`)
	this->addHook( "gui:Close.%UID%", [&]( ext::json::Value& ){ self.queueDeletion(); } );
	// what a definition says to do: a hook's name, or { name, payload, delay }, called on this (its %UID%), with the panel's name, the event and its value in an object payload
	root.hook = [&self]( uf::gui::Panel& panel, const uf::gui::Event& event, const ext::json::Value& spec ) {
		const bool full = spec.is_object();
		const auto name = full ? ( spec.contains( "name" ) ? spec["name"].as<uf::stl::string>( "" ) : uf::stl::string() ) : spec.as<uf::stl::string>( "" );
		if ( name.empty() ) return;
		ext::json::Value payload = full && spec.contains( "payload" ) ? (ext::json::Value) spec["payload"] : ext::json::Value();
		if ( payload.is_null() || payload.is_object() ) { payload["panel"] = panel.name; payload["event"] = event.type; if ( !event.value.is_null() ) payload["value"] = event.value; }
		if ( full && spec.contains( "delay" ) && spec["delay"].is_number() ) self.queueHook( name, payload, spec["delay"].as<float>() );
		else self.callHook( name, payload );
	};
	// shown once what it loads is in (its scripts): one that starts it faded out has before its first frame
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
		UF_PROPERTY( panel, "panel", "panel definition (uf::gui::make)" ).derive(),
	} );
	return table;
}
namespace {
	// what its Gui is given of it
	void given( uf::Entity& self ) {
		if ( !self.hasComponent<uf::gui::Root>() ) return;
		const auto& metadata = self.getComponent<ext::PanelBehavior::Metadata>();
		auto& root = self.getComponent<uf::gui::Root>();
		root.layer = metadata.layer;
		root.modal = metadata.modal;
	}
	// what a change of one of its properties makes again: its Gui's
	void changed( uf::Entity& self, const uf::property::Property& ) { ::given( self ); }
	static uf::StaticInitialization panelProperties( []{ uf::property::bind<ext::PanelBehavior::Metadata>( ::changed ); } );
}
