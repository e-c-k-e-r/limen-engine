#include <limen/engine/settings/settings.h>
#include <limen/engine/ext.h>
#include <limen/utils/io/file.h>
#include <limen/utils/io/vfs.h>
#include <limen/utils/io/fmt.h>
#include <limen/utils/hook/hook.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/memory/map.h>
#include <limen/utils/renderer/backend.h>
#include <algorithm>
#include <memory>

limen::stl::string limen::settings::directory = LIMEN_IO_ROOT "configs/";
#if LIMEN_ENV_DREAMCAST
limen::stl::string limen::settings::user = ""; // (a disc: the VMU's are its own format)
#else
limen::stl::string limen::settings::user = "user://user.cfg";
#endif

namespace {
	ext::json::Value defaults; // what ships: what the user's are over
	limen::stl::map<limen::stl::string, ext::json::Value> users;
	bool loaded = false; // (limen::config is: a block added is read at once)

	struct Held {
		limen::settings::Block block;
		bool read = false; // (its first read tells nothing)
	};
	limen::stl::vector<std::unique_ptr<Held>>& held() { static limen::stl::vector<std::unique_ptr<Held>> list; return list; }
	// a declared one no block has: a block of its own, of one JSON value
	struct Own {
		ext::json::Value value;
		limen::property::Table table;
	};
	limen::stl::map<limen::stl::string, std::unique_ptr<Own>>& owns() { static limen::stl::map<limen::stl::string, std::unique_ptr<Own>> map; return map; }
	limen::stl::map<limen::stl::string, size_t>& hooked() { static limen::stl::map<limen::stl::string, size_t> map; return map; } // a declared one's `changed`
	const ext::json::Value& none() { static const ext::json::Value value; return value; }
	// what find and declared return: each block's properties as settings, rebuilt when the blocks change
	struct Views { limen::stl::map<limen::stl::string, limen::settings::Setting> map; bool stale = true; };
	Views& views() { static Views v; return v; }

	limen::stl::string nameOf( const limen::settings::Block& block, const limen::property::Property& property ) { return block.prefix.empty() ? property.name : block.prefix + "." + property.name; }
	void viewed() {
		auto& v = ::views();
		if ( !v.stale ) return;
		v.map.clear();
		for ( auto& h : ::held() ) for ( const auto& property : h->block.table->properties ) {
			auto name = ::nameOf( h->block, property );
			v.map[name] = { name, property.description, limen::settings::applyOf( property.changes ), property.values, h->block.backend, ( property.changes & limen::settings::MENU ) != 0 };
		}
		v.stale = false;
	}

	// (no key is created on the way)
	const ext::json::Value* lookup( const ext::json::Value& tree, const limen::stl::string& name ) {
		if ( name.empty() ) return &tree;
		const ext::json::Value* at = &tree;
		for ( auto& key : limen::string::split( name, "." ) ) {
			if ( !ext::json::isObject( *at ) || !at->contains( key ) ) return NULL;
			at = &(*at)[key];
		}
		return at;
	}
	ext::json::Value& make( ext::json::Value& tree, const limen::stl::string& name ) {
		ext::json::Value* at = &tree;
		for ( auto& key : limen::string::split( name, "." ) ) {
			if ( !ext::json::isObject( *at ) ) *at = ext::json::object();
			at = &(*at)[key];
		}
		return *at;
	}
	void erase( ext::json::Value& tree, const limen::stl::string& name ) {
		auto keys = limen::string::split( name, "." );
		ext::json::Value* at = &tree;
		for ( size_t i = 0; i + 1 < keys.size(); ++i ) {
			if ( !ext::json::isObject( *at ) || !at->contains( keys[i] ) ) return;
			at = &(*at)[keys[i]];
		}
		if ( ext::json::isObject( *at ) ) at->erase( keys.back() );
	}

