// the render mode list is cached against renderModeRevision (`test Vulkan`)
#include <limen/utils/tests/tests.h>

#if LIMEN_USE_VULKAN
#include <limen/ext/vulkan/rendermode.h>

TEST(Vulkan_RenderModeRevisionFollowsItsLifecycle, {
	const size_t start = ext::vulkan::renderModeRevision.load();
	size_t afterMake, afterCopy, afterDestroy;
	{
		ext::vulkan::RenderMode original;
		afterMake = ext::vulkan::renderModeRevision.load();
		EXPECT_GT( afterMake, start );
		{
			ext::vulkan::RenderMode copy( original ); // what a component is
			afterCopy = ext::vulkan::renderModeRevision.load();
			EXPECT_GT( afterCopy, afterMake );
		}
		afterDestroy = ext::vulkan::renderModeRevision.load();
		EXPECT_GT( afterDestroy, afterCopy );
	}
	EXPECT_GT( ext::vulkan::renderModeRevision.load(), afterDestroy );
})
#endif
