// (a platform's surface: its headers here alone, windows.h's or Xlib's, not in every file that includes Vulkan's)
#if UF_ENV_WINDOWS
	#include <uf/spec/windows.h>
	#define VK_USE_PLATFORM_WIN32_KHR 1
#elif UF_ENV_LINUX
	#define VK_USE_PLATFORM_XLIB_KHR 1
#endif
#if UF_USE_VULKAN
#include "backend.h"

// the surface Vulkan draws to, created from the window's native handles (a platform's surface extension comes with vulkan.h through its VK_USE_PLATFORM_* flag, above)
uf::stl::vector<uf::stl::string> ext::vulkan::surfaceExtensions( const uf::Window::Native& native, bool validation ) {
	uf::stl::vector<uf::stl::string> extensions = { VK_KHR_SURFACE_EXTENSION_NAME };
	switch ( native.kind ) {
	#if defined(VK_USE_PLATFORM_XLIB_KHR)
		case uf::Window::Native::Kind::X11: extensions.emplace_back( VK_KHR_XLIB_SURFACE_EXTENSION_NAME ); break;
	#endif
	#if defined(VK_USE_PLATFORM_WIN32_KHR)
		case uf::Window::Native::Kind::Win32: extensions.emplace_back( VK_KHR_WIN32_SURFACE_EXTENSION_NAME ); break;
	#endif
		case uf::Window::Native::Kind::Headless: extensions.emplace_back( VK_EXT_HEADLESS_SURFACE_EXTENSION_NAME ); break;
		default: break;
	}
	if ( validation ) extensions.emplace_back( VK_EXT_DEBUG_UTILS_EXTENSION_NAME );
	return extensions;
}

void ext::vulkan::createSurface( VkInstance instance, const uf::Window::Native& native, VkSurfaceKHR& surface ) {
	switch ( native.kind ) {
	#if defined(VK_USE_PLATFORM_XLIB_KHR)
		case uf::Window::Native::Kind::X11: {
			VkXlibSurfaceCreateInfoKHR info = {};
			info.sType = VK_STRUCTURE_TYPE_XLIB_SURFACE_CREATE_INFO_KHR;
			info.dpy = (Display*) native.display;
			info.window = (::Window) native.handle;
			if ( vkCreateXlibSurfaceKHR( instance, &info, nullptr, &surface ) != VK_SUCCESS ) UF_EXCEPTION("Failed to create Xlib Vulkan surface");
		} return;
	#endif
	#if defined(VK_USE_PLATFORM_WIN32_KHR)
		case uf::Window::Native::Kind::Win32: {
			VkWin32SurfaceCreateInfoKHR info = {};
			info.sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR;
			info.hinstance = (HINSTANCE) GetModuleHandleW(NULL);
			info.hwnd = (HWND) native.handle;
			if ( vkCreateWin32SurfaceKHR( instance, &info, nullptr, &surface ) != VK_SUCCESS ) UF_EXCEPTION("Failed to create Win32 Vulkan surface");
		} return;
	#endif
		case uf::Window::Native::Kind::Headless: {
			// the extent is unbounded by spec; the swapchain falls back to getSize()
			VkHeadlessSurfaceCreateInfoEXT info = {};
			info.sType = VK_STRUCTURE_TYPE_HEADLESS_SURFACE_CREATE_INFO_EXT;
			VkResult result = vkCreateHeadlessSurfaceEXT( instance, &info, nullptr, &surface );
			if ( result == VK_ERROR_EXTENSION_NOT_PRESENT ) {
				UF_MSG_ERROR("Driver does not expose VK_EXT_headless_surface; the headless build requires a driver that does (Mesa/AMD/Intel, not NVIDIA proprietary)");
			}
			VK_CHECK_RESULT(result);
		} return;
		default: UF_EXCEPTION("Vulkan has no surface for this kind of window");
	}
}
#endif
