// entities made from descriptions: no JSON kept on them; behaviors read their values from the layers as they initialize
#include <limen/engine/description/description.h>
#include <limen/engine/object/object.h>
#include <limen/engine/object/behavior.h>
#include <limen/engine/instantiator/instantiator.h>
#include <limen/engine/asset/asset.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/thread/thread.h>
#include <limen/utils/io/file.h>
#include <limen/utils/io/fmt.h>
#include <limen/utils/memory/unordered_map.h>

#include <algorithm>
#include <mutex>
#include <functional>

namespace {
	using limen::description::Description;

	// each table's property name hashes, computed once per table
	const limen::stl::vector<uint32_t>& hashesOf( const limen::property::Table& table ) {
		static std::mutex mutex;
		static limen::stl::unordered_map<const limen::property::Table*, limen::stl::vector<uint32_t>> cached;
		static size_t revision = 0;
		std::lock_guard<std::mutex> lock( mutex );
		if ( revision != limen::property::bindingsRevision() ) cached.clear(), revision = limen::property::bindingsRevision(); // (a table gone, another may come at its address)
		auto& hashes = cached[&table];
		if ( hashes.size() != table.properties.size() ) {
			hashes.clear();
			for ( const auto& property : table.properties ) hashes.emplace_back( limen::description::hashOf( property.name ) );
		}
		return hashes;
	}
	// a default-constructed struct of a table
	struct Instance {
		const limen::property::Table& table;
		void* at;
		Instance( const limen::property::Table& t ) : table( t ), at( ::operator new( t.size, std::align_val_t( std::max<size_t>( t.align, alignof( std::max_align_t ) ) ) ) ) { t.construct( at ); }
		~Instance() { table.destroy( at ); ::operator delete( at, std::align_val_t( std::max<size_t>( table.align, alignof( std::max_align_t ) ) ) ); }
	};
	// a value read into a field; one name is one type, which the registry checks
	bool readInto( const limen::description::Value& value, const limen::property::Property& property, void* object ) {
		const auto paths = limen::description::paths( value.hash );
		if ( paths.empty() ) { auto reader = value.reader(); return !value.mask && property.codec->unpack( property.in( object ), reader ); }
		if ( !paths.front()->property->codec->sameType( *property.codec ) ) return false;
		return limen::description::apply( value, *paths.front(), property.in( object ) );
	}

