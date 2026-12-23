// The threads that build skeleton figures' meshes (docs/technical/rendering/skeleton-figures.md, section 5.15).

#include "world/rendering/FigureBuilder.h"

#include <assets/AssetRegistry.h>
#include <assets/ViewConfig.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <utility>
#include <vector>

namespace {

	using worldview::FigureBuilder;

	class FigureBuilderTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			const std::filesystem::path repo = test_support::repoRoot() / "assets";
			std::filesystem::copy(repo / "world" / "creatures" / "Human", temporary.path() / "Human");
			std::filesystem::copy(repo / "world" / "garments", temporary.path() / "garments", std::filesystem::copy_options::recursive);
			ASSERT_TRUE(assets::GameViewConfig::Get().loadFromFile(repo / "config", assets::kViewConfigFile));
			assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			registry.clear();
			registry.loadDefinitionsFromFolder(temporary.path().string(), assets::AssetChecks::Authoring);
			const assets::AssetDefinition* human = registry.getDefinition("Human");
			ASSERT_TRUE(human != nullptr && human->figure != nullptr);
			look = std::make_shared<const assets::FigureLook>(worldview::personLook(*human, nullptr, nullptr));
		}
		void TearDown() override { assets::AssetRegistry::Get().clear(); }

		/// `figure`, `phaseStep` steps into his walk.
		[[nodiscard]] FigureBuilder::Job walking(ecs::EntityID figure, uint16_t phaseStep) const {
			worldview::FigureKey key;
			key.figure = look->figure.get();
			key.clip = look->figure->clip("walk");
			key.phaseStep = phaseStep;
			key.level = 3;
			return {.figure = figure, .build = worldview::figureBuild(key), .look = look, .cloth = nullptr};
		}

		test_support::TempFolder				  temporary{"figure-builder"};
		std::shared_ptr<const assets::FigureLook> look;
	};

} // namespace

TEST(FigureBuilderThreads, AreFewerOnASmallMachineAndNeverNone) {
	EXPECT_EQ(FigureBuilder::threadsFor(0), 1U) << "a machine that does not say";
	EXPECT_EQ(FigureBuilder::threadsFor(4), 1U);
	EXPECT_EQ(FigureBuilder::threadsFor(8), 3U);
	EXPECT_EQ(FigureBuilder::threadsFor(12), 5U);
	EXPECT_EQ(FigureBuilder::threadsFor(64), 5U);
}

// With more figures than one thread keeps up with, a newer pose takes the place in the line of the one it replaces: each
// figure is built once, in the order they first asked, and nobody waits behind another's second.
TEST_F(FigureBuilderTest, ANewerPoseTakesThePlaceOfTheOneStillQueued) {
	FigureBuilder			   builder(1);
	constexpr ecs::EntityID kFigures = 8;
	for (ecs::EntityID figure = 1; figure <= kFigures; ++figure) {
		builder.ask(walking(figure, 1));
	}
	builder.ask(walking(kFigures, 9));
	builder.waitUntilIdle();
	const std::vector<FigureBuilder::Finished> finished = builder.takeFinished();
	ASSERT_EQ(finished.size(), kFigures);
	for (size_t index = 0; index < finished.size(); ++index) {
		EXPECT_EQ(finished[index].job.figure, index + 1);
		EXPECT_TRUE(finished[index].mesh->error.empty()) << finished[index].mesh->error;
	}
	EXPECT_EQ(finished.back().job.build.key.phaseStep, 9);
	EXPECT_TRUE(builder.takeFinished().empty());
}

// Dropped, a figure's mesh is not handed over whether it was queued, running, or built; asked for again, only the new one is.
TEST_F(FigureBuilderTest, ADroppedFiguresMeshIsNotHandedOver) {
	FigureBuilder builder(2);
	for (ecs::EntityID figure = 1; figure <= 6; ++figure) {
		builder.ask(walking(figure, 1));
	}
	builder.drop(1);
	builder.drop(6);
	builder.ask(walking(1, 9));
	builder.waitUntilIdle();
	builder.drop(3);
	std::vector<std::pair<ecs::EntityID, int>> handedOver;
	for (const FigureBuilder::Finished& done : builder.takeFinished()) {
		handedOver.emplace_back(done.job.figure, done.job.build.key.phaseStep);
	}
	std::ranges::sort(handedOver);
	EXPECT_EQ(handedOver, (std::vector<std::pair<ecs::EntityID, int>>{{1, 9}, {2, 1}, {4, 1}, {5, 1}}));

	builder.ask(walking(1, 1));
	builder.dropAll();
	builder.waitUntilIdle();
	EXPECT_TRUE(builder.takeFinished().empty());
}

// What a frame cannot do without comes back whole and in the order it was given, and what was queued is built as well.
TEST_F(FigureBuilderTest, BuildNowReturnsEveryJobInOrder) {
	FigureBuilder builder(2);
	for (ecs::EntityID figure = 100; figure < 110; ++figure) {
		builder.ask(walking(figure, 1));
	}
	std::vector<FigureBuilder::Job> jobs;
	for (ecs::EntityID figure = 1; figure <= 7; ++figure) {
		jobs.push_back(walking(figure, static_cast<uint16_t>(figure)));
	}
	const std::vector<FigureBuilder::Finished> built = builder.buildNow(std::move(jobs));
	ASSERT_EQ(built.size(), 7U);
	for (size_t index = 0; index < built.size(); ++index) {
		EXPECT_EQ(built[index].job.figure, index + 1);
		EXPECT_FALSE(built[index].mesh->mesh.indices.empty());
	}
	EXPECT_TRUE(builder.buildNow({}).empty());
	builder.waitUntilIdle();
	EXPECT_EQ(builder.takeFinished().size(), 10U);
}

// A job keeps what it reads: the registry may be cleared, and the builder may go, with builds under way.
TEST_F(FigureBuilderTest, TheRegistryAndTheBuilderMayGoWithBuildsUnderWay) {
	{
		FigureBuilder builder(3);
		for (ecs::EntityID figure = 1; figure <= 20; ++figure) {
			builder.ask(walking(figure, static_cast<uint16_t>(figure)));
		}
		assets::AssetRegistry::Get().clear();
		std::weak_ptr<const assets::FigureLook> kept = look;
		look.reset();
		EXPECT_FALSE(kept.expired());
		while (builder.takeFinished().empty()) {
		}
	}
}
