#include "DrawnShadows.h"

#include <glm/geometric.hpp>

#include <world/camera/GroundTurn.h>

#include <algorithm>
#include <cmath>
#include <limits>

namespace worldview {

	namespace {

		// A band and a fin reach this far past the bright shape's farthest point from the apex.
		constexpr double kBandPastBrightMm = 1000.0;
		// What a ring never built is taken to cost, in pieces a body, against the budget a frame.
		constexpr std::size_t kDueBodyLeastPieces = 8;
		// How far a running ease's apex may lie off a face near a new build's corner to be taken up.
		constexpr double kEaseFaceSlackMm = 2.0;
		// How deep a notch a new build may take up an ease across, its corners' distance from the straight line to
		// the build's corner: half shadowEdgeWidthMm's start value (3.1). An apex can come farther off the wall
		// than this where the followed corner switched across a deeper notch between builds.
		constexpr double kEaseNotchMostMm = 600.0;
		// How far two builds' roundings of one body may put its centre or its diameter apart.
		constexpr double kSameBodyMm = 3.0;

		glm::dvec2 toDouble(const geometry::Vec2i64& point) {
			return {static_cast<double>(point.x), static_cast<double>(point.y)};
		}

		double distanceToSegment(glm::dvec2 point, glm::dvec2 from, glm::dvec2 to) {
			const glm::dvec2 along = to - from;
			const double	 length = glm::dot(along, along);
			const double	 share = length > 0.0 ? std::clamp(glm::dot(point - from, along) / length, 0.0, 1.0) : 0.0;
			return glm::length(point - (from + share * along));
		}

		bool onFace(glm::dvec2 apex, const vision::Face& face) {
			return distanceToSegment(apex, toDouble(face.from), toDouble(face.to)) <= kEaseFaceSlackMm;
		}

		// Whether `first` turns left into `second` at their shared corner: with the solid on the left of
		// the outline, a convex corner.
		bool convexBetween(const vision::Face& first, const vision::Face& second) {
			const glm::dvec2 into = toDouble(first.to) - toDouble(first.from);
			const glm::dvec2 onward = toDouble(second.to) - toDouble(second.from);
			return into.x * onward.y - into.y * onward.x > 0.0;
		}

		// Whether an ease may run from `apex` to `corner`: walking the outline's faces (vision::Face, a whole
		// straight side of it) from the corner, either way, `apex` is on one, and every corner passed before it
		// lies within kEaseNotchMostMm of the straight line between the two. A convex corner isn't measured where
		// `apex` is on the very next face, as past a rock's corner, where the line runs through the body. Round
		// an L's outer corner that line crosses the notch, and is let by too.
		bool onFaceNear(const vision::SightBody& body, std::uint32_t corner, glm::dvec2 apex) {
			const geometry::Vec2i64 point = body.edges[corner].a;
			const auto				reaches = [&](const vision::Face& meeting, bool onward) {
				 const vision::Face* face = &meeting;
				 for (std::size_t passed = 0; passed < body.faces.size(); ++passed) {
					 if (onFace(apex, *face)) {
						 return true;
					 }
					 const geometry::Vec2i64 bend = onward ? face->to : face->from;
					 const auto beyond = std::ranges::find(body.faces, bend, onward ? &vision::Face::from : &vision::Face::to);
					 if (beyond == body.faces.end()) {
						 return false;
					 }
					 const bool convex = onward ? convexBetween(*face, *beyond) : convexBetween(*beyond, *face);
					 if (distanceToSegment(toDouble(bend), apex, toDouble(point)) > kEaseNotchMostMm) {
						 return passed == 0 && convex && onFace(apex, *beyond);
					 }
					 face = &*beyond;
				 }
				 return false;
			};
			return std::ranges::any_of(body.faces, [&](const vision::Face& meeting) {
				return (meeting.from == point && reaches(meeting, true)) || (meeting.to == point && reaches(meeting, false));
			});
		}

	} // namespace

