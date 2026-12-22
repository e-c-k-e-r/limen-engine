#if LIMEN_USE_OPENGL

#include <limen/ext/opengl/opengl.h>
#include <limen/ext/opengl/shader.h>
#include <limen/ext/opengl/graphic.h>
#include <limen/utils/mesh/skinning.h>

// what fixed function has no shader for, done by the CPU: modules bound to the shaders' files, run once a frame for each graphic (ext::opengl::tick)
#if LIMEN_USE_OPENGL_FIXED_FUNCTION
namespace {
	const ext::opengl::Buffer* aliased( const ext::opengl::Shader& shader, const char* name ) {
		for ( const auto& alias : shader.metadata.aliases.buffers ) if ( alias.name == name ) return &alias.fallback;
		return NULL;
	}
	// graph/base/skinned.vert: an instance's positions, the sum of its weighted joints (vert.slangh), in its object's space (the draw's model matrix does the rest)
	void skinned( const ext::opengl::Shader& shader, ext::opengl::Graphic& graphic, void* ) {
		const auto* jointBuffer = aliased( shader, "joint" );
		const auto* instanceBuffer = aliased( shader, "instance" );
		if ( !graphic.device || !jointBuffer || !instanceBuffer || !jointBuffer->buffer || !instanceBuffer->buffer ) return;
		const auto* joints = (const pod::Matrix4f*) graphic.device->getBuffer( jointBuffer->buffer );
		const auto* instances = (const pod::Instance*) graphic.device->getBuffer( instanceBuffer->buffer );
		const size_t jointCount = jointBuffer->allocationInfo.size / sizeof( pod::Matrix4f ), instanceCount = instanceBuffer->allocationInfo.size / sizeof( pod::Instance );
		const auto& inputs = graphic.descriptor.inputs;
		if ( !joints || !instances || !inputs.indirect.count || inputs.indirect.attributes.empty() || !inputs.indirect.attributes.front().pointer ) return;
		const limen::Mesh::Attribute* position = NULL, * jointsOf = NULL, * weights = NULL;
		for ( const auto& attribute : inputs.vertex.attributes ) {
			if ( attribute.descriptor.name == "position" ) position = &attribute;
			else if ( attribute.descriptor.name == "joints" ) jointsOf = &attribute;
			else if ( attribute.descriptor.name == "weights" ) weights = &attribute;
		}
		if ( !position || !jointsOf || !weights || !position->pointer || !jointsOf->pointer || !weights->pointer ) return;

		const auto* commands = (const pod::DrawCommand*) inputs.indirect.attributes.front().pointer;
		auto& skin = graphic.skin;
		skin.prepare( *position, *jointsOf, *weights, commands, inputs.indirect.count, inputs.vertex.count );
		for ( size_t d = 0; d < inputs.indirect.count; ++d ) {
			const auto& command = commands[d];
			for ( uint32_t o = 0; o < command.instances; ++o ) {
				const uint32_t instanceID = command.instanceID + o;
				if ( instanceID >= instanceCount || instances[instanceID].jointID < 0 ) continue;
				auto& out = graphic.skinned[instanceID];
				// (created, or grown: its draws are recorded again, to point at it)
				if ( out.size() < inputs.vertex.count ) { out.resize( inputs.vertex.count ); ext::opengl::states::rebuild = true; }
				skin.apply( d, joints, jointCount, (size_t) instances[instanceID].jointID, out.data(), out.size() );
			}
		}
	}
}

void ext::opengl::bindModules() {
	ext::opengl::Shader::bind( "graph/base/skinned.vert.spv", ::skinned );
	ext::opengl::Shader::bind( "graph/base/skinned.instanced.vert.spv", ::skinned );
}
#endif

#endif
