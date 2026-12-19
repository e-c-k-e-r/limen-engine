// an entity made from its description: no JSON kept on it; its behaviors read their values from what it was made from as they initialize
#include <uf/engine/description/description.h>
#include <uf/engine/object/object.h>
#include <uf/engine/object/behavior.h>
#include <uf/engine/instantiator/instantiator.h>
#include <uf/engine/asset/asset.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/property/entity.h>
#include <uf/utils/thread/thread.h>
#include <uf/utils/io/file.h>
#include <uf/utils/io/fmt.h>
#include <uf/utils/memory/unordered_map.h>

#include <algorithm>
#include <mutex>
#include <functional>

namespace {
	using uf::description::Description;

	// each table's properties' hashes, made once a table
	const uf::stl::vector<uint32_t>& hashesOf( const uf::property::Table& table ) {
		static std::mutex mutex;
		static uf::stl::unordered_map<const uf::property::Table*, uf::stl::vector<uint32_t>> made;
		std::lock_guard<std::mutex> lock( mutex );
		auto& hashes = made[&table];
		if ( hashes.size() != table.properties.size() ) {
			hashes.clear();
			for ( const auto& property : table.properties ) hashes.emplace_back( uf::description::hashOf( property.name ) );
		}
		return hashes;
	}
	// a value read into a field of a table's struct: its components said, over what it has
	bool applied( const uf::description::Value& value, const uf::property::Table& table, const uf::property::Property& property, void* object ) {
		auto reader = value.reader();
		// (said as another table's kind of it: read as that, then into this one as JSON)
		const auto paths = uf::description::paths( value.hash );
		if ( !paths.empty() && paths.front()->property->codec->pack != property.codec->pack && paths.front()->binding->table->construct ) {
			const auto& other = *paths.front()->binding->table;
			void* scratch = ::operator new( other.size, std::align_val_t( std::max<size_t>( other.align, alignof( std::max_align_t ) ) ) );
			other.construct( scratch );
			ext::json::Value said;
			if ( paths.front()->property->codec->unpack( paths.front()->property->in( scratch ), reader ) ) said = uf::property::write( *paths.front()->property, scratch );
			other.destroy( scratch );
			::operator delete( scratch, std::align_val_t( std::max<size_t>( other.align, alignof( std::max_align_t ) ) ) );
			return !ext::json::isNull( said ) && uf::property::read( property, object, said );
		}
		if ( !value.mask ) return property.codec->unpack( property.in( object ), reader );
		if ( !table.construct ) return false;
		void* scratch = ::operator new( table.size, std::align_val_t( std::max<size_t>( table.align, alignof( std::max_align_t ) ) ) );
		table.construct( scratch );
		bool ok = property.codec->unpack( property.in( scratch ), reader );
		if ( ok ) {
			ext::json::Value said;
			property.codec->write( property.in( scratch ), said );
			if ( said.is_array() ) {
				for ( size_t i = 0; i < said.size(); ++i ) if ( i >= 8 || !( value.mask & ( 1u << i ) ) ) said[i] = ext::json::Value();
				ok = property.codec->read( property.in( object ), said );
			} else ok = false;
		}
		table.destroy( scratch );
		::operator delete( scratch, std::align_val_t( std::max<size_t>( table.align, alignof( std::max_align_t ) ) ) );
		return ok;
	}

	// a graph's description as its loader reads it: what its layers say under `graph`, its nodes' deltas, its root, the URI it is placed by
	ext::json::Value graphOf( const uf::stl::vector<const Description*>& layers, const uf::stl::string& root, const uf::stl::string& placed ) {
		auto out = uf::description::under( layers, "graph" );
		out["root"] = root;
		out["placed"] = placed;
		return out;
	}
	const ext::json::Value& member( const ext::json::Value& json, const char* key ) { static const ext::json::Value none; return ext::json::isObject( json ) && json.contains( key ) ? json[key] : none; }