	void DrawnShadows::moveTo(const world::Frame& next) {
		const world::ViewTurn turn(eyeFrame.turnTo(next));
		const glm::dvec2	  offset = next.metersExact(eyeFrame.origin()) * static_cast<double>(geometry::kMillimetersPerMeter);
		const auto			  move = [&](glm::dvec2& point) {
			   point = turn.toView(point) + offset;
		};
		for (CornerEase& ease : eases) {
			move(ease.extent.centre);
			move(ease.apex);
			move(ease.from);
			move(ease.target);
		}
		move(stillAt);
		move(bandEye);
		for (auto& [key, extent] : knownBodies) {
			move(extent.centre);
		}
		for (Ring& ring : softRings) {
			move(ring.builtFrom);
			for (Member& member : ring.members) {
				move(member.extent.centre);
			}
			for (ValueTriangle& piece : ring.pieces) {
				for (glm::dvec2& point : piece.points) {
					move(point);
				}
			}
		}
		for (ValueTriangle& piece : bandTriangles) {
			for (glm::dvec2& point : piece.points) {
				move(point);
			}
		}
		move(hidden.eye);
		for (HidingFace& face : hidden.faces) {
			move(face.clockwise);
			move(face.counterClockwise);
			face.clockwiseRay = turn.toView(face.clockwiseRay);
			face.counterClockwiseRay = turn.toView(face.counterClockwiseRay);
		}
		for (EdgeDrawn& edge : edgesDrawn) {
			move(edge.band.apex);
			edge.band.ray = turn.toView(edge.band.ray);
		}
	}

	void DrawnShadows::takeUpEases(const ecs::VisionSystem::SightBodies& bodies) {
		const std::vector<CornerEase>& running = eases;
		std::vector<CornerEase>		   next;
		next.reserve(bodies.shadowEdges->size());
		// Each new edge takes up a running ease of the same body and lit side whose apex, or the corner it
		// eases to, is near the new corner (onFaceNear). A wall body's id names it only until the walls
		// change or a door opens or shuts, so where it is and how large say the body is the same, and the faces say the ease
		// is this edge's and not a far corner's. Of several, one easing to this very corner, the farthest
		// from it first, since its band covers the nearer ones'; else the nearest. Two edges may take the
		// same one, as where both ends of a bent wall come to show and only one did.
		for (const vision::ShadowEdge& edge : *bodies.shadowEdges) {
			const vision::SightBody& body = (*bodies.bodies)[edge.body];
			const glm::dvec2		 corner = toDouble(body.edges[edge.corner].a);
			const Extent			 extent = extentOf(body);
			CornerEase&				 taken = next.emplace_back(CornerEase{.source = body.source, .extent = extent, .litTurn = edge.litTurn});
			double					 best = std::numeric_limits<double>::infinity();
			for (const CornerEase& ease : running) {
				if (!ease.started || ease.source != body.source || !isSame(ease.extent, extent) || ease.litTurn != edge.litTurn ||
					!(onFaceNear(body, edge.corner, ease.apex) || onFaceNear(body, edge.corner, ease.target))) {
					continue;
				}
				const double distance = glm::length(ease.apex - corner);
				const bool	 easesHere =
					glm::length(ease.target - corner) <= kEaseFaceSlackMm && onFaceNear(body, edge.corner, ease.from);
				const double rank = easesHere ? -distance : distance;
				if (rank < best) {
					best = rank;
					taken = ease;
					taken.extent = extent;
				}
			}
		}
		eases = std::move(next);
	}

	std::uint64_t DrawnShadows::keyOf(const vision::SightBody& body) {
		return (body.source == vision::SightBody::Source::Wall ? std::uint64_t{1} << 63U : 0U) | body.id;
	}

	DrawnShadows::Extent DrawnShadows::extentOf(const vision::SightBody& body) {
		return {.centre = toDouble(body.centre), .diameter = static_cast<double>(body.diameterMm)};
	}

	bool DrawnShadows::isSame(const Extent& first, const Extent& second) {
		return glm::length(first.centre - second.centre) <= kSameBodyMm && std::abs(first.diameter - second.diameter) <= kSameBodyMm;
	}

	double DrawnShadows::distanceOf(const vision::SightBody& body, glm::dvec2 eyeMm) {
		return std::max(0.0, glm::length(toDouble(body.centre) - eyeMm) - static_cast<double>(body.diameterMm) / 2.0);
	}

	double DrawnShadows::nearestOf(std::size_t ring) {
		return std::max(kSoftRingStartMm[ring] * (1.0 - kSoftRingOverlap), kSoftRingLeastDistanceMm);
	}

	std::uint32_t DrawnShadows::ringsAt(double distanceMm) {
		std::uint32_t rings = 0;
		for (std::size_t ring = 0; ring < kSoftRings; ++ring) {
			const double low = kSoftRingStartMm[ring] * (1.0 - kSoftRingOverlap);
			const double high =
				ring + 1 < kSoftRings ? kSoftRingStartMm[ring + 1] * (1.0 + kSoftRingOverlap) : std::numeric_limits<double>::infinity();
			if (distanceMm >= low && distanceMm < high) {
				rings |= 1U << ring;
			}
		}
		return rings;
	}

