#pragma once

#include <uf/config.h>
#include <uf/engine/property/property.h>
#include <uf/engine/behavior/behavior.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/memory/string.h>
#include <uf/utils/memory/vector.h>

#include <functional>
#include <memory>

namespace uf { class Entity; }

// what an entity is said to be: its name, its class, the prefabs it is an instance of (not flattened), its behaviors, the values of its properties
// (typed: each its property's bytes, by its table's codec), its transform, its assets and children, and deltas on what it is an instance of (an asset's
// nodes). Built from a file's JSON, from its bytes (a pack's NATIVE entry) or in code, the same either way; what an entity is made from (make)
namespace uf {
	namespace description {
		// an entity's ID in its file: the source's own (a number: a hammerid, a Dark object's, a glTF extras id, one the editor gave), or one made of
		// where it was where the source has none (n<index> a graph's node, l<index> a Source entity's lump, s<index> a static prop)
		struct UF_API Id {
			enum Kind : uint8_t { NONE, SOURCE, NODE, LUMP, STATIC };
			uint8_t kind = NONE;
			uint32_t value = 0;

			bool valid() const { return kind != NONE; }
			bool operator==( const Id& o ) const { return kind == o.kind && value == o.value; }
			bool operator!=( const Id& o ) const { return !( *this == o ); }
			bool operator<( const Id& o ) const { return kind != o.kind ? kind < o.kind : value < o.value; }
			uint64_t key() const { return ( (uint64_t) kind << 32 ) | value; } // (kind and value as one number: a map's key)
			uf::stl::string text() const; // as a file says it ("" none)
			static Id of( const ext::json::Value& ); // a number, or its text (none: not one)
			static Id of( const uf::stl::string& );
		};

		// what it says of its properties: each a value, its property's dotted name's hash, its codec's bytes and, for a vector said in part, which of
		// its components it says; sorted by table, then property (two that say the same are the same bytes). Each value starts at a multiple of 4:
		//	u32 hash, u32 size | mask << 24, its bytes, padded to 4
		struct UF_API Values {
			uf::stl::vector<uint8_t> bytes;
			bool empty() const { return bytes.empty(); }
		};
		struct Asset {
			uf::stl::string uri; // (resolved against its file's folder)
			uint8_t type = 0; // uf::asset::Type
			bool bind = true, async = true, component = false;
			float delay = 0.0f;
		};
		struct Child {
			Id id; // (inline: one of its file's entities)
			uf::stl::string file; // (a file of its own)
			float delay = -1.0f; // seconds after its parent (< 0: with it)
		};

		struct UF_API Description {
			enum TransformParts : uint8_t { POSITION = 1, ORIENTATION = 2, SCALE = 4, REFERENCE = 8, OFFSET = 16, REORIENT = 32 }; // REFERENCE: under its parent's
			enum Flags : uint8_t { IGNORE_SET = 1, IGNORE = 2, STATIC_SET = 4, STATIC = 8 };

			uf::stl::string name, type; // type: the instantiator's
			uf::stl::string source; // the file it is (none: made in code, or a delta)
			Id id, parent; // in its file (none: the file's root)
			uf::stl::vector<const Description*> prefabs; // what it imports, in order, from the cache (each its file's)
			uf::stl::vector<const pod::Behavior*> behaviors; // its own
			Values values;
			pod::Transform<> transform;
			uint8_t transformSet = 0; // TransformParts
			uf::stl::string anchor; // the entity its transform is under (by name; Placement::anchor finds it)
			uint8_t flags = 0;
			uf::stl::vector<Asset> assets;
			uf::stl::vector<Child> children;
			uf::stl::vector<Description> deltas; // on what it is an instance of (an asset's nodes: `graph.nodes`), each by its id, in order of it
			uf::stl::vector<Description> entities; // placed in its file (`entities`), each by its id, in order of it
			uf::stl::vector<uint8_t> pending; // what nothing claims, for its scripts to declare (JSON, as uf::property::bytes puts it; none where it has none)
			uint32_t nextId = 0; // a file root's

