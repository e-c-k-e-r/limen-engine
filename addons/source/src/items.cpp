// Source's weapons and items as the engine's (limen::inventory, limen::WeaponBehavior): a weapon_* entity an item that fires, its script's (scripts/<class>.txt,
// or Garry's Mod's scripts/weapons/) world and view models, slot, clip, ammo and sounds, what it does Half-Life 2's code's (weapon_*.cpp: rates, spreads,
// bullets, projectiles; sequence durations where its code takes them) and skill.cfg's (damage, the most ammo held); item_ammo_* its ammo, item_healthkit
// and item_healthvial health (items.cpp, healthkit.cpp); all taken by a touch. Metres (a unit is 0.0254), seconds
#include <limen/ext/valve/npcs.h>
#include <limen/config.h>
#if LIMEN_USE_VALVE
#include <limen/ext/valve/soundscapes.h>
#include <limen/ext/valve/items.h>
#include <limen/ext/valve/portal.h>
#include <limen/ext/valve/vtf.h>
#include <limen/ext/valve/keyvalues.h>
#include <limen/ext/valve/mdl.h>
#include <limen/engine/damage/damage.h>
#include <limen/utils/io/file.h>
#include <limen/utils/io/fmt.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/io/vfs.h>
#include <limen/ext/json/json.h>
#include <limen/engine/inventory/inventory.h>
#include <limen/engine/inventory/behavior.h>
#include <limen/utils/init/init.h>
#include <limen/engine/property/entity.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <mutex>

namespace {
	using Builder = limen::description::Builder;
	constexpr float UNIT = 0.0254f;
	enum Kind : uint8_t { NONE, HITSCAN, PROJECTILE, MELEE, THROWN, ZOOM, PORTAL }; // limen::WeaponBehavior::Kind
	namespace D = limen::damage;

	// hl2_gamerules.cpp's GetAmmoDef: its damage and most from skill.cfg (as shipped; a mounted cfg/skill.cfg read over them), a bullet's push from its
	// grains and feet a second (BULLET_IMPULSE); the name an item of it shows
	struct Ammo { const char* kind; const char* name; const char* damageVar; const char* mostVar; float damage; float most; float grains, feet; uint32_t hurts; };
	const Ammo AMMO[] = {
		{ "AR2", "Pulse Ammo", "sk_plr_dmg_ar2", "sk_max_ar2", 8, 60, 200, 1225, D::BULLET },
		{ "AR2AltFire", "Energy Balls", "", "sk_max_ar2_altfire", 0, 3, 0, 0, D::DISSOLVE },
		{ "Pistol", "Pistol Ammo", "sk_plr_dmg_pistol", "sk_max_pistol", 5, 150, 200, 1225, D::BULLET },
		{ "SMG1", "SMG Ammo", "sk_plr_dmg_smg1", "sk_max_smg1", 4, 225, 200, 1225, D::BULLET },
		{ "357", ".357 Rounds", "sk_plr_dmg_357", "sk_max_357", 40, 12, 800, 5000, D::BULLET },
		{ "XBowBolt", "Crossbow Bolts", "sk_plr_dmg_crossbow", "sk_max_crossbow", 100, 10, 800, 8000, D::BULLET },
		{ "Buckshot", "Buckshot", "sk_plr_dmg_buckshot", "sk_max_buckshot", 8, 30, 400, 1200, D::BULLET },
		{ "RPG_Round", "Rockets", "sk_plr_dmg_rpg_round", "sk_max_rpg_round", 100, 3, 0, 0, D::BLAST },
		{ "SMG1_Grenade", "SMG Grenades", "sk_plr_dmg_smg1_grenade", "sk_max_smg1_grenade", 100, 3, 0, 0, D::BLAST },
		{ "Grenade", "Grenades", "sk_plr_dmg_grenade", "sk_max_grenade", 150, 5, 0, 0, D::BLAST },
	};
	// items.cpp's ammo boxes (SIZE_AMMO_*), their models
	struct Box { const char* classname; const char* kind; uint32_t count; const char* model; bool alias = false; };
	const Box BOXES[] = {
		{ "item_ammo_pistol", "Pistol", 20, "models/items/boxsrounds.mdl" },
		{ "item_ammo_pistol_large", "Pistol", 100, "models/items/boxsrounds.mdl" }, // (the large boxes are the small ones' models: there are no others)
		{ "item_ammo_smg1", "SMG1", 45, "models/items/boxmrounds.mdl" },
		{ "item_ammo_smg1_large", "SMG1", 225, "models/items/boxmrounds.mdl" },
		{ "item_ammo_ar2", "AR2", 20, "models/items/combine_rifle_cartridge01.mdl" },
		{ "item_ammo_ar2_large", "AR2", 100, "models/items/combine_rifle_cartridge01.mdl" },
		{ "item_ammo_357", "357", 6, "models/items/357ammo.mdl" },
		{ "item_ammo_357_large", "357", 20, "models/items/357ammobox.mdl" },
		{ "item_ammo_crossbow", "XBowBolt", 6, "models/items/crossbowrounds.mdl" },
		{ "item_box_buckshot", "Buckshot", 20, "models/items/boxbuckshot.mdl" },
		{ "item_rpg_round", "RPG_Round", 1, "models/weapons/w_missile_closed.mdl" },
		{ "item_ammo_smg1_grenade", "SMG1_Grenade", 1, "models/items/ar2_grenade.mdl" },
		{ "item_ammo_ar2_altfire", "AR2AltFire", 1, "models/items/combine_rifle_ammo01.mdl" },
		// (the same, by their other names: not offered twice)
		{ "item_box_srounds", "Pistol", 20, "models/items/boxsrounds.mdl", true },
		{ "item_large_box_srounds", "Pistol", 100, "models/items/boxsrounds.mdl", true },
		{ "item_box_mrounds", "SMG1", 45, "models/items/boxmrounds.mdl", true },
		{ "item_large_box_mrounds", "SMG1", 225, "models/items/boxmrounds.mdl", true },
		{ "item_box_lrounds", "AR2", 20, "models/items/combine_rifle_cartridge01.mdl", true },
		{ "item_large_box_lrounds", "AR2", 100, "models/items/combine_rifle_cartridge01.mdl", true },
		{ "item_ar2_grenade", "SMG1_Grenade", 1, "models/items/ar2_grenade.mdl", true },
	};
	// healthkit.cpp's (sk_healthkit, sk_healthvial) and item_battery.cpp's (sk_battery, the suit's armour)
	struct Kit { const char* classname; const char* name; const char* var; float amount; bool armor; const char* model; const char* sound; };
	const Kit KITS[] = {
		{ "item_healthkit", "Health Kit", "sk_healthkit", 25, false, "models/items/healthkit.mdl", "script:HealthKit.Touch" },
		{ "item_healthvial", "Health Vial", "sk_healthvial", 10, false, "models/healthvial.mdl", "script:HealthVial.Touch" },
		{ "item_battery", "Battery", "sk_battery", 15, true, "models/items/battery.mdl", "script:ItemBattery.Touch" },
	};

