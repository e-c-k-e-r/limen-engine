#define LIMEN_VFS_MOUNT_CPP( LAMBDA, URI, PRIORITY ) \
namespace {\
	static limen::StaticInitialization TOKEN_PASTE(STATIC_INITIALIZATION_, __LINE__)( []{\
		limen::vfs::mount( LAMBDA( URI, PRIORITY ) );\
	});\
}
