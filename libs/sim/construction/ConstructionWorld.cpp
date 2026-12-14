#include "ConstructionWorld.h"

#include "FloorShape.h"
#include "WallJoin.h"

#include <assets/ConstructionRegistry.h>
#include <polygon/ChainSplice.h>
#include <predicates/Predicates.h>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <utility>

namespace construction {

	namespace {

		CommitStatus translateBooleanStatus(geometry::BooleanStatus status) {
			switch (status) {
				case geometry::BooleanStatus::Ok:
					return CommitStatus::Ok;
				case geometry::BooleanStatus::InvalidInput:
					return CommitStatus::BooleanInvalidInput;
				case geometry::BooleanStatus::Disjoint:
					return CommitStatus::BooleanDisjoint;
				case geometry::BooleanStatus::PinchVertex:
					return CommitStatus::BooleanPinchVertex;
				case geometry::BooleanStatus::ResultHasHole:
					return CommitStatus::BooleanResultHasHole;
			}
			return CommitStatus::BooleanInvalidInput;
		}

		// Parameter of a point along a->b as the exact integer dot(p-a, b-a).
		// Monotonic in the true parameter t (it is t scaled by the constant
		// |b-a|^2 > 0), so it orders collinear break points without dividing.
		geometry::Int128 paramAlong(const geometry::Vec2i64& p, const geometry::Vec2i64& a, const geometry::Vec2i64& b) {
			return geometry::dot(p - a, b - a);
		}

		// True split parameter in [0,1] of point `p` on segment [s0,s1] as a
		// float: dot(p-s0, s1-s0) / |s1-s0|^2. Used only to re-scale opening
		// parameters across a split; opening t is float by design (D4), so float
		// here matches the model and the values being rescaled.
		float splitParamFloat(const geometry::Vec2i64& p, const geometry::Vec2i64& s0, const geometry::Vec2i64& s1) {
			const double num = geometry::dot(p - s0, s1 - s0).toDouble();
			const double den = geometry::dot(s1 - s0, s1 - s0).toDouble();
			if (den <= 0.0) {
				return 0.0F;
			}
			return static_cast<float>(num / den);
		}

	} // namespace

	geometry::BooleanResult ConstructionWorld::unionSharingStretch(const geometry::Ring& target, const geometry::Ring& extension) {
		return geometry::unionRings(geometry::withPointsOnOutline(target, extension), geometry::withPointsOnOutline(extension, target));
	}

	CommitStatus ConstructionWorld::validateStructure(geometry::Ring& ring, FoundationId ignoreA, FoundationId ignoreB) const {
		if (ring.size() < 3) {
			return CommitStatus::TooFewVertices;
		}
		if (!geometry::isSimple(ring).pass) {
			return CommitStatus::NotSimple;
		}
		// Zero signed area means a degenerate (collinear) ring. Exact in 128-bit.
		if (geometry::signedAreaDoubled(ring).sign() == 0) {
			return CommitStatus::DegenerateArea;
		}

		geometry::ensureCounterClockwise(ring);

		for (const Foundation& other : foundations_) {
			if (other.id == ignoreA || other.id == ignoreB) {
				continue;
			}
			if (geometry::ringsInteriorOverlap(ring, other.ring)) {
				return CommitStatus::OverlapsExisting;
			}
		}
		return CommitStatus::Ok;
	}

	CommitResult ConstructionWorld::commitFoundation(geometry::Ring ring, std::string material) {
		const CommitStatus status = validateStructure(ring, kInvalidFoundation);
		if (status != CommitStatus::Ok) {
			return {status, kInvalidFoundation};
		}

		Foundation foundation;
		foundation.id = nextFoundationId_++;
		foundation.ring = std::move(ring);
		foundation.material = std::move(material);
		foundation.state = FoundationState::Blueprint;
		foundation.entity = ecs::kInvalidEntity;
		foundation.floorDirection = floorDirectionOf(foundation.ring, floorDirectionRule());
		foundation.placementOrder = version_;

		const FoundationId id = foundation.id;
		foundations_.push_back(std::move(foundation));
		++version_;
		return {CommitStatus::Ok, id};
	}

	CommitResult ConstructionWorld::commitFoundation(const std::vector<::cedar::Vec2>& meters, std::string material) {
		geometry::Ring ring;
		ring.reserve(meters.size());
		for (const ::cedar::Vec2& point : meters) {
			ring.push_back(geometry::quantize(point));
		}
		return commitFoundation(std::move(ring), std::move(material));
	}

	CommitStatus ConstructionWorld::reshapeFoundation(FoundationId id, geometry::Ring ring) {
		Foundation* foundation = find(id);
		if (foundation == nullptr) {
			return CommitStatus::UnknownFoundation;
		}
		const CommitStatus status = validateStructure(ring, id);
		if (status != CommitStatus::Ok) {
			return status;
		}
		foundation->ring = std::move(ring);
		// A blueprint's boards follow its shape until it is built. A built floor's, and a pending extension's
		// (its target's), stay as they are.
		if (foundation->state == FoundationState::Blueprint && foundation->mergeTarget == kInvalidFoundation) {
			foundation->floorDirection = floorDirectionOf(foundation->ring, floorDirectionRule());
		}
		++version_;
		return CommitStatus::Ok;
	}

