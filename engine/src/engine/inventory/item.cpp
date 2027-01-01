#include <limen/engine/inventory/behavior.h>
#include <limen/utils/math/random.h>
#include <limen/engine/description/description.h>
#include <limen/engine/sound/sound.h>

#include <limen/engine/io/io.h>
#include <limen/engine/animation/animator.h>
#include <limen/engine/instantiator/instantiator.h>
#include <limen/utils/camera/camera.h>
#include <limen/utils/io/fmt.h>
#include <limen/utils/time/time.h>
#include <limen/utils/math/transform.h>
#include <cmath>
#include <random>
#include <limen/engine/effect/effect.h>
#include <limen/engine/inventory/weapon.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/graph/visibility.h>
#include <limen/engine/object/behavior.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/init/init.h>
#include <limen/utils/io/inputs.h>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::ItemBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::ItemBehavior, ticks = true, renders = false, thread = "")
#include <limen/engine/editor/editor.h>
#define this (&self)

namespace {
	using State = limen::ItemBehavior::State;
	using Kind = limen::io::Kind;

	// its body once it is in a world
	pod::PhysicsBody* bodyOf( limen::Entity& entity ) {
		if ( !entity.hasComponent<pod::PhysicsBody>() ) return nullptr;
		auto& body = entity.getComponent<pod::PhysicsBody>();
		return body.world ? &body : nullptr;
	}
	// it will have one: its description says a shape
	bool bodied( limen::Entity& entity ) { return entity.hasComponent<limen::ObjectBehavior::State>() && entity.getComponent<limen::ObjectBehavior::State>().physics.type != limen::ObjectBehavior::NONE; }

	// its draws hidden or shown: a node's of the graph it is in, every node's of one it roots; false while one is still to come
	bool drawn( limen::Object& self, bool hidden ) {
		bool done = true;
		limen::Object* root = NULL;
		if ( const auto* node = limen::graph::nodeOf( self, &root ); node && root && node->mesh >= 0 ) {
			if ( limen::graph::objectOf( &self ) ) limen::graph::setHidden( *root, *node, hidden );
			else done = false;
		}
		if ( limen::graph::instanceOf( self ) ) {
			const auto& model = limen::graph::modelOf( self );
			for ( size_t i = 0; i < model.nodes.size(); ++i ) {
				if ( model.nodes[i].mesh < 0 ) continue;
				if ( limen::graph::hasObject( self, (int32_t) i ) ) limen::graph::setHidden( self, model.nodes[i], hidden );
				else done = false;
			}
		} else if ( const auto* origin = limen::description::originOf( self ); origin && origin->description && origin->description->graphed() ) done = false; // (its graph is still loading)
		return done;
	}
	// its graph's pictures all made textures (what is drawn before them is the checkerboard where they will be)
	bool textured( limen::Object& view ) {
		if ( !limen::graph::instanceOf( view ) ) return false;
		const auto& model = limen::graph::modelOf( view );
		auto& resources = limen::graph::ofHolder<limen::graph::Resources>( view );
		std::lock_guard<std::mutex> lock( *resources.mutex );
		for ( const auto& name : model.images ) {
			const auto found = resources.images.map.find( name );
			if ( found == resources.images.map.end() || !found->second.texture ) return false;
		}
		return true;
	}
	// its body out of collisions and frozen, or back as it was; false while it is still to come
	bool bodily( limen::Object& self, State& m, bool out ) {
		auto* body = ::bodyOf( self );
		if ( !body ) return !::bodied( self );
		if ( out ) {
			if ( !m.run.categorized ) {
				m.run.category = body->collider.category;
				m.run.categorized = true;
				const float reach = limen::vector::norm( body->bounds.max - body->bounds.min ) * 0.5f;
				m.run.reach = reach > 0.0f && reach < 4.0f ? reach : 0.5f; // (a box not yet fitted, or none)
			}
			limen::physics::setColliderCategory( *body, (uint32_t) pod::Collider::CATEGORY_NONE );
			if ( body->inverseMass > 0.0f ) limen::physics::freeze( *body );
		} else if ( m.run.categorized ) {
			limen::physics::setColliderCategory( *body, m.run.category );
			m.run.categorized = false;
			if ( body->inverseMass > 0.0f ) limen::physics::freeze( *body, false );
		}
		return true;
	}

