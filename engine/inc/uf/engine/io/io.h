#pragma once

#include <uf/config.h>
#include <uf/engine/property/property.h>
#include <uf/engine/description/description.h>
#include <uf/utils/math/vector.h>
#include <uf/utils/memory/string.h>
#include <uf/utils/memory/vector.h>
#include <uf/utils/memory/unordered_map.h>
#include <uf/utils/memory/unordered_set.h>

#include <functional>
#include <mutex>

namespace uf { class Entity; namespace record { class Writer; class Reader; } }

// entity inputs, outputs and the links between entities, one model for Source connections and Dark links
// a link is a relation from its entity to a target, with data: a Source connection's relation is its output, OnTrigger, its target a name, group,
// trailing `*`, special or class, its data the input, parameter, delay and times; a Dark link's relation is its flavour, SwitchLink, its target an
// object id "#1234" in its own file, its data the relation's own, TPath's speed and pause
// firing an output broadcasts along the relation of that name: each link delivers its input, or the broadcast message when it names none as Dark's do
// sends queue per scene on the simulation clock, ordered by due time then send order; due ones go out the same tick, capped so a loop cannot hang
// a target streamed out gets its messages when it is rebuilt
namespace uf {
	namespace io {
		// a parameter's kind; an input declares the one it takes and what is sent is converted to it
		enum class Kind : uint8_t { NONE, BOOL, INT, FLOAT, STRING, VECTOR, ANY };
		Kind UF_API kindOf( const uf::stl::string& ); // by name, "float"; ANY when empty
		const char* UF_API nameOf( Kind );

		struct UF_API Parameter {
			Kind kind = Kind::NONE; // NONE: no parameter
			bool boolean = false;
			int32_t integer = 0;
			float number = 0.0f;
			pod::Vector3f vector = {};
			uf::stl::string text;

			Parameter() = default;
			Parameter( const uf::stl::string& s ) : kind( Kind::STRING ), text( s ) {}
			Parameter( const char* s ) : kind( Kind::STRING ), text( s ) {}
			static Parameter of( bool );
			static Parameter of( int32_t );
			static Parameter of( float );
			static Parameter of( const pod::Vector3f& );

			bool present() const { return kind != Kind::NONE && !( kind == Kind::STRING && text.empty() ); }
			// converted to the kind, a Source string parsed as a number or a number formatted; ANY and NONE: unchanged
			Parameter as( Kind ) const;
			uf::stl::string string() const;
			bool operator==( const Parameter& ) const;
		};

		// a relation to a target delivering an input, or the broadcast message when empty, with a parameter converted on delivery to the input's kind,
		// after a delay, so many times; -1 always
		struct UF_API Link {
			uf::stl::string relation;
			uf::stl::string target;
			uf::stl::string input;
			uf::stl::string parameter;
			float delay = 0.0f;
			int32_t times = -1;

			bool operator==( const Link& ) const;
		};
		// a link from JSON { relation, target, data: { input, parameter, delay, times, ... } }, or the older forms: Source's
		// { output, target, input, parameter, delay, times }, Dark's { flavor, target_id, speed, pause, ... }; false: not a link
		bool UF_API linkOf( const ext::json::Value&, Link& );
		ext::json::Value UF_API jsonOf( const Link& );
		// a list of either; invalid entries are skipped
		uf::stl::vector<Link> UF_API linksOf( const ext::json::Value& );
		ext::json::Value UF_API jsonOf( const uf::stl::vector<Link>& );

		struct UF_API Message {
			uf::stl::string input; // an input or a Dark message
			Parameter parameter;
			size_t activator = 0; // uid of what began the chain, 0 none
			size_t caller = 0; // uid of the sender
			uf::stl::string from; // the sender's persistent id
			uf::stl::string relation; // the relation it came along
			bool broadcast = false; // from a link naming no input
		};

		using Handler = std::function<void( uf::Entity&, const Message& )>;
		struct Input { uf::stl::string name; Kind kind = Kind::ANY; uf::stl::string description; Handler handler; };
		struct Output { uf::stl::string name; Kind kind = Kind::NONE; uf::stl::string description; };

		// an entity's name, links, inputs and outputs; behaviors and scripts each declare a name once, several may share it, called in declaration order
		struct UF_API Links {
			uf::stl::string name; // its label, Source's targetname; not unique
			uf::stl::vector<Link> links;
			uf::stl::vector<uf::stl::string> signals; // relations its signals go along, Dark's SwitchLink, ControlDevice; empty sends none
			uf::stl::vector<Link> from; // links to it from the map, their sources maybe absent; Dark's incoming, target is the source's id
			uf::stl::string kind; // its class, Source's classname, Dark's archetype: matched when no name does; empty: its name

			// not properties
			uf::stl::vector<int32_t> fired; // per link
			uf::stl::vector<Input> inputs;
			uf::stl::vector<Output> outputs;
			uint32_t scope = 0; // persistent id: the scope its key is in, see uf::io::scopeOf, a map URI, scene file or instance id; 0 none
			uf::description::Id key;
			size_t scene = 0; // 0: none yet
			bool changed = false; // links added or removed at runtime, recorded