			// what it is and what it imports, each once, nearest first (as an import chain is read: breadth first)
			uf::stl::vector<const Description*> chain() const;
			// its behaviors' order as they are bound: its own, then its prefabs' (chain), each once
			uf::stl::vector<const pod::Behavior*> bound() const;
			// whether it, or what it imports, has a script (a Lua asset, LuaBehavior); loads a graph of its own (a model asset)
			bool scripted() const;
			bool graphed() const;
			const Description* delta( const Id& ) const;
			// what its chain says first: its name, its class, whether it is left out
			const uf::stl::string& named() const;
			const uf::stl::string& typed() const;
			bool ignored() const;
		};

		// a property's place in every description: its table's binding, the property, its hash; where its table sorts among them and it in its table
		struct UF_API Path {
			uint32_t hash = 0;
			const uf::property::Binding* binding = nullptr;
			const uf::property::Property* property = nullptr;
			uint16_t rank = 0, index = 0;
			uint8_t components = 0; // a vector's (0: what is not one)
		};
		// the paths of every bound table, by name's hash (several: a name more than one table has, all with one codec), built once
		uf::stl::vector<const Path*> UF_API paths( uint32_t hash );
		const Path* UF_API path( const uf::stl::string& name ); // (its own name or one it was; the first of its tables)
		uint32_t UF_API hashOf( const uf::stl::string& name );

		// a value it says: its bytes (a reader of them), and which components (0: all)
		struct Value {
			uint32_t hash = 0;
			uint8_t mask = 0;
			const uint8_t* data = nullptr;
			uint32_t size = 0;
			uf::stl::reader reader() const { return uf::stl::reader( data, size ); }
		};
		uf::stl::vector<Value> UF_API valuesOf( const Values& );
		bool UF_API find( const Values&, uint32_t hash, Value& );
		// a value said (made where it is not; another of its property's is replaced): from what the property's field holds, said whole or in part
		void UF_API put( Values&, const Path&, const void* field, uint8_t mask = 0 );
		void UF_API put( Values&, const Value& ); // (as another says it)
		bool UF_API erase( Values&, uint32_t hash );
		// as JSON, as its property's codec writes it (a vector's components not said: null); null where it says none
		ext::json::Value UF_API json( const Values&, const uf::stl::string& name );
		// read into its property's field: what is said of it, its components that are said
		bool UF_API apply( const Value&, const Path&, void* field );
		// set on an entity's property of its hash, its binding's `changed` told; "" or why not
		uf::stl::string UF_API set( uf::Entity&, const Value& );

		// what building one found: keys nothing claims, and what was wrong
		struct Report {
			uf::stl::vector<uf::stl::string> unclaimed;
			uf::stl::vector<uf::stl::string> messages;
		};
		// a file's JSON as an entity's file says it (`source`: its file, what its paths are from; else `root`); its imports are read from the cache. What
		// nothing claims is kept for its scripts where it has some (or `pending` says to: what is said to one made already)
		Description UF_API fromJson( const ext::json::Value&, const uf::stl::string& source = "", const uf::stl::string& root = "", Report* = nullptr, bool pending = false );
		// its bytes (toStream's); what this build does not know (a property a table lost, a behavior it lacks) is passed over, with a message
		bool UF_API fromStream( Description&, uf::stl::reader&, Report* = nullptr );
		Description UF_API fromStream( const uf::stl::vector<uint8_t>&, Report* = nullptr, const uf::stl::string& source = "" ); // (source: what ./x is from)
		// as a file says it: what it says, its system's at the file's root, the rest under its metadata
		ext::json::Value UF_API toJson( const Description& );
		void UF_API toStream( const Description&, uf::stl::writer& );
		uf::stl::vector<uint8_t> UF_API toStream( const Description& );
		// a file's JSON as its bytes (what is under its folder said from there: read the same from wherever they are, as a pack's entry)
		uf::stl::vector<uint8_t> UF_API streamOf( const ext::json::Value&, const uf::stl::string& source, Report* = nullptr );
		// what its chain says of what is under `prefix` (its graph's: `graph`), prefabs first, as JSON with the prefix taken off; its deltas as `nodes`
		ext::json::Value UF_API under( const Description&, const uf::stl::string& prefix );
		ext::json::Value UF_API under( const uf::stl::vector<const Description*>& layers, const uf::stl::string& prefix ); // (farthest first)
		// one layer put over another, one of them as an entity loads the two: its values over theirs (a vector said in part, its components), each part of
		// where it is (an offset adds), its name, flags and anchor where it says them; its behaviors, prefabs, assets and children added, its entities
		// and deltas each over the one of its ID
		void UF_API overlay( Description& into, const Description& over );

