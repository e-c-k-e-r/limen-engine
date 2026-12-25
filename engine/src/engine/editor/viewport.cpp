#include "common.h"

#if LIMEN_USE_IMGUI
// what the viewport draws over the scene (grid, marks, shapes, outlines, bones) and what a click in it hits
namespace limen::editor::internal {
	pod::Vector3f worldPosition( limen::Object& entity );

	// the floor grid (y = 0) around the point under the eye, a power of ten apart suited to the eye's height, every tenth line brighter, and the world axes
	void grid() {
		const auto placed = limen::editor::transformOf( ::orbit );
		const auto eye = placed.position;
		const auto forward = limen::transform::axes( placed ).forward;
		// a side orthographic view draws the grid in its plane through the pivot
		const int k = ::lens.ortho && std::fabs( forward.y ) < 0.7f ? ( std::fabs( forward.x ) > std::fabs( forward.z ) ? 0 : 2 ) : 1;
		const int a = k == 0 ? 2 : 0, b = k == 1 ? 2 : 1;
		const float ground = ::mapper.on ? ::mapper.height : 0.0f; // Map mode's at the height its tools draw on
		const float span = ::lens.ortho ? 2.0f * ::orbit.distance * std::tan( ::lens.fov * 0.5f ) : std::max( std::fabs( eye.y - ground ), 1.0f );
		const float spacing = ::mapper.on ? ::mapper.step : std::pow( 10.0f, std::floor( std::log10( ::lens.ortho ? std::max( span * 0.25f, 1.0e-3f ) : span ) ) ); // Mapping mode uses its own grid
		const float every = ::mapper.on ? 8.0f : 10.0f; // brighter line period; a power of two in Mapping mode
		const int cells = 40;
		const float extent = spacing * cells;
		const float plane = k == 1 ? ground - std::max( 0.005f, span * 0.002f ) : ::orbit.pivot[k]; // just under a floor there, which hides it as Blender's does; too near and the lines z-fight
		pod::Vector3f centre = {};
		centre[a] = std::round( eye[a] / spacing ) * spacing; centre[b] = std::round( eye[b] / spacing ) * spacing; centre[k] = plane;
		const auto at = [&]( float u, float v ) { pod::Vector3f p = {}; p[k] = plane; p[a] = u; p[b] = v; return p; };
		const pod::Vector4f minor = { 0.28f, 0.28f, 0.3f, 1 }, major = { 0.45f, 0.45f, 0.48f, 1 };
		for ( int i = -cells; i <= cells; ++i ) {
			const float u = centre[a] + i * spacing, v = centre[b] + i * spacing;
			const bool uMajor = std::fmod( std::round( u / spacing ), every ) == 0, vMajor = std::fmod( std::round( v / spacing ), every ) == 0;
			if ( std::fabs( u ) > spacing * 0.5f ) limen::debug::drawLine( at( u, centre[b] - extent ), at( u, centre[b] + extent ), uMajor ? major : minor );
			if ( std::fabs( v ) > spacing * 0.5f ) limen::debug::drawLine( at( centre[a] - extent, v ), at( centre[a] + extent, v ), vMajor ? major : minor );
		}
		// world axes through the origin: x red, y green, z blue
		const pod::Vector4f axes[3] = { { 0.85f, 0.2f, 0.2f, 1 }, { 0.3f, 0.8f, 0.3f, 1 }, { 0.2f, 0.4f, 0.9f, 1 } };
		limen::debug::drawLine( at( centre[a] - extent, 0 ), at( centre[a] + extent, 0 ), axes[a] );
		limen::debug::drawLine( at( 0, centre[b] - extent ), at( 0, centre[b] + extent ), axes[b] );
		if ( k == 1 ) limen::debug::drawLine( { 0, 0, 0 }, { 0, spacing * 5, 0 }, axes[1] );
	}
	// joints of the scene's skeletons this frame: drawn as bones when one is selected, not as marks
	limen::stl::unordered_set<const limen::Entity*> joints;
	void findJoints() {
		::joints.clear();
		auto& scene = limen::scene::current();
		for ( auto* entity : scene.getGraph() ) {
			if ( !limen::graph::instanceOf( *entity ) ) continue;
			const auto& model = limen::graph::modelOf( *entity );
			if ( model.skins.empty() ) continue;
			auto& resources = limen::graph::ofHolder<limen::graph::Resources>( *entity );
			for ( const auto& name : model.skins ) for ( auto index : resources.skins[name].joints ) if ( auto* joint = index < (int32_t) model.nodes.size() ? limen::graph::entityOf( *entity, index ) : NULL ) ::joints.insert( joint );
		}
	}
	template<typename F> void bodiless( F each ) {
		auto& scene = limen::scene::current();
		for ( auto* entity : scene.getGraph() ) {
			auto* object = (limen::Object*) entity;
			if ( object == &scene || object == ::cameraEntity || object->hasComponent<pod::PhysicsBody>() || !object->hasComponent<pod::Transform<>>() || object->hasComponent<limen::gui::Root>() || ::joints.count( object ) ) continue;
			each( *object, limen::transform::flatten( object->getComponent<pod::Transform<>>() ).position );
		}
	}
	// the body the ray hits, or a nearer bodiless entity within a few pixels of the mouse
	limen::Object* pick( const pod::Vector2i& at ) {
		auto& scene = limen::scene::current();
		const auto ray = ::rayAt( at );
		const auto view = ::view();
		limen::Object* picked = NULL;
		float nearest = FLT_MAX;
		if ( scene.hasComponent<limen::physics::World>() ) {
			limen::physics::refresh( limen::physics::getWorld() ); // what was mapped or added while paused (no step since) is hit, what was taken out is not
			auto hit = limen::physics::rayCast( ray, limen::physics::getWorld(), ::reach(), ::CLICKED );
			// skip a body the eye is inside, like the player's where the editor opens
			if ( hit.hit && hit.contact.penetration <= 0.0f ) hit = limen::physics::rayCast( ray, limen::physics::getWorld(), hit.body, ::reach(), ::CLICKED );
			if ( hit.hit && hit.body && hit.body->object ) { picked = hit.body->object; nearest = hit.contact.penetration; }
		}
		float closest = 12.0f; // pixels
		::bodiless( [&]( limen::Object& object, const pod::Vector3f& position ) {
			const auto screen = ::onScreen( position );
			if ( screen.z <= ::lens.clip.x ) return;
			const float off = std::hypot( screen.x - at.x, screen.y - at.y );
			const float away = limen::vector::norm( position - ray.origin );
			// marks are 5 pixel crosses (marks()): one on or just inside what the ray hits, a spawn on the floor, still counts
			if ( off < closest && away < nearest + 5.0f * view.pixel( position ) ) { closest = off; picked = &object; nearest = away; }
		});
		// a skinned model by its bones: it has no body to hit
		float boned = 10.0f * limen::gui::scale();
		const pod::Vector2f mouse = { at.x + 0.5f, at.y + 0.5f };
		for ( auto* owner : scene.getGraph() ) {
			if ( !limen::graph::instanceOf( *owner ) ) continue;
			const auto& model = limen::graph::modelOf( *owner );
			if ( model.skins.empty() ) continue;
			auto& resources = limen::graph::ofHolder<limen::graph::Resources>( *owner );
			auto& root = *(limen::Object*) owner;
			// a node with an entity, or a bone the Animator poses without one, where it is now
			const auto shown = [&]( int32_t index ) { return 0 <= index && index < (int32_t) model.nodes.size() && ( limen::graph::entityOf( root, index ) || ( index < (int32_t) model.bones.size() && model.bones[index] ) ); };
			const auto placed = [&]( int32_t index ) { return limen::matrix::multiply<float>( limen::animator::worldOf( root, index ), pod::Vector3f{ 0, 0, 0 }, 1.0f ); };
			for ( const auto& name : model.skins ) for ( auto index : resources.skins[name].joints ) {
				if ( index < 0 || index >= (int32_t) model.nodes.size() ) continue;
				const auto& node = model.nodes[index];
				if ( !shown( index ) || !shown( node.parent ) ) continue;
				const auto head = placed( node.parent ), tail = placed( index );
				const auto a = view.project( head ), b = view.project( tail );
				if ( a.z <= 0.0f || b.z <= 0.0f ) continue;
				const pod::Vector2f ab = { b.x - a.x, b.y - a.y };
				const float span = ab.x * ab.x + ab.y * ab.y;
				const float t = span > 1.0e-6f ? std::clamp( ( ( mouse.x - a.x ) * ab.x + ( mouse.y - a.y ) * ab.y ) / span, 0.0f, 1.0f ) : 0.0f;
				const float off = std::hypot( a.x + ab.x * t - mouse.x, a.y + ab.y * t - mouse.y );
				const float away = limen::vector::norm( head + ( tail - head ) * t - ray.origin );
				if ( off < boned && away < nearest ) { boned = off; picked = (limen::Object*) owner; nearest = away; }
			}
		}
		return picked;
	}
	// the selected skinned model's skeleton (selected by the model, a mesh or a bone): each joint and its parent joint
	struct Bone { limen::Object* joint = NULL; limen::Object* parent = NULL; };
	limen::stl::vector<Bone> skeleton;
	limen::Object* hoveredJoint = NULL;
	size_t handledUid = 0;
	void handleBones( limen::Object* root ) {
		auto* held = ::inScene( ::handledUid );
		if ( held == root ) return;
		const auto each = []( limen::Object& owner, auto f ) {
			const auto& model = limen::graph::modelOf( owner );
			auto& resources = limen::graph::ofHolder<limen::graph::Resources>( owner );
			for ( const auto& name : model.skins ) for ( auto index : resources.skins[name].joints ) f( index );
		};
		if ( held ) each( *held, [&]( int32_t index ) { limen::animator::detach( *held, index, limen::animator::EDITOR ); } );
		::handledUid = root ? root->uid() : 0;
		if ( root ) each( *root, [&]( int32_t index ) { limen::animator::attach( *root, index, limen::animator::EDITOR ); } );
	}
	void findSkeleton() {
		::skeleton.clear();
		auto* chosen = ::selection();
		limen::Object* root = NULL;
		if ( chosen ) { if ( limen::graph::instanceOf( *chosen ) ) root = chosen; else limen::graph::nodeOf( *chosen, &root ); }
		if ( root && limen::graph::modelOf( *root ).skins.empty() ) root = NULL;
		::handleBones( root );
		if ( !root ) return;
		const auto& model = limen::graph::modelOf( *root );
		auto& resources = limen::graph::ofHolder<limen::graph::Resources>( *root );
		limen::stl::unordered_set<int32_t> in;
		for ( const auto& name : model.skins ) for ( auto index : resources.skins[name].joints ) in.insert( index );
		for ( auto index : in ) {
			auto* joint = index < (int32_t) model.nodes.size() ? limen::graph::entityOf( *root, index ) : NULL;
			if ( !joint ) continue;
			const auto& node = model.nodes[index];
			Bone bone; bone.joint = joint;
			if ( in.count( node.parent ) ) bone.parent = limen::graph::entityOf( *root, node.parent );
			::skeleton.emplace_back( bone );
		}
	}
	pod::Vector3f worldPosition( limen::Object& entity ) { return limen::transform::flatten( entity.getComponent<pod::Transform<>>() ).position; }
	// the joint whose dot the mouse is on
	limen::Object* jointAt( const pod::Vector2f& at ) {
		const auto view = ::view();
		limen::Object* nearest = NULL;
		float best = 8.0f * limen::gui::scale();
		for ( auto& bone : ::skeleton ) {
			const auto p = view.project( ::worldPosition( *bone.joint ) );
			if ( p.z <= 0.0f ) continue;
			const float d = std::hypot( p.x - at.x, p.y - at.y );
			if ( d < best ) { best = d; nearest = bone.joint; }
		}
		return nearest;
	}
	// drawn over everything so bones inside bodies show: a diamond per bone, a dot per joint; selected orange, hovered yellow
	void drawSkeleton() {
		if ( ::skeleton.empty() ) return;
		const auto view = ::view();
		const float toGui = (float) limen::renderer::settings::width / ::viewport().x / limen::gui::scale();
		auto* chosen = ::selection();
		const pod::Vector4f plain = { 0.6f, 0.7f, 0.9f, 0.85f }, picked = { 1.0f, 0.55f, 0.1f, 1.0f }, lit = { 1.0f, 0.85f, 0.2f, 1.0f };
		auto colourOf = [&]( const limen::Object* joint ) { return joint == chosen ? picked : joint == ::hoveredJoint ? lit : plain; };
		for ( auto& bone : ::skeleton ) {
			if ( !bone.parent ) continue;
			const auto a = view.project( ::worldPosition( *bone.parent ) ), b = view.project( ::worldPosition( *bone.joint ) );
			if ( a.z <= 0.0f || b.z <= 0.0f ) continue;
			const pod::Vector2f head = { a.x * toGui, a.y * toGui }, tail = { b.x * toGui, b.y * toGui };
			const pod::Vector2f along = tail - head;
			const float length = std::sqrt( along.x * along.x + along.y * along.y );
			if ( length < 1.0f ) continue;
			const pod::Vector2f side = pod::Vector2f{ -along.y, along.x } * ( std::clamp( length * 0.12f, 1.5f, 7.0f ) / length );
			const pod::Vector2f waist = head + along * 0.15f;
			auto colour = colourOf( bone.parent ); // a bone takes its head joint's colour
			auto fill = colour; fill.w = 0.25f;
			limen::gui::quad( head, waist + side, tail, waist - side, fill );
			limen::gui::line( head, waist + side, 1.5f, colour ); limen::gui::line( waist + side, tail, 1.5f, colour );
			limen::gui::line( tail, waist - side, 1.5f, colour ); limen::gui::line( waist - side, head, 1.5f, colour );
		}
		for ( auto& bone : ::skeleton ) {
			const auto p = view.project( ::worldPosition( *bone.joint ) );
			if ( p.z <= 0.0f ) continue;
			const float r = bone.joint == chosen || bone.joint == ::hoveredJoint ? 4.0f : 3.0f;
			limen::gui::rect( { p.x * toGui - r, p.y * toGui - r, r * 2.0f, r * 2.0f }, colourOf( bone.joint ) );
		}
	}
	void handlePointer( const pod::Vector2i& mouse, bool panel, bool snapping ) {
		using namespace limen::inputs::kbm::states;
		auto* chosen = ::selection();
		const bool movable = chosen && chosen->hasComponent<pod::Transform<>>();
		const auto view = ::view();
		const pod::Vector2f at = { mouse.x + 0.5f, mouse.y + 0.5f };
		const bool press = ::pressed( Mouse1 );
		if ( ::mapShape( mouse, panel, press, snapping ) ) return; // Mapping mode's element handles
		if ( ::gizmo.active != limen::gizmo::NONE ) {
			if ( !Mouse1 || !movable ) { limen::gizmo::end( ::gizmo ); if ( ::mapper.moving && chosen ) ::commitMapMove( *chosen ); else ::commit(); ::mapper.moving = false; ::warped = {}; return; }
			const auto before = chosen->getComponent<pod::Transform<>>();
			// the mouse as if unwrapped; a mapped object snaps to the map grid unless Ctrl is held, as Hammer's, the reverse of the rest
			const bool gridded = ::mapper.moving && ::mapper.on;
			::gizmo.snaps[0] = gridded ? ::mapper.step : 0.25f;
			::put( *chosen, limen::gizmo::drag( ::gizmo, view, { at.x + ::warped.x, at.y + ::warped.y }, gridded ? !snapping : snapping ) );
			if ( !::mapper.moving ) ::recordMove( *chosen, before ); // a mapped object's place is written into the map when the drag ends
			const auto jump = limen::gui::wrapMouse();
			::warped = { ::warped.x - jump.x, ::warped.y - jump.y };
			return;
		}
		if ( ::mapHandle( mouse, panel, press ) ) return; // a click a mapper tool takes is not a pick
		if ( movable && !panel ) limen::gizmo::hover( ::gizmo, view, ::worldOf( *chosen ), at ); else ::gizmo.hovered = limen::gizmo::NONE;
		::hoveredJoint = panel || ::gizmo.hovered != limen::gizmo::NONE ? NULL : ::jointAt( at );
		if ( !press || panel ) return;
		if ( movable && limen::gizmo::begin( ::gizmo, view, ::worldOf( *chosen ), at ) ) {
			::warped = {};
			if ( ::mappedId( *chosen ) ) { ::commit(); ::mapper.moving = true; limen::stl::writer w; limen::geom::toStream( ::mapper.geom, w ); ::mapper.before = w.data(); }
			else { ::begin( *chosen ); ::markMoving(); }
			return;
		}
		if ( ::hoveredJoint ) { ::choose( ::hoveredJoint ); return; }
		::choose( ::pick( mouse ) );
	}
	void box( const pod::AABB& bounds, const pod::Vector4f& colour ) {
		const auto& a = bounds.min; const auto& b = bounds.max;
		const pod::Vector3f c[8] = { { a.x, a.y, a.z }, { b.x, a.y, a.z }, { b.x, b.y, a.z }, { a.x, b.y, a.z }, { a.x, a.y, b.z }, { b.x, a.y, b.z }, { b.x, b.y, b.z }, { a.x, b.y, b.z } };
		const int edges[12][2] = { { 0, 1 }, { 1, 2 }, { 2, 3 }, { 3, 0 }, { 4, 5 }, { 5, 6 }, { 6, 7 }, { 7, 4 }, { 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 } };
		for ( auto& e : edges ) limen::debug::drawLine( c[e[0]], c[e[1]], colour );
	}
	// a cross `size` long in the world
	void crossOf( const pod::Vector3f& at, float size, const pod::Vector4f& colour ) {
		limen::debug::drawLine( at - pod::Vector3f{ size, 0, 0 }, at + pod::Vector3f{ size, 0, 0 }, colour );
		limen::debug::drawLine( at - pod::Vector3f{ 0, size, 0 }, at + pod::Vector3f{ 0, size, 0 }, colour );
		limen::debug::drawLine( at - pod::Vector3f{ 0, 0, size }, at + pod::Vector3f{ 0, 0, size }, colour );
	}
	// a cross the same size on screen wherever it is
	void cross( const pod::Vector3f& at, float pixels, const pod::Vector4f& colour ) {
		const auto eye = limen::editor::transformOf( ::orbit ).position;
		::crossOf( at, pixels * 2.0f * std::tan( ::lens.fov * 0.5f ) * limen::vector::norm( at - eye ) / ::viewport().y, colour );
	}
	// a box in a transform's space
	void turnedBox( const pod::AABB& local, const pod::Transform<>& t, const pod::Vector4f& colour ) {
		pod::Vector3f c[8];
		for ( int i = 0; i < 8; ++i ) {
			const pod::Vector3f corner = { i & 1 ? local.max.x : local.min.x, i & 2 ? local.max.y : local.min.y, i & 4 ? local.max.z : local.min.z };
			c[i] = t.position + limen::quaternion::rotate( t.orientation, corner * t.scale );
		}
		const int edges[12][2] = { { 0, 1 }, { 2, 3 }, { 4, 5 }, { 6, 7 }, { 0, 2 }, { 1, 3 }, { 4, 6 }, { 5, 7 }, { 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 } };
		for ( auto& e : edges ) limen::debug::drawLine( c[e[0]], c[e[1]], colour );
	}
	void circle( const pod::Vector3f& centre, const pod::Vector3f& u, const pod::Vector3f& v, float radius, const pod::Vector4f& colour ) {
		const int count = 32;
		for ( int k = 0; k < count; ++k ) {
			const float a = 2.0f * PI * k / count, b = 2.0f * PI * ( k + 1 ) / count;
			limen::debug::drawLine( centre + ( u * std::cos( a ) + v * std::sin( a ) ) * radius, centre + ( u * std::cos( b ) + v * std::sin( b ) ) * radius, colour );
		}
	}
	// padded out a little, or lines on its faces z-fight them
	pod::AABB padded( const pod::AABB& box ) {
		const pod::Vector3f out = limen::vector::max( ( box.max - box.min ) * 0.02f, pod::Vector3f{ 0.005f, 0.005f, 0.005f } );
		return { box.min - out, box.max + out };
	}
	float padded( float radius ) { return radius * 1.02f + 0.005f; }
	// a body's physics shape; a mesh or hull by its box, since its triangles could be a whole map
	void shape( const pod::PhysicsBody& body, const pod::Vector4f& colour ) {
		for ( const pod::PhysicsBody* part = &body; part; part = part->next ) {
			const auto t = impl::getTransform( *part );
			const auto& collider = part->collider;
			const auto x = limen::quaternion::rotate( t.orientation, pod::Vector3f{ 1, 0, 0 } ), y = limen::quaternion::rotate( t.orientation, pod::Vector3f{ 0, 1, 0 } ), z = limen::quaternion::rotate( t.orientation, pod::Vector3f{ 0, 0, 1 } );
			switch ( collider.type ) {
				case pod::ShapeType::OBB: ::turnedBox( ::padded( pod::AABB{ collider.obb.center - collider.obb.extent, collider.obb.center + collider.obb.extent } ), t, colour ); break;
				case pod::ShapeType::SPHERE: {
					const float r = ::padded( impl::radiusOf( *part ) );
					::circle( t.position, x, y, r, colour ); ::circle( t.position, x, z, r, colour ); ::circle( t.position, y, z, r, colour );
				} break;
				case pod::ShapeType::CAPSULE: {
					const auto up = limen::quaternion::rotate( t.orientation, collider.capsule.up * t.scale );
					const float length = limen::vector::norm( up ), r = ::padded( impl::radiusOf( *part ) );
					const auto along = length > 1.0e-6f ? up * ( 1.0f / length ) : y;
					const auto across = std::fabs( limen::vector::dot( along, x ) ) < 0.9f ? limen::vector::normalize( limen::vector::cross( along, x ) ) : limen::vector::normalize( limen::vector::cross( along, z ) );
					const auto other = limen::vector::cross( along, across );
					for ( float end : { 1.0f, -1.0f } ) { ::circle( t.position + up * end, across, other, r, colour ); ::circle( t.position + up * end, along, across, r, colour ); ::circle( t.position + up * end, along, other, r, colour ); }
					for ( const auto& side : { across, other } ) for ( float s : { 1.0f, -1.0f } ) limen::debug::drawLine( t.position + up + side * ( r * s ), t.position - up + side * ( r * s ), colour );
				} break;
				case pod::ShapeType::MESH:
				case pod::ShapeType::CONVEX_HULL:
					if ( collider.mesh.bvh ) { ::turnedBox( ::padded( collider.mesh.bvh->rootBounds ), t, colour ); break; }
					[[fallthrough]];
				default: ::box( ::padded( impl::computeAABB( *part ) ), colour ); break;
			}
		}
	}
	// a node's mesh by its primitives' local box
	bool meshBox( limen::Object& root, int32_t index, const pod::Vector4f& colour ) {
		const auto& model = limen::graph::modelOf( root );
		const auto& node = model.nodes[index];
		auto* entity = limen::graph::entityOf( root, index );
		if ( node.mesh < 0 || node.mesh >= (int32_t) model.meshes.size() || !entity ) return false;
		auto& resources = limen::graph::ofHolder<limen::graph::Resources>( root );
		auto it = resources.primitives.map.find( model.meshes[node.mesh] );
		if ( it == resources.primitives.map.end() || it->second.empty() ) return false;
		pod::AABB bounds = { it->second.front().instance.bounds.min, it->second.front().instance.bounds.max };
		for ( const auto& primitive : it->second ) { bounds.min = limen::vector::min( bounds.min, primitive.instance.bounds.min ); bounds.max = limen::vector::max( bounds.max, primitive.instance.bounds.max ); }
		::turnedBox( ::padded( bounds ), limen::transform::flatten( entity->getComponent<pod::Transform<>>() ), colour );
		return true;
	}
	// the selection's body shape, else its meshes' boxes, else a mark
	void volume( limen::Object& entity, const pod::Vector4f& colour ) {
		if ( entity.hasComponent<pod::PhysicsBody>() ) { ::shape( entity.getComponent<pod::PhysicsBody>(), colour ); return; }
		// a skinned model by its posed skeleton: its mesh boxes are of the bind pose
		if ( !::skeleton.empty() && !::joints.count( &entity ) ) {
			pod::AABB around = { ::worldPosition( *::skeleton.front().joint ), ::worldPosition( *::skeleton.front().joint ) };
			for ( auto& bone : ::skeleton ) { const auto p = ::worldPosition( *bone.joint ); around.min = limen::vector::min( around.min, p ); around.max = limen::vector::max( around.max, p ); }
			const float pad = limen::vector::norm( around.max - around.min ) * 0.15f; // the top joint is the neck, the head is past it
			::box( { around.min - pod::Vector3f{ pad, pad, pad }, around.max + pod::Vector3f{ pad, pad, pad } }, colour );
			return;
		}
		limen::Object* root = NULL; int32_t index = -1;
		if ( ::nodeOf( entity, root, index ) && ::meshBox( *root, index, colour ) ) return;
		if ( limen::graph::instanceOf( entity ) ) {
			bool any = false;
			for ( int32_t i = 0; i < (int32_t) limen::graph::modelOf( entity ).nodes.size(); ++i ) any = ::meshBox( entity, i, colour ) || any;
			if ( any ) return;
		}
		if ( entity.hasComponent<pod::Transform<>>() ) ::cross( limen::transform::flatten( entity.getComponent<pod::Transform<>>() ).position, 10.0f, colour );
	}
	// the selection's physics joints and the bodies at their other ends
	void constraintsOf( limen::Object& entity ) {
		if ( !entity.hasComponent<pod::PhysicsBody>() ) return;
		const auto& body = entity.getComponent<pod::PhysicsBody>();
		if ( !body.world ) return;
		for ( const auto* constraint : body.world->constraints ) {
			if ( constraint->a != &body && constraint->b != &body ) continue;
			impl::drawConstraint( *constraint, true );
			const auto* other = constraint->a == &body ? constraint->b : constraint->a;
			if ( other ) ::shape( *other, { 1.0f, 0.55f, 0.1f, 0.4f } );
		}
	}
	// render objects of an entity and its children, up to what the pass takes
	void objectsOf( limen::Object& entity, limen::stl::vector<limen::renderer::ObjectId>& objects, size_t depth = 0 ) {
		const auto add = [&]( const limen::Object& root, int32_t index ) {
			const auto object = limen::graph::objectOf( root, index );
			if ( limen::graph::modelOf( root ).nodes[index].mesh < 0 || !object || objects.size() >= 64 ) return;
			if ( std::find( objects.begin(), objects.end(), object ) == objects.end() ) objects.emplace_back( object );
		};
		limen::Object* root = NULL; int32_t index = -1;
		if ( ::nodeOf( entity, root, index ) ) add( *root, index );
		else if ( limen::graph::instanceOf( entity ) ) { for ( int32_t i = 0; i < (int32_t) limen::graph::modelOf( entity ).nodes.size(); ++i ) add( entity, i ); }
		if ( depth < 8 ) for ( auto* child : entity.getChildren() ) ::objectsOf( *(limen::Object*) child, objects, depth + 1 );
	}
	size_t outlineCount = 0;
	// outlines the selection's render objects if the renderer has the pass; returns how many
	size_t outline( limen::Object* chosen ) {
		auto& scene = limen::scene::current();
		if ( !scene.hasComponent<pod::SceneView>() ) return 0;
		limen::stl::vector<limen::renderer::ObjectId> objects;
		if ( chosen && ::editorSettings.selection != Look::SHAPE ) ::objectsOf( *chosen, objects );
		limen::renderer::PostParams values;
		if ( !objects.empty() ) {
			values["scale"] = { limen::gui::scale() };
			// drawn before tonemap and gamma, so its colour is undone through them
			float exposure = 1.0f, gamma = 1.0f;
			limen::property::get( scene, "light.exposure", exposure );
			limen::property::get( scene, "light.gamma", gamma );
			values["exposure"] = { exposure };
			values["gamma"] = { gamma * limen::renderer::settings::display.gamma };
		}
		// without the pass the shape is drawn instead
		if ( !limen::renderer::outlineObjects( scene.getComponent<pod::SceneView>().id, objects, values ) ) return 0;
		return objects.size();
	}

	// marks for bodiless entities, and the selection's shape unless it is outlined
	void marks() {
		const pod::Vector4f orange = { 1.0f, 0.55f, 0.1f, 1 };
		auto* chosen = ::selection();
		// one view for all; marks off screen are skipped, scenes have thousands
		const auto view = ::view();
		::bodiless( [&]( limen::Object& object, const pod::Vector3f& position ) {
			if ( &object == chosen ) return;
			const auto at = view.project( position );
			if ( at.z <= 0.0f || at.x < -8.0f || at.y < -8.0f || at.x > view.size.x + 8.0f || at.y > view.size.y + 8.0f ) return;
			::crossOf( position, 5.0f * view.pixel( position ), { 0.6f, 0.6f, 0.65f, 1 } );
		});
		::outlineCount = ::outline( chosen );
		if ( !chosen ) return;
		if ( ::editorSettings.selection != Look::OUTLINE || ::outlineCount == 0 ) ::volume( *chosen, orange );
		::constraintsOf( *chosen );
	}
}
#endif
