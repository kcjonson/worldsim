#include "KindMesh.h"
#include <globe/Spots.h>

#include <glm/common.hpp>

#include <algorithm>
#include <cassert>
#include <cstdlib>
#include <iterator>
#include <limits>
#include <numeric>
#include <span>
#include <stdexcept>
#include <tuple>

namespace geometry::globe {

	using nav::EdgeSource;
	using nav::FaceTags;
	using nav::kGroundToken;
	using nav::kNoRing;
	using nav::NavTriangle;
	using nav::RingId;

	namespace {

		constexpr std::int32_t kNone = -1;

		// Room for what a wall or a tree touches.
		constexpr std::size_t kUsuallyNear = 64;

		// cutLines' reach, and what boxes round their corners by.
		constexpr std::int64_t kReachMillimeters = kGatherMillimeters + 2;

		// What a changed line can change of another is this near it: it is cut along places a millimetre or two aside of it.
		constexpr double kChangedMillimeters = 4.0;

		// For a place on a side of the cube both ends of a line are on, how far along the line it is. It grows along the
		// line's chain, as each step of one goes the line's way on both of the side's axes or stays.
		class Progress {
		  public:
			Progress(const Place& from, const Place& to)
				: way(glm::sign(directionOf(to) - directionOf(from))) {}

			std::int64_t operator()(const Place& place) const { return way.x * place.x + way.y * place.y + way.z * place.z; }

		  private:
			glm::i64vec3 way;
		};

		// Whether a line lies in one side of the cube, so that it is cut in one piece.
		bool onOneSide(const Planet& planet, const Place& from, const Place& to) {
			const glm::i64vec3 first = directionOf(from);
			const glm::i64vec3 second = directionOf(to);
			for (int axis = 0; axis < 3; ++axis) {
				if (first[axis] == second[axis] && std::abs(first[axis]) == planet.radiusMillimeters()) {
					return true;
				}
			}
			return false;
		}

		int previous3(int at) {
			return at == 0 ? 2 : at - 1;
		}

		template <typename Value>
		void sortUnique(std::vector<Value>& values) {
			std::ranges::sort(values);
			values.erase(std::ranges::unique(values).begin(), values.end());
		}

		using Corners = std::array<Place, 3>;

		// Whether a link touches a triangle anywhere but where one of its ends is one of the triangle's corners.
		bool enters(const Corners& corners, const Place& from, const Place& to) {
			std::array<Side, 3> fromSides{};
			std::array<Side, 3> toSides{};
			for (std::size_t edge = 0; edge < 3; ++edge) {
				const Place& start = corners[edge];
				const Place& end = corners[(edge + 1) % 3];
				fromSides[edge] = sideOf(start, end, from);
				toSides[edge] = sideOf(start, end, to);
				if (fromSides[edge] == Side::Right && toSides[edge] == Side::Right) {
					return false;
				}
			}
			// From a corner, a link goes in when it leaves between the two edges there.
			for (std::size_t at = 0; at < 3; ++at) {
				const std::size_t before = (at + 2) % 3;
				if (corners[at] == from) {
					return toSides[at] != Side::Right && toSides[before] != Side::Right;
				}
				if (corners[at] == to) {
					return fromSides[at] != Side::Right && fromSides[before] != Side::Right;
				}
			}
			// Neither shape is wholly beyond an edge of the other.
			const Side first = sideOf(from, to, corners[0]);
			return first == Side::On || sideOf(from, to, corners[1]) != first || sideOf(from, to, corners[2]) != first;
		}

		// What nav::classifyCover reads of an outline.
		struct Ranked {
			std::int64_t			  provenance;
			std::int64_t			  opening;
			bool					  holeCapable;
			bool					  coverOnly;
			double					  area;
			const std::vector<Place>* corners;
		};

		bool ranksBefore(const Ranked& first, const Ranked& second) {
			return std::tie(first.area, first.provenance, first.opening, *first.corners) <
				   std::tie(second.area, second.provenance, second.opening, *second.corners);
		}

	} // namespace

	// One outline going, coming, or both.
	struct KindMesh::Change {
		RingId					  ring = kNoRing;
		std::optional<SpaceBox>	  goes = std::nullopt; // the box of the outline as it is
		std::optional<NavOutline> comes = std::nullopt;
		std::optional<SpaceBox>	  comesTo = std::nullopt;

		std::array<const std::optional<SpaceBox>*, 2> boxes() const { return {&goes, &comesTo}; }
	};

	// One hole: takes the triangles the changes touch out of the mesh and fills in new ones.
	class KindMesh::Patch {
	  public:
		Patch(KindMesh& mesh, PatchReport& report)
			: mesh(mesh),
			  work(*mesh.workspace),
			  report(report) {
			mesh.growWorkspace();
			hole.reserve(kUsuallyNear);
			nearby.reserve(kUsuallyNear);
			touched.reserve(kUsuallyNear);
			touchedSources.reserve(kUsuallyNear);
		}

		void run(std::span<Change* const> changes) {
			for (Change* change : changes) {
				if (change->goes) {
					retire(change->ring);
				}
			}
			for (const Change* change : changes) {
				if (change->comes) {
					noteEdits(change->comes->ring);
				}
			}
			for (Change* change : changes) {
				if (change->comes) {
					enroll(change->ring, std::move(*change->comes));
				}
			}
			std::ranges::sort(come);
			cut();
			readGround();
			openHole();
			fill();
			findRegions();
			splice();
			forget();
			if (changedBox) {
				report.changedGround.push_back(*changedBox);
			}
		}

	  private:
		struct Touched {
			std::int32_t link;
			std::size_t	 firstSource; // in `touchedSources`
			std::size_t	 sourceCount;
			bool		 groundLeft;
			bool		 groundRight;
			bool		 detailedLeft;
			bool		 detailedRight;
			bool		 fixed;
			bool		 changed = false;
		};

		struct Gone {
			RingId	 ring;
			bool	 blocked;
			bool	 isDetailed;
			SpaceBox box;
		};

		// A line that comes near one that went or came, by its place in `edited`.
		struct NearEdit {
			std::int32_t line;
			std::int32_t edit;

			auto operator<=>(const NearEdit&) const = default;
		};

		// An edge of the hole that a triangle outside it keeps.
		struct Rim {
			std::int32_t outside;
			int			 outsideEdge;
		};

		// An edge the filling has to have, by its places in `fillPlaces`. The hole is on the left of a rim's.
		struct Wall {
			std::uint32_t from;
			std::uint32_t to;
			std::int32_t  rim = kNone;
			std::int32_t  link = kNone;
		};

		std::span<const LinkSource> sourcesOf(const Touched& before) const {
			return std::span(touchedSources).subspan(before.firstSource, before.sourceCount);
		}

		// Remembers how a link was before this patch changes it.
		void touch(std::int32_t link) {
			const Link& now = mesh.links[index(link)];
			if (work.linkTouched[index(link)] < 0) {
				work.linkTouched[index(link)] = static_cast<std::int32_t>(touched.size());
				touched.push_back(
					{link, touchedSources.size(), now.sources.size(), now.groundLeft, now.groundRight, now.detailedLeft, now.detailedRight, now.fixed}
				);
				touchedSources.insert(touchedSources.end(), now.sources.begin(), now.sources.end());
			}
		}

		std::int32_t linkBetween(const Place& start, const Place& end) {
			const LinkEnds ends = std::minmax(start, end);
			std::int32_t   found = mesh.linkWith(ends);
			if (found < 0) {
				found = mesh.takeId(IdOf::Link);
				mesh.links.make(index(found)) = Link{.from = ends.first, .to = ends.second, .sources = {}};
				mesh.growWorkspace();
				mesh.linkAt.insert(keyOfEnds(ends), found);
			}
			return found;
		}

		template <typename Visit>
		void forEachLinkOn(std::span<const Place> chain, const Visit& visit) {
			for (std::size_t link = 0; link + 1 < chain.size(); ++link) {
				if (chain[link] != chain[link + 1]) {
					visit(linkBetween(chain[link], chain[link + 1]), chain[link] < chain[link + 1]);
				}
			}
		}

		std::span<const Place> chainOf(std::int32_t line) const {
			const Line&	   at = mesh.lines[index(line)];
			const Outline& outline = mesh.outlineAt(at.ring);
			return outline.snapped.chain(outline.drawn.ring, index(at.edge));
		}

		void takeOff(std::int32_t line, std::span<const Place> chain) {
			forEachLinkOn(chain, [&](std::int32_t link, bool forward) {
				touch(link);
				std::vector<LinkSource>& sources = mesh.links.write(index(link)).sources;
				const auto				 found = std::ranges::lower_bound(sources, LinkSource{line, forward});
				assert(found != sources.end() && *found == (LinkSource{line, forward}));
				sources.erase(found);
			});
		}

		void putOn(std::int32_t line, std::span<const Place> chain) {
			forEachLinkOn(chain, [&](std::int32_t link, bool forward) {
				touch(link);
				std::vector<LinkSource>& sources = mesh.links.write(index(link)).sources;
				sources.insert(std::ranges::lower_bound(sources, LinkSource{line, forward}), LinkSource{line, forward});
			});
		}

		SpotLine spotsOf(std::int32_t line) const {
			const Line&				  at = mesh.lines[index(line)];
			const std::vector<Place>& corners = mesh.outlineAt(at.ring).drawn.ring;
			return {spotOf(mesh.planet, corners[index(at.edge)]), spotOf(mesh.planet, corners[(index(at.edge) + 1) % corners.size()])};
		}

