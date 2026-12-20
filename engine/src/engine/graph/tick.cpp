
#include <uf/engine/graph/graph.h>
#include <uf/engine/scene/settings.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/gi/static.h>
#include <uf/utils/debug/profile.h>

#include <uf/engine/ext.h>

#include "graph_internal.h"

bool uf::graph::tick( pod::Graph::Storage& storage ) {
	std::lock_guard<std::mutex> lock(*storage.mutex);
	bool rebuild = false;

	// the lightmaps that change when their lights do
#if !UF_ENV_DREAMCAST
	if ( uf::graph::updateLightmaps( storage ) > 0 ) uf::gi::fieldTouched();
#else
	uf::graph::updateLightmaps( storage );
#endif

	const bool wasStale = storage.stale;
	if ( storage.stale ) {
		UF_PROFILE_ZONE("graph tick: draws");
		storage.stale = false;
		graphdetail::sendDraws( storage );
	}
	uf::drawable::tick( &storage.ambientProbes );
	{ UF_PROFILE_ZONE("graph tick: renderer scene");
	rebuild = uf::renderer::updateScene( storage.scene, uf::scene::settings.rt.emitters ) || rebuild;
	}

#if !UF_ENV_DREAMCAST
	if ( wasStale ) {
		UF_PROFILE_ZONE("graph tick: gi");
		rebuild = uf::gi::upload( storage ) || rebuild;
		static thread_local uf::stl::vector<uint32_t> rows, triangles;
		uf::renderer::dynamicRows( storage.scene, rows, triangles );
		rebuild = uf::gi::dynamics( storage, rows, triangles ) || rebuild;
	}
	if ( uf::renderer::movedLastUpdate( storage.scene ) ) uf::gi::dynamicTouched();
	rebuild = uf::gi::growLightMasks( storage ) || rebuild;
	uf::gi::maskTick( storage );
#endif
	if ( rebuild ) uf::renderer::states::rebuild = true; // (what reads an array made again is bound again)
	return rebuild;
}