	// the block that has a setting as a property
	struct Found { Held* held = NULL; const limen::property::Property* property = NULL; limen::stl::string name; };
	Found propertyAt( const limen::stl::string& name ) {
		for ( auto& h : ::held() ) {
			const auto& prefix = h->block.prefix;
			limen::stl::string rest = name;
			if ( !prefix.empty() ) {
				if ( name.size() <= prefix.size() + 1 || name.compare( 0, prefix.size(), prefix ) != 0 || name[prefix.size()] != '.' ) continue;
				rest = name.substr( prefix.size() + 1 );
			}
			if ( const auto* property = h->block.table->find( rest ) ) return { h.get(), property, rest };
		}
		return {};
	}
	// the blocks a change of a name is in: under it, or over it
	bool over( const Held& h, const limen::stl::string& name ) {
		const auto& prefix = h.block.prefix;
		const auto within = []( const limen::stl::string& inner, const limen::stl::string& outer ) { return outer.empty() || inner == outer || ( inner.size() > outer.size() && inner.compare( 0, outer.size(), outer ) == 0 && inner[outer.size()] == '.' ); };
		return name.empty() || within( name, prefix ) || within( prefix, name );
	}
	// what a block's properties are now, and what changed of them since
	struct Change {
		limen::stl::string name;
		uint32_t changes = 0;
		limen::stl::string backend;
		std::function<void(const limen::property::Property&)> changed;
		const limen::property::Property* property = NULL;
	};
	struct Before { Held* held; limen::stl::vector<ext::json::Value> values; };
	limen::stl::vector<Before> before( const limen::stl::string& name ) {
		limen::stl::vector<Before> list;
		for ( auto& h : ::held() ) {
			if ( !::over( *h, name ) ) continue;
			auto& b = list.emplace_back( Before{ h.get(), {} } );
			for ( const auto& property : h->block.table->properties ) b.values.emplace_back( limen::property::get( *h->block.table, h->block.object, property.name ) );
		}
		return list;
	}
	void readIn( Held& h ) {
		const auto* json = ::lookup( limen::config, h.block.prefix );
		limen::property::reload( *h.block.table, h.block.object, json ? *json : ::none() );
	}
	// each read again: what changed of the ones read before (a first read tells nothing)
	limen::stl::vector<Change> reread( const limen::stl::vector<Before>& list ) {
		limen::stl::vector<Change> changes;
		for ( const auto& b : list ) {
			auto& h = *b.held;
			::readIn( h );
			const bool first = !h.read;
			h.read = true;
			if ( first ) continue;
			const auto& properties = h.block.table->properties;
			for ( size_t i = 0; i < properties.size(); ++i ) {
				auto now = limen::property::get( *h.block.table, h.block.object, properties[i].name );
				if ( now == b.values[i] ) continue;
				changes.emplace_back( Change{ ::nameOf( h.block, properties[i] ), properties[i].changes, h.block.backend, h.block.changed, &properties[i] } );
			}
		}
		return changes;
	}

	// JSON, else a word (a quoted one, unquoted)
	ext::json::Value word( limen::stl::string text ) {
		ext::json::Value value;
		if ( ext::json::Value::accept( text, true ) ) return ext::json::decode( value, text );
		if ( text.size() >= 2 && text.front() == '"' && text.back() == '"' ) text = text.substr( 1, text.size() - 2 );
		value = text;
		return value;
	}