	// queues its chain's assets, its own before its prefabs', each binding the behavior that plays it
	void queueAssets( limen::Object& self, const Description& d ) {
		auto& metadata = self.getComponent<limen::ObjectBehavior::State>();
		for ( const auto* link : d.chain() ) for ( const auto& asset : link->assets ) {
			const auto type = (limen::asset::Type) asset.type;
			limen::asset::Payload payload = self.resolveToPayload( asset.uri );
			if ( !limen::asset::isExpected( payload, type ) ) {
				if ( !payload.filename.empty() && !limen::asset::loaderOf( payload.filename ) ) LIMEN_MSG_WARNING( "{}: {} is read by nothing in this build, and it has no export", self.name(), payload.filename );
				continue;
			}
			payload.object = self.resolvable<>();
			payload.async = asset.async;
			payload.asComponent = asset.component;
			switch ( type ) {
				case limen::asset::Type::AUDIO: {
					payload.asComponent = false;
					if ( asset.bind ) limen::instantiator::attach( "AudioEmitterBehavior", self );
				} break;
				case limen::asset::Type::LUA: {
					payload.asComponent = false;
					if ( asset.bind ) limen::instantiator::attach( "LuaBehavior", self );
				} break;
				case limen::asset::Type::GRAPH: {
					payload.asComponent = true;
					if ( asset.bind ) limen::instantiator::attach( "GraphBehavior", self );
					if ( const auto* origin = limen::description::originOf( self ) ) payload.layers = origin->shared();
					payload.root = metadata.system.root;
					payload.parentUri = asset.uri;
				} break;
				default: break;
			}
			self.queueHook( "asset:QueueLoad.%UID%", payload, asset.delay );
		}
	}
	// its file's inline entities, its own and its prefabs': an outer layer's entry of the same ID goes over the prefab's, a left-out one is not made;
	// each goes under the one its `parent` names, or under it when that is missing, and is marked placed before it starts: its I/O and ID read that
	void makeEntities( limen::Object& self, const Description& d, const limen::stl::vector<const Description*>& overs, bool start ) {
		// each entry held by its layer's owner, as the entity made of it holds it: a layer the entity owns (an add's, an editor's) may go before it
		struct Placed { std::shared_ptr<const Description> base; limen::stl::vector<std::shared_ptr<const Description>> over; bool made = false; };
		limen::stl::vector<Placed> placed;
		const auto* origin = limen::description::originOf( self );
		const auto ownerOf = [&]( const Description* layer ) {
			if ( origin ) for ( const auto& own : origin->own ) if ( own.get() == layer ) return own;
			return std::shared_ptr<const Description>(); // the cache's, never freed
		};
		const auto add = [&]( const Description* layer, const Description& entity ) {
			std::shared_ptr<const Description> held( ownerOf( layer ), &entity );
			for ( auto& p : placed ) if ( p.base->id == entity.id ) { p.over.emplace_back( std::move( held ) ); return; }
			placed.push_back( { std::move( held ) } );
		};
		const auto chain = d.chain();
		for ( auto it = chain.rbegin(); it != chain.rend(); ++it ) for ( const auto& entity : (*it)->entities ) add( *it, entity );
		for ( const auto* over : overs ) for ( const auto& entity : over->entities ) add( over, entity );
		if ( placed.empty() ) return;
		const auto nearest = [&]( const Placed& p, auto get ) { for ( auto it = p.over.rbegin(); it != p.over.rend(); ++it ) if ( const auto v = get( **it ); v.first ) return v.second; return get( *p.base ).second; };
		const auto parentOf = [&]( const Placed& p ) { return nearest( p, []( const Description& e ) { return std::make_pair( e.parent.valid(), e.parent ); } ); };
		const auto ignored = [&]( const Placed& p ) { return nearest( p, []( const Description& e ) { return std::make_pair( ( e.flags & Description::IGNORE_SET ) != 0, e.ignored() ); } ); };
		const auto root = self.getComponent<limen::ObjectBehavior::State>().system.root;
		std::function<void( limen::Object&, const limen::description::Id& )> under;
		const auto make = [&]( limen::Object& parent, Placed& p ) {
			p.made = true;
			if ( ignored( p ) ) return;
			const auto type = p.base->typed();
			auto& child = limen::instantiator::instantiate( type.empty() ? "Object" : type ).as<limen::Object>();
			parent.addChild( child );
			limen::description::Placement placement;
			placement.root = root;
			placement.over = p.over;
			child.load( p.base, std::move( placement ) );
			child.getComponent<limen::description::Origin>().fromFile = true;
			if ( start ) child.initialize();
			under( child, p.base->id );
		};
		under = [&]( limen::Object& parent, const limen::description::Id& id ) { for ( auto& p : placed ) if ( !p.made && parentOf( p ) == id ) make( parent, p ); };
		under( self, {} );
		// one whose parent is missing goes under it
		for ( auto& p : placed ) {
			if ( p.made ) continue;
			const auto parent = parentOf( p );
			bool parentListed = false;
			for ( const auto& q : placed ) parentListed = parentListed || q.base->id == parent;
			if ( parentListed ) continue; // under a left-out one: not made
			LIMEN_MSG_WARNING( "{}: its entity {} is under {}, which it has none of: made under it", d.source.empty() ? self.name() : d.source, p.base->id.text(), parent.text() );
			make( self, p );
		}
	}
	// its inline entities now, child files now or after their delay; `start` starts each as made, else with its parent as that enters the scene
	void makeChildren( limen::Object& self, const Description& d, const limen::stl::vector<const Description*>& overs, bool start ) {
		// marked placed before it starts: its I/O and ID read that
		const auto markPlaced = [start]( limen::Entity& child ) {
			auto& origin = child.getComponent<limen::description::Origin>();
			origin.fromFile = true;
			if ( origin.description && start ) child.initialize(); // a left-out one is not made
		};
		::makeEntities( self, d, overs, start );
		for ( const auto* link : d.chain() ) for ( const auto& child : link->children ) {
			if ( child.file.empty() ) continue;
			limen::asset::Payload payload = self.resolveToPayload( child.file );
			if ( !limen::asset::isExpected( payload, limen::asset::Type::JSON ) ) continue;
			payload.fromFile = true;
			if ( child.delay > -1 ) {
				payload.uri = child.file;
				self.queueHook( "asset:Load.%UID%", payload, child.delay );
				continue;
			}
			markPlaced( self.loadChild( payload.filename, false ) );
		}
	}
	// applies a layer's transform: a given part replaces, an offset adds; true for an offset
	bool compose( pod::Transform<>& transform, const Description& layer ) {
		const uint8_t parts = layer.transformSet;
		const auto& at = layer.transform;
		if ( parts & Description::OFFSET ) {
			if ( parts & Description::POSITION ) transform.position += at.position;
			if ( parts & Description::ORIENTATION ) transform.orientation = limen::quaternion::multiply( at.orientation, transform.orientation );
			return true;
		}
		if ( parts & Description::POSITION ) transform.position = at.position;
		if ( parts & Description::ORIENTATION ) transform.orientation = at.orientation;
		if ( parts & Description::SCALE ) transform.scale = at.scale;
		return false;
	}
	// whether `d` is an inline entity of an entity's layers: its chain and what is over it
	bool among( const limen::description::Origin& file, const Description* d ) {
		for ( const auto* link : file.layers() ) for ( const auto& entity : link->entities ) if ( &entity == d ) return true;
		return false;
	}
}