		void retire(RingId ring) {
			const Outline& outline = mesh.outlineAt(ring);
			for (const std::int32_t line : outline.lines) {
				takeOff(line, chainOf(line));
				edited.push_back(spotsOf(line));
				mesh.lineGrid.erase(line);
				goneLines.push_back(line);
			}
			mesh.outlineGrid.erase(ring);
			if (nav::isBlockerGroupTag(outline.drawn.provenanceId)) {
				mesh.groupOutlines.erase(keyOfGroup(outline.drawn.provenanceId), ring);
			}
			gone.push_back({ring, outline.drawn.blocked, KindMesh::isDetailedGround(outline.drawn), outline.box});
			mesh.outlines.write(index(ring)).reset(*mesh.writer);
		}

		// Adds what the edges of an outline that comes change to `edited`. Before any comes.
		void noteEdits(const std::vector<Place>& corners) {
			for (std::size_t edge = 0; edge < corners.size(); ++edge) {
				const Place& from = corners[edge];
				const Place& to = corners[(edge + 1) % corners.size()];
				edited.push_back({spotOf(mesh.planet, from), spotOf(mesh.planet, to)});
			}
		}

		void enroll(RingId ring, NavOutline&& drawn) {
			std::vector<std::int32_t> ofEdge;
			ofEdge.reserve(drawn.ring.size());
			for (std::size_t edge = 0; edge < drawn.ring.size(); ++edge) {
				const std::int32_t line = mesh.takeId(IdOf::Line);
				mesh.lines.make(index(line)) = {ring, static_cast<std::int32_t>(edge)};
				ofEdge.push_back(line);
			}
			SnappedOutline snapped(mesh.planet, drawn.ring);
			const SpaceBox box = boxRound(mesh.planet, drawn.ring);
			mesh.outlines.write(index(ring)).make({std::move(drawn), std::move(snapped), box, std::move(ofEdge)}, *mesh.writer);
			const Outline&			  outline = mesh.outlineAt(ring);
			const std::vector<Place>& corners = outline.drawn.ring;
			for (std::size_t edge = 0; edge < corners.size(); ++edge) {
				const std::int32_t line = outline.lines[edge];
				const SpaceBox	   lineBox = boxRound(mesh.planet, std::array{corners[edge], corners[(edge + 1) % corners.size()]});
				mesh.lineGrid.insert(line, lineBox);
				putOn(line, chainOf(line));
			}
			mesh.outlineGrid.insert(ring, box);
			if (nav::isBlockerGroupTag(outline.drawn.provenanceId)) {
				mesh.groupOutlines.insert(keyOfGroup(outline.drawn.provenanceId), ring);
			}
			come.push_back(ring);
		}

		// Calls `visit` for every line that comes near one.
		template <typename Visit>
		void forEachLineNear(const SpotLine& spots, double reach, const Visit& visit) {
			nearby.clear();
			forEachBoxAlong(spots, reach, [&](const SpaceBox& box) { mesh.lineGrid.find(box, nearby); });
			sortUnique(nearby);
			for (const std::int32_t line : nearby) {
				if (spotsOf(line).isWithin(spots, reach)) {
					visit(line);
				}
			}
		}

		// Cuts every line that comes near an edited one, all together. When none went, what the lines that were there run
		// through stays, and takes only what the new ones bring.
		void cut() {
			constexpr auto		  kReach = static_cast<double>(kReachMillimeters);
			std::vector<NearEdit> nearEdits;
			nearEdits.reserve(4 * edited.size());
			for (std::size_t edit = 0; edit < edited.size(); ++edit) {
				forEachLineNear(edited[edit], kReach, [&](std::int32_t line) {
					nearEdits.push_back({line, static_cast<std::int32_t>(edit)});
				});
			}
			std::ranges::sort(nearEdits);

			// Which side's numbers would order a line's chain changes where the line crosses an edge of the cube. One that does
			// is cut whole, with all that come near any of it.
			const auto isWhole = [this](std::int32_t line) {
				const Line&				  at = mesh.lines[index(line)];
				const std::vector<Place>& corners = mesh.outlineAt(at.ring).drawn.ring;
				return !onOneSide(mesh.planet, corners[index(at.edge)], corners[(index(at.edge) + 1) % corners.size()]);
			};
			std::vector<std::int32_t> together;
			together.reserve(nearEdits.size());
			for (const NearEdit& near : nearEdits) {
				if (together.empty() || together.back() != near.line) {
					together.push_back(near.line);
				}
			}
			for (std::size_t at = 0, reached = together.size(); at < reached; ++at) {
				if (isWhole(together[at])) {
					forEachLineNear(spotsOf(together[at]), kReach, [&](std::int32_t line) { together.push_back(line); });
				}
			}
			sortUnique(together);

			std::vector<GroundLine> fresh;
			std::vector<GroundLine> standing;
			std::vector<Place>		cutAt;
			const auto				stands = [&](std::int32_t line) {
				 return gone.empty() && !std::ranges::binary_search(come, mesh.lines[index(line)].ring) && !isWhole(line);
			};
			for (const std::int32_t line : together) {
				const Line&				  at = mesh.lines[index(line)];
				const std::vector<Place>& corners = mesh.outlineAt(at.ring).drawn.ring;
				(stands(line) ? standing : fresh)
					.push_back({corners[index(at.edge)], corners[(index(at.edge) + 1) % corners.size()], line});
				if (gone.empty() && !std::ranges::binary_search(come, at.ring)) {
					const std::span<const Place> places = chainOf(line);
					cutAt.insert(cutAt.end(), places.begin(), places.end());
				}
			}
			report.linesCut += static_cast<std::int64_t>(together.size());
			const AddedLines added = addLines(mesh.planet, fresh, standing, cutAt);

			std::size_t freshAt = 0;
			std::size_t standingAt = 0;
			std::size_t firstNear = 0;
			for (const std::int32_t line : together) {
				const bool					 stood = standingAt < standing.size() && standing[standingAt].line == line;
				const std::span<const Place> places = stood ? added.standing.chain(standingAt++) : added.fresh.chain(freshAt++);
				std::size_t					 endNear = firstNear;
				while (endNear < nearEdits.size() && nearEdits[endNear].line == line) {
					++endNear;
				}
				if (endNear > firstNear && !places.empty()) { // none for two corners at one place
					const std::span<const Place> before = chainOf(line);
					chain.assign(places.begin(), places.end());
					if (!isWhole(line)) {
						keepFarOff(before, std::span(nearEdits).subspan(firstNear, endNear - firstNear), stood);
					}
					recut(line, before);
				}
				firstNear = endNear;
			}
		}

		// Makes `chain` what the line runs through now: as it was away from the edited lines, and as just cut near them, where
		// one that stood keeps what it had.
		void keepFarOff(std::span<const Place> before, std::span<const NearEdit> edits, bool stood) {
			const auto isNear = [&](const Place& place) {
				const PlainVector3 spot = spotOf(mesh.planet, place);
				return std::ranges::any_of(edits, [&](const NearEdit& near) {
					return edited[index(near.edit)].distanceTo(spot) <= kChangedMillimeters;
				});
			};
			std::erase_if(chain, [&](const Place& place) {
				return (stood && std::ranges::find(before, place) != before.end()) || !isNear(place);
			});
			farOff.clear();
			std::ranges::copy_if(before, std::back_inserter(farOff), [&](const Place& place) { return stood || !isNear(place); });
			const Progress progress(before.front(), before.back());
			joined.clear();
			std::ranges::merge(farOff, chain, std::back_inserter(joined), {}, progress, progress);
			chain.swap(joined);
		}

		// Moves a line onto `chain`, leaving alone the links at either end that stay.
		void recut(std::int32_t line, std::span<const Place> before) {
			const std::size_t least = std::min(chain.size(), before.size());
			std::size_t		  same = 0;
			while (same < least && chain[same] == before[same]) {
				++same;
			}
			if (same == chain.size() && same == before.size()) {
				return;
			}
			std::size_t sameEnd = 0;
			while (sameEnd < least - same && chain[chain.size() - 1 - sameEnd] == before[before.size() - 1 - sameEnd]) {
				++sameEnd;
			}
			// From the last place that stays at the start to the first at the end.
			const auto changed = [&](std::span<const Place> places) {
				const std::size_t first = same - 1;
				return places.subspan(first, places.size() - std::max<std::size_t>(sameEnd, 1) + 1 - first);
			};
			takeOff(line, changed(before));
			putOn(line, changed(chain));
			const Line& at = mesh.lines[index(line)];
			mesh.writeOutline(at.ring).snapped.setChain(index(at.edge), chain.size() == 2 ? std::vector<Place>{} : chain);
		}