	// its view in front of the eye, swaying as Source's does: lagging behind the eye's turn (CalcViewModelLag), moved by its pitch, and bobbing as
	// its holder walks (HL2's CalcViewmodelBob); Source's units, metres here
	void sway( limen::Object& self, State& m, limen::Object& view ) {
		auto* holder = limen::inventory::holderOf( self );
		if ( !holder || !holder->hasComponent<pod::Camera>() ) return;
		constexpr float UNIT = 0.0254f, RAD = 3.14159265358979f / 180.0f, PI = 3.14159265358979f;
		auto& sway = m.run.sway;
		const auto eye = limen::transform::flatten( holder->getComponent<pod::Camera>().transform );
		const auto axes = limen::transform::axes( eye );
		const double now = limen::time::current;
		const float dt = sway.last < 0.0 ? 0.0f : (float) std::clamp( now - sway.last, 0.0, 0.1 );
		sway.last = now;
		pod::Vector3f offset = {};
		// the facing it lags with chases the eye's, faster the further behind (more than 1.5 apart); it sits back by 5 units of the difference
		if ( limen::vector::dot( sway.facing, sway.facing ) < 0.5f ) sway.facing = axes.forward;
		const pod::Vector3f difference = axes.forward - sway.facing;
		const float apart = limen::vector::norm( difference );
		sway.facing = limen::vector::normalize( sway.facing + difference * ( 5.0f * ( apart > 1.5f ? apart / 1.5f : 1.0f ) * dt ) );
		offset -= difference * ( 5.0f * UNIT );
		// by its pitch (degrees, down positive)
		const float pitch = std::asin( std::clamp( -axes.forward.y, -1.0f, 1.0f ) ) / RAD;
		offset -= ( axes.forward * 0.035f + axes.right * 0.03f + axes.up * 0.02f ) * ( pitch * UNIT );
		// the bob: its holder's speed across the ground, up to 320 units, a cycle of 0.45 s up and down, twice that across
		float speed = 0.0f;
		if ( holder->hasComponent<pod::PhysicsBody>() ) { const auto& v = holder->getComponent<pod::PhysicsBody>().velocity; speed = std::min( 320.0f, std::sqrt( v.x * v.x + v.z * v.z ) / UNIT ); }
		sway.bob += dt * ( speed / 320.0f );
		const auto cycleOf = [&]( double period ) { const float c = (float) ( std::fmod( sway.bob, period ) / period ); return c < 0.5f ? PI * c / 0.5f : PI + PI * ( c - 0.5f ) / 0.5f; };
		const float vertical = std::clamp( speed * 0.005f * ( 0.3f + 0.7f * std::sin( cycleOf( 0.45 ) ) ), -7.0f, 4.0f );
		const float lateral = std::clamp( speed * 0.005f * ( 0.3f + 0.7f * std::sin( cycleOf( 0.9 ) ) ), -7.0f, 4.0f );
		offset += ( axes.forward * ( vertical * 0.1f ) + pod::Vector3f{ 0, vertical * 0.1f, 0 } + axes.right * ( lateral * 0.8f ) ) * UNIT;
		// taken in hand with no draw of its own (a rigid hand model: System Shock 2's guns), it rises into view from a quarter metre below, nose down,
		// over its weapon's deploy, easing in
		float lowered = 0.0f;
		{
			const auto drawn = m.view.animations.find( "draw" );
			const auto& clip = drawn != m.view.animations.end() && !drawn->second.empty() ? drawn->second.front() : limen::stl::string( "draw" );
			if ( !( limen::animator::of( view ) && limen::animator::length( view, clip ) > 0.0f ) ) {
				float deploy = 0.4f;
				limen::property::get( self, "weapon.deploy", deploy );
				const float t = std::clamp( (float) ( now - m.run.viewSince ) / std::max( 0.05f, deploy ), 0.0f, 1.0f );
				lowered = ( 1.0f - t ) * ( 1.0f - t ) * ( 1.0f - t );
				offset -= axes.up * ( 0.25f * lowered );
			}
		}
		// in the eye's own axes; turned as it bobs (Source's pitch down less 0.4 of it, yaw left less 0.3 across, roll 0.5)
		auto& transform = view.getComponent<pod::Transform<>>();
		transform.position = m.view.offset + limen::quaternion::rotate( limen::quaternion::inverse( eye.orientation ), offset );
		transform.orientation = limen::quaternion::multiply( limen::quaternion::multiply( limen::quaternion::multiply(
			limen::quaternion::axisAngle( pod::Vector3f{ 1, 0, 0 }, -vertical * 0.4f * RAD + lowered * 0.6f ),
			limen::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, lateral * 0.3f * RAD ) ),
			limen::quaternion::axisAngle( pod::Vector3f{ 0, 0, 1 }, vertical * 0.5f * RAD ) ), m.view.orientation );
	}

	// its view's glows for the frame (a tick's, as it ticks while it has a view): each where its node is as it is drawn, coloured by the trigger that
	// fired last, its size and alpha going between theirs (C_WeaponPortalgun::DoEffectIdle's pulse), a flare's size coming back
	void glows( limen::Object& self, State& m ) {
		if ( m.view.glows.empty() || m.run.viewHidden ) return;
		static std::mt19937 random( 0x474C4F57 );
		std::uniform_real_distribution<float> uniform( 0.0f, 1.0f );
		const uint32_t last = limen::weapon::last( self );
		const double now = limen::time::current;
		float pulse = (float) std::fmod( now, 2.0 );
		if ( pulse > 1.0f ) pulse = 2.0f - pulse;
		for ( const auto& glow : m.view.glows ) {
			if ( glow.image.empty() ) continue;
			pod::Vector4f color = glow.colors.empty() ? pod::Vector4f{ 1, 1, 1, 1 } : glow.colors[std::min<size_t>( last, glow.colors.size() - 1 )];
			if ( color.w <= 0.0f ) continue;
			pod::Vector3f at; float scale = 1.0f;
			if ( !limen::inventory::onView( self, glow.node, glow.offset, at, &scale ) ) continue;
			const float t = glow.flicker ? uniform( random ) : pulse;
			float to = glow.size.y;
			if ( glow.flare > 0.0f && m.run.flared >= 0.0 ) to = std::max( to, glow.flare - glow.fade * (float) ( now - m.run.flared ) );
			limen::effect::Sprite sprite;
			sprite.image = glow.image;
			sprite.at = at;
			sprite.size = ( glow.size.x + ( to - glow.size.x ) * t ) * scale;
			sprite.color = color;
			sprite.color.w *= glow.alpha.x + ( glow.alpha.y - glow.alpha.x ) * t;
			sprite.seconds = 0.0f;
			sprite.view = true;
			sprite.blend = limen::renderer::WorldSprite::ADDITIVE;
			sprite.follow = [item = self.uid(), node = glow.node, offset = glow.offset]( pod::Vector3f& at ) { auto* gun = limen::Entity::find( item ); return gun && limen::inventory::onView( gun->as<limen::Object>(), node, offset, at ); };
			limen::effect::add( sprite );
		}
	}

	void changed( limen::Entity& entity, const limen::property::Property& ) { entity.wake(); }
	static limen::init::Registration itemProperties( []{ limen::property::bind<limen::ItemBehavior::State>( ::changed ); } );
}

