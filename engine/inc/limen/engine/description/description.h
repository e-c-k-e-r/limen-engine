#pragma once

#include <limen/config.h>
#include <limen/engine/property/property.h>
#include <limen/engine/behavior/behavior.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/vector.h>

#include <functional>
#include <memory>

namespace limen { class Entity; }

// what an entity is: name, class, the prefabs it instances (not flattened), behaviors, property values as each table's codec packs them, transform,
// assets and children, and deltas on what it instances (an asset's nodes); built from JSON, bytes (a pack's NATIVE entry) or code to the same result
namespace limen {
	namespace description {
		// an entity's ID in its file: the source's own number (a hammerid, a Dark object id, a glTF extras id, one the editor gave), else one from
		// its place: n<index> a graph node, l<index> a Source lump entity, s<index> a static prop; r<n> a spawn's, given at runtime under its scene and
		// never in a file
		struct LIMEN_API Id {
			enum Kind : uint8_t { NONE, SOURCE, NODE, LUMP, STATIC, SPAWN };
			uint8_t kind = NONE;
			uint32_t value = 0;

			bool valid() const { return kind != NONE; }
			bool operator==( const Id& o ) const { return kind == o.kind && value == o.value; }
			bool operator!=( const Id& o ) const { return !( *this == o ); }
			bool operator<( const Id& o ) const { return kind != o.kind ? kind < o.kind : value < o.value; }
			uint64_t key() const { return ( (uint64_t) kind << 32 ) | value; } // kind and value as one map key
			limen::stl::string text() const; // as a file writes it, "" for none
			static Id of( const ext::json::Value& ); // a number or its text; none if neither
			static Id of( const limen::stl::string& );
			static Id of( const char* text ) { return of( limen::stl::string( text ) ); } // (a value can be made from text too)
		};

		// property values: each the hash of the property's dotted name, the codec's bytes and, for a vector given in part, a component mask;
		// sorted by table then property, so equal values are equal bytes. Each value starts at a multiple of 4:
		//	u32 hash, u32 size | mask << 24, its bytes, padded to 4
		struct LIMEN_API Values {
			limen::stl::vector<uint8_t> bytes;
			bool empty() const { return bytes.empty(); }
		};
		struct Asset {
			limen::stl::string uri; // resolved against its file's folder
			uint8_t type = 0; // limen::asset::Type
			bool bind = true, async = true, component = false;
			float delay = 0.0f;
		};
		struct Child {
			limen::stl::string file; // a file of its own
			float delay = -1.0f; // seconds after its parent, < 0 with it
		};

		struct LIMEN_API Description {
			enum TransformParts : uint8_t { POSITION = 1, ORIENTATION = 2, SCALE = 4, REFERENCE = 8, OFFSET = 16, REORIENT = 32 }; // REFERENCE: under its parent's
			// EDITS: a layer of the editor's node deltas, on a root; WHOLE: a node delta that stands for all of the node's deltas under it (the editor's)
			// TRANSIENT: a passing effect, never saved when spawned
			enum Flags : uint8_t { IGNORE_SET = 1, IGNORE = 2, STATIC_SET = 4, STATIC = 8, EDITS = 16, WHOLE = 32, TRANSIENT_SET = 64, TRANSIENT = 128 };

			limen::stl::string name, type; // type: the instantiator's
			limen::stl::string source; // its file; empty for code-built ones and deltas
			Id id, parent; // in its file; none for the file's root
			limen::stl::vector<const Description*> prefabs; // its imports in order, from the cache
			limen::stl::vector<const pod::Behavior*> behaviors; // its own
			Values values;
			pod::Transform<> transform;
			uint8_t transformSet = 0; // TransformParts
			limen::stl::string anchor; // name of the entity its transform is under; Placement::anchor finds it
			uint8_t flags = 0;
			limen::stl::vector<Asset> assets;
			limen::stl::vector<Child> children;
			limen::stl::vector<Description> deltas; // on what it instances (an asset's nodes, `graph.nodes`), sorted by id
			limen::stl::vector<Description> entities; // placed in its file (`entities`), sorted by id
			limen::stl::vector<uint8_t> pending; // unclaimed keys for its scripts to declare, as JSON packed by limen::property::bytes; empty if none
			uint32_t nextId = 0; // a file root's

			// itself and its imports, each once, nearest first: an import chain is read breadth first
			limen::stl::vector<const Description*> chain() const;
			// behaviors in binding order: its own, then its prefabs' along the chain, each once
			limen::stl::vector<const pod::Behavior*> bound() const;
			// whether it or an import has a script (a Lua asset, LuaBehavior); loads a graph of its own (a model asset)
			bool scripted() const;
			bool graphed() const;
			const Description* delta( const Id& ) const;
			// the first along its chain: name, class, whether it is left out
			const limen::stl::string& named() const;
			const limen::stl::string& typed() const;
			bool ignored() const;
			bool transient() const;
		};

