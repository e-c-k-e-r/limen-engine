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
	// one of a table's structs at its defaults
	struct Instance {
		const uf::property::Table& table;
		void* at;
		Instance( const uf::property::Table& t ) : table( t ), at( ::operator new( t.size, std::align_val_t( std::max<size_t>( t.align, alignof( std::max_align_t ) ) ) ) ) { t.construct( at ); }
		~Instance() { table.destroy( at ); ::operator delete( at, std::align_val_t( std::max<size_t>( table.align, alignof( std::max_align_t ) ) ) ); }
	};
	// a value read into a field (one name is one type, the registry checks)
	bool applied( const uf::description::Value& value, const uf::property::Property& property, void* object ) {
		const auto paths = uf::description::paths( value.hash );
		if ( paths.empty() ) { auto reader = value.reader(); return !value.mask && property.codec->unpack( property.in( object ), reader ); }
		if ( paths.front()->property->codec->pack != property.codec->pack ) return false;
		return uf::description::apply( value, *paths.front(), property.in( object ) );
	}

	// what it loads (its chain's, nearest first: its own before its prefabs'), each bound to what plays it
	void queueAssets( uf::Object& self, const Description& d ) {
		auto& metadata = self.getComponent<uf::ObjectBehavior::Metadata>();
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
					if ( const auto* origin = uf::description::originOf( self ) ) payload.layers = origin->shared();
					payload.root = metadata.system.root;
					payload.parentUri = asset.uri;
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
		const auto parentOf = [&]( const Placed& p ) { return said( p, []( const Description& e ) { return std::make_pair( e.parent.valid(), e.parent ); } ); };
		const auto ignored = [&]( const Placed& p ) { return said( p, []( const Description& e ) { return std::make_pair( ( e.flags & Description::IGNORE_SET ) != 0, e.ignored() ); } ); };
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
			child.load( *p.base, std::move( placement ) );
			child.getComponent<uf::description::Origin>().fromFile = true;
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
			auto& origin = child.getComponent<uf::description::Origin>();
			origin.fromFile = true;
			if ( origin.description ) child.initialize(); // (one left out is not made)
		};
		::makeEntities( self, d, overs );
		for ( const auto* link : d.chain() ) for ( const auto& child : link->children ) {
			if ( child.file.empty() ) continue;
			uf::asset::Payload payload = self.resolveToPayload( child.file );
			if ( !uf::asset::isExpected( payload, uf::asset::Type::JSON ) ) continue;
			payload.fromFile = true;
			if ( child.delay > -1 ) {
				payload.uri = child.file;
				self.queueHook( "asset:Load.%UID%", payload, child.delay );
				continue;
			}
			placed( self.loadChild( payload.filename, false ) );
		}
	}
	// a layer's part of where it is: each part it says replaces, an offset adds to what is under it (true: an offset)
	bool compose( pod::Transform<>& transform, const Description& layer ) {
		const uint8_t sets = layer.transformSet;
		const auto& at = layer.transform;
		if ( sets & Description::OFFSET ) {
			if ( sets & Description::POSITION ) transform.position += at.position;
			if ( sets & Description::ORIENTATION ) transform.orientation = uf::quaternion::multiply( at.orientation, transform.orientation );
			return true;
		}
		if ( sets & Description::POSITION ) transform.position = at.position;
		if ( sets & Description::ORIENTATION ) transform.orientation = at.orientation;
		if ( sets & Description::SCALE ) transform.scale = at.scale;
		return false;
	}
	// whether what an entity is made of (its chain, what is over it) has it among its file's entities
	bool among( const uf::description::Origin& file, const Description* d ) {
		for ( const auto* link : file.layers() ) for ( const auto& entity : link->entities ) if ( &entity == d ) return true;
		return false;
	}
}

uf::stl::vector<const uf::description::Description*> uf::description::Origin::layers() const {
	uf::stl::vector<const Description*> out;
	if ( description ) {
		out = description->chain();
		std::reverse( out.begin(), out.end() );
	}
	for ( const auto* layer : over ) if ( layer ) out.emplace_back( layer );
	return out;
}
uf::stl::vector<std::shared_ptr<const uf::description::Description>> uf::description::Origin::shared() const {
	uf::stl::vector<std::shared_ptr<const Description>> out;
	for ( const auto* layer : layers() ) {
		std::shared_ptr<const Description> holder;
		for ( const auto& o : own ) if ( o.get() == layer ) { holder = o; break; }
		out.emplace_back( holder ? holder : std::shared_ptr<const Description>( std::shared_ptr<const Description>(), layer ) );
	}
	return out;
}
uf::description::Origin* uf::description::originOf( uf::Entity& entity ) { return entity.hasComponent<Origin>() ? &entity.getComponent<Origin>() : nullptr; }
const uf::description::Origin* uf::description::originOf( const uf::Entity& entity ) { return entity.hasComponent<Origin>() ? &entity.getComponent<Origin>() : nullptr; }

