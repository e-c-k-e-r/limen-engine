#pragma once

// what an agent of a town decides: code that needs no model, and a registry a model can pick from instead
// memory, needs, actions; nothing here is the engine's, the world is the Context the caller fills in
#include <limen/config.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/vector.h>
#include <limen/utils/memory/unordered_map.h>
#include <limen/utils/serialize/serializer.h>

#include <functional>

namespace limen {
	namespace agent {
		struct LIMEN_API Record {
			double time = 0.0; // the town's time, in hours since it began
			limen::stl::string kind;
			limen::stl::string place, subject; // where, and of whom ("" for none)
			float importance = 0.5f; // 0 to 1
			limen::stl::string text;
		};
		struct LIMEN_API Recall { limen::stl::string place, subject, kind; };
		class LIMEN_API Memory {
		public:
			explicit Memory( size_t capacity = 48 ) : m_capacity( capacity ) {}
			// a record; the one least worth keeping (at `now`) is let go of when it is full
			void add( const Record& record, double now );
			// at most `count` records, best first: recent (halves each `halfLife` hours), important, relevant
			limen::stl::vector<Record> recall( const Recall& about, double now, size_t count, double halfLife = 12.0 ) const;
			size_t size() const { return m_records.size(); }
			const limen::stl::vector<Record>& records() const { return m_records; }
		private:
			static float worth( const Record& record, const Recall& about, double now, double halfLife );
			size_t m_capacity;
			limen::stl::vector<Record> m_records;
		};

		class LIMEN_API Needs {
		public:
			// a need grows by `rate` an hour (to 1)
			void define( const limen::stl::string& name, float rate, float value = 0.0f );
			void step( double hours );
			void setRate( const limen::stl::string& name, float rate );
			void satisfy( const limen::stl::string& name, float amount );
			float get( const limen::stl::string& name ) const;
			const limen::stl::vector<limen::stl::string>& names() const { return m_names; }
		private:
			limen::stl::vector<limen::stl::string> m_names;
			limen::stl::unordered_map<limen::stl::string, std::pair<float, float>> m_values; // the value and the rate
		};

		// weights about 1: company, tiring, shop, curiosity, routine. persona is words
		struct LIMEN_API Traits {
			float sociable = 1.0f, hardy = 1.0f, errands = 1.0f, curious = 1.0f, diligent = 1.0f;
			limen::stl::string persona;
			// weights from a number, so the same number is the same character
			static Traits fromSeed( uint32_t seed );
			// the ones that are far from 1, in words ("sociable, not very diligent"), for a model
			limen::stl::string describe() const;
		};

		struct LIMEN_API Other { limen::stl::string name, place; float affinity = 0.0f; };

		// What an action can see of the world, and do to it: the caller's
		struct LIMEN_API Context {
			double time = 0.0; // hours since the town began
			float hour = 12.0f; // of the day, 0 to 24
			limen::stl::string name, place, home;
			limen::stl::string routine;
			limen::stl::vector<limen::stl::string> places; // the places that it can go to
			limen::stl::vector<Other> nearby;
			Traits traits;
			Needs* needs = NULL;
			Memory* memory = NULL;
			std::function<bool( const limen::stl::string& place )> goTo; // false when there is no way
			std::function<void( const limen::stl::string& to, const limen::stl::string& words )> say;
			std::function<bool( const limen::stl::string& what )> settle;
			std::function<float()> random;
		};

		typedef limen::stl::unordered_map<limen::stl::string, limen::stl::string> Args;
		struct LIMEN_API Param {
			enum Type { PLACE, AGENT, TEXT } type = PLACE;
			limen::stl::string name, description;
		};
		struct LIMEN_API Action {
			limen::stl::string name, description;
			limen::stl::vector<Param> params;
			std::function<bool( const Context& )> possible;
			std::function<limen::stl::vector<limen::stl::string>( const Context&, const Param& )> values;
			std::function<limen::stl::string( const Context&, const Args& )> compose;
			std::function<float( const Context&, const Args& )> utility;
			std::function<bool( Context&, const Args& )> execute;
			std::function<void( Context&, const Args& )> arrive;
		};