	// its hook, then everyone's (`settings:Changed`: a family of them, input.binds.*)
	void changed( const limen::stl::string& name ) {
		limen::settings::Changed payload{ name };
		limen::hook::call( "settings:" + name, payload );
		limen::hook::call( "settings:Changed", payload );
	}
	// what changed takes per its apply (the view rebuilt, the renderer restarted: before the hooks, one of which may ask for another renderer), then is told: its block's, its hook;
	// a name none of them is, told as it was set
	void told( const limen::stl::vector<Change>& changes, bool apply, const limen::stl::string& name = "", const ext::json::Value& value = {}, const ext::json::Value& previous = {} ) {
		if ( apply ) {
			bool view = false, restart = false;
			for ( const auto& c : changes ) switch ( limen::settings::applyOf( c.changes ) ) {
				case limen::settings::Apply::VIEW: view = true; break;
				case limen::settings::Apply::RENDERER: restart = restart || c.backend.empty() || ( limen::renderer::backend && c.backend == limen::renderer::backend->name ); break;
				default: break;
			}
			if ( view ) limen::renderer::states::resized = true;
			if ( restart ) limen::renderer::restart();
		}
		bool named = name.empty();
		for ( const auto& c : changes ) {
			named = named || c.name == name;
			if ( c.changed ) c.changed( *c.property );
			::changed( c.name );
		}
		if ( !named && previous != value ) ::changed( name );
	}