	CommitResult ConstructionWorld::commitExtension(FoundationId target, geometry::Ring ring) {
		const Foundation* host = find(target);
		if (host == nullptr) {
			return {CommitStatus::UnknownFoundation, kInvalidFoundation};
		}
		if (host->state != FoundationState::Built) {
			return {CommitStatus::TargetNotBuilt, kInvalidFoundation};
		}
		if (pendingExtensionOf(target) != kInvalidFoundation) {
			return {CommitStatus::ExtensionPending, kInvalidFoundation};
		}
		if (pendingRemovalOf(target) != kInvalidRemoval) {
			return {CommitStatus::RemovalPending, kInvalidFoundation};
		}

		const CommitStatus status = validateStructure(ring, target);
		if (status != CommitStatus::Ok) {
			return {status, kInvalidFoundation};
		}
		geometry::BooleanResult merged = unionSharingStretch(host->ring, ring);
		if (!merged.ok()) {
			return {translateBooleanStatus(merged.status), kInvalidFoundation};
		}

		Foundation extension;
		extension.id = nextFoundationId_++;
		extension.ring = std::move(ring);
		extension.material = host->material;
		extension.state = FoundationState::Blueprint;
		extension.mergeTarget = target;
		extension.floorDirection = host->floorDirection;
		extension.placementOrder = version_;

		const FoundationId id = extension.id;
		foundations_.push_back(std::move(extension));
		++version_;
		return {CommitStatus::Ok, id};
	}

	CommitStatus ConstructionWorld::mergeExtension(FoundationId extensionId) {
		const Foundation* extension = find(extensionId);
		if (extension == nullptr) {
			return CommitStatus::UnknownFoundation;
		}
		if (extension->mergeTarget == kInvalidFoundation) {
			return CommitStatus::NotAnExtension;
		}
		if (extension->state != FoundationState::Built) {
			return CommitStatus::ExtensionNotBuilt;
		}
		Foundation* target = find(extension->mergeTarget);
		if (target == nullptr) {
			return CommitStatus::UnknownFoundation;
		}
		if (target->state != FoundationState::Built) {
			return CommitStatus::TargetNotBuilt;
		}

		geometry::BooleanResult merged = unionSharingStretch(target->ring, extension->ring);
		if (!merged.ok()) {
			return translateBooleanStatus(merged.status);
		}
		const CommitStatus status = validateStructure(merged.ring, target->id, extensionId);
		if (status != CommitStatus::Ok) {
			return status;
		}

		const FoundationId targetId = target->id;
		target->ring = std::move(merged.ring);
		for (WallSegment& segment : segments_) {
			if (segment.hostFoundation == extensionId) {
				segment.hostFoundation = targetId;
			}
		}
		foundations_.erase(
			std::find_if(foundations_.begin(), foundations_.end(), [extensionId](const Foundation& f) { return f.id == extensionId; })
		);
		++version_;
		return CommitStatus::Ok;
	}

	FoundationId ConstructionWorld::pendingExtensionOf(FoundationId target) const {
		if (target == kInvalidFoundation) {
			return kInvalidFoundation;
		}
		for (const Foundation& f : foundations_) {
			if (f.mergeTarget == target) {
				return f.id;
			}
		}
		return kInvalidFoundation;
	}

	bool ConstructionWorld::removeFoundation(FoundationId id) {
		const auto it = std::find_if(foundations_.begin(), foundations_.end(), [id](const Foundation& f) { return f.id == id; });
		if (it == foundations_.end()) {
			return false;
		}
		foundations_.erase(it);
		for (Foundation& f : foundations_) {
			if (f.mergeTarget == id) {
				// An extension whose target has gone is a blueprint of its own, and its boards run by its own outline.
				f.mergeTarget = kInvalidFoundation;
				f.floorDirection = floorDirectionOf(f.ring, floorDirectionRule());
			}
		}
		std::erase_if(removals_, [id](const FloorRemoval& removal) { return removal.target == id; });
		++version_;
		return true;
	}

	RemovalCommitResult ConstructionWorld::commitRemoval(FoundationId target, geometry::Ring piece, geometry::Ring outline) {
		const Foundation* host = find(target);
		if (host == nullptr) {
			return {CommitStatus::UnknownFoundation, kInvalidRemoval};
		}
		if (host->state != FoundationState::Built) {
			return {CommitStatus::TargetNotBuilt, kInvalidRemoval};
		}
		if (pendingExtensionOf(target) != kInvalidFoundation) {
			return {CommitStatus::ExtensionPending, kInvalidRemoval};
		}
		if (pendingRemovalOf(target) != kInvalidRemoval) {
			return {CommitStatus::RemovalPending, kInvalidRemoval};
		}
		// The piece lies on the target's own ground, so both are judged against the other foundations only.
		if (const CommitStatus status = validateStructure(piece, target); status != CommitStatus::Ok) {
			return {status, kInvalidRemoval};
		}
		if (const CommitStatus status = validateStructure(outline, target); status != CommitStatus::Ok) {
			return {status, kInvalidRemoval};
		}

		FloorRemoval removal;
		removal.id = nextRemovalId_++;
		removal.target = target;
		removal.piece = std::move(piece);
		removal.outline = std::move(outline);
		const RemovalId id = removal.id;
		removals_.push_back(std::move(removal));
		++version_;
		return {CommitStatus::Ok, id};
	}