			static const uf::property::Table& properties();
		};

		struct UF_API Pending {
			double time = 0.0; // when due
			uint64_t sequence = 0; // order among those due at once
			uint64_t serial = 0; // unique, so a record's is not queued twice
			uf::stl::string target; // as its link names it
			size_t to = 0; // an entity sent to directly, not along a link
			uf::stl::string toId; // a persistent id, for mail
			size_t source = 0; // the link's owner, for `!self` and CancelPending
			uf::stl::string sourceId; // its persistent id: "#key" targets resolve in its file
			Message message;
			double first = -1.0; // when it was first due with its target absent
			bool waited = false; // held until its target was ready, delivered either way
		};

		// a scene's names, ids and classes, the links naming each target, and the queue
		struct UF_API State {
			struct Incoming { size_t source; uint32_t link; };
			uf::stl::unordered_map<uf::stl::string, uf::stl::vector<size_t>> names, classes; // lowercased
			// ids: scope and key -> the first entity to claim it, later claimants ignored; searched sorted; removed ones get uid 0,
			// compacted once a quarter are
			struct Known {
				uint32_t scope = 0; uint8_t kind = 0; uint32_t value = 0; size_t uid = 0;
				bool operator<( const Known& o ) const { return scope != o.scope ? scope < o.scope : kind != o.kind ? kind < o.kind : value < o.value; }
			};
			uf::stl::vector<Known> known;
			bool sorted = true;
			size_t gone = 0;
			uf::stl::unordered_map<uf::stl::string, uf::stl::unordered_set<uf::stl::string>> away; // name -> ids of those taken out, for their mail
			uf::stl::unordered_map<uf::stl::string, uf::stl::vector<Incoming>> incoming; // lowercased target -> the links naming it
			uf::stl::unordered_set<size_t> members;
			uf::stl::vector<Pending> queue; // a heap: soonest first, then first sent
			uf::stl::unordered_map<uf::stl::string, uf::stl::vector<Pending>> mail; // by persistent id, for absent targets
			struct Held { double since = 0.0; uf::stl::vector<Pending> pending; };
			uf::stl::unordered_map<size_t, Held> held; // present but not ready: scripts not run yet
			uf::stl::unordered_set<size_t> waited; // not ready when patience ran out, like an asset that never came: never waited for again
			uf::stl::unordered_map<uf::stl::string, int32_t> quests; // quest bits by name, Dark's QBName
			uf::stl::vector<std::pair<size_t, std::function<void( uf::Entity& )>>> onStart; // atStart callbacks by owner
			bool started = false; // everything in it was built and loaded once
			double starting = -1.0; // since when something waits for its start
			size_t key = 0; // its scene's
			uint64_t sequence = 0, epoch = 0;
			const double* clock = nullptr; // null: the simulation's
			size_t cap = 1024; // most delivered per tick
			double patience = 10.0; // seconds a target name that matches nothing waits for a loading entity
			size_t mailbox = 16; // most kept per id
			uf::stl::vector<uf::stl::string> dropped; // the last few targets given up on
			mutable std::recursive_mutex mutex;

			double now() const;
		};

		// a scene's state, created on first request with `make`, freed with the scene
		State* UF_API stateOf( size_t scene, bool make = true );
		State* UF_API stateOf( uf::Entity& ); // the scene it is in, if any
		void UF_API forget( size_t scene );

		// joins its scene: reads name, links, id and class from its description, delivers its mail when ready; `scene` its key, 0 the scene it is in,
		// else the current one
		Links& UF_API attach( uf::Entity&, size_t scene = 0 );
		void UF_API detach( uf::Entity& );
		// out of the scene but alive, a region released it: its messages are held as mail
		void UF_API away( uf::Entity& );
		bool UF_API attached( const uf::Entity& );

		// its persistent id, "" none, and the entity with one
		uf::stl::string UF_API idOf( uf::Entity& );
		uf::Entity* UF_API byId( State&, const uf::stl::string& id, const uf::stl::string& file = "" );
		// the entities a target names, a name, trailing `*`, class, id or special, as sent by `source` with `message`
		uf::stl::vector<uf::Entity*> UF_API targets( State&, const uf::stl::string& target, uf::Entity* source = nullptr, const Message& message = {} );
		// by name and class, empty matches any, within a radius of a point; radius < 0 anywhere
		uf::stl::vector<uf::Entity*> UF_API find( State&, const uf::stl::string& name, const uf::stl::string& kind, const pod::Vector3f& at = {}, float radius = -1.0f );

		// its inputs and outputs
		void UF_API declare( uf::Entity&, const Input& );
		void UF_API declare( uf::Entity&, const Output& );
		const Input* UF_API inputOf( uf::Entity&, const uf::stl::string& name );
		// whether one of its classes declared the input, not the engine
		bool UF_API takes( uf::Entity&, const uf::stl::string& name );
		// inputs and outputs of every entity: Kill, FireUser1...; OnUser1...
		const uf::stl::vector<Input>& UF_API engineInputs();
		const uf::stl::vector<Output>& UF_API engineOutputs();

