#include "PatchableMesh.h"
#include "Spots.h"

#include <glm/common.hpp>

#include <algorithm>
#include <cassert>
#include <cstdlib>
#include <iterator>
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

		// Further than this from the ground's edge, no cut there can change what the edge runs through.
		constexpr double kDeepMillimeters = 24.0;

		// Within this of the ground's edge, the mesh doesn't tell on which side of the edge as it is now cut a place is: the
		// edge may have moved over it.
		constexpr double kDoubtMillimeters = 6.0;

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
	struct PatchableMesh::Change {
		RingId					  ring = kNoRing;
		std::optional<SpaceBox>	  goes = std::nullopt; // the box of the outline as it is
		std::optional<NavOutline> comes = std::nullopt;
		std::optional<SpaceBox>	  comesTo = std::nullopt;

		std::array<const std::optional<SpaceBox>*, 2> boxes() const { return {&goes, &comesTo}; }
	};

	// One hole: takes the triangles the changes touch out of the mesh and fills in new ones.
	class PatchableMesh::Patch {
	  public:
		Patch(PatchableMesh& mesh, PatchReport& report)
			: mesh(mesh),
			  report(report) {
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
			if (mesh.onlyGrows) {
				touchOldEdge(changes);
				gatherOldEdge();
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
			if (!doubtful.empty()) {
				settleDoubts();
				empty();
				openHole();
				fill();
			}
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
			bool		 fixed;
			int			 turn; // turnOf the edge as it was, wherever carryEdge has moved it
			bool		 edge; // whether any ran here, though two that close a gap or a sliver leave no turn
			bool		 changed = false;
		};

		struct Gone {
			RingId	 ring;
			bool	 blocked;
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

		// 1 when the edge of the ground runs along a link with ground on the left, -1 on the right, and 0 when it is no edge.
		template <typename Beside>
		static int turnOf(const Beside& link) {
			return (link.groundLeft ? 1 : 0) - (link.groundRight ? 1 : 0);
		}

		// Remembers how a link was before this patch changes it.
		void touch(std::int32_t link) {
			if (mesh.linkNotes[index(link)].touchedAt < 0) {
				mesh.linkNotes.write(index(link)).touchedAt = static_cast<std::int32_t>(touched.size());
				const Link& now = mesh.links[index(link)];
				const int	turn = turnOf(now);
				touched.push_back(
					{link, touchedSources.size(), now.sources.size(), now.groundLeft, now.groundRight, now.fixed, turn, turn != 0}
				);
				touchedSources.insert(touchedSources.end(), now.sources.begin(), now.sources.end());
			}
		}

		std::int32_t linkBetween(const Place& start, const Place& end) {
			const LinkEnds ends = std::minmax(start, end);
			std::int32_t   found = mesh.linkWith(ends);
			if (found < 0) {
				const Link link{ends.first, ends.second};
				if (mesh.freeLinks.empty()) {
					found = static_cast<std::int32_t>(mesh.links.size());
					mesh.links.push_back(link);
					mesh.linkNotes.push_back({});
				} else {
					found = mesh.freeLinks.back();
					mesh.freeLinks.pop_back();
					mesh.links.write(index(found)) = link;
				}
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
			const Outline& outline = *mesh.outlines[index(at.ring)];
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
			const std::vector<Place>& corners = mesh.outlines[index(at.ring)]->drawn.ring;
			return {spotOf(mesh.planet, corners[index(at.edge)]), spotOf(mesh.planet, corners[(index(at.edge) + 1) % corners.size()])};
		}

		void retire(RingId ring) {
			const Outline& outline = *mesh.outlines[index(ring)];
			for (const std::int32_t line : outline.lines) {
				takeOff(line, chainOf(line));
				edited.push_back(spotsOf(line));
				mesh.lineGrid.erase(line);
				goneLines.push_back(line);
			}
			mesh.outlineGrid.erase(ring);
			if (const std::int64_t tag = outline.drawn.provenanceId; nav::isBlockerGroupTag(tag) && mesh.groupOutline(tag) == ring) {
				mesh.blockerGroupOutlines.erase(keyOfGroup(tag), ring);
			}
			gone.push_back({ring, outline.drawn.blocked, outline.box});
			mesh.outlines.write(index(ring)) = {};
		}

		// Adds what the edges of an outline that comes change to `edited`. Before any comes.
		void noteEdits(const std::vector<Place>& corners) {
			for (std::size_t edge = 0; edge < corners.size(); ++edge) {
				const Place&   from = corners[edge];
				const Place&   to = corners[(edge + 1) % corners.size()];
				const SpotLine spots{spotOf(mesh.planet, from), spotOf(mesh.planet, to)};
				if (mesh.onlyGrows && from != to && onOneSide(mesh.planet, from, to)) {
					noteShallow(spots);
				} else {
					edited.push_back(spots);
				}
			}
		}

		// All of the ground's edge that any question here can be about.
		void touchOldEdge(std::span<Change* const> changes) {
			for (const Change* change : changes) {
				for (const std::int32_t link : mesh.edgeLinksNear(change->comesTo->grown(static_cast<std::int64_t>(kDeepMillimeters)))) {
					touch(link);
				}
			}
		}

		// Makes `oldEdge` the edge of the ground there was, where it runs as now cut. Dozens of lines can share a link of it
		// along a wall, so finding it through them again for every question costs far more.
		void gatherOldEdge() {
			oldEdge.clear();
			for (const Touched& before : touched) {
				if (const Link& link = mesh.links[index(before.link)]; before.edge && !link.sources.empty()) {
					oldEdge.add({spotOf(mesh.planet, link.from), spotOf(mesh.planet, link.to)});
				}
			}
		}

		// Finds the stretches of a line within `reach` of `oldEdge`. Calls `visit` with the start and the end of every stretch
		// between them, from 0 to 1 along the line, and at last with 1 and 1.
		template <typename Visit>
		void forEachClearStretch(const SpotLine& spots, double reach, const Visit& visit) {
			const PlainVector3 way = spots.to - spots.from;
			const PlainVector3 along = way * (1.0 / lengthOf(way));
			const PlainVector3 normal = cross(spots.from, along);
			const PlainVector3 aside = normal * (1.0 / lengthOf(normal));
			const auto		   flat = [&](const PlainVector3& spot) {
				const PlainVector3 gap = spot - spots.from;
				return glm::dvec2(dot(gap, along), dot(gap, aside));
			};
			const FlatLine line{glm::dvec2(0.0), glm::dvec2(lengthOf(way), 0.0)};
			shallow.clear();
			oldEdge.forEachNear(spots, reach, [&](const SpotLine& edge) {
				if (const std::pair<double, double> stretch = stretchNear(line, {flat(edge.from), flat(edge.to)}, reach);
					stretch.first <= stretch.second) {
					shallow.push_back(stretch);
				}
			});
			shallow.emplace_back(1.0, 1.0);
			std::ranges::sort(shallow);
			double reached = 0.0;
			for (const auto& [first, second] : shallow) {
				if (first > reached) {
					visit(reached, first);
				}
				reached = std::max(reached, second);
			}
			visit(1.0, 1.0);
		}

		static PlainVector3 spotAlong(const SpotLine& spots, double share) {
			const PlainVector3 spot = spots.from + (spots.to - spots.from) * share;
			return spot * (lengthOf(spots.from) / lengthOf(spot));
		}

		// Whether a clear stretch of a line was in ground: it was all of it, or none.
		bool wasInGround(const SpotLine& spots, double start, double end) const {
			return mesh.locate(placeToward(mesh.planet, wholeOf(spotAlong(spots, (start + end) / 2.0)))) >= 0;
		}

		// The stretches of a line that aren't deep in the ground there is.
		void noteShallow(const SpotLine& spots) {
			double start = 0.0;
			forEachClearStretch(spots, kDeepMillimeters, [&](double first, double second) {
				if (first == second || wasInGround(spots, first, second)) {
					if (first > start) {
						edited.push_back({spotAlong(spots, start), spotAlong(spots, first)});
					}
					start = second;
				}
			});
		}

		void enroll(RingId ring, NavOutline&& drawn) {
			SnappedOutline	 snapped(mesh.planet, drawn.ring);
			const SpaceBox	 box = boxRound(mesh.planet, drawn.ring);
			Shared<Outline>& slot = mesh.outlines.write(index(ring));
			slot = Shared<Outline>::of(Outline{std::move(drawn), std::move(snapped), box, {}});
			Outline&				  outline = slot.write();
			const std::vector<Place>& corners = outline.drawn.ring;
			outline.lines.reserve(corners.size());
			for (std::size_t edge = 0; edge < corners.size(); ++edge) {
				std::int32_t line = kNone;
				if (mesh.freeLines.empty()) {
					line = static_cast<std::int32_t>(mesh.lines.size());
					mesh.lines.push_back({});
				} else {
					line = mesh.freeLines.back();
					mesh.freeLines.pop_back();
				}
				mesh.lines.write(index(line)) = {ring, static_cast<std::int32_t>(edge)};
				outline.lines.push_back(line);
				const SpaceBox lineBox = boxRound(mesh.planet, std::array{corners[edge], corners[(edge + 1) % corners.size()]});
				mesh.lineGrid.insert(line, lineBox);
				putOn(line, chainOf(line));
			}
			mesh.outlineGrid.insert(ring, box);
			if (const std::int64_t tag = outline.drawn.provenanceId; nav::isBlockerGroupTag(tag)) {
				if (const RingId other = mesh.groupOutline(tag); other != kNoRing) {
					assert(other != ring); // retire took its entry out
					mesh.blockerGroupOutlines.erase(keyOfGroup(tag), other);
				}
				mesh.blockerGroupOutlines.insert(keyOfGroup(tag), ring);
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
				const std::vector<Place>& corners = mesh.outlines[index(at.ring)]->drawn.ring;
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
				const std::vector<Place>& corners = mesh.outlines[index(at.ring)]->drawn.ring;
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
			if (mesh.onlyGrows) {
				carryEdge(line, changed(before), changed(chain));
			}
			takeOff(line, changed(before));
			putOn(line, changed(chain));
			const Line& at = mesh.lines[index(line)];
			mesh.outlines.write(index(at.ring)).write().snapped.setChain(index(at.edge), chain.size() == 2 ? std::vector<Place>{} : chain);
		}

		// For a mesh that only grows: moves the ground's edge with a line it runs along. A line keeps every place it ran through,
		// so what was one link is now the links between the same two places, and an edge that was closed still is. Where several
		// lines ran along the link and part, the edge goes with the first.
		void carryEdge(std::int32_t line, std::span<const Place> before, std::span<const Place> now) {
			auto at = now.begin();
			forEachLinkOn(before, [&](std::int32_t link, bool forward) {
				touch(link);
				const auto						  was = index(mesh.linkNotes[index(link)].touchedAt);
				const std::span<const LinkSource> sources = sourcesOf(touched[was]);
				const int						  turn = turnOf(touched[was]);
				if (turn == 0 || sources.empty() || sources.front().line != line) {
					return;
				}
				touched[was].turn -= turn;
				const Place start = forward ? mesh.links[index(link)].from : mesh.links[index(link)].to;
				const Place end = forward ? mesh.links[index(link)].to : mesh.links[index(link)].from;
				const auto	first = std::find(at, now.end(), start);
				at = std::find(first, now.end(), end);
				if (at == now.end()) {
					throw std::logic_error("PatchableMesh: a line lost a place it ran through");
				}
				forEachLinkOn(std::span(first, at + 1), [&](std::int32_t part, bool partForward) {
					touch(part);
					Touched& to = touched[index(mesh.linkNotes[index(part)].touchedAt)];
					to.turn += partForward == forward ? turn : -turn;
					to.edge = true;
				});
			});
		}

		// For a mesh that only grows. A link with ground on both sides or on neither is no edge, and says ground on both.
		//
		// What was ground is known from the edge it had, wherever that went, and not from the outlines that made it. An edge of
		// a new outline doesn't cross that, so the whole of it was in ground if any of it was. When all of it is too near the old
		// edge to tell, it is an edge until settleDoubts.
		void growGround(const Touched& before) {
			const Link& link = mesh.links[index(before.link)];
			if (link.sources.empty()) {
				setGround(before.link, false, false);
				return;
			}
			const auto comes = [&](Side side) {
				return std::ranges::any_of(groundCome, [&](const Outline* outline) {
					return outline->snapped.holdsBeside(outline->drawn.ring, link.from, link.to, side);
				});
			};
			bool groundLeft = before.turn > 0 || comes(Side::Left);
			bool groundRight = before.turn < 0 || comes(Side::Right);
			if (before.turn == 0 && groundLeft != groundRight) {
				const SpotLine		spots{spotOf(mesh.planet, link.from), spotOf(mesh.planet, link.to)};
				std::optional<bool> wasGround;
				forEachClearStretch(spots, kDoubtMillimeters, [&](double start, double end) {
					if (!wasGround && end > start) {
						wasGround = wasInGround(spots, start, end);
					}
				});
				if (!wasGround) {
					doubtful.push_back(before.link);
				} else if (*wasGround) {
					groundLeft = groundRight = true;
				}
			}
			if (groundLeft == groundRight) {
				groundLeft = groundRight = true;
			}
			setGround(before.link, groundLeft, groundRight);
		}

		void setGround(std::int32_t link, bool left, bool right) {
			if (const Link& at = mesh.links[index(link)]; at.groundLeft != left || at.groundRight != right) {
				Link& changed = mesh.links.write(index(link));
				changed.groundLeft = left;
				changed.groundRight = right;
			}
		}

		// Reads which side of every link this patch may have changed is ground, and finds the links it did change.
		void readGround() {
			std::vector<std::int32_t> inside;
			for (const Gone& outline : gone) {
				if (!outline.blocked) {
					groundGoes = true;
					mesh.lineGrid.find(outline.box, inside);
				}
			}
			const std::size_t under = inside.size();
			for (const RingId ring : come) {
				if (const Outline& outline = *mesh.outlines[index(ring)]; !outline.drawn.blocked) {
					groundCome.push_back(&outline);
					if (!mesh.onlyGrows) { // what touchOldEdge touched is all there is
						mesh.lineGrid.find(outline.box, inside);
					}
				}
			}
			// More ground makes no difference where there is ground on both sides.
			inside.erase(
				std::remove_if(
					inside.begin() + static_cast<std::ptrdiff_t>(under),
					inside.end(),
					[this](std::int32_t line) { return mesh.lines[index(line)].openLinks == 0; }
				),
				inside.end()
			);
			sortUnique(inside);
			for (const std::int32_t line : inside) {
				forEachLinkOn(chainOf(line), [&](std::int32_t link, bool) {
					if (const Link& at = mesh.links[index(link)]; groundGoes || !(at.groundLeft && at.groundRight)) {
						touch(link);
					}
				});
			}

			if (mesh.onlyGrows) {
				gatherOldEdge();
				for (const Touched& before : touched) {
					growGround(before);
				}
			}
			for (Touched& before : touched) {
				const bool sameSources = std::ranges::equal(mesh.links[index(before.link)].sources, sourcesOf(before));
				if (!mesh.onlyGrows) {
					const Link& now = mesh.links[index(before.link)];
					const bool	sameButNew = sameSources || isSameButNew(now.sources, sourcesOf(before));
					const bool	left = isGround(now, before, Side::Left, sameButNew);
					const bool	right = isGround(now, before, Side::Right, sameButNew);
					setGround(before.link, left, right);
				}
				if (const bool fixed = mesh.belongs(mesh.links[index(before.link)]); fixed != mesh.links[index(before.link)].fixed) {
					mesh.links.write(index(before.link)).fixed = fixed;
				}
				const Link& link = mesh.links[index(before.link)];
				const bool	wasOpen = !(before.groundLeft && before.groundRight);
				const bool	isOpen = !(link.groundLeft && link.groundRight);
				if (!sameSources || wasOpen != isOpen) {
					countOpen(wasOpen ? sourcesOf(before) : std::span<const LinkSource>{}, -1);
					countOpen(isOpen ? std::span(link.sources) : std::span<const LinkSource>{}, 1);
				}
				before.changed = (link.fixed || before.fixed) && (link.fixed != before.fixed || link.groundLeft != before.groundLeft ||
																  link.groundRight != before.groundRight || !sameSources);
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
			// settleDoubts reads the edge as it was, and some of that went to links that were none and now aren't.
			if (!doubtful.empty()) {
				for (Touched& before : touched) {
					before.changed = before.changed || (before.turn != 0 && !mesh.links[index(before.link)].fixed);
				}
			}
		}

		void countOpen(std::span<const LinkSource> sources, std::int32_t more) {
			for (const LinkSource& source : sources) {
				mesh.lines.write(index(static_cast<std::int32_t>(source.line))).openLinks += more;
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
		bool isGround(const Link& link, const Touched& before, Side side, bool sameButNew) const {
			if (link.sources.empty()) {
				return false;
			}
			const bool was = side == Side::Left ? before.groundLeft : before.groundRight;
			if (!sameButNew || (was && groundGoes)) {
				return mesh.groundBeside(link.from, link.to, side);
			}
			return was || std::ranges::any_of(groundCome, [&](const Outline* outline) {
					   return outline->snapped.holdsBeside(outline->drawn.ring, link.from, link.to, side);
				   });
		}

		void take(std::int32_t triangle) {
			if (!isTaken(triangle)) {
				mesh.marks.write(index(triangle)) = 1;
				hole.push_back(triangle);
			}
		}

		bool isTaken(std::int32_t triangle) const { return mesh.marks[index(triangle)] != 0; }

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
						(outline.blocked ? std::ranges::binary_search(mesh.cover(triangle), outline.ring) : !mesh.groundIn(triangle))) {
						take(triangle);
					}
				}
			}
			for (const RingId ring : come) {
				const Outline& outline = *mesh.outlines[index(ring)];
				if (!outline.drawn.blocked) {
					continue;
				}
				for (const std::int32_t triangle : trianglesIn(outline.box)) {
					if (!isTaken(triangle) && insideOf(outline, triangle)) {
						take(triangle);
					}
				}
			}
			std::ranges::sort(hole);
		}

		std::uint32_t fillPlace(std::uint32_t vertex) {
			if (mesh.scratchAt[vertex] < 0) {
				mesh.scratchAt.write(vertex) = static_cast<std::int32_t>(fillPlaces.size());
				fillPlaces.push_back(mesh.places[vertex]);
				fillVertices.push_back(vertex);
			}
			return static_cast<std::uint32_t>(mesh.scratchAt[vertex]);
		}

		// Whether it wasn't among the walls yet.
		bool wallIn(std::int32_t link) { return !std::exchange(mesh.linkNotes.write(index(link)).isWalled, true); }

		void addLink(std::int32_t link) {
			if (wallIn(link)) {
				const Link&			at = mesh.links[index(link)];
				const std::uint32_t from = meshPlace(at.from);
				const std::uint32_t to = meshPlace(at.to);
				if (!at.fixed) { // its ends may be vertices for nothing else
					bare.insert(bare.end(), {from, to});
				}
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
							throw std::logic_error("PatchableMesh: a changed link beside a kept triangle");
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
				if (before.changed && (mesh.links[index(before.link)].fixed || (before.turn != 0 && !doubtful.empty()))) {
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
			buildConstrainedDelaunay(mesh.planet, fillPlaces, constraints, mesh.workspace.triangulation, filling);
		}

		// Takes back what fill did, but for the filling.
		void empty() {
			for (const std::uint32_t vertex : fillVertices) {
				mesh.scratchAt.write(vertex) = kNone;
			}
			for (const Wall& wall : walls) {
				if (wall.link >= 0) {
					mesh.linkNotes.write(index(wall.link)).isWalled = false;
				}
			}
			fillPlaces.clear();
			fillVertices.clear();
			walls.clear();
			rims.clear();
		}

		// Whether there was ground on both sides of a doubtful link is seen from what the filling has round it, which holds the
		// edge as it was too: all that can be reached without crossing that or a kept triangle was ground, or none was. A link in
		// what was is no edge.
		void settleDoubts() {
			std::ranges::sort(doubtful);
			std::vector<std::uint8_t> reached(filling.triangles.size(), 0);
			std::vector<std::int32_t> walk;
			std::vector<std::int32_t> crossed;
			for (std::size_t seed = 0; seed < filling.triangles.size(); ++seed) {
				if (reached[seed] != 0) {
					continue;
				}
				bool wasGround = false;
				bool wasNone = false;
				crossed.clear();
				reached[seed] = 1;
				walk.push_back(static_cast<std::int32_t>(seed));
				while (!walk.empty()) {
					const CdtTriangle& at = filling.triangles[index(walk.back())];
					walk.pop_back();
					for (std::size_t edge = 0; edge < 3; ++edge) {
						const Wall* wall = at.constraint[edge] >= 0 ? &walls[index(at.constraint[edge])] : nullptr;
						if (wall != nullptr && wall->rim >= 0) {
							wasGround = wasGround || at.v[edge] == wall->from;
							continue;
						}
						if (wall != nullptr && !std::ranges::binary_search(doubtful, wall->link)) {
							const Link& link = mesh.links[index(wall->link)];
							const int	touchedAt = mesh.linkNotes[index(wall->link)].touchedAt;
							const int	turn = touchedAt >= 0 ? touched[index(touchedAt)].turn : turnOf(link);
							const bool	onLeft = fillPlaces[at.v[edge]] == link.from;
							(turn == (onLeft ? 1 : -1) ? wasGround : wasNone) = true;
							continue;
						}
						if (wall != nullptr) {
							crossed.push_back(wall->link);
						}
						if (const std::int32_t next = at.neighbor[edge]; next >= 0 && reached[index(next)] == 0) {
							reached[index(next)] = 1;
							walk.push_back(next);
						}
					}
				}
				if (!wasGround || crossed.empty()) {
					continue;
				}
				if (wasNone) {
					throw std::logic_error("PatchableMesh: an edge of the ground that doesn't close");
				}
				sortUnique(crossed);
				for (const std::int32_t link : crossed) {
					dissolve(link);
				}
			}
			doubtful.clear();
		}

		// A link this patch made an edge is none.
		void dissolve(std::int32_t id) {
			Link& link = mesh.links.write(index(id));
			link.groundLeft = link.groundRight = true;
			link.fixed = false;
			countOpen(link.sources, -1);
			for (const Place& end : {link.from, link.to}) {
				const std::uint32_t at = meshPlace(end);
				if (--mesh.fixedLinksAt.write(at) == 0) {
					bare.push_back(at);
				}
			}
			Touched& before = touched[index(mesh.linkNotes[index(id)].touchedAt)];
			before.changed = before.fixed;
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
							throw std::logic_error("PatchableMesh: a place lies on a link");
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
							cover = mesh.coverBeside(link.from, link.to, side);
						}
					}
				}
				if (wanted == unwanted) {
					throw std::logic_error("PatchableMesh: a hole that doesn't close");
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
			mesh.marks.write(index(triangle)) = 0;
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
			--mesh.liveTriangles;
			note(triangle, nav::kTriangleFreed);
		}

		std::uint32_t meshPlace(const Place& place) {
			if (const std::int32_t found = mesh.vertexAt(place); found >= 0) {
				return static_cast<std::uint32_t>(found);
			}
			std::uint32_t at = 0;
			if (mesh.freePlaces.empty()) {
				at = static_cast<std::uint32_t>(mesh.places.size());
				mesh.places.push_back(place);
				mesh.placeUses.push_back(0);
				mesh.fixedLinksAt.push_back(0);
				mesh.scratchAt.push_back(kNone);
			} else {
				at = mesh.freePlaces.back();
				mesh.freePlaces.pop_back();
				mesh.places.write(at) = place;
			}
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
				} else if (!mesh.freeTriangles.empty()) {
					id = mesh.freeTriangles.back();
					mesh.freeTriangles.pop_back();
				} else {
					id = static_cast<std::int32_t>(mesh.tris.size());
					mesh.tris.push_back({});
					mesh.edgeLinks.push_back({kNone, kNone, kNone});
					mesh.coverIds.push_back(kNone);
					mesh.live.push_back(0);
					mesh.marks.push_back(0);
				}
				idOf[at] = id;
				const std::int32_t cover = coverOfRegion[index(regionOf[at])];
				++mesh.covers.write(index(cover)).uses;
				mesh.coverIds.write(index(id)) = cover;
				mesh.live.write(index(id)) = 1;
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
				mesh.freeTriangles.push_back(hole[reused]);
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
				throw std::logic_error("PatchableMesh: a kept triangle with no ground left beside it");
			}
			std::vector<std::int32_t> flipped;
			mesh.legalize(rimEdges, flipped);
			for (const std::int32_t triangle : flipped) {
				note(triangle, nav::kTriangleFreed | nav::kTriangleCreated);
				noteBox(triangle); // flips only cut the same ground otherwise
				for (const std::int32_t neighbor : mesh.tris[index(triangle)].neighbor) {
					if (neighbor >= 0) {
						note(neighbor, nav::kTriangleBorder);
					}
				}
			}
		}

		void note(std::int32_t triangle, int why) { report.changes.push_back({triangle, static_cast<std::uint8_t>(why)}); }

		// In a mesh that only grows, a line that is an edge nowhere never is again, and is cut no more.
		void letGoOfBuried() {
			std::vector<std::int32_t> maybe;
			for (const LinkSource& source : touchedSources) {
				maybe.push_back(static_cast<std::int32_t>(source.line));
			}
			for (const RingId ring : come) {
				const std::vector<std::int32_t>& own = mesh.outlines[index(ring)]->lines;
				maybe.insert(maybe.end(), own.begin(), own.end());
			}
			sortUnique(maybe);
			for (const std::int32_t line : maybe) {
				if (mesh.lines[index(line)].openLinks == 0) {
					mesh.lineGrid.erase(line);
					takeOff(line, chainOf(line));
				}
			}
		}

		// Lets go of what nothing uses any more. Until now none of it could be given to anything new, so a link's sources
		// from before and after could be told apart.
		void forget() {
			empty();
			if (mesh.onlyGrows) {
				letGoOfBuried();
			}
			emptied.insert(emptied.end(), bare.begin(), bare.end());
			sortUnique(emptied);
			for (const std::uint32_t at : emptied) {
				if (mesh.placeUses[at] == 0 && mesh.fixedLinksAt[at] == 0) {
					mesh.placeAt.erase(keyOf(mesh.places[at]), static_cast<std::int32_t>(at));
					mesh.freePlaces.push_back(at);
				}
			}
			for (const Touched& before : touched) {
				const Link& link = mesh.links[index(before.link)];
				mesh.linkNotes.write(index(before.link)).touchedAt = kNone;
				if (const bool was = before.groundLeft != before.groundRight; was != (link.groundLeft != link.groundRight)) {
					if (was) {
						mesh.groundEdges.erase(before.link);
					} else {
						mesh.groundEdges.insert(before.link, boxRound(mesh.planet, std::array{link.from, link.to}));
					}
				}
				if (link.sources.empty()) {
					mesh.linkAt.erase(keyOfEnds({link.from, link.to}), before.link);
					mesh.freeLinks.push_back(before.link);
				}
			}
			for (const std::int32_t line : goneLines) {
				mesh.freeLines.push_back(line);
			}
		}

		PatchableMesh& mesh;
		PatchReport&   report;

		std::vector<SpotLine>				   edited;	// every line that went or came, or the stretches of it that matter
		NearLines							   oldEdge; // for a mesh that only grows
		std::vector<std::pair<double, double>> shallow; // forEachClearStretch's
		std::vector<std::int32_t>			   goneLines;
		std::vector<Gone>					   gone;
		std::vector<RingId>					   come;

		std::vector<Place>			chain; // cut's, of the line it is at
		std::vector<Place>			farOff;
		std::vector<Place>			joined;
		std::vector<const Outline*> groundCome;
		bool						groundGoes = false;
		std::vector<Touched>		touched;
		std::vector<LinkSource>		touchedSources;
		std::vector<std::int32_t>	doubtful; // links growGround can't tell of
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

	PatchableMesh::PatchableMesh(const Planet& planet, const PatchableMeshArgs& args)
		: planet(planet),
		  maxClearance(args.maxClearanceMillimeters),
		  onlyGrows(args.onlyGrows) {}

	bool PatchableMesh::fits(std::span<const Change* const> changes) const {
		const auto goingOf = [this](const Change& change) -> std::span<const Place> {
			return change.goes ? std::span(outlines[index(change.ring)]->drawn.ring) : std::span<const Place>{};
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

	std::vector<std::vector<PatchableMesh::Change*>> PatchableMesh::touching(std::vector<Change>& changes, PatchReport& report) {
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

	bool PatchableMesh::applyAlone(Change& change, PatchReport& report) {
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
		PatchableMesh	  before(*this);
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

	PatchReport PatchableMesh::applyPatch(const PatchEdits& edits) {
		if (onlyGrows && (!edits.removes.empty() || !edits.moves.empty() || std::ranges::any_of(edits.adds, &NavOutline::blocked))) {
			throw std::invalid_argument("PatchableMesh: more than new ground for a mesh that only grows");
		}
		const auto check = [this](std::span<const Place> corners) {
			for (const Place& place : corners) {
				if (placeToward(planet, directionOf(place)) != place) {
					throw std::invalid_argument("PatchableMesh: a corner isn't a place on this planet");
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
			const Outline& old = *outlines[index(edit.ring)];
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
			auto ring = static_cast<RingId>(outlines.size());
			if (freeOutlines.empty()) {
				outlines.push_back({});
			} else {
				ring = freeOutlines.back();
				freeOutlines.pop_back();
			}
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
				freeOutlines.push_back(change.ring);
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

	bool PatchableMesh::belongs(const Link& link) const {
		return link.groundLeft != link.groundRight ||
			   (link.groundLeft && std::ranges::any_of(link.sources, [this](const LinkSource& source) { return blocked(source); }));
	}

	std::int32_t PatchableMesh::linkWith(const LinkEnds& ends) const {
		return linkAt.find(keyOfEnds(ends), [&](std::int32_t link) {
			return links[index(link)].from == ends.first && links[index(link)].to == ends.second;
		});
	}

	std::int32_t PatchableMesh::vertexAt(const Place& place) const {
		return placeAt.find(keyOf(place), [&](std::int32_t at) { return places[index(at)] == place; });
	}

	SpaceBox PatchableMesh::triangleBox(std::int32_t triangle) const {
		return boxRound(planet, std::array{corner(triangle, 0), corner(triangle, 1), corner(triangle, 2)});
	}

	bool PatchableMesh::groundBeside(const Place& from, const Place& to, Side side) const {
		return outlineGrid.any(boxAt(planet, directionOf(from) + directionOf(to)), [&](RingId ring) {
			const Outline& outline = *outlines[index(ring)];
			return !outline.drawn.blocked && outline.snapped.holdsBeside(outline.drawn.ring, from, to, side);
		});
	}

	bool PatchableMesh::groundIn(std::int32_t triangle) const {
		const Place& first = corner(triangle, 0);
		const Place& second = corner(triangle, 1);
		const Place& third = corner(triangle, 2);
		return outlineGrid.any(boxAt(planet, directionOf(first) + directionOf(second) + directionOf(third)), [&](RingId ring) {
			const Outline& outline = *outlines[index(ring)];
			if (outline.drawn.blocked) {
				return false;
			}
			// Ground may run on across a link through the middle. If so it is ground on both sides of the link, and if not the
			// link would be fixed.
			const SnappedOutline::Middle middle = outline.snapped.middleOf(outline.drawn.ring, first, second, third);
			return middle.on ? groundBeside(middle.on->start, middle.on->end, Side::Left) : middle.inside;
		});
	}

	std::vector<RingId> PatchableMesh::coverBeside(const Place& from, const Place& to, Side side) const {
		std::vector<RingId> rings{kGroundToken};
		outlineGrid.any(boxAt(planet, directionOf(from) + directionOf(to)), [&](RingId ring) {
			const Outline& outline = *outlines[index(ring)];
			if (outline.drawn.blocked && outline.snapped.holdsBeside(outline.drawn.ring, from, to, side)) {
				rings.push_back(ring);
			}
			return false;
		});
		sortUnique(rings);
		return rings;
	}

	FaceTags PatchableMesh::tagsOf(const std::vector<RingId>& rings) const {
		std::vector<Ranked> ranked;
		for (const RingId ring : rings) {
			if (ring != kGroundToken) {
				const Outline& outline = *outlines[index(ring)];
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

	FaceTags PatchableMesh::tagsWithout(std::int32_t triangle, const std::function<bool(RingId)>& isLeftOut) const {
		const Cover&		over = covers[index(coverIds[index(triangle)])];
		std::vector<RingId> rings = over.rings;
		const auto			goes = [&](RingId ring) {
			 return ring != kGroundToken && isLeftOut(ring);
		};
		return std::erase_if(rings, goes) == 0 ? over.tags : tagsOf(rings);
	}

	std::uint64_t PatchableMesh::keyOfRings(const std::vector<RingId>& rings) {
		std::uint64_t key = rings.size();
		for (const RingId ring : rings) {
			key = mixOf(key, static_cast<std::uint64_t>(ring), 0);
		}
		return key;
	}

	std::int32_t PatchableMesh::coverWith(const std::vector<RingId>& rings) const {
		return coverOf.find(keyOfRings(rings), [&](std::int32_t cover) { return covers[index(cover)].rings == rings; });
	}

	// Counts as one use until dropped.
	std::int32_t PatchableMesh::useCover(const std::vector<RingId>& rings) {
		std::int32_t cover = coverWith(rings);
		if (cover < 0) {
			cover = static_cast<std::int32_t>(covers.size());
			if (freeCovers.empty()) {
				covers.push_back({});
			} else {
				cover = freeCovers.back();
				freeCovers.pop_back();
			}
			covers.write(index(cover)) = {rings, tagsOf(rings), 0};
			coverOf.insert(keyOfRings(rings), cover);
		}
		++covers.write(index(cover)).uses;
		return cover;
	}

	void PatchableMesh::dropCover(std::int32_t cover) {
		Cover& at = covers.write(index(cover));
		if (--at.uses == 0) {
			coverOf.erase(keyOfRings(at.rings), cover);
			freeCovers.push_back(cover);
		}
	}

	std::vector<EdgeSource> PatchableMesh::edgeSources(std::int32_t triangle, int edge) const {
		std::vector<EdgeSource> found;
		if (const std::int32_t at = edgeLinks[index(triangle)][index(edge)]; at >= 0) {
			const Link& link = links[index(at)];
			for (const LinkSource& source : link.sources) {
				if (link.groundLeft != link.groundRight || blocked(source)) {
					const Line& line = lines[index(static_cast<std::int32_t>(source.line))];
					found.push_back({line.ring, line.edge});
				}
			}
			std::ranges::sort(found);
		}
		return found;
	}

	void PatchableMesh::setEdge(std::int32_t triangle, int edge, std::int32_t neighbor, std::int32_t link) {
		tris.write(index(triangle)).neighbor[index(edge)] = neighbor;
		edgeLinks.write(index(triangle))[index(edge)] = link;
		if (link >= 0) {
			Link& along = links.write(index(link));
			along.halfEdges[sideOnLink(along, triangle, edge)] = triangle * 3 + edge;
		}
	}

	void PatchableMesh::legalize(std::vector<std::pair<std::int32_t, int>>& stack, std::vector<std::int32_t>& flipped) {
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
	void PatchableMesh::flip(std::int32_t triangle, int edge) {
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

	std::int32_t PatchableMesh::locate(const Place& place) const {
		std::int32_t		   best = kNone;
		std::optional<Corners> bestCorners;
		triangleGrid.anyAt(boxAt(planet, directionOf(place)).low, [&](std::int32_t triangle) {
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

	std::string PatchableMesh::validate() const {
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
			std::vector<RingId> inside{kGroundToken};
			for (RingId ring = 0; ring < static_cast<RingId>(outlines.size()); ++ring) {
				if (outlines[index(ring)] && outlines[index(ring)]->drawn.blocked) {
					const SnappedOutline::Middle middle = outlines[index(ring)]->snapped.middleOf(
						outlines[index(ring)]->drawn.ring, corner(triangle, 0), corner(triangle, 1), corner(triangle, 2)
					);
					if (middle.on) {
						return wrong("a blocked outline runs through it");
					}
					if (middle.inside) {
						inside.push_back(ring);
					}
				}
			}
			if (inside != cover(triangle)) {
				return wrong("isn't inside the outlines it says");
			}
			if (!onlyGrows && !groundIn(triangle)) {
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
					if (coverIds[index(triangle)] != coverIds[index(neighbor)]) {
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
			}
		}
		if (live != liveTriangles || !std::ranges::equal(uses, placeUses)) {
			return "the counts of triangles are off";
		}
		std::vector<std::int32_t> endings(places.size(), 0);
		std::vector<std::int32_t> openLinks(lines.size(), 0);
		std::vector<std::int32_t> ends;
		for (std::int32_t at = 0; at < static_cast<std::int32_t>(links.size()); ++at) {
			const Link& link = links[index(at)];
			if (link.sources.empty()) {
				continue; // let go
			}
			if (linkWith({link.from, link.to}) != at) {
				return "a link can't be found by its ends";
			}
			if ((!onlyGrows && (link.groundLeft != groundBeside(link.from, link.to, Side::Left) ||
								link.groundRight != groundBeside(link.from, link.to, Side::Right))) ||
				link.fixed != belongs(link)) {
				return "a link has the wrong ground beside it";
			}
			if (!(link.groundLeft && link.groundRight)) {
				for (const LinkSource& source : link.sources) {
					++openLinks[index(static_cast<std::int32_t>(source.line))];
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
			if (link.groundLeft != link.groundRight) {
				ends.push_back(at);
				const SpaceBox box = boxRound(planet, std::array{link.from, link.to});
				if (const std::vector<std::int32_t> near = edgeLinksNear(box); !std::ranges::binary_search(near, at)) {
					return "an edge of the ground isn't found where it is";
				}
			}
		}
		const glm::i64vec3 farthest(2 * planet.radiusMillimeters());
		if (edgeLinksNear({-farthest, farthest}) != ends) {
			return "what is kept as the ground's edge isn't it";
		}
		if (!std::ranges::equal(openLinks, lines, {}, {}, &Line::openLinks)) {
			return "an edge has the wrong count of links with a side that isn't ground";
		}
		if (halfEdges != 0) {
			return "a triangle lies on a link that is gone";
		}
		if (!std::ranges::equal(endings, fixedLinksAt) ||
			!std::ranges::equal(endings, uses, [](std::int32_t ending, std::int32_t used) { return (ending > 0) == (used > 0); })) {
			return "the mesh's places aren't its fixed links' ends";
		}
		return validateReads();
	}

} // namespace geometry::globe
