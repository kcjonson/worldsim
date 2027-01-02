// Stands on a null backend. The layout (fields/StandLayout.h) says what each list is to hold.

#include "world/rendering/CropRenderer.h"

#include "BaseShader.h"

#include <assets/AssetRegistry.h>
#include <assets/placement/DrawBound.h>
#include <assets/placement/PlacementExecutor.h>
#include <cedar/backend/NullBackend.h>
#include <cedar/primitives/Primitives.h>
#include <construction/ConstructionPoints.test.h>
#include <fields/RowAxes.h>
#include <world/camera/GroundTurn.h>
#include <world/camera/WorldCamera.h>
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <glm/geometric.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <limits>
#include <memory>
#include <numbers>
#include <span>
#include <tuple>
#include <utility>
#include <vector>

namespace {

	using cedar::backend::NullBackend;
	using fields::GroundState;
	using fields::GroundUse;
	using fields::PlantingId;
	using worldview::CropRenderer;

	constexpr const char*  kGrower = "Test_Grower";
	constexpr std::int64_t kStandMm = 500;
	constexpr float		   kTallMeters = 0.5F;
	constexpr std::uint8_t kRipe = 2;
	constexpr std::uint8_t kPastRipe = 3;
	constexpr int		   kViewport = 2000;
	constexpr int		   kTurnDegrees = 17;

	constexpr GroundUse kTilled{.state = GroundState::Tilled};
	constexpr GroundUse kWorked{.state = GroundState::Worked};

	constexpr GroundUse sownWith(PlantingId planting) {
		return {.state = GroundState::Sown, .planting = planting};
	}

	std::vector<geometry::RegionPolygon> rectangle(std::int64_t west, std::int64_t north, std::int64_t east, std::int64_t south) {
		const geometry::Ring ring{{west, north}, {east, north}, {east, south}, {west, south}};
		return {{ring, {}}};
	}

	// A crop with a stage every 100 degree-days, whose stands are half a metre wide.
	std::uint32_t defineGrower() {
		assets::AssetDefinition plant;
		plant.defName = kGrower;
		plant.ageClasses = {
			{.name = "Young", .variants = 2},
			{.name = "Tall", .variants = 3},
			{.name = "Ripe", .variants = 2},
			{.name = "Dry", .variants = 1}
		};
		plant.cultivation.emplace();
		plant.cultivation->stages = {
			{.ageClass = 0, .degreeDays = 100.0F}, {.ageClass = 1, .degreeDays = 100.0F}, {.ageClass = kRipe, .degreeDays = 100.0F}
		};
		plant.cultivation->ripe = kRipe;
		plant.cultivation->pastRipe = kPastRipe;
		plant.cultivation->holdsDays = 30.0F;
		plant.cultivation->standWidthMeters = 0.5F;
		auto& registry = assets::AssetRegistry::Get();
		registry.registerTestDefinition(std::move(plant));
		return registry.getDefNameId(kGrower);
	}

	// A square as large as a stand's slot, so that a field of them hides all of its soil.
	cedar::TessellatedMesh squareOf(const cedar::Color& color) {
		cedar::TessellatedMesh mesh;
		const float			   half = kTallMeters / 2.0F;
		mesh.vertices = {{-half, -kTallMeters}, {half, -kTallMeters}, {half, 0.0F}, {-half, 0.0F}};
		mesh.indices = {0, 1, 2, 0, 2, 3};
		mesh.colors.assign(4, color);
		return mesh;
	}

	/// A stand as it is drawn: its age class and variant, its place in the rows, and its size.
	using Place = std::tuple<int, int, std::int64_t, std::int64_t, float>;

	std::vector<Place> listedIn(const CropRenderer& renderer, std::size_t patch) {
		std::vector<Place> places;
		for (const CropRenderer::Block& block : renderer.blocksOf(patch)) {
			for (const CropRenderer::List& list : block.lists) {
				for (const cedar::InstanceData& instance : list.instances) {
					places.emplace_back(
						static_cast<int>(list.ageClass),
						static_cast<int>(list.variant),
						block.middle.x + std::llround(static_cast<double>(instance.worldPosition.x) * 1000.0),
						block.middle.y + std::llround(static_cast<double>(instance.worldPosition.y) * 1000.0),
						instance.scale
					);
				}
			}
		}
		std::ranges::sort(places);
		return places;
	}