namespace {
	// its place in the scene's tree: under what holds it, carried with it (a player's weapons are the player's children); let go, under the scene again.
	// Its place in the world kept as it moves, by its own transform alone (a reference to where it was would carry it with that)
	void parented( limen::Object& self, const limen::ItemBehavior::State& m ) {
		if ( !self.hasParent() ) return;
		auto& parent = self.getParent();
		limen::Entity* into = NULL;
		if ( m.run.holder ) {
			auto* holder = limen::Entity::find( m.run.holder );
			if ( holder && &parent != holder ) into = holder;
		} else if ( parent.hasComponent<limen::InventoryBehavior::State>() ) {
			auto& root = self.getRootParent();
			if ( &parent != &root ) into = &root;
		}
		if ( !into ) return;
		auto& transform = self.getComponent<pod::Transform<>>();
		if ( transform.reference ) {
			const auto world = limen::transform::flatten( transform );
			transform.position = world.position; transform.orientation = world.orientation; transform.scale = world.scale;
			transform.reference = NULL;
		}
		into->moveChild( self );
	}
}
namespace {
	limen::Object* rootOf( limen::Object& e ) {
		if ( limen::graph::instanceOf( std::as_const( e ) ) ) return &e;
		limen::Object* root = nullptr;
		return limen::graph::nodeOf( e, &root ) ? root : nullptr;
	}
	int32_t nodeNamed( limen::Object& root, const limen::stl::string& name ) {
		const auto& model = limen::graph::modelOf( root );
		for ( int32_t i = 0; i < (int32_t) model.nodes.size(); ++i ) if ( limen::graph::nameOf( model, i ) == name ) return i;
		return -1;
	}
	// the holder showing it in its hand (one with a hand node, not the player: its is its view), else none
	limen::Object* showing( limen::Object& self, const limen::ItemBehavior::State& m ) {
		if ( !m.run.hand || !m.run.holder ) return nullptr;
		auto* holder = limen::Entity::find( m.run.holder );
		if ( !holder || !holder->hasComponent<limen::InventoryBehavior::State>() || holder->getComponent<limen::InventoryBehavior::State>().hand.empty() ) return nullptr;
		if ( !limen::scene::scenes.empty() && (limen::Entity*) &limen::scene::current().getPlayer() == holder ) return nullptr;
		return &holder->as<limen::Object>();
	}
	// placed on its holder's hand node: its own node of that name laid on it (Source's bone merge), else its origin; false: neither is there yet
	bool onHand( limen::Object& self, limen::Object& holder ) {
		const auto& name = holder.getComponent<limen::InventoryBehavior::State>().hand;
		auto* hroot = ::rootOf( holder );
		const int32_t hnode = hroot ? ::nodeNamed( *hroot, name ) : -1;
		if ( hnode < 0 ) return false;
		const auto hand = limen::animator::worldOf( *hroot, hnode );
		auto& transform = self.getComponent<pod::Transform<>>();
		pod::Matrix4f grip = limen::matrix::identity();
		if ( auto* iroot = ::rootOf( self ) ) if ( const int32_t inode = ::nodeNamed( *iroot, name ); inode >= 0 ) {
			// (its node in its own space: where it is in the world, taken back off where it is)
			grip = limen::matrix::multiply( limen::matrix::inverse( limen::transform::model( transform, true ) ), limen::animator::worldOf( *iroot, inode ) );
		}
		const auto placed = limen::transform::fromMatrix( limen::matrix::multiply( hand, limen::matrix::inverse( grip ) ) );
		transform.reference = NULL;
		transform.position = placed.position;
		transform.orientation = placed.orientation;
		return true;
	}
}
bool limen::ItemBehavior::settle( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	::parented( self, m );
	// (in a hand that shows it: drawn there, not stowed)
	auto* holder = ::showing( self, m );
	const bool out = m.run.out && !( holder && ::onHand( self, *holder ) );
	const bool done = ::drawn( self, out ) & ::bodily( self, m, m.run.out );
	// stowed and not in hand: nothing of it ticks until it is let out or taken in hand; while it waits on its instance or body it ticks
	const bool frozen = done && out && !m.run.hand;
	if ( frozen != m.run.froze ) { self.freeze( frozen ); m.run.froze = frozen; }
	return done;
}
const limen::stl::string& limen::ItemBehavior::kindOf( limen::Object& self ) {
	const auto& m = this->getComponent<State>();
	if ( !m.kind.empty() ) return m.kind;
	if ( !m.name.empty() ) return m.name;
	return self.name();
}