		struct LIMEN_API Choice { const Action* action = NULL; Args args; float utility = 0.0f; };
		class LIMEN_API Registry {
		public:
			void add( const Action& action );
			const Action* find( const limen::stl::string& name ) const;
			const limen::stl::vector<Action>& actions() const { return m_actions; }
			// every possible action with each parameter value and its utility, most first
			limen::stl::vector<Choice> candidates( const Context& context ) const;
			// the code's pick: most utility with `noise` of it, nothing at or under `floor`
			Choice choose( const Context& context, float noise = 0.05f, float floor = 0.0f ) const;
			limen::Serializer tools( const Context& context ) const;
			bool invoke( const limen::stl::string& name, const limen::Serializer& arguments, Context& context, limen::stl::string& error, Args* used = NULL ) const;
			// what the code's pick would do
			bool run( const Choice& choice, Context& context ) const;
		private:
			limen::stl::vector<Action> m_actions;
		};

		// an agent's state: what it remembers, needs, and has decided
		struct LIMEN_API Decision { double time = 0.0; limen::stl::string source, action; Args args; float utility = 0.0f; };
		class LIMEN_API Brain {
		public:
			Memory memory;
			Needs needs;
			Traits traits;
			limen::stl::vector<Decision> log; // the last `logLimit`
			size_t logLimit = 64;
			Brain();
			void note( const Decision& decision );
			// what it is like (the rates that its needs grow at are of it)
			void setTraits( const Traits& traits );
			bool act( const Registry& registry, const Choice& choice, Context& context, const limen::stl::string& source = "code" );
			bool actAs( const Registry& registry, const limen::stl::string& name, const limen::Serializer& arguments, Context& context, limen::stl::string& error, const limen::stl::string& source = "model" );
			void arrive( const Registry& registry, Context& context );
			bool travelling() const { return !m_action.empty(); }
			// what a model is told: where it is, the hour, needs, who is near, what it recalls
			limen::stl::string summary( const Context& context, size_t recalled = 6 ) const;
		private:
			limen::stl::string m_action;
			Args m_args;
		};

		// what chooses when it isn't the code: a model, may not answer. `poll` false until the reply is in
		struct LIMEN_API Request { limen::stl::string agent, summary; limen::Serializer tools; };
		struct LIMEN_API Reply { bool ok = false; limen::stl::string action, error; limen::Serializer arguments; };
		class LIMEN_API Planner {
		public:
			virtual ~Planner() = default;
			virtual uint64_t submit( const Request& request ) = 0;
			virtual bool poll( uint64_t id, Reply& reply ) = 0;
			virtual void cancel( uint64_t id ) {}
		};
		class LIMEN_API QueuePlanner : public Planner {
		public:
			uint64_t submit( const Request& request ) override;
			bool poll( uint64_t id, Reply& reply ) override;
			void cancel( uint64_t id ) override;
			// the ones not answered
			const limen::stl::vector<std::pair<uint64_t, Request>>& pending() const { return m_pending; }
			bool reply( uint64_t id, const Reply& reply );
		private:
			uint64_t m_next = 1;
			limen::stl::vector<std::pair<uint64_t, Request>> m_pending;
			limen::stl::vector<std::pair<uint64_t, Reply>> m_replies;
		};
		// planner for model-picked agents, not owned, none means code picks
		LIMEN_API Planner* planner();
		LIMEN_API void setPlanner( Planner* planner );
		// the console's queue planner; null when the planner is another
		LIMEN_API QueuePlanner* queue( bool install = false );

		// The actions that a town's agent has: go_to(place), go_home, rest, visit_shop, chat(agent, words)
		LIMEN_API const Registry& standard();
	}
}
