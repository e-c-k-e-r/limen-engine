#include <uf/engine/settings/settings.h>
#include <uf/engine/ext.h>
#include <uf/utils/io/file.h>
#include <uf/utils/io/vfs.h>
#include <uf/utils/io/fmt.h>
#include <uf/utils/hook/hook.h>
#include <uf/utils/string/ext.h>
#include <uf/utils/memory/map.h>
#include <uf/utils/renderer/backend.h>
#include <algorithm>
#include <memory>

uf::stl::string uf::settings::directory = UF_IO_ROOT "configs/";
#if UF_ENV_DREAMCAST
uf::stl::string uf::settings::user = ""; // (a disc: the VMU's are its own format)
#else
uf::stl::string uf::settings::user = "user://user.cfg";
#endif

namespace {
	uf::Serializer defaults; // what ships: what the user's are over
	uf::stl::map<uf::stl::string, ext::json::Value> users;
	bool loaded = false; // (uf::config is: a block added is read at once)

	struct Held {
		uf::settings::Block block;
		bool read = false; // (its first read tells nothing)
	};
	uf::stl::vector<std::unique_ptr<Held>>& held() { static uf::stl::vector<std::unique_ptr<Held>> list; return list; }
	// a declared one no block has: a block of its own, of one JSON value
	struct Own {
		ext::json::Value value;
		uf::property::Table table;
	};
	uf::stl::map<uf::stl::string, std::unique_ptr<Own>>& owns() { static uf::stl::map<uf::stl::string, std::unique_ptr<Own>> map; return map; }
	uf::stl::map<uf::stl::string, size_t>& hooked() { static uf::stl::map<uf::stl::string, size_t> map; return map; } // a declared one's `changed`
	const ext::json::Value& none() { static const ext::json::Value value; return value; }
	// what find and declared return: each block's properties as settings, rebuilt when the blocks change
	struct Views { uf::stl::map<uf::stl::string, uf::settings::Setting> map; bool stale = true; };
	Views& views() { static Views v; return v; }

	uf::stl::string nameOf( const uf::settings::Block& block, const uf::property::Property& property ) { return block.prefix.empty() ? property.name : block.prefix + "." + property.name; }
	void viewed() {
		auto& v = ::views();
		if ( !v.stale ) return;
		v.map.clear();
		for ( auto& h : ::held() ) for ( const auto& property : h->block.table->properties ) {
			auto name = ::nameOf( h->block, property );
			v.map[name] = { name, property.description, uf::settings::applyOf( property.changes ), property.values, h->block.backend, ( property.changes & uf::settings::MENU ) != 0 };
		}
		v.stale = false;
	}

	// (no key is created on the way)
	const ext::json::Value* lookup( const ext::json::Value& tree, const uf::stl::string& name ) {
		if ( name.empty() ) return &tree;
		const ext::json::Value* at = &tree;
		for ( auto& key : uf::string::split( name, "." ) ) {
			if ( !ext::json::isObject( *at ) || !at->contains( key ) ) return NULL;
			at = &(*at)[key];
		}
		return at;
	}
	ext::json::Value& make( ext::json::Value& tree, const uf::stl::string& name ) {
		ext::json::Value* at = &tree;
		for ( auto& key : uf::string::split( name, "." ) ) {
			if ( !ext::json::isObject( *at ) ) *at = ext::json::object();
			at = &(*at)[key];
		}
		return *at;
	}
	void erase( ext::json::Value& tree, const uf::stl::string& name ) {
		auto keys = uf::string::split( name, "." );
		ext::json::Value* at = &tree;
		for ( size_t i = 0; i + 1 < keys.size(); ++i ) {
			if ( !ext::json::isObject( *at ) || !at->contains( keys[i] ) ) return;
			at = &(*at)[keys[i]];
		}
		if ( ext::json::isObject( *at ) ) at->erase( keys.back() );
	}

