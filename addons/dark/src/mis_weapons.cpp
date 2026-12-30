// System Shock 2's weapons and ammo: a gun's settings (BaseGunDesc), the projectile each fires (its Projectile links: by ammo and setting), what it
// does (its stimuli's intensities, arSrcDesc), the ammo it is fed from (its Clip links) and how many a clip is (StackCount); a melee weapon's
// stimulus; the hand model seen from the eye (PlayerGunDesc)
#if LIMEN_USE_LGS
#include <mutex>
#include <cstring>
#include <cmath>
#include "mis_internal.h"
#include <limen/utils/string/ext.h>
#include <limen/engine/description/description.h>
#include <limen/engine/damage/damage.h>
#include <limen/ext/json/json.h>
#include <limen/ext/lgs/bin.h>
#include <limen/ext/lgs/pcx.h>
#include <limen/utils/io/file.h>

#include <algorithm>
#include <climits>

namespace {
	// what an object stands for: itself, then its donors depth first (archetypes, metaproperties), each once
	limen::stl::vector<int32_t> lineOf( const impl::DarkContext& ctx, int32_t id ) {
		limen::stl::vector<int32_t> line;
		const auto walk = [&]( const auto& walk, int32_t at, int depth ) -> void {
			if ( depth > 64 || std::find( line.begin(), line.end(), at ) != line.end() ) return;
			line.emplace_back( at );
			for ( const auto& donor : ctx.donors( at ) ) walk( walk, donor.id, depth + 1 );
		};
		walk( walk, id, 0 );
		return line;
	}
	void indexLinks( impl::DarkContext& ctx ) {
		auto& w = ctx.weaponLinks;
		if ( w.built ) return;
		w.built = true;
		uint16_t projectile = 0, clip = 0, source = 0, corpse = 0, flash = 0, receptron = 0, particles = 0, ranged = 0, shot = 0, swing = 0, patrol = 0, heading = 0, watch = 0, appears = 0;
		for ( const auto& [ id, name ] : ctx.linkFlavorNames ) {
			if ( name == "Projectile" ) projectile = id;
			else if ( name == "Clip" ) clip = id;
			else if ( name == "arSrcDesc" ) source = id;
			else if ( name == "Corpse" ) corpse = id;
			else if ( name == "GunFlash" ) flash = id;
			else if ( name == "Receptron" ) receptron = id;
			else if ( name == "ParticleAttachement" ) particles = id; // (the game's spelling)
			else if ( name == "AIRangedWeapon" ) ranged = id;
			else if ( name == "AIProjectile" ) shot = id;
			else if ( name == "Weapon" ) swing = id;
			else if ( name == "AIPatrol" ) patrol = id;
			else if ( name == "AICurrentPatrol" ) heading = id;
			else if ( name == "AIWatchObj" ) watch = id;
			else if ( name == "ApparStart" ) appears = id;
		}
		for ( const auto& link : ctx.links ) {
			if ( projectile && link.flavor == projectile ) w.projectiles[link.sourceId].emplace_back( link );
			else if ( source && link.flavor == source ) w.stimuli[link.sourceId].emplace_back( link );
			else if ( clip && link.flavor == clip ) { w.clips[link.sourceId].emplace_back( link.destId ); w.fed[link.destId].emplace_back( link.sourceId ); }
			else if ( corpse && link.flavor == corpse ) w.corpses[link.sourceId].emplace_back( link.destId );
			else if ( flash && link.flavor == flash ) w.flashes[link.sourceId].emplace_back( link );
			else if ( receptron && link.flavor == receptron ) w.receptrons[link.sourceId].emplace_back( link );
			else if ( particles && link.flavor == particles ) w.particles[link.destId].emplace_back( link.sourceId );
			else if ( ranged && link.flavor == ranged ) w.ranged[link.sourceId].emplace_back( link.destId );
			else if ( shot && link.flavor == shot ) w.shots[link.sourceId].emplace_back( link );
			else if ( swing && link.flavor == swing ) w.swings[link.sourceId].emplace_back( link.destId );
			else if ( patrol && link.flavor == patrol ) w.patrols[link.sourceId].emplace_back( link.destId );
			else if ( heading && link.flavor == heading ) w.heading[link.sourceId].emplace_back( link.destId );
			else if ( watch && link.flavor == watch ) w.watches[link.sourceId].emplace_back( link );
			else if ( appears && link.flavor == appears ) w.apparitions[link.sourceId].emplace_back( link.destId );
		}
		for ( auto* links : { &w.projectiles, &w.stimuli } ) for ( auto& [ id, list ] : *links ) std::sort( list.begin(), list.end(), []( const impl::DarkLinkData& a, const impl::DarkLinkData& b ) { return a.id < b.id; } );
		for ( auto& [ id, list ] : w.fed ) std::sort( list.begin(), list.end() );
	}
	// what an object's particles look like (its own group, else those attached to it, ParticleAttachement): the one most seen, a bitmap's (a scaled
	// one, its frames) over a disk's; as one sprite of their picture, as wide as they spread (the game's units), their colour (a palette index) and
	// alpha. false none (pgroup.c draws them one by one: here one picture stands for the cloud)
	struct Particles { limen::stl::string image; float size = 0.0f; pod::Vector4f color = { 1, 1, 1, 1 }; };
	bool particlesOf( impl::DarkContext& ctx, int32_t id, Particles& out ) {
		limen::stl::vector<int32_t> groups;
		if ( ctx.properties.particleGroup.count( id ) ) groups.emplace_back( id );
		if ( auto it = ctx.weaponLinks.particles.find( id ); it != ctx.weaponLinks.particles.end() ) groups.insert( groups.end(), it->second.begin(), it->second.end() );
		const impl::PropertyParticleGroup* best = nullptr;
		float bestScore = 0.0f;
		for ( const int32_t group : groups ) {
			const auto found = ctx.properties.particleGroup.find( group );
			if ( found == ctx.properties.particleGroup.end() ) continue;
			const auto& g = found->second;
			const bool bitmap = g.render == 5 && g.bitmap[0];
			if ( !bitmap && g.render != 4 && g.render != 2 ) continue; // (pixels: too small to stand for it)
			const float across = std::max( g.size, 2.0f * g.fixedScale + g.size );
			const float score = across * ( bitmap ? 4.0f : 1.0f ) * ( 0.25f + g.color[3] / 255.0f );
			if ( score > bestScore ) { bestScore = score; best = &g; }
		}
		if ( !best ) return false;
		const auto& g = *best;
		out.size = std::max( g.size, 2.0f * g.fixedScale + g.size ) * impl::darkToMeters;
		const float alpha = g.color[3] > 0 ? g.color[3] / 255.0f : 1.0f;
		if ( g.render == 5 && g.bitmap[0] ) {
			out.image = "OBJ://" + limen::string::lowercase( limen::stl::string( g.bitmap, strnlen( g.bitmap, sizeof( g.bitmap ) ) ) ) + ".pcx#frames";
			out.color = { 1, 1, 1, alpha };
			return true;
		}
		// a disk of one colour: the game's palette's (SHOCKPAL), the engine's soft disk
		out.color = impl::paletteColor( g.color[0], alpha );
		out.image = "effect://disk";
		return true;
	}
	// a map's entry for the first of the line that has one, NULL none
	template<typename T> const T* firstOf( const limen::stl::vector<int32_t>& line, const limen::stl::unordered_map<int32_t, T>& map ) {
		for ( const int32_t id : line ) if ( auto it = map.find( id ); it != map.end() ) return &it->second;
		return NULL;
	}
	// what it does: its first stimulus' intensity, 0 none; its radius in the game's units, 0 none (`radius`)
	float intensityOf( const impl::DarkContext& ctx, int32_t id, float* radius = NULL ) {
		const auto* stimuli = ::firstOf( ::lineOf( ctx, id ), ctx.weaponLinks.stimuli );
		if ( radius ) *radius = 0.0f;
		if ( !stimuli ) return 0.0f;
		for ( const auto& link : *stimuli ) if ( auto it = ctx.stimIntensity.find( link.id ); it != ctx.stimIntensity.end() ) {
			if ( radius ) if ( auto r = ctx.stimRadius.find( link.id ); r != ctx.stimRadius.end() ) *radius = r->second;
			return it->second;
		}
		return 0.0f;
	}
	// a stimulus' kind: its first stimulus' archetype's damage kind
	uint32_t hurtsOf( const impl::DarkContext& ctx, int32_t id ) {
		const auto* stimuli = ::firstOf( ::lineOf( ctx, id ), ctx.weaponLinks.stimuli );
		return stimuli && !stimuli->empty() ? impl::damageKindOf( ctx, stimuli->front().destId ) : 0;
	}
	// what it leaves where it ends (its Corpse: a grenade's explosion), 0 none
	int32_t corpseOf( const impl::DarkContext& ctx, int32_t id ) {
		const auto* corpses = ::firstOf( ::lineOf( ctx, id ), ctx.weaponLinks.corpses );
		return corpses && !corpses->empty() ? corpses->front() : 0;
	}
	// its own name, else its archetype's
	// its name as the game shows it (objshort.str, by its archetype's name: Electro Shock's "Laser rapier"), else its archetype's
	limen::stl::string nameOf( const impl::DarkContext& ctx, int32_t id ) {
		limen::stl::string name;
		if ( auto it = ctx.archetypes.find( id ); it != ctx.archetypes.end() && !it->second.empty() ) name = it->second;
		else name = ctx.archetypeName( id );
		auto key = limen::string::lowercase( name );
		std::replace( key.begin(), key.end(), ' ', '_' );
		if ( auto shown = ctx.shortNames.find( key ); shown != ctx.shortNames.end() && !shown->second.empty() ) return shown->second;
		return name;
	}
	int32_t stackOf( const impl::DarkContext& ctx, int32_t id ) {
		int32_t count = 1;
		ctx.findInheritedProperty( id, ctx.properties.stackCount, count );
		return count;
	}
	// an ammo's kind: what it stacks with (CombineType), else of those fed into the same projectiles (a clip and a small one), the name of the one
	// with the most rounds
	limen::stl::string kindOf( const impl::DarkContext& ctx, int32_t ammo ) {
		if ( limen::stl::string combine; ctx.findInheritedProperty( ammo, ctx.properties.combineType, combine ) && !combine.empty() ) return combine;
		const auto& fed = ctx.weaponLinks.fed;
		const auto& into = fed.at( ammo );
		int32_t best = ammo, most = ::stackOf( ctx, ammo );
		for ( const auto& [ other, list ] : fed ) {
			if ( other == ammo || list != into ) continue;
			const int32_t count = ::stackOf( ctx, other );
			if ( count > most || ( count == most && ::nameOf( ctx, other ) < ::nameOf( ctx, best ) ) ) { best = other; most = count; }
		}
		return ::nameOf( ctx, best );
	}
}