size_t uf::description::load( const uf::stl::vector<const Description*>& layers, const uf::property::Table& table, void* object ) {
	const auto& hashes = ::hashesOf( table );
	size_t read = 0;
	for ( const auto* layer : layers ) for ( const auto& value : valuesOf( layer->values ) ) {
		for ( size_t i = 0; i < hashes.size(); ++i ) {
			if ( hashes[i] != value.hash ) continue;
			read += ::applied( value, table.properties[i], object );
			break;
		}
	}
	return read;
}
size_t uf::description::load( uf::Entity& entity, const uf::property::Table& table, void* object ) {
	const auto* origin = originOf( entity );
	return origin ? load( origin->layers(), table, object ) : 0;
}
ext::json::Value uf::description::pendingOf( uf::Entity& entity ) {
	ext::json::Value out;
	const auto* origin = originOf( entity );
	if ( !origin ) return out;
	for ( const auto* layer : origin->layers() ) {
		if ( layer->pending.empty() ) continue;
		ext::json::Value said;
		uf::stl::reader r( layer->pending.data(), layer->pending.size() );
		uf::property::bytes::get( r, said );
		ext::json::overlay( out, said );
	}
	return out;
}
ext::json::Value uf::description::jsonOf( const uf::stl::vector<const Description*>& layers, const uf::stl::string& name ) {
	const auto* p = path( name );
	if ( !p || !p->binding->table->construct ) return ext::json::Value();
	::Instance object( *p->binding->table );
	bool any = false;
	for ( const auto* layer : layers ) {
		Value value;
		if ( find( layer->values, p->hash, value ) ) any = ::applied( value, *p->property, object.at ) || any;
	}
	return any ? uf::property::write( *p->property, object.at ) : ext::json::Value();
}
ext::json::Value uf::description::jsonOf( uf::Entity& entity, const uf::stl::string& name ) {
	const auto* origin = originOf( entity );
	return origin ? jsonOf( origin->layers(), name ) : ext::json::Value();
}
bool uf::description::sets( uf::Entity& entity, const uf::stl::string& name ) {
	const auto* origin = originOf( entity );
	const auto* p = path( name );
	if ( !origin || !p ) return false;
	Value value;
	for ( const auto* layer : origin->layers() ) if ( find( layer->values, p->hash, value ) ) return true;
	return false;
}

