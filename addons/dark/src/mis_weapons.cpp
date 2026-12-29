// System Shock 2's weapons and ammo: a gun's settings (BaseGunDesc), the projectile each fires (its Projectile links: by ammo and setting), what it
// does (its stimuli's intensities, arSrcDesc), the ammo it is fed from (its Clip links) and how many a clip is (StackCount); a melee weapon's
// stimulus; the hand model seen from the eye (PlayerGunDesc)
#if LIMEN_USE_LGS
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
		uint16_t projectile = 0, clip = 0, source = 0, corpse = 0, flash = 0, receptron = 0, particles = 0, ranged = 0, shot = 0, swing = 0;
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
			else if ( shot && link.flavor == shot ) w.shots[link.sourceId].emplace_back( link.destId );
			else if ( swing && link.flavor == swing ) w.swings[link.sourceId].emplace_back( link.destId );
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
		static limen::stl::vector<uint8_t> palette;
		if ( palette.empty() ) {
			limen::stl::vector<uint8_t> buffer;
			if ( limen::io::readAsBuffer( buffer, "PAL://shockpal.pcx" ) && buffer.size() >= 769 && buffer[buffer.size() - 769] == 0x0C ) palette.assign( buffer.end() - 768, buffer.end() );
		}
		const size_t at = (size_t) g.color[0] * 3;
		out.color = palette.size() >= at + 3 ? pod::Vector4f{ palette[at] / 255.0f, palette[at + 1] / 255.0f, palette[at + 2] / 255.0f, alpha } : pod::Vector4f{ 1, 1, 1, alpha };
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
	if ( int32_t points = 0; ( !object.ai.empty() || ::firstOf( line, w.corpses ) ) && ctx.findInheritedProperty( objectID, ctx.properties.hitPoints, points ) && points > 0 ) {
		auto& vitals = object.vitals.emplace();
		vitals.health = (float) points;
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
		if ( !ctx.findInheritedProperty( id, ctx.properties.tweqEmit, emit ) || emit.frames != 1 ) break;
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
namespace {
	// what an AI sees and how soon it knows (code defaults where it has none: aiprcore.cpp, aibassns.cpp), its team
	void senses( impl::DarkContext& ctx, int32_t objectID, ext::lgs::DarkObject::Guard& g ) {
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
	if ( const auto* shots = ::firstOf( ::lineOf( ctx, objectID ), ctx.weaponLinks.shots ); shots && !shots->empty() ) w.shot = archetypeOf( shots->front() );
	w.reach = hand.ideal * feet;
	w.shoots = std::min( ranges.ranges[2], 200.0f ) * feet;
}
// an AI walker's melee weapon held: a blow as far as its arm and the weapon reach (2 m), doing its WeaponBash (its stimulus' intensity)
limen::stl::string impl::swingDescription( impl::DarkContext& ctx, int32_t id ) {
	::indexLinks( ctx );
	const float damage = ::intensityOf( ctx, id );
	if ( damage <= 0.0f ) return "";
	limen::description::Builder b;
	b.name( FMT_FORMAT( "{} swing", ::nameOf( ctx, id ) ) ).behavior( "ItemBehavior" ).behavior( "WeaponBehavior" );
	b.set( "item.take", false ).set( "item.slot", 1u );
	b.set( "weapon.primary.kind", limen::stl::string( "melee" ) ).set( "weapon.primary.range", 2.0f ).set( "weapon.primary.damage", damage ).set( "weapon.primary.rate", 1.0f );
	if ( const uint32_t kind = ::hurtsOf( ctx, id ) ) b.set( "weapon.primary.hurts", kind );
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
	b.set( "weapon.primary.damage", damage ).set( "weapon.primary.rate", 1.0f ).set( "weapon.primary.automatic", true );
	if ( const uint32_t kind = ::hurtsOf( ctx, id ) ) b.set( "weapon.primary.hurts", kind );
	limen::stl::string tags;
	if ( ctx.findInheritedProperty( id, ctx.properties.classTag, tags ) && !tags.empty() ) b.set( "weapon.primary.sound", FMT_FORMAT( "tags:{}, Event Shoot", tags ) );
	return ext::json::encode( limen::description::toJson( b.build() ) );
}