uint32_t impl::damageKindOf( const impl::DarkContext& ctx, int32_t stimulus ) {
	// System Shock 2's stimuli by name (its gamesys' Stimulus archetypes)
	static const std::pair<const char*, uint32_t> KINDS[] = {
		{ "Standard Impact", limen::damage::BULLET }, { "Armor Piercing Impact", limen::damage::PIERCE }, { "High Explosive", limen::damage::BLAST },
		{ "Energy Stim", limen::damage::ENERGY }, { "Droid Fusion", limen::damage::ENERGY }, { "EMP", limen::damage::EMP }, { "Electricity", limen::damage::SHOCK },
		{ "Incendiary", limen::damage::BURN }, { "Cold", limen::damage::COLD }, { "WeaponBash", limen::damage::CLUB }, { "BashStim", limen::damage::CLUB },
		{ "Anti-Human", limen::damage::POISON }, { "Venom", limen::damage::POISON }, { "Anti-Annelid", limen::damage::ACID }, { "Psi Stim", limen::damage::PSI },
		{ "Radiation", limen::damage::RADIATION },
	};
	const auto name = ::nameOf( ctx, stimulus );
	for ( const auto& [ known, kind ] : KINDS ) if ( name == known ) return kind;
	return 0;
}

void impl::bindWeapon( impl::DarkContext& ctx, int32_t objectID, ext::lgs::DarkObject& object ) {
	::indexLinks( ctx );
	const auto line = ::lineOf( ctx, objectID );
	const auto& w = ctx.weaponLinks;
	// what can be hurt: its hit points (an AI's: creatures, robots, turrets, cameras; or what leaves something as it dies: an annelid egg its gore, a
	// barrel its blast), what it takes of each kind (its vulnerability's "damage" receptrons)
	// or a thing placed in the mission with hit points, not to be picked up nor a body (a breakable window, a duct's grate, a wall console): broken,
	// it is gone
	const bool placed = objectID > 0 && !( object.frob & 1 ) && !ctx.creatures.count( objectID );
	if ( int32_t points = 0; ( !object.ai.empty() || ::firstOf( line, w.corpses ) || placed ) && ctx.findInheritedProperty( objectID, ctx.properties.hitPoints, points ) && points > 0 ) {
		auto& vitals = object.vitals.emplace();
		vitals.health = (float) points;
		vitals.breaks = object.ai.empty();
		// along its whole line, the nearest's of each kind (its own, then its archetypes' and metaproperties': Stasis Vulnerability has none of damage)
		for ( const int32_t id : line ) if ( auto it = w.receptrons.find( id ); it != w.receptrons.end() ) for ( const auto& link : it->second ) {
			const auto coeff = ctx.receptronDamage.find( link.id );
			const auto kind = limen::damage::nameOf( impl::damageKindOf( ctx, link.destId ) );
			if ( coeff == ctx.receptronDamage.end() || kind.empty() || coeff->second < 0.0f || vitals.takes.count( kind ) ) continue;
			vitals.takes[kind] = coeff->second;
		}
		// what it leaves as it dies (a robot its explosion, a turret its wreck): its line's nearest Corpse links
		if ( const auto* corpses = ::firstOf( line, w.corpses ) ) vitals.corpses = *corpses;
	}
	// what stacks: ammo (what a projectile is fed from) by its kind, else what has a StackCount by what it stacks with
	for ( const int32_t id : line ) if ( w.fed.count( id ) ) { object.stack = ext::lgs::DarkObject::Stack{ ::kindOf( ctx, id ), ::stackOf( ctx, objectID ) }; break; }
	int32_t count = 0;
	limen::stl::string combine;
	if ( !object.stack && ctx.findInheritedProperty( objectID, ctx.properties.stackCount, count ) && ctx.findInheritedProperty( objectID, ctx.properties.combineType, combine ) && !combine.empty() )
		object.stack = ext::lgs::DarkObject::Stack{ combine, count };

	impl::PropertyBaseGunDesc gun{};
	int32_t melee = 0;
	const bool gunned = ctx.findInheritedProperty( objectID, ctx.properties.baseGunDesc, gun );
	const bool swung = ctx.findInheritedProperty( objectID, ctx.properties.meleeType, melee );
	if ( !gunned && !swung ) return;
	ext::lgs::DarkObject::Weapon weapon;
	ctx.findInheritedProperty( objectID, ctx.properties.weaponType, weapon.type );
	impl::PropertyPlayerGun hand{};
	impl::PropertyGunKick kick{};
	const bool kicked = ctx.findInheritedProperty( objectID, ctx.properties.gunKick, kick );
	if ( ctx.findInheritedProperty( objectID, ctx.properties.playerGun, hand ) ) {
		const limen::stl::string model( hand.hand, strnlen( hand.hand, sizeof( hand.hand ) ) );
		if ( !model.empty() ) weapon.hand = "OBJ://" + limen::string::lowercase( model ) + ".bin";
		weapon.offset = pod::Vector3f{ -hand.offset[1], hand.offset[2], hand.offset[0] } * impl::darkToMeters; // (the game's forward, left, up)
	}
	// its flash: a GunFlash that is not a shell (flags 1), on its hand model's vhot, its picture its model's texture (a quad: ASSFLASH.PCX)
	if ( !weapon.hand.empty() ) if ( const auto* flashes = ::firstOf( line, w.flashes ) ) for ( const auto& link : *flashes ) {
		const auto data = ctx.gunFlashLinks.find( link.id );
		if ( data == ctx.gunFlashLinks.end() || ( data->second.flags & 1 ) ) continue;
		ext::lgs::BinInfo held, flash;
		if ( ext::lgs::binInfo( weapon.hand, held ) ) for ( const auto& [ id, at ] : held.vhots ) if ( (int32_t) id == data->second.vhot ) { weapon.muzzle = at; weapon.muzzled = true; }
		limen::stl::string model;
		if ( ctx.findInheritedProperty( link.destId, ctx.modelNames, model ) && ext::lgs::binInfo( "OBJ://" + limen::string::lowercase( model ) + ".bin", flash ) && !flash.materials.empty() ) {
			const auto texture = ctx.fileDatabase.find( limen::string::lowercase( flash.materials.front() ) );
			if ( texture != ctx.fileDatabase.end() ) {
				weapon.flash = texture->second;
				const pod::Vector3f size = flash.max - flash.min;
				weapon.flashSize = std::max( { size.x, size.y, size.z } );
			}
		}
		break;
	}
	if ( swung && !gunned ) {
		weapon.melee = true;
		// its arm in hand: its limb model (the wrench's wrench_h), else the melee arm's own (shkmelab.cpp's armsw2), at the eye as the game's arm is
		limen::stl::string limb;
		if ( !ctx.findInheritedProperty( objectID, ctx.properties.limbModel, limb ) || limb.empty() ) limb = "armsw2";
		if ( weapon.hand.empty() ) weapon.hand = "OBJ://" + limen::string::lowercase( limb ) + ".bin";
		// where the arm is from the eye and how it is turned: its ready schema's archetype's MotPlyrLimbOff (mschutil.cpp, plyrvmot.cpp BaseMotion: the eye's
		// place and turn, then these in its axes). Turned in the game's axes, made ours: each of its turns about the axis ours swaps it to, the other way
		const int32_t schema = ctx.motions.schema( impl::actorOfCreature( 1 ), "PlyrMelee 0" );
		if ( schema >= 0 && schema < (int32_t) ctx.motions.archetypes.size() ) {
			const int32_t named = ctx.motions.archetypes[schema];
			const limen::stl::string archetype = named >= 0 && named < (int32_t) ctx.motions.named.size() ? ctx.motions.named[named] : "";
			impl::PropertyLimbOffsets offsets{};
			for ( const auto& [ id, name ] : ctx.archetypes ) {
				if ( archetype.empty() || limen::string::lowercase( name ) != archetype || !ctx.findInheritedProperty( id, ctx.properties.limbOffsets, offsets ) ) continue;
				weapon.offset = pod::Vector3f{ -offsets.position[1], offsets.position[2], offsets.position[0] } * impl::darkToMeters; // (forward, left, up)
				const float rad = 3.14159265358979f / 180.0f;
				weapon.turn = limen::quaternion::multiply( limen::quaternion::multiply(
					limen::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, -offsets.degrees[2] * rad ),
					limen::quaternion::axisAngle( pod::Vector3f{ 0, 0, 1 }, -offsets.degrees[1] * rad ) ),
					limen::quaternion::axisAngle( pod::Vector3f{ 1, 0, 0 }, -offsets.degrees[0] * rad ) );
				LIMEN_MSG_DEBUG_IN( Asset, "{}: its arm {} from the eye {} {} {}, turned {} {} {} (its schema's {})", objectID, weapon.hand, weapon.offset.x, weapon.offset.y, weapon.offset.z, offsets.degrees[0], offsets.degrees[1], offsets.degrees[2], archetype );
				break;
			}
		}
		// its swing: where in it the weapon strikes, and how long it is
		limen::stl::string swing;
		impl::MotionClip motion;
		if ( ctx.motions.find( impl::actorOfCreature( 1 ), "PlyrMelee 2, PlyrMeleeSwing 1, Direction 1", swing, 1 ) && impl::readClip( swing, motion ) && motion.fps > 0.0f ) {
			weapon.swing = (float) motion.frames / motion.fps;
			if ( const int32_t frame = motion.frameOf( 0x1000 ); frame >= 0 ) weapon.strike = (float) frame / motion.fps;
		}
		weapon.damage = ::intensityOf( ctx, objectID );
		object.weapon = std::move( weapon );
		return;
	}
	// each setting in use: the projectile of its first ammo (its order 1) for it, else for any setting
	const auto* projectiles = ::firstOf( line, w.projectiles );
	for ( int32_t s = 0; s < 2 && projectiles; ++s ) {
		const auto& g = gun.settings[s];
		if ( g.clip == 0 && g.burst == 0 ) break;
		const impl::DarkLinkData* fired = NULL;
		int32_t order = INT_MAX;
		for ( const auto& link : *projectiles ) {
			const auto it = ctx.projectileLinks.find( link.id );
			if ( it == ctx.projectileLinks.end() || ( it->second.setting != s && it->second.setting != -1 ) || it->second.order >= order ) continue;
			order = it->second.order;
			fired = &link;
		}
		if ( !fired ) break;
		ext::lgs::DarkObject::Weapon::Setting setting;
		setting.burst = g.burst;
		setting.clip = std::max<int32_t>( 0, g.clip );
		setting.uses = std::max<int32_t>( 1, g.ammoUsage );
		uint16_t spray = 1;
		if ( ctx.findInheritedProperty( fired->destId, ctx.properties.spray, spray ) ) setting.pellets = std::max<int32_t>( 1, spray );
		const float intensity = ::intensityOf( ctx, fired->destId );
		setting.damage = intensity * g.stim;
		setting.hits = intensity > 0.0f;
		setting.rate = g.shotInterval * 0.001f;
		setting.held = g.burstInterval * 0.001f;
		setting.reload = g.reload * 0.001f;
		setting.hurts = ::hurtsOf( ctx, fired->destId );
		ctx.findInheritedProperty( fired->destId, ctx.properties.classTag, setting.tags );
		// its other ammo: the gun's projectiles for the setting by their order after the first, each its clip's kind and its damage (its pellets')
		if ( !::corpseOf( ctx, fired->destId ) ) {
			limen::stl::vector<std::pair<int32_t, const impl::DarkLinkData*>> others;
			for ( const auto& link : *projectiles ) {
				const auto it = ctx.projectileLinks.find( link.id );
				if ( it == ctx.projectileLinks.end() || ( it->second.setting != s && it->second.setting != -1 ) || it->second.order <= order ) continue;
				others.emplace_back( it->second.order, &link );
			}
			std::sort( others.begin(), others.end(), []( const auto& a, const auto& b ) { return a.first < b.first; } );
			for ( const auto& [ rank, link ] : others ) {
				const auto* clips = ::firstOf( ::lineOf( ctx, link->destId ), w.clips );
				const float hurts = ::intensityOf( ctx, link->destId );
				if ( !clips || clips->empty() || hurts <= 0.0f || ::corpseOf( ctx, link->destId ) ) continue;
				uint16_t pellets = 1;
				ctx.findInheritedProperty( link->destId, ctx.properties.spray, pellets );
				const auto kind = ::kindOf( ctx, clips->front() );
				if ( std::find( setting.alternates.begin(), setting.alternates.end(), kind ) != setting.alternates.end() ) continue;
				setting.alternates.emplace_back( kind );
				setting.alternateHurts.emplace_back( ::hurtsOf( ctx, link->destId ) );
				setting.alternateDamage.emplace_back( hurts * g.stim * std::max<float>( 1.0f, pellets ) / (float) std::max<int32_t>( 1, setting.pellets ) );
			}
		}
		// one that is seen flies (a model: a laser bolt, a grenade), or that leaves a corpse (an energy shot's blast): launched at its speed times the
		// setting's; a bullet, which is neither, strikes where it is aimed
		limen::stl::string shape;
		ext::lgs::BinInfo seen;
		::Particles particles;
		const bool shown = ( ctx.findInheritedProperty( fired->destId, ctx.modelNames, shape ) && !shape.empty() && limen::string::lowercase( shape ) != "fx_particle" && ext::lgs::binInfo( "OBJ://" + limen::string::lowercase( shape ) + ".bin", seen ) ) || ::particlesOf( ctx, fired->destId, particles );
		if ( shown || ::corpseOf( ctx, fired->destId ) ) {
			pod::Vector3f velocity = {};
			ctx.findInheritedProperty( fired->destId, ctx.properties.initialVelocity, velocity );
			setting.projectile = fired->destId;
			setting.speed = std::abs( velocity.x ) * ( g.speed > 0.0f ? g.speed : 1.0f ) * impl::darkToMeters;
		}
		// its jolt: shkplgun.cpp's CalcKickAngle, a half to all of it, one way where the gun's flags say one (jolt up 0x10, down 0x20, left 0x40,
		// right 0x80), either where both; the game's angles are 65536 a turn, a heading's left
		if ( kicked ) {
			const auto& k = kick.settings[s];
			const auto range = []( float theta, uint32_t flags, float& lo, float& hi ) {
				const bool one = flags & 1, other = flags & 2;
				lo = hi = 0.0f;
				if ( one && other ) { lo = -theta; hi = theta; }
				else if ( one ) { lo = 0.5f * theta; hi = theta; }
				else if ( other ) { lo = -theta; hi = -0.5f * theta; }
			};
			constexpr float DEGREES = 360.0f / 65536.0f;
			float left[2];
			range( std::abs( (float) k.joltPitch ) * DEGREES, hand.flags >> 4, setting.joltMin.x, setting.joltMax.x );
			range( std::abs( (float) k.joltHeading ) * DEGREES, hand.flags >> 6, left[0], left[1] );
			setting.joltMin.y = -left[1]; setting.joltMax.y = -left[0];
		}
		if ( const auto* clips = ::firstOf( ::lineOf( ctx, fired->destId ), w.clips ); clips && !clips->empty() ) setting.ammo = ::kindOf( ctx, clips->front() );
		weapon.settings.emplace_back( std::move( setting ) );
	}
	if ( !weapon.settings.empty() ) object.weapon = std::move( weapon );
}