	// the block that has a setting as a property
	struct Found { Held* held = NULL; const uf::property::Property* property = NULL; uf::stl::string name; };
	Found propertyAt( const uf::stl::string& name ) {
		for ( auto& h : ::held() ) {
			const auto& prefix = h->block.prefix;
			uf::stl::string rest = name;
			if ( !prefix.empty() ) {
				if ( name.size() <= prefix.size() + 1 || name.compare( 0, prefix.size(), prefix ) != 0 || name[prefix.size()] != '.' ) continue;
				rest = name.substr( prefix.size() + 1 );
			}
			if ( const auto* property = h->block.table->find( rest ) ) return { h.get(), property, rest };
		}
		return {};
	}
	// the blocks a change of a name is in: under it, or over it
	bool over( const Held& h, const uf::stl::string& name ) {
		const auto& prefix = h.block.prefix;
		const auto within = []( const uf::stl::string& inner, const uf::stl::string& outer ) { return outer.empty() || inner == outer || ( inner.size() > outer.size() && inner.compare( 0, outer.size(), outer ) == 0 && inner[outer.size()] == '.' ); };
		return name.empty() || within( name, prefix ) || within( prefix, name );
	}
	// what a block's properties are now, and what changed of them since
	struct Change {
		uf::stl::string name;
		uint32_t changes = 0;
		uf::stl::string backend;
		std::function<void(const uf::property::Property&)> changed;
		const uf::property::Property* property = NULL;
	};
	struct Before { Held* held; uf::stl::vector<ext::json::Value> values; };
	uf::stl::vector<Before> before( const uf::stl::string& name ) {
		uf::stl::vector<Before> list;
		for ( auto& h : ::held() ) {
			if ( !::over( *h, name ) ) continue;
			auto& b = list.emplace_back( Before{ h.get(), {} } );
			for ( const auto& property : h->block.table->properties ) b.values.emplace_back( uf::property::get( *h->block.table, h->block.object, property.name ) );
		}
		return list;
	}
	void readIn( Held& h ) {
		const auto* json = ::lookup( uf::config, h.block.prefix );
		uf::property::reload( *h.block.table, h.block.object, json ? *json : ::none() );
	}
	// each read again: what changed of the ones read before (a first read tells nothing)
	uf::stl::vector<Change> reread( const uf::stl::vector<Before>& list ) {
		uf::stl::vector<Change> changes;
		for ( const auto& b : list ) {
			auto& h = *b.held;
			::readIn( h );
			const bool first = !h.read;
			h.read = true;
			if ( first ) continue;
			const auto& properties = h.block.table->properties;
			for ( size_t i = 0; i < properties.size(); ++i ) {
				auto now = uf::property::get( *h.block.table, h.block.object, properties[i].name );
				if ( now == b.values[i] ) continue;
				changes.emplace_back( Change{ ::nameOf( h.block, properties[i] ), properties[i].changes, h.block.backend, h.block.changed, &properties[i] } );
			}
		}
		return changes;
	}

	// JSON, else a word (a quoted one, unquoted)
	ext::json::Value word( uf::stl::string text ) {
		ext::json::Value value;
		if ( nlohmann::json::accept( text, true ) ) return ext::json::decode( value, text );
		if ( text.size() >= 2 && text.front() == '"' && text.back() == '"' ) text = text.substr( 1, text.size() - 2 );
		value = text;
		return value;
	}

	// its hook, then everyone's (`settings:Changed`: a family of them, input.binds.*)
	void changed( const uf::stl::string& name ) {
		uf::settings::Changed payload{ name };
		uf::hooks.call( "settings:" + name, payload );
		uf::hooks.call( "settings:Changed", payload );
	}
	// what changed takes per its apply (the view rebuilt, the renderer restarted: before the hooks, one of which may ask for another renderer), then is told: its block's, its hook;
	// a name none of them is, told as it was set
	void told( const uf::stl::vector<Change>& changes, bool apply, const uf::stl::string& name = "", const ext::json::Value& value = {}, const ext::json::Value& previous = {} ) {
		if ( apply ) {
			bool view = false, restart = false;
			for ( const auto& c : changes ) switch ( uf::settings::applyOf( c.changes ) ) {
				case uf::settings::Apply::VIEW: view = true; break;
				case uf::settings::Apply::RENDERER: restart = restart || c.backend.empty() || ( uf::renderer::backend && c.backend == uf::renderer::backend->name ); break;
				default: break;
			}
			if ( view ) uf::renderer::states::resized = true;
			if ( restart ) uf::renderer::restart();
		}
		bool named = name.empty();
		for ( const auto& c : changes ) {
			named = named || c.name == name;
			if ( c.changed ) c.changed( *c.property );
			::changed( c.name );
		}
		if ( !named && previous != value ) ::changed( name );
	}