limen::stl::vector<const limen::description::Description*> limen::description::Origin::layers() const {
	limen::stl::vector<const Description*> out;
	if ( description ) {
		out = description->chain();
		std::reverse( out.begin(), out.end() );
	}
	for ( const auto* layer : over ) if ( layer ) out.emplace_back( layer );
	return out;
}
limen::stl::vector<std::shared_ptr<const limen::description::Description>> limen::description::Origin::shared() const {
	limen::stl::vector<std::shared_ptr<const Description>> out;
	for ( const auto* layer : layers() ) {
		std::shared_ptr<const Description> holder;
		for ( const auto& o : own ) if ( o.get() == layer ) { holder = o; break; }
		out.emplace_back( holder ? holder : std::shared_ptr<const Description>( std::shared_ptr<const Description>(), layer ) );
	}
	return out;
}
limen::description::Origin* limen::description::originOf( limen::Entity& entity ) { return entity.hasComponent<Origin>() ? &entity.getComponent<Origin>() : nullptr; }
const limen::description::Origin* limen::description::originOf( const limen::Entity& entity ) { return entity.hasComponent<Origin>() ? &entity.getComponent<Origin>() : nullptr; }

size_t limen::description::load( const limen::stl::vector<const Description*>& layers, const limen::property::Table& table, void* object ) {
	const auto& hashes = ::hashesOf( table );
	size_t count = 0;
	for ( const auto* layer : layers ) for ( const auto& value : valuesOf( layer->values ) ) {
		for ( size_t i = 0; i < hashes.size(); ++i ) {
			if ( hashes[i] != value.hash ) continue;
			count += ::readInto( value, table.properties[i], object );
			break;
		}
	}
	return count;
}
size_t limen::description::load( limen::Entity& entity, const limen::property::Table& table, void* object ) {
	const auto* origin = originOf( entity );
	return origin ? load( origin->layers(), table, object ) : 0;
}
ext::json::Value limen::description::pendingOf( limen::Entity& entity ) {
	ext::json::Value out;
	const auto* origin = originOf( entity );
	if ( !origin ) return out;
	for ( const auto* layer : origin->layers() ) {
		if ( layer->pending.empty() ) continue;
		ext::json::Value keys;
		limen::stl::reader r( layer->pending.data(), layer->pending.size() );
		limen::property::bytes::get( r, keys );
		ext::json::overlay( out, keys );
	}
	return out;
}
ext::json::Value limen::description::jsonOf( const limen::stl::vector<const Description*>& layers, const limen::stl::string& name ) {
	const auto* p = path( name );
	if ( !p || !p->binding->table->construct ) return ext::json::Value();
	::Instance object( *p->binding->table );
	bool any = false;
	for ( const auto* layer : layers ) {
		Value value;
		if ( find( layer->values, p->hash, value ) ) any = ::readInto( value, *p->property, object.at ) || any;
	}
	return any ? limen::property::write( *p->property, object.at ) : ext::json::Value();
}
ext::json::Value limen::description::jsonOf( limen::Entity& entity, const limen::stl::string& name ) {
	const auto* origin = originOf( entity );
	return origin ? jsonOf( origin->layers(), name ) : ext::json::Value();
}
bool limen::description::sets( limen::Entity& entity, const limen::stl::string& name ) {
	const auto* origin = originOf( entity );
	const auto* p = path( name );
	if ( !origin || !p ) return false;
	Value value;
	for ( const auto* layer : origin->layers() ) if ( find( layer->values, p->hash, value ) ) return true;
	return false;
}

