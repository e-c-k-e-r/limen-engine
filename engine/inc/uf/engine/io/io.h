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

namespace pod { struct Graph; }

namespace uf { class Entity; namespace record { class Writer; class Reader; } }

// an entity's inputs and outputs, and the links between entities: one model for both. A link is a relation from its entity to a target, with data:
// a Source connection's relation is its output (OnTrigger), its target a name (a group, a trailing `*`, a special, a class) and its data what it delivers
// (input, parameter, delay, times); a Dark link's relation is its flavour (SwitchLink), its target an object's ID ("#1234", in its own file) and its data
// the relation's own (TPath: speed, pause). Firing an output is a broadcast along the relation of its name: each link delivers the input it names, or
// (none named: Dark's) the message broadcast. What is sent waits in its scene's queue, on the simulation's clock, in the order it is due and was sent; one
// due now is delivered in the same tick (up to a cap: a loop is not a hang). A target that is not there (streamed out) gets it when it is made again
namespace uf {
	namespace io {
		// what a parameter is (an input says which it takes: what is sent is made that)
		enum class Kind : uint8_t { NONE, BOOL, INT, FLOAT, STRING, VECTOR, ANY };
		Kind UF_API kindOf( const uf::stl::string& ); // its name ("float"), ANY when none
		const char* UF_API nameOf( Kind );

		struct UF_API Parameter {
			Kind kind = Kind::NONE; // (NONE: nothing said)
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
			// made the kind (a Source string read as its number, a number written out); ANY and NONE: as it is
			Parameter as( Kind ) const;
			uf::stl::string string() const;
			bool operator==( const Parameter& ) const;
		};

		// what goes from its entity along a relation: to a target, delivering an input (none: the message broadcast) with a parameter (as said: made the kind
		// its input takes when it is delivered), after a delay, so many times (-1: always)
		struct UF_API Link {
			uf::stl::string relation;
			uf::stl::string target;
			uf::stl::string input;
			uf::stl::string parameter;
			float delay = 0.0f;
			int32_t times = -1;

			bool operator==( const Link& ) const;
		};
		// a link said as JSON: { relation, target, data: { input, parameter, delay, times, ... } }, or as an older file says one (Source's connection
		// { output, target, input, parameter, delay, times }, Dark's { flavor, target_id, speed, pause, ... }); false: none
		bool UF_API linkOf( const ext::json::Value&, Link& );
		ext::json::Value UF_API jsonOf( const Link& );
		// a list of either; what is not one is left out
		uf::stl::vector<Link> UF_API linksOf( const ext::json::Value& );
		ext::json::Value UF_API jsonOf( const uf::stl::vector<Link>& );

		struct UF_API Message {
			uf::stl::string input; // what it is (an input, a Dark message)
			Parameter parameter;
			size_t activator = 0; // what began it (a uid; 0: nothing)
			size_t caller = 0; // what sent it
			uf::stl::string from; // what sent it, its persistent ID
			uf::stl::string relation; // what it came along
			bool broadcast = false; // (a link that names no input: a message)
		};

		using Handler = std::function<void( uf::Entity&, const Message& )>;
		struct Input { uf::stl::string name; Kind kind = Kind::ANY; uf::stl::string description; Handler handler; };
		struct Output { uf::stl::string name; Kind kind = Kind::NONE; uf::stl::string description; };

		// an entity's: what it is called, its links, and what it takes and gives (its behaviors' and its scripts', each said once: a name may be said by
		// several, each told in the order they said it)
		struct UF_API Links {
			uf::stl::string name; // its label (Source's targetname): many may have it
			uf::stl::vector<Link> links;
			uf::stl::vector<uf::stl::string> signals; // the relations its signals go along (Dark's SwitchLink, ControlDevice; none: it sends none)
			uf::stl::vector<Link> from; // links to it its map says, from what may not be here (Dark's incoming: the target is the source's ID)
			uf::stl::string kind; // its class (Source's classname, Dark's archetype): what a target names when no name is it (not said: its name)

			// (not properties)
			uf::stl::vector<int32_t> fired; // each link's
			uf::stl::vector<Input> inputs;
			uf::stl::vector<Output> outputs;
			uint32_t scope = 0; // its persistent ID: what its key is in (uf::io::scopeOf: a map's URI, a scene's file, an instance's ID; 0 none), and its key
			uf::description::Id key;
			size_t scene = 0; // the scene it is in (0: none yet)
			bool changed = false; // its links made or taken while it ran (kept in its record)

			static const uf::property::Table& properties();
		};