	uf::stl::string allowed( const uf::settings::Setting& setting, const ext::json::Value& value ) {
		const auto& values = setting.values;
		if ( ext::json::isArray( values ) ) {
			for ( auto& v : values ) if ( v == value ) return "";
			return FMT_FORMAT( "{} is one of {}", setting.name, ext::json::encode( values ) );
		}
		if ( ext::json::isObject( values ) ) {
			if ( !value.is<float>() ) return FMT_FORMAT( "{} is a number", setting.name );
			float v = value.as<float>();
			if ( values.contains( "min" ) && v < values["min"].as<float>() ) return FMT_FORMAT( "{} is at least {}", setting.name, ext::json::encode( values["min"] ) );
			if ( values.contains( "max" ) && v > values["max"].as<float>() ) return FMT_FORMAT( "{} is at most {}", setting.name, ext::json::encode( values["max"] ) );
		}
		return "";
	}
}

uf::settings::Apply uf::settings::applyOf( uint32_t changes ) {
	if ( changes & NEXT_LAUNCH ) return Apply::LAUNCH;
	if ( changes & RENDERER_AGAIN ) return Apply::RENDERER;
	if ( changes & VIEW_AGAIN ) return Apply::VIEW;
	return Apply::LIVE;
}
uint32_t uf::settings::changesOf( Apply apply ) {
	switch ( apply ) {
		case Apply::VIEW: return VIEW_AGAIN;
		case Apply::RENDERER: return RENDERER_AGAIN;
		case Apply::LAUNCH: return NEXT_LAUNCH;
		default: return 0;
	}
}

void uf::settings::add( const Block& block ) {
	if ( !block.table || !block.object ) return;
	auto& h = *::held().emplace_back( std::make_unique<Held>() );
	h.block = block;
	::views().stale = true;
	if ( ::loaded ) { ::readIn( h ); h.read = true; }
}
void uf::settings::remove( const void* object ) {
	auto& list = ::held();
	list.erase( std::remove_if( list.begin(), list.end(), [&]( const std::unique_ptr<Held>& h ) { return h->block.object == object; } ), list.end() );
	::views().stale = true;
}
uf::stl::vector<const uf::settings::Block*> uf::settings::blocks() {
	uf::stl::vector<const Block*> list;
	for ( auto& h : ::held() ) list.emplace_back( &h->block );
	return list;
}
void uf::settings::refresh( const uf::stl::string& name, bool tell ) {
	const auto changes = ::reread( ::before( name ) );
	if ( tell ) ::told( changes, false );
}

void uf::settings::overlay( ext::json::Value& into, const ext::json::Value& from ) {
	if ( !ext::json::isObject( from ) || !ext::json::isObject( into ) ) { into = from; return; }
	ext::json::overlay( into, from );
}