std::shared_ptr<const limen::description::Description> limen::description::fromKeys( const ext::json::Value& json, bool pending, Report* report ) {
	ext::json::Value file;
	if ( ext::json::isObject( json ) ) {
		for ( const auto& [ key, value ] : json.items() ) {
			if ( key == "system" ) for ( const auto& [ k, v ] : value.items() ) file[k] = v;
			else file["metadata"][key] = value;
		}
	}
	return std::make_shared<const Description>( fromJson( file, "", "", report, pending ) );
}

void limen::description::describe( limen::Entity& entity, const ext::json::Value& json ) {
	auto layer = fromKeys( json, true );
	auto& origin = entity.getComponent<Origin>();
	if ( !origin.description ) origin.description = layer.get();
	else origin.over.emplace_back( layer.get() );
	origin.own.emplace_back( std::move( layer ) );
}
bool limen::Object::load( std::shared_ptr<const Description> own, limen::description::Placement&& placement ) {
	if ( !own ) return false;
	const auto* d = own.get();
	this->getComponent<limen::description::Origin>().own.emplace_back( std::move( own ) );
	return this->load( *d, std::move( placement ) );
}
bool limen::Object::load( const Description& d ) {
	return this->load( d, limen::description::Placement{} );
}
bool limen::Object::load( const Description& d, limen::description::Placement&& placement ) {
	auto& self = *this;
	auto& origin = self.getComponent<limen::description::Origin>();
	origin.description = &d;
	for ( auto& layer : placement.over ) if ( layer ) { origin.over.emplace_back( layer.get() ); origin.own.emplace_back( std::move( layer ) ); }
	const auto layers = origin.layers();

	auto& metadata = self.getComponent<limen::ObjectBehavior::State>();
	if ( !d.source.empty() ) {
		metadata.system.filename = d.source;
		metadata.system.root = limen::io::directory( d.source );
		metadata.system.hotReload.mtime = limen::io::mtime( d.source ) + 10;
	} else if ( !placement.root.empty() ) metadata.system.root = placement.root;
	self.wake();

	// its name, else its class: the nearest layer over it that has one, then its chain
	const auto overs = origin.over; // farthest first
	const limen::stl::string* nearestName = nullptr;
	for ( auto it = overs.rbegin(); it != overs.rend() && !nearestName; ++it ) if ( !(*it)->name.empty() ) nearestName = &(*it)->name;
	const auto& name = nearestName ? *nearestName : d.named();
	self.setName( name.empty() ? d.typed() : name );
	// its transform from the layers, farthest first, under its parent or an anchor where a layer asks
	{
		auto& transform = self.getComponent<pod::Transform<>>();
		for ( const auto* layer : layers ) {
			if ( ::compose( transform, *layer ) ) continue;
			if ( ( layer->transformSet & Description::REFERENCE ) && self.hasParent() ) transform.reference = &self.getParent().getComponent<pod::Transform<>>();
			if ( !layer->anchor.empty() && placement.anchor ) placement.anchor( transform, *layer );
		}
	}

	// behaviors: its class's, its own, its prefabs', then the layers over it
	const auto& type = d.typed();
	if ( !type.empty() ) limen::instantiator::attach( type, self );
	auto bound = d.bound();
	for ( const auto* behavior : bound ) self.addBehavior( *behavior );
	for ( const auto* over : overs ) for ( const auto* behavior : over->behaviors ) {
		if ( std::find( bound.begin(), bound.end(), behavior ) != bound.end() ) continue;
		bound.emplace_back( behavior );
		self.addBehavior( *behavior );
	}

	::queueAssets( self, d );
	::makeChildren( self, d, overs, placement.start );
	return true;
}

pod::Transform<> limen::description::placed( const limen::stl::vector<const Description*>& layers ) {
	pod::Transform<> transform;
	for ( const auto* layer : layers ) if ( layer ) ::compose( transform, *layer );
	return transform;
}