limen::stl::string impl::projectileDescription( impl::DarkContext& ctx, int32_t id ) {
	::indexLinks( ctx );
	const int32_t corpse = ::corpseOf( ctx, id );
	float radius = 0.0f, ownRadius = 0.0f;
	const float blast = corpse ? ::intensityOf( ctx, corpse, &radius ) : 0.0f;
	const float hit = ::intensityOf( ctx, id, &ownRadius );
	if ( blast <= 0.0f && hit <= 0.0f ) return "";
	limen::description::Builder b;
	b.name( ::nameOf( ctx, id ) );
	// its model, as the game draws it; its nose (the game's +x, as its hand models': classes.cpp) where it flies, ahead of the eye that sends it
	// (fx_particle, the game's model of what is drawn as particles, is no file)
	limen::stl::string model;
	ext::lgs::BinInfo modelled;
	if ( ctx.findInheritedProperty( id, ctx.modelNames, model ) && !model.empty() && limen::string::lowercase( model ) != "fx_particle" && ext::lgs::binInfo( "OBJ://" + limen::string::lowercase( model ) + ".bin", modelled ) ) {
		const auto file = "OBJ://" + limen::string::lowercase( model ) + ".bin";
		b.asset( file ).set( "graph.key", file );
		b.orientation( limen::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, -1.5707963f ) );
	}
	// its particles, as one picture on it as it flies (an EMP shot's, a fusion shot's: their model is none, the game's fx_particle)
	::Particles particles;
	if ( ::particlesOf( ctx, id, particles ) ) {
		b.behavior( "SpriteBehavior" );
		b.set( "sprite.image", particles.image );
		b.set( "sprite.size", particles.size );
		b.set( "sprite.color", particles.color );
		b.set( "sprite.fps", 10.0f );
	}
	// a sphere of its radius (PhysDims), its mass, its gravity's share (PhysAttr, hundredths), its bounce (elasticity) where it bounces
	impl::PropertyPhysDims dims{};
	impl::PropertyPhysAttr attr{};
	ctx.findInheritedProperty( id, ctx.properties.physDims, dims );
	const bool attributed = ctx.findInheritedProperty( id, ctx.properties.physAttr, attr );
	int32_t collision = 0;
	ctx.findInheritedProperty( id, ctx.properties.collision, collision );
	b.set( "physics.type", limen::stl::string( "sphere" ) );
	b.set( "physics.radius", std::max( 0.02f, dims.radius[0] * impl::darkToMeters ) );
	b.set( "physics.mass", attributed && attr.mass > 0.0f ? attr.mass : 1.0f );
	b.set( "physics.gravity", pod::Vector3f{ 0.0f, attributed ? -impl::darkGravity * attr.gravity : 0.0f, 0.0f } );
	if ( collision & 1 ) b.set( "physics.restitution", attributed ? attr.elasticity : 0.5f );
	b.set( "physics.inertia", false );
	b.behavior( "ExplosiveBehavior" );
	// its blast where it ends: as it hits (slain, collision 4), else as its delete tweq runs out; or none, what it hits struck
	if ( blast > 0.0f ) {
		b.set( "explosive.damage", blast );
		if ( const uint32_t kind = ::hurtsOf( ctx, corpse ) ) b.set( "explosive.kind", kind );
		b.set( "explosive.radius", radius * impl::darkToMeters );
		b.set( "explosive.flash", 100.0f );
	} else b.set( "explosive.damage", 0.0f );
	impl::PropertyTweqDelete tweq{};
	if ( collision & 4 ) b.set( "explosive.contact", true );
	else if ( ctx.findInheritedProperty( id, ctx.properties.tweqDelete, tweq ) && tweq.rate > 0 ) b.set( "explosive.fuse", tweq.rate * 0.001f );
	if ( hit > 0.0f ) {
		b.set( "explosive.strike.damage", hit );
		if ( const uint32_t kind = ::hurtsOf( ctx, id ) ) b.set( "explosive.strike.kind", kind );
		b.set( "explosive.contact", true );
	}
	limen::stl::string tags;
	if ( corpse && ctx.findInheritedProperty( corpse, ctx.properties.classTag, tags ) && !tags.empty() ) b.set( "explosive.sound", "tags:" + tags + ", Event Create" ); // (exp_std: Event Create, ExplosionType ExpStd)
	return ext::json::encode( limen::description::toJson( b.build() ) );
}