	CommitStatus ConstructionWorld::completeRemoval(RemovalId id) {
		const auto it = std::find_if(removals_.begin(), removals_.end(), [id](const FloorRemoval& removal) { return removal.id == id; });
		if (it == removals_.end()) {
			return CommitStatus::UnknownRemoval;
		}
		const CommitStatus status = reshapeFoundation(it->target, it->outline);
		if (status != CommitStatus::Ok) {
			return status;
		}
		removals_.erase(it);
		++version_;
		return CommitStatus::Ok;
	}

	bool ConstructionWorld::removeRemoval(RemovalId id) {
		const auto it = std::find_if(removals_.begin(), removals_.end(), [id](const FloorRemoval& removal) { return removal.id == id; });
		if (it == removals_.end()) {
			return false;
		}
		removals_.erase(it);
		++version_;
		return true;
	}

	RemovalId ConstructionWorld::pendingRemovalOf(FoundationId target) const {
		if (target == kInvalidFoundation) {
			return kInvalidRemoval;
		}
		for (const FloorRemoval& removal : removals_) {
			if (removal.target == target) {
				return removal.id;
			}
		}
		return kInvalidRemoval;
	}

	const FloorRemoval* ConstructionWorld::getRemoval(RemovalId id) const {
		const auto it = std::find_if(removals_.begin(), removals_.end(), [id](const FloorRemoval& removal) { return removal.id == id; });
		return it == removals_.end() ? nullptr : &*it;
	}

	bool ConstructionWorld::setRemovalEntity(RemovalId id, ecs::EntityID entity) {
		const auto it = std::find_if(removals_.begin(), removals_.end(), [id](const FloorRemoval& removal) { return removal.id == id; });
		if (it == removals_.end()) {
			return false;
		}
		it->entity = entity;
		++version_;
		return true;
	}

	bool ConstructionWorld::recordRemovalOrders(RemovalId id, std::vector<SegmentId> walls, std::vector<OpeningId> openings) {
		const auto it = std::find_if(removals_.begin(), removals_.end(), [id](const FloorRemoval& removal) { return removal.id == id; });
		if (it == removals_.end()) {
			return false;
		}
		it->wallsOrderedDown = std::move(walls);
		it->openingsOrderedDown = std::move(openings);
		return true;
	}

	void ConstructionWorld::releaseWallFromRemovalOrders(SegmentId segment) {
		for (FloorRemoval& removal : removals_) {
			std::erase(removal.wallsOrderedDown, segment);
		}
	}

	void ConstructionWorld::releaseOpeningFromRemovalOrders(OpeningId opening) {
		for (FloorRemoval& removal : removals_) {
			std::erase(removal.openingsOrderedDown, opening);
		}
	}

	RemovalId ConstructionWorld::removalAt(const geometry::Vec2i64& point) const {
		for (const FloorRemoval& removal : removals_) {
			if (geometry::pointInPolygon(point, removal.piece) == geometry::PointInPolygon::Inside) {
				return removal.id;
			}
		}
		return kInvalidRemoval;
	}

	RemovalId ConstructionWorld::removalMeeting(const geometry::Ring& ring) const {
		for (const FloorRemoval& removal : removals_) {
			if (geometry::ringsInteriorOverlap(ring, removal.piece)) {
				return removal.id;
			}
		}
		return kInvalidRemoval;
	}

	// ========================================================================
	// Wall topology
	// ========================================================================

	VertexId ConstructionWorld::findOrCreateVertex(const geometry::Vec2i64& pos) {
		for (const Vertex& v : vertices_) {
			if (v.pos == pos) {
				return v.id;
			}
		}
		Vertex vertex;
		vertex.id = nextVertexId_++;
		vertex.pos = pos;
		const VertexId id = vertex.id;
		assert((vertices_.empty() || vertices_.back().id < id) && "ConstructionWorld: vertices_ must stay in ascending id order");
		vertices_.push_back(std::move(vertex));
		return id;
	}

	void ConstructionWorld::addAdjacency(VertexId vertex, SegmentId segment) {
		Vertex* v = findVertex(vertex);
		if (v != nullptr) {
			v->segments.push_back(segment);
		}
	}

	void ConstructionWorld::removeAdjacency(VertexId vertex, SegmentId segment) {
		Vertex* v = findVertex(vertex);
		if (v == nullptr) {
			return;
		}
		const auto it = std::find(v->segments.begin(), v->segments.end(), segment);
		if (it != v->segments.end()) {
			v->segments.erase(it);
		}
	}

	void ConstructionWorld::pruneVertexIfOrphan(VertexId vertex) {
		const auto it = std::find_if(vertices_.begin(), vertices_.end(), [vertex](const Vertex& v) { return v.id == vertex; });
		if (it != vertices_.end() && it->segments.empty()) {
			vertices_.erase(it);
		}
	}