void limen::ItemBehavior::view( limen::Object& self, limen::Object* holder ) {
	auto& m = this->getComponent<State>();
	// the last hidden now, not as it goes (frames on, its pictures already let go of: the checkerboard)
	if ( auto* had = m.run.view ? limen::Entity::find( m.run.view ) : nullptr ) { ::drawn( had->as<limen::Object>(), true ); had->as<limen::Object>().queueDeletion(); }
	m.run.view = 0;
	m.run.pending.clear();
	m.run.cues.clear();
	m.run.sway = {};
	// only the player's eye shows one
	if ( !holder || m.view.model.empty() || !holder->hasComponent<pod::Camera>() || limen::scene::scenes.empty() || &limen::scene::current().getPlayer() != holder ) return;
	float fov = m.view.fov;
	if ( fov <= 0.0f ) { fov = 90.0f; limen::property::get( *holder, "camera.settings.fov", fov ); }
	auto& entity = limen::instantiator::instantiate( "Object" ).as<limen::Object>();
	self.addChild( entity );
	entity.load( limen::inventory::viewOf( self, fov ), {} );
	auto& transform = entity.getComponent<pod::Transform<>>();
	transform.reference = &holder->getComponent<pod::Camera>().transform; // (where the eye is, as it moves)
	transform.position = m.view.offset;
	transform.orientation = m.view.orientation;
	entity.initialize();
	m.run.view = entity.uid();
	m.run.viewHidden = false;
	m.run.viewApplied = true;
	m.run.viewSince = limen::time::current;
	m.run.viewTextured = false;
	self.wake();
}
limen::stl::string limen::inventory::sound( limen::Object& item, limen::Entity& holder, const limen::stl::string& ref ) {
	if ( ref.empty() ) return "";
	limen::sound::Resolved resolved;
	if ( limen::sound::resolve( ref, &item, resolved ) ) return limen::sound::play( holder, resolved );
	return limen::sound::play( holder, ref );
}
std::shared_ptr<const limen::description::Description> limen::inventory::viewOf( limen::Object& item, float fov ) {
	if ( !item.hasComponent<limen::ItemBehavior::State>() ) return nullptr;
	const auto& m = item.getComponent<limen::ItemBehavior::State>();
	if ( m.view.model.empty() ) return nullptr;
	limen::description::Builder made;
	made.name( FMT_FORMAT( "{} (view)", item.name() ) );
	if ( !m.view.prefab.empty() ) made.prefab( item.resolveURI( m.view.prefab ) );
	made.asset( item.resolveURI( m.view.model ) );
	made.set( "graph.renderer.view", fov > 0.0f ? fov : m.view.fov > 0.0f ? m.view.fov : 90.0f );
	for ( const auto& message : made.report().messages ) LIMEN_MSG_WARNING( "{}'s view: {}", item.name(), message );
	return std::make_shared<const limen::description::Description>( made.build() );
}
bool limen::inventory::muzzle( limen::Object& item, pod::Vector3f& at, float* scale ) {
	if ( !item.hasComponent<limen::ItemBehavior::State>() ) return false;
	const auto& m = item.getComponent<limen::ItemBehavior::State>();
	return limen::inventory::onView( item, m.view.muzzle.node, m.view.muzzle.offset, at, scale );
}
bool limen::inventory::onView( limen::Object& item, const limen::stl::string& name, const pod::Vector3f& offset, pod::Vector3f& at, float* scale ) {
	if ( !item.hasComponent<limen::ItemBehavior::State>() || name.empty() ) return false;
	const auto& m = item.getComponent<limen::ItemBehavior::State>();
	auto* view = m.run.view ? limen::Entity::find( m.run.view ) : nullptr;
	auto* holder = limen::inventory::holderOf( item );
	if ( !view || !holder || !holder->hasComponent<pod::Camera>() ) return false;
	auto& root = view->as<limen::Object>();
	const auto& model = limen::graph::modelOf( root );
	const auto* node = limen::graph::find( model, name );
	if ( !node ) return false;
	// its node's place: posed by its animator, else its entity's, else its root's (a model that does not move: System Shock 2's hand models)
	const int32_t index = (int32_t) ( node - model.nodes.data() );
	pod::Matrix4f world;
	if ( limen::animator::of( root ) ) world = limen::animator::worldOf( root, index );
	else if ( auto* entity = limen::graph::entityOf( root, index ) ) world = limen::transform::model( entity->getComponent<pod::Transform<>>(), true );
	else world = limen::transform::model( root.getComponent<pod::Transform<>>(), true );
	const pod::Vector3f place = limen::matrix::multiply<float>( world, offset, 1.0f );
	// its view's lens (as the renderer's: the eye's projection, across scaled by the view's over the eye's) puts it further across the eye by that
	const auto& camera = holder->getComponent<pod::Camera>();
	float fov = m.view.fov;
	if ( fov <= 0.0f ) { fov = 90.0f; limen::property::get( *holder, "camera.settings.fov", fov ); }
	const float k = ( 1.0f / std::tan( 0.5f * fov * ( 3.14159265358979f / 180.0f ) ) ) / std::max( 1.0e-6f, std::abs( limen::camera::projection( camera )(1,1) ) );
	const auto eye = limen::transform::flatten( camera.transform );
	const auto axes = limen::transform::axes( eye );
	const pod::Vector3f from = place - eye.position;
	at = eye.position + axes.right * ( limen::vector::dot( from, axes.right ) * k ) + axes.up * ( limen::vector::dot( from, axes.up ) * k ) + axes.forward * limen::vector::dot( from, axes.forward );
	if ( scale ) *scale = k;
	return true;
}
void limen::inventory::flare( limen::Object& item ) {
	if ( item.hasComponent<limen::ItemBehavior::State>() ) item.getComponent<limen::ItemBehavior::State>().run.flared = limen::time::current;
}
bool limen::inventory::animate( limen::Object& item, const limen::stl::string& what, const limen::stl::string& then, bool held ) {
	if ( !item.hasComponent<limen::ItemBehavior::State>() ) return false;
	auto& m = item.getComponent<limen::ItemBehavior::State>();
	auto* view = m.run.view ? limen::Entity::find( m.run.view ) : nullptr;
	if ( !view ) return false;
	// its model still to come: played as it is in
	if ( !limen::animator::of( view->as<limen::Object>() ) ) { m.run.pending = what; return false; }
	m.run.pending.clear();
	// one of its clips for it, else the clip of its name
	const auto clipOf = [&]( const limen::stl::string& name ) {
		const auto found = m.view.animations.find( name );
		if ( found == m.view.animations.end() || found->second.empty() ) return name;
		return found->second[limen::random::below( found->second.size() )];
	};
	const auto clip = clipOf( what );
	// its sounds as it plays, from now (a clip played over another drops the other's)
	m.run.cues.clear();
	if ( const auto cues = m.view.sounds.find( clip ); cues != m.view.sounds.end() ) for ( const auto& cue : cues->second ) m.run.cues.emplace_back( limen::time::current + cue.at, cue.sound );
	// (from the pose it is in, not snapped to the clip's first: Source's sequence transitions, Dark's motion blends; an arm at rest into its swing)
	return limen::animator::play( view->as<limen::Object>(), clip, clipOf( then ), 1.0f, true, held );
}
const limen::property::Table& limen::ItemBehavior::Cue::properties() {
	using Self = limen::ItemBehavior::Cue;
	static const auto table = limen::property::table<Self>( "cue", {
		LIMEN_PROPERTY( at, "at", "seconds into its clip" ),
		LIMEN_PROPERTY( sound, "sound", "what is heard (its holder's)" ),
	} );
	return table;
}