		// one built in code, as one read from a file would be
		class UF_API Builder {
		public:
			Builder& name( const uf::stl::string& );
			Builder& type( const uf::stl::string& );
			Builder& id( const Id& );
			Builder& parent( const Id& );
			Builder& prefab( const uf::stl::string& uri ); // (from the cache)
			Builder& prefab( const Description* );
			Builder& behavior( const uf::stl::string& ); // (a class's name: its behaviors)
			// a property's value, of its property's kind (one of another is not set: said in its report)
			template<typename T> Builder& set( const uf::stl::string& name, const T& value ) { return set( name, uf::property::codecOf<T>(), &value ); }
			Builder& set( const uf::stl::string& name, const char* value ) { return set( name, uf::stl::string( value ) ); }
			Builder& set( const uf::stl::string& name, const uf::property::Codec&, const void* value );
			// keys as a file's metadata says them, over what is set: a source format's own JSON (a glTF node's extras); upgrades run, what
			// nothing claims is reported
			Builder& keys( const ext::json::Value& metadata, const uf::stl::string& source = "", const uf::stl::string& root = "" );
			Builder& position( const pod::Vector3f& );
			Builder& orientation( const pod::Quaternion<>& );
			Builder& scale( const pod::Vector3f& );
			Builder& referenced();
			Builder& asset( const uf::stl::string& uri, bool bind = true, float delay = 0.0f );
			Builder& child( const uf::stl::string& file, float delay = -1.0f );
			Builder& entity( Description&& );
			Builder& delta( Description&& );

			const Description& description() const { return built; }
			Description build() { return std::move( built ); }
			const Report& report() const { return reported; }
		private:
			Description built;
			Report reported;
		};

		// an entity's description stack: its description, what was put over it (a node's delta, its graph's light), layers it owns; behaviors load from it
		struct UF_API Origin {
			const Description* description = nullptr;
			uf::stl::vector<const Description*> over; // nearest last
			uf::stl::vector<std::shared_ptr<const Description>> own;
			bool fromFile = false; // made by a file that lists it (not a script or the game)
			uf::stl::string scope; // what its ID is in (an editor-added one's file)
			// farthest first: its description's chain (prefabs first), then what is over it
			uf::stl::vector<const Description*> layers() const;
			// the same as shared pointers (the cache's never go)
			uf::stl::vector<std::shared_ptr<const Description>> shared() const;
		};
		Origin* UF_API originOf( uf::Entity& );
		const Origin* UF_API originOf( const uf::Entity& );
		// what its layers say of a table's properties, read into a struct of it, farthest first (a vector said in part over what is under it); how many
		size_t UF_API load( const uf::stl::vector<const Description*>& layers, const uf::property::Table&, void* object );
		size_t UF_API load( uf::Entity&, const uf::property::Table&, void* object );
		template<uf::property::Described C> size_t load( uf::Entity& entity, C& object ) { return load( entity, C::properties(), &object ); }
		// what its layers say that nothing claims (its scripts': their declared tables read it), nearest over farthest; null where none says any
		ext::json::Value UF_API pendingOf( uf::Entity& );
		// a property as its layers set it, as JSON (null: unset)
		ext::json::Value UF_API jsonOf( uf::Entity&, const uf::stl::string& name );
		ext::json::Value UF_API jsonOf( const uf::stl::vector<const Description*>& layers, const uf::stl::string& name );
		// whether any of its layers sets a property
		bool UF_API sets( uf::Entity&, const uf::stl::string& name );
		// a property as its layers set it, farthest first, over what `out` holds (false: none sets it, or `out` is not its type)
		template<typename T> bool read( const uf::stl::vector<const Description*>& layers, const uf::stl::string& name, T& out ) {
			const auto* p = path( name );
			if ( !p || p->property->codec->pack != uf::property::codecOf<T>().pack ) return false;
			bool any = false;
			Value value;
			for ( const auto* layer : layers ) if ( layer && find( layer->values, p->hash, value ) ) any = apply( value, *p, &out ) || any;
			return any;
		}