	VertexId ConstructionWorld::splitSegmentAt(SegmentId host, const geometry::Vec2i64& at, std::vector<SegmentId>& createdOut) {
		WallSegment* s = findSegment(host);
		if (s == nullptr) {
			return kInvalidVertex;
		}

		// Snapshot what we need before mutating the segment vector.
		const VertexId		  oldV0 = s->v0;
		const VertexId		  oldV1 = s->v1;
		const std::string	  material = s->material;
		const std::string	  preset = s->thicknessPreset;
		const FoundationId	  hostFnd = s->hostFoundation;
		const FoundationState state = s->state;
		const std::uint64_t	  placementOrder = s->placementOrder;
		const ecs::EntityID	  splitFrom = s->entity != ecs::kInvalidEntity ? s->entity : s->splitFrom;
		const geometry::Vec2i64 lineStart = s->lineStart;
		const geometry::Vec2i64 lineEnd = s->lineEnd;

		const Vertex* v0 = findVertex(oldV0);
		const Vertex* v1 = findVertex(oldV1);
		if (v0 == nullptr || v1 == nullptr) {
			return kInvalidVertex;
		}
		const geometry::Vec2i64 p0 = v0->pos;
		const geometry::Vec2i64 p1 = v1->pos;

		// Re-scale openings into the half they fall in before the segment dies.
		// t < splitParam -> first half (v0..mid), rescaled t/splitParam.
		// t >= splitParam -> second half (mid..v1), rescaled (t-sp)/(1-sp).
		const float splitParam = splitParamFloat(at, p0, p1);

		// Allocate the midpoint vertex and the two replacement segments.
		const VertexId mid = findOrCreateVertex(at);

		WallSegment first;
		first.id = nextSegmentId_++;
		first.v0 = oldV0;
		first.v1 = mid;
		first.material = material;
		first.thicknessPreset = preset;
		first.hostFoundation = hostFnd;
		first.state = state;
		first.entity = ecs::kInvalidEntity;
		first.placementOrder = placementOrder;
		first.splitFrom = splitFrom;
		first.lineStart = lineStart;
		first.lineEnd = lineEnd;

		WallSegment second;
		second.id = nextSegmentId_++;
		second.v0 = mid;
		second.v1 = oldV1;
		second.material = material;
		second.thicknessPreset = preset;
		second.hostFoundation = hostFnd;
		second.state = state;
		second.entity = ecs::kInvalidEntity;
		second.placementOrder = placementOrder;
		second.splitFrom = splitFrom;
		second.lineStart = lineStart;
		second.lineEnd = lineEnd;

		const SegmentId firstId = first.id;
		const SegmentId secondId = second.id;

		// Re-attach openings. The old segment's ECS entity is intentionally NOT
		// carried to either half: the topology piece it mirrored no longer
		// exists, so the entity is dropped from the graph here, named only as
		// each half's splitFrom, and the caller (DrawingSystem's reconcile)
		// shares its progress between the halves and despawns it. Openings keep
		// their own entities; only their host segment + parameter change.
		for (Opening& opening : openings_) {
			if (opening.segment != host) {
				continue;
			}
			if (opening.t < splitParam) {
				opening.segment = firstId;
				opening.t = splitParam > 0.0F ? opening.t / splitParam : 0.0F;
			} else {
				opening.segment = secondId;
				const float denom = 1.0F - splitParam;
				opening.t = denom > 0.0F ? (opening.t - splitParam) / denom : 0.0F;
			}
		}

		// Drop the old segment from both endpoints' adjacency and remove it.
		removeAdjacency(oldV0, host);
		removeAdjacency(oldV1, host);
		const auto it = std::find_if(segments_.begin(), segments_.end(), [host](const WallSegment& w) { return w.id == host; });
		if (it != segments_.end()) {
			segments_.erase(it);
		}

		// Insert the replacements and wire adjacency (mid now has degree 2 from
		// the split alone; the incoming new segment will raise it to 3+).
		assert((segments_.empty() || segments_.back().id < firstId) && "ConstructionWorld: segments_ must stay in ascending id order");
		segments_.push_back(std::move(first));
		segments_.push_back(std::move(second));
		addAdjacency(oldV0, firstId);
		addAdjacency(mid, firstId);
		addAdjacency(mid, secondId);
		addAdjacency(oldV1, secondId);

		// Report the two replacement ids so the commit can spawn entities for them
		// (the old segment's entity is orphaned and the caller destroys it).
		createdOut.push_back(firstId);
		createdOut.push_back(secondId);

		return mid;
	}