		// Reads which side of every link this patch may have changed is ground, and finds the links it did change.
		void readGround() {
			std::vector<std::int32_t> inside;
			for (const Gone& outline : gone) {
				if (!outline.blocked) {
					groundGoes = true;
					detailedGoes = detailedGoes || outline.isDetailed;
					mesh.lineGrid.find(outline.box, inside);
				}
			}
			for (const RingId ring : come) {
				const Outline& outline = mesh.outlineAt(ring);
				if (outline.drawn.blocked) {
					continue;
				}
				const bool isDetailed = KindMesh::isDetailedGround(outline.drawn);
				groundCome.push_back({&outline, isDetailed});
				const std::size_t under = inside.size();
				mesh.lineGrid.find(outline.box, inside);
				// More ground makes no difference where there is as good on both sides.
				inside.erase(
					std::remove_if(
						inside.begin() + static_cast<std::ptrdiff_t>(under),
						inside.end(),
						[&](std::int32_t line) {
							const Line& at = mesh.lines[index(line)];
							return (isDetailed ? at.sparseLinks : at.openLinks) == 0;
						}
					),
					inside.end()
				);
			}
			const bool detailedComes = std::ranges::any_of(groundCome, &GroundCome::isDetailed);
			sortUnique(inside);
			for (const std::int32_t line : inside) {
				forEachLinkOn(chainOf(line), [&](std::int32_t link, bool) {
					const Link& at = mesh.links[index(link)];
					if (groundGoes || !(at.groundLeft && at.groundRight) || (detailedComes && !(at.detailedLeft && at.detailedRight))) {
						touch(link);
					}
				});
			}

			for (Touched& before : touched) {
				const Link& now = mesh.links[index(before.link)];
				const bool	sameSources = std::ranges::equal(now.sources, sourcesOf(before));
				const bool	sameButNew = sameSources || isSameButNew(now.sources, sourcesOf(before));
				const bool	groundLeft = isGround(now, before.groundLeft, Side::Left, sameButNew, false);
				const bool	groundRight = isGround(now, before.groundRight, Side::Right, sameButNew, false);
				const bool	detailedLeft = groundLeft && isGround(now, before.detailedLeft, Side::Left, sameButNew, true);
				const bool	detailedRight = groundRight && isGround(now, before.detailedRight, Side::Right, sameButNew, true);
				if (groundLeft != now.groundLeft || groundRight != now.groundRight || detailedLeft != now.detailedLeft ||
					detailedRight != now.detailedRight) {
					Link& changes = mesh.links.write(index(before.link));
					changes.groundLeft = groundLeft;
					changes.groundRight = groundRight;
					changes.detailedLeft = detailedLeft;
					changes.detailedRight = detailedRight;
				}
				if (const bool isFixed = mesh.belongs(mesh.links[index(before.link)]); isFixed != mesh.links[index(before.link)].fixed) {
					mesh.links.write(index(before.link)).fixed = isFixed;
				}
				const Link& link = mesh.links[index(before.link)];
				const auto	count = [&](std::int32_t Line::*links, bool was, bool is) {
					 if (sameSources && was == is) {
						 return;
					 }
					 if (was) {
						 for (const LinkSource& source : sourcesOf(before)) {
							 --(mesh.lines.write(index(static_cast<std::int32_t>(source.line))).*links);
						 }
					 }
					 if (is) {
						 for (const LinkSource& source : link.sources) {
							 ++(mesh.lines.write(index(static_cast<std::int32_t>(source.line))).*links);
						 }
					 }
				};
				count(&Line::openLinks, !(before.groundLeft && before.groundRight), !(link.groundLeft && link.groundRight));
				count(&Line::sparseLinks, !(before.detailedLeft && before.detailedRight), !(link.detailedLeft && link.detailedRight));
				before.changed = (link.fixed || before.fixed) && (link.fixed != before.fixed || link.groundLeft != before.groundLeft ||
																  link.groundRight != before.groundRight ||
																  link.detailedLeft != before.detailedLeft ||
																  link.detailedRight != before.detailedRight || !sameSources);
				if (link.fixed != before.fixed) {
					for (const Place& end : {link.from, link.to}) {
						const std::uint32_t at = meshPlace(end);
						mesh.fixedLinksAt.write(at) += link.fixed ? 1 : -1;
						if (mesh.fixedLinksAt[at] == 0) {
							bare.push_back(at);
						}
					}
				}
			}
		}

		// Whether a link has all the lines it had, and beside them only lines of outlines that came.
		bool isSameButNew(std::span<const LinkSource> now, std::span<const LinkSource> before) const {
			auto old = before.begin();
			for (const LinkSource& source : now) {
				if (old != before.end() && *old == source) {
					++old;
				} else if (!std::ranges::binary_search(come, mesh.lines[index(static_cast<std::int32_t>(source.line))].ring)) {
					return false;
				}
			}
			return old == before.end() && !before.empty();
		}

		// On a link with the same lines on it, what was ground still is unless some went, and what wasn't is only if some came.
		// Lines of what came change nothing about the rest.
		// Two edges of ground on one link can part when either is cut anew, and leave a gap.
		// `was`: whether it was ground of the kind asked for.
		bool isGround(const Link& link, bool was, Side side, bool sameButNew, bool detailedOnly) const {
			if (link.sources.empty()) {
				return false;
			}
			if (!sameButNew || (was && (detailedOnly ? detailedGoes : groundGoes))) {
				return mesh.groundBeside(link.from, link.to, side, detailedOnly);
			}
			return was || std::ranges::any_of(groundCome, [&](const GroundCome& each) {
					   return (each.isDetailed || !detailedOnly) &&
							  each.outline->snapped.holdsBeside(each.outline->drawn.ring, link.from, link.to, side);
				   });
		}

		void take(std::int32_t triangle) {
			std::uint8_t& taken = work.marks[index(triangle)];
			if (taken == 0) {
				taken = 1;
				hole.push_back(triangle);
			}
		}

		bool isTaken(std::int32_t triangle) const { return work.marks[index(triangle)] != 0; }

		// Good until the next call.
		const std::vector<std::int32_t>& trianglesIn(const SpaceBox& box) {
			nearby.clear();
			mesh.triangleGrid.find(box, nearby);
			sortUnique(nearby);
			return nearby;
		}

		// Whether the middle of the triangle is.
		bool insideOf(const Outline& outline, std::int32_t triangle) const {
			return outline.snapped
				.middleOf(outline.drawn.ring, mesh.corner(triangle, 0), mesh.corner(triangle, 1), mesh.corner(triangle, 2))
				.inside;
		}

		// Every triangle that can't stay. No kept one has a changed link anywhere but at its corners, and each kept one is
		// inside the same outlines as before.
		void openHole() {
			for (const Touched& before : touched) {
				if (!before.changed) {
					continue;
				}
				const Link& link = mesh.links[index(before.link)];
				if (before.fixed) {
					for (const std::int32_t halfEdge : link.halfEdges) {
						if (halfEdge >= 0) {
							take(halfEdge / 3);
						}
					}
				} else {
					for (const std::int32_t triangle : trianglesIn(boxRound(mesh.planet, std::array{link.from, link.to}))) {
						if (!isTaken(triangle) &&
							enters({mesh.corner(triangle, 0), mesh.corner(triangle, 1), mesh.corner(triangle, 2)}, link.from, link.to)) {
							take(triangle);
						}
					}
				}
			}
			for (const std::uint32_t at : bare) {
				if (mesh.fixedLinksAt[at] > 0) {
					continue;
				}
				for (const std::int32_t triangle : trianglesIn(boxAt(mesh.planet, directionOf(mesh.places[at])))) {
					if (const auto& v = mesh.tris[index(triangle)].v; std::ranges::find(v, at) != v.end()) {
						take(triangle);
					}
				}
			}
			for (const Gone& outline : gone) {
				for (const std::int32_t triangle : trianglesIn(outline.box)) {
					if (!isTaken(triangle) &&
						(outline.blocked ? std::ranges::binary_search(mesh.cover(triangle), outline.ring)
										 : !mesh.groundIn(triangle, mesh.isDetailed(triangle)))) {
						take(triangle);
					}
				}
			}
			for (const RingId ring : come) {
				const Outline& outline = mesh.outlineAt(ring);
				const bool	   isDetailed = KindMesh::isDetailedGround(outline.drawn);
				if (!outline.drawn.blocked && !isDetailed) {
					continue;
				}
				for (const std::int32_t triangle : trianglesIn(outline.box)) {
					if (!isTaken(triangle) && !(isDetailed && mesh.isDetailed(triangle)) && insideOf(outline, triangle)) {
						take(triangle);
					}
				}
			}
			std::ranges::sort(hole);
		}

		std::uint32_t fillPlace(std::uint32_t vertex) {
			std::int32_t& at = work.scratchAt[vertex];
			if (at < 0) {
				at = static_cast<std::int32_t>(fillPlaces.size());
				fillPlaces.push_back(mesh.places[vertex]);
				fillVertices.push_back(vertex);
			}
			return static_cast<std::uint32_t>(at);
		}

		// Whether it wasn't among the walls yet.
		bool wallIn(std::int32_t link) { return std::exchange(work.linkWalled[index(link)], std::uint8_t{1}) == 0; }

		void addLink(std::int32_t link) {
			if (wallIn(link)) {
				const Link&			at = mesh.links[index(link)];
				const std::uint32_t from = meshPlace(at.from);
				const std::uint32_t to = meshPlace(at.to);
				walls.push_back({.from = fillPlace(from), .to = fillPlace(to), .link = link});
			}
		}

		void fill() {
			walls.reserve(3 * hole.size() + touched.size());
			rims.reserve(3 * hole.size());
			fillPlaces.reserve(walls.capacity());
			fillVertices.reserve(walls.capacity());
			for (const std::int32_t triangle : hole) {
				const NavTriangle& old = mesh.tris[index(triangle)];
				for (int edge = 0; edge < 3; ++edge) {
					const std::int32_t outside = old.neighbor[index(edge)];
					const std::int32_t link = mesh.edgeLinks[index(triangle)][index(edge)];
					if (outside >= 0 && !isTaken(outside)) {
						const std::array<std::int32_t, 3>& back = mesh.tris[index(outside)].neighbor;
						const auto						   outsideEdge = static_cast<int>(std::ranges::find(back, triangle) - back.begin());
						if (link >= 0 && !wallIn(link)) {
							throw std::logic_error("KindMesh: a changed link beside a kept triangle");
						}
						walls.push_back({
							.from = fillPlace(old.v[index(edge)]),
							.to = fillPlace(old.v[index(next3(edge))]),
							.rim = static_cast<std::int32_t>(rims.size()),
							.link = link,
						});
						rims.push_back({outside, outsideEdge});
					} else if (link >= 0 && mesh.links[index(link)].fixed) {
						addLink(link);
					}
				}
			}
			for (const Touched& before : touched) {
				if (before.changed && mesh.links[index(before.link)].fixed) {
					addLink(before.link);
				}
			}
			std::vector<std::array<std::uint32_t, 2>> constraints;
			constraints.reserve(walls.size());
			for (const Wall& wall : walls) {
				constraints.push_back({wall.from, wall.to});
			}
			filling.vertices.reserve(fillPlaces.size() + 4);
			filling.triangles.reserve(2 * fillPlaces.size() + 2);
			buildConstrainedDelaunay(mesh.planet, fillPlaces, constraints, work.cutting, filling);
		}