const limen::property::Table& limen::ItemBehavior::Glow::properties() {
	using Self = limen::ItemBehavior::Glow;
	static const auto table = limen::property::table<Self>( "glow", {
		LIMEN_PROPERTY( node, "node", "a node of its view's model (a bone)" ),
		LIMEN_PROPERTY( offset, "offset", "where from that node, metres" ),
		LIMEN_PROPERTY( image, "image", "a picture, added to what is behind" ).file(),
		LIMEN_PROPERTY( size, "size", "metres across as its view is drawn: from, to" ),
		LIMEN_PROPERTY( alpha, "alpha", "its alpha: from, to" ),
		LIMEN_PROPERTY( flicker, "flicker", "between them at random each frame, else there and back a second each way" ),
		LIMEN_PROPERTY( colors, "colors", "by the trigger that fired last: none yet, the first, the second; no alpha: not shown" ),
		LIMEN_PROPERTY( flare, "flare", "a flare puts its size's second here, metres" ).min( 0 ),
		LIMEN_PROPERTY( fade, "fade", "and back at so many metres a second" ).min( 0 ),
	} );
	return table;
}

const limen::property::Table& limen::ItemBehavior::Reticle::properties() {
	using Self = limen::ItemBehavior::Reticle;
	static const auto table = limen::property::table<Self>( "reticle", {
		LIMEN_PROPERTY( image, "image", "a picture" ).file(),
		LIMEN_PROPERTY( font, "font", "a font, for its text" ),
		LIMEN_PROPERTY( text, "text", "what of its font it shows" ),
		LIMEN_PROPERTY( uv, "uv", "the part of its picture, 0 to 1: left, top, right, bottom" ),
		LIMEN_PROPERTY( size, "size", "how high, pixels at the Gui's scale 1 (it grows with the Gui)" ).min( 0 ),
		LIMEN_PROPERTY( additive, "additive", "a picture that adds to what is behind it: its brightness its alpha" ),
		LIMEN_PROPERTY( aspect, "aspect", "its width over its height" ).min( 0 ),
		LIMEN_PROPERTY( at, "at", "from the middle, in its own widths and heights (+y up)" ),
		LIMEN_PROPERTY( color, "color", "its tint" ),
		LIMEN_PROPERTY( portal, "portal", "a portal gun's trigger (1, 2) it shows the portal of; 0 none" ),
		LIMEN_PROPERTY( when, "when", "shown as that portal may (1) or may not (2) be put where it aims; 0 always" ),
		LIMEN_PROPERTY( alone, "alone", "shown only while its gun fires that portal and not the other" ),
	} );
	return table;
}