		// a property's place in every description: its table's binding, the property, its hash, its table's rank and its index in the table
		struct LIMEN_API Path {
			uint32_t hash = 0;
			const limen::property::Binding* binding = nullptr;
			const limen::property::Property* property = nullptr;
			uint16_t rank = 0, index = 0;
			uint8_t components = 0; // a vector's; 0 otherwise
		};
		// every bound table's paths for a name hash, several where tables share a name (all with one codec); built once
		limen::stl::vector<const Path*> LIMEN_API paths( uint32_t hash );
		const Path* LIMEN_API path( const limen::stl::string& name ); // by its name or a former one; the first table's
		uint32_t LIMEN_API hashOf( const limen::stl::string& name );

		// one stored value: its bytes and which components it gives, 0 for all
		struct Value {
			uint32_t hash = 0;
			uint8_t mask = 0;
			const uint8_t* data = nullptr;
			uint32_t size = 0;
			limen::stl::reader reader() const { return limen::stl::reader( data, size ); }
		};
		limen::stl::vector<Value> LIMEN_API valuesOf( const Values& );
		bool LIMEN_API find( const Values&, uint32_t hash, Value& );
		// a value set from a property's field, whole or the masked components; replaces the property's existing value
		void LIMEN_API put( Values&, const Path&, const void* field, uint8_t mask = 0 );
		void LIMEN_API put( Values&, const Value& ); // copied from another description's
		bool LIMEN_API erase( Values&, uint32_t hash );
		// as JSON the way the property's codec writes it, components not given as null; null if not set
		ext::json::Value LIMEN_API json( const Values&, const limen::stl::string& name );
		// read into the property's field, only the given components of a masked one
		bool LIMEN_API apply( const Value&, const Path&, void* field );
		// set on the entity's property of that hash and its binding's `changed` called; "" or why not
		limen::stl::string LIMEN_API set( limen::Entity&, const Value& );
		// each file its values name (limen::property::filesIn), as written: a relative one resolves against its file's folder
		void LIMEN_API filesOf( const Values&, const limen::property::Found& );

		// what a build found: unclaimed keys, and problems
		struct Report {
			limen::stl::vector<limen::stl::string> unclaimed;
			limen::stl::vector<limen::stl::string> messages;
		};
		// a file's JSON, paths resolved from `source`'s folder or else `root`; imports read from the cache. Unclaimed keys are kept for its scripts
		// if it has any, or if `pending` asks (keys sent to an existing entity)
		Description LIMEN_API fromJson( const ext::json::Value&, const limen::stl::string& source = "", const limen::stl::string& root = "", Report* = nullptr, bool pending = false );
		// from toStream's bytes; what this build lacks (a property a table lost, a missing behavior) is skipped with a message
		bool LIMEN_API fromStream( Description&, limen::stl::reader&, Report* = nullptr );
		Description LIMEN_API fromStream( const limen::stl::vector<uint8_t>&, Report* = nullptr, const limen::stl::string& source = "" ); // source: what ./x resolves against
		// as a file writes it: system properties at the root, the rest under metadata
		ext::json::Value LIMEN_API toJson( const Description& );
		// whether a file's root key is the description's own (name, imports, assets, ...), not a system property
		bool LIMEN_API isField( const limen::stl::string& key );
		void LIMEN_API toStream( const Description&, limen::stl::writer& );
		limen::stl::vector<uint8_t> LIMEN_API toStream( const Description& );
		// a file's JSON as bytes, paths under its folder written as ./x so they read the same anywhere, as a pack entry
		limen::stl::vector<uint8_t> LIMEN_API streamOf( const ext::json::Value&, const limen::stl::string& source, Report* = nullptr );
		// one layer over another, as an entity loads the two: its values over theirs (a masked vector by component), each transform part (an
		// offset adds), name, flags and anchor where given; behaviors, prefabs, assets and children added; entities and deltas merged by ID
		void LIMEN_API overlay( Description& into, const Description& over );

