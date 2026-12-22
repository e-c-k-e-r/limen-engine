#pragma once

#include <limen/config.h>

#if LIMEN_USE_OPENVR
#include <limen/utils/math/matrix.h>
#include <limen/utils/math/quaternion.h>
#include <limen/utils/graphic/graphic.h>
#include <limen/utils/serialize/serializer.h>

#ifdef USE_OPENVR_MINGW
	#include <openvr/openvr_mingw.hpp>
#else
	#include <openvr/openvr.h>
#endif

namespace vr {
	enum EVRHand {
		Hand_Left = 0,
		Hand_Right = 1
	};
	typedef EVRHand Controller_Hand;
}

namespace ext {
	namespace openvr {
		extern LIMEN_API bool enabled;

		bool LIMEN_API initialize();
		void LIMEN_API tick();
		void LIMEN_API terminate();
		void LIMEN_API submit();
		void LIMEN_API synchronize();
		float LIMEN_API predictedTimeToDisplay( float additional = 1 );
		float LIMEN_API updateTracking( float additional = 1 );
		void LIMEN_API recommendedResolution( uint32_t& width, uint32_t& height );

		pod::Matrix4t<> LIMEN_API hmdHeadPositionMatrix();
		pod::Matrix4t<> LIMEN_API hmdEyePositionMatrix( vr::Hmd_Eye );

		pod::Matrix4t<> LIMEN_API hmdViewTranslationMatrix();
		pod::Matrix4t<> LIMEN_API hmdViewRotationMatrix();
		pod::Vector3f LIMEN_API hmdPosition();
		pod::Vector3f LIMEN_API hmdPosition( vr::Hmd_Eye eye );
		pod::Vector3f LIMEN_API hmdEyePosition( vr::Hmd_Eye eye );
		pod::Quaternion<> LIMEN_API hmdQuaternion();
		pod::Matrix4t<> LIMEN_API hmdViewMatrix( vr::Hmd_Eye eye, const pod::Matrix4f& = limen::matrix::identity() );
		pod::Matrix4t<> LIMEN_API hmdProjectionMatrix( vr::Hmd_Eye, float = 0.001f, float = 0.0f );
		inline pod::Matrix4t<> LIMEN_API hmdViewMatrix( int i, const pod::Matrix4f& m = limen::matrix::identity() ) {
			return hmdViewMatrix( i == 0 ? vr::Eye_Left : vr::Eye_Right, m );
		}
		inline pod::Matrix4t<> LIMEN_API hmdProjectionMatrix( int i, float zNear = 0.001f, float zFar = 0.0f ) {
			return hmdProjectionMatrix( i == 0 ? vr::Eye_Left : vr::Eye_Right, zNear, zFar );
		}

		limen::Serializer LIMEN_API controllerState( vr::Controller_Hand, const limen::stl::string& = "" );
		pod::Vector3f LIMEN_API controllerPosition( vr::Controller_Hand, bool = false );
		pod::Quaternion<> LIMEN_API controllerQuaternion( vr::Controller_Hand, bool = false );
		pod::Matrix4t<> LIMEN_API controllerTranslationMatrix( vr::Controller_Hand, bool = false );
		pod::Matrix4t<> LIMEN_API controllerRotationMatrix( vr::Controller_Hand, bool = false );
		pod::Matrix4t<> LIMEN_API controllerModelMatrix( vr::Controller_Hand, bool = false );
		pod::Matrix4t<> LIMEN_API controllerMatrix( vr::Controller_Hand, bool = false );
		bool LIMEN_API controllerActive( vr::Controller_Hand );

		bool LIMEN_API requestRenderModel( const limen::stl::string& );
		limen::Mesh& LIMEN_API getRenderModel( const limen::stl::string& );
		limen::Mesh& LIMEN_API controllerRenderModel( vr::Controller_Hand );
		pod::Image& LIMEN_API getRenderTexture( const limen::stl::string& );
		pod::Image& LIMEN_API controllerRenderTexture( vr::Controller_Hand );

		void LIMEN_API resetPosition();
	/*
		pod::Matrix4t<> LIMEN_API positionMatrix();
		pod::Matrix4t<> LIMEN_API eyeMatrix( vr::Hmd_Eye );
	*/
	}
}
#endif