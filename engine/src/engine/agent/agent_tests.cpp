// What an agent of a town decides (`test Agent`)
#include <limen/engine/agent/agent.h>
#include <limen/utils/tests/tests.h>

namespace {
	// a world that is filled in by hand, and what was done to it
	struct World {
		limen::agent::Brain brain;
		limen::agent::Context context;
		limen::stl::string destination, spoken, spokenTo;
		World( float hour = 12.0f, const limen::stl::string& place = "Plaza" ) {
			context.name = "Ann"; context.hour = hour; context.time = hour; context.place = place; context.home = "House 1";
			context.places = { "Plaza", "Main Street", "House 1", "Shop 1", "Shop 2" };
			context.needs = &brain.needs; context.memory = &brain.memory;
			context.goTo = [this]( const limen::stl::string& p ) { destination = p; return true; };
			context.say = [this]( const limen::stl::string& to, const limen::stl::string& words ) { spokenTo = to; spoken = words; };
		}
	};
}

TEST(Agent_MemoryKeepsWhatMattersAndRecentAndLetsGoOfTheLeastWhenFull, {
	limen::agent::Memory memory( 3 );
	memory.add( { 0.0, "went", "Plaza", "", 0.1f, "" }, 0.0 );
	memory.add( { 1.0, "met", "Plaza", "Bob", 0.9f, "" }, 1.0 );
	memory.add( { 2.0, "went", "Shop 1", "", 0.2f, "" }, 2.0 );
	memory.add( { 30.0, "said", "Plaza", "Bob", 0.5f, "hello" }, 30.0 );
	EXPECT_EQ( memory.size(), size_t( 3 ) );
	for ( const auto& record : memory.records() ) EXPECT_TRUE( record.time != 0.0 );
	const auto about = memory.recall( { "", "Bob", "" }, 30.0, 2 );
	EXPECT_EQ( about.size(), size_t( 2 ) );
	EXPECT_EQ( about[0].subject, limen::stl::string( "Bob" ) );
})

TEST(Agent_NeedsGrowWithTheHoursAndAreBroughtDownBy, {
	limen::agent::Needs needs; needs.define( "energy", 0.1f );
	needs.step( 4.0 );
	EXPECT_TRUE( std::abs( needs.get( "energy" ) - 0.4f ) < 0.001f );
	needs.satisfy( "energy", 0.3f ); EXPECT_TRUE( std::abs( needs.get( "energy" ) - 0.1f ) < 0.001f );
	needs.step( 100.0 ); EXPECT_EQ( needs.get( "energy" ), 1.0f );
	EXPECT_EQ( needs.get( "nothing" ), 0.0f );
})

TEST(Agent_TheCodeGoesWhereItsRoutineSchedulesAndHomeWhenItIsLateAndTired, {
	const auto& registry = limen::agent::standard();
	{
		World world( 12.0f, "Plaza" ); world.context.routine = "Shop 2";
		const auto choice = registry.choose( world.context, 0.0f );
		EXPECT_TRUE( choice.action != NULL );
		if ( choice.action ) { EXPECT_EQ( choice.action->name, limen::stl::string( "go_to" ) ); EXPECT_EQ( choice.args.at( "place" ), limen::stl::string( "Shop 2" ) ); }
	}
	{
		World world( 23.0f, "Main Street" ); world.brain.needs.step( 12.0 );
		const auto choice = registry.choose( world.context, 0.0f );
		EXPECT_TRUE( choice.action && choice.action->name == "go_home" );
	}
	{
		World world( 23.0f, "House 1" ); world.brain.needs.step( 12.0 );
		const float before = world.brain.needs.get( "energy" );
		EXPECT_TRUE( world.brain.act( registry, registry.choose( world.context, 0.0f ), world.context ) );
		EXPECT_TRUE( world.brain.needs.get( "energy" ) < before );
		EXPECT_EQ( world.brain.log.size(), size_t( 1 ) ); EXPECT_EQ( world.brain.log[0].source, limen::stl::string( "code" ) );
	}
})

TEST(Agent_ASocialAgentThatIsNearSomeoneTalksAndTheShopsAreOnlyOpenByDay, {
	const auto& registry = limen::agent::standard();
	World world( 14.0f, "Plaza" ); world.brain.needs.define( "social", 0.0f, 0.9f );
	world.context.nearby = { { "Bob", "Plaza", 0.5f } };
	auto choice = registry.choose( world.context, 0.0f );
	EXPECT_TRUE( choice.action && choice.action->name == "chat" );
	EXPECT_TRUE( world.brain.act( registry, choice, world.context ) );
	EXPECT_EQ( world.spokenTo, limen::stl::string( "Bob" ) );
	EXPECT_TRUE( !world.spoken.empty() );
	EXPECT_TRUE( world.brain.needs.get( "social" ) < 0.5f );
	EXPECT_EQ( world.brain.memory.size(), size_t( 1 ) );
	World night( 23.0f, "Plaza" );
	for ( const auto& c : registry.candidates( night.context ) ) EXPECT_TRUE( c.action->name != "visit_shop" );
	auto tools = registry.tools( night.context );
	for ( size_t i = 0; i < tools.size(); ++i ) EXPECT_TRUE( tools[i]["name"].as<limen::stl::string>() != "visit_shop" );
})