		// a description built in code, the same as one read from a file
		class LIMEN_API Builder {
		public:
			Builder& name( const limen::stl::string& );
			Builder& type( const limen::stl::string& );
			Builder& id( const Id& );
			Builder& parent( const Id& );
			Builder& prefab( const limen::stl::string& uri ); // from the cache
			Builder& prefab( const Description* );
			Builder& behavior( const limen::stl::string& ); // a behavior, or a class name for its behaviors
			// a property's value of its own kind; another kind is not set and is reported
			template<typename T> Builder& set( const limen::stl::string& name, const T& value ) { return set( name, limen::property::codecOf<T>(), &value ); }
			Builder& set( const limen::stl::string& name, const char* value ) { return set( name, limen::stl::string( value ) ); }
			Builder& set( const limen::stl::string& name, const limen::property::Codec&, const void* value );
			// keys in a file's metadata form over what is set, e.g. a glTF node's extras; upgrades run, unclaimed keys are reported
			Builder& keys( const ext::json::Value& metadata, const limen::stl::string& source = "", const limen::stl::string& root = "" );
			Builder& position( const pod::Vector3f& );
			Builder& orientation( const pod::Quaternion<>& );
			Builder& scale( const pod::Vector3f& );
			Builder& referenced();
			Builder& asset( const limen::stl::string& uri, bool bind = true, float delay = 0.0f );
			Builder& child( const limen::stl::string& file, float delay = -1.0f );
			Builder& entity( Description&& );
			Builder& delta( Description&& );

			const Description& draft() const { return m_draft; }
			Description build() { return std::move( m_draft ); }
			const Report& report() const { return notes; }
		private:
			Description m_draft;
			Report notes;
		};

		// an entity's description stack: its description, layers over it (a node's delta, its graph's light), layers it owns; behaviors load from it
		struct LIMEN_API Origin {
			const Description* description = nullptr;
			limen::stl::vector<const Description*> over; // nearest last
			limen::stl::vector<std::shared_ptr<const Description>> own;
			bool fromFile = false; // made by a file that lists it, not by a script or the game
			limen::stl::string scope; // what its ID is in: an editor-added one's file
			uint32_t spawn = 0; // a spawn's runtime ID, its key r<n> under its scene's; 0 for one not spawned
			// farthest first: its description's chain, prefabs first, then the layers over it
			limen::stl::vector<const Description*> layers() const;
			// the same as shared pointers; the cache's are never freed
			limen::stl::vector<std::shared_ptr<const Description>> shared() const;
		};
		Origin* LIMEN_API originOf( limen::Entity& );
		const Origin* LIMEN_API originOf( const limen::Entity& );
		// a table's properties read from the layers into a struct, farthest first, a masked vector over what is under it; returns how many were set
		size_t LIMEN_API load( const limen::stl::vector<const Description*>& layers, const limen::property::Table&, void* object );
		size_t LIMEN_API load( limen::Entity&, const limen::property::Table&, void* object );
		template<limen::property::Described C> size_t load( limen::Entity& entity, C& object ) { return load( entity, C::properties(), &object ); }
		// the layers' unclaimed keys, nearest over farthest, which scripts' declared tables read; null if none
		ext::json::Value LIMEN_API pendingOf( limen::Entity& );
		// a property as its layers set it, as JSON; null if unset
		ext::json::Value LIMEN_API jsonOf( limen::Entity&, const limen::stl::string& name );
		ext::json::Value LIMEN_API jsonOf( const limen::stl::vector<const Description*>& layers, const limen::stl::string& name );
		// whether any of its layers sets a property
		bool LIMEN_API sets( limen::Entity&, const limen::stl::string& name );
		// a property as its layers set it, farthest first, over what `out` holds; false if none sets it or `out` is another type
		template<typename T> bool read( const limen::stl::vector<const Description*>& layers, const limen::stl::string& name, T& out ) {
			const auto* p = path( name );
			if ( !p || !p->property->codec->sameType( limen::property::codecOf<T>() ) ) return false;
			bool any = false;
			Value value;
			for ( const auto* layer : layers ) if ( layer && find( layer->values, p->hash, value ) ) any = apply( value, *p, &out ) || any;
			return any;
		}

		// how an entity is made: layers over its description (its instance's light layer, a node's deltas), and the folder its files resolve from when it
		// has none
		struct Placement {
			limen::stl::vector<std::shared_ptr<const Description>> over;
			limen::stl::string root;
			std::function<void( pod::Transform<>&, const Description& )> anchor; // puts it under a layer's `anchor`; unset ignores anchors
			bool start = true; // starts its file's entities and child files as they are made; false for one made out of the scene, started as it enters
		};
		// entities are made from descriptions by limen::Object::load
		// where its layers place it, farthest first as a load composes them (a given part replaces, an offset adds), with no parent or anchor
		pod::Transform<> LIMEN_API placed( const limen::stl::vector<const Description*>& layers );
		// a description from an entity's keys as JSON, `system` being its file's root keys; for code and tests
		std::shared_ptr<const Description> LIMEN_API fromKeys( const ext::json::Value&, bool pending = false, Report* = nullptr );
		// an entity described in code, e.g. by a test: a JSON of its keys over what it had; unclaimed keys kept for its scripts
		void LIMEN_API describe( limen::Entity&, const ext::json::Value& );
		// a JSON of an entity's keys read into a struct as a load would, older keys upgraded by their tables; for code and tests
		template<limen::property::Described C> size_t read( const ext::json::Value& json, C& object ) { Report report; const auto description = fromKeys( json, false, &report ); return load( { description.get() }, C::properties(), &object ); }
		// its description re-read: each property the layers now set differently is set, `changed` called, and its transform where given
		size_t LIMEN_API reload( limen::Object&, const Description& now );
		// one of its assets loaded again now as its description loads it (a graph's draws released, its nodes removed and rebuilt from the file as it is);
		// false if its description has no such asset
		bool LIMEN_API reloadAsset( limen::Object&, const limen::stl::string& uri );

