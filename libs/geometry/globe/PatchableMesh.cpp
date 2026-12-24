#include "PatchableMesh.h"

#include <algorithm>
#include <cassert>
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
			std::int32_t link;
			std::size_t	 firstSource; // in `touchedSources`
			std::size_t	 sourceCount;
			bool		 groundLeft;
			bool		 groundRight;
			bool		 fixed;
			bool		 changed = false;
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

		// A piece of a line's new cut.
		struct Step {
			std::int32_t line;
			Place		 from;
			Place		 to;

			auto operator<=>(const Step&) const = default;
		};

		std::span<const LinkSource> sourcesOf(const Touched& before) const {
			return std::span(touchedSources).subspan(before.firstSource, before.sourceCount);
		}

		// Remembers how a link was before this patch changes it.
		void touch(std::int32_t link) {
			Link& now = mesh.links[index(link)];
			if (now.touchedAt < 0) {
				now.touchedAt = static_cast<std::int32_t>(touched.size());
				touched.push_back({link, touchedSources.size(), now.sources.size(), now.groundLeft, now.groundRight, now.fixed});
				touchedSources.insert(touchedSources.end(), now.sources.begin(), now.sources.end());
			}
		}

		std::int32_t linkBetween(const Place& start, const Place& end) {
			const LinkEnds ends = std::minmax(start, end);
			std::int32_t   found = mesh.linkWith(ends);
			if (found < 0) {
				Link link{ends.first, ends.second};
				if (mesh.freeLinks.empty()) {
					found = static_cast<std::int32_t>(mesh.links.size());
					mesh.links.push_back(std::move(link));
				} else {
					found = mesh.freeLinks.back();
					mesh.freeLinks.pop_back();
					mesh.links[index(found)] = std::move(link);
				}
				mesh.linkAt.insert(hashOf(ends), found);
			}
			return found;
		}

		template <typename Visit>
		void forEachLinkOf(std::int32_t line, const Visit& visit) {
			const Line&					 at = mesh.lines[index(line)];
			const Outline&				 outline = *mesh.outlines[index(at.ring)];
			const std::span<const Place> chain = outline.snapped.chain(outline.drawn.ring, index(at.edge));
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
				edited.push_back(mesh.lineGrid.boxOf(line));
				mesh.lineGrid.erase(line);
				goneLines.push_back(line);
			}
			mesh.outlineGrid.erase(ring);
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
			Outline&				  outline = *mesh.outlines[index(ring)];
			const std::vector<Place>& corners = outline.drawn.ring;
			outline.lines.reserve(corners.size());
			for (std::size_t edge = 0; edge < corners.size(); ++edge) {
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
				const SpaceBox lineBox = boxRound(mesh.planet, std::array{corners[edge], corners[(edge + 1) % corners.size()]});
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
			found.reserve(kUsuallyNear);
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
			boxes.reserve(reached.size());
			for (const std::int32_t line : reached) {
				boxes.push_back(mesh.lineGrid.boxOf(line));
			}
			const std::vector<std::int32_t> together = linesNear(boxes);
			std::vector<GroundLine>			drawn;
			drawn.reserve(together.size());
			for (const std::int32_t line : together) {
				const Line&				  at = mesh.lines[index(line)];
				const std::vector<Place>& corners = mesh.outlines[index(at.ring)]->drawn.ring;
				drawn.push_back({corners[index(at.edge)], corners[(index(at.edge) + 1) % corners.size()], line});
			}
			report.linesCut += static_cast<std::int64_t>(drawn.size());
			const CutLines cutLinks = cutLines(mesh.planet, drawn);

			std::vector<Step> steps;
			steps.reserve(cutLinks.sources.size());
			for (const CutLink& link : cutLinks.links) {
				for (const LinkSource& source : cutLinks.sourcesOf(link)) {
					const auto line = static_cast<std::int32_t>(source.line);
					if (std::ranges::binary_search(reached, line)) {
						steps.push_back(source.forward ? Step{line, link.from, link.to} : Step{line, link.to, link.from});
					}
				}
			}
			std::ranges::sort(steps);
			std::size_t first = 0;
			for (const std::int32_t line : reached) {
				std::size_t end = first;
				while (end < steps.size() && steps[end].line == line) {
					++end;
				}
				recut(line, std::span(steps).subspan(first, end - first));
				first = end;
			}
		}

		// `steps` are the line's, by where they start.
		void recut(std::int32_t line, std::span<const Step> steps) {
			const Line& at = mesh.lines[index(line)];
			Outline&	outline = *mesh.outlines[index(at.ring)];
			forEachLinkOf(line, [&](std::int32_t link, bool) { touch(link); });
			if (steps.empty()) {
				return; // two corners at one place
			}
			const std::span<const Place> before = outline.snapped.chain(outline.drawn.ring, index(at.edge));
			chain.assign(1, before.front());
			while (chain.size() <= steps.size()) {
				const auto step = std::ranges::lower_bound(steps, chain.back(), {}, &Step::from);
				if (step == steps.end() || step->from != chain.back()) {
					break;
				}
				chain.push_back(step->to);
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
			outline.snapped.setChain(index(at.edge), chain);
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
				before.changed = (link.fixed || before.fixed) &&
								 (link.fixed != before.fixed || link.groundLeft != before.groundLeft ||
								  link.groundRight != before.groundRight || !std::ranges::equal(link.sources, sourcesOf(before)));
				if (link.fixed != before.fixed) {
					for (const Place& end : {link.from, link.to}) {
						const std::uint32_t at = meshPlace(end);
						mesh.fixedLinksAt[at] += link.fixed ? 1 : -1;
						if (mesh.fixedLinksAt[at] == 0) {
							bare.push_back(at);
						}
					}
				}
			}
		}

		void take(std::int32_t triangle) {
			std::uint8_t& taken = mesh.inHole[index(triangle)];
			if (taken == 0) {
				taken = 1;
				hole.push_back(triangle);
			}
		}

		bool isTaken(std::int32_t triangle) const { return mesh.inHole[index(triangle)] != 0; }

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
			std::int32_t& at = mesh.fillPlaceAt[vertex];
			if (at < 0) {
				at = static_cast<std::int32_t>(fillPlaces.size());
				fillPlaces.push_back(mesh.places[vertex]);
				fillVertices.push_back(vertex);
			}
			return static_cast<std::uint32_t>(at);
		}

		// Whether it wasn't among the walls yet.
		bool wallIn(std::int32_t link) { return !std::exchange(mesh.links[index(link)].walled, true); }

		// For a fixed link, whose ends are vertices.
		void addLink(std::int32_t link) {
			if (wallIn(link)) {
				const Link& at = mesh.links[index(link)];
				walls.push_back({.from = fillPlace(meshPlace(at.from)), .to = fillPlace(meshPlace(at.to)), .link = link});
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
			buildConstrainedDelaunay(mesh.planet, fillPlaces, constraints, mesh.workspace.storage, filling);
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
			mesh.triangleGrid.erase(triangle);
			mesh.inHole[index(triangle)] = 0;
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
			if (const std::int32_t found = mesh.vertexAt(place); found >= 0) {
				return static_cast<std::uint32_t>(found);
			}
			std::uint32_t at = 0;
			if (mesh.freePlaces.empty()) {
				at = static_cast<std::uint32_t>(mesh.places.size());
				mesh.places.push_back(place);
				mesh.placeUses.push_back(0);
				mesh.fixedLinksAt.push_back(0);
				mesh.fillPlaceAt.push_back(kNone);
			} else {
				at = mesh.freePlaces.back();
				mesh.freePlaces.pop_back();
				mesh.places[at] = place;
			}
			mesh.placeAt.insert(std::hash<Place>{}(place), static_cast<std::int32_t>(at));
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
					mesh.inHole.push_back(0);
				}
				idOf[at] = id;
				const std::int32_t cover = coverOfRegion[index(regionOf[at])];
				++mesh.covers[index(cover)].uses;
				mesh.coverIds[index(id)] = cover;
				mesh.live[index(id)] = 1;
				++mesh.liveTriangles;
				NavTriangle made{};
				for (std::size_t corner = 0; corner < 3; ++corner) {
					made.v[corner] = fillVertices[filling.triangles[at].v[corner]];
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
			for (const std::uint32_t vertex : fillVertices) {
				mesh.fillPlaceAt[vertex] = kNone;
			}
			for (const Wall& wall : walls) {
				if (wall.link >= 0) {
					mesh.links[index(wall.link)].walled = false;
				}
			}
			emptied.insert(emptied.end(), bare.begin(), bare.end());
			sortUnique(emptied);
			for (const std::uint32_t at : emptied) {
				if (mesh.placeUses[at] == 0 && mesh.fixedLinksAt[at] == 0) {
					mesh.placeAt.erase(std::hash<Place>{}(mesh.places[at]), static_cast<std::int32_t>(at));
					mesh.freePlaces.push_back(at);
				}
			}
			for (const Touched& before : touched) {
				Link& link = mesh.links[index(before.link)];
				link.touchedAt = kNone;
				if (link.sources.empty()) {
					mesh.linkAt.erase(hashOf({link.from, link.to}), before.link);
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

		std::vector<Place>		   chain; // recut's
		std::vector<Touched>	   touched;
		std::vector<LinkSource>	   touchedSources;
		std::vector<std::uint32_t> bare; // vertices that lost their last fixed link, some of which got another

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
	};

	PatchableMesh::PatchableMesh(const Planet& planet, const PatchableMeshArgs& args)
		: planet(planet),
		  maxClearance(args.maxClearanceMillimeters),
		  labels({.openTags = args.componentOpenTags}) {}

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
		const auto check = [this](std::span<const Place> corners) {
			for (const Place& place : corners) {
				if (placeToward(planet, directionOf(place)) != place) {
					throw std::invalid_argument("PatchableMesh: an outline's corner isn't a place on this planet");
				}
			}
		};
		for (const NavOutline& outline : edits.adds) {
			check(outline.ring);
		}
		for (const OutlineMove& move : edits.moves) {
			check(move.corners);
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
				outlines.emplace_back();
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

	std::int32_t PatchableMesh::linkWith(const LinkEnds& ends) const {
		return linkAt.find(hashOf(ends), [&](std::int32_t link) {
			return links[index(link)].from == ends.first && links[index(link)].to == ends.second;
		});
	}

	std::int32_t PatchableMesh::vertexAt(const Place& place) const {
		return placeAt.find(std::hash<Place>{}(place), [&](std::int32_t at) { return places[index(at)] == place; });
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
		std::vector<std::int32_t> endings(places.size(), 0);
		for (std::int32_t at = 0; at < static_cast<std::int32_t>(links.size()); ++at) {
			const Link& link = links[index(at)];
			if (link.sources.empty()) {
				continue; // let go
			}
			if (linkWith({link.from, link.to}) != at) {
				return "a link can't be found by its ends";
			}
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
		if (halfEdges != 0) {
			return "a triangle lies on a link that is gone";
		}
		if (endings != fixedLinksAt ||
			!std::ranges::equal(endings, uses, [](std::int32_t ending, std::int32_t used) { return (ending > 0) == (used > 0); })) {
			return "the mesh's places aren't its fixed links' ends";
		}
		return validateReads();
	}

} // namespace geometry::globe
