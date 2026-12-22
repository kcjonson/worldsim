// The enclosed shade on the null backend: what reaches the GPU for the rooms in view, at the configured strength.

#include "world/rendering/RoomShadeRenderer.h"

#include "BaseShader.h"
#include <assets/ConstructionRegistry.h>
#include <cedar/backend/NullBackend.h>
#include <cedar/primitives/Primitives.h>
#include <test-support/TempFolder.h>

#include <glm/common.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace {

	using cedar::backend::NullBackend;
	using RoomRecord = ecs::RoomDetectionSystem::RoomRecord;

	constexpr int	kViewportWidth = 800;
	constexpr int	kViewportHeight = 600;
	constexpr float kPixelsPerMeter = 8.0F;

	const world::WorldPoint kLanding{};

	// A square room with its low corner at `corner`, in millimetres from the landing.
	RoomRecord squareRoom(std::uint64_t roomId, geometry::Vec2i64 corner, std::int64_t side) {
		RoomRecord room;
		room.roomId = roomId;
		room.frame = world::Frame::at(kLanding);
		room.ring = {corner, {corner.x + side, corner.y}, {corner.x + side, corner.y + side}, {corner.x, corner.y + side}};
		return room;
	}

	class RoomShadeRendererTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			assets::ConstructionRegistry::Get().clear();
			loadStrength("0.3");
			auto null = std::make_unique<NullBackend>();
			backend = null.get();
			cedar::Primitives::init(std::move(null), base_shader::source());
			cedar::Primitives::setViewport(kViewportWidth, kViewportHeight);
			camera.setCenter(kLanding + glm::vec2(5.0F, 5.0F));
		}
		void TearDown() override {
			cedar::Primitives::shutdown();
			assets::ConstructionRegistry::Get().clear();
		}

		void loadStrength(const std::string& fillAlpha) {
			const std::filesystem::path file = folder.path() / "rendering.xml";
			std::ofstream(file) << "<ConstructionRendering><RoomShade><fillAlpha>" << fillAlpha << "</fillAlpha></RoomShade></ConstructionRendering>";
			ASSERT_TRUE(assets::ConstructionRegistry::Get().loadRendering(file.string()).applied());
		}

		void render(const std::vector<RoomRecord>& rooms) {
			fills.sync(rooms);
			backend->clearRecord();
			shade.render({
				.rooms = rooms,
				.fills = fills,
				.camera = camera,
				.viewportWidth = kViewportWidth,
				.viewportHeight = kViewportHeight,
				.pixelsPerMeter = kPixelsPerMeter,
			});
		}

		// Every quad submitted since the record was cleared.
		std::vector<cedar::BatchInstance> submitted() const {
			std::vector<cedar::BatchInstance> quads;
			for (const NullBackend::RecordedDraw& draw : backend->draws()) {
				const std::span<const uint8_t> bytes = backend->bufferContents(backend->geometry(draw.call.geometry)->vertices);
				for (std::uint32_t index = 0; index < draw.call.instanceCount; ++index) {
					cedar::BatchInstance& quad = quads.emplace_back();
					std::memcpy(&quad, bytes.data() + ((draw.call.firstInstance + index) * sizeof(quad)), sizeof(quad));
				}
			}
			return quads;
		}

		test_support::TempFolder	  folder{"room-shade"};
		NullBackend*				  backend = nullptr;
		world::WorldCamera			  camera;
		worldview::RoomFillCache	  fills;
		worldview::RoomShadeRenderer shade;
	};

} // namespace

TEST_F(RoomShadeRendererTest, ARoomIsSubmittedOnceAtTheConfiguredStrengthLessItsHoles) {
	RoomRecord room = squareRoom(7, {0, 0}, 5000);
	room.holes = {{{2000, 2000}, {2000, 3000}, {3000, 3000}, {3000, 2000}}};
	render({room});

	ASSERT_EQ(shade.lastFrame().size(), 1U);
	EXPECT_EQ(shade.lastFrame().front().roomId, 7U);
	EXPECT_FLOAT_EQ(shade.lastFrame().front().alpha, 0.3F);

	double						 pixels = 0.0;
	const std::vector<cedar::BatchInstance> quads = submitted();
	ASSERT_FALSE(quads.empty()) << "the shade submits itself, whatever is drawn after it";
	for (const cedar::BatchInstance& quad : quads) {
		EXPECT_EQ(quad.fills[0], 77U << 24U) << "black at 0.3";
		const cedar::Vec2 one = quad.corners[1] - quad.corners[0];
		const cedar::Vec2 other = quad.corners[2] - quad.corners[0];
		pixels += std::abs((one.x * other.y) - (one.y * other.x)) * 0.5;
	}
	const double pixelsAMeter = kPixelsPerMeter * camera.zoom();
	EXPECT_NEAR(pixels, 24.0 * pixelsAMeter * pixelsAMeter, 1.0);
}

TEST_F(RoomShadeRendererTest, NothingIsDrawnWithNoRoomInViewOrNoStrength) {
	render({});
	EXPECT_TRUE(backend->draws().empty());

	const std::vector<RoomRecord> apart{squareRoom(1, {0, 0}, 5000), squareRoom(2, {200000, 0}, 5000), squareRoom(3, {0, -200000}, 5000)};
	render(apart);
	ASSERT_EQ(shade.lastFrame().size(), 1U);
	EXPECT_EQ(shade.lastFrame().front().roomId, 1U);

	loadStrength("0");
	render(apart);
	EXPECT_TRUE(shade.lastFrame().empty());
	EXPECT_TRUE(backend->draws().empty());
}

TEST_F(RoomShadeRendererTest, ARoomPartlyInViewIsDrawn) {
	// The view is 33.3 m by 25 m about (5, 5): this room's first corners are off its west edge.
	const RoomRecord room = squareRoom(1, {-14000, 4000}, 5000);
	fills.sync({room});
	EXPECT_TRUE(worldview::fillInView(*fills.find(1), camera, kViewportWidth, kViewportHeight, kPixelsPerMeter));
	const RoomRecord beyond = squareRoom(1, {-17000, 4000}, 5000);
	fills.sync({beyond});
	EXPECT_FALSE(worldview::fillInView(*fills.find(1), camera, kViewportWidth, kViewportHeight, kPixelsPerMeter));
}