	// what it loads (its chain's, nearest first: its own before its prefabs'), each bound to what plays it
	void queueAssets( uf::Object& self, const Description& d, const uf::stl::vector<const Description*>& layers ) {
		auto& metadata = self.getComponent<uf::ObjectBehavior::Metadata>();
		auto& scene = uf::scene::getCurrentScene();
		const auto queued = [&]( uf::Object& to, const Description& what ) { ::queueAssets( to, what, {} ); };
		for ( const auto* link : d.chain() ) for ( const auto& asset : link->assets ) {
			const auto type = (uf::asset::Type) asset.type;
			uf::asset::Payload payload = self.resolveToPayload( asset.uri );
			if ( !uf::asset::isExpected( payload, type ) ) continue;
			payload.object = self.resolvable<>();
			payload.async = asset.async;
			payload.asComponent = asset.component;
			switch ( type ) {
				case uf::asset::Type::AUDIO: {
					payload.asComponent = false;
					if ( asset.bind ) uf::instantiator::bind( "AudioEmitterBehavior", self );
				} break;
				case uf::asset::Type::LUA: {
					payload.asComponent = false;
					if ( asset.bind ) uf::instantiator::bind( "LuaBehavior", self );
				} break;
				case uf::asset::Type::GRAPH: {
					payload.asComponent = true;
					if ( asset.bind ) uf::instantiator::bind( "GraphBehavior", self );
					payload.metadata = ::graphOf( layers, metadata.system.root, asset.uri );
					const auto& graph = payload.metadata;
					// (what plays while the rest of the graph loads: soundscapes, music)
					if ( ext::json::isObject( ::member( graph, "assets" ) ) || ext::json::isArray( ::member( graph, "assets" ) ) ) {
						ext::json::Value loads;
						loads["assets"] = graph["assets"];
						queued( scene, uf::description::fromJson( loads, "", metadata.system.root ) );
					}
					// a graph's music is its scene's (its AudioEmitterBehavior's `bgm`), given once the scene holds it (a scene is made after the assets it loads)
					ext::json::Value bgm;
					if ( ext::json::isObject( ::member( graph, "bgm" ) ) ) bgm["bgm"] = graph["bgm"];
					else if ( ::member( graph, "bgm" ).is<uf::stl::string>() ) bgm["bgm"]["load"] = graph["bgm"];
					if ( !ext::json::isNull( bgm ) ) uf::thread::queue( uf::thread::mainThreadName, [uid = scene.getUid(), bgm]{
						auto* holder = uf::Entity::find( uid );
						const auto bound = holder ? uf::property::find( *holder, "bgm.load" ) : uf::property::Bound{};
						if ( !bound.binding ) return;
						uf::property::load( *bound.binding->table, bound.object, bgm, [&]( const uf::property::Property& property ){ if ( bound.binding->changed ) bound.binding->changed( *holder, property ); } );
					});
				} break;
				default: break;
			}
			self.queueHook( "asset:QueueLoad.%UID%", payload, asset.delay );
		}
	}
	// its children: its file's own entities now, files now or after their delay
	// its file's entities: its own and its prefabs' (one a prefab has that it says again: its prefab's, what it says over it; one it leaves out is not made),
	// each under the one its `parent` says (one whose parent is not there, under it), marked as placed before it starts (what it registers as: its I/O, its ID)
	void makeEntities( uf::Object& self, const Description& d, const uf::stl::vector<const Description*>& overs ) {
		struct Placed { const Description* base = nullptr; uf::stl::vector<const Description*> over; bool made = false; };
		uf::stl::vector<Placed> placed;
		const auto add = [&]( const Description& entity ) {
			for ( auto& p : placed ) if ( p.base->id == entity.id ) { p.over.emplace_back( &entity ); return; }
			placed.push_back( { &entity } );
		};
		const auto chain = d.chain();
		for ( auto it = chain.rbegin(); it != chain.rend(); ++it ) for ( const auto& entity : (*it)->entities ) add( entity );
		for ( const auto* over : overs ) for ( const auto& entity : over->entities ) add( entity );
		if ( placed.empty() ) return;
		const auto said = [&]( const Placed& p, auto get ) { for ( auto it = p.over.rbegin(); it != p.over.rend(); ++it ) if ( const auto v = get( **it ); v.first ) return v.second; return get( *p.base ).second; };
		const auto parentOf = [&]( const Placed& p ) { return said( p, []( const Description& e ) { return std::make_pair( e.parent.said(), e.parent ); } ); };
		const auto ignored = [&]( const Placed& p ) { return said( p, []( const Description& e ) { return std::make_pair( ( e.flags & Description::IGNORE_SAID ) != 0, e.ignored() ); } ); };
		const auto root = self.getComponent<uf::ObjectBehavior::Metadata>().system.root;
		std::function<void( uf::Object&, const uf::description::Id& )> under;
		const auto make = [&]( uf::Object& parent, Placed& p ) {
			p.made = true;
			if ( ignored( p ) ) return;
			const auto type = p.base->typed();
			auto& child = uf::instantiator::instantiate( type.empty() ? "Object" : type ).as<uf::Object>();
			parent.addChild( child );
			uf::description::Placement placement;
			placement.root = root;
			for ( const auto* over : p.over ) placement.over.emplace_back( std::shared_ptr<const Description>( std::shared_ptr<const Description>(), over ) ); // (its file's: not owned)
			uf::description::make( child, *p.base, std::move( placement ) );
			child.getComponent<uf::description::Made>().placed = true;
			child.initialize();
			under( child, p.base->id );
		};
		under = [&]( uf::Object& parent, const uf::description::Id& id ) { for ( auto& p : placed ) if ( !p.made && parentOf( p ) == id ) make( parent, p ); };
		under( self, {} );
		// (one under what it has none of: under it)
		for ( auto& p : placed ) {
			if ( p.made ) continue;
			const auto parent = parentOf( p );
			bool there = false;
			for ( const auto& q : placed ) there = there || q.base->id == parent;
			if ( there ) continue; // (under one left out: not made)
			UF_MSG_WARNING( "{}: its entity {} is under {}, which it has none of: made under it", d.source.empty() ? self.getName() : d.source, p.base->id.text(), parent.text() );
			make( self, p );
		}
	}
	void makeChildren( uf::Object& self, const Description& d, const uf::stl::vector<const Description*>& overs ) {
		// (marked before it starts: what it registers as, its I/O, its ID)
		const auto placed = []( uf::Entity& child ) {
			auto& made = child.getComponent<uf::description::Made>();
			made.placed = true;
			if ( made.description ) child.initialize(); // (one left out is not made)
		};
		::makeEntities( self, d, overs );
		for ( const auto* link : d.chain() ) for ( const auto& child : link->children ) {
			if ( child.file.empty() ) continue;
			uf::asset::Payload payload = self.resolveToPayload( child.file );
			if ( !uf::asset::isExpected( payload, uf::asset::Type::JSON ) ) continue;
			payload.placed = true;
			if ( child.delay > -1 ) {
				payload.uri = child.file;
				self.queueHook( "asset:Load.%UID%", payload, child.delay );
				continue;
			}
			placed( self.loadChild( payload.filename, false ) );
		}
	}
	// whether what an entity is made of (its chain, what is over it) has it among its file's entities
	bool among( const uf::description::Made& file, const Description* d ) {
		for ( const auto* link : file.layers() ) for ( const auto& entity : link->entities ) if ( &entity == d ) return true;
		return false;
	}
}