		// Takes back what fill did, but for the filling.
		void empty() {
			for (const std::uint32_t vertex : fillVertices) {
				work.scratchAt[vertex] = kNone;
			}
			for (const Wall& wall : walls) {
				if (wall.link >= 0) {
					work.linkWalled[index(wall.link)] = 0;
				}
			}
			fillPlaces.clear();
			fillVertices.clear();
			walls.clear();
			rims.clear();
		}

		// Sorts the filling into regions of triangles with no wall between them, and says which are ground this patch has to
		// fill, and inside what.
		void findRegions() {
			regionOf.assign(filling.triangles.size(), kNone);
			std::vector<std::int32_t> walk;
			for (std::size_t seed = 0; seed < filling.triangles.size(); ++seed) {
				if (regionOf[seed] != kNone) {
					continue;
				}
				const auto						   region = static_cast<std::int32_t>(outlinesOfRegion.size());
				bool							   wanted = false;
				bool							   unwanted = false;
				std::optional<std::vector<RingId>> cover;
				std::int32_t					   beside = kNone;
				regionOf[seed] = region;
				walk.push_back(static_cast<std::int32_t>(seed));
				while (!walk.empty()) {
					const std::int32_t triangle = walk.back();
					walk.pop_back();
					const CdtTriangle& at = filling.triangles[index(triangle)];
					for (std::size_t edge = 0; edge < 3; ++edge) {
						const std::uint32_t from = at.v[edge];
						const std::uint32_t to = at.v[(edge + 1) % 3];
						unwanted = unwanted || from >= filling.frameStart;
						if (at.constraint[edge] < 0) {
							const std::int32_t next = at.neighbor[edge];
							if (next >= 0 && regionOf[index(next)] == kNone) {
								regionOf[index(next)] = region;
								walk.push_back(next);
							}
							continue;
						}
						const Wall& wall = walls[index(at.constraint[edge])];
						const bool	forward = from == wall.from;
						if (std::minmax(from, to) != std::minmax(wall.from, wall.to)) {
							throw std::logic_error("KindMesh: a place lies on a link");
						}
						if (wall.rim >= 0 && !forward) {
							unwanted = true;
							continue;
						}
						if (wall.link < 0) {
							wanted = true;
							beside = rims[index(wall.rim)].outside;
							continue;
						}
						const Link& link = mesh.links[index(wall.link)];
						const Side	side = fillPlaces[from] == link.from ? Side::Left : Side::Right;
						if (!(side == Side::Left ? link.groundLeft : link.groundRight)) {
							unwanted = true;
							continue;
						}
						wanted = true;
						if (!cover) {
							cover = mesh.coverBeside(link.from, link.to, side, side == Side::Left ? link.detailedLeft : link.detailedRight);
						}
					}
				}
				if (wanted == unwanted) {
					throw std::logic_error("KindMesh: a hole that doesn't close");
				}
				if (wanted && !cover) {
					cover = mesh.cover(beside);
				}
				outlinesOfRegion.push_back(wanted ? std::move(cover) : std::nullopt);
			}
		}

		void noteBox(std::int32_t triangle) {
			const SpaceBox& box = mesh.triangleGrid.boxOf(triangle);
			changedBox = changedBox ? changedBox->with(box) : box;
		}

		void remove(std::int32_t triangle) {
			noteBox(triangle);
			mesh.triangleGrid.erase(triangle);
			work.marks[index(triangle)] = 0;
			for (int edge = 0; edge < 3; ++edge) {
				if (const std::int32_t link = mesh.edgeLinks[index(triangle)][index(edge)]; link >= 0) {
					Link& at = mesh.links.write(index(link));
					at.halfEdges[mesh.sideOnLink(at, triangle, edge)] = kNone;
				}
			}
			for (const std::uint32_t at : mesh.tris[index(triangle)].v) {
				if (--mesh.placeUses.write(at) == 0) {
					emptied.push_back(at);
				}
			}
			mesh.dropCover(mesh.coverIds[index(triangle)]);
			mesh.coverIds.write(index(triangle)) = kNone;
			mesh.live.write(index(triangle)) = 0;
			mesh.detailedLive.write(index(triangle)) = 0;
			--mesh.liveTriangles;
			note(triangle, nav::kTriangleFreed);
		}

		std::uint32_t meshPlace(const Place& place) {
			if (const std::int32_t found = mesh.vertexAt(place); found >= 0) {
				return static_cast<std::uint32_t>(found);
			}
			const auto at = static_cast<std::uint32_t>(mesh.takeId(IdOf::Place));
			mesh.growPlaces(std::size_t{at} + 1);
			mesh.places.write(at) = place;
			mesh.placeAt.insert(keyOf(place), static_cast<std::int32_t>(at));
			return at;
		}

		void splice() {
			emptied.reserve(3 * hole.size() + bare.size());
			for (const std::int32_t triangle : hole) {
				remove(triangle);
			}
			// Not before the old triangles are gone: a changed outline's id is in their covers, with the tags it had.
			std::vector<std::int32_t> coverOfRegion;
			for (const std::optional<std::vector<RingId>>& cover : outlinesOfRegion) {
				coverOfRegion.push_back(cover ? mesh.useCover(*cover) : kNone);
			}
			std::vector<std::int32_t> idOf(filling.triangles.size(), kNone);
			std::size_t				  reused = 0;
			for (std::size_t at = 0; at < filling.triangles.size(); ++at) {
				if (coverOfRegion[index(regionOf[at])] == kNone) {
					continue;
				}
				std::int32_t id = kNone;
				if (reused < hole.size()) {
					id = hole[reused++];
				} else {
					id = mesh.takeId(IdOf::Triangle);
					mesh.growTriangles(index(id) + 1);
				}
				idOf[at] = id;
				const std::int32_t cover = coverOfRegion[index(regionOf[at])];
				++mesh.coverUses.write(index(cover));
				mesh.coverIds.write(index(id)) = cover;
				mesh.live.write(index(id)) = 1;
				mesh.detailedLive.write(index(id)) = mesh.covers[index(cover)].rings.front() == kSparseToken ? 0 : 1;
				++mesh.liveTriangles;
				NavTriangle made{};
				for (std::size_t corner = 0; corner < 3; ++corner) {
					made.v[corner] = fillVertices[filling.triangles[at].v[corner]];
					++mesh.placeUses.write(made.v[corner]);
				}
				made.edgeOpening = {nav::kNoOpening, nav::kNoOpening, nav::kNoOpening};
				made.faceBlocker = mesh.covers[index(cover)].tags.blocker;
				made.faceOpening = mesh.covers[index(cover)].tags.opening;
				mesh.tris.write(index(id)) = made;
				mesh.triangleGrid.insert(id, mesh.triangleBox(id));
				noteBox(id);
				note(id, nav::kTriangleCreated);
			}
			for (; reused < hole.size(); ++reused) {
				mesh.giveBack(IdOf::Triangle, hole[reused]);
			}
			for (const std::int32_t cover : coverOfRegion) {
				if (cover != kNone) {
					mesh.dropCover(cover);
				}
			}
			join(idOf);
		}

		// Links the new triangles to each other and to the kept ones. Inside the filling every edge passes the circle test
		// already, so only its rim can need a flip.
		void join(const std::vector<std::int32_t>& idOf) {
			std::vector<std::uint8_t>				  joined(rims.size(), 0);
			std::vector<std::pair<std::int32_t, int>> rimEdges;
			rimEdges.reserve(rims.size());
			for (std::size_t at = 0; at < idOf.size(); ++at) {
				if (idOf[at] == kNone) {
					continue;
				}
				const CdtTriangle& made = filling.triangles[at];
				for (int edge = 0; edge < 3; ++edge) {
					const std::int32_t constraint = made.constraint[index(edge)];
					const Wall*		   wall = constraint >= 0 ? &walls[index(constraint)] : nullptr;
					std::int32_t	   neighbor = idOf[index(made.neighbor[index(edge)])];
					if (wall != nullptr && wall->rim >= 0) {
						const Rim& rim = rims[index(wall->rim)];
						neighbor = rim.outside;
						mesh.tris.write(index(rim.outside)).neighbor[index(rim.outsideEdge)] = idOf[at];
						joined[index(wall->rim)] = 1;
						rimEdges.emplace_back(idOf[at], edge);
						note(rim.outside, nav::kTriangleBorder);
					}
					mesh.setEdge(idOf[at], edge, neighbor, wall != nullptr ? wall->link : kNone);
				}
			}
			// Ground that goes from one side of a link changes the link, and that takes the triangle on the other side too.
			if (std::ranges::find(joined, 0) != joined.end()) {
				throw std::logic_error("KindMesh: a kept triangle with no ground left beside it");
			}
			std::vector<std::int32_t> flipped;
			mesh.legalize(rimEdges, flipped);
			for (const std::int32_t triangle : flipped) {
				note(triangle, nav::kTriangleFlipped | nav::kTriangleFreed | nav::kTriangleCreated);
				noteBox(triangle); // flips only cut the same ground otherwise
				for (const std::int32_t neighbor : mesh.tris[index(triangle)].neighbor) {
					if (neighbor >= 0) {
						note(neighbor, nav::kTriangleBorder);
					}
				}
			}
		}

		void note(std::int32_t triangle, int why) { report.changes.push_back({triangle, static_cast<std::uint8_t>(why)}); }