	// a trigger as its weapon's code has it: `timed` the view model's activities whose sequences' lengths are its rate where it has them (Source's
	// SequenceDuration); its sound a key of the script's SoundData, or a sound ref; ammo the script's for it, or the first trigger's
	struct Trigger {
		uint8_t kind = NONE;
		float rate = 0.5f; const char* timed = "";
		float tap = 0.0f, spread = 0.0f; uint32_t bullets = 1, uses = 1; bool automatic = true; // (held, each fires again as it may: CBaseCombatWeapon::ItemPostFrame's, a bludgeon's own)
		float range = 0.0f; float damage = -1.0f; uint32_t hurts = D::BULLET; // (a strike's: its own damage; else its ammo's)
		const char* projectile = ""; float speed = 0.0f;
		const char* sound = "single_shot"; const char* hit = ""; const char* hitWorld = "";
		bool shares = false, firstAmmo = false;
		const char* animation = "";
		// its AddViewKick's ViewPunch, as degrees up and right (Source's pitch and yaw negated), each between two; DoMachineGunKick's climb (half its
		// most vertical kick) over its slide limit
		float up[2] = { 0, 0 }, right[2] = { 0, 0 }, roll[2] = { 0, 0 }; float climb = 0, climbs = 0;
		// what comes once its shot's animation (`timed`'s first activity) is done: an animation and a sound of SoundData (the shotgun's pump)
		const char* after = ""; const char* afterSound = "";
		// seconds from the pull to its shot, a sound of SoundData and an animation then (the AR2's ball: SecondaryAttack's, then its DelayedAttack)
		float charge = 0.0f; const char* chargeSound = ""; const char* chargeAnimation = "";
		float fov = 0.0f; // a zoom's eye, degrees up and down
	};
	struct Weapon { const char* classname; Trigger primary, secondary; bool single = false; };
	const Weapon WEAPONS[] = {
		// (the player's melee hits as a bullet does, the surface's impact and its mark: melee_hit and melee_hit_world are the NPCs' (basebludgeonweapon.cpp))
		{ "weapon_crowbar", { .kind = MELEE, .rate = 0.4f, .range = 75 * UNIT, .damage = 10, .hurts = D::CLUB, .up = { -2, -1 }, .right = { 1, 2 } } },
		{ "weapon_stunstick", { .kind = MELEE, .rate = 0.8f, .range = 75 * UNIT, .damage = 10, .hurts = D::SHOCK | D::CLUB } },
		{ "weapon_pistol", { .kind = HITSCAN, .rate = 0.5f, .tap = 0.1f, .spread = 1, .up = { -0.5f, -0.25f }, .right = { -0.6f, 0.6f } } },
		{ "weapon_357", { .kind = HITSCAN, .rate = 0.75f, .up = { 8, 8 }, .right = { -2, 2 } } },
		{ "weapon_smg1", { .kind = HITSCAN, .rate = 0.075f, .spread = 5, .up = { 0.1f, 0.1f }, .right = { -0.033f, 0.033f }, .roll = { -0.05f, 0.05f }, .climb = 0.5f, .climbs = 2 },
			{ .kind = PROJECTILE, .rate = 1.0f, .projectile = "ent://valve/grenade_ar2.json", .speed = 1000 * UNIT, .sound = "double_shot" } },
		{ "weapon_ar2", { .kind = HITSCAN, .rate = 0.1f, .spread = 3, .up = { 0.1f, 0.1f }, .right = { -0.033f, 0.033f }, .roll = { -0.05f, 0.05f }, .climb = 4, .climbs = 5 },
			{ .kind = PROJECTILE, .rate = 1.0f, .projectile = "ent://valve/prop_combine_ball.json", .speed = 1000 * UNIT, .sound = "double_shot", .up = { 8, 12 }, .right = { -2, -1 },
				.charge = 0.5f, .chargeSound = "special1", .chargeAnimation = "charge" } },
		{ "weapon_shotgun", { .kind = HITSCAN, .rate = 0.87f, .timed = "ACT_VM_PRIMARYATTACK+ACT_SHOTGUN_PUMP", .spread = 10, .bullets = 7, .up = { 1, 2 }, .right = { -2, 2 }, .after = "pump", .afterSound = "special1" },
			{ .kind = HITSCAN, .rate = 1.03f, .timed = "ACT_VM_SECONDARYATTACK+ACT_SHOTGUN_PUMP", .spread = 10, .bullets = 12, .uses = 2, .sound = "double_shot", .shares = true, .firstAmmo = true, .up = { -5, 5 }, .after = "pump", .afterSound = "special1" }, true },
		// (its zoom: ToggleZoom's SetFOV 20, across a 4:3 screen: 15.06 up and down)
		{ "weapon_crossbow", { .kind = PROJECTILE, .rate = 0.67f, .timed = "ACT_VM_PRIMARYATTACK", .projectile = "ent://valve/crossbow_bolt.json", .speed = 3500 * UNIT, .up = { 2, 2 } },
			{ .kind = ZOOM, .rate = 0.0f, .sound = "", .fov = 15.06f } },
		{ "weapon_rpg", { .kind = PROJECTILE, .rate = 2.8f, .timed = "ACT_VM_PRIMARYATTACK+ACT_VM_RELOAD", .projectile = "ent://valve/rpg_missile.json", .speed = 1500 * UNIT } },
		// (thrown and lobbed silently: its script's single_shot is common/null.wav, the roll's sound is a crouch's (weapon_frag.cpp))
		{ "weapon_frag", { .kind = THROWN, .rate = 1.8f, .timed = "ACT_VM_THROW+ACT_VM_DRAW", .projectile = "ent://valve/npc_grenade_frag.json", .speed = 1200 * UNIT, .animation = "throw" },
			{ .kind = THROWN, .rate = 1.8f, .timed = "ACT_VM_HAULBACK+ACT_VM_DRAW", .projectile = "ent://valve/npc_grenade_frag.json", .speed = 350 * UNIT, .firstAmmo = true, .animation = "lob" } },
		// Portal's: the blue (its group's first) and the orange (second), the engine's portal (CWeaponPortalgun's half a second between them)
		{ "weapon_portalgun", { .kind = PORTAL, .rate = 0.5f, .projectile = "ent://valve/portal_blue.json" }, { .kind = PORTAL, .rate = 0.5f, .projectile = "ent://valve/portal_orange.json", .sound = "double_shot" } },
	};
	// what the item's view plays, by the view model's activities
	struct Act { const char* what; const char* activity; };
	const Act ACTIVITIES[] = {
		{ "idle", "ACT_VM_IDLE" }, { "draw", "ACT_VM_DRAW" }, { "holster", "ACT_VM_HOLSTER" },
		{ "fire", "ACT_VM_PRIMARYATTACK" }, { "fire2", "ACT_VM_SECONDARYATTACK" }, { "throw", "ACT_VM_THROW" }, { "lob", "ACT_VM_HAULBACK" },
		{ "empty", "ACT_VM_DRYFIRE" }, { "reload", "ACT_VM_RELOAD" }, { "hit", "ACT_VM_HITCENTER" }, { "miss", "ACT_VM_MISSCENTER" },
		{ "pump", "ACT_SHOTGUN_PUMP" }, { "charge", "ACT_VM_FIDGET" }, { "reload start", "ACT_SHOTGUN_RELOAD_START" }, { "reload end", "ACT_SHOTGUN_RELOAD_FINISH" },
		{ "fizzle", "ACT_VM_FIZZLE" }, // (Portal's gun, as a cleanser closes its portals)
	};
	// Source's viewmodel_fov, 54 degrees across a 4:3 screen, as the engine's up and down
	const float VIEW_FOV = 2.0f * std::atan( std::tan( 27.0f * 3.14159265f / 180.0f ) * 0.75f ) * 180.0f / 3.14159265f;

