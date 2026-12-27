#pragma once

#include "AskQueue.h"
#include "CountryMap.h"
#include "KindMesh.h"
#include "MeshVariant.h"

#include <nav/PathQuery.h>

#include <cstdint>
#include <map>
#include <memory>
#include <optional>

// What the checks read of a mesh that is kept in versions, for each variant that has them. The same as InPlaceMesh.cpp's, which
// is kept apart from this.

namespace prototype {

	using MeshVersion = std::shared_ptr<const geometry::globe::KindMesh>;
	using ChunkBorders = std::map<std::int32_t, geometry::nav::RingId>; // the outlines of sparse ground, by chunk

	geometry::globe::NavOutline borderOf(const CountryChunk& chunk);
	geometry::nav::BeliefFilter beliefOf(const AskQueue& asks, Traveller who);

	MeshFacts factsOf(const geometry::globe::KindMesh& mesh);
	MeshFacts factsMadeFresh(const CountryMap& map, const AskQueue& asks, const ChunkBorders& borders);
	MeshSize  sizeOf(const geometry::globe::KindMesh& mesh, std::int64_t outlines);
	std::optional<FoundWay>
	searchOn(const geometry::globe::KindMesh& mesh, const RouteRequest& route, SearchWay way, const geometry::nav::BeliefFilter& belief);
	bool isOpenGroundIn(const geometry::globe::KindMesh& mesh, const geometry::globe::Place& place);

} // namespace prototype