size_t limen::description::reload( limen::Object& self, const Description& now ) {
	auto* origin = originOf( self );
	if ( !origin ) return 0;
	const auto before = origin->layers();
	origin->description = &now;
	const auto after = origin->layers();
	// each property the layers now give differently is set, unset ones to default, and `changed` called
	size_t changedCount = 0;
	for ( const auto& bound : limen::property::of( self ) ) {
		const auto& table = *bound.binding->table;
		if ( !table.construct ) continue; // a script's table, never in a description
		::Instance previous( table ), current( table );
		load( before, table, previous.at );
		load( after, table, current.at );
		for ( const auto& property : table.properties ) {
			if ( property.codec->equal( property.in( previous.at ), property.in( current.at ) ) ) continue;
			limen::stl::vector<uint8_t> bytes;
			limen::stl::writer w( bytes );
			property.codec->pack( property.in( current.at ), w );
			limen::stl::reader r( bytes.data(), bytes.size() );
			if ( !property.codec->unpack( property.in( bound.object ), r ) ) continue;
			if ( bound.binding->changed ) bound.binding->changed( self, property );
			++changedCount;
		}
	}
	// its transform, each part its layers give, composed as a load composes them (offsets adding)
	uint8_t parts = 0;
	for ( const auto* layer : after ) parts |= layer->transformSet;
	const auto at = placed( after );
	auto& transform = self.getComponent<pod::Transform<>>();
	if ( parts & Description::POSITION ) transform.position = at.position;
	if ( parts & Description::ORIENTATION ) transform.orientation = at.orientation;
	if ( parts & Description::SCALE ) transform.scale = at.scale;
	return changedCount;
}

bool limen::description::reloadAsset( limen::Object& self, const limen::stl::string& uri ) {
	const auto* origin = originOf( self );
	if ( !origin || !origin->description ) return false;
	for ( const auto* link : origin->description->chain() ) for ( const auto& asset : link->assets ) {
		if ( asset.uri != uri ) continue;
		limen::asset::Payload payload = self.resolveToPayload( asset.uri );
		payload.object = self.resolvable<>();
		payload.async = asset.async;
		payload.asComponent = asset.component;
		if ( (limen::asset::Type) asset.type == limen::asset::Type::GRAPH ) {
			payload.asComponent = true;
			payload.layers = limen::graph::descriptionOf( self ); // its layers, the editor's included, and its graph tables as they are now
			payload.root = self.getComponent<limen::ObjectBehavior::State>().system.root;
			payload.parentUri = asset.uri;
			// its draws released and its nodes' entities removed; its other children stay
			limen::graph::unload( self );
		}
		// loaded now, not queued, so the caller sees it on return; a queued load of the same file is dropped so it is not read twice
		auto& queue = self.getComponent<limen::ObjectBehavior::State>().hooks.queue;
		queue.erase( std::remove_if( queue.begin(), queue.end(), [&]( const limen::ObjectBehavior::State::Queued& q ) {
			return q.name == "asset:QueueLoad.%UID%" && q.userdata.is<limen::asset::Payload>() && q.userdata.get<limen::asset::Payload>().filename == payload.filename;
		} ), queue.end() );
		payload.async = false;
		if ( limen::asset::load( payload ).empty() ) return false; // into its component, as asset:Load expects
		self.callHook( "asset:Load.%UID%", payload );
		return true;
	}
	return false;
}

namespace {
	size_t making = 0; // makings under way (main thread)
}
limen::description::Making::Making() { ++::making; }
limen::description::Making::~Making() { --::making; }

uint32_t limen::description::spawn( limen::Entity& entity, uint32_t id ) {
	auto* origin = originOf( entity );
	if ( !origin || !origin->description || origin->fromFile || ::making > 0 || !entity.hasParent() ) return 0;
	if ( origin->description->transient() ) return 0;
	limen::Entity* scene = &entity.getParent();
	while ( scene->hasParent() ) scene = &scene->getParent();
	auto& spawns = scene->getComponent<Spawns>();
	origin->spawn = id ? id : spawns.highest + 1;
	spawns.highest = std::max( spawns.highest, origin->spawn );
	return origin->spawn;
}
bool limen::description::spawned( const limen::Entity& entity ) {
	for ( const limen::Entity* at = &entity; at; at = at->hasParent() ? &at->getParent() : nullptr ) if ( const auto* origin = originOf( *at ); origin && origin->spawn ) return true;
	return false;
}
bool limen::description::spawnOf( limen::Entity& entity, Spawn& out ) {
	const auto* origin = originOf( entity );
	if ( !origin || !origin->spawn || !origin->description || !entity.hasParent() ) return false;
	auto parent = idOf( entity.getParent() );
	if ( parent.empty() ) return false;
	const auto* d = origin->description;
	out = {};
	out.id = origin->spawn;
	out.parent = std::move( parent );
	out.source = d->source;
	// a template: the cache's description of its file; else what code built (or a template since changed), as its bytes
	if ( d->source.empty() || load( d->source ) != d ) out.description = toStream( *d );
	return true;
}
limen::Object* limen::description::respawn( limen::Object& parent, const Spawn& spawn ) {
	limen::Object* made = nullptr;
	if ( spawn.description.empty() ) {
		const auto* d = load( spawn.source );
		if ( !d ) return nullptr;
		made = &parent.makeChild( *d, false ).as<limen::Object>();
	} else {
		Report report;
		Description d;
		d.source = spawn.source; // what its ./ paths resolve against
		limen::stl::reader reader( spawn.description.data(), spawn.description.size() );
		const bool read = fromStream( d, reader, &report );
		for ( const auto& message : report.messages ) LIMEN_MSG_WARNING( "spawn r{}: {}", spawn.id, message );
		if ( !read ) return nullptr;
		made = &parent.makeChild( std::make_shared<const Description>( std::move( d ) ), false ).as<limen::Object>();
	}
	limen::description::spawn( *made, spawn.id );
	made->initialize();
	return made;
}