void limen::ItemBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	if ( m.stowed && !m.run.holder ) m.run.out = true; // (until what holds it takes it in)
	m.stack = std::max<uint32_t>( 1, m.stack );
	limen::io::attach( self );
	limen::io::declare( self, limen::io::Input{ "Use", Kind::NONE, "taken by who uses it, when that takes", []( limen::Entity& e, const limen::io::Message& msg ) {
		auto& item = e.getComponent<State>();
		auto* user = limen::Entity::find( msg.activator );
		if ( !item.take || item.run.holder || !user || !user->hasComponent<limen::InventoryBehavior::State>() || !user->getComponent<limen::InventoryBehavior::State>().takes ) return;
		limen::inventory::give( user->as<limen::Object>(), e.as<limen::Object>() );
	} } );
	limen::io::declare( self, limen::io::Output{ "OnTaken", Kind::NONE, "something took it (the activator)" } );
	limen::io::declare( self, limen::io::Output{ "OnPlayerPickup", Kind::NONE, "the player took it" } );
	limen::io::declare( self, limen::io::Output{ "OnDropped", Kind::NONE, "what held it let it go (the activator)" } );
}
void limen::ItemBehavior::tick( limen::Object& self ) {
	const uint32_t token = this->wakeToken();
	auto& m = this->getComponent<State>();
	// in the hand of the player in control, one that is used: an attack's press uses one (it ticks while in hand)
	const bool usable = m.run.hand && ( m.use.heal > 0.0f || m.use.full || m.use.charge > 0.0f );
	if ( usable ) {
		auto* holder = limen::inventory::holderOf( self );
		const bool down = holder && limen::inventory::controls( *holder ) && limen::inputs::action( "attack" );
		const bool pressed = down && !m.run.attack;
		m.run.attack = down;
		if ( pressed ) limen::inventory::use( *holder, self );
	}
	// in the player's hand with no view (as a load gives it back): its view made
	if ( m.run.hand && !m.run.view && !m.view.model.empty() ) if ( auto* holder = limen::inventory::holderOf( self ) ) view( self, holder );
	// its view: idle once its model is in and nothing plays (it ticks while it has one)
	if ( auto* view = m.run.view ? limen::Entity::find( m.run.view ) : nullptr ) {
		auto* animator = limen::animator::of( view->as<limen::Object>() );
		if ( animator && !m.run.pending.empty() ) limen::inventory::animate( self, limen::stl::string( m.run.pending ) );
		if ( animator && animator->sequence.empty() ) limen::inventory::animate( self, "idle" );
		// its clip's sounds as they come
		if ( !m.run.cues.empty() ) if ( auto* holder = limen::inventory::holderOf( self ) ) {
			for ( auto it = m.run.cues.begin(); it != m.run.cues.end(); ) {
				if ( limen::time::current < it->first ) { ++it; continue; }
				limen::inventory::sound( self, *holder, it->second );
				it = m.run.cues.erase( it );
			}
		}
		::sway( self, m, view->as<limen::Object>() );
		::glows( self, m );
		// seen from the player's eye only: hidden while the editor's looks, and until its pictures are in (a second at most: one that never comes), in
		// by the tick before: the scene's images are given to the renderer once a frame, and a picture a loader made after that went is the missing
		// one (the checkerboard) to the frame that first draws it (seen at a high frame rate, where a tick follows a loader's work sooner)
		const bool textured = ::textured( view->as<limen::Object>() );
		const bool waiting = !( textured && m.run.viewTextured ) && limen::time::current - m.run.viewSince < 1.0;
		m.run.viewTextured = textured;
		// (until it is so on all of its parts: a hide asked of a view whose model was still loading, as a level change's is, took some of them)
		if ( const bool unseen = limen::editor::editing() || waiting; unseen != m.run.viewHidden || !m.run.viewApplied ) {
			m.run.viewHidden = unseen;
			m.run.viewApplied = ::drawn( view->as<limen::Object>(), unseen );
		}
		settle( self );
		return;
	}
	// (in hand it stays awake: its weapon reads its triggers each tick, one with no view as much as one with: System Shock 2's melee weapons)
	if ( settle( self ) && !usable && !m.run.hand ) this->sleepAt( limen::scene::SLEEP_MOVER, token );
}
static limen::init::Registration ItemBehaviorSleeper( []{ limen::scene::registerSleeper( &limen::ItemBehavior::tick, limen::scene::SLEEP_MOVER ); } );
void limen::ItemBehavior::render( limen::Object& self ) {}
void limen::ItemBehavior::destroy( limen::Object& self ) { view( self, NULL ); }
#undef this

