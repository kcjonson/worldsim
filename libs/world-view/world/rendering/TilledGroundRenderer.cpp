#include "world/rendering/TilledGroundRenderer.h"

#include <assets/ConstructionRegistry.h>
#include <cedar/graphics/Color.h>
#include <cedar/primitives/Primitives.h>
#include <fields/FieldStore.h>
#include <fields/RowAxes.h>
#include <utils/WorldHash.h>

#include <algorithm>
#include <cmath>
#include <iterator>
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

		void uploadAll(const std::vector<cedar::TessellatedMesh>& chunks, std::vector<cedar::InstancedMeshHandle>& handles) {
			handles.clear();
			for (const cedar::TessellatedMesh& chunk : chunks) {
				handles.push_back(cedar::Primitives::uploadInstancedMesh(chunk, 1));
			}
		}

		void drawAll(const std::vector<cedar::InstancedMeshHandle>& handles, float alpha, const cedar::Primitives::WorldCamera& camera) {
			const assets::TilledGroundStyle& style = assets::ConstructionRegistry::Get().rendering().tilledGround;
			const cedar::Color				 tint{style.soilColor.r, style.soilColor.g, style.soilColor.b, alpha};
			const cedar::InstanceData		 instance({0.0F, 0.0F}, 0.0F, 1.0F, tint);
			for (const cedar::InstancedMeshHandle& handle : handles) {
				cedar::Primitives::drawInstanced(handle, &instance, 1, camera);
			}
		}

		bool isSameStretch(const fields::Stretch& one, const fields::Stretch& other) {
			return one.strip == other.strip && one.from == other.from && one.to == other.to && one.rows == other.rows &&
				   one.ground == other.ground;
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
		patches.resize(grounds.size());
		if (!builder && !grounds.empty()) {
			builder.emplace(build);
		}
		if (builder) {
			collectFinished();
			uploadBuilt();
		}
		struct InView {
			const Uploaded*				   mesh;
			cedar::Primitives::WorldCamera camera;
		};
		std::vector<InView> inView;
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
			if (const auto camera = cameraOver(patch.drawn, ground.rows, frame)) {
				inView.push_back({&patch.drawn, *camera});
			}
		}
		if (builder) {
			builder->endFrame();
		}
		followStretches(worked);
		for (ShownStretch& shown : stretches) {
			if (const auto camera = cameraOver(shown.drawn, shown.stretch.rows, frame)) {
				cutToReached(shown, frame.scale());
				inView.push_back({&shown.drawn, *camera});
			}
		}

		// All of the soil first, so that no hem lies over furrows.
		for (const InView& ground : inView) {
			drawAll(ground.mesh->soil, 1.0F, ground.camera);
		}
		const float strength = assets::ConstructionRegistry::Get().rendering().tilledGround.furrowStrength * furrowShare(frame.scale());
		if (strength > 0.0F) {
			for (const InView& ground : inView) {
				drawAll(ground.mesh->furrows, strength, ground.camera);
			}
		}
	}

	void TilledGroundRenderer::followStretches(const fields::WorkedGround& worked) {
		for (auto shown = stretches.begin(); shown != stretches.end();) {
			shown = follow(*shown, worked) ? std::next(shown) : stretches.erase(shown);
		}
		for (const fields::Stretch& stretch : worked.stretches()) {
			const bool isShown = std::ranges::any_of(stretches, [&stretch](const ShownStretch& shown) {
				return !shown.joined && shown.stretch.strip == stretch.strip;
			});
			if (!isShown) {
				ShownStretch& added = stretches.emplace_back();
				added.stretch = stretch;
				added.whole = buildTilledGroundMesh({&stretch.ground, 1}).value_or(TilledGroundMesh{});
				added.drawn.origin = added.whole.origin;
				added.drawn.reachMeters = added.whole.reachMeters;
			}
		}
	}

	bool TilledGroundRenderer::follow(ShownStretch& shown, const fields::WorkedGround& worked) const {
		if (!shown.joined) {
			const fields::Stretch* const now = worked.stretchOn(shown.stretch.strip);
			if (now != nullptr && isSameStretch(*now, shown.stretch)) {
				shown.stretch.workedMm = now->workedMm;
				return true;
			}
			const auto patch = std::ranges::find_if(worked.patches(), [&shown](const fields::GroundPatch& each) {
				return each.rows == shown.stretch.rows && each.use.state == fields::GroundState::Tilled;
			});
			if (patch == worked.patches().end()) {
				return false; // too little was worked to be joined
			}
			shown.joined = Joined{
				.patch = static_cast<std::size_t>(std::distance(worked.patches().begin(), patch)),
				.revision = patch->revision,
			};
		}
		return patches[shown.joined->patch].drawnRevision < shown.joined->revision;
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
			patch.drawnRevision = patch.revision; // no other is built while one waits here
			patch.built.reset();
			++laid;
		}
	}

	void TilledGroundRenderer::cutToReached(ShownStretch& shown, float pixelsPerMeter) {
		constexpr double   kLeastMovePx = 0.5;
		const std::int64_t reached = shown.stretch.reached();
		const double	   pixelsPerMm = static_cast<double>(pixelsPerMeter) / static_cast<double>(geometry::kMillimetersPerMeter);
		// Once joined it is cut where it ends, since somebody may go on from there.
		const bool isMoved = !shown.cutAt || static_cast<double>(std::abs(reached - *shown.cutAt)) * pixelsPerMm >= kLeastMovePx ||
							 (shown.joined && reached != *shown.cutAt);
		if (isMoved) {
			// Past the end work began at is the hem, and past the place it has come to is nothing.
			std::int64_t begun = shown.stretch.from;
			if (reached != begun) {
				begun += reached > begun ? -kSoilHemMm : kSoilHemMm;
			}
			const auto [low, high] = std::minmax(begun, reached);
			const TilledGroundMesh part = partBetween(shown.whole, low, high);
			uploadAll(part.soil, shown.drawn.soil);
			uploadAll(part.furrows, shown.drawn.furrows);
			shown.cutAt = reached;
		}
	}

	std::optional<cedar::Primitives::WorldCamera>
	TilledGroundRenderer::cameraOver(const Uploaded& mesh, const fields::RowAxes& rows, const assets::RenderFrame& frame) {
		const world::Footing		footing = frame.ground().footing(rows.frame);
		const glm::vec2				origin = frame.meters(footing, fields::placeOf(rows, mesh.origin));
		const assets::VisibleBounds view = frame.visible(mesh.reachMeters);
		// A place on the planet's far side is infinitely far off, and in no view.
		const bool inView = origin.x >= view.minX && origin.x <= view.maxX && origin.y >= view.minY && origin.y <= view.maxY;
		if (!inView) {
			return std::nullopt;
		}

		// The camera has the turn, not the instance: the shader's sine and cosine would be pixels off at a large patch's end.
		const double turn =
			footing.turn + static_cast<double>(rows.rowMillidegrees) / fields::kMillidegreesPerDegree * std::numbers::pi / 180.0;
		const glm::dvec2 inMesh = world::ViewTurn(turn).toGround(glm::dvec2(frame.cameraPosition()) - glm::dvec2(origin));
		return cedar::Primitives::WorldCamera{
			.position = {static_cast<float>(inMesh.x), static_cast<float>(inMesh.y)},
			.zoom = frame.zoom(),
			.pixelsPerMeter = frame.pixelsPerMeter(),
			.turn = static_cast<float>(turn),
		};
	}

} // namespace worldview
