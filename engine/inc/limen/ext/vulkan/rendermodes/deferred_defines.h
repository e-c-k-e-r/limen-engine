#pragma once

// shared by deferred.cpp and the shaders, plain preprocessor so both rebuild on change

// 1: base pass writes the triangle id (visibility buffer), 0: writes uvs and normals
#ifndef LIMEN_DEFERRED_BARYCENTRIC
	#define LIMEN_DEFERRED_BARYCENTRIC 1
#endif

// (with LIMEN_DEFERRED_BARYCENTRIC) how the deferred pass gets barycentrics
// 1: rebuilt from depth and the triangle's vertices (skinned there), no attachment or extension
// 0: base pass writes them from the hardware (VK_KHR_fragment_shader_barycentric), one more attachment
#ifndef LIMEN_DEFERRED_BARYCENTRIC_CALCULATE
	#define LIMEN_DEFERRED_BARYCENTRIC_CALCULATE 1
#endif