const limen::property::Table& limen::ItemBehavior::State::properties() {
	using Self = limen::ItemBehavior::State;
	static const auto table = limen::property::table<Self>( "item", {
		LIMEN_PROPERTY( name, "item.name", "as shown; its entity's name when empty" ),
		LIMEN_PROPERTY( slot, "item.slot", "1 to 9: held in hand, chosen by that key; 0 never in hand" ).min( 0 ).max( 9 ),
		LIMEN_PROPERTY( count, "item.count", "how many it is" ).min( 1 ),
		LIMEN_PROPERTY( stack, "item.stack", "most in one: one of its kind is added where one has room" ).min( 1 ),
		LIMEN_PROPERTY( kind, "item.kind", "what stacks with it; its name when empty" ),
		LIMEN_PROPERTY( take, "item.take", "a use takes it, by one that takes" ),
		LIMEN_PROPERTY( touch, "item.touch", "touching it takes it, by one that takes" ),
		LIMEN_PROPERTY( most, "item.most", "the most of its kind one holds: past it is lost as it is taken; 0 no limit" ).min( 0 ),
		LIMEN_PROPERTY( unique, "item.unique", "one of its kind is all one holds: another is not taken" ),
		LIMEN_PROPERTY( heal, "item.heal", "health given to who takes it, and it is gone; none taken at full health" ).min( 0 ),
		LIMEN_PROPERTY( armor, "item.armor", "armour given to who takes it, up to its most, and it is gone" ).min( 0 ),
		LIMEN_PROPERTY( sound, "item.sound", "heard by who takes it as it is taken" ).file(),
		LIMEN_PROPERTY( keep, "item.keep", "never let go: not dropped, not given on" ),
		LIMEN_PROPERTY( stowed, "item.stowed", "in something from its start: out of the world until taken in" ),
		LIMEN_PROPERTY( use.heal, "item.use.heal", "a use of it: health given; none used at full health" ).min( 0 ),
		LIMEN_PROPERTY( use.full, "item.use.full", "a use of it: all of its holder's health given" ),
		LIMEN_PROPERTY( use.charge, "item.use.charge", "a use of it: the emptiest charged weapon's charge filled by so much of it (1 full)" ).min( 0 ),
		LIMEN_PROPERTY( use.sound, "item.use.sound", "heard as it is used" ).file(),
		LIMEN_PROPERTY( view.model, "item.view.model", "what it is in hand, seen from the player's eye (a view model): a model; none: nothing" ).file(),
		LIMEN_PROPERTY( view.prefab, "item.view.prefab", "what its view is made from under its model" ).file(),
		LIMEN_PROPERTY( view.fov, "item.view.fov", "its view's field of view, degrees up and down as the camera's; 0 the eye's" ).min( 0 ),
		LIMEN_PROPERTY( view.offset, "item.view.offset", "its view from the eye, metres: right, up, forward" ),
		LIMEN_PROPERTY( view.orientation, "item.view.orientation", "its view turned so in the eye's axes (a model that faces another way)" ),
		LIMEN_PROPERTY( view.muzzle.node, "item.view.muzzle.node", "where its shots leave its view: a node of its model (a bone)" ),
		LIMEN_PROPERTY( view.muzzle.offset, "item.view.muzzle.offset", "where from that node, metres" ),
		LIMEN_PROPERTY( view.glows, "item.view.glows", "pictures on its view while in hand, at its model's nodes, by the trigger that fired last" ),
		LIMEN_PROPERTY( view.animations, "item.view.animations", "its view's clips by what it does (idle, draw, fire, fire2, empty, reload, hit, miss), one picked" ),
		LIMEN_PROPERTY( view.sounds, "item.view.sounds", "its view's clips' sounds by the clip's name: at seconds into it, a sound" ),
		LIMEN_PROPERTY( crosshair, "item.crosshair", "what it shows in the middle of the screen while in hand, in pieces; none: the HUD's own" ),
	} );
	return table;
}
// what holds it, how many it is, whether it is out of the world and in hand
void limen::ItemBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {
	writer.u8( 1 );
	writer.entity( run.holder );
	writer.u32( count );
	writer.u8( ( run.out ? 1 : 0 ) | ( run.hand ? 2 : 0 ) );
}
void limen::ItemBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {
	if ( reader.u8() != 1 ) return;
	const size_t holder = reader.entity();
	const uint32_t had = reader.u32();
	const uint8_t flags = reader.u8();
	if ( !reader.ok() ) return;
	run.holder = holder;
	count = std::max<uint32_t>( 1, had );
	run.out = ( flags & 1 ) != 0;
	run.hand = ( flags & 2 ) != 0;
	self.wake(); // (settled again on its tick)
}