		// Lets go of what nothing uses any more. Until now none of it could be given to anything new, so a link's sources
		// from before and after could be told apart.
		void forget() {
			empty();
			emptied.insert(emptied.end(), bare.begin(), bare.end());
			sortUnique(emptied);
			for (const std::uint32_t at : emptied) {
				if (mesh.placeUses[at] == 0 && mesh.fixedLinksAt[at] == 0) {
					mesh.placeAt.erase(keyOf(mesh.places[at]), static_cast<std::int32_t>(at));
					mesh.giveBack(IdOf::Place, static_cast<std::int32_t>(at));
				}
			}
			for (const Touched& before : touched) {
				const Link& link = mesh.links[index(before.link)];
				work.linkTouched[index(before.link)] = kNone;
				if (link.sources.empty()) {
					mesh.linkAt.erase(keyOfEnds({link.from, link.to}), before.link);
					mesh.giveBack(IdOf::Link, before.link);
				}
			}
			for (const std::int32_t line : goneLines) {
				mesh.giveBack(IdOf::Line, line);
			}
		}

		KindMesh&	   mesh;
		KindWorkspace& work;
		PatchReport&   report;

		struct GroundCome {
			const Outline* outline;
			bool		   isDetailed;
		};

		std::vector<SpotLine>				   edited; // every line that went or came
		std::vector<std::int32_t>			   goneLines;
		std::vector<Gone>					   gone;
		std::vector<RingId>					   come;

		std::vector<Place>			chain; // cut's, of the line it is at
		std::vector<Place>			farOff;
		std::vector<Place>			joined;
		std::vector<GroundCome>		groundCome;
		bool						groundGoes = false;
		bool						detailedGoes = false;
		std::vector<Touched>		touched;
		std::vector<LinkSource>		touchedSources;
		std::vector<std::uint32_t>	bare;	  // vertices that lost their last fixed link, some of which got another

		std::vector<std::int32_t> hole;
		std::vector<std::int32_t> nearby; // trianglesIn's

		std::vector<Place>								fillPlaces;
		std::vector<std::uint32_t>						fillVertices; // the mesh's, by fill place
		std::vector<Wall>								walls;
		std::vector<Rim>								rims;
		PlaceTriangulation								filling;
		std::vector<std::int32_t>						regionOf;		  // by triangle of the filling
		std::vector<std::optional<std::vector<RingId>>> outlinesOfRegion; // nothing for one that isn't wanted
		std::vector<std::uint32_t>						emptied;
		std::optional<SpaceBox>							changedBox;
	};

	void KindWorkspace::growTo(std::size_t triangles, std::size_t places, std::size_t links) {
		if (marks.size() < triangles) {
			marks.resize(triangles, 0);
		}
		if (scratchAt.size() < places) {
			scratchAt.resize(places, kNone);
		}
		if (linkTouched.size() < links) {
			linkTouched.resize(links, kNone);
			linkWalled.resize(links, 0);
		}
	}

	std::int64_t KindWorkspace::bytes() const {
		return static_cast<std::int64_t>(
			marks.capacity() + linkWalled.capacity() + (scratchAt.capacity() + linkTouched.capacity()) * sizeof(std::int32_t) +
			widthSearch.visited.size() * sizeof(std::uint32_t) + labels.marks.size() * sizeof(std::uint64_t)
		);
	}

	KindMesh::KindMesh(const Planet& planet, const KindMeshArgs& args)
		: writer(std::make_unique<ShareWriter>(std::make_shared<ShareLedger>())),
		  planet(planet),
		  empty(planet),
		  freeIds(newIds(*writer, args)),
		  workspace(std::make_shared<KindWorkspace>()),
		  outlines(*writer, SharedPage<Outline>()),
		  outlineGrid(*writer),
		  lines(*writer, Line{}),
		  lineGrid(*writer),
		  links(*writer, Link{.from = Place{0, 0, 0}, .to = Place{0, 0, 0}, .sources = {}}),
		  linkAt(*writer),
		  places(*writer, Place{0, 0, 0}),
		  placeUses(*writer, 0),
		  fixedLinksAt(*writer, 0),
		  placeAt(*writer),
		  tris(*writer, NavTriangle{}),
		  edgeLinks(*writer, {kNone, kNone, kNone}),
		  coverIds(*writer, kNone),
		  triangleGrid(*writer),
		  covers(*writer, Cover{}),
		  coverUses(*writer, 0),
		  coverAt(*writer),
		  maxClearance(args.maxClearanceMillimeters),
		  hasSparseGround(args.hasSparseGround),
		  live(*writer, 0),
		  detailedLive(*writer, 0),
		  labels(*writer, args.componentOpenTags),
		  detailedLabels(*writer, args.componentOpenTags),
		  groupOutlines(*writer) {
		doorBook.make({}, *writer);
	}

	KindMesh::KindMesh(const KindMesh& other, bool isDeep, std::int32_t area, std::shared_ptr<KindWorkspace> workspace)
		: writer(std::make_unique<ShareWriter>(other.writer->sharedLedger(), other.writer->heldBytes())),
		  planet(other.planet),
		  empty(other.empty),
		  area(area),
		  freeIds(carriedIds(other.freeIds, {*writer, isDeep})),
		  workspace(std::move(workspace)),
		  outlines(other.outlines, {*writer, isDeep}),
		  outlineGrid(other.outlineGrid, {*writer, isDeep}),
		  lines(other.lines, {*writer, isDeep}),
		  lineGrid(other.lineGrid, {*writer, isDeep}),
		  links(other.links, {*writer, isDeep}),
		  linkAt(other.linkAt, {*writer, isDeep}),
		  places(other.places, {*writer, isDeep}),
		  placeUses(other.placeUses, {*writer, isDeep}),
		  fixedLinksAt(other.fixedLinksAt, {*writer, isDeep}),
		  placeAt(other.placeAt, {*writer, isDeep}),
		  tris(other.tris, {*writer, isDeep}),
		  edgeLinks(other.edgeLinks, {*writer, isDeep}),
		  coverIds(other.coverIds, {*writer, isDeep}),
		  liveTriangles(other.liveTriangles),
		  triangleGrid(other.triangleGrid, {*writer, isDeep}),
		  covers(other.covers, {*writer, isDeep}),
		  coverUses(other.coverUses, {*writer, isDeep}),
		  coverAt(other.coverAt, {*writer, isDeep}),
		  patchEpoch(other.patchEpoch),
		  maxClearance(other.maxClearance),
		  hasSparseGround(other.hasSparseGround),
		  live(other.live, {*writer, isDeep}),
		  detailedLive(other.detailedLive, {*writer, isDeep}),
		  labels(other.labels, {*writer, isDeep}),
		  detailedLabels(other.detailedLabels, {*writer, isDeep}),
		  groupOutlines(other.groupOutlines, {*writer, isDeep}),
		  doorBook(other.doorBook),
		  freshWidthTriangles(other.freshWidthTriangles) {
		if (!isDeep) {
			return;
		}
		for (std::size_t ring = 0; ring < outlines.size(); ++ring) {
			if (outlines[ring]) {
				outlines.write(ring).write(*writer);
			}
		}
		doorBook.write(*writer);
	}

	KindMesh::KindMesh(const KindMesh& other)
		: KindMesh(other, true, other.area, std::make_shared<KindWorkspace>()) {}

	std::unique_ptr<KindMesh> KindMesh::fork(std::shared_ptr<KindWorkspace> workspace, std::int32_t area) const {
		if (!writer->isSealed() || !widthsCurrent()) {
			throw std::logic_error("KindMesh: a fork of a mesh that isn't finished");
		}
		return std::unique_ptr<KindMesh>(new KindMesh(*this, false, area, std::move(workspace)));
	}

	std::vector<SharedFreeIds> KindMesh::newIds(ShareWriter& writer, const KindMeshArgs& args) {
		std::vector<SharedFreeIds> all;
		for (std::int32_t area = 0; area < args.areas; ++area) {
			for (std::size_t kind = 0; kind < kIdKinds; ++kind) {
				all.emplace_back(writer, SharedFreeIds::Args{.isByBlock = args.isInVersions, .area = area, .areas = args.areas});
			}
		}
		return all;
	}

	std::vector<SharedFreeIds> KindMesh::carriedIds(const std::vector<SharedFreeIds>& others, const Carry& carry) {
		std::vector<SharedFreeIds> all;
		all.reserve(others.size());
		for (const SharedFreeIds& other : others) {
			all.emplace_back(other, carry);
		}
		return all;
	}

	void KindMesh::recountBytes() {
		const auto bytesOf = [](const auto& numbers) {
			return static_cast<std::int64_t>(numbers.capacity() * sizeof(numbers[0]));
		};
		// What these two hold is out of reach, so by what a copy takes. They are few.
		const auto bytesOfCopy = [](const auto& held) {
			const prototype::CountAllocations counted;
			const auto						  copy = held;
			return counted.bytes();
		};
		links.recount([&](const Link& link) { return bytesOf(link.sources); });
		covers.recount([&](const Cover& cover) { return bytesOf(cover.rings); });
		outlines.eachOnOwnLeaves([&](SharedPage<Outline>& outline) { outline.recount(*writer, bytesOfCopy); });
		doorBook.recount(*writer, bytesOfCopy);
	}