		// where an entity is made: what is put over its description (a node's delta, then what its graph made of it), whether its transform is set from
		// it (a graph's node's is its node's), the folder its files are from where it has none
		struct Placement {
			uf::stl::vector<std::shared_ptr<const Description>> over;
			bool transform = true;
			uf::stl::string root;
			std::function<void( pod::Transform<>&, const Description& )> anchor; // a layer's `anchor`: puts it under what it names (none: ignored)
			bool start = true; // its file's entities and child files started as they are made (false: one made out of the scene, started as it enters it)
		};
		// (an entity made as a description says: uf::Object::load)
		// where its layers put it, farthest first as an entity loads them (a part said replaces, an offset adds), under nothing (no parent, no anchor)
		pod::Transform<> UF_API placed( const uf::stl::vector<const Description*>& layers );
		// a description from an entity's keys as JSON (`system`: its file's root keys); for code and tests
		std::shared_ptr<const Description> UF_API fromKeys( const ext::json::Value&, bool pending = false, Report* = nullptr );
		// an entity described in code (a test's): what a JSON says of its keys as what it is made from, over what it had; what nothing claims kept for its scripts
		void UF_API describe( uf::Entity&, const ext::json::Value& );
		// what a JSON says of an entity's keys, read into a struct as one made from it reads it (its older keys made as its tables read them): code's, a test's
		template<uf::property::Described C> size_t read( const ext::json::Value& json, C& object ) { Report report; const auto described = fromKeys( json, false, &report ); return load( { described.get() }, C::properties(), &object ); }
		// its description made again (its file read again): each property that its layers say otherwise now set (what makes again what it was made into
		// told), its transform where it says one
		size_t UF_API reload( uf::Object&, const Description& now );
		// one of its assets read again now, as its description loads it (a graph's: what it drew given back, its nodes taken out, made again from what its file
		// is now); false when its description has no such asset
		bool UF_API reloadAsset( uf::Object&, const uf::stl::string& uri );

		// an entity's persistent ID, as text ("" none: one a script or the game made): a scene's, or a file placed whole (a child file its parent lists),
		// its file; one of its file's entities, file#id; a graph's node, its graph's placement and then its node's ID (world.bsp#1234, placed by what a
		// file says: the URI it says; through what placed it when that is one of a file's entities or another graph's node: scene.json#7/1234,
		// world.bsp#1234/n3). Each part's ID is its own file's: the same whichever form it is read from (its source, its export, a pack)
		uf::stl::string UF_API idOf( uf::Entity& );
		uf::stl::string UF_API idOf( uf::Object& root, int32_t index ); // (an instance's node's, whether its entity is here or not)
		// what an ID's key is in (a file, or an instance's ID: scene.json#7) and its key; and the two again as one
		std::pair<uf::stl::string, uf::stl::string> UF_API split( const uf::stl::string& id );
		uf::stl::string UF_API join( const uf::stl::string& scope, const uf::stl::string& key );

		// what the Dreamcast reads of a description file in place of its JSON: its bytes (toStream's) after a hash of the JSON they were made of,
		// cache://<its place under data/>.desc (one not under data/: its scheme's, user/tmp/...); read only while that hash is still its JSON's
		uf::stl::string UF_API nativeOf( const uf::stl::string& filename );
		bool UF_API convert( const uf::stl::string& filename );
		size_t UF_API convertAll( const uf::stl::string& folder ); // (each description file under it: its JSON, but graphs' exports and zz_ scratch)
		bool UF_API readNative( const uf::stl::string& filename, Description&, Report* = nullptr );

		// read once from its file (again once its file changes): a prefab, a scene's file; null when it is not one; on the Dreamcast, from its bytes
		// where they are made of what its JSON is now
		const Description* UF_API load( const uf::stl::string& filename, Report* = nullptr );
		void UF_API clear();
		// one read again the next time it is asked for (its file was written: what is read within the second it was written would be the older)
		void UF_API forget( const uf::stl::string& filename );
		// what was read by the cache that nothing claims, as each key and how many said it (dev builds), taken since the last ask
		uf::stl::vector<std::pair<uf::stl::string, uf::stl::string>> UF_API unclaimed();
	}
}