	void DrawnShadows::findHiding(const ecs::VisionSystem::SightBodies& bodies, double brightReachMm) {
		hidden.eye = frameEye;
		hidden.faces.clear();
		for (const vision::SightBody& body : *bodies.bodies) {
			if (body.kind == vision::BodyKind::Opaque) {
				appendHidingFaces(body, frameEye, hidden.faces);
			}
		}
		std::erase_if(hidden.faces, [&](const HidingFace& face) {
			return distanceToSegment(frameEye, face.clockwise, face.counterClockwise) > brightReachMm;
		});
	}

	bool DrawnShadows::buildBands(const ecs::VisionSystem::SightBodies& bodies, double reachLimit, bool force) {
		const double easeMm = static_cast<double>(frameTunables.shadowCornerEaseMm);
		// Standing still nothing a band draws moves: his walk is what eases an apex.
		const bool changing = force || frameWalkedMm > 0.0 || !bandsBuilt || frameEye != bandEye || !(frameTunables == bandTunables);
		if (!changing) {
			return false;
		}
		bandsBuilt = true;
		bandEye = frameEye;
		bandTunables = frameTunables;
		const double widening = std::max(static_cast<double>(bodies.leadMm), glm::length(frameEye));
		double		 brightReachMm = 0.0;
		for (const geometry::Vec2i64& point : frameBright) {
			brightReachMm = std::max(brightReachMm, glm::length(toDouble(point) - frameEye));
		}
		findHiding(bodies, brightReachMm);
		if (hidden.faces.empty() && bodies.shadowEdges->empty() && bandTriangles.empty()) {
			return false;
		}
		bandTriangles.clear();
		edgesDrawn.clear();
		for (std::size_t index = 0; index < bodies.shadowEdges->size(); ++index) {
			const vision::ShadowEdge& edge = (*bodies.shadowEdges)[index];
			const vision::SightBody&  body = (*bodies.bodies)[edge.body];
			CornerEase&				  ease = eases[index];
			const std::uint32_t		  followed = followedCorner(body, edge.corner, edge.litTurn, frameEye);
			const glm::dvec2		  target = toDouble(body.edges[followed].a);
			if (!ease.started) {
				ease.started = true;
				ease.apex = target;
				ease.from = target;
				ease.target = target;
				ease.walkedMm = easeMm;
			} else if (glm::length(target - ease.target) <= kEaseFaceSlackMm) {
				ease.target = target; // the same corner, as this build rounds it
			} else {
				ease.from = ease.apex;
				ease.target = target;
				ease.walkedMm = 0.0;
			}
			const double eased = std::min(1.0, ease.walkedMm / easeMm);
			ease.apex = ease.from + eased * (ease.target - ease.from);
			if (glm::length(ease.apex - frameEye) > reachLimit) {
				continue;
			}
			const ShadowBand band = shadowBandAt(frameEye, ease.apex, edge.litTurn, widening, frameTunables);
			appendShadowBand(band, band.cornerDistance + brightReachMm + kBandPastBrightMm, bandTriangles);
			edgesDrawn.push_back(
				{.body = edge.body,
				 .bodyId = body.id,
				 .diameterMm = body.diameterMm,
				 .buildCorner = edge.corner,
				 .followedCorner = followed,
				 .band = band,
				 .ease = eased}
			);
		}
		appendHiddenGround(hidden, brightReachMm + kBandPastBrightMm, bandTriangles);
		return true;
	}

	namespace {

		// Whether a soft body `distanceMm` off can draw anything: within `reachLimit`, and its triangle, at
		// most its diameter wide and diameter x distance / (ray - diameter) long, a pixel or more on screen.
		bool softBodyShows(
			const vision::SightBody&	 body,
			double						 distanceMm,
			double						 reachLimit,
			double						 pixelsPerMm,
			const vision::SightTunables& tunables
		) {
			if (distanceMm > reachLimit) {
				return false;
			}
			const double diameter = static_cast<double>(body.diameterMm);
			const double ray = static_cast<double>(tunables.softShadowRayWidthMm);
			const double length = diameter < ray ? (distanceMm + diameter) * diameter / (ray - diameter) : 0.0;
			return (diameter + length) * pixelsPerMm >= 1.0;
		}

	} // namespace

