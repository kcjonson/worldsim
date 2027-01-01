#include "world/rendering/TilledGroundRenderer.h"

#include <assets/ConstructionRegistry.h>
#include <cedar/graphics/Color.h>
#include <cedar/primitives/Primitives.h>
#include <fields/FieldStore.h>
#include <fields/RowAxes.h>
#include <utils/WorldHash.h>

#include <algorithm>
#include <numbers>
#include <utility>

namespace worldview {

	namespace {

		// Between two furrows on the screen.
		constexpr float kNoFurrowsPx = 2.0F;
		constexpr float kWholeFurrowsPx = 6.0F;

		constexpr float kFurrowSpacingMeters = static_cast<float>(kFurrowSpacingMm) / static_cast<float>(geometry::kMillimetersPerMeter);

		std::optional<TilledGroundMesh> buildPatch(const TilledGroundKey& key) {
			return buildTilledGroundMesh(*key.ground);
		}

	} // namespace

	float furrowShare(float pixelsPerMeter) {
		return std::clamp((kFurrowSpacingMeters * pixelsPerMeter - kNoFurrowsPx) / (kWholeFurrowsPx - kNoFurrowsPx), 0.0F, 1.0F);
	}

	std::size_t TilledGroundKey::Hash::operator()(const TilledGroundKey& key) const noexcept {
		return static_cast<std::size_t>(foundation::hashCombine(key.patch, key.revision));
	}

	TilledGroundRenderer::TilledGroundRenderer()
		: TilledGroundRenderer(buildPatch) {}

	TilledGroundRenderer::TilledGroundRenderer(Builder::BuildFn build)
		: build(std::move(build)) {}

	void TilledGroundRenderer::draw(const fields::WorkedGround& worked, const assets::RenderFrame& frame) {
		const std::vector<fields::GroundPatch>& grounds = worked.patches();
		if (grounds.empty()) {
			return;
		}
		if (!builder) {
			builder.emplace(build);
		}
		patches.resize(grounds.size());
		collectFinished();
		uploadBuilt();
		for (std::size_t index = 0; index < patches.size(); ++index) {
			Patch&					   patch = patches[index];
			const fields::GroundPatch& ground = grounds[index];
			// One build at a time, and the next only once its mesh is laid: ground joined to every moment would never show
			// if each join threw away the build before it.
			if (!patch.building && !patch.built && patch.revision != ground.revision) {
				patch.building = TilledGroundKey{
					.patch = index,
					.revision = ground.revision,
					.ground = std::make_shared<const std::vector<geometry::RegionPolygon>>(ground.ground),
				};
			}
			if (patch.building) {
				builder->want(*patch.building);
			}
			drawPatch(patch, ground.rows, frame);
		}
		builder->endFrame();
	}

	void TilledGroundRenderer::collectFinished() {
		for (Builder::Finished& done : builder->takeFinished()) {
			Patch& patch = patches[done.key.patch];
			patch.building.reset();
			patch.revision = done.key.revision;
			// After a build that failed, which is logged there, the mesh before it draws until the patch changes again.
			patch.built = std::move(done.result);
			if (patch.built) {
				patch.rising.origin = patch.built->origin;
				patch.rising.reachMeters = patch.built->reachMeters;
				uploadQueue.push_back(done.key.patch);
			}
		}
	}

	void TilledGroundRenderer::uploadBuilt() {
		std::size_t spent = 0;
		const auto	upload = [&](const std::vector<cedar::TessellatedMesh>& chunks, std::vector<cedar::InstancedMeshHandle>& handles) {
			 while (handles.size() < chunks.size()) {
				 const cedar::TessellatedMesh& chunk = chunks[handles.size()];
				 const std::size_t			   vertices = chunk.vertices.size();
				 if (spent > 0 && spent + vertices > kTilledChunkVertices) {
					 return false;
				 }
				 spent += vertices;
				 handles.push_back(cedar::Primitives::uploadInstancedMesh(chunk, 1));
			 }
			 return true;
		};
		while (!uploadQueue.empty()) {
			Patch& patch = patches[uploadQueue.front()];
			if (!upload(patch.built->soil, patch.rising.soil) || !upload(patch.built->furrows, patch.rising.furrows)) {
				return;
			}
			uploadQueue.pop_front();
			patch.drawn = std::exchange(patch.rising, {});
			patch.built.reset();
			++laid;
		}
	}

	void TilledGroundRenderer::drawPatch(const Patch& patch, const fields::RowAxes& rows, const assets::RenderFrame& frame) const {
		if (patch.drawn.soil.empty()) {
			return;
		}
		const world::Footing		footing = frame.ground().footing(rows.frame);
		const glm::vec2				origin = frame.meters(footing, fields::placeOf(rows, patch.drawn.origin));
		const assets::VisibleBounds view = frame.visible(patch.drawn.reachMeters);
		// A place on the planet's far side is infinitely far off, and in no view.
		const bool inView = origin.x >= view.minX && origin.x <= view.maxX && origin.y >= view.minY && origin.y <= view.maxY;
		if (!inView) {
			return;
		}

		// The camera has the turn, not the instance: the shader's sine and cosine would be pixels off at a large patch's end.
		const double turn =
			footing.turn + static_cast<double>(rows.rowMillidegrees) / fields::kMillidegreesPerDegree * std::numbers::pi / 180.0;
		const glm::dvec2 inPatch = world::ViewTurn(turn).toGround(glm::dvec2(frame.cameraPosition()) - glm::dvec2(origin));
		const cedar::Primitives::WorldCamera camera{
			.position = {static_cast<float>(inPatch.x), static_cast<float>(inPatch.y)},
			.zoom = frame.zoom(),
			.pixelsPerMeter = frame.pixelsPerMeter(),
			.turn = static_cast<float>(turn),
		};
		const assets::TilledGroundStyle& style = assets::ConstructionRegistry::Get().rendering().tilledGround;

		const auto drawAll = [&](const std::vector<cedar::InstancedMeshHandle>& handles, float alpha) {
			const cedar::InstanceData instance(
				{0.0F, 0.0F}, 0.0F, 1.0F, cedar::Color{style.soilColor.r, style.soilColor.g, style.soilColor.b, alpha}
			);
			for (const cedar::InstancedMeshHandle& handle : handles) {
				cedar::Primitives::drawInstanced(handle, &instance, 1, camera);
			}
		};
		drawAll(patch.drawn.soil, 1.0F);
		const float strength = style.furrowStrength * furrowShare(frame.scale());
		if (strength > 0.0F) {
			drawAll(patch.drawn.furrows, strength);
		}
	}

} // namespace worldview
