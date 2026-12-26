// The threads that build skeleton figures' meshes (docs/technical/rendering/skeleton-figures.md, section 5.15).

#include "world/rendering/FigureBuilder.h"

#include <assets/AssetRegistry.h>
#include <assets/ViewConfig.h>
#include <assets/figure/GarmentDrawings.test.h>
#include <ecs/figure/WornLooks.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <string>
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
			std::filesystem::copy(repo / "world" / "materials", temporary.path() / "materials", std::filesystem::copy_options::recursive);
			ASSERT_TRUE(assets::GameViewConfig::Get().loadFromFile(repo / "config", assets::kViewConfigFile));
			wear(nullptr);
		}
		void TearDown() override { assets::AssetRegistry::Get().clear(); }

		/// Loads the registry again from the temporary assets, and dresses the look in `worn`, or in the def's first outfit.
		void wear(const ecs::WornLooks* worn) {
			assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			registry.clear();
			registry.loadDefinitionsFromFolder(temporary.path().string(), assets::AssetChecks::Authoring);
			const assets::AssetDefinition* human = registry.getDefinition("Human");
			ASSERT_TRUE(human != nullptr && human->figure != nullptr);
			look = std::make_shared<const assets::FigureLook>(worldview::personLook(*human, nullptr, worn));
		}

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

// A garment drawn on slots is read from its look and nowhere else: cleared from the registry and loaded again with other
// drawings while people in it are being built, it is drawn on each as it was when he was asked for.
TEST_F(FigureBuilderTest, ADrawnGarmentIsBuiltAsItWasWhenAskedForThoughItsDefIsLoadedAgain) {
	const std::vector<assets::TestGarment> drawn = assets::testGarments();
	ecs::WornLooks						   worn;
	worn.garments = {{"SlotTrousers", "MaterialTwo"}, {"StripedShirt", "MaterialOne"}, {"OpenCoat", "MaterialTwo"}};
	for (const ecs::WornLooks::Garment& garment : worn.garments) {
		static_cast<void>(assets::writeTestGarment(temporary.path(), *std::ranges::find(drawn, garment.defName, &assets::TestGarment::name)));
	}
	wear(&worn);
	ASSERT_EQ(look->outfit.size(), worn.garments.size());
	constexpr uint16_t kPeople = 24;
	FigureBuilder	   builder(2);
	const auto		   everyStep = [&] {
		std::vector<FigureBuilder::Job> jobs;
		for (uint16_t person = 1; person <= kPeople; ++person) {
			jobs.push_back(walking(person, person));
		}
		return jobs;
	};
	const std::vector<FigureBuilder::Finished> before = builder.buildNow(everyStep());
	for (FigureBuilder::Job& job : everyStep()) {
		builder.ask(std::move(job));
	}
	assets::AssetRegistry::Get().clear();
	look.reset();

	assets::TestGarment redrawn = *std::ranges::find(drawn, "TuxedoJacket", &assets::TestGarment::name);
	redrawn.name = "OpenCoat";
	std::filesystem::remove_all(temporary.path() / "OpenCoat");
	static_cast<void>(assets::writeTestGarment(temporary.path(), redrawn));
	wear(&worn);
	builder.waitUntilIdle();
	const std::vector<FigureBuilder::Finished> after = builder.takeFinished();
	ASSERT_EQ(after.size(), before.size());
	for (const FigureBuilder::Finished& done : after) {
		const assets::FigureMesh& wanted = *before[done.job.figure - 1].mesh;
		ASSERT_TRUE(done.mesh->error.empty()) << done.mesh->error;
		EXPECT_EQ(done.mesh->mesh.vertices, wanted.mesh.vertices);
		EXPECT_EQ(done.mesh->mesh.indices, wanted.mesh.indices);
		EXPECT_TRUE(std::ranges::equal(done.mesh->mesh.colors, wanted.mesh.colors, [](const cedar::Color& one, const cedar::Color& other) {
			return one.r == other.r && one.g == other.g && one.b == other.b && one.a == other.a;
		}));
	}
	EXPECT_NE(builder.buildNow({walking(1, 1)}).front().mesh->mesh.vertices, before.front().mesh->mesh.vertices) << "the coat as it is drawn now";
}
