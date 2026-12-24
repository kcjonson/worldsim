#include "PatchableMesh.h"

#include <algorithm>
#include <cassert>
#include <limits>
#include <numeric>
#include <span>
#include <stdexcept>
#include <tuple>
#include <unordered_set>

namespace geometry::globe {

	using nav::EdgeSource;
	using nav::FaceTags;
	using nav::kGroundToken;
	using nav::kNoRing;
	using nav::NavTriangle;
	using nav::RingId;

	namespace {

		constexpr std::int32_t kNone = -1;

		// cutLines' reach, and what boxes round their corners by.
		constexpr std::int64_t kReachMillimeters = kGatherMillimeters + 2;

		int next3(int at) {
			return at == 2 ? 0 : at + 1;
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

		// One outline going, coming, or both.
		struct Change {
			RingId					  ring = kNoRing;
			bool					  goes = false;
			std::optional<NavOutline> comes = std::nullopt;
		};

	} // namespace

	// One hole: takes the triangles the changes touch out of the mesh and fills in new ones.
	class PatchableMesh::Patch {
	  public:
		Patch(PatchableMesh& mesh, PatchReport& report)
			: mesh(mesh),
			  report(report) {}

		void run(std::span<Change* const> changes) {
			for (Change* change : changes) {
				if (change->goes) {
					retire(change->ring);
				}
			}
			for (Change* change : changes) {
				if (change->comes) {
					enroll(change->ring, std::move(*change->comes));
				}
			}
			cut();
			readGround();
			openHole();
			fill();
			splice();
			forget();
		}

	  private:
		struct Touched {
			std::int32_t			link;
			std::vector<LinkSource> sources;
			bool					groundLeft;
			bool					groundRight;
			bool					fixed;
			bool					changed = false;
		};

		struct Gone {
			RingId	 ring;
			bool	 blocked;
			SpaceBox box;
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

		// Remembers how a link was before this patch changes it.
		void touch(std::int32_t link) {
			if (touchedAt.try_emplace(link, touched.size()).second) {
				const Link& now = mesh.links[index(link)];
				touched.push_back({link, now.sources, now.groundLeft, now.groundRight, now.fixed});
			}
		}

		std::int32_t linkBetween(const Place& start, const Place& end) {
			const LinkEnds ends = std::minmax(start, end);
			const auto [found, added] = mesh.linkAt.try_emplace(ends, kNone);
			if (added) {
				Link link{ends.first, ends.second};
				if (mesh.freeLinks.empty()) {
					found->second = static_cast<std::int32_t>(mesh.links.size());
					mesh.links.push_back(std::move(link));
				} else {
					found->second = mesh.freeLinks.back();
					mesh.freeLinks.pop_back();
					mesh.links[index(found->second)] = std::move(link);
				}
			}
			return found->second;
		}

		template <typename Visit>
		void forEachLinkOf(std::int32_t line, const Visit& visit) {
			const Line&					 at = mesh.lines[index(line)];
			const std::span<const Place> chain = mesh.outlines[index(at.ring)]->snapped.chain(index(at.edge));
			for (std::size_t link = 0; link + 1 < chain.size(); ++link) {
				if (chain[link] != chain[link + 1]) {
					visit(linkBetween(chain[link], chain[link + 1]), chain[link] < chain[link + 1]);
				}
			}
		}

		void takeOff(std::int32_t line) {
			forEachLinkOf(line, [&](std::int32_t link, bool forward) {
				touch(link);
				std::vector<LinkSource>& sources = mesh.links[index(link)].sources;
				const auto				 found = std::ranges::lower_bound(sources, LinkSource{line, forward});
				assert(found != sources.end() && *found == (LinkSource{line, forward}));
				sources.erase(found);
			});
		}

		void putOn(std::int32_t line) {
			forEachLinkOf(line, [&](std::int32_t link, bool forward) {
				touch(link);
				std::vector<LinkSource>& sources = mesh.links[index(link)].sources;
				sources.insert(std::ranges::lower_bound(sources, LinkSource{line, forward}), LinkSource{line, forward});
			});
		}