uf::Serializer uf::settings::shipped( const uf::stl::string& directory ) {
	uf::Serializer tree = ext::json::object();
	auto files = uf::vfs::list( directory, ".json" );
	for ( auto& file : files ) file = uf::io::filename( file ); // (the disk's list is of paths from the mount's root, the Dreamcast's from the directory's)
	std::sort( files.begin(), files.end() );
	for ( auto& file : files ) {
		uf::Serializer part;
		if ( !part.readFromFile( directory + file ) ) { UF_MSG_ERROR( "settings: {} could not be read", file ); continue; }
		uf::settings::overlay( tree, part );
	}
	if ( files.empty() ) UF_MSG_ERROR( "settings: no configs in {}", directory );
	if ( uf::io::exists( uf::io::root + "config.json" ) ) UF_MSG_WARNING( "settings: {}config.json is not read: the settings are in configs/", uf::io::root );
	return tree;
}
uf::Serializer uf::settings::layered( const uf::stl::string& directory, const uf::stl::string& user, const uf::stl::vector<uf::stl::string>& arguments, uf::stl::map<uf::stl::string, ext::json::Value>* users ) {
	uf::Serializer tree = uf::settings::shipped( directory );
	uf::stl::string text;
	if ( !user.empty() && uf::io::exists( user ) && !uf::io::readAsString( text, user ) ) UF_MSG_ERROR( "settings: {} could not be read", user );
	size_t number = 0;
	for ( auto& line : uf::string::split( text, "\n" ) ) {
		++number;
		uf::stl::string name; ext::json::Value value;
		if ( !uf::settings::parse( line, name, value ) ) {
			if ( !name.empty() ) UF_MSG_WARNING( "settings: {}:{} has no value: {}", user, number, line );
			continue;
		}
		::make( tree, name ) = value;
		if ( users ) (*users)[name] = value;
	}
	// the launch's (`--name=value`): this run's, never kept
	for ( auto& argument : arguments ) {
		size_t equals = argument.find( '=' );
		if ( !argument.starts_with( "--" ) || equals == uf::stl::string::npos || equals <= 2 ) continue;
		::make( tree, argument.substr( 2, equals - 2 ) ) = ::word( argument.substr( equals + 1 ) );
	}
	return tree;
}

void uf::settings::load() {
	::users.clear();
	uf::config = uf::settings::layered( uf::settings::directory, uf::settings::user, uf::arguments, &::users );
	::defaults = uf::settings::shipped( uf::settings::directory );
	UF_MSG_DEBUG_IN( Engine, "settings: {} of the user's", ::users.size() );
	::loaded = true;
	::told( ::reread( ::before( "" ) ), false );
}

bool uf::settings::save() {
	if ( uf::settings::user.empty() ) return false;
	uf::stl::string text = "// the user's settings, written by the engine (`set`, the settings menu): `name value`, the name a path in the settings\n";
	for ( auto& [name, value] : ::users ) text += uf::settings::line( name, value ) + "\n";
	return uf::io::write( uf::settings::user, text.data(), text.size() ) == text.size();
}

const uf::property::Table& uf::settings::Changed::properties() {
	using Self = uf::settings::Changed;
	static const auto table = uf::property::table<Self>( "changed", {
		UF_PROPERTY( name, "name", "the setting changed, its path in the settings" ),
	} );
	return table;
}
void uf::settings::declare( const Setting& setting, const std::function<void(uf::settings::Changed&)>& changed ) {
	uf::settings::undeclare( setting.name );
	if ( !::propertyAt( setting.name ).property ) {
		auto& own = *( ::owns()[setting.name] = std::make_unique<Own>() );
		const size_t dot = setting.name.rfind( '.' );
		const auto prefix = dot == uf::stl::string::npos ? uf::stl::string() : setting.name.substr( 0, dot );
		const auto key = dot == uf::stl::string::npos ? setting.name : setting.name.substr( dot + 1 );
		uf::property::Property property( key.c_str(), setting.description.c_str() );
		property.codec = &uf::property::codecOf<ext::json::Value>();
		property.address = []( void* object ) -> void* { return object; };
		property.values = setting.values;
		property.changes = uf::settings::changesOf( setting.apply ) | ( setting.menu ? MENU : 0 );
		own.table.name = setting.name;
		own.table.properties.emplace_back( std::move( property ) );
		own.table.defaults = &::none();
		uf::settings::add( Block{ prefix, &own.table, &own.value, setting.backend, {} } );
	}
	if ( changed ) ::hooked()[setting.name] = uf::hooks.addHook( "settings:" + setting.name, changed );
}
void uf::settings::undeclare( const uf::stl::string& name ) {
	if ( auto it = ::hooked().find( name ); it != ::hooked().end() ) { uf::hooks.removeHook( "settings:" + name, it->second ); ::hooked().erase( it ); }
	if ( auto it = ::owns().find( name ); it != ::owns().end() ) { uf::settings::remove( &it->second->value ); ::owns().erase( it ); }
}
const uf::settings::Setting* uf::settings::find( const uf::stl::string& name ) {
	::viewed();
	auto it = ::views().map.find( name );
	return it == ::views().map.end() ? NULL : &it->second;
}
uf::stl::vector<const uf::settings::Setting*> uf::settings::declared() {
	::viewed();
	uf::stl::vector<const Setting*> list;
	for ( auto& [name, setting] : ::views().map ) if ( setting.menu ) list.emplace_back( &setting );
	return list;
}

