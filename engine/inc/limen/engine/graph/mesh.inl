namespace limen {
	namespace graph {
		namespace mesh {
			struct Base {
				pod::Vector3f position{};
				pod::Vector2f uv{};
				pod::Vector4ub color{ (uint8_t) ~0, (uint8_t) ~0, (uint8_t) ~0, (uint8_t) ~0 };
				pod::Vector2f st{};
				pod::Vector3f normal{};
				pod::Vector4f tangent{};

				static LIMEN_API limen::stl::vector<limen::renderer::AttributeDescriptor> descriptor;
				static LIMEN_API Base interpolate( const Base& p1, const Base& p2, float t );
			};
			struct Skinned {
				pod::Vector3f position{};
				pod::Vector2f uv{};
				pod::Vector4ub color{ (uint8_t) ~0, (uint8_t) ~0, (uint8_t) ~0, (uint8_t) ~0 };
				pod::Vector2f st{};
				pod::Vector3f normal{};
				pod::Vector4f tangent{};
				pod::Vector4us joints{};
				pod::Vector4f weights{};

				static LIMEN_API limen::stl::vector<limen::renderer::AttributeDescriptor> descriptor;
				static LIMEN_API Skinned interpolate( const Skinned& p1, const Skinned& p2, float t );
			};
		#if LIMEN_USE_FLOAT16
			struct Base_16f {
				pod::Vector3f16 position{};
				pod::Vector2f16 uv{};
				pod::Vector4ub color{ (uint8_t) ~0, (uint8_t) ~0, (uint8_t) ~0, (uint8_t) ~0 };
				pod::Vector2f16 st{};
				pod::Vector3f16 normal{};
				pod::Vector4f16 tangent{};

				static LIMEN_API limen::stl::vector<limen::renderer::AttributeDescriptor> descriptor;
				static LIMEN_API Base_16f interpolate( const Base_16f& p1, const Base_16f& p2, float t );
			};
			struct Skinned_16f {
				pod::Vector3f16 position{};
				pod::Vector2f16 uv{};
				pod::Vector4ub color{ (uint8_t) ~0, (uint8_t) ~0, (uint8_t) ~0, (uint8_t) ~0 };
				pod::Vector2f16 st{};
				pod::Vector3f16 normal{};
				pod::Vector4f16 tangent{};
				pod::Vector4us joints{};
				pod::Vector3f16 weights{};

				static LIMEN_API limen::stl::vector<limen::renderer::AttributeDescriptor> descriptor;
				static LIMEN_API Skinned_16f interpolate( const Skinned_16f& p1, const Skinned_16f& p2, float t );
			};
		#endif
			struct Base_u16q {
				pod::Vector3us position{};
				pod::Vector2us uv{};
				pod::Vector4ub color{ (uint8_t) ~0, (uint8_t) ~0, (uint8_t) ~0, (uint8_t) ~0 };
				pod::Vector2us st{};
				pod::Vector3us normal{};
				pod::Vector4us tangent{};

				static LIMEN_API limen::stl::vector<limen::renderer::AttributeDescriptor> descriptor;
				static LIMEN_API Base_u16q interpolate( const Base_u16q& p1, const Base_u16q& p2, float t );
			};
			struct Skinned_u16q {
				pod::Vector3us position{};
				pod::Vector2us uv{};
				pod::Vector4ub color{ (uint8_t) ~0, (uint8_t) ~0, (uint8_t) ~0, (uint8_t) ~0 };
				pod::Vector2us st{};
				pod::Vector3us normal{};
				pod::Vector4us tangent{};
				pod::Vector4us joints{};
				pod::Vector3us weights{};

				static LIMEN_API limen::stl::vector<limen::renderer::AttributeDescriptor> descriptor;
				static LIMEN_API Skinned_u16q interpolate( const Skinned_u16q& p1, const Skinned_u16q& p2, float t );
			};
		}
	}
}