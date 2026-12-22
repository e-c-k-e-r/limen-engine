#include <limen/engine/agent/agent.h>

#include <algorithm>
#include <cmath>

// ---- memory
float limen::agent::Memory::worth( const Record& record, const Recall& about, double now, double halfLife ) {
	const double age = std::max( now - record.time, 0.0 );
	float worth = 0.5f * record.importance + 0.5f * (float) std::pow( 0.5, age / std::max( halfLife, 0.001 ) );
	if ( !about.place.empty() && about.place == record.place ) worth += 0.3f;
	if ( !about.subject.empty() && about.subject == record.subject ) worth += 0.4f;
	if ( !about.kind.empty() && about.kind == record.kind ) worth += 0.2f;
	return worth;
}
void limen::agent::Memory::add( const Record& record, double now ) {
	if ( m_capacity == 0 ) return;
	if ( m_records.size() >= m_capacity ) {
		size_t least = 0; float lowest = 1.0e9f;
		for ( size_t i = 0; i < m_records.size(); ++i ) { const float w = worth( m_records[i], Recall{}, now, 12.0 ); if ( w < lowest ) { lowest = w; least = i; } }
		m_records.erase( m_records.begin() + least );
	}
	m_records.emplace_back( record );
}
limen::stl::vector<limen::agent::Record> limen::agent::Memory::recall( const Recall& about, double now, size_t count, double halfLife ) const {
	limen::stl::vector<std::pair<float, size_t>> scored;
	for ( size_t i = 0; i < m_records.size(); ++i ) scored.emplace_back( worth( m_records[i], about, now, halfLife ), i );
	std::stable_sort( scored.begin(), scored.end(), []( const auto& a, const auto& b ) { return a.first > b.first; } );
	limen::stl::vector<Record> out;
	for ( size_t i = 0; i < scored.size() && i < count; ++i ) out.emplace_back( m_records[scored[i].second] );
	return out;
}

// ---- needs
void limen::agent::Needs::define( const limen::stl::string& name, float rate, float value ) {
	if ( !m_values.count( name ) ) m_names.emplace_back( name );
	m_values[name] = { value, rate };
}
void limen::agent::Needs::step( double hours ) {
	for ( auto& pair : m_values ) pair.second.first = std::clamp( pair.second.first + pair.second.second * (float) hours, 0.0f, 1.0f );
}
void limen::agent::Needs::setRate( const limen::stl::string& name, float rate ) {
	auto it = m_values.find( name );
	if ( it != m_values.end() ) it->second.second = rate;
}
void limen::agent::Needs::satisfy( const limen::stl::string& name, float amount ) {
	auto it = m_values.find( name );
	if ( it != m_values.end() ) it->second.first = std::clamp( it->second.first - amount, 0.0f, 1.0f );
}
float limen::agent::Needs::get( const limen::stl::string& name ) const {
	auto it = m_values.find( name );
	return it == m_values.end() ? 0.0f : it->second.first;
}