	SegmentCommitResult ConstructionWorld::commitSegment(
		const geometry::Vec2i64& a,
		const geometry::Vec2i64& b,
		std::string				 material,
		std::string				 thicknessPreset,
		FoundationId			 host,
		std::uint64_t			 placementOrder
	) {
		if (a == b) {
			return {SegmentStatus::ZeroLength, kInvalidSegment};
		}
		if (host != kInvalidFoundation && find(host) == nullptr) {
			return {SegmentStatus::UnknownHost, kInvalidSegment};
		}

		// X-crossing rejection (D4: no X-crossings in v1; draw across a wall and
		// you make two T-junctions, not a cross). A wall end resting on another
		// wall within the join tolerance meets it there (WallJoin.h), even when
		// the rounding leaves it a hair past the line, so only a crossing by more
		// than the tolerance trips this gate.
		for (const WallContact& contact : meetWalls(*this, a, b)) {
			if (contact.meeting == WallMeeting::Crossing) {
				return {SegmentStatus::XCrossing, kInvalidSegment};
			}
		}

		// Break the new segment at every existing vertex resting on its interior
		// (a wall drawn through a junction or past a wall's end joins there).
		// Endpoints a/b coinciding with existing vertices are ordinary joins,
		// handled in the mutation phase by findOrCreateVertex, not added as
		// interior breaks.
		std::vector<geometry::Vec2i64> breakPoints;
		breakPoints.push_back(a);
		breakPoints.push_back(b);
		for (const Vertex& v : vertices_) {
			if (restsOnWallInterior(v.pos, a, b)) {
				breakPoints.push_back(v.pos);
			}
		}
		std::sort(breakPoints.begin(), breakPoints.end(), [&](const geometry::Vec2i64& p, const geometry::Vec2i64& q) {
			return paramAlong(p, a, b) < paramAlong(q, a, b);
		});
		breakPoints.erase(std::unique(breakPoints.begin(), breakPoints.end()), breakPoints.end());

		// --- Analysis phase (read-only) -------------------------------------
		//
		// Decide, WITHOUT mutating, whether the commit would create at least one
		// new segment. The old code split host segments while resolving break
		// points, then discovered the chain was entirely duplicate and bailed; the
		// splits stayed, so a rejected commit corrupted the topology and never
		// bumped version_. Instead, simulate the post-split connectivity here and
		// commit to mutating only once we know a segment will be created.
		//
		// Two consecutive break points form a chain span. A span is a duplicate if
		// the position pair is already connected by an existing segment OR by one of
		// the halves an existing segment would split into at a break point on its
		// interior. Build that post-split adjacency set from positions alone.
		// The wall each break point lands on the interior of, which the mutation
		// phase splits there (WallJoin.h's wallUnderEnd; none for a vertex).
		std::vector<SegmentId> landsOn;
		landsOn.reserve(breakPoints.size());
		for (const geometry::Vec2i64& p : breakPoints) {
			landsOn.push_back(wallUnderEnd(*this, p));
		}

		std::vector<std::pair<geometry::Vec2i64, geometry::Vec2i64>> connectedPairs;
		for (const WallSegment& s : segments_) {
			const Vertex* sv0 = findVertex(s.v0);
			const Vertex* sv1 = findVertex(s.v1);
			if (sv0 == nullptr || sv1 == nullptr) {
				continue;
			}
			const geometry::Vec2i64 s0 = sv0->pos;
			const geometry::Vec2i64 s1 = sv1->pos;

			// Collect this segment's interior split points (break points landing on
			// its interior), ordered along s0->s1, then emit the resulting halves.
			std::vector<geometry::Vec2i64> cuts;
			for (std::size_t index = 0; index < breakPoints.size(); ++index) {
				if (landsOn[index] == s.id) {
					cuts.push_back(breakPoints[index]);
				}
			}
			std::vector<geometry::Vec2i64> nodes;
			nodes.reserve(cuts.size() + 2);
			nodes.push_back(s0);
			for (const geometry::Vec2i64& p : cuts) {
				nodes.push_back(p);
			}
			nodes.push_back(s1);
			std::sort(nodes.begin(), nodes.end(), [&](const geometry::Vec2i64& p, const geometry::Vec2i64& q) {
				return paramAlong(p, s0, s1) < paramAlong(q, s0, s1);
			});
			nodes.erase(std::unique(nodes.begin(), nodes.end()), nodes.end());
			for (std::size_t i = 0; i + 1 < nodes.size(); ++i) {
				connectedPairs.emplace_back(nodes[i], nodes[i + 1]);
			}
		}

		auto pairConnected = [&](const geometry::Vec2i64& u, const geometry::Vec2i64& w) {
			for (const auto& pr : connectedPairs) {
				if ((pr.first == u && pr.second == w) || (pr.first == w && pr.second == u)) {
					return true;
				}
			}
			return false;
		};

		bool anyCreated = false;
		bool anyDuplicate = false;
		for (std::size_t i = 0; i + 1 < breakPoints.size(); ++i) {
			const geometry::Vec2i64& u = breakPoints[i];
			const geometry::Vec2i64& w = breakPoints[i + 1];
			if (u == w) {
				continue;
			}
			if (pairConnected(u, w)) {
				anyDuplicate = true;
			} else {
				anyCreated = true;
			}
		}

		if (!anyCreated) {
			// The commit would create nothing: every span duplicates an existing
			// span (or the chain collapsed). Reject WITHOUT having touched topology
			// or version_, so the rejected commit is a true no-op. Report Duplicate
			// when a duplicate span was the cause, else ZeroLength (defensive: a
			// single-point chain after dedup).
			return {anyDuplicate ? SegmentStatus::Duplicate : SegmentStatus::ZeroLength, kInvalidSegment};
		}

		// --- Mutation phase -------------------------------------------------
		//
		// The commit will create at least one segment, so the splits below are not
		// wasted. Resolve each break point to a vertex id, splitting host segments
		// at T-junction break points (which creates the vertex). The segment list
		// is rescanned each time because a prior split rewrites it. `created`
		// accumulates every new segment id: the two halves of each split host here,
		// plus the chain segments below, so the caller can spawn one ECS entity per.
		std::vector<SegmentId> created;
		std::vector<VertexId>  chainVertices;
		chainVertices.reserve(breakPoints.size());
		for (const geometry::Vec2i64& p : breakPoints) {
			VertexId existing = vertexAt(p);
			if (existing != kInvalidVertex) {
				chainVertices.push_back(existing);
				continue;
			}
			// Asked again of the graph as it is now: a host split at an earlier
			// break point has been replaced by its halves.
			const SegmentId hostSegment = wallUnderEnd(*this, p);
			if (hostSegment != kInvalidSegment) {
				chainVertices.push_back(splitSegmentAt(hostSegment, p, created));
			} else {
				chainVertices.push_back(findOrCreateVertex(p));
			}
		}

		// Create the chain of new segments between consecutive break vertices,
		// skipping any span already connected (a duplicate). The analysis phase
		// guarantees at least one span here is new.
		for (std::size_t i = 0; i + 1 < chainVertices.size(); ++i) {
			const VertexId u = chainVertices[i];
			const VertexId w = chainVertices[i + 1];
			if (u == w) {
				continue;
			}

			bool		  duplicate = false;
			const Vertex* uv = findVertex(u);
			if (uv != nullptr) {
				for (const SegmentId sid : uv->segments) {
					const WallSegment* existing = getSegment(sid);
					if (existing != nullptr && (existing->v0 == w || existing->v1 == w)) {
						duplicate = true;
						break;
					}
				}
			}
			if (duplicate) {
				continue;
			}

			WallSegment segment;
			segment.id = nextSegmentId_++;
			segment.v0 = u;
			segment.v1 = w;
			segment.material = material;
			segment.thicknessPreset = thicknessPreset;
			segment.hostFoundation = host;
			segment.state = FoundationState::Blueprint;
			segment.entity = ecs::kInvalidEntity;
			segment.placementOrder = placementOrder;
			segment.lineStart = a;
			segment.lineEnd = b;

			const SegmentId id = segment.id;
			assert((segments_.empty() || segments_.back().id < id) && "ConstructionWorld: segments_ must stay in ascending id order");
			segments_.push_back(std::move(segment));
			addAdjacency(u, id);
			addAdjacency(w, id);
			created.push_back(id);
		}

		++version_;
		SegmentCommitResult result;
		result.status = SegmentStatus::Ok;
		result.createdSegments = std::move(created);
		// `id` keeps the legacy single-id field meaningful (first created segment);
		// callers that must touch every new segment iterate createdSegments.
		result.id = result.createdSegments.empty() ? kInvalidSegment : result.createdSegments.front();
		return result;
	}