	std::map<std::string, CopiedPages> KindMesh::copiedSince(const KindMesh& base) const {
		std::map<std::string, CopiedPages> copied;
		const auto						   count = [&](const char* name, const auto& now, const auto& before) {
			now.countCopied(before, copied[name]);
		};
		const auto countGrid = [&](const std::string& name, const SharedGrid& now, const SharedGrid& before) {
			now.countCopied(before, copied[name + " boxes"], copied[name + " lists"], copied[name + " cells"]);
		};
		count("outlines", outlines, base.outlines);
		for (std::size_t ring = 0; ring < std::min(outlines.size(), base.outlines.size()); ++ring) {
			if (base.outlines[ring] && outlines[ring] && outlines[ring] != base.outlines[ring]) {
				++copied["outlines"].leaves;
				copied["outlines"].leafBytes += outlines[ring].bytes();
			}
		}
		countGrid("outlineGrid", outlineGrid, base.outlineGrid);
		count("lines", lines, base.lines);
		countGrid("lineGrid", lineGrid, base.lineGrid);
		count("links", links, base.links);
		count("linkAt", linkAt, base.linkAt);
		count("places", places, base.places);
		count("placeUses", placeUses, base.placeUses);
		count("fixedLinksAt", fixedLinksAt, base.fixedLinksAt);
		count("placeAt", placeAt, base.placeAt);
		count("tris", tris, base.tris);
		count("edgeLinks", edgeLinks, base.edgeLinks);
		count("coverIds", coverIds, base.coverIds);
		count("live", live, base.live);
		count("detailedLive", detailedLive, base.detailedLive);
		countGrid("triangleGrid", triangleGrid, base.triangleGrid);
		count("covers", covers, base.covers);
		count("coverUses", coverUses, base.coverUses);
		count("coverAt", coverAt, base.coverAt);
		count("labels", labels, base.labels);
		count("detailedLabels", detailedLabels, base.detailedLabels);
		count("groupOutlines", groupOutlines, base.groupOutlines);
		for (std::size_t each = 0; each < std::min(freeIds.size(), base.freeIds.size()); ++each) {
			count("freeIds", freeIds[each], base.freeIds[each]);
		}
		if (doorBook != base.doorBook) {
			++copied["doorBook"].leaves;
			copied["doorBook"].leafBytes += doorBook.bytes();
		}
		return copied;
	}

	std::int64_t KindMesh::vertexSlots() const {
		std::int64_t slots = 0;
		for (std::size_t at = static_cast<std::size_t>(IdOf::Place); at < freeIds.size(); at += kIdKinds) {
			slots += freeIds[at].slots();
		}
		return slots;
	}

	void KindMesh::growTriangles(std::size_t size) {
		tris.growTo(size);
		edgeLinks.growTo(size);
		coverIds.growTo(size);
		live.growTo(size);
		detailedLive.growTo(size);
		growWorkspace();
	}

	void KindMesh::growPlaces(std::size_t size) {
		places.growTo(size);
		placeUses.growTo(size);
		fixedLinksAt.growTo(size);
		growWorkspace();
	}

	std::uint32_t KindMesh::keyOfRings(const std::vector<RingId>& rings) {
		std::uint32_t key = 0;
		for (const RingId ring : rings) {
			key = mixedKey(key, static_cast<std::uint64_t>(static_cast<std::int64_t>(ring)), 0);
		}
		return key;
	}

	bool KindMesh::fits(std::span<const Change* const> changes) const {
		const auto goingOf = [this](const Change& change) -> std::span<const Place> {
			return change.goes ? std::span(outlineAt(change.ring).drawn.ring) : std::span<const Place>{};
		};
		const auto comingOf = [](const Change& change) -> std::span<const Place> {
			return change.comes ? std::span(change.comes->ring) : std::span<const Place>{};
		};
		const Place& first = changes.front()->comes ? changes.front()->comes->ring.front() : goingOf(*changes.front()).front();
		const auto	 near = [&first](const Place& place) {
			  return withinASixteenth(first, place);
		};
		std::vector<std::int32_t> touched;
		touched.reserve(kUsuallyNear);
		for (const Change* change : changes) {
			if (!std::ranges::all_of(goingOf(*change), near) || !std::ranges::all_of(comingOf(*change), near)) {
				return false;
			}
			for (const std::optional<SpaceBox>* box : change->boxes()) {
				if (*box) {
					triangleGrid.find(**box, touched);
				}
			}
		}
		// A hole's places are all corners of these or of the outlines, or lie between those.
		sortUnique(touched);
		return std::ranges::all_of(touched, [&](std::int32_t triangle) {
			return near(corner(triangle, 0)) && near(corner(triangle, 1)) && near(corner(triangle, 2));
		});
	}

	std::vector<std::vector<KindMesh::Change*>> KindMesh::touching(std::vector<Change>& changes, PatchReport& report) {
		if (changes.size() == 1) {
			return std::vector(1, std::vector<Change*>{&changes.front()});
		}
		std::vector<std::size_t> group(changes.size());
		std::iota(group.begin(), group.end(), std::size_t{0});
		const auto rootOf = [&group](std::size_t at) {
			while (group[at] != at) {
				at = group[at] = group[group[at]];
			}
			return at;
		};
		SpaceGrid				  boxes; // two a change
		std::vector<std::int32_t> met;
		for (std::size_t at = 0; at < changes.size(); ++at) {
			for (std::size_t which = 0; which < 2; ++which) {
				const std::optional<SpaceBox>& box = *changes[at].boxes()[which];
				if (!box) {
					continue;
				}
				met.clear();
				boxes.find(*box, met, &report.boxesCompared);
				for (const std::int32_t other : met) {
					const std::size_t root = rootOf(at);
					const std::size_t otherRoot = rootOf(index(other) / 2);
					group[std::max(root, otherRoot)] = std::min(root, otherRoot);
				}
				boxes.insert(static_cast<std::int32_t>(2 * at + which), *box);
			}
		}
		std::vector<std::vector<Change*>> groups;
		std::vector<std::size_t>		  groupOf(changes.size()); // by root, the least of its group
		for (std::size_t at = 0; at < changes.size(); ++at) {
			const std::size_t root = rootOf(at);
			if (root == at) {
				groupOf[at] = groups.size();
				groups.emplace_back();
			}
			groups[groupOf[root]].push_back(&changes[at]);
		}
		return groups;
	}

	bool KindMesh::applyAlone(Change& change, PatchReport& report) {
		std::array<Change*, 1> alone{&change};
		if (fits(alone)) {
			Patch(*this, report).run(alone);
			return true;
		}
		if (!change.goes || !change.comes) {
			return false;
		}
		// From one part of the planet to another: a hole for each. With the first made, the triangles round the second may
		// be too wide, and there is no telling before.
		Change going{.ring = change.ring, .goes = change.goes};
		Change coming{.ring = change.ring, .comes = change.comes, .comesTo = change.comesTo};
		alone = {&going};
		std::array<Change*, 1> aloneThen{&coming};
		if (!fits(alone) || !fits(aloneThen)) {
			return false;
		}
		KindMesh	  before(*this);
		const PatchReport reportBefore = report;
		Patch(*this, report).run(alone);
		if (fits(aloneThen)) {
			Patch(*this, report).run(aloneThen);
			return true;
		}
		*this = std::move(before);
		report = reportBefore;
		return false;
	}

	PatchReport KindMesh::applyPatch(const PatchEdits& edits) {
		PatchReport report = patchGround(edits);
		updateLabels(report, workspace->labels);
		return report;
	}

	PatchReport KindMesh::patchGround(const PatchEdits& edits) {
		const auto check = [this](std::span<const Place> corners) {
			for (const Place& place : corners) {
				if (placeToward(planet, directionOf(place)) != place) {
					throw std::invalid_argument("KindMesh: a corner isn't a place on this planet");
				}
			}
		};
		for (const NavOutline& outline : edits.adds) {
			check(outline.ring);
		}
		for (const OutlineMove& move : edits.moves) {
			check(move.corners);
		}
		for (const DoorPortal& door : edits.doorAdds) {
			check(std::array{door.a, door.b});
		}
		// The first edit of each outline there is, by its id.
		struct Edit {
			RingId					  ring;
			const std::vector<Place>* corners; // nothing for a remove
		};
		std::vector<Edit> wanted;
		wanted.reserve(edits.removes.size() + edits.moves.size());
		for (const RingId ring : edits.removes) {
			wanted.push_back({ring, nullptr});
		}
		for (const OutlineMove& move : edits.moves) {
			wanted.push_back({move.ring, &move.corners});
		}
		std::erase_if(wanted, [this](const Edit& edit) {
			return edit.ring < 0 || index(edit.ring) >= outlines.size() || !outlines[index(edit.ring)];
		});
		std::ranges::stable_sort(wanted, {}, &Edit::ring);
		wanted.erase(std::ranges::unique(wanted, {}, &Edit::ring).begin(), wanted.end());

		PatchReport report;
		const auto	boxOf = [this](std::span<const Place> corners) {
			 return boxRound(planet, corners).grown(kReachMillimeters);
		};
		const auto refuseEdit = [&report](RingId ring) {
			++report.refused;
			report.kept.push_back(ring);
		};
		std::vector<Change> changes;
		changes.reserve(wanted.size() + edits.adds.size());
		for (const Edit& edit : wanted) {
			const Outline& old = outlineAt(edit.ring);
			const SpaceBox oldBox = old.box.grown(kReachMillimeters);
			if (edit.corners == nullptr) {
				changes.push_back({.ring = edit.ring, .goes = oldBox});
			} else if (SnappedOutline::canHold(*edit.corners)) {
				NavOutline moved = old.drawn;
				moved.ring = *edit.corners;
				changes.push_back({.ring = edit.ring, .goes = oldBox, .comes = std::move(moved), .comesTo = boxOf(*edit.corners)});
			} else {
				refuseEdit(edit.ring);
			}
		}
		for (const NavOutline& outline : edits.adds) {
			if (!SnappedOutline::canHold(outline.ring)) {
				++report.refused;
				report.added.push_back(kNoRing);
				continue;
			}
			const RingId ring = takeId(IdOf::Outline);
			outlines.growTo(index(ring) + 1);
			report.added.push_back(ring);
			changes.push_back({.ring = ring, .comes = outline, .comesTo = boxOf(outline.ring)});
		}

		for (const std::vector<Change*>& group : touching(changes, report)) {
			if (fits(group)) {
				Patch(*this, report).run(group);
				continue;
			}
			for (Change* change : group) {
				if (applyAlone(*change, report)) {
					continue;
				}
				if (change->goes) {
					refuseEdit(change->ring);
				} else {
					++report.refused;
					std::ranges::replace(report.added, change->ring, kNoRing);
				}
			}
		}
		// Not until now: an id a patch lets go of isn't given to one of its own adds.
		for (const Change& change : changes) {
			if (!outlines[index(change.ring)]) {
				giveBack(IdOf::Outline, change.ring);
			}
		}
		editDoors(edits, report);

		std::ranges::sort(report.changes, {}, &nav::ChangedTriangle::id);
		std::size_t kept = 0;
		for (const nav::ChangedTriangle& change : report.changes) {
			if (kept > 0 && report.changes[kept - 1].id == change.id) {
				report.changes[kept - 1].why |= change.why;
			} else {
				report.changes[kept++] = change;
			}
		}
		report.changes.resize(kept);
		// Only a triangle that stayed is a border one.
		for (nav::ChangedTriangle& change : report.changes) {
			if ((change.why & nav::kTriangleCreated) != 0) {
				change.why &= static_cast<std::uint8_t>(~nav::kTriangleBorder);
			}
		}
		// A door gone lets through whoever was too wide for it.
		report.opens = !edits.removes.empty() || !edits.moves.empty() || !edits.doorAdds.empty() || !edits.doorRemoves.empty() ||
					   !std::ranges::all_of(edits.adds, nav::onlyCloses<Place>);
		settle(report);
		return report;
	}

