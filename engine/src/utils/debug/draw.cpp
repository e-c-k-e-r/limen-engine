#include <uf/utils/debug/draw.h>

#include <uf/utils/math/physics.h>
#include <uf/utils/text/graphic.h>
#include <uf/engine/gui/gui.h>

// what is drawn to debug, a frame's worth, given to the renderer (uf::renderer::debug)
namespace impl {
	struct Line {
		pod::Vector3f start = {};
		pod::Vector3f end = {};
		pod::Vector4f color = { 1, 1, 1, 1 };
		float ttl = 0;
	};


	float decayRate = 1.0f;
	uf::stl::vector<uf::renderer::DebugVertex> lines;
	uf::stl::vector<impl::Line> transientLines;
}

namespace impl {
	struct Text {
		uf::stl::string string = "";
		pod::Vector3f position = {};
		pod::Vector4f color = { 1, 1, 1, 1 };
	};
	uf::stl::vector<impl::Text> texts;
	uf::stl::vector<uf::renderer::WorldGlyph> labels; // the frame's
	pod::Atlas textAtlas;
	uf::renderer::TextureId atlas = 0; // created with the first text

	pod::GlyphSettings textSettings = {
		.alignment = "center",
		.font = "FragmentMono.ttf",
		.size = 48,
		.spread = 0,
	};
}

void uf::debug::drawLine( const pod::Vector3f& start, const pod::Vector3f& end, const pod::Vector4f& color ) {
	impl::lines.emplace_back( uf::renderer::DebugVertex{ start, color } );
	impl::lines.emplace_back( uf::renderer::DebugVertex{ end, color } );
}

void uf::debug::drawShape( const pod::AABB& aabb, const pod::Transform<>& transform ) {
	pod::Vector3f corners[8] = {
		{aabb.min.x, aabb.min.y, aabb.min.z}, {aabb.max.x, aabb.min.y, aabb.min.z},
		{aabb.max.x, aabb.max.y, aabb.min.z}, {aabb.min.x, aabb.max.y, aabb.min.z},
		{aabb.min.x, aabb.min.y, aabb.max.z}, {aabb.max.x, aabb.min.y, aabb.max.z},
		{aabb.max.x, aabb.max.y, aabb.max.z}, {aabb.min.x, aabb.max.y, aabb.max.z}
	};

	// bottom face
	uf::debug::drawLine( corners[0], corners[1] ); uf::debug::drawLine( corners[1], corners[2] );
	uf::debug::drawLine( corners[2], corners[3] ); uf::debug::drawLine( corners[3], corners[0] );
	// top face
	uf::debug::drawLine( corners[4], corners[5] ); uf::debug::drawLine( corners[5], corners[6] );
	uf::debug::drawLine( corners[6], corners[7] ); uf::debug::drawLine( corners[7], corners[4] );
	// vertical edges
	uf::debug::drawLine( corners[0], corners[4] ); uf::debug::drawLine( corners[1], corners[5] );
	uf::debug::drawLine( corners[2], corners[6] ); uf::debug::drawLine( corners[3], corners[7] );
}
void uf::debug::drawShape( const pod::OBB& obb, const pod::Transform<>& transform ) {
	auto aabb = pod::AABB{
		.min = obb.center - obb.extent,
		.max = obb.center + obb.extent,
	};
	pod::Vector3f corners[8] = {
		{aabb.min.x, aabb.min.y, aabb.min.z}, {aabb.max.x, aabb.min.y, aabb.min.z},
		{aabb.max.x, aabb.max.y, aabb.min.z}, {aabb.min.x, aabb.max.y, aabb.min.z},
		{aabb.min.x, aabb.min.y, aabb.max.z}, {aabb.max.x, aabb.min.y, aabb.max.z},
		{aabb.max.x, aabb.max.y, aabb.max.z}, {aabb.min.x, aabb.max.y, aabb.max.z}
	};

	FOR_EACH( 8, {
		corners[i] = uf::transform::apply(transform, corners[i]);
	});

	// bottom face
	uf::debug::drawLine( corners[0], corners[1] ); uf::debug::drawLine( corners[1], corners[2] );
	uf::debug::drawLine( corners[2], corners[3] ); uf::debug::drawLine( corners[3], corners[0] );
	// top face
	uf::debug::drawLine( corners[4], corners[5] ); uf::debug::drawLine( corners[5], corners[6] );
	uf::debug::drawLine( corners[6], corners[7] ); uf::debug::drawLine( corners[7], corners[4] );
	// vertical edges
	uf::debug::drawLine( corners[0], corners[4] ); uf::debug::drawLine( corners[1], corners[5] );
	uf::debug::drawLine( corners[2], corners[6] ); uf::debug::drawLine( corners[3], corners[7] );
}