	bool ConstructionWorld::removeSegment(SegmentId id, std::vector<ecs::EntityID>* removedOpeningEntities) {
		const auto it = std::find_if(segments_.begin(), segments_.end(), [id](const WallSegment& w) { return w.id == id; });
		if (it == segments_.end()) {
			return false;
		}
		const VertexId v0 = it->v0;
		const VertexId v1 = it->v1;
		segments_.erase(it);

		// Openings on a removed segment go with it (the wall they cut is gone).
		// Surface their ECS entity handles so the caller can despawn the mirror
		// entities (topology never destroys ECS entities itself).
		if (removedOpeningEntities != nullptr) {
			for (const Opening& o : openings_) {
				if (o.segment == id && o.entity != ecs::kInvalidEntity) {
					removedOpeningEntities->push_back(o.entity);
				}
			}
		}
		openings_.erase(
			std::remove_if(openings_.begin(), openings_.end(), [id](const Opening& o) { return o.segment == id; }), openings_.end()
		);

		removeAdjacency(v0, id);
		removeAdjacency(v1, id);
		pruneVertexIfOrphan(v0);
		pruneVertexIfOrphan(v1);
		++version_;
		return true;
	}

	SegmentId ConstructionWorld::segmentAt(const geometry::Vec2i64& point, std::int64_t pickRadiusMm) const {
		SegmentId hit = kInvalidSegment;
		for (const WallSegment& s : segments_) {
			const Vertex* v0 = getVertex(s.v0);
			const Vertex* v1 = getVertex(s.v1);
			if (v0 == nullptr || v1 == nullptr) {
				continue;
			}
			if (geometry::withinDistanceOfSegment(point, v0->pos, v1->pos, pickRadiusMm)) {
				// segments_ is in ascending-id order, so the last match is the
				// highest id: the documented tie-break (matches foundationAt).
				hit = s.id;
			}
		}
		return hit;
	}

