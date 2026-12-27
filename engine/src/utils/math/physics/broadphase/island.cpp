#include <limen/utils/math/physics/common.h>
#include <limen/utils/math/physics/broadphase/island.h>

namespace impl {
	struct UnionFind {
		limen::stl::vector<pod::BVH::index_t> parent;
		limen::stl::vector<pod::BVH::index_t> rank;

		UnionFind() = default;
		void reset( pod::BVH::index_t n ) {
			parent.resize(n);
			rank.assign(n, 0);

			for ( auto i = 0; i < n; i++ )
				parent[i] = i;
		}

		pod::BVH::index_t find( pod::BVH::index_t x ) {
			if ( parent[x] != x ) parent[x] = find(parent[x]);
			return parent[x];
		}

		void unite( pod::BVH::index_t a, pod::BVH::index_t b ) {
			pod::BVH::index_t rootA = find(a);
			pod::BVH::index_t rootB = find(b);

			if ( rootA == rootB ) return;

			// union by rank
			if ( rank[rootA] < rank[rootB] ) parent[rootA] = rootB;
			else if ( rank[rootA] > rank[rootB] ) parent[rootB] = rootA;
			else {
				parent[rootB] = rootA;
				rank[rootA]++;
			}
		}
	};
}

// to-do: rewrite this, I'm pretty sure it's faulty
void impl::buildIslands( const pod::BVH::pairs_t& pairs, const limen::stl::vector<pod::PhysicsBody*>& bodies, const limen::stl::vector<pod::Constraint*>& constraints, limen::stl::vector<pod::Island>& islands ) {
	static thread_local UnionFind unionizer;
	unionizer.reset( bodies.size() );

	// islands are reused between steps: a body is nearly an island of its own with six vectors, making them fresh was most of the step's allocation
	// last step's go to a pool and come out emptied when needed
	static thread_local limen::stl::vector<pod::Island> spare;
	for ( auto& island : islands ) spare.emplace_back( std::move( island ) );
	islands.clear();
	auto makeIsland = [&]() -> pod::Island& {
		if ( spare.empty() ) return islands.emplace_back();
		auto& island = islands.emplace_back( std::move( spare.back() ) );
		spare.pop_back();
		for ( auto& manifold : island.manifolds ) { manifold.points.clear(); island.spareContacts.emplace_back( std::move( manifold.points ) ); }
		island.manifolds.clear(); island.indices.clear(); island.pairs.clear(); island.constraints.clear(); island.active.clear(); island.events.clear();
		island.awake = true;
		return island;
	};

	// map bodies to indices, only built when there are constraints
	typedef limen::stl::unordered_map<pod::PhysicsBody*, pod::BVH::index_t> bodyMap_t;
	STATIC_THREAD_LOCAL(bodyMap_t, bodyToIndex);
	if ( !constraints.empty() ) {
		bodyToIndex.reserve( bodies.size() );
		for ( pod::BVH::index_t i = 0; i < bodies.size(); i++ ) bodyToIndex[bodies[i]] = i;
	}

	// union all pairs
	for ( auto& [a, b] : pairs ) {
		if ( bodies[a]->inverseMass != 0.0f && bodies[b]->inverseMass != 0.0f ) {
			unionizer.unite(a, b);
		}
	}

	for ( auto* constraint : constraints ) {
		if ( constraint->broken ) continue; // (held by nothing until its owner takes it out)
		auto itA = bodyToIndex.find(constraint->a);
		auto itB = bodyToIndex.find(constraint->b);

		if (itA != bodyToIndex.end() && itB != bodyToIndex.end()) {
			if ( constraint->a->inverseMass != 0.0f && constraint->b->inverseMass != 0.0f ) {
				unionizer.unite(itA->second, itB->second);
			}
		}
	}

	// compound bodies share the entity's transform, so one island or two tasks write it (TSAN)
	bool compound = false;
	for ( auto* body : bodies ) if ( body->next && body->inverseMass != 0.0f ) { compound = true; break; }
	if ( compound ) {
		if ( constraints.empty() ) {
			bodyToIndex.reserve( bodies.size() );
			for ( pod::BVH::index_t i = 0; i < bodies.size(); i++ ) bodyToIndex[bodies[i]] = i;
		}
		for ( pod::BVH::index_t i = 0; i < bodies.size(); i++ ) {
			if ( !bodies[i]->next || bodies[i]->inverseMass == 0.0f ) continue;
			auto next = bodyToIndex.find( bodies[i]->next );
			if ( next != bodyToIndex.end() && bodies[next->second]->inverseMass != 0.0f ) unionizer.unite( i, next->second );
		}
	}

	// root (a body index) to island index, NONE if none
	constexpr pod::BVH::index_t NONE = (pod::BVH::index_t) -1;
	STATIC_THREAD_LOCAL(limen::stl::vector<pod::BVH::index_t>, rootToIsland);
	rootToIsland.assign( bodies.size(), NONE );

	islands.reserve(bodies.size());

	for ( auto i = 0; i < bodies.size(); i++ ) {
		if ( bodies[i]->inverseMass == 0.0f ) continue;

		pod::BVH::index_t root = unionizer.find(i);

		if ( rootToIsland[root] == NONE ) {
			rootToIsland[root] = (pod::BVH::index_t) islands.size();
			makeIsland();
		}

		islands[rootToIsland[root]].indices.emplace_back( i );
	}

	// islands touched by a moving kinematic body (door, lift) can't sleep, else they'd wake again next step
	STATIC_THREAD_LOCAL(limen::stl::vector<uint8_t>, pinned);
	pinned.assign( islands.size(), 0 );

	// collect pairs per island
	for ( auto& [a, b] : pairs ) {
		// do not insert these pairs if they're non-colliding
		if ( !impl::shouldCollide( *bodies[a], *bodies[b] ) ) continue;

		// just in case
		pod::BVH::index_t dynamicIndex = bodies[a]->inverseMass == 0.0f ? b : a;
		if ( bodies[a]->inverseMass == 0.0f && bodies[b]->inverseMass == 0.0f ) continue;

		pod::BVH::index_t root = unionizer.find(dynamicIndex);
		if ( rootToIsland[root] != NONE ) {
			pod::BVH::index_t islandID = rootToIsland[root];

			islands[islandID].pairs.emplace_back(a, b);
			if ( bodies[a]->activity.kinematic || bodies[b]->activity.kinematic ) pinned[islandID] = 1;

			// wake the dynamic body if the other is dynamic and awake
			// static bodies are always awake and must not keep waking sleepers, but a moving one (door, lift) has to wake what it runs into
			bool aDynamic = bodies[a]->inverseMass != 0.0f || bodies[a]->activity.kinematic;
			bool bDynamic = bodies[b]->inverseMass != 0.0f || bodies[b]->activity.kinematic;
			if ( (aDynamic && bodies[a]->activity.awake) || (bDynamic && bodies[b]->activity.awake) ) {
				impl::wakeBody( *bodies[dynamicIndex] );
			}
		}
	}

	for ( auto* constraint : constraints ) {
		if ( constraint->broken ) continue;
		auto itA = bodyToIndex.find(constraint->a);
		auto itB = bodyToIndex.find(constraint->b);
		if ( itA == bodyToIndex.end() || itB == bodyToIndex.end() ) continue;

		// statics are never unioned, so look up the island through the dynamic body
		if ( constraint->a->inverseMass == 0.0f && constraint->b->inverseMass == 0.0f ) continue;
		pod::BVH::index_t dynamicIndex = (constraint->a->inverseMass != 0.0f) ? itA->second : itB->second;

		pod::BVH::index_t root = unionizer.find(dynamicIndex);
		if ( rootToIsland[root] != NONE ) {
			pod::BVH::index_t islandID = rootToIsland[root];
			islands[islandID].constraints.emplace_back(constraint);

			// wake bodies if connected by a constraint and a dynamic one is awake
			bool aDynamic = constraint->a->inverseMass != 0.0f;
			bool bDynamic = constraint->b->inverseMass != 0.0f;
			if ( (aDynamic && constraint->a->activity.awake) || (bDynamic && constraint->b->activity.awake) ) {
				if ( aDynamic ) impl::wakeBody( *constraint->a );
				if ( bDynamic ) impl::wakeBody( *constraint->b );
			}
		}
	}

	// update islands: an island sleeps or wakes as a whole
	// awake touching asleep wakes all; still for the sleep time and nothing kinematic moving it sleeps all
	size_t kept = 0;
	for ( size_t islandID = 0; islandID < islands.size(); ++islandID ) {
		auto& island = islands[islandID];
		bool anyAwake = false, anyAsleep = false, canSleep = !pinned[islandID];
		for ( auto idx : island.indices ) {
			auto& body = *bodies[idx];
			if ( !body.activity.awake ) { anyAsleep = true; continue; }
			anyAwake = true;
			if ( !body.activity.allowSleep || body.activity.sleepTimer < pod::Activity::sleepThreshold ) canSleep = false;
		}

		if ( anyAwake && anyAsleep ) {
			for ( auto idx : island.indices ) impl::wakeBody( *bodies[idx] );
			island.awake = true;
		} else if ( anyAwake && canSleep ) {
			for ( auto idx : island.indices ) impl::sleepBody( *bodies[idx] );
			island.awake = false;
		} else {
			island.awake = anyAwake;
		}

		// drop sleeping islands compacting in place, erasing one at a time from the middle is quadratic when many sleep
		if ( !island.awake ) continue;
		if ( kept != islandID ) std::swap( islands[kept], island );
		++kept;
	}
	for ( size_t i = kept; i < islands.size(); ++i ) spare.emplace_back( std::move( islands[i] ) );
	islands.resize( kept );
}