std::shared_ptr<const uf::description::Description> uf::description::fromKeys( const ext::json::Value& json, bool pending, Report* report ) {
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
	auto layer = fromKeys( json, true );
	auto& origin = entity.getComponent<Origin>();
	if ( !origin.description ) origin.description = layer.get();
	else origin.over.emplace_back( layer.get() );
	origin.own.emplace_back( std::move( layer ) );
}
bool uf::Object::load( std::shared_ptr<const Description> own, uf::description::Placement&& placement ) {
	if ( !own ) return false;
	const auto* d = own.get();
	this->getComponent<uf::description::Origin>().own.emplace_back( std::move( own ) );
	return this->load( *d, std::move( placement ) );
}
bool uf::Object::load( const Description& d ) {
	return this->load( d, uf::description::Placement{} );
}
bool uf::Object::load( const Description& d, uf::description::Placement&& placement ) {
	auto& self = *this;
	auto& origin = self.getComponent<uf::description::Origin>();
	origin.description = &d;
	for ( auto& layer : placement.over ) if ( layer ) { origin.over.emplace_back( layer.get() ); origin.own.emplace_back( std::move( layer ) ); }
	const auto layers = origin.layers();

	auto& metadata = self.getComponent<uf::ObjectBehavior::Metadata>();
	if ( !d.source.empty() ) {
		metadata.system.filename = d.source;
		metadata.system.root = uf::io::directory( d.source );
		metadata.system.hotReload.mtime = uf::io::mtime( d.source ) + 10;
	} else if ( !placement.root.empty() ) metadata.system.root = placement.root;
	self.wake();

	// its name (else its class's): the nearest over it that says one, then its chain
	const auto overs = origin.over; // (farthest first)
	const uf::stl::string* named = nullptr;
	for ( auto it = overs.rbegin(); it != overs.rend() && !named; ++it ) if ( !(*it)->name.empty() ) named = &(*it)->name;
	const auto& name = named ? *named : d.named();
	self.setName( name.empty() ? d.typed() : name );
	// its transform, farthest layer first (its chain from its prefabs in, then what is over it), under its parent or an anchor where a layer says
	if ( placement.transform ) {
		auto& transform = self.getComponent<pod::Transform<>>();
		for ( const auto* layer : layers ) {
			if ( ::compose( transform, *layer ) ) continue;
			if ( ( layer->transformSet & Description::REFERENCE ) && self.hasParent() ) transform.reference = &self.getParent().getComponent<pod::Transform<>>();
			if ( !layer->anchor.empty() && placement.anchor ) placement.anchor( transform, *layer );
		}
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

	::queueAssets( self, d );
	::makeChildren( self, d, overs );
	return true;
}

pod::Transform<> uf::description::placed( const uf::stl::vector<const Description*>& layers ) {
	pod::Transform<> transform;
	for ( const auto* layer : layers ) if ( layer ) ::compose( transform, *layer );
	return transform;
}

size_t uf::description::reload( uf::Object& self, const Description& now ) {
	auto* origin = originOf( self );
	if ( !origin ) return 0;
	const auto before = origin->layers();
	origin->description = &now;
	const auto after = origin->layers();
	// set what the layers now say differently (unsaid: default), and tell `changed`
	size_t set = 0;
	for ( const auto& bound : uf::property::of( self ) ) {
		const auto& table = *bound.binding->table;
		if ( !table.construct ) continue; // a script's, no description says it
		::Instance was( table ), is( table );
		load( before, table, was.at );
		load( after, table, is.at );
		for ( const auto& property : table.properties ) {
			if ( property.codec->equal( property.in( was.at ), property.in( is.at ) ) ) continue;
			uf::stl::vector<uint8_t> bytes;
			uf::stl::writer w( bytes );
			property.codec->pack( property.in( is.at ), w );
			uf::stl::reader r( bytes.data(), bytes.size() );
			if ( !property.codec->unpack( property.in( bound.object ), r ) ) continue;
			if ( bound.binding->changed ) bound.binding->changed( self, property );
			++set;
		}
	}
	// where it is, where it says
	auto& transform = self.getComponent<pod::Transform<>>();
	const auto chain = now.chain();
	for ( const auto* link : chain ) if ( link->transformSet & Description::POSITION ) { transform.position = link->transform.position; break; }
	for ( const auto* link : chain ) if ( link->transformSet & Description::ORIENTATION ) { transform.orientation = link->transform.orientation; break; }
	for ( const auto* link : chain ) if ( link->transformSet & Description::SCALE ) { transform.scale = link->transform.scale; break; }
	return set;
}

bool uf::description::reloadAsset( uf::Object& self, const uf::stl::string& uri ) {
	const auto* origin = originOf( self );
	if ( !origin || !origin->description ) return false;
	for ( const auto* link : origin->description->chain() ) for ( const auto& asset : link->assets ) {
		if ( asset.uri != uri ) continue;
		uf::asset::Payload payload = self.resolveToPayload( asset.uri );
		payload.object = self.resolvable<>();
		payload.async = asset.async;
		payload.asComponent = asset.component;
		if ( (uf::asset::Type) asset.type == uf::asset::Type::GRAPH ) {
			payload.asComponent = true;
			payload.layers = origin->shared();
			payload.root = self.getComponent<uf::ObjectBehavior::Metadata>().system.root;
			payload.parentUri = asset.uri;
			// (what it drew given back: its nodes are under its root, the entity's child, taken out with it)
			if ( self.hasComponent<pod::Graph>() ) {
				auto& graph = self.getComponent<pod::Graph>();
				if ( graph.rootEntity && graph.rootEntity != &self ) graph.rootEntity->queueDeletion();
				uf::graph::release( graph );
				graph = pod::Graph{};
			}
		}
		// (now, not queued: what reads it reads it as it is called; a load of it still queued is this one, not read into it again after)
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
	uf::Entity* owner = graph.rootEntity;
	while ( owner && !( owner->hasComponent<pod::Graph>() && &owner->getComponent<pod::Graph>() == &graph ) ) owner = owner->hasParent() ? &owner->getParent() : nullptr;
	const auto placer = owner ? idOf( *owner ) : uf::stl::string();
	if ( placer.empty() ) return "";
	// placed by a file: in the URI it says it by; else through what placed it
	if ( placer.find( '#' ) == uf::stl::string::npos ) return join( graph.settings.placedUri.empty() ? graph.name : graph.settings.placedUri, key );
	return placer + "/" + key;
}
uf::stl::string uf::description::idOf( uf::Entity& entity ) {
	// a graph's node: its graph's, then its node's (by its description's ID)
	if ( entity.hasParent() ) {
		pod::Graph* graph = nullptr;
		if ( auto* node = uf::graph::nodeOf( entity.as<uf::Object>(), &graph ); node && graph ) return idOf( *graph, (int32_t) ( node - graph->model->nodes.data() ) );
	}
	const auto* origin = originOf( entity );
	if ( !origin || !origin->description ) return "";
	const auto* d = origin->description;
	// a file whole: a scene's, or one its parent lists where its parent is placed (one of a template's a script or the game made is not)
	if ( !d->source.empty() ) {
		if ( !entity.hasParent() ) return d->source;
		return origin->fromFile && !idOf( entity.getParent() ).empty() ? d->source : "";
	}
	// one of its file's entities: through the entity of its file (where its maker says, that)
	if ( !d->id.valid() || !origin->fromFile ) return "";
	if ( !origin->scope.empty() ) return join( origin->scope, d->id.text() );
	for ( uf::Entity* at = entity.hasParent() ? &entity.getParent() : nullptr; at; at = at->hasParent() ? &at->getParent() : nullptr ) {
		const auto* file = originOf( *at );
		if ( !file || !file->description || !::among( *file, d ) ) continue;
		return join( idOf( *at ), d->id.text() );
	}
	return "";
}