TEST(Agent_TheToolsAreTheActionsThatArePossibleWithTheValuesThatThereAreNow, {
	const auto& registry = limen::agent::standard();
	World world( 14.0f, "Plaza" ); world.brain.needs.define( "social", 0.0f, 0.5f ); world.context.nearby = { { "Bob", "Plaza", 0.0f } };
	auto tools = registry.tools( world.context );
	bool goTo = false, chat = false;
	for ( size_t i = 0; i < tools.size(); ++i ) {
		const auto name = tools[i]["name"].as<limen::stl::string>();
		if ( name == "go_to" ) {
			goTo = true;
			auto& places = tools[i]["input_schema"]["properties"]["place"]["enum"];
			EXPECT_EQ( places.size(), size_t( 4 ) ); // every place but the one that it is at
			for ( size_t p = 0; p < places.size(); ++p ) EXPECT_TRUE( places[p].as<limen::stl::string>() != "Plaza" );
		}
		if ( name == "chat" ) { chat = true; EXPECT_EQ( tools[i]["input_schema"]["properties"]["to"]["enum"][0].as<limen::stl::string>(), limen::stl::string( "Bob" ) ); EXPECT_TRUE( tools[i]["input_schema"]["properties"]["words"]["enum"].size() == 0 ); }
	}
	EXPECT_TRUE( goTo && chat );
})

TEST(Agent_AModelsPickIsCheckedAgainstTheSameChoicesAndDoneByTheSameCode, {
	const auto& registry = limen::agent::standard();
	World world( 14.0f, "Plaza" ); world.brain.needs.define( "social", 0.0f, 0.5f ); world.context.nearby = { { "Bob", "Plaza", 0.0f } };
	limen::stl::string error;
	limen::Serializer arguments;
	arguments["place"] = "The Moon";
	EXPECT_TRUE( !world.brain.actAs( registry, "go_to", arguments, world.context, error ) ); EXPECT_TRUE( !error.empty() ); EXPECT_TRUE( world.destination.empty() );
	EXPECT_TRUE( !world.brain.actAs( registry, "fly", arguments, world.context, error ) );
	limen::Serializer wrong; wrong["to"] = "Carol"; wrong["words"] = "hi";
	EXPECT_TRUE( !world.brain.actAs( registry, "chat", wrong, world.context, error ) ); EXPECT_TRUE( world.spoken.empty() );
	limen::Serializer missing; missing["to"] = "Bob";
	EXPECT_TRUE( !world.brain.actAs( registry, "chat", missing, world.context, error ) );
	EXPECT_TRUE( world.brain.log.empty() );
	arguments["place"] = "Shop 1";
	EXPECT_TRUE( world.brain.actAs( registry, "go_to", arguments, world.context, error ) );
	EXPECT_EQ( world.destination, limen::stl::string( "Shop 1" ) );
	EXPECT_EQ( world.brain.log.back().source, limen::stl::string( "model" ) );
	limen::Serializer right; right["to"] = "Bob"; right["words"] = "Lovely day.";
	EXPECT_TRUE( world.brain.actAs( registry, "chat", right, world.context, error ) );
	EXPECT_EQ( world.spoken, limen::stl::string( "Lovely day." ) );
})

TEST(Agent_AWalkIsNotDoneUntilItArrivesWhereTheShopperIsServed, {
	const auto& registry = limen::agent::standard();
	World world( 11.0f, "Plaza" ); world.brain.needs.define( "errand", 0.0f, 0.9f );
	auto choice = registry.choose( world.context, 0.0f );
	EXPECT_TRUE( choice.action && choice.action->name == "visit_shop" );
	EXPECT_TRUE( world.brain.act( registry, choice, world.context ) );
	EXPECT_TRUE( world.brain.travelling() );
	EXPECT_TRUE( world.brain.needs.get( "errand" ) > 0.8f ); // not served by setting out
	world.context.place = "Main Street"; world.brain.arrive( registry, world.context ); // on the way
	EXPECT_TRUE( world.brain.needs.get( "errand" ) > 0.8f );
	world.context.place = world.destination; world.brain.arrive( registry, world.context );
	EXPECT_TRUE( world.brain.needs.get( "errand" ) < 0.2f ); EXPECT_TRUE( !world.brain.travelling() );
	EXPECT_TRUE( world.brain.summary( world.context ).find( "shopped" ) != limen::stl::string::npos );
})