	VertexId ConstructionWorld::vertexAt(const geometry::Vec2i64& point) const {
		for (const Vertex& v : vertices_) {
			if (v.pos == point) {
				return v.id;
			}
		}
		return kInvalidVertex;
	}

	const WallSegment* ConstructionWorld::getSegment(SegmentId id) const {
		const auto it = std::lower_bound(segments_.begin(), segments_.end(), id, [](const WallSegment& w, SegmentId wanted) {
			return w.id < wanted;
		});
		return it != segments_.end() && it->id == id ? &*it : nullptr;
	}

	const Vertex* ConstructionWorld::getVertex(VertexId id) const {
		const auto it = std::lower_bound(vertices_.begin(), vertices_.end(), id, [](const Vertex& v, VertexId wanted) {
			return v.id < wanted;
		});
		return it != vertices_.end() && it->id == id ? &*it : nullptr;
	}

	const Opening* ConstructionWorld::getOpening(OpeningId id) const {
		const auto it = std::find_if(openings_.begin(), openings_.end(), [id](const Opening& o) { return o.id == id; });
		return it == openings_.end() ? nullptr : &*it;
	}

	std::vector<SegmentId> ConstructionWorld::segmentsOfVertex(VertexId id) const {
		const Vertex* v = getVertex(id);
		return v == nullptr ? std::vector<SegmentId>{} : v->segments;
	}

	std::vector<SegmentId> ConstructionWorld::segmentsOnFoundation(FoundationId id) const {
		std::vector<SegmentId> result;
		if (id == kInvalidFoundation) {
			return result;
		}
		for (const WallSegment& s : segments_) {
			if (s.hostFoundation == id) {
				result.push_back(s.id);
			}
		}
		return result;
	}

	bool ConstructionWorld::foundationHasWalls(FoundationId id) const {
		if (id == kInvalidFoundation) {
			return false;
		}
		for (const WallSegment& s : segments_) {
			if (s.hostFoundation == id) {
				return true;
			}
		}
		return false;
	}

	bool ConstructionWorld::setSegmentState(SegmentId id, FoundationState state) {
		WallSegment* s = findSegment(id);
		if (s == nullptr) {
			return false;
		}
		s->state = state;
		++version_;
		return true;
	}

	bool ConstructionWorld::setSegmentEntity(SegmentId id, ecs::EntityID entity) {
		WallSegment* s = findSegment(id);
		if (s == nullptr) {
			return false;
		}
		s->entity = entity;
		s->splitFrom = ecs::kInvalidEntity;
		++version_;
		return true;
	}

	Opening* ConstructionWorld::findOpening(OpeningId id) {
		for (Opening& o : openings_) {
			if (o.id == id) {
				return &o;
			}
		}
		return nullptr;
	}

	bool ConstructionWorld::setOpeningState(OpeningId id, FoundationState state) {
		Opening* o = findOpening(id);
		if (o == nullptr) {
			return false;
		}
		o->state = state;
		++version_;
		return true;
	}

	bool ConstructionWorld::setOpeningEntity(OpeningId id, ecs::EntityID entity) {
		Opening* o = findOpening(id);
		if (o == nullptr) {
			return false;
		}
		o->entity = entity;
		++version_;
		return true;
	}

	bool ConstructionWorld::removeOpening(OpeningId id) {
		for (std::size_t i = 0; i < openings_.size(); ++i) {
			if (openings_[i].id == id) {
				openings_.erase(openings_.begin() + static_cast<std::ptrdiff_t>(i));
				++version_;
				return true;
			}
		}
		return false;
	}

	OpeningId ConstructionWorld::addOpening(
		SegmentId segment, float t, std::string type, std::string material, std::string thicknessPreset
	) {
		if (getSegment(segment) == nullptr) {
			return kInvalidOpening;
		}
		Opening opening;
		opening.id = nextOpeningId_++;
		opening.segment = segment;
		opening.t = std::clamp(t, 0.0F, 1.0F);
		opening.type = std::move(type);
		opening.material = std::move(material);
		opening.thicknessPreset = std::move(thicknessPreset);
		opening.state = FoundationState::Blueprint;
		opening.entity = ecs::kInvalidEntity;
		const OpeningId id = opening.id;
		openings_.push_back(std::move(opening));
		++version_;
		return id;
	}

	WallSegment* ConstructionWorld::findSegment(SegmentId id) {
		const auto it = std::find_if(segments_.begin(), segments_.end(), [id](const WallSegment& w) { return w.id == id; });
		return it == segments_.end() ? nullptr : &*it;
	}

	Vertex* ConstructionWorld::findVertex(VertexId id) {
		const auto it = std::find_if(vertices_.begin(), vertices_.end(), [id](const Vertex& v) { return v.id == id; });
		return it == vertices_.end() ? nullptr : &*it;
	}