// ---- registry
void limen::agent::Registry::add( const Action& action ) { m_actions.emplace_back( action ); }
const limen::agent::Action* limen::agent::Registry::find( const limen::stl::string& name ) const {
	for ( const auto& action : m_actions ) if ( action.name == name ) return &action;
	return NULL;
}
namespace {
	// the values that each parameter of an action can have now (a TEXT has none: it is filled in)
	bool valuesOf( const limen::agent::Action& action, const limen::agent::Context& context, limen::stl::vector<limen::stl::vector<limen::stl::string>>& values ) {
		values.clear();
		for ( const auto& param : action.params ) {
			if ( param.type == limen::agent::Param::TEXT ) { values.emplace_back(); continue; }
			values.emplace_back( action.values ? action.values( context, param ) : limen::stl::vector<limen::stl::string>{} );
			if ( values.back().empty() ) return false;
		}
		return true;
	}
}
limen::stl::vector<limen::agent::Choice> limen::agent::Registry::candidates( const Context& context ) const {
	limen::stl::vector<Choice> out;
	for ( const auto& action : m_actions ) {
		if ( action.possible && !action.possible( context ) ) continue;
		limen::stl::vector<limen::stl::vector<limen::stl::string>> values;
		if ( !valuesOf( action, context, values ) ) continue;
		limen::stl::vector<size_t> at( action.params.size(), 0 );
		for ( ;; ) {
			Choice choice; choice.action = &action;
			for ( size_t i = 0; i < action.params.size(); ++i ) if ( action.params[i].type != Param::TEXT ) choice.args[action.params[i].name] = values[i][at[i]];
			for ( size_t i = 0; i < action.params.size(); ++i ) if ( action.params[i].type == Param::TEXT && action.compose ) choice.args[action.params[i].name] = action.compose( context, choice.args );
			choice.utility = action.utility ? action.utility( context, choice.args ) : 0.0f;
			out.emplace_back( choice );
			size_t i = 0;
			for ( ; i < at.size(); ++i ) { if ( action.params[i].type == Param::TEXT ) continue; if ( ++at[i] < values[i].size() ) break; at[i] = 0; }
			if ( i >= at.size() ) break;
		}
	}
	std::stable_sort( out.begin(), out.end(), []( const Choice& a, const Choice& b ) { return a.utility > b.utility; } );
	return out;
}
limen::agent::Choice limen::agent::Registry::choose( const Context& context, float noise, float floor ) const {
	Choice best; float bestScore = floor;
	for ( const auto& choice : candidates( context ) ) {
		const float score = choice.utility * ( 1.0f + ( context.random && noise > 0.0f ? noise * ( 2.0f * context.random() - 1.0f ) : 0.0f ) );
		if ( score > bestScore ) { bestScore = score; best = choice; }
	}
	return best;
}
limen::Serializer limen::agent::Registry::tools( const Context& context ) const {
	limen::Serializer out;
	size_t index = 0;
	for ( const auto& action : m_actions ) {
		if ( action.possible && !action.possible( context ) ) continue;
		limen::stl::vector<limen::stl::vector<limen::stl::string>> values;
		if ( !valuesOf( action, context, values ) ) continue;
		auto& tool = out[index++];
		tool["name"] = action.name;
		tool["description"] = action.description;
		tool["input_schema"]["type"] = "object";
		tool["input_schema"]["properties"] = limen::Serializer( limen::stl::string( "{}" ) );
		size_t required = 0;
		for ( size_t i = 0; i < action.params.size(); ++i ) {
			auto& property = tool["input_schema"]["properties"][action.params[i].name];
			property["type"] = "string";
			property["description"] = action.params[i].description;
			if ( action.params[i].type != Param::TEXT ) for ( size_t v = 0; v < values[i].size(); ++v ) property["enum"][v] = values[i][v];
			tool["input_schema"]["required"][required++] = action.params[i].name;
		}
		if ( required == 0 ) tool["input_schema"]["required"] = limen::Serializer( limen::stl::string( "[]" ) );
	}
	if ( index == 0 ) out = limen::Serializer( limen::stl::string( "[]" ) );
	return out;
}
bool limen::agent::Registry::invoke( const limen::stl::string& name, const limen::Serializer& arguments, Context& context, limen::stl::string& error, Args* used ) const {
	const Action* action = find( name );
	if ( !action ) { error = "no such action: " + name; return false; }
	if ( action->possible && !action->possible( context ) ) { error = name + " cannot be done now"; return false; }
	limen::stl::vector<limen::stl::vector<limen::stl::string>> values;
	if ( !valuesOf( *action, context, values ) ) { error = name + " has nothing to be done to now"; return false; }
	Args args;
	limen::Serializer given = arguments;
	for ( size_t i = 0; i < action->params.size(); ++i ) {
		const auto& param = action->params[i];
		if ( !given[param.name].is<limen::stl::string>() ) { error = "missing " + param.name; return false; }
		limen::stl::string value = given[param.name].as<limen::stl::string>();
		if ( param.type == Param::TEXT ) { if ( value.size() > 200 ) value.resize( 200 ); if ( value.empty() ) { error = "empty " + param.name; return false; } }
		else if ( std::find( values[i].begin(), values[i].end(), value ) == values[i].end() ) { error = param.name + " is not one that there is now: " + value; return false; }
		args[param.name] = value;
	}
	if ( used ) *used = args;
	if ( action->execute && !action->execute( context, args ) ) { error = name + " could not be done"; return false; }
	return true;
}
bool limen::agent::Registry::run( const Choice& choice, Context& context ) const {
	return choice.action && ( !choice.action->execute || choice.action->execute( context, choice.args ) );
}

