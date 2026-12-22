#include <uf/utils/camera/camera.h>

#include <uf/utils/renderer/renderer.h>
#include <uf/ext/openvr/openvr.h>

bool uf::matrix::reverseInfiniteProjection = true;

pod::Vector3f uf::camera::eye( const pod::Camera& camera, int i ) {
	if ( i < 0 ) i = 0; 
	pod::Vector3f position = uf::transform::flatten( camera.transform ).position;
#if UF_USE_OPENVR
	if ( camera.stereoscopic && ext::openvr::enabled ) {
		position += ext::openvr::hmdPosition( i == 0 ? vr::Eye_Left : vr::Eye_Right );
	}
#endif
	return position;
}
void uf::camera::view( pod::Camera& camera, const pod::Matrix4f& mat, int i ) {
	if ( i < 0 ) i = uf::camera::maxViews; // camera.views;
	if ( i >= uf::camera::maxViews ) {
		for ( i = 0; i < uf::camera::maxViews; ++i ) {
			camera.viewport.matrices[i].view = mat;
		}
		return;
	}
	camera.viewport.matrices[i].view = mat;
}
void uf::camera::projection( pod::Camera& camera, const pod::Matrix4f& mat, int i ) {
	if ( i < 0 ) i = uf::camera::maxViews; // camera.views;
	if ( i >= uf::camera::maxViews ) {
		for ( i = 0; i < uf::camera::maxViews; ++i ) camera.viewport.matrices[i].projection = mat;
		return;
	}
	camera.viewport.matrices[i].projection = mat;
}
const pod::Matrix4& uf::camera::view( const pod::Camera& camera, size_t i ) { return camera.viewport.matrices[MIN(i, uf::camera::maxViews - 1)].view; }
const pod::Matrix4& uf::camera::projection( const pod::Camera& camera, size_t i ) { return camera.viewport.matrices[MIN(i, uf::camera::maxViews - 1)].projection; }
void uf::camera::update( pod::Camera& camera ) {
#if UF_USE_OPENVR
	if ( camera.stereoscopic && ext::openvr::enabled ) {
		auto view = uf::matrix::inverse( uf::transform::model( camera.transform ) );

		uf::camera::view( camera, ext::openvr::hmdViewMatrix(vr::Eye_Left, view ), 0 );
		uf::camera::view( camera, ext::openvr::hmdViewMatrix(vr::Eye_Right, view ), 1 );
	} else
#endif
	{
		auto view = uf::matrix::inverse( uf::transform::model( camera.transform ) );
		uf::camera::view( camera, view );
	}
}