		// an entity's persistent ID as text, "" for one a script or the game made and did not spawn: a scene or a whole placed file (a child file its
		// parent lists) is its file; a file's inline entity is file#id; a graph node is its instance root's ID then its node ID: scene.json#1234 when a
		// whole file places the graph, scene.json#7/1234 or scene.json#1234/n3 when an inline entity or another graph's node does; a spawn is its
		// scene's then r<n>. Each part is its own file's ID, the same whichever form it is read from: source, export or pack
		limen::stl::string LIMEN_API idOf( limen::Entity& );
		limen::stl::string LIMEN_API idOf( limen::Object& root, int32_t index ); // an instance node's, whether or not its entity exists
		// an entity a script or the game spawned at runtime, from a template or a description built in code, given a runtime ID under its scene before
		// it starts (scene.json#r7) so a save carries it and a load makes it again: the scene's next, or `id` (a load's), the count kept above it. None
		// for one made in its maker's making (what a script's first run makes, it makes again) or whose description is transient; returns it, 0 for none
		uint32_t LIMEN_API spawn( limen::Entity&, uint32_t id = 0 );
		// whether it or what it is under was spawned: its ID is the game's, kept by a save, never by a file
		bool LIMEN_API spawned( const limen::Entity& );
		// what a spawn is made from, as a save keeps it: its runtime ID, its parent's ID, and its template (`source`) or the description code built (its
		// bytes, whose ./ paths resolve against `source`)
		struct Spawn {
			uint32_t id = 0;
			limen::stl::string parent, source;
			limen::stl::vector<uint8_t> description;
		};
		// a spawn's; false for one not spawned, or under what has no ID
		bool LIMEN_API spawnOf( limen::Entity&, Spawn& );
		// made again under `parent` from what a save kept, with its ID, and started; null if what it was made from is gone
		limen::Object* LIMEN_API respawn( limen::Object& parent, const Spawn& );
		// a scene's runtime IDs: the highest given; a component of the scene
		struct Spawns { uint32_t highest = 0; };
		// an entity's making under way (a script's first run): what is spawned in it is that entity's, made again with it, so given no ID
		struct LIMEN_API Making {
			Making();
			~Making();
			Making( const Making& ) = delete;
			Making& operator=( const Making& ) = delete;
		};
		// an ID's scope (a file, or an instance's ID: scene.json#7) and key; and back
		std::pair<limen::stl::string, limen::stl::string> LIMEN_API split( const limen::stl::string& id );
		limen::stl::string LIMEN_API join( const limen::stl::string& scope, const limen::stl::string& key );

		// what the Dreamcast reads in place of a description's JSON: toStream's bytes after a hash of the JSON they came from, at
		// cache://<path under data/>.desc (outside data/: by scheme, user/tmp/...); used only while the hash still matches the JSON
		limen::stl::string LIMEN_API nativeOf( const limen::stl::string& filename );
		bool LIMEN_API convert( const limen::stl::string& filename );
		size_t LIMEN_API convertAll( const limen::stl::string& folder ); // every description JSON under it but graph exports and zz_ scratch
		bool LIMEN_API readNative( const limen::stl::string& filename, Description&, Report* = nullptr );

		// read once per file version: a prefab, a scene's file; null if not a description; on the Dreamcast from its bytes while they match its JSON
		const Description* LIMEN_API load( const limen::stl::string& filename, Report* = nullptr );
		void LIMEN_API clear();
		// re-read on next load; for a file just written, whose mtime may not have moved within the same second
		void LIMEN_API forget( const limen::stl::string& filename );
		// unclaimed keys the cache read, each with a file that has it (dev builds), cleared on each call
		limen::stl::vector<std::pair<limen::stl::string, limen::stl::string>> LIMEN_API unclaimed();
		// keys a description built elsewhere left unclaimed (an importer's builder), given as the cache's are, from `source`
		void LIMEN_API noteUnclaimed( const limen::stl::vector<limen::stl::string>& keys, const limen::stl::string& source );
	}
}
