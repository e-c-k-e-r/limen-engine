#include <limen/utils/camera/camera.h>

#include <limen/utils/renderer/renderer.h>
#include <limen/ext/openvr/openvr.h>

bool limen::matrix::reverseInfiniteProjection = true;

pod::Vector3f limen::camera::eye( const pod::Camera& camera, int i ) {
	if ( i < 0 ) i = 0; 
	pod::Vector3f position = limen::transform::flatten( camera.transform ).position;
#if LIMEN_USE_OPENVR
	if ( camera.stereoscopic && ext::openvr::enabled ) {
		position += ext::openvr::hmdPosition( i == 0 ? vr::Eye_Left : vr::Eye_Right );
	}
#endif
	return position;
}
void limen::camera::view( pod::Camera& camera, const pod::Matrix4f& mat, int i ) {
	if ( i < 0 ) i = limen::camera::maxViews; // camera.views;
	if ( i >= limen::camera::maxViews ) {
		for ( i = 0; i < limen::camera::maxViews; ++i ) {
			camera.viewport.matrices[i].view = mat;
		}
		return;
	}
	camera.viewport.matrices[i].view = mat;
}
void limen::camera::projection( pod::Camera& camera, const pod::Matrix4f& mat, int i ) {
	if ( i < 0 ) i = limen::camera::maxViews; // camera.views;
	if ( i >= limen::camera::maxViews ) {
		for ( i = 0; i < limen::camera::maxViews; ++i ) camera.viewport.matrices[i].projection = mat;
		return;
	}
	camera.viewport.matrices[i].projection = mat;
}
const pod::Matrix4& limen::camera::view( const pod::Camera& camera, size_t i ) { return camera.viewport.matrices[MIN(i, limen::camera::maxViews - 1)].view; }
const pod::Matrix4& limen::camera::projection( const pod::Camera& camera, size_t i ) { return camera.viewport.matrices[MIN(i, limen::camera::maxViews - 1)].projection; }
void limen::camera::update( pod::Camera& camera ) {
#if LIMEN_USE_OPENVR
	if ( camera.stereoscopic && ext::openvr::enabled ) {
		auto view = limen::matrix::inverse( limen::transform::model( camera.transform ) );

		limen::camera::view( camera, ext::openvr::hmdViewMatrix(vr::Eye_Left, view ), 0 );
		limen::camera::view( camera, ext::openvr::hmdViewMatrix(vr::Eye_Right, view ), 1 );
	} else
#endif
	{
		auto view = limen::matrix::inverse( limen::transform::model( camera.transform ) );
		limen::camera::view( camera, view );
	}
}