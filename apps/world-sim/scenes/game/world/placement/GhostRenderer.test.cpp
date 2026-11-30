// The placement ghost of a parts item on the null backend (rotatable-placed-items 14.4): a view the build refuses is
// held like any other, so a ghost that stays at that turn (a crate waiting for delivery draws one every frame) builds
// and logs it once, not every frame.

#include "GhostRenderer.h"

#include "BaseShader.h"
#include "backend/NullBackend.h"
#include "primitives/Primitives.h"

#include <assets/PartsAsset.test.h>
#include <assets/TurnQuanta.h>
#include <utils/Log.h>
#include <world/camera/WorldCamera.h>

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
			Renderer::Primitives::init(std::make_unique<Renderer::backend::NullBackend>(), base_shader::source());
			Renderer::Primitives::setViewport(800, 600);
		}

		void TearDown() override {
			foundation::Logger::setSink(nullptr, nullptr);
			Renderer::Primitives::shutdown();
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
	foundation::Logger::setSink(
		[](void* context, const foundation::LogRecord& record) {
			if (std::string_view(record.message).find("Overflowing: view at 135 degrees") != std::string_view::npos) {
				++static_cast<Lines*>(context)->count;
			}
		},
		&lines
	);
	world_sim::GhostRenderer ghost;
	world::WorldCamera		 camera;
	camera.setPosition({0.0F, 0.0F});
	for (int frame = 0; frame < 30; ++frame) {
		ghost.beginFrame();
		ghost.render("Overflowing", {0.0F, 0.0F}, assets::turnQuantaFromDegrees(135.0), camera, 800, 600, false, true, 1.0F);
		ghost.endFrame();
	}
	EXPECT_EQ(lines.count.load(), 1) << "built and logged once while the ghost stays at 135 degrees";

	// A turn whose view builds draws as before; back at the refused turn after it was let go, it is built again.
	ghost.beginFrame();
	ghost.render("Overflowing", {0.0F, 0.0F}, 0, camera, 800, 600, false, true, 1.0F);
	ghost.endFrame();
	ghost.beginFrame();
	ghost.render("Overflowing", {0.0F, 0.0F}, assets::turnQuantaFromDegrees(135.0), camera, 800, 600, false, true, 1.0F);
	ghost.endFrame();
	EXPECT_EQ(lines.count.load(), 2);
}