uf::stl::vector<const uf::description::Description*> uf::description::Made::layers() const {
	uf::stl::vector<const Description*> out;
	if ( description ) {
		out = description->chain();
		std::reverse( out.begin(), out.end() );
	}
	for ( const auto* layer : over ) if ( layer ) out.emplace_back( layer );
	return out;
}
uf::description::Made* uf::description::madeOf( uf::Entity& entity ) { return entity.hasComponent<Made>() ? &entity.getComponent<Made>() : nullptr; }
const uf::description::Made* uf::description::madeOf( const uf::Entity& entity ) { return entity.hasComponent<Made>() ? &entity.getComponent<Made>() : nullptr; }

size_t uf::description::load( const uf::stl::vector<const Description*>& layers, const uf::property::Table& table, void* object ) {
	const auto& hashes = ::hashesOf( table );
	size_t read = 0;
	for ( const auto* layer : layers ) for ( const auto& value : valuesOf( layer->values ) ) {
		for ( size_t i = 0; i < hashes.size(); ++i ) {
			if ( hashes[i] != value.hash ) continue;
			read += ::applied( value, table, table.properties[i], object );
			break;
		}
	}
	return read;
}
size_t uf::description::load( uf::Entity& entity, const uf::property::Table& table, void* object ) {
	const auto* made = madeOf( entity );
	return made ? load( made->layers(), table, object ) : 0;
}
ext::json::Value uf::description::pendingOf( uf::Entity& entity ) {
	ext::json::Value out;
	const auto* made = madeOf( entity );
	if ( !made ) return out;
	for ( const auto* layer : made->layers() ) {
		if ( layer->pending.empty() ) continue;
		ext::json::Value said;
		uf::stl::reader r( layer->pending.data(), layer->pending.size() );
		uf::property::bytes::get( r, said );
		ext::json::overlay( out, said );
	}
	return out;
}
ext::json::Value uf::description::said( const uf::stl::vector<const Description*>& layers, const uf::stl::string& name ) {
	const auto* p = path( name );
	if ( !p || !p->binding->table->construct ) return ext::json::Value();
	const auto& table = *p->binding->table;
	void* object = ::operator new( table.size, std::align_val_t( std::max<size_t>( table.align, alignof( std::max_align_t ) ) ) );
	table.construct( object );
	bool any = false;
	for ( const auto* layer : layers ) {
		Value value;
		if ( find( layer->values, p->hash, value ) ) any = ::applied( value, table, *p->property, object ) || any;
	}
	ext::json::Value out = any ? uf::property::write( *p->property, object ) : ext::json::Value();
	table.destroy( object );
	::operator delete( object, std::align_val_t( std::max<size_t>( table.align, alignof( std::max_align_t ) ) ) );
	return out;
}
ext::json::Value uf::description::said( uf::Entity& entity, const uf::stl::string& name ) {
	const auto* made = madeOf( entity );
	return made ? said( made->layers(), name ) : ext::json::Value();
}