	class CropRendererTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			assets::AssetRegistry::Get().clearDefinitions();
			crop = defineGrower();
			auto null = std::make_unique<NullBackend>();
			backend = null.get();
			cedar::Primitives::init(std::move(null), base_shader::source());
			camera.setCenter(ecs::test::kLanding);
			camera.setZoom(4.0F);
			renderer = makeRenderer();
		}
		void TearDown() override {
			renderer.reset(); // its meshes go before the backend does
			cedar::Primitives::shutdown();
			assets::AssetRegistry::Get().clearDefinitions();
		}

		[[nodiscard]] std::unique_ptr<CropRenderer> makeRenderer() const {
			return std::make_unique<CropRenderer>([this](const assets::AssetDefinition&, assets::TreeTraits traits) {
				return traits.ageClass == kRipe ? &ripeSquare : &greenSquare;
			});
		}

		PlantingId sow(std::int64_t day, const std::vector<geometry::RegionPolygon>& ground) {
			const PlantingId id = plantings.joinOrBegin({.field = 1, .crop = crop, .day = day}, construction::test::at(0, 0));
			worked.join(rows, ground);
			worked.move(rows, ground, kTilled, sownWith(id));
			return id;
		}

		[[nodiscard]] std::size_t patchOf(PlantingId planting) const {
			const auto patch = std::ranges::find(worked.patches(), sownWith(planting), &fields::GroundPatch::use);
			return static_cast<std::size_t>(std::distance(worked.patches().begin(), patch));
		}

		[[nodiscard]] assets::RenderFrame view() const { return {camera, kViewport, kViewport, world::kBasePixelsPerMeter}; }

		void frame(CropRenderer& drawn) const { drawn.follow({.worked = worked, .plantings = plantings, .pace = pace}, view()); }

		/// More frames than any change here takes.
		void settle(CropRenderer& drawn) const {
			for (int each = 0; each < 60; ++each) {
				frame(drawn);
			}
		}

		void draw() const {
			backend->clearRecord();
			const assets::PlacementExecutor executor(assets::AssetRegistry::Get());
			const assets::DrawBound			everywhere = assets::DrawBound::everywhere();
			const assets::RenderFrame		now = view();
			worldview::RenderStats			stats;
			renderer->draw(
				{.executor = executor, .viewChunks = {}, .dynamicEntities = nullptr, .frame = now, .drawBound = everywhere}, stats
			);
		}

		/// Where each stand was drawn, in metres from the camera along the screen. Right for one block, as a mesh's instances
		/// are those it was last drawn with.
		[[nodiscard]] std::vector<glm::dvec2> drawnFromCamera() const {
			std::vector<glm::dvec2> places;
			for (const NullBackend::RecordedDraw& draw : backend->draws()) {
				const std::span<const std::uint8_t> bytes = backend->bufferContents(backend->geometry(draw.call.geometry)->instances);
				std::vector<cedar::InstanceData>	instances(draw.call.instanceCount);
				if (bytes.size() < instances.size() * sizeof(cedar::InstanceData)) {
					ADD_FAILURE() << "fewer instances than were drawn";
					continue;
				}
				std::memcpy(instances.data(), bytes.data(), instances.size() * sizeof(cedar::InstanceData));
				world::ViewTurn turn;
				turn.cosine = static_cast<double>(draw.uniforms.cameraTurn.x);
				turn.sine = static_cast<double>(draw.uniforms.cameraTurn.y);
				for (const cedar::InstanceData& instance : instances) {
					places.push_back(turn.toView(glm::dvec2(instance.worldPosition) - glm::dvec2(draw.uniforms.cameraPosition)));
				}
			}
			return places;
		}

		/// Each stand within a redraw step of upright as its ground now stands, and after those to the north of it.
		void expectUprightFromNorthToSouth(std::size_t patch) const {
			const double turn = view().ground().footing(rows.frame).turn + kTurnDegrees * std::numbers::pi / 180.0;
			const double step = world::kRedrawTurnDegrees * std::numbers::pi / 180.0;
			ASSERT_FALSE(renderer->blocksOf(patch).empty());
			for (const CropRenderer::Block& block : renderer->blocksOf(patch)) {
				for (const CropRenderer::List& list : block.lists) {
					double before = -1e9;
					for (const cedar::InstanceData& instance : list.instances) {
						const double upright = -static_cast<double>(instance.rotation);
						EXPECT_LT(std::abs(world::turnPast(upright, turn)), step + 1e-3);
						const double south = world::ViewTurn(upright).toView(glm::dvec2(instance.worldPosition)).y;
						EXPECT_GE(south, before - 1e-3);
						before = south;
					}
				}
			}
		}

		/// What the layout and the growth say stands on a planting's ground.
		[[nodiscard]] std::vector<Place> laidOut(PlantingId planting) const {
			const assets::AssetDefinition& plant = *assets::AssetRegistry::Get().getDefinition(kGrower);
			const fields::Growth&		   growth = plantings.get(planting)->growth;
			const auto&					   ground = worked.patches()[patchOf(planting)].ground;
			std::vector<Place>			   places;
			for (const fields::Stand& stand : fields::standsIn(ground, planting, kStandMm, fields::blockOver(ground, kStandMm))) {
				int ageClass = kPastRipe;
				if (!fields::isPastRipe(*plant.cultivation, growth, pace)) {
					// The stages are 100 degree-days apart, and in the order of their classes.
					ageClass = std::min<int>(kRipe, static_cast<int>(fields::standDegreeDays(growth.degreeDays, stand.ahead) / 100.0) - 1);
				}
				if (ageClass >= 0) {
					const std::uint32_t variants = plant.ageClasses[static_cast<std::size_t>(ageClass)].variants;
					places.emplace_back(ageClass, static_cast<int>(fields::variantOf(stand, variants)), stand.at.x, stand.at.y, stand.size);
				}
			}
			std::ranges::sort(places);
			return places;
		}

		const cedar::TessellatedMesh greenSquare = squareOf({0.0F, 1.0F, 0.0F});
		const cedar::TessellatedMesh ripeSquare = squareOf({1.0F, 0.5F, 0.0F});
		fields::RowAxes			 rows{.frame = construction::test::landingFrame(), .origin = {}, .rowMillidegrees = kTurnDegrees * 1000};
		const fields::GrowthPace pace{};
		NullBackend*			 backend = nullptr;
		world::WorldCamera		 camera;
		std::uint32_t			 crop = 0;
		fields::WorkedGround	 worked;
		fields::Plantings		 plantings;
		std::unique_ptr<CropRenderer> renderer;
	};

	// Without it stands show on cut ground, are missing at a block's edge, or are of a stage they have left, and a field looks
	// otherwise once its lists are made afresh, as after a load.
	TEST_F(CropRendererTest, ListsAreTheLayoutAfterAnyMixOfDaysAndCuts) {
		const PlantingId				  planting = sow(0, rectangle(0, 0, 100'000, 70'000));
		const std::vector<fields::Growth> days{
			{.degreeDays = 0.0},
			{.degreeDays = 99.0},
			{.degreeDays = 102.0},
			{.degreeDays = 150.0},
			{.degreeDays = 205.0},
			{.degreeDays = 320.0},
			{.degreeDays = 320.0, .daysSinceRipe = 200.0},
		};
		std::int64_t cut = 0;
		for (const fields::Growth& growth : days) {
			SCOPED_TRACE(growth.degreeDays);
			plantings.setGrowth(planting, growth);
			settle(*renderer);
			EXPECT_EQ(listedIn(*renderer, patchOf(planting)), laidOut(planting));

			worked.move(rows, rectangle(cut, 0, cut + 9300, 50'000 + cut / 10), sownWith(planting), kWorked);
			cut += 9300;
			settle(*renderer);
			const std::vector<Place> listed = listedIn(*renderer, patchOf(planting));
			EXPECT_EQ(listed, laidOut(planting));
			const std::unique_ptr<CropRenderer> later = makeRenderer();
			settle(*later);
			EXPECT_EQ(listed, listedIn(*later, patchOf(planting)));
		}
		EXPECT_FALSE(listedIn(*renderer, patchOf(planting)).empty());
	}

	// Without it a stand leans with its rows, or covers the one in front of it.
	TEST_F(CropRendererTest, StandsAreUprightAndEachListRunsFromNorthToSouth) {
		const PlantingId planting = sow(0, rectangle(0, 0, 20'000, 20'000));
		plantings.setGrowth(planting, {.degreeDays = 250.0});
		settle(*renderer);
		expectUprightFromNorthToSouth(patchOf(planting));
	}

	// The same once the view has panned to where the ground stands turned otherwise, which near a pole takes a few metres.
	TEST_F(CropRendererTest, StandsAreUprightAndInOrderAgainAfterTheViewTurns) {
		const world::WorldPoint byThePole = world::test::pointAt(world::test::kTestPlaces.back());
		rows.frame = world::Frame::at(byThePole);
		camera.setCenter(byThePole);
		camera.setZoom(2.0F);
		const PlantingId planting = sow(0, rectangle(0, 0, 36'000, 20'000));
		plantings.setGrowth(planting, {.degreeDays = 250.0});
		settle(*renderer);
		ASSERT_EQ(renderer->blocksOf(patchOf(planting)).size(), 6U);
		const double before = view().ground().footing(rows.frame).turn;
		for (const double east : {5.0, 10.0}) {
			SCOPED_TRACE(east);
			camera.setCenter(rows.frame.point(glm::dvec2(east, 0.0)));
			ASSERT_GT(std::abs(world::turnPast(before, view().ground().footing(rows.frame).turn)), east / 200.0) << "it is 100 m off";
			draw(); // four blocks are put in order in a frame
			draw();
			expectUprightFromNorthToSouth(patchOf(planting));
		}
	}

	// Without it a crop stands beside its field far from where the field's frame does, or anywhere but at the landing.
	TEST_F(CropRendererTest, StandsAreDrawnWhereTheLayoutHasThem) {
		for (const world::test::TestPlace& place : world::test::kTestPlaces) {
			SCOPED_TRACE(place);
			rows.frame = world::Frame::at(construction::test::buildableAt(place));
			rows.origin = {1'500'000, 20'000};
			worked = {};
			renderer = makeRenderer();
			camera.setCenter(fields::placeOf(rows, {}));
			const PlantingId planting = sow(0, rectangle(0, 0, 10'000, 10'000));
			plantings.setGrowth(planting, {.degreeDays = 250.0});
			settle(*renderer);
			ASSERT_EQ(renderer->blocksOf(patchOf(planting)).size(), 1U);
			draw();

			const std::vector<glm::dvec2> stands = drawnFromCamera();
			const std::vector<Place>	  expected = laidOut(planting);
			ASSERT_FALSE(expected.empty());
			ASSERT_EQ(stands.size(), expected.size());
			const assets::RenderFrame now = view();
			for (const auto& [ageClass, variant, east, south, size] : expected) {
				const glm::dvec2 there(now.meters(fields::placeOf(rows, {east, south})) - now.cameraPosition());
				double			 nearest = std::numeric_limits<double>::infinity();
				for (const glm::dvec2& stand : stands) {
					nearest = std::min(nearest, glm::length(stand - there));
				}
				EXPECT_LT(nearest, 0.01) << east << ", " << south;
			}
		}
	}

	// Without it every day lists every field again, a large one in a single frame, or a field blinks as its stage changes.
	TEST_F(CropRendererTest, OnlyWhatChangedIsListedAgainFourBlocksAFrameWhileTheOldListsStay) {
		const PlantingId first = sow(0, rectangle(0, 0, 72'000, 30'000));
		const PlantingId second = sow(1, rectangle(0, 32'000, 72'000, 62'000));
		plantings.setGrowth(first, {.degreeDays = 120.0});
		plantings.setGrowth(second, {.degreeDays = 120.0});
		settle(*renderer);
		EXPECT_EQ(renderer->blocksListed(), 20U) << "two rows of five in each, 32 stands a side";

		plantings.setGrowth(first, {.degreeDays = 130.0});
		plantings.setGrowth(second, {.degreeDays = 130.0});
		settle(*renderer);
		EXPECT_EQ(renderer->blocksListed(), 20U) << "no stand came to another stage";

		const std::vector<Place> before = listedIn(*renderer, patchOf(first));
		plantings.setGrowth(first, {.degreeDays = 198.0});
		for (const std::uint64_t listed : {24U, 28U}) {
			frame(*renderer);
			EXPECT_EQ(renderer->blocksListed(), listed);
			EXPECT_EQ(listedIn(*renderer, patchOf(first)), before);
		}
		frame(*renderer);
		EXPECT_EQ(listedIn(*renderer, patchOf(first)), laidOut(first));
		settle(*renderer);
		EXPECT_EQ(renderer->blocksListed(), 30U) << "the other planting's are as they were";

		worked.move(rows, rectangle(0, 32'000, 9000, 62'000), sownWith(second), kWorked);
		settle(*renderer);
		EXPECT_EQ(renderer->blocksListed(), 40U);

		const std::size_t patch = patchOf(first);
		worked.endPlanting(first);
		plantings.remove(first);
		frame(*renderer);
		EXPECT_TRUE(renderer->blocksOf(patch).empty());
	}

	// Without it a plant stands on behind its reaper, comes back for some frames once the strip is done, or is gone for good from
	// ground that was hardly begun.
	TEST_F(CropRendererTest, AStandGoesAsItsReaperPassesItAndNoneComesBack) {
		const PlantingId planting = sow(0, rectangle(0, 0, 20'000, 3000));
		plantings.setGrowth(planting, {.degreeDays = 320.0});
		settle(*renderer);
		const std::size_t		 patch = patchOf(planting);
		const std::vector<Place> all = listedIn(*renderer, patch);
		// Those left of the second of the field's strips once it is cut as far as that.
		const auto past = [&all](std::int64_t cutTo) {
			std::vector<Place> left = all;
			std::erase_if(left, [cutTo](const Place& place) {
				const auto middleOf = [](std::int64_t at) {
					return (at / kStandMm * kStandMm) + (kStandMm / 2);
				};
				const std::int64_t across = middleOf(std::get<3>(place));
				return middleOf(std::get<2>(place)) < cutTo && across > 1000 && across < 2000;
			});
			return left;
		};
		const auto reapFrom = [&](std::int64_t from, double millimeters) {
			const fields::Stretch stretch{
				.strip =
					{.field = 1,
					 .rowMillidegrees = rows.rowMillidegrees,
					 .band = 1,
					 .work = fields::StripWork::Reap,
					 .patch = static_cast<std::uint32_t>(patch)},
				.worker = 1,
				.rows = rows,
				.ground = rectangle(from, 1000, 10'000, 2000).front(),
				.outline = rectangle(0, 0, 20'000, 3000).front().outer,
				.from = from,
				.to = 10'000,
				.crop = crop,
			};
			worked.begin(stretch);
			EXPECT_TRUE(worked.moveOn(1, stretch.strip, millimeters));
			return stretch.strip;
		};
		const auto finish = [&](const fields::StripKey& strip) {
			worked.end(strip);
			const auto cut = [&](const fields::Stretch& stretch, const std::vector<geometry::RegionPolygon>& ground) {
				worked.move(stretch.rows, ground, sownWith(planting), kWorked);
			};
			EXPECT_EQ(worked.joinEnded(cut), strip);
		};

		const fields::StripKey first = reapFrom(0, 1000.0);
		frame(*renderer);
		EXPECT_EQ(listedIn(*renderer, patch), past(1000));
		EXPECT_LT(past(1000).size(), all.size());
		ASSERT_TRUE(worked.moveOn(1, first, 2240.0));
		frame(*renderer);
		EXPECT_EQ(listedIn(*renderer, patch), past(3240));
		finish(first);
		for (int each = 0; each < 10; ++each) {
			frame(*renderer);
			ASSERT_EQ(listedIn(*renderer, patch), past(3240)) << "frame " << each;
		}
		EXPECT_EQ(past(3240), laidOut(planting));

		const fields::StripKey second = reapFrom(3240, 15.0); // past the middle of a stand, and too little to cut
		frame(*renderer);
		EXPECT_EQ(listedIn(*renderer, patch), past(3255));
		finish(second);
		settle(*renderer);
		EXPECT_EQ(listedIn(*renderer, patch), past(3240));
	}

	// Without it a ripe field far off is bare soil, its plants go all at once, or ones out of view are sent.
	TEST_F(CropRendererTest, StandsFadeWithZoomAndTheirColourTakesTheSoil) {
		const PlantingId planting = sow(0, rectangle(0, 0, 10'000, 10'000));
		plantings.setGrowth(planting, {.degreeDays = 400.0});
		settle(*renderer);
		const std::size_t patch = patchOf(planting);
		const std::size_t all = listedIn(*renderer, patch).size();
		ASSERT_GT(all, 0U);

		const auto drawnAt = [&](float zoom, float alpha) {
			camera.setZoom(zoom);
			draw();
			std::size_t stands = 0;
			for (const NullBackend::RecordedDraw& each : backend->draws()) {
				stands += each.call.instanceCount;
				EXPECT_FLOAT_EQ(each.uniforms.bakedAlpha, alpha);
			}
			return stands;
		};
		const auto overSoil = [&] {
			return renderer->overSoil(view().scale()).at(patch);
		};
		EXPECT_EQ(drawnAt(4.0F, 1.0F), all);
		EXPECT_FLOAT_EQ(overSoil().a, 0.0F);
		EXPECT_EQ(drawnAt(1.0F, 1.0F / 3.0F), all) << "4 pixels tall, a third of the way from 3 to 6";
		EXPECT_NEAR(overSoil().a, 2.0F / 3.0F, 1e-5F);
		EXPECT_EQ(drawnAt(0.5F, 0.0F), 0U);
		EXPECT_NEAR(overSoil().a, 1.0F, 1e-5F);
		EXPECT_NEAR(overSoil().r, 1.0F, 1e-5F);
		EXPECT_NEAR(overSoil().g, 0.5F, 1e-5F);

		camera.setCenter(construction::test::at(500'000, 0));
		EXPECT_EQ(drawnAt(4.0F, 1.0F), 0U);
	}

} // namespace