// ---- brain
limen::agent::Brain::Brain() {
	needs.define( "energy", 0.06f ); needs.define( "social", 0.08f ); needs.define( "errand", 0.05f );
}
limen::agent::Traits limen::agent::Traits::fromSeed( uint32_t seed ) {
	auto next = [&seed]() { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return (float) ( seed & 0xFFFFu ) / 65535.0f; };
	if ( !seed ) seed = 2463534242u;
	Traits t;
	auto weight = [&]() { return std::pow( 2.0f, 2.0f * next() - 1.0f ); };
	t.sociable = weight(); t.hardy = weight(); t.errands = weight(); t.curious = weight(); t.diligent = weight();
	return t;
}
limen::stl::string limen::agent::Traits::describe() const {
	limen::stl::string out;
	auto add = [&]( float weight, const char* high, const char* low ) {
		const char* word = weight >= 1.3f ? high : weight <= 0.77f ? low : NULL;
		if ( word ) out += ( out.empty() ? "" : ", " ) + limen::stl::string( word );
	};
	add( sociable, "sociable", "reserved" ); add( hardy, "hardy", "easily tired" ); add( errands, "busy", "unhurried" );
	add( curious, "curious", "set in its ways" ); add( diligent, "punctual", "easily distracted" );
	if ( !persona.empty() ) {
		auto text = persona;
		while ( !text.empty() && ( text.back() == '.' || text.back() == ' ' ) ) text.pop_back();
		out += ( out.empty() ? "" : ". " ) + text;
	}
	return out;
}
void limen::agent::Brain::setTraits( const Traits& t ) {
	traits = t;
	needs.setRate( "energy", 0.06f / std::max( t.hardy, 0.1f ) ); needs.setRate( "social", 0.08f * t.sociable ); needs.setRate( "errand", 0.05f * t.errands );
}
void limen::agent::Brain::note( const Decision& decision ) {
	log.emplace_back( decision );
	if ( log.size() > logLimit ) log.erase( log.begin(), log.begin() + ( log.size() - logLimit ) );
}
bool limen::agent::Brain::act( const Registry& registry, const Choice& choice, Context& context, const limen::stl::string& source ) {
	if ( !choice.action || !registry.run( choice, context ) ) return false;
	note( Decision{ context.time, source, choice.action->name, choice.args, choice.utility } );
	if ( choice.action->arrive ) { m_action = choice.action->name; m_args = choice.args; } else m_action.clear();
	return true;
}
bool limen::agent::Brain::actAs( const Registry& registry, const limen::stl::string& name, const limen::Serializer& arguments, Context& context, limen::stl::string& error, const limen::stl::string& source ) {
	Args used;
	if ( !registry.invoke( name, arguments, context, error, &used ) ) return false;
	note( Decision{ context.time, source, name, used, 0.0f } );
	const Action* action = registry.find( name );
	if ( action && action->arrive ) { m_action = name; m_args = used; } else m_action.clear();
	return true;
}
void limen::agent::Brain::arrive( const Registry& registry, Context& context ) {
	if ( m_action.empty() ) return;
	const auto where = m_args.find( "place" );
	if ( where != m_args.end() && where->second != context.place ) return;
	const Action* action = registry.find( m_action );
	const Args args = m_args;
	m_action.clear();
	if ( action && action->arrive ) action->arrive( context, args );
}
limen::stl::string limen::agent::Brain::summary( const Context& context, size_t recalled ) const {
	limen::stl::string out = FMT_FORMAT( "{} is at {} at {:02d}:{:02d}.", context.name, context.place.empty() ? limen::stl::string( "no place" ) : context.place, (int) context.hour, (int) ( ( context.hour - std::floor( context.hour ) ) * 60.0f ) );
	const auto character = traits.describe();
	if ( !character.empty() ) out += " It is " + character + ".";
	out += " Needs (0 met, 1 urgent):";
	for ( const auto& name : needs.names() ) out += FMT_FORMAT( " {} {:.1f}", name, needs.get( name ) );
	out += ".";
	if ( !context.routine.empty() ) out += " Its routine has it at " + context.routine + " now.";
	if ( !context.nearby.empty() ) {
		out += " Near: ";
		for ( size_t i = 0; i < context.nearby.size(); ++i ) out += FMT_FORMAT( "{}{} (knows them {:.1f})", i ? ", " : "", context.nearby[i].name, context.nearby[i].affinity );
		out += ".";
	}
	for ( const auto& record : memory.recall( Recall{ context.place, "", "" }, context.time, recalled ) ) {
		out += FMT_FORMAT( "\n{:.1f} h ago: {}", std::max( context.time - record.time, 0.0 ), record.kind );
		if ( !record.subject.empty() ) out += " " + record.subject;
		if ( !record.place.empty() ) out += ( record.kind == "went" ? " to " : " at " ) + record.place;
		if ( !record.text.empty() ) out += ": " + record.text;
	}
	return out;
}