ext::json::Value uf::settings::get( const uf::stl::string& name ) {
	if ( const auto found = ::propertyAt( name ); found.property ) return uf::property::get( *found.held->block.table, found.held->block.object, found.name );
	auto* at = ::lookup( uf::config, name );
	return at ? *at : ext::json::null();
}
ext::json::Value uf::settings::fallback( const uf::stl::string& name ) {
	if ( auto* at = ::lookup( ::defaults, name ) ) return *at;
	if ( const auto found = ::propertyAt( name ); found.property ) return uf::property::fallback( *found.held->block.table, *found.property );
	return ext::json::null();
}
bool uf::settings::changed( const uf::stl::string& name ) { return ::users.count( name ) > 0; }

uf::stl::string uf::settings::set( const uf::stl::string& name, const ext::json::Value& value, bool keep ) {
	if ( name.empty() ) return "a setting has a name";
	const auto found = ::propertyAt( name );
	if ( found.property ) if ( const auto* setting = uf::settings::find( ::nameOf( found.held->block, *found.property ) ) ) { auto why = ::allowed( *setting, value ); if ( !why.empty() ) return why; }

	ext::json::Value previous = uf::settings::get( name );
	const auto was = ::before( name );
	// (what holds it takes only what it can be)
	if ( found.property ) { auto why = uf::property::set( *found.held->block.table, found.held->block.object, found.name, value ); if ( !why.empty() ) return why; }
	::make( uf::config, name ) = value;
	if ( keep ) {
		if ( value == uf::settings::fallback( name ) ) ::users.erase( name );
		else ::users[name] = value;
		uf::settings::save();
	}
	::told( ::reread( was ), true, name, value, previous );
	return "";
}

void uf::settings::reset( const uf::stl::string& name ) {
	const auto* shipped = ::lookup( ::defaults, name );
	if ( shipped && !ext::json::isNull( *shipped ) ) { uf::settings::set( name, *shipped ); return; }
	ext::json::Value previous = uf::settings::get( name );
	const auto was = ::before( name );
	::users.erase( name ); uf::settings::save();
	::erase( uf::config, name );
	::told( ::reread( was ), true, name, ext::json::null(), previous );
}

bool uf::settings::parse( const uf::stl::string& _line, uf::stl::string& name, ext::json::Value& value ) {
	name.clear();
	uf::stl::string line = uf::string::trim( _line );
	if ( line.empty() || line.starts_with( "//" ) || line[0] == '#' ) return false;
	size_t end = 0;
	if ( line[0] == '"' ) {
		end = line.find( '"', 1 );
		if ( end == uf::stl::string::npos ) return false;
		name = line.substr( 1, end - 1 ); ++end;
	} else {
		end = line.find_first_of( " \t" );
		name = line.substr( 0, end );
	}
	if ( end == uf::stl::string::npos ) return false;
	uf::stl::string rest = uf::string::trim( line.substr( end ) );
	if ( rest.empty() ) return false;
	value = ::word( rest );
	return true;
}
uf::stl::string uf::settings::line( const uf::stl::string& name, const ext::json::Value& value ) {
	bool quote = name.find_first_of( " \t\"" ) != uf::stl::string::npos;
	return ( quote ? "\"" + name + "\"" : name ) + " " + ext::json::encode( value );
}
