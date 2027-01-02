// Worked ground on a null backend, so that the builds, the uploads, and the draws run as they do in the game.

#include "world/rendering/TilledGroundRenderer.h"

#include "BaseShader.h"

#include <assets/ConstructionRegistry.h>
#include <cedar/backend/NullBackend.h>
#include <cedar/primitives/Primitives.h>
#include <construction/ConstructionPoints.test.h>
#include <core/Vec2i64.h>
#include <fields/FieldConfig.h>
#include <fields/RowAxes.h>
#include <fields/WorkedGround.h>
#include <polygon/Region.h>
#include <test-support/RepoRoot.h>
#include <world/camera/GroundTurn.h>
#include <world/camera/WorldCamera.h>
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <glm/geometric.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <thread>
#include <vector>

namespace {

	using cedar::backend::NullBackend;
	using fields::RowAxes;
	using geometry::Vec2i64;
	using worldview::TilledGroundKey;
	using worldview::TilledGroundMesh;
	using worldview::TilledGroundRenderer;

	constexpr int	 kViewport = 2000;
	constexpr double kHemMeters = static_cast<double>(worldview::kSoilHemMm) / 1000.0;

	geometry::Ring rectangle(Vec2i64 low, Vec2i64 high) {
		return {low, {high.x, low.y}, high, {low.x, high.y}};
	}

	/// A length of the first strip of a field, 10 by 1 m, with nothing of it worked.
	fields::Stretch stretchAlong(std::int64_t from, std::int64_t to) {
		return {
			.strip = {.field = 7},
			.worker = 1,
			.rows = {.frame = construction::test::landingFrame(), .origin = {}, .rowMillidegrees = 0},
			.ground = {rectangle({std::min(from, to), 0}, {std::max(from, to), 1000}), {}},
			.outline = rectangle({0, 0}, {10'000, 1000}),
			.from = from,
			.to = to,
		};
	}

	/// One mesh as it was drawn.
	struct Drawn {
		cedar::InstanceData						instance;
		std::vector<cedar::InstancedMeshVertex> vertices;
		glm::dvec2								cameraInPatch{0.0};
		world::ViewTurn							turn;

		[[nodiscard]] bool isSoil() const { return instance.colorTint.a == 1.0F; }
		[[nodiscard]] bool isStraws() const {
			return instance.colorTint.r == assets::ConstructionRegistry::Get().rendering().tilledGround.stubbleColor.r;
		}
		[[nodiscard]] glm::dvec2 fromCamera(std::size_t vertex) const {
			return turn.toView(glm::dvec2(vertices[vertex].position) - cameraInPatch);
		}
	};

	class TilledGroundRendererTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			assets::ConstructionRegistry::Get().clear();
			ASSERT_TRUE(
				assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string())
			);
			auto null = std::make_unique<NullBackend>();
			backend = null.get();
			cedar::Primitives::init(std::move(null), base_shader::source());
			camera.setCenter(ecs::test::kLanding);
			renderer = std::make_unique<TilledGroundRenderer>();
		}
		void TearDown() override {
			held = false;
			renderer.reset(); // its meshes go before the backend does
			cedar::Primitives::shutdown();
			assets::ConstructionRegistry::Get().clear();
		}

		[[nodiscard]] assets::RenderFrame view() const { return {camera, kViewport, kViewport, world::kBasePixelsPerMeter}; }

		/// Its builds wait while `held`.
		void makeRendererThatWaits() {
			renderer = std::make_unique<TilledGroundRenderer>([this](const TilledGroundKey& key) -> std::optional<TilledGroundMesh> {
				while (held) {
					std::this_thread::sleep_for(std::chrono::milliseconds(1));
				}
				return worldview::buildTilledGroundMesh(*key.ground, key.stubble);
			});
		}

		void frame() {
			backend->clearRecord();
			renderer->draw(worked, view());
		}