// ---- the actions of a town's agent
namespace {
	using namespace limen::agent;

	bool isShop( const limen::stl::string& place ) { return place.rfind( "Shop", 0 ) == 0; }
	float need( const Context& context, const char* name ) { return context.needs ? context.needs->get( name ) : 0.0f; }
	limen::stl::vector<limen::stl::string> placesWhere( const Context& context, const std::function<bool( const limen::stl::string& )>& ok ) {
		limen::stl::vector<limen::stl::string> out;
		for ( const auto& place : context.places ) if ( place != context.place && ok( place ) ) out.emplace_back( place );
		return out;
	}
	void remember( Context& context, const char* kind, const limen::stl::string& place, const limen::stl::string& subject, float importance, const limen::stl::string& text = "" ) {
		if ( context.memory ) context.memory->add( Record{ context.time, kind, place, subject, importance, text }, context.time );
	}
	// it spoke to them last and they haven't answered yet: its turn is over for a while
	bool awaiting( const Context& context, const limen::stl::string& name ) {
		if ( !context.memory ) return false;
		const Record* last = NULL;
		for ( const auto& record : context.memory->records() ) if ( record.subject == name && ( record.kind == "said" || record.kind == "heard" ) && ( !last || record.time >= last->time ) ) last = &record;
		return last && last->kind == "said" && context.time - last->time < 0.5;
	}
	bool visited( const Context& context, const limen::stl::string& place, double within ) {
		if ( !context.memory ) return false;
		for ( const auto& record : context.memory->records() ) if ( record.kind == "went" && record.place == place && context.time - record.time < within ) return true;
		return false;
	}
	const Other* other( const Context& context, const limen::stl::string& name ) {
		for ( const auto& o : context.nearby ) if ( o.name == name ) return &o;
		return NULL;
	}
	bool night( float hour ) { return hour >= 21.0f || hour < 6.0f; }