		// along its links of the output's relation; links with no parameter pass this one
		void UF_API fire( uf::Entity& source, const uf::stl::string& output, const Parameter& parameter = {}, size_t activator = 0 );
		// TurnOn or TurnOff along its io.signals relations, as a Dark object signals what it links to; none: nothing
		void UF_API signal( uf::Entity& source, bool on, size_t activator = 0 );
		// a message along its links of these relations, delivered by links naming no input, after a delay: Dark's DelayTime
		void UF_API broadcast( uf::Entity& source, const uf::stl::vector<uf::stl::string>& relations, const uf::stl::string& message, const Parameter& parameter = {}, size_t activator = 0, float delay = 0.0f );
		// queued as any input, after what is due
		void UF_API input( uf::Entity& target, const Message&, float delay = 0.0f );
		// delivers what is due, soonest first, and what waited for its target
		void UF_API tick( State& );
		// runs at its scene's start, once everything is built and loaded and scripts have run, waiting at most its patience; next tick if already
		// started; Source's OnSpawn, OnMapSpawn
		void UF_API atStart( uf::Entity&, std::function<void( uf::Entity& )> );
		// removes what it sent that is waiting, CancelPending
		size_t UF_API cancel( uf::Entity& source );

		// runtime link changes, AddOutput's included; removal by relation and target, "" any; returns how many
		void UF_API addLink( uf::Entity&, const Link& );
		size_t UF_API removeLinks( uf::Entity&, const uf::stl::string& relation, const uf::stl::string& target = "" );
		// its links of a relation, "" all, and the links naming it with their sources
		uf::stl::vector<const Link*> UF_API linksOf( uf::Entity&, const uf::stl::string& relation = "" );
		struct Linked { uf::Entity* source; const Link* link; uf::stl::string from; }; // null source: absent, `from` its id
		uf::stl::vector<Linked> UF_API incoming( uf::Entity&, const uf::stl::string& relation = "" );
		// AddOutput: "OnX target:input:parameter:delay:times" adds a link, "key value" sets a property; false: neither
		bool UF_API addOutput( uf::Entity&, const uf::stl::string& command, Link* added = nullptr );

		// used by `user`, the player or a Dark frob: OnPlayerUse, then input Use with the user as activator where a class takes it, else OnUse
		void UF_API use( uf::Entity&, size_t user );

		// its record section, see uf/engine/record/entity.h: link fire counts, pending sends, runtime links;
		// mail for an absent id is packed beside its record
		bool UF_API dirty( uf::Entity& );
		void UF_API pack( uf::Entity&, uf::record::Writer& );
		void UF_API unpack( uf::Entity&, uf::record::Reader& );
		bool UF_API packMail( State&, const uf::stl::string& id, uf::record::Writer& );
		void UF_API unpackMail( State&, const uf::stl::string& id, uf::record::Reader& );
		uint32_t UF_API section(); // its record section
		// a scene's quest bits, Dark's QBName: a named blackboard filters read without links; 0 unset
		// a stub: nothing sets them yet; stims will feed inputs through a system of their own
		int32_t UF_API quest( State&, const uf::stl::string& name );
		void UF_API quest( State&, const uf::stl::string& name, int32_t value );
		// a graph node's persistent id, as its entity's would be
		uf::stl::string UF_API idOf( uf::Object& root, int32_t index );
		// the scope of an id's key, a file or an instance id, as a number for the run, 0 none; scopeFound does not create one
		uint32_t UF_API scopeOf( const uf::stl::string& );
		uint32_t UF_API scopeFound( const uf::stl::string& );
		uf::stl::string UF_API scopeText( uint32_t );
	}
}

// links as JSON, through linkOf and jsonOf
template<> struct uf::property::CodecOf<uf::io::Link> {
	static Codec make() { Codec c = { Kind::OTHER, "link",
		[]( void* f, const ext::json::Value& j ) { return uf::io::linkOf( j, *(uf::io::Link*) f ); },
		[]( const void* f, ext::json::Value& j ) { j = uf::io::jsonOf( *(const uf::io::Link*) f ); },
		[]( const void* a, const void* b ) { return *(const uf::io::Link*) a == *(const uf::io::Link*) b; }, &assignWhole<uf::io::Link>,
		[]( const void* f, uf::stl::writer& w ) {
			const auto& link = *(const uf::io::Link*) f;
			bytes::put( w, link.relation ); bytes::put( w, link.target ); bytes::put( w, link.input ); bytes::put( w, link.parameter );
			bytes::put( w, link.delay ); bytes::put( w, link.times );
		},
		[]( void* f, uf::stl::reader& r ) {
			auto& link = *(uf::io::Link*) f;
			bytes::get( r, link.relation ); bytes::get( r, link.target ); bytes::get( r, link.input ); bytes::get( r, link.parameter );
			bytes::get( r, link.delay );
			return bytes::get( r, link.times );
		} };
		c.shape = []( const void* ) -> size_t { return shape::OBJECT; }; // the I/O section's rows are the same for every link
		return c; }
};
