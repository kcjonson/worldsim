#include "VersionReads.h"

#include "KindSearch.h"
#include "Memory.h"

#include <nav/NavInputBuilder.h>

#include <algorithm>
#include <cstddef>
#include <optional>
#include <utility>

namespace prototype {

	using geometry::globe::KindMesh;
	using geometry::globe::NavOutline;
	using geometry::globe::Place;
	using geometry::nav::BeliefFilter;

	namespace {

		bool isInFord(const KindMesh& mesh, std::int32_t triangle) {
			return std::ranges::count_if(
					   mesh.cover(triangle),
					   [&](geometry::nav::RingId ring) { return ring >= 0 && mesh.outline(ring).provenanceId == nav::kProvenanceFord; }
				   ) % 2 ==
				   1;
		}

	} // namespace

	NavOutline borderOf(const CountryChunk& chunk) {
		return {.ring = chunk.border, .blocked = false, .provenanceId = geometry::globe::kSparseGround};
	}

	BeliefFilter beliefOf(const AskQueue& asks, Traveller who) {
		return who == Traveller::Colonist ? BeliefFilter{}
										  : BeliefFilter{.knownSegments = &asks.walls(), .knownOpenings = &asks.openings()};
	}

	MeshFacts factsOf(const KindMesh& mesh) {
		MeshFacts facts;
		for (std::int32_t triangle = 0; triangle < static_cast<std::int32_t>(mesh.triangles().size()); ++triangle) {
			if (!mesh.triangleLive(triangle)) {
				continue;
			}
			const auto&				 at = mesh.triangles()[static_cast<std::size_t>(triangle)];
			std::optional<SideFacts> here;
			for (std::size_t edge = 0; edge < 3; ++edge) {
				if (mesh.edgeSources(triangle, static_cast<int>(edge)).empty()) {
					continue;
				}
				if (!here) {
					here = SideFacts{
						.kind = mesh.isDetailed(triangle) ? GroundKind::Detailed : GroundKind::Sparse,
						.blocker = at.faceBlocker,
						.opening = at.faceOpening,
						.isFord = isInFord(mesh, triangle)
					};
				}
				facts.push_back({mesh.vertices()[at.v[edge]], mesh.vertices()[at.v[(edge + 1) % 3]], *here});
			}
		}
		std::ranges::sort(facts);
		return facts;
	}

	MeshFacts factsMadeFresh(const CountryMap& map, const AskQueue& asks, const ChunkBorders& borders) {
		geometry::globe::PatchEdits edits;
		asks.appendAllIn(edits);
		for (const auto& [chunk, ring] : borders) {
			edits.adds.push_back(borderOf(map.country().chunks[static_cast<std::size_t>(chunk)]));
		}
		KindMesh fresh(map.country().planet, {.componentOpenTags = {}, .hasSparseGround = true});
		fresh.applyPatch(edits);
		return factsOf(fresh);
	}

	// By a copy that shares nothing, as for variant one.
	MeshSize sizeOf(const KindMesh& mesh, std::int64_t outlines) {
		const CountAllocations counted;
		const KindMesh		   copy(mesh);
		return {.triangles = mesh.liveTriangleCount(), .vertices = mesh.vertexSlots(), .outlines = outlines, .bytes = counted.bytes()};
	}

	std::optional<FoundWay> searchOn(const KindMesh& mesh, const RouteRequest& route, SearchWay way, const BeliefFilter& belief) {
		const Place& goal = route.goals.front();
		const bool	 isBackwards = way == SearchWay::FromGoal;
		auto		 found = geometry::globe::pathThrough(
			mesh.view(),
			isBackwards ? goal : route.start,
			isBackwards ? route.start : goal,
			kMoverRadiusMillimeters,
			belief,
			way == SearchWay::AsAsked && !route.isHopeless ? geometry::nav::kGoalSidePhase : 0
		);
		if (!found.reachable) {
			return std::nullopt;
		}
		return FoundWay{
			.lengthMeters = found.cost / static_cast<double>(geometry::kMillimetersPerMeter), .waypoints = std::move(found.points)
		};
	}

	bool isOpenGroundIn(const KindMesh& mesh, const Place& place) {
		const std::int32_t triangle = mesh.locateDetailed(place);
		return triangle >= 0 && geometry::nav::truthTraversable(mesh.triangles()[static_cast<std::size_t>(triangle)]);
	}

} // namespace prototype
