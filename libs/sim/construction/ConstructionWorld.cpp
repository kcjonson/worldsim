#include "ConstructionWorld.h"

#include "FloorShape.h"
#include "OpeningGeometry.h"
#include "StructureFrame.h"
#include "WallJoin.h"

#include <assets/ConstructionRegistry.h>
#include <globe/Place.h>
#include <predicates/Predicates.h>

#include <world/coordinates/WorldGrid.h>

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <map>
#include <numeric>
#include <set>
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

		// The half of the plane well inside one edge of a hull: where x * across + y * down > least.
		struct InsideEdge {
			double across = 0.0;
			double down = 0.0;
			double least = 0.0;
		};

		// Of the hull of `ring`, far enough in that neither rounding nor reading both in another frame takes a point out.
		std::vector<InsideEdge> insideHullOf(const geometry::Ring& ring) {
			constexpr double		kSpareMillimeters = 10.0;
			const geometry::Ring	hull = geometry::convexHull(ring);
			std::vector<InsideEdge> edges;
			for (std::size_t corner = 0; corner < hull.size(); ++corner) {
				const geometry::Vec2d along = world::differenceMillimeters(hull[corner], hull[(corner + 1) % hull.size()]);
				const double		  length = std::hypot(along.x, along.y);
				InsideEdge			  edge{.across = -along.y / length, .down = along.x / length};
				edge.least = edge.across * static_cast<double>(hull[corner].x) + edge.down * static_cast<double>(hull[corner].y) + kSpareMillimeters;
				edges.push_back(edge);
			}
			return edges;
		}

		bool insideAll(const std::vector<InsideEdge>& edges, const geometry::Vec2i64& point) {
			return std::ranges::all_of(edges, [&point](const InsideEdge& edge) {
				return edge.across * static_cast<double>(point.x) + edge.down * static_cast<double>(point.y) > edge.least;
			});
		}

		// A ring of places in the frame at its first, or empty when that doesn't reach them all.
		geometry::Ring inOwnFrame(const world::PointRing& ring) {
			return ring.empty() ? geometry::Ring{} : inFrame(ringFrame(ring), ring).value_or(geometry::Ring{});
		}

		bool ringsMeet(const geometry::Ring& ring, const geometry::Ring& other) {
			for (std::size_t edge = 0; edge < ring.size(); ++edge) {
				for (std::size_t otherEdge = 0; otherEdge < other.size(); ++otherEdge) {
					const geometry::SegmentIntersection hit = geometry::intersectSegments(
						ring[edge], ring[(edge + 1) % ring.size()], other[otherEdge], other[(otherEdge + 1) % other.size()]
					);
					if (hit.relation != geometry::SegmentRelation::Disjoint) {
						return true;
					}
				}
			}
			return false;
		}

		// Whether each hole of `region` lies clear inside its outer ring, and of the others.
		bool holesInPlace(const geometry::RegionPolygon& region) {
			for (std::size_t index = 0; index < region.holes.size(); ++index) {
				const geometry::Ring& hole = region.holes[index];
				if (ringsMeet(hole, region.outer) || geometry::pointInPolygon(hole.front(), region.outer) != geometry::PointInPolygon::Inside) {
					return false;
				}
				for (std::size_t before = 0; before < index; ++before) {
					const geometry::Ring& other = region.holes[before];
					if (ringsMeet(hole, other) || geometry::pointInPolygon(hole.front(), other) != geometry::PointInPolygon::Outside ||
						geometry::pointInPolygon(other.front(), hole) != geometry::PointInPolygon::Outside) {
						return false;
					}
				}
			}
			return true;
		}

		std::vector<world::PointRing> placesOf(const world::Frame& frame, const std::vector<geometry::Ring>& rings) {
			std::vector<world::PointRing> places;
			places.reserve(rings.size());
			for (const geometry::Ring& ring : rings) {
				places.push_back(frame.ring(ring));
			}
			return places;
		}

	} // namespace

	std::optional<ConstructionWorld::Berth>
	ConstructionWorld::berthIn(StructureId structure, const world::Frame& frame, const geometry::RegionRings& piece) const {
		const world::Frame&					   own = structureFrame(structure);
		std::optional<geometry::RegionPolygon> moved = movedToFrame(frame, own, piece);
		if (!moved || !withinStructureReach(moved->outer)) {
			return std::nullopt;
		}
		return Berth{structure, own, std::move(*moved), {}};
	}

	std::optional<ConstructionWorld::Berth> ConstructionWorld::berthNear(const world::Frame& frame, const geometry::RegionRings& piece) const {
		for (const StructureId near : structuresNear(*this, frame, piece.outer())) {
			if (std::optional<Berth> berth = berthIn(near, frame, piece)) {
				return berth;
			}
		}
		const world::WorldPoint first = frame.point(piece.outer().front());
		const world::Frame		begun = world::Frame::at(first);
		for (const world::Frame& own : {frame, begun}) {
			if (own != begun && std::ranges::any_of(structures_, [&own](const Structure& structure) { return structure.frame == own; })) {
				continue;
			}
			std::optional<geometry::RegionPolygon> moved = movedToFrame(frame, own, piece);
			if (moved && withinStructureReach(moved->outer)) {
				return Berth{kInvalidStructure, own, std::move(*moved), {}};
			}
		}
		return std::nullopt;
	}

	StructureId ConstructionWorld::settle(const Berth& berth) {
		if (berth.structure != kInvalidStructure) {
			for (const StructureId other : berth.gathered) {
				moveStructure(other, berth.structure);
			}
			return berth.structure;
		}
		structures_.push_back({nextStructureId_++, berth.frame});
		return structures_.back().id;
	}

	void ConstructionWorld::pruneStructures() {
		std::erase_if(structures_, [this](const Structure& structure) {
			const auto holds = [&structure](const auto& piece) { return piece.structure == structure.id; };
			return std::ranges::none_of(foundations_, holds) && std::ranges::none_of(segments_, holds);
		});
	}

	void ConstructionWorld::setRegion(Foundation& foundation, const world::Frame& frame, geometry::RegionPolygon region) {
		foundation.ring = frame.ring(region.outer);
		foundation.holes = placesOf(frame, region.holes);
		foundation.ringMillimeters = std::move(region.outer);
		foundation.holesMillimeters = std::move(region.holes);
	}

	void ConstructionWorld::setRemoval(
		FloorRemoval& removal, const world::Frame& frame, geometry::RegionPolygon piece, geometry::RegionPolygon outline
	) {
		removal.piece = frame.ring(piece.outer);
		removal.pieceHoles = placesOf(frame, piece.holes);
		removal.outline = frame.ring(outline.outer);
		removal.outlineHoles = placesOf(frame, outline.holes);
		removal.pieceMillimeters = std::move(piece.outer);
		removal.pieceHolesMillimeters = std::move(piece.holes);
		removal.outlineMillimeters = std::move(outline.outer);
		removal.outlineHolesMillimeters = std::move(outline.holes);
	}

	CommitStatus ConstructionWorld::validateStructure(
		geometry::RegionPolygon& region, const world::Frame& frame, FoundationId ignore
	) const {
		const auto settleRing = [](geometry::Ring& ring, geometry::Winding wound) {
			if (ring.size() < 3) {
				return CommitStatus::TooFewVertices;
			}
			if (!geometry::isSimple(ring).pass) {
				return CommitStatus::NotSimple;
			}
			// Zero signed area means a degenerate (collinear) ring. Exact in 128-bit.
			const geometry::Winding winding = geometry::windingOrder(ring);
			if (winding == geometry::Winding::Degenerate) {
				return CommitStatus::DegenerateArea;
			}
			if (winding != wound) {
				std::ranges::reverse(ring);
			}
			return CommitStatus::Ok;
		};
		if (const CommitStatus status = settleRing(region.outer, geometry::Winding::CounterClockwise); status != CommitStatus::Ok) {
			return status;
		}
		for (geometry::Ring& hole : region.holes) {
			if (const CommitStatus status = settleRing(hole, geometry::Winding::Clockwise); status != CommitStatus::Ok) {
				return status;
			}
		}
		if (!holesInPlace(region)) {
			return CommitStatus::HoleMisplaced;
		}

		// A foundation the frame does not reach shares no ground with this one.
		for (const Foundation* other : floorsNear(frame, region.outer)) {
			if (other->id == ignore) {
				continue;
			}
			const std::optional<geometry::RegionPolygon> otherRegion = inFrame(frame, *this, *other);
			if (otherRegion && sharesGround(region, *otherRegion)) {
				return CommitStatus::OverlapsExisting;
			}
		}
		return CommitStatus::Ok;
	}

	CommitResult ConstructionWorld::commitFoundation(const world::PointRing& ring, std::string material) {
		if (ring.size() < 3) {
			return {CommitStatus::TooFewVertices, kInvalidFoundation};
		}
		const geometry::Ring own = inOwnFrame(ring);
		if (own.empty()) {
			return {CommitStatus::StructureTooLarge, kInvalidFoundation};
		}
		return commitFoundation(ringFrame(ring), fitted(ringFrame(ring), own), std::move(material));
	}

	CommitResult ConstructionWorld::commitFoundation(const world::Frame& frame, const geometry::Ring& ring, std::string material) {
		if (ring.size() < 3) {
			return {CommitStatus::TooFewVertices, kInvalidFoundation};
		}
		std::optional<Berth> berth = berthOf(frame, ring, kInvalidFoundation);
		if (!berth) {
			return {CommitStatus::StructureTooLarge, kInvalidFoundation};
		}
		const CommitStatus status = validateStructure(berth->region, berth->frame, kInvalidFoundation);
		if (status != CommitStatus::Ok) {
			return {status, kInvalidFoundation};
		}
		if (joinedOutline(berth->frame, berth->region, material).noOneOutline) {
			return {CommitStatus::NoOneOutline, kInvalidFoundation};
		}

		Foundation foundation;
		foundation.id = nextFoundationId_++;
		foundation.structure = settle(*berth);
		foundation.material = std::move(material);
		foundation.state = FoundationState::Blueprint;
		foundation.entity = ecs::kInvalidEntity;
		foundation.floorDirection = floorDirectionOf(berth->region.outer, floorDirectionRule());
		foundation.placementOrder = version_;
		setRegion(foundation, berth->frame, std::move(berth->region));

		const FoundationId id = foundation.id;
		foundations_.push_back(std::move(foundation));
		piecesChanged();
		return {CommitStatus::Ok, id};
	}

	CommitStatus ConstructionWorld::reshapeFoundation(FoundationId id, const world::PointRing& ring) {
		if (find(id) == nullptr) {
			return CommitStatus::UnknownFoundation;
		}
		if (ring.size() < 3) {
			return CommitStatus::TooFewVertices;
		}
		const geometry::Ring own = inOwnFrame(ring);
		return own.empty() ? CommitStatus::StructureTooLarge : reshapeFoundation(id, ringFrame(ring), fitted(ringFrame(ring), own, id));
	}

	CommitStatus ConstructionWorld::reshapeFoundation(FoundationId id, const world::Frame& frame, const geometry::RegionRings& region) {
		Foundation* foundation = find(id);
		if (foundation == nullptr) {
			return CommitStatus::UnknownFoundation;
		}
		if (region.outer().size() < 3) {
			return CommitStatus::TooFewVertices;
		}
		return reshape(*foundation, frame, region);
	}

	CommitStatus ConstructionWorld::reshape(Foundation& floor, const world::Frame& frame, const geometry::RegionRings& region) {
		std::optional<Berth> berth = berthOf(frame, region, floor.id);
		if (!berth) {
			return CommitStatus::StructureTooLarge;
		}
		const CommitStatus status = validateStructure(berth->region, berth->frame, floor.id);
		if (status != CommitStatus::Ok) {
			return status;
		}
		if (joinedOutline(berth->frame, berth->region, floor.material, floor.id).noOneOutline) {
			return CommitStatus::NoOneOutline;
		}
		settle(*berth);
		// A blueprint's boards follow its shape until it is built. A built floor's, and a pending extension's
		// (its target's), stay as they are.
		if (floor.state == FoundationState::Blueprint && floor.mergeTarget == kInvalidFoundation) {
			floor.floorDirection = floorDirectionOf(berth->region.outer, floorDirectionRule());
		}
		setRegion(floor, berth->frame, std::move(berth->region));
		piecesChanged();
		return CommitStatus::Ok;
	}

	CommitResult ConstructionWorld::commitExtension(FoundationId target, const world::PointRing& ring) {
		if (find(target) == nullptr) {
			return {CommitStatus::UnknownFoundation, kInvalidFoundation};
		}
		if (ring.empty()) {
			return {CommitStatus::TooFewVertices, kInvalidFoundation};
		}
		const geometry::Ring own = inOwnFrame(ring);
		if (own.empty()) {
			return {CommitStatus::StructureTooLarge, kInvalidFoundation};
		}
		return commitExtension(target, ringFrame(ring), fitted(ringFrame(ring), own, target));
	}

	CommitResult ConstructionWorld::commitExtension(FoundationId target, const world::Frame& frame, const geometry::Ring& ring) {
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
		if (ring.size() < 3) {
			return {CommitStatus::TooFewVertices, kInvalidFoundation};
		}
		std::optional<Berth> berth = berthOf(frame, ring, target);
		if (!berth) {
			return {CommitStatus::StructureTooLarge, kInvalidFoundation};
		}
		const CommitStatus status = validateStructure(berth->region, berth->frame, target);
		if (status != CommitStatus::Ok) {
			return {status, kInvalidFoundation};
		}
		const geometry::BooleanResult merged = unionOfTouching(*inFrame(berth->frame, *this, *host), berth->region);
		if (!merged.ok()) {
			return {translateBooleanStatus(merged.status), kInvalidFoundation};
		}
		if (joinedOutline(berth->frame, berth->region, host->material).noOneOutline) {
			return {CommitStatus::NoOneOutline, kInvalidFoundation};
		}

		Foundation extension;
		extension.id = nextFoundationId_++;
		extension.structure = settle(*berth);
		extension.material = host->material;
		extension.state = FoundationState::Blueprint;
		extension.mergeTarget = target;
		extension.floorDirection = host->floorDirection;
		extension.placementOrder = version_;
		setRegion(extension, berth->frame, std::move(berth->region));

		const FoundationId id = extension.id;
		foundations_.push_back(std::move(extension));
		piecesChanged();
		return {CommitStatus::Ok, id};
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
				f.floorDirection = floorDirectionOf(f.ringMillimeters, floorDirectionRule());
			}
		}
		std::erase_if(removals_, [id](const FloorRemoval& removal) { return removal.target == id; });
		pruneStructures();
		piecesChanged();
		return true;
	}

	RemovalCommitResult
	ConstructionWorld::commitRemoval(FoundationId target, const world::PointRing& piece, const world::PointRing& outline) {
		if (find(target) == nullptr) {
			return {CommitStatus::UnknownFoundation, kInvalidRemoval};
		}
		if (piece.empty() || outline.empty()) {
			return {CommitStatus::TooFewVertices, kInvalidRemoval};
		}
		const geometry::Ring				own = inOwnFrame(piece);
		const std::optional<geometry::Ring> ownOutline = inFrame(ringFrame(piece), outline);
		if (own.empty() || !ownOutline) {
			return {CommitStatus::StructureTooLarge, kInvalidRemoval};
		}
		return commitRemoval(target, ringFrame(piece), own, *ownOutline);
	}

	RemovalCommitResult ConstructionWorld::commitRemoval(
		FoundationId target, const world::Frame& frame, const geometry::RegionRings& piece, const geometry::RegionRings& outline
	) {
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
		if (piece.outer().size() < 3 || outline.outer().size() < 3) {
			return {CommitStatus::TooFewVertices, kInvalidRemoval};
		}
		std::optional<Berth> taken = berthIn(host->structure, frame, piece);
		std::optional<Berth> left = berthIn(host->structure, frame, outline);
		if (!taken || !left) {
			return {CommitStatus::StructureTooLarge, kInvalidRemoval};
		}
		// The piece lies on the target's own ground, so both are judged against the other foundations only.
		for (Berth* const part : {&*taken, &*left}) {
			if (const CommitStatus status = validateStructure(part->region, part->frame, target); status != CommitStatus::Ok) {
				return {status, kInvalidRemoval};
			}
		}

		FloorRemoval removal;
		removal.id = nextRemovalId_++;
		removal.target = target;
		removal.structure = host->structure;
		setRemoval(removal, taken->frame, std::move(taken->region), std::move(left->region));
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
		const CommitStatus status = reshape(*find(it->target), structureFrame(it->structure), it->outlineRegion());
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

	RemovalId ConstructionWorld::removalAt(const world::WorldPoint& point) const {
		for (const FloorRemoval& removal : removals_) {
			const std::optional<geometry::Vec2i64> local = inFrame(structureFrame(removal.structure), point);
			if (local && geometry::pointInRegion(*local, removal.pieceRegion()) == geometry::PointInPolygon::Inside) {
				return removal.id;
			}
		}
		return kInvalidRemoval;
	}

	RemovalId ConstructionWorld::removalMeeting(const world::PointRing& ring) const {
		if (ring.empty()) {
			return kInvalidRemoval;
		}
		const world::Frame	 frame = ringFrame(ring);
		const geometry::Ring local = frame.millimeters(ring);
		for (const FloorRemoval& removal : removals_) {
			const std::optional<RemovalInFrame> stored = inFrame(frame, *this, removal);
			if (stored && geometry::ringsInteriorOverlap(local, stored->piece)) {
				return removal.id;
			}
		}
		return kInvalidRemoval;
	}

	// ========================================================================
	// Wall topology
	// ========================================================================

	VertexId ConstructionWorld::vertexIn(StructureId structure, const geometry::Vec2i64& at) const {
		const auto it = std::ranges::find_if(vertices_, [&](const Vertex& vertex) { return vertex.structure == structure && vertex.millimeters == at; });
		return it == vertices_.end() ? kInvalidVertex : it->id;
	}

	VertexId ConstructionWorld::findOrCreateVertex(StructureId structure, const geometry::Vec2i64& at) {
		const VertexId existing = vertexIn(structure, at);
		if (existing != kInvalidVertex) {
			return existing;
		}
		Vertex vertex;
		vertex.id = nextVertexId_++;
		vertex.structure = structure;
		vertex.millimeters = at;
		vertex.point = structureFrame(structure).point(at);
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
		const StructureId		structure = s->structure;
		const bool				madeByMerge = s->madeByMerge;

		const Vertex* v0 = getVertex(oldV0);
		const Vertex* v1 = getVertex(oldV1);
		if (v0 == nullptr || v1 == nullptr) {
			return kInvalidVertex;
		}
		const geometry::Vec2i64 p0 = v0->millimeters;
		const geometry::Vec2i64 p1 = v1->millimeters;

		// Re-scale openings into the half they fall in before the segment dies.
		// t < splitParam -> first half (v0..mid), rescaled t/splitParam.
		// t >= splitParam -> second half (mid..v1), rescaled (t-sp)/(1-sp).
		const float splitParam = splitParamFloat(at, p0, p1);

		// Allocate the midpoint vertex and the two replacement segments.
		const VertexId mid = findOrCreateVertex(structure, at);

		WallSegment first;
		first.id = nextSegmentId_++;
		first.structure = structure;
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
		first.madeByMerge = madeByMerge;

		WallSegment second;
		second.id = nextSegmentId_++;
		second.structure = structure;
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
		second.madeByMerge = madeByMerge;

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
		const world::Frame&		 drawnIn,
		const geometry::Vec2i64& start,
		const geometry::Vec2i64& finish,
		std::string				 material,
		std::string				 thicknessPreset,
		FoundationId			 host,
		std::uint64_t			 placementOrder
	) {
		if (start == finish) {
			return {SegmentStatus::ZeroLength, kInvalidSegment};
		}
		const Foundation* hostFoundation = find(host);
		if (host != kInvalidFoundation && hostFoundation == nullptr) {
			return {SegmentStatus::UnknownHost, kInvalidSegment};
		}
		const geometry::Ring	   ends{start, finish};
		const std::optional<Berth> berth = hostFoundation != nullptr ? berthIn(hostFoundation->structure, drawnIn, ends) : berthNear(drawnIn, ends);
		if (!berth) {
			return {SegmentStatus::StructureTooLarge, kInvalidSegment};
		}
		const world::Frame&		frame = berth->frame;
		const geometry::Vec2i64 a = berth->region.outer.front();
		const geometry::Vec2i64 b = berth->region.outer.back();

		// X-crossing rejection (D4: no X-crossings in v1; draw across a wall and
		// you make two T-junctions, not a cross). A wall end resting on another
		// wall within the join tolerance meets it there (WallJoin.h), even when
		// the rounding leaves it a hair past the line, so only a crossing by more
		// than the tolerance trips this gate.
		for (const WallContact& contact : meetWalls(*this, frame, a, b)) {
			if (contact.meeting == WallMeeting::Crossing) {
				return {SegmentStatus::XCrossing, kInvalidSegment};
			}
		}

		// Break the new segment at every existing vertex resting on its interior
		// (a wall drawn through a junction or past a wall's end joins there).
		// Endpoints a/b on existing vertices are ordinary joins, not interior
		// breaks.
		std::vector<geometry::Vec2i64>		  breakPoints{a, b};
		std::map<geometry::Vec2i64, VertexId> standing;	 // the vertex already at a break point
		std::set<SegmentId>					  mayConnect; // the walls that can join two break points
		for (const Vertex& v : vertices_) {
			if (v.structure != berth->structure) {
				continue;
			}
			const bool inside = restsOnWallInterior(v.millimeters, a, b);
			if (inside) {
				breakPoints.push_back(v.millimeters);
			}
			if (inside || v.millimeters == a || v.millimeters == b) {
				standing.emplace(v.millimeters, v.id);
				mayConnect.insert(v.segments.begin(), v.segments.end());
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
		// interior. Build that post-split adjacency set from positions alone, of the
		// walls that end or are split at a break point: no other can join two.
		// The wall a break point lands on the interior of, which the mutation
		// phase splits there (WallJoin.h's wallUnderEnd; none for a vertex). A wall of
		// another structure is never split: two that touch are one already.
		const auto splitUnder = [&](const geometry::Vec2i64& p) {
			const SegmentId	   under = wallUnderEnd(*this, frame, p);
			const WallSegment* wall = getSegment(under);
			return wall != nullptr && wall->structure == berth->structure ? under : kInvalidSegment;
		};
		std::vector<std::pair<SegmentId, geometry::Vec2i64>> splits;
		for (const geometry::Vec2i64& p : breakPoints) {
			if (standing.contains(p)) {
				continue;
			}
			if (const SegmentId under = splitUnder(p); under != kInvalidSegment) {
				splits.emplace_back(under, p);
				mayConnect.insert(under);
			}
		}

		const auto spanBetween = [](const geometry::Vec2i64& from, const geometry::Vec2i64& to) { return std::pair(std::min(from, to), std::max(from, to)); };
		std::set<std::pair<geometry::Vec2i64, geometry::Vec2i64>> connected;
		for (const SegmentId id : mayConnect) {
			const WallSegment*		s = getSegment(id);
			const geometry::Vec2i64 s0 = getVertex(s->v0)->millimeters;
			const geometry::Vec2i64 s1 = getVertex(s->v1)->millimeters;

			// This segment's interior split points, ordered along s0->s1, then the
			// resulting halves.
			std::vector<geometry::Vec2i64> nodes{s0};
			for (const auto& [under, p] : splits) {
				if (under == id) {
					nodes.push_back(p);
				}
			}
			nodes.push_back(s1);
			std::sort(nodes.begin(), nodes.end(), [&](const geometry::Vec2i64& p, const geometry::Vec2i64& q) {
				return paramAlong(p, s0, s1) < paramAlong(q, s0, s1);
			});
			for (std::size_t i = 0; i + 1 < nodes.size(); ++i) {
				connected.insert(spanBetween(nodes[i], nodes[i + 1]));
			}
		}

		bool anyCreated = false;
		bool anyDuplicate = false;
		for (std::size_t i = 0; i + 1 < breakPoints.size(); ++i) {
			const geometry::Vec2i64& u = breakPoints[i];
			const geometry::Vec2i64& w = breakPoints[i + 1];
			if (u == w) {
				continue;
			}
			if (connected.contains(spanBetween(u, w))) {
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
		const StructureId	   structure = settle(*berth);
		std::vector<SegmentId> created;
		std::vector<VertexId>  chainVertices;
		chainVertices.reserve(breakPoints.size());
		for (const geometry::Vec2i64& p : breakPoints) {
			if (const auto existing = standing.find(p); existing != standing.end()) {
				chainVertices.push_back(existing->second);
				continue;
			}
			// Asked again of the graph as it is now: a host split at an earlier
			// break point has been replaced by its halves.
			const SegmentId hostSegment = splitUnder(p);
			if (hostSegment != kInvalidSegment) {
				chainVertices.push_back(splitSegmentAt(hostSegment, p, created));
			} else {
				chainVertices.push_back(findOrCreateVertex(structure, p));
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
			segment.structure = structure;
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

		piecesChanged();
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
		pruneStructures();
		piecesChanged();
		return true;
	}

	SegmentId ConstructionWorld::segmentAt(const world::WorldPoint& point, std::int64_t pickRadiusMm) const {
		SegmentId hit = kInvalidSegment;
		for (const WallSegment& s : segments_) {
			const std::optional<geometry::Vec2i64> local = inFrame(structureFrame(s.structure), point);
			const Vertex*						   v0 = getVertex(s.v0);
			const Vertex*						   v1 = getVertex(s.v1);
			if (!local || v0 == nullptr || v1 == nullptr) {
				continue;
			}
			if (geometry::withinDistanceOfSegment(*local, v0->millimeters, v1->millimeters, pickRadiusMm)) {
				// segments_ is in ascending-id order, so the last match is the
				// highest id: the documented tie-break (matches foundationAt).
				hit = s.id;
			}
		}
		return hit;
	}

	VertexId ConstructionWorld::vertexAt(const world::WorldPoint& point) const {
		for (const Vertex& v : vertices_) {
			if (v.point == point) {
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

	bool ConstructionWorld::setDoorSetting(OpeningId id, DoorSetting setting) {
		Opening* opening = findOpening(id);
		if (opening == nullptr || !isDoor(*opening)) {
			return false;
		}
		if (opening->setting != setting) {
			opening->setting = setting;
			++doorSettingVersion_;
		}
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
		const auto it = std::ranges::lower_bound(segments_, id, {}, &WallSegment::id);
		return it != segments_.end() && it->id == id ? &*it : nullptr;
	}

	Vertex* ConstructionWorld::findVertex(VertexId id) {
		const auto it = std::ranges::lower_bound(vertices_, id, {}, &Vertex::id);
		return it != vertices_.end() && it->id == id ? &*it : nullptr;
	}

	const std::vector<StructureGroup>& ConstructionWorld::structures() const {
		if (!groupsRead_ || groupsVersion_ != version_) {
			groups_.clear();
			for (const Structure& structure : structures_) {
				groups_.push_back({.id = structure.id, .frame = structure.frame, .foundations = {}, .walls = {}, .removals = {}});
			}
			const auto groupOf = [this](StructureId id) -> StructureGroup& { return *std::ranges::lower_bound(groups_, id, {}, &StructureGroup::id); };
			for (const Foundation& foundation : foundations_) {
				groupOf(foundation.structure).foundations.push_back(foundation.id);
			}
			for (const WallSegment& wall : segments_) {
				groupOf(wall.structure).walls.push_back(wall.id);
			}
			for (const FloorRemoval& removal : removals_) {
				groupOf(removal.structure).removals.push_back(removal.id);
			}
			groupsVersion_ = version_;
			groupsRead_ = true;
		}
		return groups_;
	}

	const world::Frame& ConstructionWorld::structureFrame(StructureId id) const {
		const auto it = std::ranges::lower_bound(structures_, id, {}, &Structure::id);
		assert(it != structures_.end() && it->id == id && "a piece's structure is in the store");
		return it->frame;
	}

	world::Frame ConstructionWorld::frameAt(const world::WorldPoint& point) const {
		if (const Foundation* under = find(lowestFoundationAt(point))) {
			return structureFrame(under->structure);
		}
		const world::Frame		   frame = world::Frame::at(point);
		const std::optional<Berth> berth = berthNear(frame, geometry::Ring{frame.millimeters(point)});
		return berth ? berth->frame : frame;
	}

	const StructureGroup* ConstructionWorld::structureOfFoundation(FoundationId id) const {
		const auto& groups = structures();
		const auto	it = std::ranges::find_if(groups, [id](const StructureGroup& group) { return group.holdsFoundation(id); });
		return it == groups.end() ? nullptr : &*it;
	}

	const StructureGroup* ConstructionWorld::structureOfWall(SegmentId id) const {
		const auto& groups = structures();
		const auto	it = std::ranges::find_if(groups, [id](const StructureGroup& group) { return group.holdsWall(id); });
		return it == groups.end() ? nullptr : &*it;
	}

	const StructureGroup* ConstructionWorld::structureOfRemoval(RemovalId id) const {
		const auto& groups = structures();
		const auto	it = std::ranges::find_if(groups, [id](const StructureGroup& group) { return group.holdsRemoval(id); });
		return it == groups.end() ? nullptr : &*it;
	}

	void ConstructionWorld::piecesChanged() {
		++version_;
		++piecesVersion_;
	}

	void ConstructionWorld::refreshFoundationBoxes() const {
		if (foundationBoxesRead_ && foundationBoxesVersion_ == version_) {
			return;
		}
		foundationBoxes_.clear();
		for (std::size_t index = 0; index < foundations_.size(); ++index) {
			const Foundation& foundation = foundations_[index];
			const geometry::Vec2i64 first = foundation.ringMillimeters.front();
			FoundationBox			box{
				.frame = structureFrame(foundation.structure),
				.lowCorner = first,
				.highCorner = first,
				.index = index,
				.built = foundation.state == FoundationState::Built
			};
			for (const geometry::Vec2i64& corner : foundation.ringMillimeters) {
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

	void ConstructionWorld::refreshPieceRounds() const {
		if (pieceRoundsVersion_ == piecesVersion_) {
			return;
		}
		pieceRounds_.clear();
		std::vector<PieceRound> pieces = roundsOfPieces();
		if (!pieces.empty()) {
			holdRounds(pieces);
		}
		pieceRoundsVersion_ = piecesVersion_;
	}

	std::vector<ConstructionWorld::PieceRound> ConstructionWorld::roundsOfPieces() const {
		// More than frames of one place differ by, in how far apart they read two points.
		constexpr double kSpareMeters = 0.1;
		const auto		 roundOf = [this](StructureId structure, const geometry::Vec2i64& low, const geometry::Vec2i64& high, std::size_t piece) {
			  const geometry::Vec2i64 middle{std::midpoint(low.x, high.x), std::midpoint(low.y, high.y)};
			  const geometry::Vec2i64 half = high - middle;
			  const geometry::Vec2i64 otherHalf = middle - low;
			  const double			  across = static_cast<double>(std::max(half.x, otherHalf.x));
			  const double			  down = static_cast<double>(std::max(half.y, otherHalf.y));
			  return PieceRound{
					  .middle = structureFrame(structure).point(middle),
					  .radiusMeters = std::sqrt(across * across + down * down) / static_cast<double>(geometry::kMillimetersPerMeter) + kSpareMeters,
					  .piece = piece,
					  .structure = structure
			  };
		};
		refreshFoundationBoxes();
		std::vector<PieceRound> rounds;
		for (const FoundationBox& box : foundationBoxes_) {
			rounds.push_back(roundOf(foundations_[box.index].structure, box.lowCorner, box.highCorner, box.index));
		}
		// A foundation's walls mostly follow one another.
		const Foundation*		host = nullptr;
		std::vector<InsideEdge> insideHost;
		for (std::size_t index = 0; index < segments_.size(); ++index) {
			const WallSegment& wall = segments_[index];
			const Vertex*	   start = getVertex(wall.v0);
			const Vertex*	   end = getVertex(wall.v1);
			if (start == nullptr || end == nullptr) {
				continue;
			}
			if (host == nullptr || host->id != wall.hostFoundation) {
				host = find(wall.hostFoundation);
				insideHost = host != nullptr ? insideHullOf(host->ringMillimeters) : std::vector<InsideEdge>{};
			}
			if (host != nullptr && host->structure == wall.structure) {
				if (insideAll(insideHost, start->millimeters) && insideAll(insideHost, end->millimeters)) {
					continue;
				}
			}
			const geometry::Vec2i64 low{std::min(start->millimeters.x, end->millimeters.x), std::min(start->millimeters.y, end->millimeters.y)};
			const geometry::Vec2i64 high{std::max(start->millimeters.x, end->millimeters.x), std::max(start->millimeters.y, end->millimeters.y)};
			rounds.push_back(roundOf(wall.structure, low, high, foundations_.size() + index));
		}
		return rounds;
	}

	void ConstructionWorld::holdRounds(std::span<PieceRound> pieces) const {
		const std::size_t at = pieceRounds_.size();
		pieceRounds_.push_back(pieces.front());
		if (pieces.size() > 1) {
			// Pieces may be on both sides of the planet, so they are parted by their places and not by offsets.
			const auto placeOf = [](const PieceRound& piece) {
				const geometry::globe::Place place = piece.middle.place();
				return glm::dvec3(place.x, place.y, place.z);
			};
			glm::dvec3 low = placeOf(pieces.front());
			glm::dvec3 high = low;
			for (const PieceRound& piece : pieces) {
				low = glm::min(low, placeOf(piece));
				high = glm::max(high, placeOf(piece));
			}
			const glm::dvec3		between = (low + high) / 2.0;
			constexpr double		kNoDirection = 1.0; // millimetres from the planet's centre
			const world::WorldPoint middle = glm::length(between) > kNoDirection
												 ? geometry::globe::placeToward(world::WorldGrid::active().planet(), between)
												 : pieces.front().middle.place();
			PieceRound whole{.middle = middle, .structure = pieces.front().structure};
			for (const PieceRound& piece : pieces) {
				if (piece.structure != whole.structure) {
					whole.structure = kInvalidStructure;
				}
				whole.radiusMeters = std::max(whole.radiusMeters, world::distanceMeters(whole.middle, piece.middle) + piece.radiusMeters);
			}
			pieceRounds_[at] = whole;

			const glm::dvec3  across = high - low;
			const int		  axis = across.x >= across.y && across.x >= across.z ? 0 : (across.y >= across.z ? 1 : 2);
			const std::size_t half = pieces.size() / 2;
			std::ranges::nth_element(pieces, pieces.begin() + static_cast<std::ptrdiff_t>(half), {}, [&](const PieceRound& piece) { return placeOf(piece)[axis]; });
			holdRounds(pieces.first(half));
			holdRounds(pieces.subspan(half));
		}
		pieceRounds_[at].next = pieceRounds_.size();
	}

	template <typename Visit>
	void ConstructionWorld::visitRoundsNear(const world::WorldPoint& point, double meters, const Visit& visit) const {
		refreshPieceRounds();
		for (std::size_t at = 0; at < pieceRounds_.size();) {
			const PieceRound& round = pieceRounds_[at];
			at = round.next;
			if (world::distanceMeters(point, round.middle) > round.radiusMeters + meters) {
				continue;
			}
			const Onward onward = visit(round);
			if (onward == Onward::Stop) {
				return;
			}
			if (onward == Onward::Into) {
				at = static_cast<std::size_t>(&round - pieceRounds_.data()) + 1;
			}
		}
	}

	void ConstructionWorld::visitPiecesNear(const world::WorldPoint& point, double meters, const PieceVisitor& visit) const {
		visitRoundsNear(point, meters, [&](const PieceRound& round) {
			if (round.piece == PieceRound::kSeveral) {
				return Onward::Into;
			}
			const bool done = round.piece < foundations_.size() ? visit(&foundations_[round.piece], nullptr)
																: visit(nullptr, &segments_[round.piece - foundations_.size()]);
			return done ? Onward::Stop : Onward::Past;
		});
	}

	std::vector<StructureId> ConstructionWorld::structuresAbout(const world::WorldPoint& point, double meters) const {
		std::vector<StructureId> about;
		visitRoundsNear(point, meters, [&about](const PieceRound& round) {
			if (round.structure == kInvalidStructure) {
				return Onward::Into;
			}
			about.push_back(round.structure);
			return Onward::Past;
		});
		std::ranges::sort(about);
		const auto repeats = std::ranges::unique(about);
		about.erase(repeats.begin(), repeats.end());
		return about;
	}

	const ConstructionWorld::FoundationBox* ConstructionWorld::topmostFoundationAt(const world::WorldPoint& point, bool builtOnly) const {
		// Inside or on the outline counts. foundations_ is in ascending id order, so the last in it is the highest
		// id: the documented tie-break for the shared-edge adjacency case.
		// The point is lifted into each outline's own frame, never the outline into the point's (world-coordinates.md
		// section 4).
		refreshFoundationBoxes();
		const FoundationBox* hit = nullptr;
		visitRoundsNear(point, 0.0, [&](const PieceRound& round) {
			if (round.piece == PieceRound::kSeveral) {
				return Onward::Into;
			}
			if (round.piece >= foundationBoxes_.size() || (hit != nullptr && round.piece < hit->index)) {
				return Onward::Past;
			}
			const FoundationBox& box = foundationBoxes_[round.piece];
			if ((builtOnly && !box.built) || !box.frame.reaches(point)) {
				return Onward::Past;
			}
			const geometry::Vec2i64 local = box.frame.millimeters(point);
			if (local.x < box.lowCorner.x || local.y < box.lowCorner.y || local.x > box.highCorner.x || local.y > box.highCorner.y) {
				return Onward::Past;
			}
			if (geometry::pointInRegion(local, foundations_[box.index].region()) != geometry::PointInPolygon::Outside) {
				hit = &box;
			}
			return Onward::Past;
		});
		return hit;
	}

	FoundationId ConstructionWorld::foundationAt(const world::WorldPoint& point) const {
		const FoundationBox* hit = topmostFoundationAt(point, false);
		return hit != nullptr ? foundations_[hit->index].id : kInvalidFoundation;
	}

	std::optional<float> ConstructionWorld::floorSpeedModifierAt(const world::WorldPoint& point) const {
		const FoundationBox* hit = topmostFoundationAt(point, true);
		return hit != nullptr ? std::optional<float>(hit->speedModifier) : std::nullopt;
	}

	namespace {

		bool onOutline(const ConstructionWorld& world, const Foundation& foundation, const world::WorldPoint& point) {
			const std::optional<geometry::Vec2i64> local = inFrame(world.structureFrame(foundation.structure), point);
			return local && geometry::pointInRegion(*local, foundation.region()) != geometry::PointInPolygon::Outside;
		}

	} // namespace

	bool ConstructionWorld::isOnFoundation(FoundationId id, const world::WorldPoint& point) const {
		const Foundation* foundation = find(id);
		return foundation != nullptr && onOutline(*this, *foundation, point);
	}

	FoundationId ConstructionWorld::lowestFoundationAt(const world::WorldPoint& point) const {
		FoundationId lowest = kInvalidFoundation;
		visitPiecesNear(point, 0.0, [&](const Foundation* foundation, const WallSegment* /*wall*/) {
			if (foundation != nullptr && (lowest == kInvalidFoundation || foundation->id < lowest) && onOutline(*this, *foundation, point)) {
				lowest = foundation->id;
			}
			return false;
		});
		return lowest;
	}

	std::vector<FoundationId> ConstructionWorld::foundationsAt(const world::WorldPoint& point) const {
		std::vector<FoundationId> on;
		for (const Foundation& foundation : foundations_) {
			if (onOutline(*this, foundation, point)) {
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
		return static_cast<float>(geometry::regionAreaSquareMeters(foundation->region()));
	}

	float ConstructionWorld::removalAreaSquareMeters(RemovalId id) const {
		const FloorRemoval* removal = getRemoval(id);
		if (removal == nullptr) {
			return 0.0F;
		}
		return static_cast<float>(geometry::regionAreaSquareMeters(removal->pieceRegion()));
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
		const auto it = std::ranges::lower_bound(foundations_, id, {}, &Foundation::id);
		return it != foundations_.end() && it->id == id ? &*it : nullptr;
	}

	const Foundation* ConstructionWorld::find(FoundationId id) const {
		const auto it = std::ranges::lower_bound(foundations_, id, {}, &Foundation::id);
		return it != foundations_.end() && it->id == id ? &*it : nullptr;
	}

} // namespace construction