limen::stl::string impl::corpseDescription( impl::DarkContext& ctx, int32_t id ) {
	::indexLinks( ctx );
	// one that is nothing itself and sends out one thing once (a Delayed Explosion: DebrisExp, 75 ms on): that one, that much later
	float delay = 0.0f;
	limen::stl::string model;
	for ( int32_t hop = 0; hop < 4; ++hop ) {
		impl::PropertyTweqEmit emit{};
		if ( ctx.findInheritedProperty( id, ctx.modelNames, model ) && !model.empty() ) break;
		if ( !ctx.findInheritedProperty( id, ctx.properties.tweqEmit, emit ) ) break;
		// one that sends out several (an Egg Goo Emitter: four Goo Projectiles, a tenth of a second apart): a launcher of them, each at its
		// emittee's launch speed (PhysInitVel's forward) along where it faces
		if ( emit.frames > 1 && hop == 0 ) {
			const limen::stl::string emittee( emit.emittee, strnlen( emit.emittee, sizeof( emit.emittee ) ) );
			int32_t sent = 0;
			for ( const auto& [ other, named ] : ctx.archetypes ) if ( other < 0 && named == emittee ) { sent = other; break; }
			if ( !sent ) return "";
			pod::Vector3f launched = {};
			ctx.findInheritedProperty( sent, ctx.properties.initialVelocity, launched );
			limen::description::Builder b;
			b.name( ::nameOf( ctx, id ) ).behavior( "LauncherBehavior" );
			b.set( "launcher.what", FMT_FORMAT( "dark-object://{}.json", sent ) ).set( "launcher.count", (uint32_t) std::min( emit.frames, 64 ) );
			b.set( "launcher.every", std::max( 0.0f, emit.base.rate * 0.001f ) ).set( "launcher.speed", std::max( 0.0f, launched.x ) * impl::darkToMeters );
			b.set( "launcher.respawn", -1.0f ).set( "launcher.on", true );
			return ext::json::encode( limen::description::toJson( b.build() ) );
		}
		if ( emit.frames != 1 ) break;
		const limen::stl::string emittee( emit.emittee, strnlen( emit.emittee, sizeof( emit.emittee ) ) );
		int32_t next = 0;
		for ( const auto& [ other, named ] : ctx.archetypes ) if ( other < 0 && named == emittee ) { next = other; break; }
		if ( !next ) break;
		delay += emit.base.rate * 0.001f;
		id = next;
	}
	if ( model.empty() ) return "";
	model = limen::string::lowercase( model );
	limen::description::Builder b;
	b.name( ::nameOf( ctx, id ) );
	// a cloud of particles (an annelid egg's yellow gas, fx_particle): a puff of its picture, its colour, a second and a half, what its stimulus hurts
	if ( ::Particles particles; model == "fx_particle" && ::particlesOf( ctx, id, particles ) ) {
		float radius = 0.0f;
		const float damage = ::intensityOf( ctx, id, &radius );
		b.behavior( "ExplosiveBehavior" );
		b.set( "explosive.damage", damage );
		if ( const uint32_t kind = ::hurtsOf( ctx, id ) ) b.set( "explosive.kind", kind );
		b.set( "explosive.radius", std::max( radius * impl::darkToMeters, 1.0f ) );
		b.set( "explosive.fuse", std::max( 0.01f, delay ) );
		b.set( "explosive.gone", true );
		b.set( "explosive.flash", 0.0f );
		b.set( "explosive.sprite.image", particles.image );
		b.set( "explosive.sprite.size", std::max( particles.size * 8.0f, 1.0f ) );
		b.set( "explosive.sprite.seconds", 1.5f );
		b.set( "explosive.sprite.color", particles.color );
		if ( limen::stl::string tags; ctx.findInheritedProperty( id, ctx.properties.classTag, tags ) && !tags.empty() ) b.set( "explosive.sound", "tags:" + tags + ", Event Create" );
		return ext::json::encode( limen::description::toJson( b.build() ) );
	}
	// a bitmap animation (an explosion): it goes off as it is made, its frames over its seconds (16 texels a foot, as its scale tweq grows it: objshape.cpp),
	// its sound, its stimulus' damage; then it is gone
	size_t frames = 0;
	pod::Vector2ui pixels = {};
	if ( ext::lgs::frameInfo( "OBJ://" + model + ".pcx", frames, pixels ) ) {
		impl::PropertyFrameAnimation animation{};
		impl::PropertyTweqScale scale{};
		const float fps = ctx.findInheritedProperty( id, ctx.properties.frameAnimation, animation ) && animation.fps > 0.0f ? animation.fps : 10.0f;
		const float grown = ctx.findInheritedProperty( id, ctx.properties.tweqScale, scale ) && scale.axes[0].z > 0.0f ? scale.axes[0].z : 1.0f;
		float radius = 0.0f;
		const float damage = ::intensityOf( ctx, id, &radius );
		b.behavior( "ExplosiveBehavior" );
		b.set( "explosive.damage", damage );
		if ( const uint32_t kind = ::hurtsOf( ctx, id ) ) b.set( "explosive.kind", kind );
		b.set( "explosive.radius", radius * impl::darkToMeters );
		b.set( "explosive.fuse", std::max( 0.01f, delay ) );
		b.set( "explosive.gone", true );
		b.set( "explosive.flash", 100.0f );
		b.set( "explosive.sprite.image", "OBJ://" + model + ".pcx#frames" );
		b.set( "explosive.sprite.size", (float) std::max( pixels.x, pixels.y ) / 16.0f * grown * impl::darkToMeters );
		b.set( "explosive.sprite.seconds", (float) frames / fps );
		limen::stl::string tags;
		if ( ctx.findInheritedProperty( id, ctx.properties.classTag, tags ) && !tags.empty() ) b.set( "explosive.sound", "tags:" + tags + ", Event Create" ); // (exp_he_debris)
		return ext::json::encode( limen::description::toJson( b.build() ) );
	}
	// a wreck: its model, a box of it that falls (its PhysAttr's mass and gravity)
	const auto file = "OBJ://" + model + ".bin";
	ext::lgs::BinInfo info;
	if ( !ext::lgs::binInfo( file, info ) ) return "";
	b.asset( file ).set( "graph.key", file );
	impl::PropertyPhysAttr attr{};
	const bool attributed = ctx.findInheritedProperty( id, ctx.properties.physAttr, attr );
	b.set( "physics.type", limen::stl::string( "obb" ) );
	b.set( "physics.center", ( info.min + info.max ) * 0.5f );
	b.set( "physics.extent", limen::vector::max( ( info.max - info.min ) * 0.5f, pod::Vector3f{ 0.02f, 0.02f, 0.02f } ) );
	b.set( "physics.mass", attributed && attr.mass > 0.0f ? attr.mass : 1.0f );
	b.set( "physics.gravity", pod::Vector3f{ 0.0f, -impl::darkGravity * ( attributed ? attr.gravity : 100.0f ), 0.0f } ); // (hundredths)
	if ( attributed ) b.set( "physics.friction", attr.base_friction ).set( "physics.restitution", attr.elasticity );
	return ext::json::encode( limen::description::toJson( b.build() ) );
}
#endif