	// Source's bullet holes (decals/<kind>/shot1-5, DecalModulate) by the surface's kind, its surfaceproperties names
	limen::stl::unordered_map<limen::stl::string, limen::stl::vector<limen::stl::string>> shotDecals() {
		const auto five = []( const char* kind ) { limen::stl::vector<limen::stl::string> out; for ( int i = 1; i <= 5; ++i ) out.emplace_back( FMT_FORMAT( "valve://materials/decals/{}/shot{}.vmt", kind, i ) ); return out; };
		limen::stl::unordered_map<limen::stl::string, limen::stl::vector<limen::stl::string>> decals;
		decals["default"] = five( "concrete" );
		for ( const char* metal : { "metal", "metalpanel", "metalvent", "metalgrate", "metal_box", "metal_barrel", "chainlink", "solidmetal", "metalvehicle", "computer" } ) decals[metal] = five( "metal" );
		for ( const char* wood : { "wood", "wood_crate", "wood_box", "wood_plank", "wood_panel", "wood_solid", "wood_furniture", "wood_lowdensity" } ) decals[wood] = five( "wood" );
		for ( const char* glass : { "glass", "glassbottle", "combine_glass" } ) decals[glass] = five( "glass" );
		return decals;
	}
		// a font of the games' clientscheme.res by its name, a file of a mounted game's folder: Half-Life 2's Crosshairs and WeaponIcons are its halflife2.ttf,
	// its QuickInfo hl2crosshairs.ttf; "" none on disk
	limen::stl::string gameFont( const limen::stl::string& name ) {
		const auto lowered = limen::string::lowercase( name );
		const limen::stl::string file = lowered == "quickinfo" ? "resource/hl2crosshairs.ttf" : lowered == "crosshairs" || lowered.starts_with( "weaponicons" ) ? "resource/halflife2.ttf" : "";
		if ( file.empty() ) return "";
		limen::stl::string prefix, relative;
		limen::io::splitUri( "valve://resource", prefix, relative );
		limen::vfs::Lock mounted;
		for ( auto& mount : limen::vfs::mounts ) {
			if ( mount.prefix != prefix || mount.path.empty() || mount.path.ends_with( ".vpk" ) ) continue;
			const auto path = mount.path + ( mount.path.ends_with( "/" ) ? "" : "/" ) + file;
			if ( limen::io::exists( path ) ) return path;
		}
		return "";
	}
	limen::stl::vector<limen::ItemBehavior::Reticle> crosshairOf( const ext::valve::KeyValues* script ) {
		limen::stl::vector<limen::ItemBehavior::Reticle> out;
		const auto* data = script ? script->find( "TextureData" ) : nullptr;
		const auto* crosshair = data ? data->find( "crosshair" ) : nullptr;
		if ( !crosshair ) return out;
		limen::ItemBehavior::Reticle piece;
		piece.color = { 1.0f, 208 / 255.0f, 64 / 255.0f, 1.0f };
		// (as Source's HUD draws them, in pixels whatever the screen: the Crosshairs font 40 tall, a picture's part its own size)
		if ( const auto font = crosshair->get( "font" ); !font.empty() ) {
			piece.font = ::gameFont( font );
			piece.text = crosshair->get( "character" );
			piece.size = 40.0f;
			if ( piece.font.empty() || piece.text.empty() ) return out;
		} else if ( const auto file = crosshair->get( "file" ); !file.empty() ) {
			const auto material = limen::string::lowercase( limen::string::replace( file, "\\", "/" ) );
			piece.image = "valve://materials/" + material + ".vtf";
			pod::Image image;
			const float x = std::atof( crosshair->get( "x", "0" ).c_str() ), y = std::atof( crosshair->get( "y", "0" ).c_str() ), w = std::atof( crosshair->get( "width", "0" ).c_str() ), h = std::atof( crosshair->get( "height", "0" ).c_str() );
			if ( !ext::valve::loadVtf( image, piece.image ) || image.size.x == 0 || image.size.y == 0 || w <= 0.0f || h <= 0.0f ) return out;
			piece.uv = { x / image.size.x, y / image.size.y, ( x + w ) / image.size.x, ( y + h ) / image.size.y };
			piece.aspect = w / h;
			piece.size = h;
			ext::valve::Vmt vmt;
			piece.additive = ext::valve::loadVmt( vmt, "materials/" + material + ".vmt" ) && vmt.number( "$additive", 0.0 ) != 0.0; // (sprites/crosshairs adds)
		} else return out;
		out.emplace_back( piece );
		return out;
	}
const Weapon* weaponOf( const limen::stl::string& classname ) { for ( const auto& w : WEAPONS ) if ( classname == w.classname ) return &w; return NULL; }
	const Box* boxOf( const limen::stl::string& classname ) { for ( const auto& b : BOXES ) if ( classname == b.classname ) return &b; return NULL; }
	const Kit* kitOf( const limen::stl::string& classname ) { for ( const auto& k : KITS ) if ( classname == k.classname ) return &k; return NULL; }
	const Ammo* ammoOf( const limen::stl::string& kind ) { for ( const auto& a : AMMO ) if ( limen::string::lowercase( kind ) == limen::string::lowercase( a.kind ) ) return &a; return NULL; }