	std::uint32_t DrawnShadows::ringsChangedBy(const ecs::VisionSystem::SightBodies& bodies) {
		buildBodies.clear();
		std::uint32_t changed = 0;
		// A body new to his build, or reshaped under the same key, that already lies inside his bright
		// shape less the feather: one walking brings into reach is past the rim and waits for its ring.
		const double showsWithin = frameReachLimit - static_cast<double>(frameTunables.sightFeatherMm);
		for (const vision::SightBody& body : *bodies.bodies) {
			if (body.kind != vision::BodyKind::Soft) {
				continue;
			}
			const std::uint64_t key = keyOf(body);
			const Extent		extent = extentOf(body);
			buildBodies.emplace(key, extent);
			const auto known = knownBodies.find(key);
			if (known == knownBodies.end() || !isSame(known->second, extent)) {
				const double distance = distanceOf(body, frameEye);
				if (distance <= showsWithin) {
					changed |= ringsAt(distance);
				}
			}
		}
		// A member dropped or reshaped; its arrival changed while he stands.
		std::unordered_map<std::uint64_t, std::int64_t> arrivals;
		for (const vision::SightBody& body : *bodies.bodies) {
			if (body.kind == vision::BodyKind::Soft) {
				arrivals.emplace(keyOf(body), body.arrival);
			}
		}
		for (std::size_t ring = 0; ring < kSoftRings; ++ring) {
			for (const Member& member : softRings[ring].members) {
				const auto now = buildBodies.find(member.key);
				if (now == buildBodies.end() || !isSame(now->second, member.extent) ||
					(stillSeconds > 0.0 && arrivals.at(member.key) != member.arrival)) {
					changed |= 1U << ring;
					break;
				}
			}
		}
		std::swap(knownBodies, buildBodies);
		return changed;
	}

	void DrawnShadows::update(
		const ecs::VisionSystem::SightBodies& bodies,
		std::uint64_t						  buildRevision,
		const geometry::Vec2i64&			  eyeMm,
		double								  walkedMm,
		bool								  movedUnseen,
		double								  seconds,
		std::span<const geometry::Vec2i64>	  bright,
		double								  brightReachMm,
		double								  pixelsPerMm,
		const vision::SightTunables&		  tunables,
		std::uint64_t						  frame
	) {
		frameCounts = Counts{};
		if (built && *bodies.eye != eyeFrame) {
			moveTo(*bodies.eye);
		}
		eyeFrame = *bodies.eye;
		const bool newBuild = !built || buildRevision != lastBuild;
		frameBodies = bodies;
		frameEye = toDouble(eyeMm);
		frameBright = bright;
		framePixelsPerMm = pixelsPerMm;
		frameTunables = tunables;
		frameWalkedMm = walkedMm;
		frameReachLimit = std::min(static_cast<double>(std::min(tunables.drawnShadowReachMm, bodies.reachMm)), brightReachMm);
		// A whole ease's walk in one frame, a teleport, or a move he was not drawn for: no apex carries over from
		// where he was, on this build's edges or into the next build, which may come frames later.
		const bool jumped = movedUnseen || walkedMm >= static_cast<double>(tunables.shadowCornerEaseMm);
		jumpedSinceBuild = jumpedSinceBuild || jumped;
		const bool startAgain = jumped || (newBuild && jumpedSinceBuild);
		for (CornerEase& ease : eases) {
			ease.walkedMm += walkedMm;
			ease.started = ease.started && !startAgain;
		}
		jumpedSinceBuild = jumpedSinceBuild && !newBuild;
		// He has stopped once he has stayed within kStillMm of where the window began for kStillSeconds,
		// once each stop; moving past it starts the window again.
		if (glm::length(frameEye - stillAt) > kStillMm) {
			stillAt = frameEye;
			stillSeconds = 0.0;
			stopBuilt = false;
		} else {
			stillSeconds += seconds;
		}
		const bool stopped = !stopBuilt && stillSeconds >= kStillSeconds;
		stopBuilt = stopBuilt || stopped;
		std::uint32_t due = 0;
		if (newBuild) {
			takeUpEases(frameBodies);
			lastBuild = buildRevision;
			due |= ringsChangedBy(frameBodies);
		}
		built = true;
		frameCounts.bandsRebuilt = buildBands(frameBodies, frameReachLimit, newBuild);

		const bool retuned = !(tunables == softTunables);
		if (retuned || pixelsPerMm != lookedPixelsPerMm) {
			due = (1U << kSoftRings) - 1U;
		} else if (frameReachLimit != lookedReachLimit) {
			// His reach follows his bright rim, which moves on most frames he walks in forest: only the rings
			// holding a body it takes in or leaves out fall due.
			const double nearer = std::min(frameReachLimit, lookedReachLimit);
			const double farther = std::max(frameReachLimit, lookedReachLimit);
			for (const vision::SightBody& body : *frameBodies.bodies) {
				if (body.kind == vision::BodyKind::Soft) {
					const double distance = distanceOf(body, frameEye);
					if (distance > nearer && distance <= farther) {
						due |= ringsAt(distance);
					}
				}
			}
		}
		softTunables = tunables;
		lookedPixelsPerMm = pixelsPerMm;
		lookedReachLimit = frameReachLimit;
		const double fraction = static_cast<double>(tunables.softShadowRebuildPercent) / 100.0;
		for (std::size_t index = 0; index < kSoftRings; ++index) {
			Ring&		 ring = softRings[index];
			const double cadence = fraction * nearestOf(index);
			const bool	 isDue = (due & (1U << index)) != 0U || !ring.built || (stopped && ring.builtFrom != frameEye) ||
							   (walkedMm > 0.0 && glm::length(frameEye - ring.builtFrom) > cadence);
			if (isDue && ring.dueSince == 0) {
				ring.dueSince = frame;
			}
		}
	}

