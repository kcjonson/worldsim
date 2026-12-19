// The placement ghost of a parts item on the null backend (rotatable-placed-items 14.4): its view is the renderer's
// item view cache's, where a view the build refuses is held as refused, so a ghost that stays at that turn (a crate
// waiting for delivery draws one every frame) or is dragged through refused turns builds and logs each once, not
// every frame.

#include "GhostRenderer.h"
#include "scenes/game/LandingTestPoints.test.h"

#include "BaseShader.h"
#include <cedar/backend/NullBackend.h>
#include <cedar/primitives/Primitives.h>

#include <assets/PartsAsset.test.h>
#include <assets/TurnQuanta.h>
#include <cedar/utils/Log.h>
#include <world/camera/WorldCamera.h>
#include <world/rendering/InstancedEntityRenderer.h>

#include <gtest/gtest.h>

#include <atomic>
#include <memory>
#include <string>
#include <string_view>

namespace {

	using namespace assets::parts_fixtures;

	class GhostRendererTest : public PartsTest {
	  protected:
		void SetUp() override {
			PartsTest::SetUp();
			cedar::Primitives::init(std::make_unique<cedar::backend::NullBackend>(), base_shader::source());
			cedar::Primitives::setViewport(800, 600);
		}

		void TearDown() override {
			cedar::Logger::setSink(nullptr, nullptr);
			cedar::Primitives::shutdown();
			PartsTest::TearDown();
		}
	};

} // namespace

TEST_F(GhostRendererTest, ARefusedViewIsBuiltAndLoggedOnceWhileTheGhostStaysAtItsTurn) {
	writeOverflowingBox("Overflowing");
	ASSERT_NE(load("Overflowing", assets::AssetChecks::Game), nullptr);
	struct Lines {
		std::atomic<int> count{0};
	};
	Lines lines;
	cedar::Logger::setSink(
		[](void* context, const cedar::LogRecord& record) {
			if (std::string_view(record.message).find("Overflowing: view at 135 degrees") != std::string_view::npos) {
				++static_cast<Lines*>(context)->count;
			}
		},
		&lines
	);
	auto						 views = std::make_unique<worldview::InstancedEntityRenderer>();
	world_sim::GhostRenderer	 ghost;
	world::WorldCamera			 camera;
	camera.setCenter(world_sim::testing::fromLandingPoint(glm::vec2(0.0F, 0.0F)));
	for (int frame = 0; frame < 30; ++frame) {
		ghost.beginFrame();
		ghost.render(*views, "Overflowing", world_sim::testing::fromLanding(0.0, 0.0), assets::turnQuantaFromDegrees(135.0), camera, 800, 600, false, true, 1.0F);
		ghost.endFrame();
	}
	EXPECT_EQ(lines.count.load(), 1) << "built and logged once while the ghost stays at 135 degrees";

	// Dragged back and forth through refused turns, letting each view go a frame later: each turn logs once.
	lines.count = 0;
	const auto counting = [](void* context, const cedar::LogRecord& record) {
		if (std::string_view(record.message).find("Overflowing: view at") != std::string_view::npos) {
			++static_cast<Lines*>(context)->count;
		}
	};
	cedar::Logger::setSink(counting, &lines);
	for (int sweep = 0; sweep < 2; ++sweep) {
		for (const double degrees : {120.0, 125.0, 130.0, 135.0}) {
			ghost.beginFrame();
			ghost.render(*views, "Overflowing", world_sim::testing::fromLanding(0.0, 0.0), assets::turnQuantaFromDegrees(degrees), camera, 800, 600, false, true, 1.0F);
			ghost.endFrame();
		}
	}
	EXPECT_EQ(lines.count.load(), 3) << "120, 125, and 130 once each; 135 was logged before";
	views.reset(); // its meshes go while the backend is there
	cedar::Logger::setSink(nullptr, nullptr);
}