std::shared_ptr<const uf::description::Description> uf::description::ofMetadata( const ext::json::Value& json, bool pending, Report* report ) {
	ext::json::Value file;
	if ( ext::json::isObject( json ) ) {
		ext::json::forEach( json, [&]( const uf::stl::string& key, const ext::json::Value& value ) {
			if ( key == "system" ) ext::json::forEach( value, [&]( const uf::stl::string& k, const ext::json::Value& v ) { file[k] = v; } );
			else file["metadata"][key] = value;
		});
	}
	return std::make_shared<const Description>( fromJson( file, "", "", report, pending ) );
}

void uf::description::describe( uf::Entity& entity, const ext::json::Value& json ) {
	auto layer = ofMetadata( json, true );
	auto& made = entity.getComponent<Made>();
	if ( !made.description ) made.description = layer.get();
	else made.over.emplace_back( layer.get() );
	made.own.emplace_back( std::move( layer ) );
}
bool uf::description::make( uf::Object& self, std::shared_ptr<const Description> own, Placement&& placement ) {
	if ( !own ) return false;
	const auto* d = own.get();
	self.getComponent<Made>().own.emplace_back( std::move( own ) );
	return make( self, *d, std::move( placement ) );
}
bool uf::description::make( uf::Object& self, const Description& d, Placement&& placement ) {
	auto& made = self.getComponent<Made>();
	made.description = &d;
	for ( auto& layer : placement.over ) if ( layer ) { made.over.emplace_back( layer.get() ); made.own.emplace_back( std::move( layer ) ); }
	const auto layers = made.layers();

	auto& metadata = self.getComponent<uf::ObjectBehavior::Metadata>();
	if ( !d.source.empty() ) {
		metadata.system.filename = d.source;
		metadata.system.root = uf::io::directory( d.source );
		metadata.system.hotReload.mtime = uf::io::mtime( d.source ) + 10;
	} else if ( !placement.root.empty() ) metadata.system.root = placement.root;
	self.wake();

	// its name (else its class's), and where it is as it says, whatever it was: what is over it (an instance's delta on it), nearest first, then its chain
	const auto overs = made.over; // (farthest first)
	const uf::stl::string* named = nullptr;
	for ( auto it = overs.rbegin(); it != overs.rend() && !named; ++it ) if ( !(*it)->name.empty() ) named = &(*it)->name;
	const auto& name = named ? *named : d.named();
	self.setName( name.empty() ? d.typed() : name );
	if ( placement.transform ) {
		auto& transform = self.getComponent<pod::Transform<>>();
		const auto chain = d.chain();
		const auto first = [&]( uint8_t bit ) -> const Description* {
			for ( auto it = overs.rbegin(); it != overs.rend(); ++it ) if ( (*it)->said & bit ) return *it;
			for ( const auto* link : chain ) if ( link->said & bit ) return link;
			return nullptr;
		};
		if ( const auto* at = first( Description::POSITION ) ) transform.position = at->transform.position;
		if ( const auto* at = first( Description::ORIENTATION ) ) transform.orientation = at->transform.orientation;
		if ( const auto* at = first( Description::SCALE ) ) transform.scale = at->transform.scale;
		if ( first( Description::REFERENCE ) && self.hasParent() ) transform.reference = &self.getParent().getComponent<pod::Transform<>>();
	}

	// its class's behaviors, its own, then its prefabs', then what is over it adds
	const auto& type = d.typed();
	if ( !type.empty() ) uf::instantiator::bind( type, self );
	auto bound = d.bound();
	for ( const auto* behavior : bound ) self.addBehavior( *behavior );
	for ( const auto* over : overs ) for ( const auto* behavior : over->behaviors ) {
		if ( std::find( bound.begin(), bound.end(), behavior ) != bound.end() ) continue;
		bound.emplace_back( behavior );
		self.addBehavior( *behavior );
	}

	::queueAssets( self, d, layers );
	::makeChildren( self, d, overs );
	return true;
}