limen::stl::string impl::itemDescription( impl::DarkContext& ctx, int32_t id ) {
	::indexLinks( ctx );
	// what of the object a mission's import binds that an item is: its names, tags, scripts, frob, its gun or ammo (mis_objects.cpp)
	ext::lgs::DarkObject dark;
	dark.id = id;
	dark.archetype = ctx.archetypeName( id );
	dark.name = ::nameOf( ctx, id );
	ctx.findInheritedProperty( id, ctx.properties.classTag, dark.tags );
	dark.scripts = ctx.scriptsOf( id );
	impl::PropertyFrobInfo frob{};
	if ( ctx.findInheritedProperty( id, ctx.properties.frobInfo, frob ) ) dark.frob = frob.world_action;
	impl::bindWeapon( ctx, id, dark );
	if ( !( dark.frob & 1 ) && !dark.weapon && !dark.stack ) return ""; // (not picked up: not an item)
	dark.frob |= 1;
	limen::description::Builder b;
	b.name( dark.name.empty() ? dark.archetype : dark.name );
	// its model where it lies, and a box of it as its body, its mass
	limen::stl::string model;
	if ( ctx.findInheritedProperty( id, ctx.modelNames, model ) && !model.empty() ) {
		const auto file = "OBJ://" + limen::string::lowercase( model ) + ".bin";
		b.asset( file ).set( "graph.key", file );
	}
	impl::PropertyPhysAttr attr{};
	const bool attributed = ctx.findInheritedProperty( id, ctx.properties.physAttr, attr );
	b.set( "physics.type", limen::stl::string( "obb" ) );
	b.set( "physics.mass", attributed && attr.mass > 0.0f ? attr.mass : 1.0f );
	ext::lgs::describeClass( b, dark );
	b.id( limen::description::Id{} ); // (an archetype is no one object of a mission's: each made is its own)
	return ext::json::encode( limen::description::toJson( b.build() ) );
}
limen::stl::string impl::aiDescription( impl::DarkContext& ctx, int32_t id ) {
	::indexLinks( ctx );
	ext::lgs::DarkObject dark;
	dark.id = id;
	dark.archetype = ctx.archetypeName( id );
	dark.name = ::nameOf( ctx, id );
	ctx.findInheritedProperty( id, ctx.properties.classTag, dark.tags );
	ctx.findInheritedProperty( id, ctx.properties.ai, dark.ai );
	dark.scripts = ctx.scriptsOf( id );
	const auto set = limen::string::lowercase( dark.ai );
	if ( set != "grub" && set != "swarmer" ) return "";
	impl::bindWeapon( ctx, id, dark );
	if ( !dark.vitals ) return "";
	impl::bindWalker( ctx, id, dark );
	limen::description::Builder b;
	b.name( dark.name.empty() ? dark.archetype : dark.name );
	// its model (a grub's), else its particles as one picture (a swarm's: fx_particle is no file), as a projectile's are drawn
	limen::stl::string model;
	if ( ctx.findInheritedProperty( id, ctx.modelNames, model ) && !model.empty() && limen::string::lowercase( model ) != "fx_particle" ) {
		const auto file = "OBJ://" + limen::string::lowercase( model ) + ".bin";
		b.asset( file ).set( "graph.key", file );
	}
	::Particles particles;
	if ( ::particlesOf( ctx, id, particles ) ) {
		b.behavior( "SpriteBehavior" );
		b.set( "sprite.image", particles.image ).set( "sprite.size", particles.size ).set( "sprite.color", particles.color ).set( "sprite.fps", 10.0f );
	}
	// its body: a sphere as big as its dims (a foot where they say none), as heavy as it is, its gravity its own (a swarm's none)
	impl::PropertyPhysAttr attr{};
	impl::PropertyPhysDims dims{};
	const bool attributed = ctx.findInheritedProperty( id, ctx.properties.physAttr, attr );
	ctx.findInheritedProperty( id, ctx.properties.physDims, dims );
	b.set( "physics.type", limen::stl::string( "sphere" ) );
	b.set( "physics.radius", ( dims.radius[0] > 0.0f ? dims.radius[0] : 1.0f ) * impl::darkToMeters );
	b.set( "physics.mass", attributed && attr.mass > 0.0f ? attr.mass : 10.0f );
	b.set( "physics.gravity", pod::Vector3f{ 0.0f, attributed ? -impl::darkGravity * attr.gravity : -impl::darkGravity, 0.0f } );
	b.set( "physics.inertia", false );
	ext::lgs::describeClass( b, dark );
	b.id( limen::description::Id{} ); // (each made is its own)
	return ext::json::encode( limen::description::toJson( b.build() ) );
}
namespace {
	// what an AI says: its voice (SpchVoice, an archetype's name; of its descendants with a VoiceIdx one by its own id, so that AIs alike speak
	// unalike: speech.cpp's SpeechChooseDescendent takes the one in use furthest away), and from that voice's concepts the engine's lines, each
	// concept's schemas that need no tags, again after its delay (aisound.cpp's g_AISoundConceptDescs), at its priority (the domain's)
	int32_t voiceIndexOf( impl::DarkContext& ctx, int32_t objectID ) {
		limen::stl::string name;
		if ( ctx.speech.voices.empty() || !ctx.findInheritedProperty( objectID, ctx.properties.speechVoice, name ) || name.empty() ) return -1;
		name = limen::string::lowercase( name );
		int32_t voice = 0;
		for ( const auto& [ id, named ] : ctx.archetypes ) if ( limen::string::lowercase( named ) == name ) { voice = id; break; }
		if ( !voice ) return -1;
		limen::stl::vector<int32_t> under, own;
		for ( const auto& [ id, index ] : ctx.properties.voiceIndex ) {
			if ( id == voice ) { own.emplace_back( index ); continue; }
			int32_t up = ctx.archetypeOf( id );
			for ( int depth = 0; up && depth < 32 && up != voice; ++depth ) up = ctx.archetypeOf( up );
			if ( up == voice ) under.emplace_back( index );
		}
		auto& from = under.empty() ? own : under;
		if ( from.empty() ) return -1;
		std::sort( from.begin(), from.end() );
		const int32_t index = from[(size_t) std::abs( objectID ) % from.size()];
		return index >= 0 && index < (int32_t) ctx.speech.voices.size() ? index : -1;
	}
	// a voice's untagged schemas for a concept (a game's own too: ogshoot), as sound refs
	limen::stl::vector<limen::stl::string> sayingsOf( impl::DarkContext& ctx, int32_t voice, const limen::stl::string& said ) {
		limen::stl::vector<limen::stl::string> out;
		if ( voice < 0 ) return out;
		const auto slot = std::find( ctx.speech.concepts.begin(), ctx.speech.concepts.end(), limen::string::lowercase( said ) ) - ctx.speech.concepts.begin();
		if ( slot >= (ptrdiff_t) ctx.speech.voices[voice].size() ) return out;
		for ( const auto& one : ctx.speech.voices[voice][slot] ) {
			const auto schema = ctx.schemas.find( one.schema );
			if ( one.tags.empty() && schema != ctx.schemas.end() && !schema->second.wavs.empty() ) out.emplace_back( "schema:" + limen::string::lowercase( schema->second.name ) );
		}
		return out;
	}
	// its patrol (AIPatrol links between "Patrol Path" markers): from the one it heads for (AICurrentPatrol), else from the next of the one nearest
	// it, each one's first link on (the game picks among several at random), until one comes again or none goes on (aipatrol.cpp's
	// TargetNextPatrolObj)
	limen::stl::vector<int32_t> routeOf( impl::DarkContext& ctx, int32_t objectID ) {
		limen::stl::vector<int32_t> route;
		if ( ctx.weaponLinks.patrols.empty() ) return route;
		int32_t next = 0;
		if ( const auto heading = ctx.weaponLinks.heading.find( objectID ); heading != ctx.weaponLinks.heading.end() && !heading->second.empty() ) next = heading->second.front();
		const auto here = ctx.properties.position.find( objectID );
		float nearest = -1.0f;
		if ( !next && here != ctx.properties.position.end() ) for ( const auto& [ marker, to ] : ctx.weaponLinks.patrols ) {
			const auto at = ctx.properties.position.find( marker );
			if ( to.empty() || at == ctx.properties.position.end() ) continue;
			const float away = limen::vector::norm( at->second.position - here->second.position );
			if ( nearest < 0.0f || away < nearest ) { nearest = away; next = to.front(); }
		}
		while ( next && std::find( route.begin(), route.end(), next ) == route.end() ) {
			route.emplace_back( next );
			const auto on = ctx.weaponLinks.patrols.find( next );
			next = on != ctx.weaponLinks.patrols.end() && !on->second.empty() ? on->second.front() : 0;
		}
		return route;
	}
	void voiceOf( impl::DarkContext& ctx, int32_t objectID, ext::lgs::DarkObject::Guard& g ) {
		const int32_t index = ::voiceIndexOf( ctx, objectID );
		if ( index < 0 ) return;
		const auto& concepts = ctx.speech.voices[index];
		struct Concept { const char* name; const char* event; float least, most; };
		static const Concept CONCEPTS[] = {
			{ "atlevelzero", "at 0", 14.9f, 30.0f }, { "atlevelone", "at 1", 10.0f, 20.0f }, { "atleveltwo", "at 2", 11.333f, 22.666f }, { "atlevelthree", "at 3", 11.333f, 22.666f },
			{ "tolevelone", "alert 1", 2.0f, 3.0f }, { "toleveltwo", "alert 2", 2.0f, 3.0f }, { "tolevelthree", "alert 3", 2.0f, 3.0f }, { "backtozero", "calm", 2.0f, 3.0f },
			{ "spotplayer", "found", 10.0f, 20.0f }, { "lostcontact", "lost", 10.666f, 21.333f }, { "comattack", "active", 3.0f, 5.0f },
			{ "comhithigh", "hurt", 1.0f, 2.0f }, { "comdieloud", "die", 3.0f, 5.0f }, // (comhithigh: a hit that took little; comhitlow: much)
		};
		for ( const auto& said : CONCEPTS ) {
			const auto slot = std::find( ctx.speech.concepts.begin(), ctx.speech.concepts.end(), said.name ) - ctx.speech.concepts.begin();
			if ( slot >= (ptrdiff_t) concepts.size() ) continue;
			ext::lgs::DarkObject::Guard::Line line;
			for ( const auto& one : concepts[slot] ) {
				const auto schema = ctx.schemas.find( one.schema );
				if ( one.tags.empty() && schema != ctx.schemas.end() && !schema->second.wavs.empty() ) line.sounds.emplace_back( "schema:" + limen::string::lowercase( schema->second.name ) );
			}
			if ( line.sounds.empty() ) continue;
			line.again[0] = said.least; line.again[1] = said.most;
			line.priority = slot < (ptrdiff_t) ctx.speech.priorities.size() ? ctx.speech.priorities[slot] : 0;
			g.lines[said.event] = std::move( line );
		}
	}
	// what an AI sees and how soon it knows (code defaults where it has none: aiprcore.cpp, aibassns.cpp), its team; what it says
	void senses( impl::DarkContext& ctx, int32_t objectID, ext::lgs::DarkObject::Guard& g ) {
		::voiceOf( ctx, objectID, g );
		const float feet = impl::darkToMeters;
		// what it sees: its active cones, the first that holds one gives it (aibassns.cpp FindVisionCone)
		impl::PropertyAIVision vision{};
		if ( ctx.findInheritedProperty( objectID, ctx.properties.aiVision, vision ) ) {
			for ( const auto& c : vision.cones ) {
				if ( !( c.flags & 1 ) || c.range <= 0 ) continue;
				ext::lgs::DarkObject::Guard::Cone cone;
				cone.angle = (float) c.angle; cone.height = (float) c.height; cone.range = (float) c.range * feet;
				cone.alerts = (uint8_t) ( ~( c.flags >> 1 ) & 0x0f );
				cone.behind = c.flags & 0x100;
				g.cones.emplace_back( cone );
			}
			g.eye = vision.eye * feet;
	}
	// how soon: its reaction (0xFFFFFFFF: none, as the game's timer wraps), how it falls, how far it follows one it lost
	impl::PropertyAIAwareDelay delay{ 750, 500, 12000, 22000, 9 };
	ctx.findInheritedProperty( objectID, ctx.properties.aiAwareDelay, delay );
	g.moderate = delay.toTwo == 0xFFFFFFFFu ? 0.0f : delay.toTwo * 0.001f;
	g.reaction = delay.toThree == 0xFFFFFFFFu ? 0.0f : delay.toThree * 0.001f;
	g.near = delay.ignore * feet;
	impl::PropertyAIAwareCap capacitor{ 4000, 8000, 45000, 0 };
	ctx.findInheritedProperty( objectID, ctx.properties.aiAwareCap, capacitor );
	g.decay = { capacitor.low * 0.001f, capacitor.moderate * 0.001f, capacitor.high * 0.001f };
	impl::PropertyAIAlertCap cap{ 3, 0, 1 };
	ctx.findInheritedProperty( objectID, ctx.properties.aiAlertCap, cap );
	g.floor = (uint8_t) std::clamp( cap.relax, 0, 3 );
	g.most = (uint8_t) std::clamp( cap.most, 0, 3 );
	int32_t disabled = 0;
	if ( ctx.findInheritedProperty( objectID, ctx.properties.aiBroadcast, disabled ) ) g.silent = disabled != 0;
	// (one under the Frozen metaproperty: in stasis, aifreeze.cpp's, until it is taken off)
	const std::function<bool( int32_t, int )> under = [&]( int32_t id, int depth ) {
		if ( depth > 32 ) return false;
		for ( const auto& donor : ctx.donors( id ) ) {
			if ( const auto named = ctx.archetypes.find( donor.id ); named != ctx.archetypes.end() && named->second == "Frozen" ) return true;
			if ( under( donor.id, depth + 1 ) ) return true;
		}
		return false;
	};
	g.frozen = under( objectID, 0 );
	int32_t free = 1500;
	ctx.findInheritedProperty( objectID, ctx.properties.aiFreeKnow, free );
	g.free = free * 0.001f;
	// a camera makes one its target at awareness 2, others at 3 (aicamera.cpp's threshold, aicombat.cpp's)
	g.engage = g.camera ? 2 : 3;
	ctx.findInheritedProperty( objectID, ctx.properties.aiTurnRate, g.turn );
	int32_t hearing = 3;
	ctx.findInheritedProperty( objectID, ctx.properties.aiHearing, hearing );
	static const float REACH[] = { 0.0f, 0.25f, 0.65f, 1.0f, 1.5f, 3.0f };
	g.hearing = REACH[std::clamp( hearing, 0, 5 )];
	ctx.findInheritedProperty( objectID, ctx.properties.aiTeam, g.team );
	}
}
// a guard's: what its AI's properties say (code defaults where it has none: aiprcore.cpp, aibassns.cpp), its joints by the JointPos they move by
void impl::bindGuard( impl::DarkContext& ctx, int32_t objectID, ext::lgs::DarkObject& object, const ext::lgs::Skeleton& skeleton, const limen::stl::string& node, const limen::stl::string& model ) {
	::indexLinks( ctx );
	auto& g = object.guard.emplace();
	g.camera = limen::string::lowercase( object.ai ) == "camera";
	const float feet = impl::darkToMeters;
	impl::PropertyAIDevice device{ 0, 0.0f, 2.0f, 0.1f, 1, 0.1f };
	ctx.findInheritedProperty( objectID, ctx.properties.aiDevice, device );
	// its joints: the one that turns by its rotate joint's JointPos, the one that slides by its activate joint's
	for ( size_t k = 0; k < skeleton.names.size() && k < skeleton.parms.size(); ++k ) {
		const auto name = FMT_FORMAT( "{}_{}", node, skeleton.names[k] );
		if ( skeleton.movements[k] == 1 && skeleton.parms[k] == device.rotateJoint && g.yaw.empty() ) {
			g.yaw = name;
			// its shots from its vhot 0 (a turret's gun holds it), from that joint as the model is at rest
			for ( const auto& place : skeleton.places ) if ( place.id == 0 ) { g.muzzled = true; g.muzzle = impl::convertPos_NewDark( place.position - skeleton.positions[k] ); }
		}
		if ( skeleton.movements[k] == 2 && skeleton.parms[k] == device.activateJoint && device.activateJoint >= 0 && g.slide.empty() ) {
			g.slide = name;
			g.slideOpen = ( device.active - device.inactive ) * feet;
			g.slideSpeed = std::max( 0.01f, device.speed * 30.0f ) * feet; // (joint units a frame: the game's thirty a second)
		}
	}
	::senses( ctx, objectID, g );
	impl::PropertyAICamera camera{ -180.0f, 180.0f, 0.05f };
	if ( ctx.findInheritedProperty( objectID, ctx.properties.aiCamera, camera ) || g.camera ) { g.scanFrom = camera.angle1; g.scanTo = camera.angle2; g.scanSpeed = camera.speed * 1000.0f; }
	impl::PropertyAITurret turret{ 0.1f, 0, 10.0f, 100.0f };
	ctx.findInheritedProperty( objectID, ctx.properties.aiTurret, turret );
	g.cone = turret.fire * 180.0f / 3.14159265f; g.pitch = turret.pitch; g.range = turret.range * feet; g.pause = turret.pause * 0.001f;
	// its gun: its line's first AIRangedWeapon, its burst
	if ( const auto* guns = ::firstOf( ::lineOf( ctx, objectID ), ctx.weaponLinks.ranged ); guns && !guns->empty() ) {
		g.gun = guns->front();
		impl::PropertyBaseGunDesc desc{};
		if ( ctx.findInheritedProperty( g.gun, ctx.properties.baseGunDesc, desc ) ) g.burst = std::max<int32_t>( 1, desc.settings[0].burst );
	}
}
// an AI's gun: its first setting's projectile (bindWeapon's), a shot a burst's lag apart (AIGunDesc), its aim's error as its spread, heard by its tags
limen::stl::string impl::gunDescription( impl::DarkContext& ctx, int32_t id ) {
	::indexLinks( ctx );
	ext::lgs::DarkObject dark;
	dark.id = id;
	impl::bindWeapon( ctx, id, dark );
	if ( !dark.weapon || dark.weapon->settings.empty() ) return "";
	const auto& setting = dark.weapon->settings.front();
	impl::PropertyAIGunDesc ai{};
	const bool described = ctx.findInheritedProperty( id, ctx.properties.aiGun, ai );
	limen::stl::string tags;
	ctx.findInheritedProperty( id, ctx.properties.classTag, tags );
	limen::description::Builder b;
	b.name( FMT_FORMAT( "{} gun", ::nameOf( ctx, id ) ) ).behavior( "ItemBehavior" ).behavior( "WeaponBehavior" );
	b.set( "item.take", false ).set( "item.slot", 1u ); // (one with a slot is held)
	if ( setting.projectile ) {
		b.set( "weapon.primary.kind", limen::stl::string( "projectile" ) );
		b.set( "weapon.primary.projectile", FMT_FORMAT( "dark-object://{}.json", setting.projectile ) );
		b.set( "weapon.primary.speed", setting.speed );
	} else b.set( "weapon.primary.kind", limen::stl::string( "hitscan" ) );
	b.set( "weapon.primary.damage", setting.damage );
	if ( setting.hurts ) b.set( "weapon.primary.hurts", setting.hurts );
	b.set( "weapon.primary.rate", described && ai.burstLag > 0 ? ai.burstLag * 0.001f : std::max( 0.1f, setting.rate ) );
	b.set( "weapon.primary.automatic", true );
	if ( described && ai.error ) b.set( "weapon.primary.spread", 2.0f * ai.error * 360.0f / 65536.0f );
	const auto shot = setting.tags.empty() ? tags : tags.empty() ? setting.tags : tags + ", " + setting.tags;
	b.set( "weapon.primary.sound", FMT_FORMAT( "tags:{}{}Event Shoot", shot, shot.empty() ? "" : ", " ) );
	return ext::json::encode( limen::description::toJson( b.build() ) );
}
// a walker's: its senses a guard's (its target at awareness 3: aicombat.cpp), how near it fights (melee: its HTHCombatDist's ideal, 7.4 feet where it
// has none; ranged: its AIRCRanges' long end, 30), what its swing is (its line's Weapon link) and what it shoots (its AIProjectile link)
void impl::bindWalker( impl::DarkContext& ctx, int32_t objectID, ext::lgs::DarkObject& object ) {
	::indexLinks( ctx );
	auto& w = object.walker.emplace();
	w.set = limen::string::lowercase( object.ai );
	::senses( ctx, objectID, w.senses );
	w.senses.engage = 3;
	const float feet = impl::darkToMeters;
	impl::PropertyHTHCombatDist hand{ 4.8f, 7.4f, 10.2f };
	ctx.findInheritedProperty( objectID, ctx.properties.hthCombat, hand );
	impl::PropertyAIRanges ranges{ { 0.0f, 10.0f, 30.0f, 1.0e9f } };
	ctx.findInheritedProperty( objectID, ctx.properties.aiRanges, ranges );
	// (an archetype: one a mission's own object links to is its archetype's)
	const auto archetypeOf = [&]( int32_t id ) { return id > 0 ? ctx.archetypeOf( id ) : id; };
	if ( const auto* swings = ::firstOf( ::lineOf( ctx, objectID ), ctx.weaponLinks.swings ); swings && !swings->empty() ) w.swing = archetypeOf( swings->front() );
	// its shot, from the joint its link names (its accuracy, burst and lead: not yet)
	if ( const auto* shots = ::firstOf( ::lineOf( ctx, objectID ), ctx.weaponLinks.shots ); shots && !shots->empty() ) {
		w.shot = archetypeOf( shots->front().destId );
		if ( const auto data = ctx.aiProjectileLinks.find( shots->front().id ); data != ctx.aiProjectileLinks.end() ) w.launch = data->second.joint;
	}
	w.reach = hand.ideal * feet;
	w.shoots = std::min( ranges.ranges[2], 200.0f ) * feet;
	// (a rangedmelee set swings within 10 ft, shoots beyond: shkaimuc.cpp)
	if ( w.set == "rangedmelee" ) w.close = 10.0f * feet;
	// how fast it goes where no motion of its moves it (a grub, a swarm, an overlord's glide: aimove.cpp's CalculateTargetVel, its AI_MoveSpeed, 1.4,
	// twice over by its pace's share, normal 0.3, very fast 1), and how high over the floor it keeps (AI_MoveZOffset: a flyer)
	float speed = 1.4f, above = 0.0f;
	ctx.findInheritedProperty( objectID, ctx.properties.aiMoveSpeed, speed );
	w.walk = speed * 0.3f * 2.0f * feet;
	w.run = speed * 2.0f * feet;
	if ( ctx.findInheritedProperty( objectID, ctx.properties.aiMoveZOffset, above ) && above > 0.0f ) w.above = above * feet;
	// a grub or a swarm hurts what it touches (its own stimulus, a contact's: its archetype's as a swing); a grub leaps at its target as it gets
	// near (AI_Grub_Combat: its leaps' reach, speed and timing; shkaigra.cpp), a swarm closes in and backs off (AI_Swarm; shkaiswa.cpp)
	if ( w.set == "grub" || w.set == "swarmer" ) {
		w.swing = archetypeOf( objectID ) ? archetypeOf( objectID ) : objectID;
		w.shot = 0;
		w.reach = 0.5f;
		impl::PropertyPhysAttr attr{};
		if ( ctx.findInheritedProperty( objectID, ctx.properties.physAttr, attr ) && attr.mass > 0.0f ) w.mass = attr.mass;
	}
	if ( w.set == "grub" ) {
		impl::PropertyAIGrubCombat grub{};
		grub.leap = 10.0f; grub.bite = 5.0f; grub.intensity = 1.0f; grub.forward = 5.0f; grub.up = 25.0f; grub.least = 3; grub.most = 5;
		ctx.findInheritedProperty( objectID, ctx.properties.aiGrubCombat, grub );
		// (its leap's rise is not the game's: 50 ft/s up would throw it 40 ft; it is the arc that lands it on what it leaps at)
		w.leap.reach = grub.leap * feet; w.leap.forward = grub.forward * feet;
		w.leap.least = grub.least * 0.001f; w.leap.most = std::max( grub.least, grub.most ) * 0.001f;
	}
	if ( w.set == "swarmer" ) {
		impl::PropertyAISwarm swarm{ 1.0f, 10.0f };
		ctx.findInheritedProperty( objectID, ctx.properties.aiSwarm, swarm );
		w.reach = std::max( 0.3f, swarm.close * feet );
		w.withdraw = swarm.backOff * feet;
	}
	// a protocol droid runs at its target and blows up within its ProtocolExpl (5 ft; shkaipro.cpp)
	if ( w.set == "protocol" ) {
		float blast = 5.0f;
		ctx.findInheritedProperty( objectID, ctx.properties.protocolExplode, blast );
		w.explodes = true;
		w.reach = blast * feet;
	}
	// one that patrols (AI_Patrol, its own or its Patrolling metaprop's) walks its route
	int32_t patrols = 0;
	ctx.findInheritedProperty( objectID, ctx.properties.aiPatrol, patrols );
	if ( patrols ) w.route = ::routeOf( ctx, objectID );
}
namespace {
	// the game's pseudo-script steps (aipsdscr.h: a type, four arguments of 64 characters) as the engine's (limen::PerformBehavior's); what the
	// engine has nothing of is passed by: DestScript and the scripts' messages other than an apparition's, Mprint (the game prints it in its
	// development builds alone), Alert (the game's warns it is not done), BecomeHostile and EnableInvestigate (none of the game's AIs that do
	// either is held back so), links other than SwitchLink and aiawareness, and metaproperties other than these
	enum { NOTHING, SCRIPT, PLAY, ALERT, HOSTILE, INVESTIGATE, GOTO, FROB, WAIT, MPRINT, METAPROPERTY, ADD_LINK, REMOVE_LINK, FACE, SIGNAL, DEST_SCRIPT };
	limen::stl::vector<ext::lgs::DarkObject::Scene::Step> stepsOf( impl::DarkContext& ctx, int32_t objectID, const uint8_t* data, size_t size ) {
		using Step = ext::lgs::DarkObject::Scene::Step;
		limen::stl::vector<Step> steps;
		const int32_t voice = ::voiceIndexOf( ctx, objectID );
		const auto lowered = []( limen::stl::string s ) { return limen::string::lowercase( limen::string::trim( s ) ); };
		// one by its name as an I/O target: "#id" where the mission names it, else as it is
		const auto targetOf = [&]( const limen::stl::string& name ) -> limen::stl::string {
			for ( const auto& [ id, named ] : ctx.archetypes ) if ( id > 0 && named == name ) return FMT_FORMAT( "#{}", id );
			return name;
		};
		bool apparition = false;
		for ( const auto& script : ctx.scriptsOf( objectID ) ) apparition = apparition || lowered( script ) == "apparition";
		for ( size_t at = 0; at + 260 <= size; at += 260 ) {
			int32_t type = 0;
			limen::stl::memcpy( &type, data + at, sizeof( type ) );
			limen::stl::string args[4];
			for ( int k = 0; k < 4; ++k ) { const char* arg = (const char*) data + at + 4 + 64 * k; args[k] = limen::stl::string( arg, strnlen( arg, 64 ) ); }
			switch ( type ) {
				case SCRIPT: {
					// an apparition's (allobjs.osm's Apparition): ApparBegin puts it where its ApparStart link says, turned so, and fades it in, saying
					// its sound and looping its class's; ApparEnd fades it out (limen::VisibilityBehavior)
					const auto message = lowered( args[0] );
					if ( !apparition ) break;
					if ( message == "apparbegin" ) {
						if ( const auto found = ctx.weaponLinks.apparitions.find( objectID ); found != ctx.weaponLinks.apparitions.end() && !found->second.empty() ) steps.emplace_back( Step{ "teleport", FMT_FORMAT( "#{}", found->second.front() ) } );
						steps.emplace_back( Step{ "use", "!self", "FadeIn" } );
					} else if ( message == "apparend" ) steps.emplace_back( Step{ "use", "!self", "FadeOut" } );
				} break;
				case ADD_LINK: case REMOVE_LINK: {
					// SwitchLink: who signals whom (its own, none: itself; a destination of `*` all of them); aiawareness, removed: it forgets what it knew
					const auto relation = lowered( args[0] );
					if ( relation == "aiawareness" && type == REMOVE_LINK ) { steps.emplace_back( Step{ "forget" } ); break; }
					if ( relation != "switchlink" ) break;
					const auto to = limen::string::trim( args[1] ), from = limen::string::trim( args[2] );
					steps.emplace_back( Step{ type == ADD_LINK ? "link" : "unlink", "SwitchLink", to.empty() ? FMT_FORMAT( "#{}", objectID ) : to == "*" ? limen::stl::string() : targetOf( to ), from.empty() ? limen::stl::string() : targetOf( from ) } );
				} break;
				case PLAY: {
					// its speech concept said (its voice's), its motion tags played (made a clip of where it has a creature's body: mis_objects.cpp)
					if ( const auto said = ::sayingsOf( ctx, voice, args[0] ); !said.empty() ) steps.emplace_back( Step{ "say", said.front() } );
					if ( !args[2].empty() ) steps.emplace_back( Step{ "play", "tags:" + args[2] } );
				} break;
				case GOTO: steps.emplace_back( Step{ "goto", args[0], "", "", lowered( args[1] ).find( "fast" ) != limen::stl::string::npos ? 1.0f : 0.0f } ); break;
				case FROB: steps.emplace_back( Step{ "use", args[0] } ); break;
				case WAIT: steps.emplace_back( Step{ "wait", "", "", "", (float) std::atof( args[0].c_str() ) * 0.001f } ); break;
				case FACE: if ( !args[0].empty() && std::atof( args[0].c_str() ) == 0.0f && args[0][0] != '0' ) steps.emplace_back( Step{ "face", args[0] } ); break;
				case SIGNAL: steps.emplace_back( Step{ "signal", args[0], args[1], "", (float) std::atof( args[2].c_str() ) * impl::darkToMeters } ); break;
				case METAPROPERTY: {
					// what the metaproperties that hold a creature back do (Patrolling: it walks its route; Deaf; Docile and Posing: AI_AlertCap 0)
					const bool add = lowered( args[0] ) == "add";
					const auto meta = lowered( args[1] );
					const auto& on = args[2];
					int32_t who = objectID;
					if ( !on.empty() ) for ( const auto& [ id, named ] : ctx.archetypes ) if ( id > 0 && named == on ) { who = id; break; }
					if ( meta == "patrolling" ) {
						limen::stl::vector<limen::stl::string> route;
						if ( add ) for ( const int32_t marker : ::routeOf( ctx, who ) ) route.emplace_back( FMT_FORMAT( "\"#{}\"", marker ) );
						steps.emplace_back( Step{ "set", "patrol.route", "[" + limen::string::join( route, "," ) + "]", on } );
					} else if ( meta == "deaf" ) steps.emplace_back( Step{ "set", "npc.hearing.reach", add ? "0" : "1", on } );
					else if ( meta == "silent" ) steps.emplace_back( Step{ "set", "npc.silent", add ? "true" : "false", on } );
					else if ( meta == "frozen" ) steps.emplace_back( Step{ "set", "npc.frozen", add ? "true" : "false", on } );
					else if ( meta == "docile" || meta == "posing" ) steps.emplace_back( Step{ "set", "npc.memory.most", add ? "0" : "3", on } );
				} break;
				default: break;
			}
		}
		return steps;
	}
	// the game's priority (eAIPriority: none, very low, low, normal, high, very high, absolute) as a bid: a fight's 50 between normal and high
	float bidOf( int32_t priority ) { return 15.0f * std::clamp( priority, 1, 6 ); }
}
void impl::bindScenes( impl::DarkContext& ctx, int32_t objectID, ext::lgs::DarkObject& object ) {
	::indexLinks( ctx );
	const float feet = impl::darkToMeters;
	// its watches (sAIWatchPoint): the player (its kind 0), or itself (1, Enter), within its radius and half its height up or down (aiwatch.cpp's
	// cylinder) of what it watches, as aware as it allows; once (kill on trigger or on complete), else again after its reuse delay
	if ( const auto watches = ctx.weaponLinks.watches.find( objectID ); watches != ctx.weaponLinks.watches.end() ) for ( const auto& link : watches->second ) {
		const auto data = ctx.aiWatchLinks.find( link.id );
		if ( data == ctx.aiWatchLinks.end() || data->second.size() < 116 ) continue;
		int32_t fields[14] = {};
		limen::stl::memcpy( fields, data->second.data() + 60, sizeof( fields ) );
		const int32_t kind = fields[0], priority = fields[3], kill = fields[4], reuse = fields[7], least = fields[9], most = fields[10], radius = fields[12], height = fields[13];
		if ( kind < 0 || kind > 1 || radius <= 0 ) continue;
		ext::lgs::DarkObject::Scene scene;
		scene.name = FMT_FORMAT( "watch {}", link.id );
		scene.priority = ::bidOf( priority );
		scene.self = kind == 1;
		scene.radius = radius * feet; scene.height = 0.5f * ( height > 0 ? height : radius ) * feet;
		scene.at = FMT_FORMAT( "#{}", link.destId );
		scene.least = (uint8_t) std::clamp( least, 0, 3 ); scene.most = (uint8_t) std::clamp( most > 0 ? most : 3, 0, 3 );
		scene.again = kill == 0 ? std::max( 1.0f, reuse * 0.001f ) : -1.0f;
		scene.steps = ::stepsOf( ctx, objectID, data->second.data() + 116, data->second.size() - 116 );
		if ( !scene.steps.empty() ) object.scenes.emplace_back( std::move( scene ) );
	}
	// its signal response (sAISignalResponse): its signal's name, its priority, its steps; as often as it is signalled
	limen::stl::vector<uint8_t> response;
	if ( ctx.findInheritedProperty( objectID, ctx.properties.aiSignalResponse, response ) && response.size() > 52 ) {
		ext::lgs::DarkObject::Scene scene;
		scene.name = limen::stl::string( (const char*) response.data(), strnlen( (const char*) response.data(), 32 ) );
		int32_t priority = 0;
		limen::stl::memcpy( &priority, response.data() + 32, sizeof( priority ) );
		scene.priority = ::bidOf( priority );
		scene.again = 0.0f;
		scene.steps = ::stepsOf( ctx, objectID, response.data() + 52, response.size() - 52 );
		if ( !scene.name.empty() && !scene.steps.empty() ) object.scenes.emplace_back( std::move( scene ) );
	}
}
// an AI walker's melee weapon held: a blow as far as its arm and the weapon reach (2 m), doing its WeaponBash (its stimulus' intensity)
limen::stl::string impl::swingDescription( impl::DarkContext& ctx, int32_t id ) {
	::indexLinks( ctx );
	const float damage = ::intensityOf( ctx, id );
	if ( damage <= 0.0f ) return "";
	limen::description::Builder b;
	b.name( FMT_FORMAT( "{} swing", ::nameOf( ctx, id ) ) ).behavior( "ItemBehavior" ).behavior( "WeaponBehavior" );
	b.set( "item.take", false ).set( "item.slot", 1u );
	b.set( "weapon.primary.kind", limen::stl::string( "melee" ) ).set( "weapon.primary.range", 2.0f ).set( "weapon.primary.damage", damage );
	b.set( "weapon.primary.rate", 1.6f ).set( "weapon.primary.automatic", true );
	if ( const uint32_t kind = ::hurtsOf( ctx, id ) ) b.set( "weapon.primary.hurts", kind );
	b.set( "weapon.activities", limen::stl::unordered_map<limen::stl::string, limen::stl::string>{ { "attack", "swing" } } ); // (its holder's swing)
	return ext::json::encode( limen::description::toJson( b.build() ) );
}
// an AI walker's shot held: its projectile launched at its initial speed where it is seen (a laser bolt, a monkey's blast), else a bullet doing its
// stimulus' intensity (a hybrid's slug)
limen::stl::string impl::shotDescription( impl::DarkContext& ctx, int32_t id ) {
	::indexLinks( ctx );
	const float damage = ::intensityOf( ctx, id );
	limen::description::Builder b;
	b.name( FMT_FORMAT( "{} shot", ::nameOf( ctx, id ) ) ).behavior( "ItemBehavior" ).behavior( "WeaponBehavior" );
	b.set( "item.take", false ).set( "item.slot", 1u );
	pod::Vector3f velocity = {};
	limen::stl::string shape;
	const bool shown = ctx.findInheritedProperty( id, ctx.modelNames, shape ) && !shape.empty() && limen::string::lowercase( shape ) != "fx_particle";
	if ( ( shown || ::corpseOf( ctx, id ) ) && ctx.findInheritedProperty( id, ctx.properties.initialVelocity, velocity ) && std::abs( velocity.x ) > 0.0f ) {
		b.set( "weapon.primary.kind", limen::stl::string( "projectile" ) );
		b.set( "weapon.primary.projectile", FMT_FORMAT( "dark-object://{}.json", id ) );
		b.set( "weapon.primary.speed", std::abs( velocity.x ) * impl::darkToMeters );
	} else {
		if ( damage <= 0.0f ) return "";
		b.set( "weapon.primary.kind", limen::stl::string( "hitscan" ) );
	}
	b.set( "weapon.primary.damage", damage ).set( "weapon.primary.rate", 2.5f ).set( "weapon.primary.automatic", true );
	if ( const uint32_t kind = ::hurtsOf( ctx, id ) ) b.set( "weapon.primary.hurts", kind );
	b.set( "weapon.activities", limen::stl::unordered_map<limen::stl::string, limen::stl::string>{ { "attack", "shoot" } } ); // (its holder's shot)
	limen::stl::string tags;
	if ( ctx.findInheritedProperty( id, ctx.properties.classTag, tags ) && !tags.empty() ) b.set( "weapon.primary.sound", FMT_FORMAT( "tags:{}, Event Shoot", tags ) );
	return ext::json::encode( limen::description::toJson( b.build() ) );
}