	bool KindMesh::belongs(const Link& link) const {
		return link.groundLeft != link.groundRight || link.detailedLeft != link.detailedRight ||
			   (link.groundLeft && std::ranges::any_of(link.sources, [this](const LinkSource& source) { return blocked(source); }));
	}

	std::int32_t KindMesh::linkWith(const LinkEnds& ends) const {
		return linkAt.find(keyOfEnds(ends), [&](std::int32_t link) {
			return links[index(link)].from == ends.first && links[index(link)].to == ends.second;
		});
	}

	std::int32_t KindMesh::vertexAt(const Place& place) const {
		return placeAt.find(keyOf(place), [&](std::int32_t at) { return places[index(at)] == place; });
	}

	SpaceBox KindMesh::triangleBox(std::int32_t triangle) const {
		return boxRound(planet, std::array{corner(triangle, 0), corner(triangle, 1), corner(triangle, 2)});
	}

	bool KindMesh::groundBeside(const Place& from, const Place& to, Side side, bool detailedOnly) const {
		return outlineGrid.any(boxAt(planet, directionOf(from) + directionOf(to)), [&](RingId ring) {
			const Outline& outline = outlineAt(ring);
			return !outline.drawn.blocked && (!detailedOnly || isDetailedGround(outline.drawn)) &&
				   outline.snapped.holdsBeside(outline.drawn.ring, from, to, side);
		});
	}

	bool KindMesh::groundIn(std::int32_t triangle, bool detailedOnly) const {
		const Place& first = corner(triangle, 0);
		const Place& second = corner(triangle, 1);
		const Place& third = corner(triangle, 2);
		return outlineGrid.any(boxAt(planet, directionOf(first) + directionOf(second) + directionOf(third)), [&](RingId ring) {
			const Outline& outline = outlineAt(ring);
			if (outline.drawn.blocked || (detailedOnly && !isDetailedGround(outline.drawn))) {
				return false;
			}
			// Ground may run on across a link through the middle. If so it is ground on both sides of the link, and if not the
			// link would be fixed.
			const SnappedOutline::Middle middle = outline.snapped.middleOf(outline.drawn.ring, first, second, third);
			return middle.on ? groundBeside(middle.on->start, middle.on->end, Side::Left, detailedOnly) : middle.inside;
		});
	}

	std::vector<RingId> KindMesh::coverBeside(const Place& from, const Place& to, Side side, bool isDetailed) const {
		std::vector<RingId> rings{kGroundToken};
		if (!isDetailed) {
			rings.push_back(kSparseToken);
		}
		outlineGrid.any(boxAt(planet, directionOf(from) + directionOf(to)), [&](RingId ring) {
			const Outline& outline = outlineAt(ring);
			if (outline.drawn.blocked && outline.snapped.holdsBeside(outline.drawn.ring, from, to, side)) {
				rings.push_back(ring);
			}
			return false;
		});
		sortUnique(rings);
		return rings;
	}

	FaceTags KindMesh::tagsOf(const std::vector<RingId>& rings) const {
		std::vector<Ranked> ranked;
		for (const RingId ring : rings) {
			if (ring >= 0) {
				const Outline& outline = outlineAt(ring);
				ranked.push_back({
					.provenance = outline.drawn.provenanceId,
					.opening = outline.drawn.openingId,
					.holeCapable = outline.drawn.holeCapable,
					.coverOnly = outline.drawn.coverOnly,
					.area = outline.snapped.area(),
					.corners = &outline.drawn.ring,
				});
			}
		}
		std::vector<const Ranked*> containing;
		for (const Ranked& ring : ranked) {
			containing.push_back(&ring);
		}
		return nav::classifyCover(containing, ranksBefore);
	}

	FaceTags KindMesh::tagsWithout(std::int32_t triangle, const std::function<bool(RingId)>& isLeftOut) const {
		const Cover&		over = covers[index(coverIds[index(triangle)])];
		std::vector<RingId> rings = over.rings;
		const auto			goes = [&](RingId ring) {
			 return ring >= 0 && isLeftOut(ring);
		};
		return std::erase_if(rings, goes) == 0 ? over.tags : tagsOf(rings);
	}

	// Counts as one use until dropped.
	std::int32_t KindMesh::useCover(const std::vector<RingId>& rings) {
		const std::uint32_t key = keyOfRings(rings);
		std::int32_t		cover = coverAt.find(key, [&](std::int32_t id) { return covers[index(id)].rings == rings; });
		if (cover < 0) {
			cover = takeId(IdOf::Cover);
			covers.make(index(cover)) = {rings, tagsOf(rings)};
			coverUses.growTo(covers.size());
			coverAt.insert(key, cover);
		}
		++coverUses.write(index(cover));
		return cover;
	}

	void KindMesh::dropCover(std::int32_t cover) {
		if (--coverUses.write(index(cover)) == 0) {
			coverAt.erase(keyOfRings(covers[index(cover)].rings), cover);
			giveBack(IdOf::Cover, cover);
		}
	}

	std::int64_t KindMesh::provenanceOf(const Link& link) const {
		std::int64_t lowest = std::numeric_limits<std::int64_t>::max();
		for (const LinkSource& source : link.sources) {
			if (makesEdge(link, source)) {
				lowest = std::min(lowest, outlineAt(lines[index(static_cast<std::int32_t>(source.line))].ring).drawn.provenanceId);
			}
		}
		return lowest;
	}

	std::vector<EdgeSource> KindMesh::edgeSources(std::int32_t triangle, int edge) const {
		std::vector<EdgeSource> found;
		if (const std::int32_t at = edgeLinks[index(triangle)][index(edge)]; at >= 0) {
			const Link& link = links[index(at)];
			for (const LinkSource& source : link.sources) {
				if (makesEdge(link, source)) {
					const Line& line = lines[index(static_cast<std::int32_t>(source.line))];
					found.push_back({line.ring, line.edge});
				}
			}
			std::ranges::sort(found);
		}
		return found;
	}

	void KindMesh::setEdge(std::int32_t triangle, int edge, std::int32_t neighbor, std::int32_t link) {
		NavTriangle& at = tris.write(index(triangle));
		at.neighbor[index(edge)] = neighbor;
		edgeLinks.write(index(triangle))[index(edge)] = link;
		at.edgeProvenance[index(edge)] = nav::kNoProvenance;
		if (link >= 0) {
			Link& along = links.write(index(link));
			at.edgeProvenance[index(edge)] = provenanceOf(along);
			along.halfEdges[sideOnLink(along, triangle, edge)] = triangle * 3 + edge;
		}
	}

	void KindMesh::legalize(std::vector<std::pair<std::int32_t, int>>& stack, std::vector<std::int32_t>& flipped) {
		while (!stack.empty()) {
			const auto [triangle, edge] = stack.back();
			stack.pop_back();
			const std::int32_t other = tris[index(triangle)].neighbor[index(edge)];
			if (other < 0 || edgeLinks[index(triangle)][index(edge)] >= 0) {
				continue;
			}
			const std::array<std::int32_t, 3>& back = tris[index(other)].neighbor;
			const auto						   otherEdge = static_cast<int>(std::ranges::find(back, triangle) - back.begin());
			if (inCircle(corner(triangle, 0), corner(triangle, 1), corner(triangle, 2), corner(other, previous3(otherEdge))) !=
				InCircle::Inside) {
				continue;
			}
			flip(triangle, edge);
			flipped.push_back(triangle);
			flipped.push_back(other);
			stack.insert(stack.end(), {{triangle, 0}, {triangle, 1}, {other, 1}, {other, 2}});
		}
	}