	limen::stl::string allowed( const limen::settings::Setting& setting, const ext::json::Value& value ) {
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

limen::settings::Apply limen::settings::applyOf( uint32_t changes ) {
	if ( changes & NEXT_LAUNCH ) return Apply::LAUNCH;
	if ( changes & RENDERER_AGAIN ) return Apply::RENDERER;
	if ( changes & VIEW_AGAIN ) return Apply::VIEW;
	return Apply::LIVE;
}
uint32_t limen::settings::changesOf( Apply apply ) {
	switch ( apply ) {
		case Apply::VIEW: return VIEW_AGAIN;
		case Apply::RENDERER: return RENDERER_AGAIN;
		case Apply::LAUNCH: return NEXT_LAUNCH;
		default: return 0;
	}
}

void limen::settings::add( const Block& block ) {
	if ( !block.table || !block.object ) return;
	auto& h = *::held().emplace_back( std::make_unique<Held>() );
	h.block = block;
	::views().stale = true;
	if ( ::loaded ) { ::readIn( h ); h.read = true; }
}
void limen::settings::remove( const void* object ) {
	auto& list = ::held();
	list.erase( std::remove_if( list.begin(), list.end(), [&]( const std::unique_ptr<Held>& h ) { return h->block.object == object; } ), list.end() );
	::views().stale = true;
}
limen::stl::vector<const limen::settings::Block*> limen::settings::blocks() {
	limen::stl::vector<const Block*> list;
	for ( auto& h : ::held() ) list.emplace_back( &h->block );
	return list;
}
void limen::settings::refresh( const limen::stl::string& name, bool tell ) {
	const auto changes = ::reread( ::before( name ) );
	if ( tell ) ::told( changes, false );
}

void limen::settings::overlay( ext::json::Value& into, const ext::json::Value& from ) {
	if ( !ext::json::isObject( from ) || !ext::json::isObject( into ) ) { into = from; return; }
	ext::json::overlay( into, from );
}

ext::json::Value limen::settings::shipped( const limen::stl::string& directory ) {
	ext::json::Value tree = ext::json::object();
	auto files = limen::vfs::list( directory, ".json" );
	for ( auto& file : files ) file = limen::io::filename( file ); // (the disk's list is of paths from the mount's root, the Dreamcast's from the directory's)
	std::sort( files.begin(), files.end() );
	for ( auto& file : files ) {
		ext::json::Value part;
		if ( !ext::json::read( directory + file, part ) ) { LIMEN_MSG_ERROR( "settings: {} could not be read", file ); continue; }
		limen::settings::overlay( tree, part );
	}
	if ( files.empty() ) LIMEN_MSG_ERROR( "settings: no configs in {}", directory );
	if ( limen::io::exists( limen::io::root + "config.json" ) ) LIMEN_MSG_WARNING( "settings: {}config.json is not read: the settings are in configs/", limen::io::root );
	return tree;
}
ext::json::Value limen::settings::layered( const limen::stl::string& directory, const limen::stl::string& user, const limen::stl::vector<limen::stl::string>& arguments, limen::stl::map<limen::stl::string, ext::json::Value>* users ) {
	ext::json::Value tree = limen::settings::shipped( directory );
	limen::stl::string text;
	if ( !user.empty() && limen::io::exists( user ) && !limen::io::readAsString( text, user ) ) LIMEN_MSG_ERROR( "settings: {} could not be read", user );
	size_t number = 0;
	for ( auto& line : limen::string::split( text, "\n" ) ) {
		++number;
		limen::stl::string name; ext::json::Value value;
		if ( !limen::settings::parse( line, name, value ) ) {
			if ( !name.empty() ) LIMEN_MSG_WARNING( "settings: {}:{} has no value: {}", user, number, line );
			continue;
		}
		::make( tree, name ) = value;
		if ( users ) (*users)[name] = value;
	}
	// the launch's (`--name=value`): this run's, never kept
	for ( auto& argument : arguments ) {
		size_t equals = argument.find( '=' );
		if ( !argument.starts_with( "--" ) || equals == limen::stl::string::npos || equals <= 2 ) continue;
		::make( tree, argument.substr( 2, equals - 2 ) ) = ::word( argument.substr( equals + 1 ) );
	}
	return tree;
}

void limen::settings::load() {
	::users.clear();
	limen::config = limen::settings::layered( limen::settings::directory, limen::settings::user, limen::arguments, &::users );
	::defaults = limen::settings::shipped( limen::settings::directory );
	LIMEN_MSG_DEBUG_IN( Engine, "settings: {} of the user's", ::users.size() );
	::loaded = true;
	::told( ::reread( ::before( "" ) ), false );
}

bool limen::settings::save() {
	if ( limen::settings::user.empty() ) return false;
	limen::stl::string text = "// the user's settings, written by the engine (`set`, the settings menu): `name value`, the name a path in the settings\n";
	for ( auto& [name, value] : ::users ) text += limen::settings::line( name, value ) + "\n";
	return limen::io::write( limen::settings::user, text.data(), text.size() ) == text.size();
}

const limen::property::Table& limen::settings::Changed::properties() {
	using Self = limen::settings::Changed;
	static const auto table = limen::property::table<Self>( "changed", {
		LIMEN_PROPERTY( name, "name", "the setting changed, its path in the settings" ),
	} );
	return table;
}
void limen::settings::declare( const Setting& setting, const std::function<void(limen::settings::Changed&)>& changed ) {
	limen::settings::undeclare( setting.name );
	if ( !::propertyAt( setting.name ).property ) {
		auto& own = *( ::owns()[setting.name] = std::make_unique<Own>() );
		const size_t dot = setting.name.rfind( '.' );
		const auto prefix = dot == limen::stl::string::npos ? limen::stl::string() : setting.name.substr( 0, dot );
		const auto key = dot == limen::stl::string::npos ? setting.name : setting.name.substr( dot + 1 );
		limen::property::Property property( key.c_str(), setting.description.c_str() );
		property.codec = &limen::property::codecOf<ext::json::Value>();
		property.address = []( void* object ) -> void* { return object; };
		property.values = setting.values;
		property.changes = limen::settings::changesOf( setting.apply ) | ( setting.menu ? MENU : 0 );
		own.table.name = setting.name;
		own.table.properties.emplace_back( std::move( property ) );
		own.table.defaults = &::none();
		limen::settings::add( Block{ prefix, &own.table, &own.value, setting.backend, {} } );
	}
	if ( changed ) ::hooked()[setting.name] = limen::hook::add( "settings:" + setting.name, changed );
}
void limen::settings::undeclare( const limen::stl::string& name ) {
	if ( auto it = ::hooked().find( name ); it != ::hooked().end() ) { limen::hook::remove( "settings:" + name, it->second ); ::hooked().erase( it ); }
	if ( auto it = ::owns().find( name ); it != ::owns().end() ) { limen::settings::remove( &it->second->value ); ::owns().erase( it ); }
}
const limen::settings::Setting* limen::settings::find( const limen::stl::string& name ) {
	::viewed();
	auto it = ::views().map.find( name );
	return it == ::views().map.end() ? NULL : &it->second;
}
limen::stl::vector<const limen::settings::Setting*> limen::settings::declared() {
	::viewed();
	limen::stl::vector<const Setting*> list;
	for ( auto& [name, setting] : ::views().map ) if ( setting.menu ) list.emplace_back( &setting );
	return list;
}

ext::json::Value limen::settings::get( const limen::stl::string& name ) {
	if ( const auto found = ::propertyAt( name ); found.property ) return limen::property::get( *found.held->block.table, found.held->block.object, found.name );
	auto* at = ::lookup( limen::config, name );
	return at ? *at : ext::json::null();
}
ext::json::Value limen::settings::fallback( const limen::stl::string& name ) {
	if ( auto* at = ::lookup( ::defaults, name ) ) return *at;
	if ( const auto found = ::propertyAt( name ); found.property ) return limen::property::fallback( *found.held->block.table, *found.property );
	return ext::json::null();
}
bool limen::settings::changed( const limen::stl::string& name ) { return ::users.count( name ) > 0; }

limen::stl::string limen::settings::set( const limen::stl::string& name, const ext::json::Value& value, bool keep ) {
	if ( name.empty() ) return "a setting has a name";
	const auto found = ::propertyAt( name );
	if ( found.property ) if ( const auto* setting = limen::settings::find( ::nameOf( found.held->block, *found.property ) ) ) { auto why = ::allowed( *setting, value ); if ( !why.empty() ) return why; }

	ext::json::Value previous = limen::settings::get( name );
	const auto was = ::before( name );
	// (what holds it takes only what it can be)
	if ( found.property ) { auto why = limen::property::set( *found.held->block.table, found.held->block.object, found.name, value ); if ( !why.empty() ) return why; }
	::make( limen::config, name ) = value;
	if ( keep ) {
		if ( value == limen::settings::fallback( name ) ) ::users.erase( name );
		else ::users[name] = value;
		limen::settings::save();
	}
	::told( ::reread( was ), true, name, value, previous );
	return "";
}

void limen::settings::reset( const limen::stl::string& name ) {
	const auto* shipped = ::lookup( ::defaults, name );
	if ( shipped && !ext::json::isNull( *shipped ) ) { limen::settings::set( name, *shipped ); return; }
	ext::json::Value previous = limen::settings::get( name );
	const auto was = ::before( name );
	::users.erase( name ); limen::settings::save();
	::erase( limen::config, name );
	::told( ::reread( was ), true, name, ext::json::null(), previous );
}

bool limen::settings::parse( const limen::stl::string& _line, limen::stl::string& name, ext::json::Value& value ) {
	name.clear();
	limen::stl::string line = limen::string::trim( _line );
	if ( line.empty() || line.starts_with( "//" ) || line[0] == '#' ) return false;
	size_t end = 0;
	if ( line[0] == '"' ) {
		end = line.find( '"', 1 );
		if ( end == limen::stl::string::npos ) return false;
		name = line.substr( 1, end - 1 ); ++end;
	} else {
		end = line.find_first_of( " \t" );
		name = line.substr( 0, end );
	}
	if ( end == limen::stl::string::npos ) return false;
	limen::stl::string rest = limen::string::trim( line.substr( end ) );
	if ( rest.empty() ) return false;
	value = ::word( rest );
	return true;
}
limen::stl::string limen::settings::line( const limen::stl::string& name, const ext::json::Value& value ) {
	bool quote = name.find_first_of( " \t\"" ) != limen::stl::string::npos;
	return ( quote ? "\"" + name + "\"" : name ) + " " + ext::json::encode( value );
}