	Registry make() {
		Registry registry;
		{
			Action a; a.name = "go_to"; a.description = "Walk to a place of the town.";
			a.params = { { Param::PLACE, "place", "where to go" } };
			a.possible = []( const Context& c ) { return !c.places.empty(); };
			a.values = []( const Context& c, const Param& ) { return placesWhere( c, []( const auto& ) { return true; } ); };
			a.utility = []( const Context& c, const Args& args ) { const auto& place = args.at( "place" ); return place == c.routine ? std::min( 0.6f * c.traits.diligent, 0.95f ) : ( visited( c, place, 12.0 ) ? 0.04f : 0.09f ) * c.traits.curious; };
			a.execute = []( Context& c, const Args& args ) { return c.goTo && c.goTo( args.at( "place" ) ); };
			a.arrive = []( Context& c, const Args& args ) { remember( c, "went", args.at( "place" ), "", 0.2f ); };
			registry.add( a );
		}
		{
			Action a; a.name = "go_home"; a.description = "Walk home.";
			a.possible = []( const Context& c ) { return !c.home.empty() && c.place != c.home; };
			a.utility = []( const Context& c, const Args& ) { return std::min( need( c, "energy" ) * 0.9f + ( night( c.hour ) ? 0.5f : 0.0f ), 1.0f ); };
			a.execute = []( Context& c, const Args& ) { return c.goTo && c.goTo( c.home ); };
			a.params = {}; 
			a.arrive = []( Context& c, const Args& ) { remember( c, "went", c.home, "", 0.2f, "home" ); };
			registry.add( a );
		}
		{
			Action a; a.name = "rest"; a.description = "Rest where it is (at home, it sleeps).";
			a.possible = []( const Context& ) { return true; };
			a.utility = []( const Context& c, const Args& ) { if ( need( c, "energy" ) <= 0.2f ) return 0.0f; /* (not tired: it does not, but can) */ return need( c, "energy" ) * ( c.place == c.home ? 1.0f : 0.5f ) + ( c.place == c.home && night( c.hour ) ? 0.4f : 0.0f ); };
			a.execute = []( Context& c, const Args& ) { if ( c.needs ) c.needs->satisfy( "energy", c.place == c.home ? 0.7f : 0.3f ); if ( c.place == c.home && c.settle ) c.settle( night( c.hour ) ? "bed" : "chair" ); remember( c, "rested", c.place, "", 0.3f ); return true; };
			registry.add( a );
		}
		{
			Action a; a.name = "visit_shop"; a.description = "Go to a shop of the town (they are open from 9 to 18) for what it needs.";
			a.params = { { Param::PLACE, "place", "which shop" } };
			a.possible = []( const Context& c ) { return c.hour >= 9.0f && c.hour < 18.0f; };
			a.values = []( const Context& c, const Param& ) { return placesWhere( c, isShop ); };
			a.utility = []( const Context& c, const Args& ) { return need( c, "errand" ) * 0.9f; };
			a.execute = []( Context& c, const Args& args ) { return c.goTo && c.goTo( args.at( "place" ) ); };
			a.arrive = []( Context& c, const Args& args ) { if ( c.needs ) c.needs->satisfy( "errand", 0.8f ); remember( c, "shopped", args.at( "place" ), "", 0.4f ); };
			registry.add( a );
		}
		{
			Action a; a.name = "chat"; a.description = "Talk to someone who is near.";
			a.params = { { Param::AGENT, "to", "who to talk to" }, { Param::TEXT, "words", "what to say, a sentence" } };
			a.possible = []( const Context& c ) { for ( const auto& o : c.nearby ) if ( !awaiting( c, o.name ) ) return true; return false; };
			a.values = []( const Context& c, const Param& ) { limen::stl::vector<limen::stl::string> out; for ( const auto& o : c.nearby ) if ( !awaiting( c, o.name ) ) out.emplace_back( o.name ); return out; };
			a.compose = []( const Context& c, const Args& args ) {
				const char* greeting = c.hour < 12.0f ? "Good morning" : c.hour < 18.0f ? "Good afternoon" : "Good evening";
				const char* remark = need( c, "errand" ) > 0.5f ? "I have to get to the shop." : need( c, "energy" ) > 0.7f ? "I'm worn out." : "Nice town, isn't it?";
				return FMT_FORMAT( "{}, {}. {}", greeting, args.at( "to" ), remark );
			};
			a.utility = []( const Context& c, const Args& args ) { if ( need( c, "social" ) <= 0.3f ) return 0.0f; /* (one that has no need to talk does not, but can) */ const Other* o = other( c, args.at( "to" ) ); return std::min( ( need( c, "social" ) * 0.9f + ( o ? o->affinity * 0.2f : 0.0f ) ) * c.traits.sociable, 1.0f ); };
			a.execute = []( Context& c, const Args& args ) {
				if ( c.say ) c.say( args.at( "to" ), args.at( "words" ) );
				if ( c.needs ) c.needs->satisfy( "social", 0.6f );
				remember( c, "said", c.place, args.at( "to" ), 0.5f, args.at( "words" ) );
				return true;
			};
			registry.add( a );
		}
		return registry;
	}
}
const limen::agent::Registry& limen::agent::standard() {
	static const Registry registry = make();
	return registry;
}

// ---- the planner
uint64_t limen::agent::QueuePlanner::submit( const Request& request ) {
	m_pending.emplace_back( m_next, request );
	return m_next++;
}
bool limen::agent::QueuePlanner::poll( uint64_t id, Reply& reply ) {
	for ( size_t i = 0; i < m_replies.size(); ++i ) if ( m_replies[i].first == id ) { reply = m_replies[i].second; m_replies.erase( m_replies.begin() + i ); return true; }
	return false;
}
void limen::agent::QueuePlanner::cancel( uint64_t id ) {
	for ( size_t i = 0; i < m_pending.size(); ++i ) if ( m_pending[i].first == id ) { m_pending.erase( m_pending.begin() + i ); break; }
	for ( size_t i = 0; i < m_replies.size(); ++i ) if ( m_replies[i].first == id ) { m_replies.erase( m_replies.begin() + i ); break; }
}
bool limen::agent::QueuePlanner::reply( uint64_t id, const Reply& reply ) {
	for ( size_t i = 0; i < m_pending.size(); ++i ) if ( m_pending[i].first == id ) { m_pending.erase( m_pending.begin() + i ); m_replies.emplace_back( id, reply ); return true; }
	return false;
}
namespace { limen::agent::Planner* g_planner = NULL; }
limen::agent::Planner* limen::agent::planner() { return g_planner; }
void limen::agent::setPlanner( Planner* planner ) { g_planner = planner; }
limen::agent::QueuePlanner* limen::agent::queue( bool install ) {
	static QueuePlanner queue;
	if ( install && !g_planner ) g_planner = &queue;
	return g_planner == &queue ? &queue : NULL;
}