	// `triangle`, (start, end, apex), and the one across its edge, (end, start, far), become (apex, start, far) and (apex, far, end).
	void KindMesh::flip(std::int32_t triangle, int edge) {
		NavTriangle&	   first = tris.write(index(triangle));
		const std::int32_t other = first.neighbor[index(edge)];
		NavTriangle&	   second = tris.write(index(other));
		const auto		   back = static_cast<int>(std::ranges::find(second.neighbor, triangle) - second.neighbor.begin());
		triangleGrid.erase(triangle);
		triangleGrid.erase(other);

		struct Across {
			std::int32_t neighbor;
			std::int32_t link;
		};
		const auto across = [this](std::int32_t from, int at) {
			return Across{tris[index(from)].neighbor[index(at)], edgeLinks[index(from)][index(at)]};
		};
		const Across		endToApex = across(triangle, next3(edge));
		const Across		apexToStart = across(triangle, previous3(edge));
		const Across		startToFar = across(other, next3(back));
		const Across		farToEnd = across(other, previous3(back));
		const std::uint32_t start = first.v[index(edge)];
		const std::uint32_t end = first.v[index(next3(edge))];
		const std::uint32_t apex = first.v[index(previous3(edge))];
		const std::uint32_t far = second.v[index(previous3(back))];
		first.v = {apex, start, far};
		second.v = {apex, far, end};
		--placeUses.write(start);
		--placeUses.write(end);
		++placeUses.write(apex);
		++placeUses.write(far);
		setEdge(triangle, 0, apexToStart.neighbor, apexToStart.link);
		setEdge(triangle, 1, startToFar.neighbor, startToFar.link);
		setEdge(triangle, 2, other, kNone);
		setEdge(other, 0, triangle, kNone);
		setEdge(other, 1, farToEnd.neighbor, farToEnd.link);
		setEdge(other, 2, endToApex.neighbor, endToApex.link);
		if (startToFar.neighbor >= 0) {
			std::ranges::replace(tris.write(index(startToFar.neighbor)).neighbor, other, triangle);
		}
		if (endToApex.neighbor >= 0) {
			std::ranges::replace(tris.write(index(endToApex.neighbor)).neighbor, triangle, other);
		}
		triangleGrid.insert(triangle, triangleBox(triangle));
		triangleGrid.insert(other, triangleBox(other));
	}

	std::int32_t KindMesh::locateAmong(const Place& place, bool detailedOnly) const {
		std::int32_t		   best = kNone;
		std::optional<Corners> bestCorners;
		triangleGrid.anyAt(boxAt(planet, directionOf(place)).low, [&](std::int32_t triangle) {
			if (detailedOnly && !isDetailed(triangle)) {
				return false;
			}
			bool isInside = true; // and on no edge, so no other holds it
			for (int edge = 0; edge < 3; ++edge) {
				const Side side = sideOf(corner(triangle, edge), corner(triangle, next3(edge)), place);
				if (side == Side::Right) {
					return false;
				}
				isInside = isInside && side == Side::Left;
			}
			if (isInside) {
				best = triangle;
				return true;
			}
			Corners corners{corner(triangle, 0), corner(triangle, 1), corner(triangle, 2)};
			std::ranges::sort(corners);
			if (!bestCorners || corners < *bestCorners) {
				best = triangle;
				bestCorners = corners;
			}
			return false;
		});
		return best;
	}

	std::string KindMesh::validate() const {
		// One of its own, so that a mistake in the mesh's shows.
		SpaceGrid blockedOutlines;
		for (RingId ring = 0; ring < static_cast<RingId>(outlines.size()); ++ring) {
			if (outlines[index(ring)] && outlineAt(ring).drawn.blocked) {
				blockedOutlines.insert(ring, boxRound(planet, outlineAt(ring).drawn.ring).grown(kReachMillimeters));
			}
		}
		const auto isAll = [](const auto& kept, const std::vector<std::int32_t>& counted) {
			for (std::size_t at = 0; at < std::max(kept.size(), counted.size()); ++at) {
				if (kept.size() != counted.size() || kept[at] != counted[at]) {
					return false;
				}
			}
			return true;
		};
		std::vector<std::int32_t> uses(places.size(), 0);
		std::int32_t			  live = 0;
		std::size_t				  halfEdges = 0;
		for (std::int32_t triangle = 0; triangle < static_cast<std::int32_t>(tris.size()); ++triangle) {
			if (!triangleLive(triangle)) {
				continue;
			}
			++live;
			const auto wrong = [triangle](const char* what) {
				return "triangle " + std::to_string(triangle) + ": " + what;
			};
			const NavTriangle& at = tris[index(triangle)];
			if (sideOf(corner(triangle, 0), corner(triangle, 1), corner(triangle, 2)) != Side::Left) {
				return wrong("runs the wrong way round");
			}
			const bool			hasDetailed = groundIn(triangle, true);
			std::vector<RingId> inside;
			if (!hasDetailed) {
				inside.push_back(kSparseToken);
			}
			inside.push_back(kGroundToken);
			if (isDetailed(triangle) != hasDetailed) {
				return wrong("is of the wrong kind of ground");
			}
			std::vector<RingId> near;
			blockedOutlines.any(boxRound(planet, std::array{corner(triangle, 0), corner(triangle, 1), corner(triangle, 2)}), [&](RingId ring) {
				near.push_back(ring);
				return false;
			});
			std::ranges::sort(near);
			near.erase(std::ranges::unique(near).begin(), near.end());
			for (const RingId ring : near) {
				const SnappedOutline::Middle middle = outlineAt(ring).snapped.middleOf(
					outlineAt(ring).drawn.ring, corner(triangle, 0), corner(triangle, 1), corner(triangle, 2)
				);
				if (middle.on) {
					return wrong("a blocked outline runs through it");
				}
				if (middle.inside) {
					inside.push_back(ring);
				}
			}
			if (inside != cover(triangle)) {
				return wrong("isn't inside the outlines it says");
			}
			if (!groundIn(triangle, false)) {
				return wrong("isn't ground");
			}
			const FaceTags tags = tagsOf(inside);
			if (tags.blocker != at.faceBlocker || tags.opening != at.faceOpening) {
				return wrong("has the wrong tags");
			}
			for (int edge = 0; edge < 3; ++edge) {
				++uses[at.v[index(edge)]];
				const std::int32_t neighbor = at.neighbor[index(edge)];
				const std::int32_t link = edgeLinks[index(triangle)][index(edge)];
				int				   back = 0;
				if (neighbor >= 0) {
					const NavTriangle& other = tris[index(neighbor)];
					while (back < 3 && other.neighbor[index(back)] != triangle) {
						++back;
					}
					if (!triangleLive(neighbor) || back == 3 || other.v[index(back)] != at.v[index(next3(edge))] ||
						other.v[index(next3(back))] != at.v[index(edge)] || edgeLinks[index(neighbor)][index(back)] != link) {
						return wrong("and its neighbour disagree");
					}
				}
				if (link < 0) {
					if (neighbor < 0) {
						return wrong("ends where no outline runs");
					}
					if (cover(triangle) != cover(neighbor)) {
						return wrong("is inside other outlines than its neighbour with nothing between them");
					}
					if (inCircle(corner(triangle, 0), corner(triangle, 1), corner(triangle, 2), corner(neighbor, previous3(back))) ==
						InCircle::Inside) {
						return wrong("fails the circle test");
					}
					continue;
				}
				++halfEdges;
				const Link&		  along = links[index(link)];
				const std::size_t side = sideOnLink(along, triangle, edge);
				const LinkEnds	  ends = std::minmax(corner(triangle, edge), corner(triangle, next3(edge)));
				if (ends != LinkEnds{along.from, along.to} || along.halfEdges[side] != triangle * 3 + edge) {
					return wrong("isn't on the link it says");
				}
				if ((neighbor >= 0) != (side == 0 ? along.groundRight : along.groundLeft)) {
					return wrong("has ground across an edge and no neighbour, or the other way about");
				}
				if (at.edgeProvenance[index(edge)] != provenanceOf(along)) {
					return wrong("has the wrong provenance on an edge");
				}
			}
		}
		if (live != liveTriangles || !isAll(placeUses, uses)) {
			return "the counts of triangles are off";
		}
		std::vector<std::int32_t> endings(places.size(), 0);
		std::vector<std::int32_t> openLinks(lines.size(), 0);
		std::vector<std::int32_t> sparseLinks(lines.size(), 0);
		for (std::int32_t at = 0; at < static_cast<std::int32_t>(links.size()); ++at) {
			const Link& link = links[index(at)];
			if (link.sources.empty()) {
				continue; // let go
			}
			if (linkWith({link.from, link.to}) != at) {
				return "a link can't be found by its ends";
			}
			if (link.groundLeft != groundBeside(link.from, link.to, Side::Left, false) ||
				link.groundRight != groundBeside(link.from, link.to, Side::Right, false) ||
				link.detailedLeft != groundBeside(link.from, link.to, Side::Left, true) ||
				link.detailedRight != groundBeside(link.from, link.to, Side::Right, true) || link.fixed != belongs(link)) {
				return "a link has the wrong ground beside it";
			}
			if (!(link.groundLeft && link.groundRight)) {
				for (const LinkSource& source : link.sources) {
					++openLinks[index(static_cast<std::int32_t>(source.line))];
				}
			}
			if (!(link.detailedLeft && link.detailedRight)) {
				for (const LinkSource& source : link.sources) {
					++sparseLinks[index(static_cast<std::int32_t>(source.line))];
				}
			}
			if (!link.fixed) {
				if (link.halfEdges != std::array{kNone, kNone}) {
					return "a link that isn't fixed has a triangle";
				}
				continue;
			}
			for (const Place& end : {link.from, link.to}) {
				const std::int32_t vertex = vertexAt(end);
				if (vertex < 0) {
					return "a fixed link ends where there is no vertex";
				}
				++endings[index(vertex)];
			}
			// With every edge of a triangle accounted for above, a fixed link with a triangle on each side that is ground
			// leaves no hole.
			if ((link.halfEdges[0] >= 0) != link.groundLeft || (link.halfEdges[1] >= 0) != link.groundRight) {
				return "ground beside a link has no triangle";
			}
			halfEdges -= (link.groundLeft ? 1U : 0U) + (link.groundRight ? 1U : 0U);
		}
		for (std::size_t line = 0; line < lines.size(); ++line) {
			if (openLinks[line] != lines[line].openLinks || sparseLinks[line] != lines[line].sparseLinks) {
				return "an edge has the wrong count of links with a side that isn't ground";
			}
		}
		if (halfEdges != 0) {
			return "a triangle lies on a link that is gone";
		}
		if (!isAll(fixedLinksAt, endings) ||
			!std::ranges::equal(endings, uses, [](std::int32_t ending, std::int32_t used) { return (ending > 0) == (used > 0); })) {
			return "the mesh's places aren't its fixed links' ends";
		}
		return validateReads();
	}

} // namespace geometry::globe