size_t uf::description::reload( uf::Object& self, const Description& now ) {
	auto* made = madeOf( self );
	if ( !made ) return 0;
	const auto before = made->layers();
	made->description = &now;
	const auto after = made->layers();
	// each of its tables' properties its layers say otherwise now: set (a property no longer said, its default), what it makes again told
	size_t set = 0;
	for ( const auto& bound : uf::property::of( self ) ) {
		for ( const auto& property : bound.binding->table->properties ) {
			const auto was = said( before, property.name ), is = said( after, property.name );
			if ( was == is ) continue;
			if ( uf::property::set( self, property.name, is ).empty() ) ++set;
		}
	}
	// where it is, where it says
	auto& transform = self.getComponent<pod::Transform<>>();
	const auto chain = now.chain();
	for ( const auto* link : chain ) if ( link->said & Description::POSITION ) { transform.position = link->transform.position; break; }
	for ( const auto* link : chain ) if ( link->said & Description::ORIENTATION ) { transform.orientation = link->transform.orientation; break; }
	for ( const auto* link : chain ) if ( link->said & Description::SCALE ) { transform.scale = link->transform.scale; break; }
	return set;
}

bool uf::description::reloadAsset( uf::Object& self, const uf::stl::string& uri ) {
	const auto* made = madeOf( self );
	if ( !made || !made->description ) return false;
	const auto layers = made->layers();
	const auto& root = self.getComponent<uf::ObjectBehavior::Metadata>().system.root;
	for ( const auto* link : made->description->chain() ) for ( const auto& asset : link->assets ) {
		if ( asset.uri != uri ) continue;
		uf::asset::Payload payload = self.resolveToPayload( asset.uri );
		payload.object = self.resolvable<>();
		payload.async = asset.async;
		payload.asComponent = asset.component;
		if ( (uf::asset::Type) asset.type == uf::asset::Type::GRAPH ) {
			payload.asComponent = true;
			payload.metadata = ::graphOf( layers, root, asset.uri );
			// (what it drew given back: its nodes are under its root, the entity's child, taken out with it)
			if ( self.hasComponent<pod::Graph>() ) {
				auto& graph = self.getComponent<pod::Graph>();
				if ( graph.root.entity && graph.root.entity != &self ) graph.root.entity->queueDeletion();
				uf::graph::release( graph );
				graph = pod::Graph{};
			}
		}
		// (now, not queued: a queued hook waits on the simulation's clock, which an editor pauses; what reads it reads it as it is called; a load of it still
		// queued is this one, not read into it again after)
		auto& queue = self.getComponent<uf::ObjectBehavior::Metadata>().hooks.queue;
		queue.erase( std::remove_if( queue.begin(), queue.end(), [&]( const uf::ObjectBehavior::Metadata::Queued& q ) {
			return q.type == 1 && q.name == "asset:QueueLoad.%UID%" && q.userdata.is<uf::asset::Payload>() && q.userdata.get<uf::asset::Payload>().filename == payload.filename;
		} ), queue.end() );
		payload.async = false;
		if ( uf::asset::load( payload ).empty() ) return false; // (read into its component: what asset:Load takes as read)
		self.callHook( "asset:Load.%UID%", payload );
		return true;
	}
	return false;
}