		[[nodiscard]] bool framesUntilLaid(std::uint64_t meshes) {
			const auto giveUp = std::chrono::steady_clock::now() + std::chrono::minutes(2);
			while (renderer->meshesLaid() < meshes && std::chrono::steady_clock::now() < giveUp) {
				frame();
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
			return renderer->meshesLaid() == meshes;
		}

		[[nodiscard]] std::vector<Drawn> drawn() const {
			std::vector<Drawn> meshes;
			for (const NullBackend::RecordedDraw& draw : backend->draws()) {
				const cedar::backend::GeometryDesc& geometry = *backend->geometry(draw.call.geometry);
				const std::span<const std::uint8_t> instance = backend->bufferContents(geometry.instances);
				const std::span<const std::uint8_t> vertices = backend->bufferContents(geometry.vertices);
				Drawn&								mesh = meshes.emplace_back();
				std::memcpy(&mesh.instance, instance.data(), sizeof(mesh.instance));
				mesh.vertices.resize(vertices.size() / sizeof(cedar::InstancedMeshVertex));
				std::memcpy(mesh.vertices.data(), vertices.data(), mesh.vertices.size() * sizeof(cedar::InstancedMeshVertex));
				mesh.cameraInPatch = glm::dvec2(draw.uniforms.cameraPosition);
				mesh.turn.cosine = static_cast<double>(draw.uniforms.cameraTurn.x);
				mesh.turn.sine = static_cast<double>(draw.uniforms.cameraTurn.y);
			}
			return meshes;
		}

		/// How far along its rows the first ground drawn goes, in metres.
		[[nodiscard]] double lengthDrawn() const {
			const std::vector<double> lengths = lengthsDrawn(false);
			return lengths.empty() ? 0.0 : lengths.front();
		}

		/// The same of all ground drawn, first what was replaced, then the patches, and then stretches: by its soil, or by
		/// its furrows.
		[[nodiscard]] std::vector<double> lengthsDrawn(bool isSoil) const {
			std::vector<double> lengths;
			for (const Drawn& mesh : drawn()) {
				if (mesh.isSoil() != isSoil || mesh.isStraws()) {
					continue;
				}
				const auto [west, east] =
					std::ranges::minmax(mesh.vertices, {}, [](const cedar::InstancedMeshVertex& vertex) { return vertex.position.x; });
				lengths.push_back(static_cast<double>(east.position.x - west.position.x));
			}
			return lengths;
		}

		void expectLengths(const std::vector<double>& expected) const {
			const std::vector<double> soils = lengthsDrawn(true);
			const std::vector<double> furrows = lengthsDrawn(false);
			ASSERT_EQ(soils.size(), expected.size());
			ASSERT_EQ(furrows.size(), expected.size());
			for (std::size_t ground = 0; ground < expected.size(); ++ground) {
				EXPECT_NEAR(furrows[ground], expected[ground], 1e-3) << "ground " << ground;
				EXPECT_NEAR(soils[ground], expected[ground] + kHemMeters, kHemMeters + 1e-3) << "ground " << ground;
			}
		}

		/// Ends the work on that strip and joins it.
		void finish(const fields::StripKey& strip) {
			worked.end(strip);
			ASSERT_EQ(worked.joinEnded({}), strip);
		}

		/// Frames in which a held build could not have been laid.
		void expectLengthsWhileHeld(const std::vector<double>& expected) {
			for (int waited = 0; waited < 5; ++waited) {
				frame();
				expectLengths(expected);
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
		}

		/// Whether a mesh reaches over the ground that many metres along the rows of a patch whose frame and axes are the view's.
		[[nodiscard]] static bool isOver(const Drawn& mesh, double along) {
			double west = std::numeric_limits<double>::infinity();
			double east = -west;
			for (std::size_t vertex = 0; vertex < mesh.vertices.size(); ++vertex) {
				const double there = mesh.fromCamera(vertex).x;
				west = std::min(west, there);
				east = std::max(east, there);
			}
			return west <= along && along <= east;
		}

		[[nodiscard]] bool isSoilAt(double along) const {
			return std::ranges::any_of(drawn(), [along](const Drawn& mesh) { return mesh.isSoil() && isOver(mesh, along); });
		}

		/// How strong the furrows and the straws are that show there, which are those drawn after the last soil.
		[[nodiscard]] std::vector<float> strengthsAt(double along) const {
			std::vector<float> strengths;
			for (const Drawn& mesh : drawn()) {
				if (isOver(mesh, along)) {
					if (mesh.isSoil()) {
						strengths.clear();
					} else {
						strengths.push_back(mesh.instance.colorTint.a);
					}
				}
			}
			return strengths;
		}

		static constexpr float kStrength = 0.17F; // the shipped rendering.xml's

		NullBackend*						  backend = nullptr;
		world::WorldCamera					  camera;
		fields::WorkedGround				  worked;
		std::atomic<bool>					  held = false; // the builds of a renderer made to wait
		std::atomic<std::uint64_t>			  builds = 0;	// that a renderer made to count them has made
		std::unique_ptr<TilledGroundRenderer> renderer;
	};

	// Two fields of one frame, a kilometre and a half from where it stands, whose rows run two ways.
	TEST_F(TilledGroundRendererTest, EachPatchLiesOnItsGroundAlongItsOwnRows) {
		const std::vector<Vec2i64> corners{{0, 0}, {9000, 1000}, {8000, 4000}, {0, 3000}};
		for (const world::test::TestPlace& place : world::test::kTestPlaces) {
			SCOPED_TRACE(place);
			const world::Frame		   frameThere = world::Frame::at(construction::test::buildableAt(place));
			const std::vector<RowAxes> rows{
				{.frame = frameThere, .origin = {1'500'000, 20'000}, .rowMillidegrees = 17'000},
				{.frame = frameThere, .origin = {1'500'000, 0}, .rowMillidegrees = 107'000},
			};
			worked = {};
			for (const RowAxes& axes : rows) {
				worked.join(axes, {{corners, {}}});
			}
			renderer = std::make_unique<TilledGroundRenderer>();
			camera.setCenter(fields::placeOf(rows.front(), {}));
			ASSERT_TRUE(framesUntilLaid(2));
			frame();

			const std::vector<Drawn> meshes = drawn();
			ASSERT_EQ(meshes.size(), 4U) << "the soil of each, then the furrows of each";
			for (std::size_t mesh = 0; mesh < meshes.size(); ++mesh) {
				EXPECT_EQ(meshes[mesh].instance.worldPosition, glm::vec2(0.0F));
				EXPECT_EQ(meshes[mesh].instance.rotation, 0.0F) << "the camera has the turn";
				for (const Vec2i64& corner : corners) {
					const glm::dvec2 onGround(view().meters(fields::placeOf(rows[mesh % 2], corner)) - view().cameraPosition());
					double			 nearest = std::numeric_limits<double>::infinity();
					for (std::size_t vertex = 0; vertex < meshes[mesh].vertices.size(); ++vertex) {
						nearest = std::min(nearest, glm::length(meshes[mesh].fromCamera(vertex) - onGround));
					}
					EXPECT_LT(nearest, 0.01) << "mesh " << mesh << ", corner " << corner.x << ", " << corner.y;
				}
			}
		}
	}

	// Ground joined to while its mesh builds: what there was draws on, the build goes through, and the next has the rest.
	TEST_F(TilledGroundRendererTest, AJoinMakesItsOwnPatchAgainWhileTheOldMeshDraws) {
		makeRendererThatWaits();
		const RowAxes rows{.frame = construction::test::landingFrame(), .origin = {}, .rowMillidegrees = 0};
		const RowAxes turned{.frame = construction::test::landingFrame(), .origin = {}, .rowMillidegrees = 90'000};
		worked.join(rows, {{rectangle({0, 0}, {4000, 1000}), {}}});
		worked.join(turned, {{rectangle({5000, 5000}, {9000, 6000}), {}}});
		ASSERT_TRUE(framesUntilLaid(2));
		frame();
		EXPECT_NEAR(lengthDrawn(), 4.0, 1e-3);

		held = true;
		for (const std::int64_t west : {4000, 8000}) {
			worked.join(rows, {{rectangle({west, 0}, {west + 4000, 1000}), {}}});
			for (int waited = 0; waited < 5; ++waited) {
				frame();
				EXPECT_EQ(drawn().size(), 4U);
				EXPECT_NEAR(lengthDrawn(), 4.0, 1e-3);
			}
		}
		held = false;
		ASSERT_TRUE(framesUntilLaid(3));
		EXPECT_NEAR(lengthDrawn(), 8.0, 1e-3);
		ASSERT_TRUE(framesUntilLaid(4));
		for (int waited = 0; waited < 5; ++waited) {
			frame();
		}
		EXPECT_NEAR(lengthDrawn(), 12.0, 1e-3);
		EXPECT_EQ(renderer->meshesLaid(), 4U) << "the patch beside it was made once";
	}

	TEST_F(TilledGroundRendererTest, ALargePatchGoesUpOverFramesAndShowsWhole) {
		renderer = std::make_unique<TilledGroundRenderer>([](const TilledGroundKey&) -> std::optional<TilledGroundMesh> {
			cedar::TessellatedMesh chunk;
			chunk.vertices.resize(worldview::kTilledChunkVertices);
			chunk.indices = {0, 1, 2};
			TilledGroundMesh mesh;
			mesh.soil = {chunk};
			mesh.furrows = {chunk, chunk};
			return mesh;
		});
		worked.join(
			{.frame = construction::test::landingFrame(), .origin = {}, .rowMillidegrees = 0}, {{rectangle({0, 0}, {4000, 1000}), {}}}
		);
		const std::size_t before = backend->live().geometries;
		std::size_t		  uploaded = 0;
		const auto		  giveUp = std::chrono::steady_clock::now() + std::chrono::minutes(2);
		while (renderer->meshesLaid() == 0 && std::chrono::steady_clock::now() < giveUp) {
			EXPECT_TRUE(drawn().empty());
			frame();
			const std::size_t now = backend->live().geometries - before;
			EXPECT_LE(now, uploaded + 1) << "more than one chunk in a frame";
			uploaded = now;
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		EXPECT_EQ(uploaded, 3U);
		EXPECT_EQ(drawn().size(), 3U);
	}

	// A large field's stubble takes many frames to go up. Were it first, a strip just tilled would keep its old look for as long.
	TEST_F(TilledGroundRendererTest, ASmallPatchGoesUpBeforeALargeOneThatWasBuiltFirst) {
		constexpr std::size_t kSmall = 3;
		renderer = std::make_unique<TilledGroundRenderer>([this](const TilledGroundKey& key) -> std::optional<TilledGroundMesh> {
			while (key.patch == 1 && builds == 0) {
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
			cedar::TessellatedMesh chunk;
			chunk.vertices.resize(key.patch == 0 ? worldview::kTilledChunkVertices : kSmall);
			chunk.indices = {0, 1, 2};
			TilledGroundMesh mesh;
			mesh.soil.assign(key.patch == 0 ? 20 : 1, chunk);
			++builds;
			return mesh;
		});
		const RowAxes rows{.frame = construction::test::landingFrame(), .origin = {}, .rowMillidegrees = 0};
		const RowAxes turned{.frame = construction::test::landingFrame(), .origin = {}, .rowMillidegrees = 90'000};
		worked.join(rows, {{rectangle({0, 0}, {4000, 1000}), {}}});
		worked.join(turned, {{rectangle({5000, 5000}, {9000, 6000}), {}}});
		frame();
		const auto giveUp = std::chrono::steady_clock::now() + std::chrono::minutes(2);
		while (builds < 2 && std::chrono::steady_clock::now() < giveUp) {
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		ASSERT_TRUE(framesUntilLaid(1));
		frame();
		ASSERT_EQ(drawn().size(), 1U);
		EXPECT_EQ(drawn().front().vertices.size(), kSmall);
	}

	// Without it every straw of a large field is drawn close up, or some in view are left out.
	TEST_F(TilledGroundRendererTest, OnlyStrawsNearTheViewAreDrawn) {
		const assets::TilledGroundStyle&		   style = assets::ConstructionRegistry::Get().rendering().tilledGround;
		const RowAxes							   rows{.frame = construction::test::landingFrame(), .origin = {}, .rowMillidegrees = 0};
		const std::vector<geometry::RegionPolygon> ground{{rectangle({0, 0}, {100'000, 100'000}), {}}};
		worked.join(rows, ground);
		worked.move(rows, ground, {.state = fields::GroundState::Tilled}, {.state = fields::GroundState::Worked});
		camera.setCenter(fields::placeOf(rows, {50'000, 50'000}));
		camera.setZoom(20.0F);
		ASSERT_TRUE(framesUntilLaid(2));
		frame();

		// The view is 12.5 m each way, about the middle of the mesh.
		const auto inView = [](const auto& vertices) {
			return std::ranges::count_if(vertices, [](const cedar::Vec2& vertex) {
				return std::abs(vertex.x) < 6.25F && std::abs(vertex.y) < 6.25F;
			});
		};
		const TilledGroundMesh whole = worldview::buildTilledGroundMesh(
										   ground,
										   worldview::Stubble{
											   .rowMm = std::llround(style.stubbleRowMeters * 1000.0F),
											   .strawsPerSquareMeter = style.stubbleStrawsPerSquareMeter,
										   }
		)
										   .value();
		std::ptrdiff_t expected = 0;
		for (const cedar::TessellatedMesh& chunk : whole.straws) {
			expected += inView(chunk.vertices);
		}
		std::ptrdiff_t shown = 0;
		std::size_t	   chunks = 0;
		for (const Drawn& mesh : drawn()) {
			if (mesh.isStraws()) {
				++chunks;
				std::vector<cedar::Vec2> places;
				std::ranges::transform(mesh.vertices, std::back_inserter(places), &cedar::InstancedMeshVertex::position);
				shown += inView(places);
			}
		}
		EXPECT_GT(shown, 0);
		EXPECT_EQ(shown, expected);
		EXPECT_LT(chunks, whole.straws.size() / 2);
	}

	// The large patch's mesh takes all of a frame's uploads, and its next is ready by every frame after.
	TEST_F(TilledGroundRendererTest, ALargePatchThatAlwaysChangesHoldsBackNoOther) {
		constexpr std::size_t kSmall = 3;
		renderer = std::make_unique<TilledGroundRenderer>([this](const TilledGroundKey& key) -> std::optional<TilledGroundMesh> {
			cedar::TessellatedMesh chunk;
			chunk.vertices.resize(key.patch == 0 ? worldview::kTilledChunkVertices : kSmall);
			chunk.indices = {0, 1, 2};
			TilledGroundMesh mesh;
			mesh.soil = {chunk};
			if (key.patch == 0) {
				++builds;
			}
			return mesh;
		});
		const RowAxes rows{.frame = construction::test::landingFrame(), .origin = {}, .rowMillidegrees = 0};
		const RowAxes turned{.frame = construction::test::landingFrame(), .origin = {}, .rowMillidegrees = 90'000};
		worked.join(rows, {{rectangle({0, 0}, {4000, 1000}), {}}});
		worked.join(turned, {{rectangle({5000, 5000}, {9000, 6000}), {}}});

		const auto giveUp = std::chrono::steady_clock::now() + std::chrono::minutes(2);
		const auto hasTime = [giveUp] {
			return std::chrono::steady_clock::now() < giveUp;
		};
		bool smallShows = false;
		while (!smallShows && hasTime()) {
			worked.join(rows, {{rectangle({0, 0}, {4000, 1000}), {}}});
			frame();
			smallShows = std::ranges::any_of(drawn(), [](const Drawn& mesh) { return mesh.vertices.size() == kSmall; });
			// Until the small one shows, every mesh laid is the large one's.
			while (!smallShows && builds <= renderer->meshesLaid() && hasTime()) {
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(1)); // the builder hands it over
		}
		EXPECT_TRUE(smallShows);
	}

	TEST_F(TilledGroundRendererTest, AfterABuildThatFailsTheOldMeshAndTheStretchDrawUntilTheNextChange) {
		renderer = std::make_unique<TilledGroundRenderer>([this](const TilledGroundKey& key) -> std::optional<TilledGroundMesh> {
			if (++builds == 2) {
				return std::nullopt;
			}
			return worldview::buildTilledGroundMesh(*key.ground, key.stubble);
		});
		const RowAxes rows{.frame = construction::test::landingFrame(), .origin = {}, .rowMillidegrees = 0};
		worked.join(rows, {{rectangle({0, 0}, {4000, 1000}), {}}});
		ASSERT_TRUE(framesUntilLaid(1));

		const fields::Stretch stretch = stretchAlong(4000, 8000);
		worked.begin(stretch);
		ASSERT_TRUE(worked.moveOn(1, stretch.strip, 3000.0));
		frame();
		finish(stretch.strip);
		const auto giveUp = std::chrono::steady_clock::now() + std::chrono::minutes(2);
		while (builds < 2 && std::chrono::steady_clock::now() < giveUp) {
			frame();
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		for (int waited = 0; waited < 5; ++waited) {
			frame();
			expectLengths({4.0, 3.0});
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		EXPECT_EQ(builds.load(), 2U) << "tried again with nothing changed";

		worked.join(rows, {{rectangle({7000, 0}, {12'000, 1000}), {}}});
		ASSERT_TRUE(framesUntilLaid(2));
		expectLengths({12.0});
	}

	TEST_F(TilledGroundRendererTest, AStretchShowsAsFarAsWorkHasCome) {
		for (const bool isBackward : {false, true}) {
			SCOPED_TRACE(isBackward);
			worked = {};
			renderer = std::make_unique<TilledGroundRenderer>();
			const fields::Stretch stretch = isBackward ? stretchAlong(10'000, 0) : stretchAlong(0, 10'000);
			worked.begin(stretch);
			frame();
			EXPECT_TRUE(drawn().empty());
			for (const double meters : {3.0, 4.5, 10.0}) {
				ASSERT_TRUE(worked.moveOn(1, stretch.strip, meters * 1000.0 - worked.stretches().front().workedMm));
				frame();
				expectLengths({meters});
				// The end work began at stays where it is: 5 m from the middle of the strip.
				const std::vector<Drawn> meshes = drawn();
				ASSERT_FALSE(meshes.empty());
				const auto [west, east] = std::ranges::minmax(meshes.back().vertices, {}, [](const cedar::InstancedMeshVertex& vertex) {
					return vertex.position.x;
				});
				EXPECT_NEAR(isBackward ? east.position.x : west.position.x, isBackward ? 5.0F : -5.0F, 1e-3F);
			}
		}
	}

	// Two meshes that only meet can leave a line of grass a pixel wide between them.
	TEST_F(TilledGroundRendererTest, SoilGoesUnderTheSoilItMeetsAndNotPastTheWork) {
		for (const bool isBackward : {false, true}) {
			SCOPED_TRACE(isBackward);
			const fields::Stretch stretch = isBackward ? stretchAlong(5000, 0) : stretchAlong(5000, 10'000);
			worked = {};
			worked.join(stretch.rows, {{isBackward ? rectangle({5000, 0}, {10'000, 1000}) : rectangle({0, 0}, {5000, 1000}), {}}});
			renderer = std::make_unique<TilledGroundRenderer>();
			ASSERT_TRUE(framesUntilLaid(1));
			worked.begin(stretch);
			ASSERT_TRUE(worked.moveOn(1, stretch.strip, 2000.0));
			frame();

			const std::vector<Drawn> meshes = drawn();
			ASSERT_EQ(meshes.size(), 4U);
			EXPECT_TRUE(meshes[0].isSoil() && meshes[2].isSoil()) << "the patch, then the stretch over it";
			// From the middle of the stretch's ground, with work going east.
			const double way = isBackward ? -1.0 : 1.0;
			double		 begun = 0.0;
			double		 reached = -10.0;
			double		 side = 0.0;
			for (const cedar::InstancedMeshVertex& vertex : meshes[2].vertices) {
				begun = std::min(begun, way * static_cast<double>(vertex.position.x));
				reached = std::max(reached, way * static_cast<double>(vertex.position.x));
				side = std::max(side, std::abs(static_cast<double>(vertex.position.y)));
			}
			EXPECT_NEAR(begun, -2.5 - kHemMeters, 1e-4);
			EXPECT_NEAR(side, 0.5 + kHemMeters, 1e-4);
			EXPECT_NEAR(reached, -0.5, 1e-4);
		}
	}

	// Somebody goes on along the strip, and is joined too, while the mesh of what was joined first still builds.
	TEST_F(TilledGroundRendererTest, AJoinedStretchDrawsUntilItsPatchHasItAndThenOnce) {
		makeRendererThatWaits();
		const fields::Stretch first = stretchAlong(0, 10'000);
		const fields::Stretch second = stretchAlong(5000, 10'000);
		worked.begin(first);
		ASSERT_TRUE(worked.moveOn(1, first.strip, 5000.0));
		frame();
		expectLengths({5.0});

		held = true;
		worked.end(first.strip);
		expectLengthsWhileHeld({5.0});
		finish(first.strip);
		worked.begin(second);
		ASSERT_TRUE(worked.moveOn(1, second.strip, 2000.0));
		expectLengthsWhileHeld({5.0, 2.0});
		finish(second.strip);
		expectLengthsWhileHeld({5.0, 2.0});
		held = false;
		ASSERT_TRUE(framesUntilLaid(1));
		expectLengths({5.0, 2.0}); // the first from its patch now, which has yet to get the second
		ASSERT_TRUE(framesUntilLaid(2));
		expectLengths({7.0});
	}

	// The patch that lost ground and the one that gained it are made apart, and either may be first. Without what is kept, the
	// grass or the bare terrain flashes where a crop was sown or cut.
	TEST_F(TilledGroundRendererTest, GroundThatChangesUseHasSoilInEveryFrame) {
		constexpr fields::GroundUse kTilled{.state = fields::GroundState::Tilled};
		constexpr fields::GroundUse kSown{.state = fields::GroundState::Sown, .planting = 1};
		constexpr fields::GroundUse kWorked{.state = fields::GroundState::Worked};
		const RowAxes				rows{.frame = construction::test::landingFrame(), .origin = {}, .rowMillidegrees = 0};
		for (const std::size_t late : {0U, 1U, 2U}) {
			SCOPED_TRACE(late);
			renderer = std::make_unique<TilledGroundRenderer>([this, late](const TilledGroundKey& key) -> std::optional<TilledGroundMesh> {
				while (held && key.patch == late) {
					std::this_thread::sleep_for(std::chrono::milliseconds(1));
				}
				return worldview::buildTilledGroundMesh(*key.ground, key.stubble);
			});
			worked = {};
			worked.join(rows, {{rectangle({0, 0}, {8000, 1000}), {}}});
			ASSERT_TRUE(framesUntilLaid(1));

			held = true;
			const auto expectSoil = [&](int frames) {
				for (int waited = 0; waited < frames; ++waited) {
					frame();
					ASSERT_TRUE(isSoilAt(2.0) && isSoilAt(6.0)) << "frame " << waited;
					std::this_thread::sleep_for(std::chrono::milliseconds(1));
				}
			};
			worked.move(rows, {{rectangle({4000, 0}, {8000, 1000}), {}}}, kTilled, kSown);
			expectSoil(20);
			worked.move(rows, {{rectangle({4000, 0}, {8000, 1000}), {}}}, kSown, kWorked);
			expectSoil(20);
			held = false;
			const auto giveUp = std::chrono::steady_clock::now() + std::chrono::minutes(2);
			while (renderer->meshesLaid() < 5 && std::chrono::steady_clock::now() < giveUp) {
				expectSoil(1);
			}
			expectLengths({4.0, 4.0}); // the Tilled and the Worked, with nothing kept
		}
	}

	// Ground that was harvested is worked again. Its stubble is drawn from a patch of its own, which gives the ground up when
	// that patch is made again, before or after the Tilled one has it. Without the order of the two, stubble lies over the soil
	// being tilled, or comes back for some frames once the stretch is joined.
	TEST_F(TilledGroundRendererTest, WorkedGroundStaysTilledFromTheMomentItIs) {
		const assets::TilledGroundStyle& style = assets::ConstructionRegistry::Get().rendering().tilledGround;
		const std::vector<float>		 tilled{kStrength};
		const std::vector<float>		 stubble{style.sownFurrowStrength, style.stubbleStrength};
		camera.setZoom(4.0F);
		for (const std::size_t late : {0U, 1U}) {
			SCOPED_TRACE(late);
			renderer = std::make_unique<TilledGroundRenderer>([this, late](const TilledGroundKey& key) -> std::optional<TilledGroundMesh> {
				while (held && key.patch == late) {
					std::this_thread::sleep_for(std::chrono::milliseconds(1));
				}
				return worldview::buildTilledGroundMesh(*key.ground, key.stubble);
			});
			const fields::Stretch stretch = stretchAlong(4000, 8000);
			worked = {};
			worked.join(stretch.rows, {{rectangle({0, 0}, {8000, 1000}), {}}});
			worked.move(
				stretch.rows,
				{{rectangle({0, 0}, {8000, 1000}), {}}},
				{.state = fields::GroundState::Tilled},
				{.state = fields::GroundState::Worked}
			);
			ASSERT_TRUE(framesUntilLaid(2));
			worked.begin(stretch);
			ASSERT_TRUE(worked.moveOn(1, stretch.strip, 3000.0));
			frame();
			EXPECT_EQ(strengthsAt(6.0), tilled);
			EXPECT_EQ(strengthsAt(7.1), stubble);

			ASSERT_TRUE(worked.moveOn(1, stretch.strip, 1000.0));
			held = true;
			finish(stretch.strip);
			const auto expectTilled = [&] {
				frame();
				ASSERT_EQ(strengthsAt(6.0), tilled);
				ASSERT_EQ(strengthsAt(2.0), stubble);
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			};
			for (int waited = 0; waited < 20; ++waited) {
				expectTilled();
			}
			held = false;
			const auto giveUp = std::chrono::steady_clock::now() + std::chrono::minutes(2);
			while (renderer->meshesLaid() < 4 && std::chrono::steady_clock::now() < giveUp) {
				expectTilled();
			}
			expectLengths({4.0, 4.0}); // the two patches, and no stretch
		}
	}

	// Without it there is bare soil behind a reaper until the strip is done, or for some frames after it.
	TEST_F(TilledGroundRendererTest, ReapedGroundHasItsStubbleFromTheMomentItIsPassed) {
		constexpr fields::GroundUse		 kSown{.state = fields::GroundState::Sown, .planting = 1};
		const assets::TilledGroundStyle& style = assets::ConstructionRegistry::Get().rendering().tilledGround;
		const std::vector<float>		 sown{style.sownFurrowStrength};
		const std::vector<float>		 stubble{style.sownFurrowStrength, style.stubbleStrength};
		camera.setZoom(4.0F);
		for (const std::size_t late : {1U, 2U}) { // the patch that loses the ground, and the one that gets it
			SCOPED_TRACE(late);
			renderer = std::make_unique<TilledGroundRenderer>([this, late](const TilledGroundKey& key) -> std::optional<TilledGroundMesh> {
				while (held && key.patch == late) {
					std::this_thread::sleep_for(std::chrono::milliseconds(1));
				}
				return worldview::buildTilledGroundMesh(*key.ground, key.stubble);
			});
			fields::Stretch stretch = stretchAlong(0, 4000);
			stretch.strip.work = fields::StripWork::Reap;
			stretch.strip.patch = 1;
			worked = {};
			worked.join(stretch.rows, {{rectangle({0, 0}, {8000, 1000}), {}}});
			worked.move(stretch.rows, {{rectangle({0, 0}, {8000, 1000}), {}}}, {.state = fields::GroundState::Tilled}, kSown);
			ASSERT_TRUE(framesUntilLaid(2));
			worked.begin(stretch);
			ASSERT_TRUE(worked.moveOn(1, stretch.strip, 3000.0));
			frame();
			EXPECT_EQ(strengthsAt(2.0), stubble);
			EXPECT_EQ(strengthsAt(3.5), sown);

			ASSERT_TRUE(worked.moveOn(1, stretch.strip, 1000.0));
			held = true;
			worked.end(stretch.strip);
			const auto cut = [this, &kSown](const fields::Stretch& done, const std::vector<geometry::RegionPolygon>& ground) {
				worked.move(done.rows, ground, kSown, {.state = fields::GroundState::Worked});
			};
			ASSERT_EQ(worked.joinEnded(cut), stretch.strip);
			const auto expectStubble = [&] {
				frame();
				ASSERT_EQ(strengthsAt(2.0), stubble);
				ASSERT_EQ(strengthsAt(6.0), sown);
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			};
			for (int waited = 0; waited < 20; ++waited) {
				expectStubble();
			}
			held = false;
			const auto giveUp = std::chrono::steady_clock::now() + std::chrono::minutes(2);
			while (renderer->meshesLaid() < 4 && std::chrono::steady_clock::now() < giveUp) {
				expectStubble();
			}
			EXPECT_EQ(lengthsDrawn(true).size(), 2U) << "the two patches, and no stretch";
		}
	}

	// The stretch lies over every patch, so one that waited for a build that failed would hide what is sown there next.
	TEST_F(TilledGroundRendererTest, AStretchGoesWhenAnotherPatchFailsToBuild) {
		renderer = std::make_unique<TilledGroundRenderer>([this](const TilledGroundKey& key) -> std::optional<TilledGroundMesh> {
			if (key.patch == 1 && ++builds == 2) {
				return std::nullopt;
			}
			return worldview::buildTilledGroundMesh(*key.ground, key.stubble);
		});
		const fields::Stretch					   stretch = stretchAlong(4000, 8000);
		const std::vector<geometry::RegionPolygon> ground{{rectangle({0, 0}, {8000, 1000}), {}}};
		worked.join(stretch.rows, ground);
		worked.move(stretch.rows, ground, {.state = fields::GroundState::Tilled}, {.state = fields::GroundState::Worked});
		ASSERT_TRUE(framesUntilLaid(2));
		worked.begin(stretch);
		ASSERT_TRUE(worked.moveOn(1, stretch.strip, 4000.0));
		frame();
		expectLengths({8.0, 4.0});
		finish(stretch.strip);
		ASSERT_TRUE(framesUntilLaid(3));
		const auto giveUp = std::chrono::steady_clock::now() + std::chrono::minutes(2);
		while (lengthsDrawn(true).size() > 2 && std::chrono::steady_clock::now() < giveUp) {
			frame();
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		expectLengths({4.0, 8.0}); // the Tilled patch, and the Worked as it was
	}

	// A sown field is told from a tilled one and a cut one, and one far off takes the colour of what stands on it.
	TEST_F(TilledGroundRendererTest, EachUseIsTintedAsItsStyleHasIt) {
		const assets::TilledGroundStyle&		   style = assets::ConstructionRegistry::Get().rendering().tilledGround;
		const RowAxes							   rows{.frame = construction::test::landingFrame(), .origin = {}, .rowMillidegrees = 0};
		const std::vector<geometry::RegionPolygon> ground{{rectangle({0, 0}, {4000, 1000}), {}}};
		const fields::GroundUse					   sown{.state = fields::GroundState::Sown, .planting = 1};
		camera.setZoom(4.0F);
		worked.join(rows, ground);
		worked.move(rows, ground, {.state = fields::GroundState::Tilled}, sown);
		ASSERT_TRUE(framesUntilLaid(2));
		backend->clearRecord();
		renderer->draw(worked, view(), std::vector<cedar::Color>{{}, {1.0F, style.soilColor.g, 0.0F, 0.5F}});
		std::vector<Drawn> meshes = drawn();
		ASSERT_EQ(meshes.size(), 2U);
		EXPECT_FLOAT_EQ(meshes[0].instance.colorTint.r, (1.0F + style.soilColor.r) / 2.0F);
		EXPECT_FLOAT_EQ(meshes[0].instance.colorTint.g, style.soilColor.g);
		EXPECT_FLOAT_EQ(meshes[1].instance.colorTint.a, style.sownFurrowStrength);

		worked.move(rows, ground, sown, {.state = fields::GroundState::Worked});
		ASSERT_TRUE(framesUntilLaid(4));
		frame();
		meshes = drawn();
		ASSERT_EQ(meshes.size(), 3U);
		EXPECT_FLOAT_EQ(meshes[0].instance.colorTint.r, style.soilColor.r);
		EXPECT_FLOAT_EQ(meshes[1].instance.colorTint.r, style.soilColor.r);
		EXPECT_FLOAT_EQ(meshes[1].instance.colorTint.a, style.sownFurrowStrength);
		EXPECT_TRUE(meshes[2].isStraws());
		EXPECT_FLOAT_EQ(meshes[2].instance.colorTint.a, style.stubbleStrength);
		camera.setZoom(1.0F);
		frame();
		meshes = drawn();
		ASSERT_EQ(meshes.size(), 1U) << "the soil alone";
		EXPECT_FLOAT_EQ(meshes[0].instance.colorTint.r, style.soilColor.r);
	}

	TEST_F(TilledGroundRendererTest, AStretchIsCutAgainOnceItsEndHasMovedOnTheScreen) {
		makeRendererThatWaits();
		held = true;
		camera.setZoom(2.0F); // 16 pixels to a metre
		const fields::Stretch stretch = stretchAlong(0, 10'000);
		worked.begin(stretch);
		ASSERT_TRUE(worked.moveOn(1, stretch.strip, 3000.0));
		frame();
		expectLengths({3.0});
		const std::size_t meshes = backend->live().geometries;

		ASSERT_TRUE(worked.moveOn(1, stretch.strip, 25.0));
		frame();
		expectLengths({3.0}); // it moved by 0.4 pixels
		camera.setZoom(4.0F);
		frame();
		expectLengths({3.025});
		EXPECT_EQ(backend->live().geometries, meshes);

		ASSERT_TRUE(worked.moveOn(1, stretch.strip, 10.0));
		frame();
		expectLengths({3.025});
		finish(stretch.strip);
		frame();
		expectLengths({3.035}); // exact once joined
		EXPECT_EQ(backend->live().geometries, meshes);

		held = false;
		ASSERT_TRUE(framesUntilLaid(1));
		expectLengths({3.035});
		EXPECT_EQ(backend->live().geometries, meshes) << "the patch's two, and none of the stretch's";
	}

	TEST_F(TilledGroundRendererTest, AStretchTooShortToJoinGoes) {
		const fields::Stretch stretch = stretchAlong(0, 10'000);
		worked.begin(stretch);
		ASSERT_TRUE(worked.moveOn(1, stretch.strip, 10.0));
		frame();
		EXPECT_EQ(drawn().size(), 2U);
		finish(stretch.strip);
		frame();
		EXPECT_TRUE(drawn().empty());
	}

	TEST_F(TilledGroundRendererTest, FurrowsFadeOutAsTheyCloseUp) {
		EXPECT_EQ(worldview::furrowShare(8.0F), 0.0F);
		EXPECT_EQ(worldview::furrowShare(16.0F), 0.5F);
		EXPECT_EQ(worldview::furrowShare(24.0F), 1.0F);
		EXPECT_EQ(worldview::furrowShare(160.0F), 1.0F);

		worked.join(
			{.frame = construction::test::landingFrame(), .origin = {}, .rowMillidegrees = 0}, {{rectangle({0, 0}, {4000, 1000}), {}}}
		);
		ASSERT_TRUE(framesUntilLaid(1));
		camera.setZoom(2.0F);
		frame();
		std::vector<Drawn> meshes = drawn();
		ASSERT_EQ(meshes.size(), 2U);
		EXPECT_EQ(meshes[0].instance.colorTint.a, 1.0F);
		EXPECT_FLOAT_EQ(meshes[1].instance.colorTint.a, 0.5F * kStrength);
		camera.setZoom(1.0F);
		frame();
		EXPECT_EQ(drawn().size(), 1U) << "the soil alone";
	}

} // namespace