		struct UF_API Pending {
			double time = 0.0; // when it is due
			uint64_t sequence = 0; // its order among those due at once
			uint64_t serial = 0; // what it is (never two the same: a record's is not queued twice)
			uf::stl::string target; // as its link says it
			size_t to = 0; // an entity (sent to it, not along a link)
			uf::stl::string toId; // a persistent ID (its mail)
			size_t source = 0; // whose link it is (`!self`, CancelPending)
			uf::stl::string sourceId; // its persistent ID ("#key" targets are in its file)
			Message message;
			double first = -1.0; // when it was first due and its target was not there
			bool waited = false; // (held for its target to be ready, and given whether it is or not)
		};

		// a scene's: its names, IDs and classes, the links that name what, and what is waiting
		struct UF_API State {
			struct Incoming { size_t source; uint32_t link; };
			uf::stl::unordered_map<uf::stl::string, uf::stl::vector<size_t>> names, classes; // (by what they say, lowercased)
			// its IDs: what each is in (a scope) and its key -> what has it (the first to: what else says it is not), looked in sorted; one that goes is left
			// out (no uid) until a fourth of them have
			struct Known {
				uint32_t scope = 0; uint8_t kind = 0; uint32_t value = 0; size_t uid = 0;
				bool operator<( const Known& o ) const { return scope != o.scope ? scope < o.scope : kind != o.kind ? kind < o.kind : value < o.value; }
			};
			uf::stl::vector<Known> known;
			bool sorted = true;
			size_t gone = 0;
			uf::stl::unordered_map<uf::stl::string, uf::stl::unordered_set<uf::stl::string>> away; // name -> IDs of those taken out (their mail)
			uf::stl::unordered_map<uf::stl::string, uf::stl::vector<Incoming>> incoming; // target as said (lowercased) -> the links that say it
			uf::stl::unordered_set<size_t> members;
			uf::stl::vector<Pending> queue; // a heap: the soonest first, then the first sent
			uf::stl::unordered_map<uf::stl::string, uf::stl::vector<Pending>> mail; // by persistent ID: for what is not here
			struct Held { double since = 0.0; uf::stl::vector<Pending> pending; };
			uf::stl::unordered_map<size_t, Held> held; // what is here and not ready (its scripts not run yet)
			uf::stl::unordered_set<size_t> waited; // what was not ready when its patience ran out (an asset of it that never came): not waited for again
			uf::stl::unordered_map<uf::stl::string, int32_t> quests; // quest bits by name (Dark's QBName)
			uf::stl::vector<std::pair<size_t, std::function<void( uf::Entity& )>>> onStart; // what is done at its start, by whom (atStart)
			bool started = false; // everything in it was made and loaded once (its start)
			double starting = -1.0; // since when something has waited for its start
			size_t key = 0; // its scene's
			uint64_t sequence = 0, epoch = 0;
			const double* clock = nullptr; // (none: the simulation's)
			size_t cap = 1024; // the most delivered in a tick
			double patience = 10.0; // how long a name that is nothing waits (an entity still loading), seconds
			size_t mailbox = 16; // the most kept for an ID
			uf::stl::vector<uf::stl::string> dropped; // what was given up on (a target that never was), the last few
			mutable std::recursive_mutex mutex;

			double now() const;
		};

		// a scene's (made the first time it is asked for, with `make`), and taken away with it
		State* UF_API stateOf( size_t scene, bool make = true );
		State* UF_API stateOf( uf::Entity& ); // the one it is in, if it is in one
		void UF_API forget( size_t scene );

		// made one of its scene's: what its description says of it read (its name, links, ID, class), its mail given when it is ready. `scene`: its key
		// (0: the scene it is in, else the current one)
		Links& UF_API attach( uf::Entity&, size_t scene = 0 );
		void UF_API detach( uf::Entity& );
		// taken out of the scene but not gone (a region let go of it): what is sent to it is kept for it
		void UF_API away( uf::Entity& );
		bool UF_API attached( const uf::Entity& );

		// its persistent ID ("" none), and what has one
		uf::stl::string UF_API idOf( uf::Entity& );
		uf::Entity* UF_API byId( State&, const uf::stl::string& id, const uf::stl::string& file = "" );
		// what a target names (a name, a trailing `*`, a class, an ID, a special), as one sent by `source` with `message` would be given to
		uf::stl::vector<uf::Entity*> UF_API targets( State&, const uf::stl::string& target, uf::Entity* source = nullptr, const Message& message = {} );
		// by name and class (either may be empty: any), within a radius of a place (radius < 0: anywhere)
		uf::stl::vector<uf::Entity*> UF_API find( State&, const uf::stl::string& name, const uf::stl::string& kind, const pod::Vector3f& at = {}, float radius = -1.0f );