TEST(Agent_ThePlannerGetsWhatIsAskedAndTheReplyComesBackToTheOneThatAsked, {
	limen::agent::QueuePlanner queue;
	limen::agent::Request request; request.agent = "Ann"; request.summary = "Ann is at the Plaza.";
	const auto a = queue.submit( request ), b = queue.submit( request );
	EXPECT_TRUE( a != b ); EXPECT_EQ( queue.pending().size(), size_t( 2 ) );
	limen::agent::Reply reply;
	EXPECT_TRUE( !queue.poll( a, reply ) ); // not answered
	limen::agent::Reply answer; answer.ok = true; answer.action = "go_home";
	EXPECT_TRUE( queue.reply( a, answer ) ); EXPECT_TRUE( !queue.reply( a, answer ) ); // once
	EXPECT_TRUE( !queue.poll( b, reply ) );
	EXPECT_TRUE( queue.poll( a, reply ) ); EXPECT_EQ( reply.action, limen::stl::string( "go_home" ) );
	EXPECT_EQ( queue.pending().size(), size_t( 1 ) );
	queue.cancel( b ); EXPECT_EQ( queue.pending().size(), size_t( 0 ) );
})

TEST(Agent_WhatItIsLikeChangesWhatItWantsAndHowSoon, {
	const auto& registry = limen::agent::standard();
	limen::agent::Traits chatty; chatty.sociable = 2.0f; limen::agent::Traits shy; shy.sociable = 0.4f;
	float utility[2] = {};
	for ( int i = 0; i < 2; ++i ) {
		World world( 14.0f, "Plaza" ); world.brain.needs.define( "social", 0.0f, 0.5f ); world.context.nearby = { { "Bob", "Plaza", 0.0f } };
		world.context.traits = i ? shy : chatty;
		for ( const auto& c : registry.candidates( world.context ) ) if ( c.action->name == "chat" ) utility[i] = c.utility;
	}
	EXPECT_TRUE( utility[0] > utility[1] * 2.0f );
	limen::agent::Brain slow, quick; limen::agent::Traits hardy, frail; hardy.hardy = 2.0f; frail.hardy = 0.5f;
	slow.setTraits( hardy ); quick.setTraits( frail ); slow.needs.step( 5.0 ); quick.needs.step( 5.0 );
	EXPECT_TRUE( quick.needs.get( "energy" ) > slow.needs.get( "energy" ) * 3.0f );
	// a character from a number is the same each time
	const auto a = limen::agent::Traits::fromSeed( 7 ), b = limen::agent::Traits::fromSeed( 7 ), c = limen::agent::Traits::fromSeed( 8 );
	EXPECT_EQ( a.sociable, b.sociable ); EXPECT_TRUE( a.sociable != c.sociable || a.curious != c.curious );
	limen::agent::Traits told; told.sociable = 2.0f; told.persona = "Runs the bakery.";
	EXPECT_TRUE( told.describe().find( "sociable" ) != limen::stl::string::npos ); EXPECT_TRUE( told.describe().find( "bakery" ) != limen::stl::string::npos );
})

TEST(Agent_RestingAtHomeIsOnTheBedAtNightAndOnTheChairByDay, {
	const auto& registry = limen::agent::standard();
	for ( float hour : { 23.0f, 14.0f } ) {
		World world( hour, "House 1" ); world.brain.needs.define( "energy", 0.0f, 0.9f );
		limen::stl::string settled;
		world.context.settle = [&]( const limen::stl::string& what ) { settled = what; return true; };
		limen::Serializer none; limen::stl::string error;
		EXPECT_TRUE( world.brain.actAs( registry, "rest", none, world.context, error ) );
		EXPECT_EQ( settled, limen::stl::string( hour > 20.0f ? "bed" : "chair" ) );
	}
	World away( 23.0f, "Plaza" ); limen::stl::string settled;
	away.context.settle = [&]( const limen::stl::string& what ) { settled = what; return true; };
	limen::Serializer none; limen::stl::string error;
	EXPECT_TRUE( away.brain.actAs( registry, "rest", none, away.context, error ) ); EXPECT_TRUE( settled.empty() );
})

TEST(Agent_OneWhoSpokeWaitsForAnAnswerBeforeSpeakingAgain, {
	const auto& registry = limen::agent::standard();
	World world( 14.0f, "Plaza" ); world.brain.needs.define( "social", 0.0f, 0.5f ); world.context.nearby = { { "Bob", "Plaza", 0.0f } };
	limen::Serializer args = limen::Serializer( limen::stl::string( "{}" ) ); args["to"] = "Bob"; args["words"] = "Morning, Bob!";
	limen::stl::string error;
	EXPECT_TRUE( world.brain.actAs( registry, "chat", args, world.context, error ) );
	EXPECT_TRUE( !world.brain.actAs( registry, "chat", args, world.context, error ) ); // not until Bob answers
	world.brain.memory.add( { world.context.time + 0.01, "heard", "Plaza", "Bob", 0.5f, "Morning." }, world.context.time + 0.01 );
	world.context.time += 0.02;
	EXPECT_TRUE( world.brain.actAs( registry, "chat", args, world.context, error ) );
	world.context.time += 1.0; // or until a while has gone by
	EXPECT_TRUE( world.brain.actAs( registry, "chat", args, world.context, error ) );
})