	void DrawnShadows::appendDue(std::vector<Due>& out) const {
		for (std::size_t index = 0; index < kSoftRings; ++index) {
			const Ring& ring = softRings[index];
			if (ring.dueSince == 0) {
				continue;
			}
			// A ring never built is taken at its bodies now, kDueBodyLeastPieces a body.
			std::size_t bodies = ring.members.size();
			if (!ring.built) {
				bodies = static_cast<std::size_t>(std::ranges::count_if(*frameBodies.bodies, [&](const vision::SightBody& body) {
					return body.kind == vision::BodyKind::Soft && (ringsAt(distanceOf(body, frameEye)) & (1U << index)) != 0U;
				}));
			}
			const double turn = ring.built ? glm::length(frameEye - ring.builtFrom) / nearestOf(index) : 1.0;
			out.push_back(
				{.since = ring.dueSince, .turn = turn, .ring = index, .pieces = std::max(ring.pieces.size(), bodies * kDueBodyLeastPieces)}
			);
		}
	}

	std::size_t DrawnShadows::build(std::size_t index) {
		Ring& ring = softRings[index];
		ring.pieces.clear();
		ring.drawn.clear();
		ring.members.clear();
		std::swap(ring.memberKeys, heldKeys);
		ring.memberKeys.clear();
		for (const vision::SightBody& body : *frameBodies.bodies) {
			if (body.kind != vision::BodyKind::Soft) {
				continue;
			}
			// One distance decides the ring, the reach, and the pixel: a body that shows is built, and one
			// that does not is a member all the same, so its ring's cadence brings it in when it does.
			// A body that has left this ring's band stays in it until a ring whose band now holds it has
			// been built with it, so a starved queue never leaves a body in no ring.
			const double		distance = distanceOf(body, frameEye);
			const std::uint32_t owners = ringsAt(distance);
			const std::uint64_t key = keyOf(body);
			if ((owners & (1U << index)) == 0U) {
				bool held = heldKeys.contains(key);
				for (std::size_t other = 0; held && other < kSoftRings; ++other) {
					held = (owners & (1U << other)) == 0U || !softRings[other].memberKeys.contains(key);
				}
				if (!held) {
					continue;
				}
			}
			ring.memberKeys.insert(key);
			ring.members.push_back({.key = key, .extent = extentOf(body), .arrival = body.arrival});
			if (!softBodyShows(body, distance, frameReachLimit, framePixelsPerMm, frameTunables)) {
				continue;
			}
			const std::size_t				before = ring.pieces.size();
			const std::optional<SoftShadow> shadow = appendSoftShadow(body, frameEye, frameTunables, frameBright, ring.pieces);
			if (shadow.has_value()) {
				const bool home =
					distance >= kSoftRingStartMm[index] && (index + 1 == kSoftRings || distance < kSoftRingStartMm[index + 1]);
				ring.drawn.push_back(
					{.bodyId = body.id,
					 .diameterMm = body.diameterMm,
					 .shadow = *shadow,
					 .pieces = ring.pieces.size() - before,
					 .home = home}
				);
			}
			++frameCounts.bodiesBuilt;
		}
		ring.builtFrom = frameEye;
		ring.built = true;
		ring.dueSince = 0;
		frameCounts.softChangedRings |= 1U << index;
		++frameCounts.ringsBuilt;
		return ring.pieces.size();
	}

	std::size_t DrawnShadows::softPieceCount() const {
		std::size_t count = 0;
		for (const Ring& ring : softRings) {
			count += ring.pieces.size();
		}
		return count;
	}

	std::size_t DrawnShadows::softBodyCount() const {
		std::size_t count = 0;
		for (const Ring& ring : softRings) {
			count += static_cast<std::size_t>(std::ranges::count_if(ring.drawn, [](const SoftDrawn& drawn) { return drawn.home; }));
		}
		return count;
	}

} // namespace worldview