		// what it takes and gives
		void UF_API declare( uf::Entity&, const Input& );
		void UF_API declare( uf::Entity&, const Output& );
		const Input* UF_API inputOf( uf::Entity&, const uf::stl::string& name );
		// whether a class of it said it takes the input (not the engine's)
		bool UF_API takes( uf::Entity&, const uf::stl::string& name );
		// what every entity takes and gives (Kill, FireUser1...; OnUser1...)
		const uf::stl::vector<Input>& UF_API engineInputs();
		const uf::stl::vector<Output>& UF_API engineOutputs();

		// along its links of the relation of the output's name, with what it says (a link that says no parameter gives this one)
		void UF_API fire( uf::Entity& source, const uf::stl::string& output, const Parameter& parameter = {}, size_t activator = 0 );
		// along its signal relations (io.signals): TurnOn or TurnOff, as a Dark object tells what it is linked to (none said: nothing)
		void UF_API signal( uf::Entity& source, bool on, size_t activator = 0 );
		// along its links of these relations: a message (what a link that names no input delivers), after a delay (an object's own: Dark's DelayTime)
		void UF_API broadcast( uf::Entity& source, const uf::stl::vector<uf::stl::string>& relations, const uf::stl::string& message, const Parameter& parameter = {}, size_t activator = 0, float delay = 0.0f );
		// to it, as any input is (in turn, after what is due)
		void UF_API input( uf::Entity& target, const Message&, float delay = 0.0f );
		// what is due given (the soonest first), and what has waited for its target
		void UF_API tick( State& );
		// what is done at its scene's start: once everything in it is made and loaded (its scripts have run; its patience the most it waits), or at the next
		// tick when it has started (Source's OnSpawn, OnMapSpawn)
		void UF_API atStart( uf::Entity&, std::function<void( uf::Entity& )> );
		// what it has waiting that it sent, taken out (CancelPending)
		size_t UF_API cancel( uf::Entity& source );

		// a link made or taken while it runs (AddOutput's is a made one); taken: those of the relation (and target, "" any); how many
		void UF_API addLink( uf::Entity&, const Link& );
		size_t UF_API removeLinks( uf::Entity&, const uf::stl::string& relation, const uf::stl::string& target = "" );
		// those it has of a relation ("": all), and those that name it (its source, and the link)
		uf::stl::vector<const Link*> UF_API linksOf( uf::Entity&, const uf::stl::string& relation = "" );
		struct Linked { uf::Entity* source; const Link* link; uf::stl::string from; }; // (no source: it is not here, `from` its ID)
		uf::stl::vector<Linked> UF_API incoming( uf::Entity&, const uf::stl::string& relation = "" );
		// AddOutput's: "OnX target:input:parameter:delay:times" a link; "key value" a property set (false: neither)
		bool UF_API addOutput( uf::Entity&, const uf::stl::string& said, Link* made = nullptr );

		// a use of it by `user` (the player's, a Dark frob): OnPlayerUse, and its input Use (activator: the user) where a class of it takes it, else the
		// generic OnUse
		void UF_API use( uf::Entity&, size_t user );

		// what of it a record keeps (uf/engine/record/entity.h): how many times its links fired, what it sent that waits, the links it was given while it ran;
		// and what was sent to an ID that is not here (packed beside its record)
		bool UF_API dirty( uf::Entity& );
		void UF_API pack( uf::Entity&, uf::record::Writer& );
		void UF_API unpack( uf::Entity&, uf::record::Reader& );
		bool UF_API packMail( State&, const uf::stl::string& id, uf::record::Writer& );
		void UF_API unpackMail( State&, const uf::stl::string& id, uf::record::Reader& );
		uint32_t UF_API section(); // its record section's
		// a scene's quest bits (Dark's QBName: a blackboard by name, which filters read without links; 0 not set). A stub: nothing sets them yet, and
		// stims (contact, radius or flow, filtered into effects) are a system of their own that will feed inputs
		int32_t UF_API quest( State&, const uf::stl::string& name );
		void UF_API quest( State&, const uf::stl::string& name, int32_t value );
		// the persistent ID of a graph's node, as its entity's would be
		uf::stl::string UF_API idOf( const pod::Graph&, int32_t index ); // (its description's)
		// what an ID's key is in (a file, an instance's ID), as one number for the run (0: none); found (0: none was) without making one
		uint32_t UF_API scopeOf( const uf::stl::string& );
		uint32_t UF_API scopeFound( const uf::stl::string& );
		uf::stl::string UF_API scopeText( uint32_t );
	}
}

// a link said as JSON, as linkOf reads it and jsonOf writes it
template<> struct uf::property::CodecOf<uf::io::Link> {
	static Codec make() { return { Kind::OTHER, "link",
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
		} }; }
};