	const ConstructionWorld::FoundationBox* ConstructionWorld::topmostFoundationAt(const geometry::Vec2i64& point, bool builtOnly) const {
		if (!foundationBoxesRead_ || foundationBoxesVersion_ != version_) {
			foundationBoxes_.clear();
			for (std::size_t index = 0; index < foundations_.size(); ++index) {
				const Foundation& foundation = foundations_[index];
				if (foundation.ring.empty()) {
					continue;
				}
				FoundationBox box{
					.lowCorner = foundation.ring.front(),
					.highCorner = foundation.ring.front(),
					.index = index,
					.built = foundation.state == FoundationState::Built
				};
				for (const geometry::Vec2i64& corner : foundation.ring) {
					box.lowCorner = {std::min(box.lowCorner.x, corner.x), std::min(box.lowCorner.y, corner.y)};
					box.highCorner = {std::max(box.highCorner.x, corner.x), std::max(box.highCorner.y, corner.y)};
				}
				if (const assets::MaterialDef* material = assets::ConstructionRegistry::Get().getMaterial(foundation.material)) {
					box.speedModifier = material->speedModifier;
				}
				foundationBoxes_.push_back(box);
			}
			foundationBoxesVersion_ = version_;
			foundationBoxesRead_ = true;
		}
		// Inside or on the outline counts. foundations_ is in ascending id order, so the last match is the highest
		// id: the documented tie-break for the shared-edge adjacency case.
		const FoundationBox* hit = nullptr;
		for (const FoundationBox& box : foundationBoxes_) {
			if ((builtOnly && !box.built) || point.x < box.lowCorner.x || point.y < box.lowCorner.y || point.x > box.highCorner.x ||
				point.y > box.highCorner.y) {
				continue;
			}
			if (geometry::pointInPolygon(point, foundations_[box.index].ring) != geometry::PointInPolygon::Outside) {
				hit = &box;
			}
		}
		return hit;
	}

	FoundationId ConstructionWorld::foundationAt(const geometry::Vec2i64& point) const {
		const FoundationBox* hit = topmostFoundationAt(point, false);
		return hit != nullptr ? foundations_[hit->index].id : kInvalidFoundation;
	}

	std::optional<float> ConstructionWorld::floorSpeedModifierAt(::cedar::Vec2 meters) const {
		const FoundationBox* hit = topmostFoundationAt(geometry::quantize(meters), true);
		return hit != nullptr ? std::optional<float>(hit->speedModifier) : std::nullopt;
	}

	bool ConstructionWorld::isOnFoundation(FoundationId id, const geometry::Vec2i64& point) const {
		const Foundation* foundation = find(id);
		return foundation != nullptr && geometry::pointInPolygon(point, foundation->ring) != geometry::PointInPolygon::Outside;
	}

	FoundationId ConstructionWorld::lowestFoundationAt(const geometry::Vec2i64& point) const {
		for (const Foundation& foundation : foundations_) {
			if (geometry::pointInPolygon(point, foundation.ring) != geometry::PointInPolygon::Outside) {
				return foundation.id;
			}
		}
		return kInvalidFoundation;
	}

	std::vector<FoundationId> ConstructionWorld::foundationsAt(const geometry::Vec2i64& point) const {
		std::vector<FoundationId> on;
		for (const Foundation& foundation : foundations_) {
			if (geometry::pointInPolygon(point, foundation.ring) != geometry::PointInPolygon::Outside) {
				on.push_back(foundation.id);
			}
		}
		return on;
	}

	bool ConstructionWorld::vertexOnFoundation(const Vertex& vertex, FoundationId foundation) const {
		return std::ranges::any_of(vertex.segments, [&](SegmentId id) {
			const WallSegment* segment = getSegment(id);
			return segment != nullptr && segment->hostFoundation == foundation;
		});
	}

	const Foundation* ConstructionWorld::get(FoundationId id) const {
		return find(id);
	}

	float ConstructionWorld::areaSquareMeters(FoundationId id) const {
		const Foundation* foundation = find(id);
		if (foundation == nullptr) {
			return 0.0F;
		}
		return static_cast<float>(geometry::signedAreaSquareMeters(foundation->ring));
	}

	float ConstructionWorld::removalAreaSquareMeters(RemovalId id) const {
		const FloorRemoval* removal = getRemoval(id);
		if (removal == nullptr) {
			return 0.0F;
		}
		return static_cast<float>(std::abs(geometry::signedAreaSquareMeters(removal->piece)));
	}

	bool ConstructionWorld::setState(FoundationId id, FoundationState state) {
		Foundation* foundation = find(id);
		if (foundation == nullptr) {
			return false;
		}
		foundation->state = state;
		++version_;
		return true;
	}

	bool ConstructionWorld::setEntity(FoundationId id, ecs::EntityID entity) {
		Foundation* foundation = find(id);
		if (foundation == nullptr) {
			return false;
		}
		foundation->entity = entity;
		++version_;
		return true;
	}

	Foundation* ConstructionWorld::find(FoundationId id) {
		const auto it = std::find_if(foundations_.begin(), foundations_.end(), [id](const Foundation& f) { return f.id == id; });
		return it == foundations_.end() ? nullptr : &*it;
	}

	const Foundation* ConstructionWorld::find(FoundationId id) const {
		const auto it = std::find_if(foundations_.begin(), foundations_.end(), [id](const Foundation& f) { return f.id == id; });
		return it == foundations_.end() ? nullptr : &*it;
	}

} // namespace construction