	// read once, the games' archives stay mounted while the program runs
	std::mutex mutex;
	struct Read {
		bool skill = false, strings = false;
		limen::stl::unordered_map<limen::stl::string, float> cvars; // skill.cfg's, lowercase
		limen::stl::unordered_map<limen::stl::string, limen::stl::string> tokens; // lowercase, without #
		limen::stl::unordered_map<limen::stl::string, ext::valve::KeyValues> scripts; // by class
	} read;
	// skill.cfg's value of a cvar, else `fallback`
	float cvar( const char* name, float fallback ) {
		if ( !name || !*name ) return fallback;
		std::lock_guard<std::mutex> lock( ::mutex );
		if ( !::read.skill ) {
			::read.skill = true;
			if ( limen::io::exists( "valve://cfg/skill.cfg" ) ) for ( auto line : limen::string::split( limen::io::readAsString( "valve://cfg/skill.cfg" ), "\n" ) ) {
				line = limen::string::trim( line.substr( 0, line.find( "//" ) ) );
				const auto space = line.find_first_of( " \t" );
				if ( space == limen::stl::string::npos ) continue;
				auto value = limen::string::trim( line.substr( space ) );
				value.erase( std::remove( value.begin(), value.end(), '"' ), value.end() );
				char* end = NULL;
				const float number = std::strtof( value.c_str(), &end );
				if ( end != value.c_str() ) ::read.cvars[limen::string::lowercase( line.substr( 0, space ) )] = number;
			}
		}
		const auto found = ::read.cvars.find( name );
		return found != ::read.cvars.end() ? found->second : fallback;
	}
	// a weapon's script: WeaponData's block
	const ext::valve::KeyValues* scriptOf( const limen::stl::string& classname ) {
		std::lock_guard<std::mutex> lock( ::mutex );
		if ( auto found = ::read.scripts.find( classname ); found != ::read.scripts.end() ) return found->second.block ? &found->second : NULL;
		auto& script = ::read.scripts[classname];
		for ( const auto& path : { FMT_FORMAT( "valve://scripts/{}.txt", classname ), FMT_FORMAT( "valve://scripts/weapons/{}.txt", classname ) } ) {
			if ( !limen::io::exists( path ) ) continue;
			ext::valve::KeyValues root;
			ext::valve::parseKeyValues( root, limen::io::readAsString( path ) );
			if ( const auto* data = root.find( "WeaponData" ); data && data->block ) { script = *data; break; }
		}
		return script.block ? &script : NULL;
	}
	// a sound of the script's SoundData by its key, or a sound ref as given (`script:`); "" none
	limen::stl::string soundOf( const ext::valve::KeyValues* script, const limen::stl::string& key ) {
		if ( key.empty() ) return "";
		if ( key.starts_with( "script:" ) ) return key;
		const auto* sounds = script ? script->find( "SoundData" ) : NULL;
		const auto name = sounds ? limen::string::trim( sounds->get( key ) ) : limen::stl::string();
		if ( name.empty() || name.ends_with( "null.wav" ) ) return "";
		const auto lower = limen::string::lowercase( name );
		if ( lower.ends_with( ".wav" ) || lower.ends_with( ".mp3" ) ) return "valve://sound/" + limen::string::replace( lower, "\\", "/" );
		return "script:" + name;
	}
	int32_t number( const ext::valve::KeyValues* script, const char* key, int32_t fallback ) {
		const auto text = script ? limen::string::trim( script->get( key ) ) : limen::stl::string();
		return text.empty() ? fallback : (int32_t) std::strtol( text.c_str(), NULL, 10 );
	}
	// a view model for its script's: Half-Life 2's v_ where Garry's Mod names its c_ (arms of their own, not in the model)
	limen::stl::string viewOf( const ext::valve::KeyValues* script ) {
		auto model = script ? limen::string::lowercase( limen::string::replace( limen::string::trim( script->get( "viewmodel" ) ), "\\", "/" ) ) : limen::stl::string();
		if ( model.empty() ) return "";
		const auto slash = model.rfind( '/' ) + 1;
		if ( model.compare( slash, 2, "c_" ) == 0 ) {
			const auto own = model.substr( 0, slash ) + "v_" + model.substr( slash + 2 );
			if ( limen::io::exists( "valve://" + own ) ) model = own;
		}
		return "valve://" + model;
	}
	limen::stl::string nameOf( const limen::stl::string& classname ) {
		auto name = classname.substr( classname.find( '_' ) + 1 );
		if ( !name.empty() ) name[0] = (char) std::toupper( name[0] );
		return name;
	}
}

limen::stl::string ext::valve::localized( const limen::stl::string& token ) {
	std::lock_guard<std::mutex> lock( ::mutex );
	if ( !::read.strings ) {
		::read.strings = true;
		// every mounted game's resource/<game>_english.txt (its captions' are ext::valve::caption's), in mount order: the first's token wins
		limen::stl::vector<limen::stl::vector<uint8_t>> files;
		{
			limen::stl::string prefix, relative;
			limen::io::splitUri( "valve://resource", prefix, relative );
			limen::vfs::Lock mounted;
			for ( auto& mount : limen::vfs::mounts ) {
				if ( mount.prefix != prefix || !mount.list || !mount.read ) continue;
				for ( auto name : mount.list( mount, "resource", "txt", false ) ) {
					name = limen::string::lowercase( limen::string::replace( name, "\\", "/" ) );
					const auto file = name.substr( name.rfind( '/' ) + 1 );
					if ( !file.ends_with( "_english.txt" ) || file.starts_with( "closecaption" ) ) continue;
					limen::stl::vector<uint8_t> bytes;
					if ( mount.read( mount, name.starts_with( "resource/" ) ? name : "resource/" + file, bytes ) ) files.emplace_back( std::move( bytes ) );
				}
			}
		}
		for ( const auto& bytes : files ) {
			ext::valve::KeyValues root;
			ext::valve::parseKeyValues( root, ext::valve::utf8Of( bytes ) );
			const auto* lang = root.find( "lang" );
			const auto* tokens = lang ? lang->find( "Tokens" ) : NULL;
			if ( tokens ) for ( const auto& entry : tokens->children ) if ( !entry.block ) ::read.tokens.emplace( limen::string::lowercase( entry.key ), entry.value );
		}
	}
	const auto key = limen::string::lowercase( token.starts_with( "#" ) ? token.substr( 1 ) : token );
	const auto found = ::read.tokens.find( key );
	if ( found == ::read.tokens.end() ) return "";
	auto text = found->second;
	if ( const auto newline = text.find( "\\n" ); newline != limen::stl::string::npos ) text = text.substr( 0, newline );
	return limen::string::trim( text );
}

bool ext::valve::describesItem( const limen::stl::string& classname ) {
	return ::weaponOf( classname ) || ::boxOf( classname ) || ::kitOf( classname ) || classname == "item_dynamic_resupply";
}
limen::stl::string ext::valve::resupplyFor( limen::Object& player ) {
	// item_dynamic_resupply.cpp's needs: health to all of it, armour to 0.3 of its most, ammo to half its most for each weapon carried; the most needed
	float best = 0.0f;
	limen::stl::string chosen;
	const auto need = [&]( float n, const limen::stl::string& what ) { if ( n > best ) { best = n; chosen = what; } };
	float health = 1.0f, max = 0.0f, armor = 0.0f, armorMax = 0.0f;
	limen::property::get( player, "health.health", health ); limen::property::get( player, "health.max", max );
	limen::property::get( player, "health.armor", armor ); limen::property::get( player, "health.armorMax", armorMax );
	if ( max > 0.0f ) need( 1.0f - health / max, 1.0f - health / max > 0.5f ? "item_healthkit" : "item_healthvial" );
	if ( armorMax > 0.0f ) need( 0.3f - armor / armorMax, "item_battery" );
	for ( auto* item : limen::inventory::items( player ) ) {
		limen::stl::string kind;
		uint32_t most = 0;
		limen::property::get( *item, "weapon.primary.ammo", kind ); limen::property::get( *item, "weapon.primary.most", most );
		if ( kind.empty() || most == 0 ) continue;
		for ( const auto& box : BOXES ) if ( box.kind == kind ) { need( 0.5f - (float) limen::inventory::count( player, kind ) / (float) most, box.classname ); break; }
	}
	return chosen;
}
limen::stl::string ext::valve::itemModel( const limen::stl::string& classname ) {
	if ( classname == "item_item_crate" ) return "models/items/item_item_crate.mdl";
	if ( classname == "item_healthcharger" ) return "models/props_combine/health_charger001.mdl";
	if ( classname == "item_suitcharger" ) return "models/props_combine/suit_charger001.mdl";
	if ( const auto* box = ::boxOf( classname ) ) return box->model;
	if ( const auto* kit = ::kitOf( classname ) ) return kit->model;
	if ( !::weaponOf( classname ) ) return "";
	const auto* script = ::scriptOf( classname );
	return script ? limen::string::lowercase( limen::string::replace( limen::string::trim( script->get( "playermodel" ) ), "\\", "/" ) ) : limen::stl::string();
}