// a colour of the game's palette (SHOCKPAL), white without it
pod::Vector4f impl::paletteColor( uint8_t index, float alpha ) {
	static limen::stl::vector<uint8_t> palette;
	static std::mutex mutex;
	std::lock_guard<std::mutex> lock( mutex );
	if ( palette.empty() ) {
		limen::stl::vector<uint8_t> buffer;
		if ( limen::io::readAsBuffer( buffer, "PAL://shockpal.pcx" ) && buffer.size() >= 769 && buffer[buffer.size() - 769] == 0x0C ) palette.assign( buffer.end() - 768, buffer.end() );
	}
	const size_t at = (size_t) index * 3;
	return palette.size() >= at + 3 ? pod::Vector4f{ palette[at] / 255.0f, palette[at + 1] / 255.0f, palette[at + 2] / 255.0f, alpha } : pod::Vector4f{ 1, 1, 1, alpha };
}
// a placed object the game draws as particles (fx_particle): its ParticleGroup and PGLaunchInfo as the engine's emitter (pgroup.c): those launched
// one shot or on and on (as many alive as its count, spread over their lives) from its launch's box, ball or cylinder at its launch's velocities,
// or a fixed shape's (a ball, a cube, a circle) held where they are; pixels as flecks, squares and disks of a palette colour, scaled bitmaps
// added; their gravity, the group's motion not (a placed one keeps its place); a group that spins does not (open)
void impl::bindParticles( impl::DarkContext& ctx, int32_t id, limen::description::Builder& b ) {
	impl::PropertyParticleGroup g{};
	if ( !ctx.findInheritedProperty( id, ctx.properties.particleGroup, g ) || g.count <= 0 ) return;
	impl::PropertyParticleLaunch l{};
	const bool launched = ctx.findInheritedProperty( id, ctx.properties.particleLaunch, l );
	const float u = impl::darkToMeters;
	const auto axes = [&]( const pod::Vector3f& v ) { return impl::convertPos_NewDark( v, u ); };
	const auto absolute = []( const pod::Vector3f& v ) { return pod::Vector3f{ std::fabs( v.x ), std::fabs( v.y ), std::fabs( v.z ) }; };
	const bool fixed = g.animation >= 2 && g.animation <= 8;
	if ( !fixed && !launched ) return;
	const uint32_t count = (uint32_t) std::min( g.count, 1024 );
	const bool preLaunched = g.flags2[0] != 0, active = g.flags2[7] != 0;

	limen::stl::string shape = "point";
	pod::Vector3f extents = {}, centre = {};
	bool surface = false;
	if ( fixed ) {
		static const char* const SHAPES[] = { "sphere", "sphere", "box", "box", "ring", "ring", "box" }; // sphere shell, sphere, cube shell, cube, disk, circle, pyramid
		shape = SHAPES[g.animation - 2];
		surface = g.animation == 2 || g.animation == 4 || g.animation == 7;
		const float r = std::max( g.fixedScale, 0.0f ) * u;
		extents = shape == "ring" ? pod::Vector3f{ r, 0.0f, r } : pod::Vector3f{ r, r, r };
	} else if ( l.type == 1 ) {
		shape = "sphere"; extents = { l.radiusMax * u, l.radiusMax * u, l.radiusMax * u }; surface = l.radiusMin >= l.radiusMax * 0.99f;
	} else if ( l.type == 2 ) {
		shape = "ring"; extents = { l.radiusMax * u, std::fabs( l.locMax.z - l.locMin.z ) * 0.5f * u, l.radiusMax * u }; surface = l.radiusMin >= l.radiusMax * 0.99f;
		centre = { 0.0f, ( l.locMax.z + l.locMin.z ) * 0.5f * u, 0.0f };
	} else {
		centre = axes( ( l.locMin + l.locMax ) * 0.5f ); extents = absolute( axes( l.locMax - l.locMin ) * 0.5f );
		if ( limen::vector::norm( extents ) > 1.0e-4f ) shape = "box";
	}
	// (its box off its middle: the emitter there, its shape about it)
	if ( limen::vector::norm( centre ) > 1.0e-4f ) {
		auto& transform = b.draft().transform;
		b.position( transform.position + limen::quaternion::rotate( transform.orientation, centre ) );
	}

	pod::Vector3f direction = { 0, 1, 0 };
	float spread = 180.0f;
	pod::Vector2f speed = { 0, 0 }, lifetime = { 1.0e6f, 1.0e6f };
	if ( !fixed ) {
		const pod::Vector3f low = axes( l.velMin ), high = axes( l.velMax );
		const pod::Vector3f middle = ( low + high ) * 0.5f, half = absolute( high - low ) * 0.5f;
		const float along = limen::vector::norm( middle ), across = limen::vector::norm( half );
		if ( along > 1.0e-4f ) { direction = middle / along; spread = std::min( 180.0f, (float) ( std::atan2( across, along ) * 180.0 / M_PI ) ); speed = { std::max( 0.0f, along - across ), along + across }; }
		else speed = { 0.0f, across };
		lifetime = { std::max( l.timeMin, 0.001f ), std::max( std::max( l.timeMin, l.timeMax ), 0.001f ) };
	}
	const bool continuous = g.animation == 1;
	const float rate = continuous ? (float) count / std::max( ( lifetime.x + lifetime.y ) * 0.5f, 0.001f ) : 0.0f;

	// its look: pixels a fleck (the game's are a screen pixel), else as big as it says; a palette colour, fading out where it fades or is a haze
	int32_t fade = 0;
	std::memcpy( &fade, g.tail + 4, sizeof( fade ) ); // (fade_time, a fix, after modelnum)
	const float alpha = g.color[3] > 0 ? g.color[3] / 255.0f : 1.0f;
	const bool bitmap = g.render == 5 && g.bitmap[0];
	const float size = g.render <= 1 ? 0.025f : std::max( g.size * u, 0.005f );
	pod::Vector4f start = bitmap ? pod::Vector4f{ 1, 1, 1, alpha } : impl::paletteColor( g.color[0], alpha );
	pod::Vector4f end = ( g.render == 1 || g.render == 3 ) && g.color[1] ? impl::paletteColor( g.color[1], alpha ) : start;
	if ( fade > 0 || ( g.render == 4 && alpha < 1.0f ) ) end.w = 0.0f;

	b.set( "particles.emitting", active );
	b.set( "particles.burst", ( fixed || !continuous || preLaunched ) ? count : 0u );
	b.set( "particles.rate", rate );
	b.set( "particles.cap", count );
	b.set( "particles.lifetime", lifetime );
	b.set( "particles.shape", shape );
	b.set( "particles.extents", extents );
	b.set( "particles.surface", surface );
	b.set( "particles.direction", direction );
	b.set( "particles.spread", spread );
	b.set( "particles.speed", speed );
	b.set( "particles.gravity", g.motion == 2 ? pod::Vector3f{} : axes( g.gravity ) ); // (falling with its group's gravity: its group's, not its own)
	b.set( "particles.size", pod::Vector2f{ size, size } );
	b.set( "particles.colorStart", start );
	b.set( "particles.colorEnd", end );
	b.set( "particles.local", g.motion != 3 );
	b.set( "particles.seed", (uint32_t) id );
	b.set( "particles.image", bitmap ? "OBJ://" + limen::string::lowercase( limen::stl::string( g.bitmap, strnlen( g.bitmap, sizeof( g.bitmap ) ) ) ) + ".pcx#frames" : limen::stl::string( "effect://disk" ) );
	b.set( "particles.blend", limen::stl::string( bitmap ? "additive" : "alpha" ) );
	b.behavior( "ParticleEmitterBehavior" );
}