void uf::debug::drawShape( const pod::Sphere& sphere, const pod::Transform<>& transform ) {
	const int segments = 16;
	const float angleIncrement = (2.0f * M_PI) / segments;
	for ( auto i = 0; i < segments; ++i ) {
		float theta1 = i * angleIncrement;
		float theta2 = (i + 1) * angleIncrement;

		float c1 = std::cos(theta1) * sphere.radius;
		float s1 = std::sin(theta1) * sphere.radius;
		float c2 = std::cos(theta2) * sphere.radius;
		float s2 = std::sin(theta2) * sphere.radius;

		pod::Vector3f xy1 = uf::quaternion::rotate(transform.orientation, pod::Vector3f{c1, s1, 0.0f});
		pod::Vector3f xy2 = uf::quaternion::rotate(transform.orientation, pod::Vector3f{c2, s2, 0.0f});

		pod::Vector3f xz1 = uf::quaternion::rotate(transform.orientation, pod::Vector3f{c1, 0.0f, s1});
		pod::Vector3f xz2 = uf::quaternion::rotate(transform.orientation, pod::Vector3f{c2, 0.0f, s2});

		pod::Vector3f yz1 = uf::quaternion::rotate(transform.orientation, pod::Vector3f{0.0f, c1, s1});
		pod::Vector3f yz2 = uf::quaternion::rotate(transform.orientation, pod::Vector3f{0.0f, c2, s2});

		uf::debug::drawLine( transform.position + xy1, transform.position + xy2 );
		uf::debug::drawLine( transform.position + xz1, transform.position + xz2 );
		uf::debug::drawLine( transform.position + yz1, transform.position + yz2 );
	}
}

void uf::debug::drawShape( const pod::Capsule& capsule, const pod::Transform<>& transform ) {
	const pod::Vector3f up = uf::quaternion::rotate( transform.orientation, capsule.up );
	auto p1 = transform.position + up;
	auto p2 = transform.position - up;

	const int segments = 16;
	const float angleIncrement = (2.0f * M_PI) / segments;

	for ( auto i = 0; i < segments; ++i ) {
		float theta1 = i * angleIncrement;
		float theta2 = (i + 1) * angleIncrement;

		float c1 = std::cos(theta1) * capsule.radius;
		float s1 = std::sin(theta1) * capsule.radius;
		float c2 = std::cos(theta2) * capsule.radius;
		float s2 = std::sin(theta2) * capsule.radius;

		pod::Vector3f xy1 = uf::quaternion::rotate(transform.orientation, pod::Vector3f{c1, s1, 0.0f});
		pod::Vector3f xy2 = uf::quaternion::rotate(transform.orientation, pod::Vector3f{c2, s2, 0.0f});

		pod::Vector3f xz1 = uf::quaternion::rotate(transform.orientation, pod::Vector3f{c1, 0.0f, s1});
		pod::Vector3f xz2 = uf::quaternion::rotate(transform.orientation, pod::Vector3f{c2, 0.0f, s2});

		pod::Vector3f yz1 = uf::quaternion::rotate(transform.orientation, pod::Vector3f{0.0f, c1, s1});
		pod::Vector3f yz2 = uf::quaternion::rotate(transform.orientation, pod::Vector3f{0.0f, c2, s2});

		uf::debug::drawLine( p1 + xy1, p1 + xy2 );
		uf::debug::drawLine( p1 + xz1, p1 + xz2 );
		uf::debug::drawLine( p1 + yz1, p1 + yz2 );

		uf::debug::drawLine( p2 + xy1, p2 + xy2 );
		uf::debug::drawLine( p2 + xz1, p2 + xz2 );
		uf::debug::drawLine( p2 + yz1, p2 + yz2 );
	}

	pod::Vector3f rx = uf::quaternion::rotate(transform.orientation, pod::Vector3f{capsule.radius, 0.0f, 0.0f});
	pod::Vector3f ry = uf::quaternion::rotate(transform.orientation, pod::Vector3f{0.0f, capsule.radius, 0.0f});
	pod::Vector3f rz = uf::quaternion::rotate(transform.orientation, pod::Vector3f{0.0f, 0.0f, capsule.radius});

	uf::debug::drawLine( p1 + rx, p2 + rx );
	uf::debug::drawLine( p1 - rx, p2 - rx );

	uf::debug::drawLine( p1 + ry, p2 + ry );
	uf::debug::drawLine( p1 - ry, p2 - ry );

	uf::debug::drawLine( p1 + rz, p2 + rz );
	uf::debug::drawLine( p1 - rz, p2 - rz );
}
// to-do: properly implement this
void uf::debug::drawShape( const pod::Plane& plane, const pod::Transform<>& transform ) {
	pod::Vector3f right = uf::quaternion::rotate(transform.orientation, pod::Vector3f{1, 0, 0});
	pod::Vector3f forward = uf::quaternion::rotate(transform.orientation, pod::Vector3f{0, 0, 1});

	float size = 10.0f;
	pod::Vector3f p0 = transform.position + (right * size) + (forward * size);
	pod::Vector3f p1 = transform.position - (right * size) + (forward * size);
	pod::Vector3f p2 = transform.position - (right * size) - (forward * size);
	pod::Vector3f p3 = transform.position + (right * size) - (forward * size);

	uf::debug::drawLine( p0, p1 );
	uf::debug::drawLine( p1, p2 );
	uf::debug::drawLine( p2, p3 );
	uf::debug::drawLine( p3, p0 );

	uf::debug::drawLine( p0, p2 );
	uf::debug::drawLine( p1, p3 );
}
void uf::debug::drawShape( const pod::Triangle& tri, const pod::Transform<>& transform ) {
	pod::Vector3f v0 = uf::transform::apply(transform, tri.points[0]);
	pod::Vector3f v1 = uf::transform::apply(transform, tri.points[1]);
	pod::Vector3f v2 = uf::transform::apply(transform, tri.points[2]);

	uf::debug::drawLine( v0, v1 );
	uf::debug::drawLine( v1, v2 );
	uf::debug::drawLine( v2, v0 );
}
void uf::debug::addLine( const pod::Vector3f& start, const pod::Vector3f& end, const pod::Vector4f& color, float ttl ) {
	impl::transientLines.emplace_back(impl::Line{ start, end, color, ttl });
}