limen::stl::unordered_map<limen::stl::string, limen::stl::string> ext::valve::weaponActivities( const limen::stl::string& classname ) {
	// for each of idle, idle angry, walk, run, attack; none: its holder's own
	struct Instead { const char* weapon; const char* idle; const char* angry; const char* walk; const char* run; const char* attack; };
	static const Instead INSTEAD[] = {
		{ "weapon_pistol", "ACT_IDLE_PISTOL", "ACT_IDLE_ANGRY_PISTOL", "ACT_WALK_PISTOL", "ACT_RUN_PISTOL", "ACT_RANGE_ATTACK_PISTOL" },
		{ "weapon_smg1", "ACT_IDLE_SMG1", "ACT_IDLE_ANGRY_SMG1", "ACT_WALK_RIFLE", "ACT_RUN_RIFLE", "ACT_RANGE_ATTACK_SMG1" },
		{ "weapon_ar2", "ACT_IDLE_SMG1", "ACT_IDLE_ANGRY_SMG1", "ACT_WALK_RIFLE", "ACT_RUN_RIFLE", "ACT_RANGE_ATTACK_AR2" },
		{ "weapon_shotgun", "ACT_IDLE_SMG1", "ACT_IDLE_ANGRY_SHOTGUN", "ACT_WALK_RIFLE", "ACT_RUN_RIFLE", "ACT_RANGE_ATTACK_SHOTGUN" },
		{ "weapon_stunstick", nullptr, "ACT_IDLE_ANGRY_MELEE", nullptr, nullptr, "ACT_MELEE_ATTACK_SWING" }, // (a club: its holder fights from as near as it swings)
	};
	limen::stl::unordered_map<limen::stl::string, limen::stl::string> out;
	for ( const auto& t : INSTEAD ) {
		if ( classname != t.weapon ) continue;
		const std::pair<const char*, const char*> pairs[] = { { "ACT_IDLE", t.idle }, { "ACT_IDLE_ANGRY", t.angry }, { "ACT_WALK", t.walk }, { "ACT_RUN", t.run }, { "ACT_RANGE_ATTACK1", t.attack } };
		for ( const auto& [ own, instead ] : pairs ) if ( instead ) out[own] = instead;
	}
	return out;
}
void ext::valve::describeItem( Builder& b, const limen::stl::string& classname ) {
	b.behavior( "ItemBehavior" );
	b.set( "item.touch", true );
	// ammo: of a kind, held up to its most
	if ( const auto* box = ::boxOf( classname ) ) {
		const auto* ammo = ::ammoOf( box->kind );
		b.set( "item.name", limen::stl::string( ammo ? ammo->name : box->kind ) );
		b.set( "item.kind", limen::stl::string( box->kind ) );
		b.set( "item.count", box->count );
		const uint32_t most = ammo ? (uint32_t) ::cvar( ammo->mostVar, ammo->most ) : 0;
		b.set( "item.stack", std::max( most, box->count ) );
		b.set( "item.most", most );
		b.set( "item.sound", limen::stl::string( "script:BaseCombatCharacter.AmmoPickup" ) ); // (CBasePlayer::GiveAmmo's)
		return;
	}
	// health: given to who takes it
	if ( const auto* kit = ::kitOf( classname ) ) {
		b.set( "item.name", limen::stl::string( kit->name ) );
		b.set( kit->armor ? "item.armor" : "item.heal", ::cvar( kit->var, kit->amount ) );
		b.set( "item.sound", limen::stl::string( kit->sound ) ); // (its MyTouch's)
		return;
	}
	const auto* weapon = ::weaponOf( classname );
	if ( !weapon ) return;
	const auto* script = ::scriptOf( classname );
	if ( !script ) LIMEN_MSG_WARNING( "{}: no script (scripts/{}.txt): its numbers are Half-Life 2's own", classname, classname );
	b.behavior( "WeaponBehavior" );
	if ( const auto instead = ext::valve::weaponActivities( classname ); !instead.empty() ) b.set( "weapon.activities", instead );
	const auto printed = script ? ext::valve::localized( script->get( "printname" ) ) : limen::stl::string();
	b.set( "item.name", printed.empty() ? ::nameOf( classname ) : printed );
	b.set( "item.kind", classname );
	b.set( "item.slot", (uint32_t) std::clamp<int32_t>( ::number( script, "bucket", 0 ) + 1, 1, 9 ) );
	b.set( "item.sound", limen::stl::string( "script:Player.PickupWeapon" ) ); // (CBasePlayer::BumpWeapon's)

	// its view model, and what it plays by its sequences' activities, how long they take
	const auto view = ::viewOf( script );
	limen::stl::vector<ext::valve::Sequence> sequences;
	if ( !view.empty() && ext::valve::mdlSequences( view, sequences ) ) {
		b.set( "item.view.model", view );
		b.set( "item.view.fov", ::VIEW_FOV );
		limen::stl::unordered_map<limen::stl::string, limen::stl::vector<limen::stl::string>> animations;
		for ( const auto& act : ::ACTIVITIES ) for ( const auto& sequence : sequences ) if ( sequence.activity == act.activity ) animations[act.what].emplace_back( sequence.name );
		b.set( "item.view.animations", animations );
		// the sounds its clips' events play as they play (the 357's reload, the AR2's, the crossbow's: c_baseanimating.cpp's AE_CL_PLAYSOUND)
		limen::stl::unordered_map<limen::stl::string, limen::stl::vector<limen::ItemBehavior::Cue>> sounds;
		for ( const auto& sequence : sequences ) for ( const auto& sound : sequence.sounds ) if ( !sound.stop ) sounds[sequence.name].emplace_back( limen::ItemBehavior::Cue{ sound.seconds, "script:" + sound.name } );
		if ( !sounds.empty() ) b.set( "item.view.sounds", sounds );
		// where its shots leave it: its `muzzle` attachment, a place on a bone
		limen::stl::vector<ext::valve::Attachment> attachments;
		if ( ext::valve::mdlAttachments( view, attachments ) ) for ( const auto& a : attachments ) if ( limen::string::lowercase( a.name ) == "muzzle" && !a.bone.empty() ) {
			b.set( "item.view.muzzle.node", a.bone );
			b.set( "item.view.muzzle.offset", a.position );
			break;
		}
	}
	// where its shots leave it while no one holds it (its input FirePortal1, Portal's pedestal: FirePortal's GetAttachment): its world model's muzzle
	limen::stl::vector<ext::valve::Attachment> attachments;
	if ( const auto world = ext::valve::itemModel( classname ); !world.empty() && ext::valve::mdlAttachments( "valve://" + world, attachments ) ) for ( const auto& a : attachments ) if ( limen::string::lowercase( a.name ) == "muzzle" ) {
		b.set( "weapon.barrel.at", a.place );
		b.set( "weapon.barrel.way", a.way );
		break;
	}
	// its crosshair (its script's TextureData: a font's character, else a part of a picture as a 640 by 480 HUD draws it), in the HUD's yellow
	if ( const auto crosshair = ::crosshairOf( script ); !crosshair.empty() ) b.set( "item.crosshair", crosshair );
	// a sequence's length by activity (its first's), 0 none
	const auto lasts = [&]( const limen::stl::string& activity ) { for ( const auto& s : sequences ) if ( s.activity == activity ) return s.seconds; return 0.0f; };
	const auto timed = [&]( const char* activities, float fallback ) {
		float sum = 0.0f;
		for ( const auto& activity : limen::string::split( activities, "+" ) ) { const float s = lasts( activity ); if ( s <= 0.0f ) return fallback; sum += s; }
		return sum > 0.0f ? sum : fallback;
	};

	// its triggers: the code's, their ammo and clips the script's
	for ( uint32_t which = 0; which < 2; ++which ) {
		const Trigger& t = which ? weapon->secondary : weapon->primary;
		if ( t.kind == NONE ) continue;
		const limen::stl::string name = which ? "weapon.secondary." : "weapon.primary.";
		static const char* const KINDS[] = { "none", "hitscan", "projectile", "melee", "thrown", "zoom", "portal" };
		b.set( name + "kind", limen::stl::string( KINDS[t.kind] ) );
		b.set( name + "rate", *t.timed ? timed( t.timed, t.rate ) : t.rate );
		if ( t.tap > 0.0f ) b.set( name + "tap", t.tap );
		if ( t.automatic ) b.set( name + "automatic", true );
		if ( t.spread > 0.0f ) b.set( name + "spread", t.spread );
		if ( t.bullets > 1 ) b.set( name + "bullets", t.bullets );
		if ( t.uses != 1 ) b.set( name + "uses", t.uses );
		if ( t.range > 0.0f ) b.set( name + "range", t.range );
		if ( *t.projectile ) { b.set( name + "projectile", limen::stl::string( t.projectile ) ); b.set( name + "speed", t.speed ); }
		if ( const auto sound = ::soundOf( script, t.sound ); !sound.empty() ) b.set( name + "sound", sound );
		if ( const auto hit = ::soundOf( script, t.hit ); !hit.empty() ) b.set( name + "hit", hit );
		if ( const auto hit = ::soundOf( script, t.hitWorld ); !hit.empty() ) b.set( name + "hitWorld", hit );
		if ( *t.animation ) b.set( name + "animation", limen::stl::string( t.animation ) );
		if ( t.shares ) b.set( name + "shares", true );
		if ( t.up[0] || t.up[1] || t.right[0] || t.right[1] || t.roll[0] || t.roll[1] ) {
			b.set( name + "kick.min", pod::Vector3f{ t.up[0], t.right[0], t.roll[0] } );
			b.set( name + "kick.max", pod::Vector3f{ t.up[1], t.right[1], t.roll[1] } );
		}
		if ( t.climb > 0.0f ) { b.set( name + "kick.climb", t.climb ); b.set( name + "kick.climbs", t.climbs ); }
		if ( t.kind == MELEE ) b.set( name + "decals", ::shotDecals() ); // (its mark where it hits, as a bullet's)
		if ( t.kind == HITSCAN ) {
			b.set( name + "flash", 4.0f ); // (a muzzle's light: every gun's, as Source's)
			// its muzzle's flash: FX_MuzzleEffect's effects/muzzleflash1-4, the AR2's combinemuzzle1-2
			limen::stl::vector<limen::stl::string> flashes;
			if ( classname == "weapon_ar2" ) for ( int i = 1; i <= 2; ++i ) flashes.emplace_back( FMT_FORMAT( "valve://materials/effects/combinemuzzle{}.vmt", i ) );
			else for ( int i = 1; i <= 4; ++i ) flashes.emplace_back( FMT_FORMAT( "valve://materials/effects/muzzleflash{}.vmt", i ) );
			b.set( name + "muzzle.images", flashes );
			b.set( name + "muzzle.size", 0.1f );
			b.set( name + "decals", ::shotDecals() ); // (a bullet's hole by the surface's kind: decals/<kind>/shot1-5)
			// its tracer every other bullet (FireBulletsInfo's m_iTracerFreq), none from the 357 and the shotgun (their m_iTracerFreq 0); the AR2's its
			// gunship tracer, a hand wide (fx_hl2_tracers.cpp)
			if ( classname != "weapon_357" && classname != "weapon_shotgun" ) {
				const bool ar2 = classname == "weapon_ar2";
				b.set( name + "tracer", limen::stl::string( ar2 ? "valve://materials/effects/gunshiptracer.vmt" : "valve://materials/effects/spark.vmt" ) );
				b.set( name + "tracers", 2u );
				if ( ar2 ) b.set( name + "tracer width", 0.2f );
			}
		}
		if ( *t.after ) {
			b.set( name + "after.animation", limen::stl::string( t.after ) );
			if ( const auto sound = ::soundOf( script, t.afterSound ); !sound.empty() ) b.set( name + "after.sound", sound );
			const auto activities = limen::string::split( t.timed, "+" );
			b.set( name + "after.delay", activities.empty() ? 0.0f : lasts( activities.front() ) );
		}
		if ( t.kind == ZOOM ) b.set( name + "fov", t.fov );
		if ( t.charge > 0.0f ) {
			b.set( name + "charge.delay", t.charge );
			if ( const auto sound = ::soundOf( script, t.chargeSound ); !sound.empty() ) b.set( name + "charge.sound", sound );
			if ( *t.chargeAnimation ) b.set( name + "charge.animation", limen::stl::string( t.chargeAnimation ) );
		}
		// its ammo: the script's for this trigger (the first's when it fires from it), its damage, push and most
		const limen::stl::string key = which && !t.firstAmmo ? "secondary_ammo" : "primary_ammo";
		const auto* ammo = ::ammoOf( script ? limen::string::trim( script->get( key ) ) : "" );
		float damage = t.damage;
		if ( ammo ) {
			b.set( name + "ammo", limen::stl::string( ammo->kind ) );
			b.set( name + "most", (uint32_t) ::cvar( ammo->mostVar, ammo->most ) );
			if ( damage < 0.0f ) damage = ::cvar( ammo->damageVar, ammo->damage );
			b.set( name + "hurts", ammo->hurts );
			// BULLET_IMPULSE: its mass in grains (0.002285 / 16 lb, 0.454 kg each) at its speed, times 3.5 (Source's exaggeration), kg units a second
			if ( ammo->grains > 0.0f ) b.set( name + "impulse", ammo->feet * 12.0f * ( ammo->grains * 0.002285f / 16.0f * 0.454f ) * 3.5f * UNIT );
		} else b.set( name + "hurts", t.hurts );
		if ( damage > 0.0f ) b.set( name + "damage", damage );
		// its clip, and what its first holder is given beyond it (CBaseCombatCharacter::Weapon_Equip: all of a clipless one's default, a clip's extra)
		if ( !t.shares ) {
			const int32_t clip = ::number( script, which ? "clip2_size" : "clip_size", -1 );
			const int32_t given = ::number( script, which ? "default_clip2" : "default_clip", clip );
			// (a clip of no ammo is its code's own, never spent: the portal gun's clip_size 1 with primary_ammo None, which CWeaponPortalgun takes nothing from)
			if ( clip > 0 && ammo ) b.set( name + "clip", clip );
			if ( ammo && given > 0 && given > std::max<int32_t>( clip, 0 ) ) b.set( name + "brings", (uint32_t) ( clip > 0 ? given - clip : given ) );
		}
	}
	// its reload (one round's for one that loads a round at a time) and its draw, as long as their sequences
	b.set( "weapon.reload", timed( "ACT_VM_RELOAD", 1.5f ) );
	if ( weapon->single ) {
		b.set( "weapon.single", true );
		b.set( "weapon.reloadStart", lasts( "ACT_SHOTGUN_RELOAD_START" ) );
		b.set( "weapon.reloadEnd", lasts( "ACT_SHOTGUN_RELOAD_FINISH" ) );
	}
	b.set( "weapon.deploy", timed( "ACT_VM_DRAW", 0.5f ) );
	if ( const auto empty = ::soundOf( script, "empty" ); !empty.empty() ) b.set( "weapon.sounds.empty", empty );
	if ( const auto reload = ::soundOf( script, "reload" ); !reload.empty() ) b.set( "weapon.sounds.reload", reload );
}

