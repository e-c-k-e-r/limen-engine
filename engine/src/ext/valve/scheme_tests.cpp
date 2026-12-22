// A Source game's VGUI scheme as a Gui skin (`test Scheme`)
#if LIMEN_USE_VALVE
#include <limen/ext/valve/scheme.h>
#include <limen/utils/tests/tests.h>

namespace {
	bool near( const ext::json::Value& v, float r, float g, float b, float a ) {
		return v.is_array() && v.size() == 4 && std::fabs( v[0].get<float>() - r / 255.0f ) < 1e-4f && std::fabs( v[1].get<float>() - g / 255.0f ) < 1e-4f && std::fabs( v[2].get<float>() - b / 255.0f ) < 1e-4f && std::fabs( v[3].get<float>() - a / 255.0f ) < 1e-4f;
	}
}

// its settings' colours are numbers, a Colors name or another setting's, as its conditions say for Windows; a Blank hover is not taken; its Default font's first size
TEST(Scheme_ColoursByNameAndTheDefaultFont, {
	ext::valve::KeyValues scheme;
	ext::valve::parseKeyValues( scheme, R"(
		Scheme {
			Colors { "Orange" "255 155 0 255" "Blank" "0 0 0 0" "Black" "0 0 0 255" }
			BaseSettings {
				Frame.BgColor "160 160 160 128" [$WIN32]
				Frame.BgColor "80 80 80 192" [$X360]
				ListPanel.SelectedBgColor "Orange"
				ListPanel.SelectedTextColor "Black"
				Border.Dark "40 40 40 196"
				Border.Bright "Border.Dark"
				Button.ArmedBgColor "Blank"
			}
			Fonts { "Default" { "1" { "name" "Tahoma" "tall" "16" [!$LINUX] "tall" "18" [$LINUX] } "2" { "name" "Tahoma" "tall" "20" } } }
		}
	)" );
	const auto skin = ext::valve::schemeToSkin( scheme, { "/games/dejavusans.ttf" } );
	EXPECT_EQ( skin["style"].as<limen::stl::string>( "" ), limen::stl::string( "bevel" ) );
	EXPECT_TRUE( near( skin["colors"]["ground"], 160, 160, 160, 128 ) );
	EXPECT_TRUE( near( skin["colors"]["accent"], 255, 155, 0, 255 ) );
	EXPECT_TRUE( near( skin["colors"]["selection"], 255, 155, 0, 255 ) );
	EXPECT_TRUE( near( skin["colors"]["chosen"], 0, 0, 0, 255 ) );
	EXPECT_TRUE( near( skin["colors"]["light"], 40, 40, 40, 196 ) );
	EXPECT_FALSE( skin["colors"].contains( "hover" ) );
	EXPECT_NEAR( skin["size"].as<float>( 0 ), 16.0f, 1e-6f );
	EXPECT_EQ( skin["font"].size(), (size_t) 2 );
	EXPECT_EQ( skin["font"][0].as<limen::stl::string>( "" ), limen::stl::string( "tahoma.ttf" ) );
	EXPECT_EQ( skin["font"][1].as<limen::stl::string>( "" ), limen::stl::string( "/games/dejavusans.ttf" ) );
})

// half-life 2's from steam: its #base platform/resource/sourceschemebase.res under it, and the game's DejaVu Sans for Tahoma
TEST(Scheme_HalfLife2sIsReadOverItsBase, {
	const auto skin = ext::valve::loadScheme( "Half-Life 2/hl2/resource/sourcescheme.res" );
	if ( !skin.is_object() ) return; // no half-life 2 installed
	EXPECT_TRUE( near( skin["colors"]["ground"], 160, 160, 160, 128 ) );
	EXPECT_TRUE( near( skin["colors"]["text"], 221, 221, 221, 255 ) );
	bool dejavu = false;
	for ( size_t i = 0; i < skin["font"].size(); ++i ) dejavu = dejavu || skin["font"][i].as<limen::stl::string>( "" ).find( "dejavusans.ttf" ) != limen::stl::string::npos;
	EXPECT_TRUE( dejavu );
})
#endif