void uf::debug::drawLines( float dt ) {
	for ( auto i = 0; i < impl::transientLines.size(); ) {
		auto& line = impl::transientLines[i];
		if ( line.ttl <= 0 ) {
			line = impl::transientLines.back();
			impl::transientLines.pop_back();
		} else {
			uf::debug::drawLine( line.start, line.end, line.color * pod::Vector4f{ 1, 1, 1, CLAMP( line.ttl, 0, 1 ) } );
			line.ttl -= dt * impl::decayRate;
			++i;
		}
	}
}

void uf::debug::drawText( const uf::stl::string& string, const pod::Vector3f& position, const pod::Vector4f& color ) {
	impl::texts.emplace_back( impl::Text{ string, position, color } );
}

void uf::debug::drawTexts( float dt ) {
	impl::labels.clear();
	if ( impl::texts.empty() && !impl::atlas ) return;
	STATIC_THREAD_LOCAL(uf::stl::vector<impl::Text>, texts);
	texts.clear();
	std::swap( impl::texts, texts );

	uf::stl::vector<pod::GlyphBox> textLayout;
	// pre-init with ASCII characters
	if ( impl::textAtlas.image.pixels.empty() ) {
		uf::stl::string ascii = "";
		for ( char c = 32; c < 127; ++c ) ascii += c;
		auto tokens = uf::glyph::parseTextTokens( ascii, {0,0,0,0} );
		for ( auto& g : uf::glyph::calculateLayout( tokens, impl::textSettings ) ) textLayout.emplace_back( g );
	}
	const size_t seeded = textLayout.size();
	for ( auto& text : texts ) {
		auto tokens = uf::glyph::parseTextTokens( text.string, text.color );
		for ( auto& g : uf::glyph::calculateLayout( tokens, impl::textSettings ) ) {
			g.anchor += text.position;
			textLayout.emplace_back( g );
		}
	}
	const bool dirty = uf::glyph::generateAtlas( textLayout, impl::textSettings, impl::textAtlas );
	if ( dirty || !impl::atlas ) {
		if ( impl::atlas ) uf::renderer::updateTexture( impl::atlas, impl::textAtlas.image );
		else impl::atlas = uf::renderer::createTexture( impl::textAtlas.image );
	}
	for ( size_t i = seeded; i < textLayout.size(); ++i ) {
		const auto& g = textLayout[i];
		const auto hash = FMT_FORMAT( "{}", uf::glyph::hashSettings( g.code, impl::textSettings ) );
		const auto a = uf::atlas::mapUv( impl::textAtlas, pod::Vector2f{ 0, 0 }, hash ), b = uf::atlas::mapUv( impl::textAtlas, pod::Vector2f{ 1, 1 }, hash );
		impl::labels.emplace_back( uf::renderer::WorldGlyph{ g.anchor, { g.box.x, g.box.y, g.box.w, g.box.h }, { a.x, a.y, b.x, b.y }, g.color } );
	}
}
void uf::debug::lost() { impl::atlas = 0; }
void uf::debug::draw( float dt ) {
	uf::debug::drawLines( dt );
	uf::debug::drawTexts( dt );
	uf::renderer::debug( uf::renderer::Debug{ impl::lines, impl::labels, impl::atlas, uf::physics::settings.debugDraw.depthTest, std::max( 1.0f, std::round( 2.0f * uf::gui::scale() ) ) } );
	impl::lines.clear();
}
