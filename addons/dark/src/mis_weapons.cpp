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
		uint16_t projectile = 0, clip = 0, source = 0, corpse = 0, flash = 0, receptron = 0;
		for ( const auto& [ id, name ] : ctx.linkFlavorNames ) {
			if ( name == "Projectile" ) projectile = id;
			else if ( name == "Clip" ) clip = id;
			else if ( name == "arSrcDesc" ) source = id;
			else if ( name == "Corpse" ) corpse = id;
			else if ( name == "GunFlash" ) flash = id;
			else if ( name == "Receptron" ) receptron = id;
		}
		for ( const auto& link : ctx.links ) {
			if ( projectile && link.flavor == projectile ) w.projectiles[link.sourceId].emplace_back( link );
			else if ( source && link.flavor == source ) w.stimuli[link.sourceId].emplace_back( link );
			else if ( clip && link.flavor == clip ) { w.clips[link.sourceId].emplace_back( link.destId ); w.fed[link.destId].emplace_back( link.sourceId ); }
			else if ( corpse && link.flavor == corpse ) w.corpses[link.sourceId].emplace_back( link.destId );
			else if ( flash && link.flavor == flash ) w.flashes[link.sourceId].emplace_back( link );
			else if ( receptron && link.flavor == receptron ) w.receptrons[link.sourceId].emplace_back( link );
		}
		for ( auto* links : { &w.projectiles, &w.stimuli } ) for ( auto& [ id, list ] : *links ) std::sort( list.begin(), list.end(), []( const impl::DarkLinkData& a, const impl::DarkLinkData& b ) { return a.id < b.id; } );
		for ( auto& [ id, list ] : w.fed ) std::sort( list.begin(), list.end() );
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
	limen::stl::string nameOf( const impl::DarkContext& ctx, int32_t id ) {
		if ( auto it = ctx.archetypes.find( id ); it != ctx.archetypes.end() && !it->second.empty() ) return it->second;
		return ctx.archetypeName( id );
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
	// what can be hurt: its hit points (an AI's: creatures, robots, turrets, cameras), what it takes of each kind (its vulnerability's "damage" receptrons)
	if ( int32_t points = 0; !object.ai.empty() && ctx.findInheritedProperty( objectID, ctx.properties.hitPoints, points ) && points > 0 ) {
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
		const bool shown = ctx.findInheritedProperty( fired->destId, ctx.modelNames, shape ) && !shape.empty() && ext::lgs::binInfo( "OBJ://" + limen::string::lowercase( shape ) + ".bin", seen );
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
	limen::stl::string model;
	if ( ctx.findInheritedProperty( id, ctx.modelNames, model ) && !model.empty() ) {
		const auto file = "OBJ://" + limen::string::lowercase( model ) + ".bin";
		b.asset( file ).set( "graph.key", file );
		b.orientation( limen::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, -1.5707963f ) );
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
