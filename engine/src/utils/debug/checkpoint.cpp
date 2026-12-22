#include <limen/utils/debug/checkpoint.h>
#include <limen/utils/memory/pool.h>
#include <limen/utils/memory/allocator.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/io/fmt.h>

pod::Checkpoint* limen::checkpoint::allocate( const pod::Checkpoint& checkpoint ) {
	pod::Checkpoint* pointer = new pod::Checkpoint;// (pod::Checkpoint*) limen::allocator::allocate( sizeof(pod::Checkpoint) );
	pointer->type = checkpoint.type;
	pointer->name = checkpoint.name;
	pointer->info = checkpoint.info;
	pointer->previous = checkpoint.previous;
	return pointer;
}
pod::Checkpoint* limen::checkpoint::allocate( pod::Checkpoint::Type type, const limen::stl::string& name, const limen::stl::string& info, pod::Checkpoint* previous ) {
	pod::Checkpoint* pointer = new pod::Checkpoint;// (pod::Checkpoint*) limen::allocator::allocate( sizeof(pod::Checkpoint) );
	pointer->type = type;
	pointer->name = name;
	pointer->info = info;
	pointer->previous = previous;
	return pointer;
}
void limen::checkpoint::deallocate( pod::Checkpoint& checkpoint ) { return deallocate( &checkpoint );}
void limen::checkpoint::deallocate( pod::Checkpoint* checkpoint ) {
	if ( !checkpoint ) return;
	deallocate( checkpoint->previous );
	delete checkpoint;
/*
	pod::Checkpoint* previous = NULL;
	while ( checkpoint ) {
		previous = checkpoint->previous;
		checkpoint->name = "";
		checkpoint->info = "";
		checkpoint->previous = NULL;
	//	limen::allocator::deallocate( checkpoint );
		delete checkpoint;
		checkpoint = previous;
	}
*/
}
limen::stl::string limen::checkpoint::traverse( pod::Checkpoint& checkpoint ) {
	return traverse( &checkpoint );
}
limen::stl::string limen::checkpoint::traverse( pod::Checkpoint* checkpoint ) {
	limen::stl::vector<limen::stl::string> res;

	while ( checkpoint ) {
		limen::stl::string type = "";
		switch ( checkpoint->type ) {
			case pod::Checkpoint::GENERIC: type = "GENERIC"; break;
			case pod::Checkpoint::BEGIN: type = "BEGIN"; break;
			case pod::Checkpoint::END: type = "END"; break;
		}
		res.emplace( res.begin(), FMT_FORMAT("[{}] [{}]: {}", type, checkpoint->info, checkpoint->name) );
		checkpoint = checkpoint->previous;
	}	

	return limen::string::join( res, "\n" );
}