		void retire(RingId ring) {
			Outline& outline = *mesh.outlines[index(ring)];
			for (const std::int32_t line : outline.lines) {
				takeOff(line);
				const SpaceBox box = mesh.lineBox(line);
				mesh.lineGrid.erase(line, box);
				edited.push_back(box);
				goneLines.push_back(line);
			}
			mesh.outlineGrid.erase(ring, outline.box);
			if (const auto group = mesh.blockerGroupOutlines.find(outline.drawn.provenanceId);
				group != mesh.blockerGroupOutlines.end() && group->second == ring) {
				mesh.blockerGroupOutlines.erase(group);
			}
			gone.push_back({ring, outline.drawn.blocked, outline.box});
			mesh.outlines[index(ring)].reset();
		}

		void enroll(RingId ring, NavOutline&& drawn) {
			SnappedOutline snapped(mesh.planet, drawn.ring);
			const SpaceBox box = boxRound(mesh.planet, drawn.ring);
			mesh.outlines[index(ring)].emplace(Outline{std::move(drawn), std::move(snapped), box, {}});
			Outline& outline = *mesh.outlines[index(ring)];
			for (std::size_t edge = 0; edge < outline.drawn.ring.size(); ++edge) {
				std::int32_t line = kNone;
				if (mesh.freeLines.empty()) {
					line = static_cast<std::int32_t>(mesh.lines.size());
					mesh.lines.emplace_back();
				} else {
					line = mesh.freeLines.back();
					mesh.freeLines.pop_back();
				}
				mesh.lines[index(line)] = {ring, static_cast<std::int32_t>(edge)};
				outline.lines.push_back(line);
				const SpaceBox lineBox = mesh.lineBox(line);
				mesh.lineGrid.insert(line, lineBox);
				edited.push_back(lineBox);
				putOn(line);
			}
			mesh.outlineGrid.insert(ring, box);
			if (nav::isBlockerGroupTag(outline.drawn.provenanceId)) {
				mesh.blockerGroupOutlines[outline.drawn.provenanceId] = ring;
			}
			come.push_back(ring);
		}

		std::vector<std::int32_t> linesNear(const std::vector<SpaceBox>& boxes) const {
			std::vector<std::int32_t> found;
			for (const SpaceBox& box : boxes) {
				mesh.lineGrid.find(box.grown(kReachMillimeters), found);
			}
			sortUnique(found);
			return found;
		}

		// Cuts every line that comes near an edited one, with all that come near those.
		void cut() {
			const std::vector<std::int32_t> reached = linesNear(edited);
			std::vector<SpaceBox>			boxes;
			for (const std::int32_t line : reached) {
				boxes.push_back(mesh.lineBox(line));
			}
			std::vector<GroundLine> drawn;
			for (const std::int32_t line : linesNear(boxes)) {
				const Line&				  at = mesh.lines[index(line)];
				const std::vector<Place>& corners = mesh.outlines[index(at.ring)]->drawn.ring;
				drawn.push_back({corners[index(at.edge)], corners[(index(at.edge) + 1) % corners.size()], line});
			}
			report.linesCut += static_cast<std::int64_t>(drawn.size());
			const CutLines cutLinks = cutLines(mesh.planet, drawn);

			std::vector<std::vector<std::pair<Place, Place>>> steps(reached.size());
			for (const CutLink& link : cutLinks.links) {
				for (const LinkSource& source : cutLinks.sourcesOf(link)) {
					const auto line = static_cast<std::int32_t>(source.line);
					const auto found = std::ranges::lower_bound(reached, line);
					if (found != reached.end() && *found == line) {
						steps[static_cast<std::size_t>(found - reached.begin())].push_back(
							source.forward ? std::pair{link.from, link.to} : std::pair{link.to, link.from}
						);
					}
				}
			}
			for (std::size_t at = 0; at < reached.size(); ++at) {
				recut(reached[at], steps[at]);
			}
		}