std::pair<limen::stl::string, limen::stl::string> limen::description::split( const limen::stl::string& id ) {
	const auto hash = id.find( '#' );
	if ( hash == limen::stl::string::npos ) return { id, "" };
	const auto slash = id.rfind( '/' );
	const auto at = slash != limen::stl::string::npos && slash > hash ? slash : hash;
	return { id.substr( 0, at ), id.substr( at + 1 ) };
}
limen::stl::string limen::description::join( const limen::stl::string& scope, const limen::stl::string& key ) {
	if ( key.empty() ) return scope;
	if ( scope.empty() ) return "";
	return scope + ( scope.find( '#' ) == limen::stl::string::npos ? "#" : "/" ) + key;
}
limen::stl::string limen::description::idOf( limen::Object& root, int32_t index ) {
	const auto key = limen::graph::idOf( limen::graph::modelOf( root ), index );
	if ( key.empty() ) return "";
	// under its instance's root: root.json#n3 for a root placed as a whole file, scene.json#7/n3 for a file's entity
	return join( idOf( root ), key );
}
limen::stl::string limen::description::idOf( limen::Entity& entity ) {
	// an instance node: its root's ID, then its node description's ID; not while it is away with its region, when its root may be gone
	if ( entity.hasParent() ) {
		const auto* part = std::as_const( entity ).getComponentPointer<limen::graph::Part>();
		if ( const int32_t index = part && part->root ? limen::graph::nodeIn( *part->root, entity.as<limen::Object>() ) : -1; index >= 0 ) return idOf( *part->root, index );
	}
	const auto* origin = originOf( entity );
	if ( !origin || !origin->description ) return "";
	const auto* d = origin->description;
	// a spawn: its runtime ID under its scene's
	if ( origin->spawn ) {
		if ( !entity.hasParent() ) return "";
		limen::Entity* scene = &entity.getParent();
		while ( scene->hasParent() ) scene = &scene->getParent();
		return join( idOf( *scene ), Id{ Id::SPAWN, origin->spawn }.text() );
	}
	// a whole file: a scene, or a child file its placed parent lists; not one a script or the game made from a template
	if ( !d->source.empty() ) {
		if ( !entity.hasParent() ) return d->source;
		if ( !origin->fromFile ) return "";
		auto& parent = entity.getParent().as<limen::Object>();
		const auto above = idOf( parent );
		if ( above.empty() ) return "";
		// under a node or a spawn, which may list a file another lists too: scoped by it, and still a file's ID (no `#`: saved into its file)
		if ( limen::graph::nodeOf( parent ) || spawned( parent ) ) return FMT_FORMAT( "{}@{:016x}", d->source, limen::algo::fnv1a<uint64_t>( above ) );
		return d->source;
	}
	// an inline entity: through its file's entity, or the scope its maker gave
	if ( !d->id.valid() || !origin->fromFile ) return "";
	if ( !origin->scope.empty() ) return join( origin->scope, d->id.text() );
	for ( limen::Entity* at = entity.hasParent() ? &entity.getParent() : nullptr; at; at = at->hasParent() ? &at->getParent() : nullptr ) {
		const auto* file = originOf( *at );
		if ( !file || !file->description || !::among( *file, d ) ) continue;
		return join( idOf( *at ), d->id.text() );
	}
	return "";
}