std::pair<uf::stl::string, uf::stl::string> uf::description::split( const uf::stl::string& id ) {
	const auto hash = id.find( '#' );
	if ( hash == uf::stl::string::npos ) return { id, "" };
	const auto slash = id.rfind( '/' );
	const auto at = slash != uf::stl::string::npos && slash > hash ? slash : hash;
	return { id.substr( 0, at ), id.substr( at + 1 ) };
}
uf::stl::string uf::description::join( const uf::stl::string& scope, const uf::stl::string& key ) {
	if ( key.empty() ) return scope;
	if ( scope.empty() ) return "";
	return scope + ( scope.find( '#' ) == uf::stl::string::npos ? "#" : "/" ) + key;
}
uf::stl::string uf::description::idOf( const pod::Graph& graph, int32_t index ) {
	const auto key = uf::graph::idOf( graph, index );
	if ( key.empty() ) return "";
	// (the entity it is of: its root's, or what holds its root)
	uf::Entity* owner = graph.root.entity;
	while ( owner && !( owner->hasComponent<pod::Graph>() && &owner->getComponent<pod::Graph>() == &graph ) ) owner = owner->hasParent() ? &owner->getParent() : nullptr;
	const auto placer = owner ? idOf( *owner ) : uf::stl::string();
	if ( placer.empty() ) return "";
	// placed by a file: in the URI it says it by; else through what placed it
	if ( placer.find( '#' ) == uf::stl::string::npos ) return join( graph.settings.placed.empty() ? graph.name : graph.settings.placed, key );
	return placer + "/" + key;
}
uf::stl::string uf::description::idOf( uf::Entity& entity ) {
	// a graph's node: its graph's, then its node's
	if ( entity.hasParent() ) {
		pod::Graph* graph = nullptr;
		if ( auto* node = uf::graph::nodeOf( entity.as<uf::Object>(), &graph ); node && graph ) return idOf( *graph, (int32_t) ( node - graph->nodes.data() ) );
	}
	const auto* made = madeOf( entity );
	if ( !made || !made->description ) return "";
	const auto* d = made->description;
	// a file whole: a scene's, or one its parent lists where its parent is placed (one of a template's a script or the game made is not)
	if ( !d->source.empty() ) {
		if ( !entity.hasParent() ) return d->source;
		return made->placed && !idOf( entity.getParent() ).empty() ? d->source : "";
	}
	// one of its file's entities: through the entity of its file (where its maker says, that)
	if ( !d->id.said() || !made->placed ) return "";
	if ( !made->scope.empty() ) return join( made->scope, d->id.text() );
	for ( uf::Entity* at = entity.hasParent() ? &entity.getParent() : nullptr; at; at = at->hasParent() ? &at->getParent() : nullptr ) {
		const auto* file = madeOf( *at );
		if ( !file || !file->description || !::among( *file, d ) ) continue;
		return join( idOf( *at ), d->id.text() );
	}
	return "";
}