		void recut(std::int32_t line, std::vector<std::pair<Place, Place>>& steps) {
			const Line&		at = mesh.lines[index(line)];
			SnappedOutline& snapped = mesh.outlines[index(at.ring)]->snapped;
			forEachLinkOf(line, [&](std::int32_t link, bool) { touch(link); });
			if (steps.empty()) {
				return; // two corners at one place
			}
			std::ranges::sort(steps);
			const std::span<const Place> before = snapped.chain(index(at.edge));
			std::vector<Place>			 chain{before.front()};
			while (chain.size() <= steps.size()) {
				const auto step = std::ranges::lower_bound(steps, chain.back(), {}, &std::pair<Place, Place>::first);
				if (step == steps.end() || step->first != chain.back()) {
					break;
				}
				chain.push_back(step->second);
			}
			if (chain.size() != steps.size() + 1 || chain.back() != before.back()) {
				throw std::logic_error("PatchableMesh: a cut line doesn't run from its start to its end");
			}
			if (std::ranges::equal(chain, before)) {
				return;
			}
			takeOff(line);
			if (chain.size() == 2) {
				chain.clear();
			}
			snapped.setChain(index(at.edge), std::move(chain));
			putOn(line);
		}

		// Reads which side of every link this patch may have changed is ground, and finds the links it did change.
		void readGround() {
			std::vector<std::int32_t> inside;
			for (const Gone& outline : gone) {
				if (!outline.blocked) {
					mesh.lineGrid.find(outline.box, inside);
				}
			}
			for (const RingId ring : come) {
				if (!mesh.outlines[index(ring)]->drawn.blocked) {
					mesh.lineGrid.find(mesh.outlines[index(ring)]->box, inside);
				}
			}
			sortUnique(inside);
			for (const std::int32_t line : inside) {
				forEachLinkOf(line, [&](std::int32_t link, bool) { touch(link); });
			}

			for (Touched& before : touched) {
				Link& link = mesh.links[index(before.link)];
				link.groundLeft = !link.sources.empty() && mesh.groundBeside(link.from, link.to, Side::Left);
				link.groundRight = !link.sources.empty() && mesh.groundBeside(link.from, link.to, Side::Right);
				link.fixed = mesh.belongs(link);
				before.changed = (link.fixed || before.fixed) && (link.fixed != before.fixed || link.groundLeft != before.groundLeft ||
																  link.groundRight != before.groundRight || link.sources != before.sources);
				if (link.fixed != before.fixed) {
					for (const Place& end : {link.from, link.to}) {
						const auto count = mesh.fixedLinksAt.try_emplace(end, 0).first;
						count->second += link.fixed ? 1 : -1;
						if (count->second == 0) {
							mesh.fixedLinksAt.erase(count);
							bare.push_back(end);
						}
					}
				}
			}
		}