bool ext::valve::describesCharger( const limen::stl::string& classname ) { return classname == "item_healthcharger" || classname == "item_suitcharger"; }
void ext::valve::describeCharger( Builder& b, const limen::stl::string& classname, int32_t flags ) {
	// healthkit.cpp's CNewWallHealth and item_suitcharger.cpp's CNewRecharge: a point every tenth of a second while used, its sounds
	if ( classname == "item_healthcharger" ) {
		b.set( "charger.health", ::cvar( "sk_healthcharger", 50 ) );
		b.set( "charger.sounds.start", limen::stl::string( "script:WallHealth.Start" ) );
		b.set( "charger.sounds.loop", limen::stl::string( "script:WallHealth.LoopingContinueCharge" ) );
		b.set( "charger.sounds.deny", limen::stl::string( "script:WallHealth.Deny" ) );
	} else {
		b.set( "charger.armor", ( flags & 8192 ) ? ::cvar( "sk_suitcharger_citadel", 500 ) : ::cvar( "sk_suitcharger", 75 ) );
		b.set( "charger.sounds.start", limen::stl::string( "script:SuitRecharge.Start" ) );
		b.set( "charger.sounds.loop", limen::stl::string( "script:SuitRecharge.ChargingLoop" ) );
		b.set( "charger.sounds.deny", limen::stl::string( "script:SuitRecharge.Deny" ) );
	}
	b.set( "charger.rate", 10.0f );
	b.behavior( "ChargerBehavior" );
	ext::valve::sounding( b );
}
void ext::valve::describeCrate( Builder& b, const limen::stl::string& itemClass, uint32_t count ) {
	// a wooden crate (items.cpp's CItem_ItemCrate over its model's prop data): broken by a blow or a fall, silent but for its wood
	b.set( "health.health", 5.0f ); // (a pistol round, a crowbar's blow)
	b.set( "breakable.impact", true );
	b.set( "breakable.minSpeed", 5.0f ); // (not its own settling)
	b.set( "breakable.scale", 0.1f );
	b.set( "breakable.sound", limen::stl::string( "script:Wood_Box.Break" ) );
	b.behavior( "HealthBehavior" );
	b.behavior( "BreakableBehavior" );
	ext::valve::sounding( b );
	// what it holds: made as it starts, stowed, spilt where it breaks; not given by a use
	const auto item = limen::string::lowercase( itemClass );
	if ( item.empty() || !ext::valve::describesItem( item ) ) return;
	b.set( "inventory.items", limen::stl::vector<limen::stl::string>( std::clamp<uint32_t>( count, 1, 16 ), FMT_FORMAT( "valve-item://{}.json", item ) ) );
	b.set( "inventory.gives", false );
	b.behavior( "InventoryBehavior" );
}
limen::stl::string ext::valve::itemDescription( const limen::stl::string& classname ) {
	// what the player needs, chosen as it comes out into the world: nothing of its own
	if ( classname == "item_dynamic_resupply" ) {
		Builder b;
		b.name( classname ).behavior( "ItemBehavior" ).behavior( "ResupplyBehavior" );
		b.set( "item.take", false );
		return ext::json::encode( limen::description::toJson( b.build() ) );
	}
	const auto model = ext::valve::itemModel( classname );
	if ( model.empty() || !ext::valve::describesItem( classname ) ) return "";
	Builder b;
	b.name( classname ).prefab( "ent://model.json" ).asset( "valve://" + model );
	b.set( "physics.type", "bounding box" ).set( "physics.mass", 1.0f ).set( "physics.model mass", true ).set( "physics.category", "dynamic" );
	b.set( "graph.key", "valve://" + model ).set( "graph.baking.enabled", false ); // (lit by the map's probes, as its models are: never baked)
	ext::valve::describeItem( b, classname );
	if ( classname == "weapon_portalgun" ) ext::valve::portal::describeGun( b, nullptr ); // (both its portals: Portal's own over it)
	return ext::json::encode( limen::description::toJson( b.build() ) );
}
// the guns NPC classes hold (their own code's shots: npc_turret_floor.cpp's Shoot, npc_portal_turret_floor.cpp's, npc_turret_ceiling.cpp's), fired
// from their muzzles along their aim (limen::npc::muzzle): no clip, no ammo, never taken
// a zombie's claws (npc_zombie.cpp's, npc_fastzombie.cpp's, npc_poisonzombie.cpp's: sk_zombie_dmg_one_slash 10, sk_fastzombie_dmg_slash 3,
// sk_zombie_poison_dmg_spit... its claws 20), a slash within reach as its swing plays (ACT_MELEE_ATTACK1), in no hand; "" none such
limen::stl::string ext::valve::npcClaws( const limen::stl::string& classname ) {
	// (a vortigaunt's is its zap: its beam (sk_vortigaunt_dmg_zap 25) as far as it sees, as its ACT_RANGE_ATTACK1 plays)
	struct Claws { const char* classname; float damage, reach, rate; bool zap; };
	static const Claws CLAWS[] = { { "npc_zombie", 10.0f, 55.0f, 1.3f, false }, { "npc_fastzombie", 3.0f, 55.0f, 0.4f, false }, { "npc_poisonzombie", 20.0f, 60.0f, 1.6f, false },
		{ "npc_vortigaunt", 25.0f, 1024.0f, 2.0f, true } };
	for ( const auto& claws : CLAWS ) {
		if ( classname != claws.classname ) continue;
		Builder b;
		b.name( FMT_FORMAT( "{} {}", classname, claws.zap ? "zap" : "claws" ) ).behavior( "ItemBehavior" ).behavior( "WeaponBehavior" );
		b.set( "item.take", false ).set( "item.slot", 1u );
		b.set( "weapon.primary.kind", limen::stl::string( claws.zap ? "hitscan" : "melee" ) ).set( "weapon.primary.range", claws.reach * 0.0254f ).set( "weapon.primary.damage", claws.damage );
		b.set( "weapon.primary.rate", claws.rate ).set( "weapon.primary.automatic", true ).set( "weapon.primary.hurts", (uint32_t) ( claws.zap ? limen::damage::SHOCK : limen::damage::SLASH ) );
		if ( claws.zap ) {
			b.set( "weapon.primary.tracer", limen::stl::string( "valve://materials/sprites/physbeam.vmt" ) ).set( "weapon.primary.tracers", 1u ).set( "weapon.primary.tracer width", 0.3f );
			b.set( "weapon.primary.sound", limen::stl::string( "script:NPC_Vortigaunt.Zap" ) );
		} else b.set( "weapon.activities", limen::stl::unordered_map<limen::stl::string, limen::stl::string>{ { "ACT_RANGE_ATTACK1", "ACT_MELEE_ATTACK1" } } );
		return ext::json::encode( limen::description::toJson( b.build() ) );
	}
	return "";
}
limen::stl::string ext::valve::npcGun( const limen::stl::string& classname ) {
	struct Gun { const char* classname; float damage, spread, rate; uint32_t bullets; const char* sound; const char* tracer; };
	static const Gun GUNS[] = {
		// pistol rounds (sk_npc_dmg_pistol 3), a 10 degree cone, one a tenth of a second, an AR2 tracer each
		{ "npc_turret_floor", 3.0f, 10.0f, 0.1f, 1, "script:NPC_FloorTurret.ShotSounds", "valve://materials/effects/gunshiptracer.vmt" },
		// two at once from a pair of its four barrels, 4 degrees, three times a pistol round's against the player
		{ "npc_portal_turret_floor", 9.0f, 4.0f, 0.1f, 2, "script:NPC_FloorTurret.ShotSounds", "valve://materials/effects/gunshiptracer.vmt" },
		// AR2 rounds (sk_npc_dmg_ar2 3), 5 degrees (its ShotSounds are in no script: silent, as in Half-Life 2)
		{ "npc_turret_ceiling", 3.0f, 5.0f, 0.1f, 1, "script:NPC_CeilingTurret.ShotSounds", "valve://materials/effects/gunshiptracer.vmt" },
	};
	// a rocket turret's: one rocket (rocket_turret_projectile: 550 units a second, straight on)
	if ( classname == "npc_rocket_turret" ) {
		Builder b;
		b.name( "npc_rocket_turret gun" ).behavior( "ItemBehavior" ).behavior( "WeaponBehavior" );
		b.set( "item.take", false ).set( "item.slot", 1u );
		b.set( "weapon.primary.kind", limen::stl::string( "projectile" ) ).set( "weapon.primary.projectile", limen::stl::string( "ent://valve/rocket_turret_projectile.json" ) );
		b.set( "weapon.primary.speed", 550.0f * 0.0254f ).set( "weapon.primary.rate", 0.1f ).set( "weapon.primary.sound", limen::stl::string( "script:NPC_FloorTurret.RocketFire" ) );
		return ext::json::encode( limen::description::toJson( b.build() ) );
	}
	for ( const auto& gun : GUNS ) {
		if ( classname != gun.classname ) continue;
		Builder b;
		b.name( FMT_FORMAT( "{} gun", classname ) ).behavior( "ItemBehavior" ).behavior( "WeaponBehavior" );
		b.set( "item.take", false ).set( "item.slot", 1u ); // (one with a slot is held)
		b.set( "weapon.primary.kind", limen::stl::string( "hitscan" ) );
		b.set( "weapon.primary.damage", gun.damage ).set( "weapon.primary.spread", gun.spread ).set( "weapon.primary.rate", gun.rate ).set( "weapon.primary.automatic", true );
		if ( gun.bullets > 1 ) b.set( "weapon.primary.bullets", gun.bullets );
		b.set( "weapon.primary.range", 8192.0f * 0.0254f ); // (MAX_TRACE_LENGTH, units in metres)
		b.set( "weapon.primary.sound", limen::stl::string( gun.sound ) );
		b.set( "weapon.primary.tracer", limen::stl::string( gun.tracer ) ).set( "weapon.primary.tracers", 1u ).set( "weapon.primary.tracer width", 0.2f );
		b.set( "weapon.primary.flash", 4.0f );
		limen::stl::vector<limen::stl::string> flashes;
		for ( int i = 1; i <= 4; ++i ) flashes.emplace_back( FMT_FORMAT( "valve://materials/effects/muzzleflash{}.vmt", i ) );
		b.set( "weapon.primary.muzzle.images", flashes ).set( "weapon.primary.muzzle.size", 0.1f );
		b.set( "weapon.primary.decals", ::shotDecals() );
		return ext::json::encode( limen::description::toJson( b.build() ) );
	}
	return "";
}
namespace {
	// valve-item://<class>.json: an item of Source's as a description; valve-item://gun/<class>.json: an NPC class's gun; claws/<class>.json its claws
	limen::stl::string classOf( const limen::stl::string& path ) {
		auto name = limen::string::lowercase( path );
		while ( !name.empty() && name.front() == '/' ) name.erase( name.begin() );
		if ( name.ends_with( ".json" ) ) name.resize( name.size() - 5 );
		return name;
	}
	limen::stl::string descriptionOf( const limen::stl::string& name ) {
		if ( name.starts_with( "claws/" ) ) return ext::valve::npcClaws( name.substr( 6 ) );
		return name.starts_with( "gun/" ) ? ext::valve::npcGun( name.substr( 4 ) ) : ext::valve::itemDescription( name );
	}
	bool itemExists( pod::Mount&, const limen::stl::string& path ) {
		const auto name = ::classOf( path );
		if ( name.starts_with( "claws/" ) ) return !ext::valve::npcClaws( name.substr( 6 ) ).empty();
		if ( name.starts_with( "gun/" ) ) return !ext::valve::npcGun( name.substr( 4 ) ).empty();
		return ext::valve::describesItem( name ) && ( name == "item_dynamic_resupply" || !ext::valve::itemModel( name ).empty() );
	}
	bool itemRead( pod::Mount&, const limen::stl::string& path, limen::stl::vector<uint8_t>& out ) {
		const auto text = ::descriptionOf( ::classOf( path ) );
		out.assign( text.begin(), text.end() );
		return !text.empty();
	}
	size_t itemSize( pod::Mount&, const limen::stl::string& path ) { return ::descriptionOf( ::classOf( path ) ).size(); }
	size_t itemTime( pod::Mount&, const limen::stl::string& ) { return 0; }
}
// Half-Life 2's weapons, ammo and kits in the spawn menu's Weapons (limen::inventory::offer), as valve-item://<class>.json makes them; listed as asked, so
// the weapons' names are their scripts' (where a game mounts them)
static limen::init::Registration valveOffers( []{
	limen::inventory::offer( "Half-Life 2", []{
		limen::stl::vector<limen::inventory::Offer> out;
		const auto as = []( const limen::stl::string& classname ) { return FMT_FORMAT( "valve-item://{}.json", classname ); };
		for ( const auto& weapon : ::WEAPONS ) {
			const auto* script = ::scriptOf( weapon.classname );
			const auto printed = script ? ext::valve::localized( script->get( "printname" ) ) : limen::stl::string();
			out.push_back( { "Half-Life 2", printed.empty() ? ::nameOf( weapon.classname ) : printed, as( weapon.classname ) } );
		}
		for ( const auto& box : ::BOXES ) if ( !box.alias ) {
			const auto* ammo = ::ammoOf( box.kind );
			out.push_back( { "Half-Life 2", FMT_FORMAT( "{} ({})", ammo ? ammo->name : box.kind, box.count ), as( box.classname ) } );
		}
		for ( const auto& kit : ::KITS ) out.push_back( { "Half-Life 2", kit.name, as( kit.classname ) } );
		return out;
	} );
}, []{ limen::inventory::unoffer( "Half-Life 2" ); } );
limen::vfs::Mount ext::valve::mountItems() {
	pod::Mount mount;
	mount.prefix = "valve-item://";
	mount.priority = 10;
	mount.exists = ::itemExists;
	mount.read = ::itemRead;
	mount.size = ::itemSize;
	mount.mtime = ::itemTime;
	return limen::vfs::mount( mount );
}
#endif