		void take(std::int32_t triangle) {
			if (inHole.insert(triangle).second) {
				hole.push_back(triangle);
			}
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
					for (const std::int32_t triangle : mesh.triangleGrid.idsIn(boxRound(mesh.planet, std::array{link.from, link.to}))) {
						if (!inHole.contains(triangle) &&
							enters({mesh.corner(triangle, 0), mesh.corner(triangle, 1), mesh.corner(triangle, 2)}, link.from, link.to)) {
							take(triangle);
						}
					}
				}
			}
			for (const Place& place : bare) {
				const auto at = mesh.placeAt.find(place);
				if (at == mesh.placeAt.end() || mesh.fixedLinksAt.contains(place)) {
					continue;
				}
				for (const std::int32_t triangle : mesh.triangleGrid.idsIn(boxAt(mesh.planet, directionOf(place)))) {
					if (const auto& v = mesh.tris[index(triangle)].v; std::ranges::find(v, at->second) != v.end()) {
						take(triangle);
					}
				}
			}
			for (const Gone& outline : gone) {
				for (const std::int32_t triangle : mesh.triangleGrid.idsIn(outline.box)) {
					if (!inHole.contains(triangle) &&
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
				for (const std::int32_t triangle : mesh.triangleGrid.idsIn(outline.box)) {
					if (!inHole.contains(triangle) &&
						outline.snapped.middleOf(mesh.corner(triangle, 0), mesh.corner(triangle, 1), mesh.corner(triangle, 2)).inside) {
						take(triangle);
					}
				}
			}
			std::ranges::sort(hole);
		}

		std::uint32_t fillPlace(const Place& place) {
			const auto [found, added] = fillPlaceAt.try_emplace(place, static_cast<std::uint32_t>(fillPlaces.size()));
			if (added) {
				fillPlaces.push_back(place);
			}
			return found->second;
		}

		void addLink(std::int32_t link) {
			if (walledLinks.insert(link).second) {
				const Link& at = mesh.links[index(link)];
				walls.push_back({.from = fillPlace(at.from), .to = fillPlace(at.to), .link = link});
			}
		}

		void fill() {
			for (const std::int32_t triangle : hole) {
				const NavTriangle& old = mesh.tris[index(triangle)];
				for (int edge = 0; edge < 3; ++edge) {
					const std::int32_t outside = old.neighbor[index(edge)];
					const std::int32_t link = mesh.edgeLinks[index(triangle)][index(edge)];
					if (outside >= 0 && !inHole.contains(outside)) {
						const std::array<std::int32_t, 3>& back = mesh.tris[index(outside)].neighbor;
						const auto						   outsideEdge = static_cast<int>(std::ranges::find(back, triangle) - back.begin());
						if (link >= 0 && !walledLinks.insert(link).second) {
							throw std::logic_error("PatchableMesh: a changed link beside a kept triangle");
						}
						walls.push_back({
							.from = fillPlace(mesh.corner(triangle, edge)),
							.to = fillPlace(mesh.corner(triangle, next3(edge))),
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
			buildConstrainedDelaunay(mesh.planet, fillPlaces, constraints, mesh.workspace, filling);
			findRegions();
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

		void remove(std::int32_t triangle) {
			mesh.triangleGrid.erase(triangle, mesh.triangleBox(triangle));
			for (int edge = 0; edge < 3; ++edge) {
				if (const std::int32_t link = mesh.edgeLinks[index(triangle)][index(edge)]; link >= 0) {
					Link& at = mesh.links[index(link)];
					at.halfEdges[mesh.sideOnLink(at, triangle, edge)] = kNone;
				}
			}
			for (const std::uint32_t at : mesh.tris[index(triangle)].v) {
				if (--mesh.placeUses[at] == 0) {
					emptied.push_back(at);
				}
			}
			mesh.dropCover(mesh.coverIds[index(triangle)]);
			mesh.coverIds[index(triangle)] = kNone;
			mesh.live[index(triangle)] = 0;
			--mesh.liveTriangles;
			note(triangle, nav::kTriangleFreed);
		}

		std::uint32_t meshPlace(const Place& place) {
			const auto [found, added] = mesh.placeAt.try_emplace(place, 0);
			if (added) {
				if (mesh.freePlaces.empty()) {
					found->second = static_cast<std::uint32_t>(mesh.places.size());
					mesh.places.push_back(place);
					mesh.placeUses.push_back(0);
				} else {
					found->second = mesh.freePlaces.back();
					mesh.freePlaces.pop_back();
					mesh.places[found->second] = place;
				}
			}
			return found->second;
		}

		void splice() {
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
				}
				idOf[at] = id;
				const std::int32_t cover = coverOfRegion[index(regionOf[at])];
				++mesh.covers[index(cover)].uses;
				mesh.coverIds[index(id)] = cover;
				mesh.live[index(id)] = 1;
				++mesh.liveTriangles;
				NavTriangle made{};
				for (std::size_t corner = 0; corner < 3; ++corner) {
					made.v[corner] = meshPlace(fillPlaces[filling.triangles[at].v[corner]]);
					++mesh.placeUses[made.v[corner]];
				}
				made.edgeOpening = {nav::kNoOpening, nav::kNoOpening, nav::kNoOpening};
				made.faceBlocker = mesh.covers[index(cover)].tags.blocker;
				made.faceOpening = mesh.covers[index(cover)].tags.opening;
				mesh.tris[index(id)] = made;
				mesh.triangleGrid.insert(id, mesh.triangleBox(id));
				note(id, nav::kTriangleCreated);
			}
			mesh.freeTriangles.insert(mesh.freeTriangles.end(), hole.begin() + static_cast<std::ptrdiff_t>(reused), hole.end());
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
						mesh.tris[index(rim.outside)].neighbor[index(rim.outsideEdge)] = idOf[at];
						joined[index(wall->rim)] = 1;
						rimEdges.emplace_back(idOf[at], edge);
						note(rim.outside, nav::kTriangleBorder);
					}
					mesh.setEdge(idOf[at], edge, neighbor, wall != nullptr ? wall->link : kNone);
				}
			}
			for (std::size_t rim = 0; rim < rims.size(); ++rim) {
				if (joined[rim] == 0) {
					mesh.tris[index(rims[rim].outside)].neighbor[index(rims[rim].outsideEdge)] = kNone;
					note(rims[rim].outside, nav::kTriangleBorder);
				}
			}
			std::vector<std::int32_t> flipped;
			mesh.legalize(rimEdges, flipped);
			for (const std::int32_t triangle : flipped) {
				note(triangle, nav::kTriangleFlipped | nav::kTriangleFreed | nav::kTriangleCreated);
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
			sortUnique(emptied);
			for (const std::uint32_t at : emptied) {
				if (mesh.placeUses[at] == 0) {
					mesh.placeAt.erase(mesh.places[at]);
					mesh.freePlaces.push_back(at);
				}
			}
			for (const Touched& before : touched) {
				const Link& link = mesh.links[index(before.link)];
				if (link.sources.empty()) {
					mesh.linkAt.erase({link.from, link.to});
					mesh.freeLinks.push_back(before.link);
				}
			}
			mesh.freeLines.insert(mesh.freeLines.end(), goneLines.begin(), goneLines.end());
		}

		PatchableMesh& mesh;
		PatchReport&   report;

		std::vector<SpaceBox>	  edited; // of every line that went or came
		std::vector<std::int32_t> goneLines;
		std::vector<Gone>		  gone;
		std::vector<RingId>		  come;

		std::vector<Touched>						  touched;
		std::unordered_map<std::int32_t, std::size_t> touchedAt;
		std::vector<Place>							  bare; // places that lost their last fixed link, some of which got another

		std::vector<std::int32_t>		 hole;
		std::unordered_set<std::int32_t> inHole;

		std::vector<Place>								fillPlaces;
		std::unordered_map<Place, std::uint32_t>		fillPlaceAt;
		std::vector<Wall>								walls;
		std::unordered_set<std::int32_t>				walledLinks;
		std::vector<Rim>								rims;
		PlaceTriangulation								filling;
		std::vector<std::int32_t>						regionOf;		  // by triangle of the filling
		std::vector<std::optional<std::vector<RingId>>> outlinesOfRegion; // nothing for one that isn't wanted
		std::vector<std::uint32_t>						emptied;
	};

	PatchableMesh::PatchableMesh(const Planet& planet, const PatchableMeshArgs& args)
		: planet(planet),
		  maxClearance(args.maxClearanceMillimeters),
		  labels({.openTags = args.componentOpenTags}) {}

	PatchReport PatchableMesh::applyPatch(const PatchEdits& edits) {
		const auto check = [this](std::span<const Place> corners) {
			for (const Place& place : corners) {
				if (placeToward(planet, directionOf(place)) != place) {
					throw std::invalid_argument("PatchableMesh: an outline's corner isn't a place on this planet");
				}
			}
			return SnappedOutline::canHold(corners);
		};
		PatchReport			report;
		std::vector<Change> first; // the going half of a move to somewhere else
		std::vector<Change> then;
		std::vector<bool>	fits;
		for (const NavOutline& outline : edits.adds) {
			fits.push_back(check(outline.ring));
		}
		for (const OutlineMove& move : edits.moves) {
			fits.push_back(check(move.corners));
		}
		for (const RingId ring : edits.removes) {
			then.push_back({.ring = ring, .goes = true});
		}
		for (std::size_t at = 0; at < edits.moves.size(); ++at) {
			const OutlineMove& move = edits.moves[at];
			if (!fits[edits.adds.size() + at]) {
				++report.refused;
				continue;
			}
			const Outline& old = *outlines[index(move.ring)];
			NavOutline	   moved = old.drawn;
			moved.ring = move.corners;
			const bool near = old.box.meets(boxRound(planet, move.corners));
			if (!near) {
				first.push_back({.ring = move.ring, .goes = true});
			}
			then.push_back({.ring = move.ring, .goes = near, .comes = std::move(moved)});
		}
		for (std::size_t at = 0; at < edits.adds.size(); ++at) {
			if (!fits[at]) {
				++report.refused;
				report.added.push_back(kNoRing);
				continue;
			}
			RingId ring = static_cast<RingId>(outlines.size());
			if (freeOutlines.empty()) {
				outlines.emplace_back();
			} else {
				ring = freeOutlines.back();
				freeOutlines.pop_back();
			}
			report.added.push_back(ring);
			then.push_back({.ring = ring, .comes = edits.adds[at]});
		}

		for (std::vector<Change>* changes : {&first, &then}) {
			// Changes whose boxes touch go in one hole.
			std::vector<SpaceBox> boxes;
			for (const Change& change : *changes) {
				SpaceBox box = change.goes ? outlines[index(change.ring)]->box : boxRound(planet, change.comes->ring);
				if (change.goes && change.comes) {
					box = box.with(boxRound(planet, change.comes->ring));
				}
				boxes.push_back(box.grown(kReachMillimeters));
			}
			std::vector<std::size_t> group(changes->size());
			std::iota(group.begin(), group.end(), std::size_t{0});
			const auto rootOf = [&group](std::size_t at) {
				while (group[at] != at) {
					at = group[at] = group[group[at]];
				}
				return at;
			};
			for (std::size_t at = 0; at < group.size(); ++at) {
				for (std::size_t other = 0; other < at; ++other) {
					if (boxes[at].meets(boxes[other])) {
						const std::size_t root = rootOf(at);
						const std::size_t otherRoot = rootOf(other);
						group[std::max(root, otherRoot)] = std::min(root, otherRoot);
					}
				}
			}
			std::map<std::size_t, std::vector<Change*>> groups;
			for (std::size_t at = 0; at < group.size(); ++at) {
				groups[rootOf(at)].push_back(&(*changes)[at]);
			}
			for (const auto& [root, members] : groups) {
				Patch(*this, report).run(members);
			}
		}
		freeOutlines.insert(freeOutlines.end(), edits.removes.begin(), edits.removes.end());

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
		report.opens = !edits.removes.empty() || !edits.moves.empty() || !std::ranges::all_of(edits.adds, nav::onlyCloses<Place>);
		settle(report);
		return report;
	}

	bool PatchableMesh::belongs(const Link& link) const {
		return link.groundLeft != link.groundRight ||
			   (link.groundLeft && std::ranges::any_of(link.sources, [this](const LinkSource& source) { return blocked(source); }));
	}

	SpaceBox PatchableMesh::lineBox(std::int32_t line) const {
		const Line&				  at = lines[index(line)];
		const std::vector<Place>& corners = outlines[index(at.ring)]->drawn.ring;
		return boxRound(planet, std::array{corners[index(at.edge)], corners[(index(at.edge) + 1) % corners.size()]});
	}

	SpaceBox PatchableMesh::triangleBox(std::int32_t triangle) const {
		return boxRound(planet, std::array{corner(triangle, 0), corner(triangle, 1), corner(triangle, 2)});
	}

	bool PatchableMesh::groundBeside(const Place& from, const Place& to, Side side) const {
		const std::vector<RingId> near = outlineGrid.idsIn(boxAt(planet, directionOf(from) + directionOf(to)));
		return std::ranges::any_of(near, [&](RingId ring) {
			const Outline& outline = *outlines[index(ring)];
			return !outline.drawn.blocked && outline.snapped.holdsBeside(from, to, side);
		});
	}

	bool PatchableMesh::groundIn(std::int32_t triangle) const {
		const Place& first = corner(triangle, 0);
		const Place& second = corner(triangle, 1);
		const Place& third = corner(triangle, 2);
		for (const RingId ring : outlineGrid.idsIn(boxAt(planet, directionOf(first) + directionOf(second) + directionOf(third)))) {
			const Outline& outline = *outlines[index(ring)];
			if (outline.drawn.blocked) {
				continue;
			}
			// Ground may run on across a link through the middle. If so it is ground on both sides of the link, and if not the
			// link would be fixed.
			const SnappedOutline::Middle middle = outline.snapped.middleOf(first, second, third);
			if (middle.on) {
				return groundBeside(middle.on->start, middle.on->end, Side::Left);
			}
			if (middle.inside) {
				return true;
			}
		}
		return false;
	}

	std::vector<RingId> PatchableMesh::coverBeside(const Place& from, const Place& to, Side side) const {
		std::vector<RingId> rings{kGroundToken};
		for (const RingId ring : outlineGrid.idsIn(boxAt(planet, directionOf(from) + directionOf(to)))) {
			const Outline& outline = *outlines[index(ring)];
			if (outline.drawn.blocked && outline.snapped.holdsBeside(from, to, side)) {
				rings.push_back(ring);
			}
		}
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

	// Counts as one use until dropped.
	std::int32_t PatchableMesh::useCover(const std::vector<RingId>& rings) {
		const auto [found, added] = coverOf.try_emplace(rings, static_cast<std::int32_t>(covers.size()));
		if (added) {
			if (freeCovers.empty()) {
				covers.emplace_back();
			} else {
				found->second = freeCovers.back();
				freeCovers.pop_back();
			}
			covers[index(found->second)] = {rings, tagsOf(rings), 0};
		}
		++covers[index(found->second)].uses;
		return found->second;
	}

	void PatchableMesh::dropCover(std::int32_t cover) {
		Cover& at = covers[index(cover)];
		if (--at.uses == 0) {
			coverOf.erase(at.rings);
			freeCovers.push_back(cover);
		}
	}

	std::int64_t PatchableMesh::provenanceOf(const Link& link) const {
		std::int64_t lowest = std::numeric_limits<std::int64_t>::max();
		for (const LinkSource& source : link.sources) {
			if (link.groundLeft != link.groundRight || blocked(source)) {
				lowest = std::min(lowest, outlines[index(lines[index(static_cast<std::int32_t>(source.line))].ring)]->drawn.provenanceId);
			}
		}
		return lowest;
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
		NavTriangle& at = tris[index(triangle)];
		at.neighbor[index(edge)] = neighbor;
		edgeLinks[index(triangle)][index(edge)] = link;
		at.edgeProvenance[index(edge)] = nav::kNoProvenance;
		if (link >= 0) {
			Link& along = links[index(link)];
			at.edgeProvenance[index(edge)] = provenanceOf(along);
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
		NavTriangle&	   first = tris[index(triangle)];
		const std::int32_t other = first.neighbor[index(edge)];
		NavTriangle&	   second = tris[index(other)];
		const auto		   back = static_cast<int>(std::ranges::find(second.neighbor, triangle) - second.neighbor.begin());
		triangleGrid.erase(triangle, triangleBox(triangle));
		triangleGrid.erase(other, triangleBox(other));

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
		--placeUses[start];
		--placeUses[end];
		++placeUses[apex];
		++placeUses[far];
		setEdge(triangle, 0, apexToStart.neighbor, apexToStart.link);
		setEdge(triangle, 1, startToFar.neighbor, startToFar.link);
		setEdge(triangle, 2, other, kNone);
		setEdge(other, 0, triangle, kNone);
		setEdge(other, 1, farToEnd.neighbor, farToEnd.link);
		setEdge(other, 2, endToApex.neighbor, endToApex.link);
		if (startToFar.neighbor >= 0) {
			std::ranges::replace(tris[index(startToFar.neighbor)].neighbor, other, triangle);
		}
		if (endToApex.neighbor >= 0) {
			std::ranges::replace(tris[index(endToApex.neighbor)].neighbor, triangle, other);
		}
		triangleGrid.insert(triangle, triangleBox(triangle));
		triangleGrid.insert(other, triangleBox(other));
	}

	std::int32_t PatchableMesh::locate(const Place& place) const {
		std::int32_t		   best = kNone;
		std::optional<Corners> bestCorners;
		for (const std::int32_t triangle : triangleGrid.idsIn(boxAt(planet, directionOf(place)))) {
			bool holds = true;
			for (int edge = 0; edge < 3 && holds; ++edge) {
				holds = sideOf(corner(triangle, edge), corner(triangle, next3(edge)), place) != Side::Right;
			}
			if (!holds) {
				continue;
			}
			Corners corners{corner(triangle, 0), corner(triangle, 1), corner(triangle, 2)};
			std::ranges::sort(corners);
			if (!bestCorners || corners < *bestCorners) {
				best = triangle;
				bestCorners = corners;
			}
		}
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
					const SnappedOutline::Middle middle =
						outlines[index(ring)]->snapped.middleOf(corner(triangle, 0), corner(triangle, 1), corner(triangle, 2));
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
			if (!groundIn(triangle)) {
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
				if (at.edgeProvenance[index(edge)] != provenanceOf(along)) {
					return wrong("has the wrong provenance on an edge");
				}
			}
		}
		if (live != liveTriangles || uses != placeUses) {
			return "the counts of triangles are off";
		}
		std::unordered_map<Place, std::int32_t> endings;
		for (const auto& [ends, at] : linkAt) {
			const Link& link = links[index(at)];
			if (link.groundLeft != groundBeside(link.from, link.to, Side::Left) ||
				link.groundRight != groundBeside(link.from, link.to, Side::Right) || link.fixed != belongs(link)) {
				return "a link has the wrong ground beside it";
			}
			if (!link.fixed) {
				if (link.halfEdges != std::array{kNone, kNone}) {
					return "a link that isn't fixed has a triangle";
				}
				continue;
			}
			++endings[link.from];
			++endings[link.to];
			// With every edge of a triangle accounted for above, a fixed link with a triangle on each side that is ground
			// leaves no hole.
			if ((link.halfEdges[0] >= 0) != link.groundLeft || (link.halfEdges[1] >= 0) != link.groundRight) {
				return "ground beside a link has no triangle";
			}
			halfEdges -= (link.groundLeft ? 1U : 0U) + (link.groundRight ? 1U : 0U);
		}
		if (halfEdges != 0) {
			return "a triangle lies on a link that is gone";
		}
		if (endings != fixedLinksAt || endings.size() != placeAt.size()) {
			return "the mesh's places aren't its fixed links' ends";
		}
		return validateReads();
	}

} // namespace geometry::globe
