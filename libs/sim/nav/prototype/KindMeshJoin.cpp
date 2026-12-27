#include "KindMesh.h"

#include <algorithm>
#include <span>
#include <tuple>
#include <utility>

// How two patches made side by side become one version: takeOver. `base` is what both came from, this mesh is what has landed
// since, and `patched` the other patch.
//
// Everything `patched` has changed by its own id is taken as it is, and must be here as it was in the base. Three things two
// patches may both change, however far apart they are:
//
//   counts      of what uses a place, a line, or a cover: what each added is added up
//   outlines    a long one can be cut by both, each on an edge of its own
//   indexes     by place or hash: the changes are made again here
//
// Labels aren't looked at. They are brought up to date once, by finish.

namespace geometry::globe {

	namespace {

		bool isSameTriangle(const nav::NavTriangle& one, const nav::NavTriangle& other) {
			const auto fields = [](const nav::NavTriangle& of) {
				return std::tie(
					of.v,
					of.neighbor,
					of.edgeProvenance,
					of.edgeOpening,
					of.edgePairWidthMm,
					of.edgeClearWidthMm,
					of.faceBlocker,
					of.faceOpening,
					of.edgePairWallWidthMm,
					of.edgePairWallWidthBlocker,
					of.apexWallBlocker,
					of.wallWidthBlockerIsDoor
				);
			};
			return fields(one) == fields(other);
		}

		constexpr auto kSame = [](const auto& one, const auto& other) {
			return one == other;
		};

		void sortUnique(std::vector<std::size_t>& ids) {
			std::ranges::sort(ids);
			ids.erase(std::ranges::unique(ids).begin(), ids.end());
		}

	} // namespace

	bool KindMesh::takeOver(const KindMesh& base, const KindMesh& patched) {
		// Before anything here lets go of an id, which goes to the patch's area.
		for (std::size_t each = 0; each < pools.size(); ++each) {
			if (patched.pools[each] == base.pools[each]) {
				continue;
			}
			if (pools[each] != base.pools[each]) {
				return false;
			}
			pools[each].adopt(patched.pools[each], *writer);
		}
		if (patched.doorBook != base.doorBook) {
			if (doorBook != base.doorBook) {
				return false;
			}
			doorBook.adopt(patched.doorBook, *writer);
		}
		liveTriangles += patched.liveTriangles - base.liveTriangles;
		return takeOverOutlines(base, patched) && takeOverLinks(base, patched) && takeOverPlaces(base, patched) &&
			   takeOverTriangles(base, patched) && takeOverCovers(base, patched);
	}

	bool KindMesh::takeOverOutlines(const KindMesh& base, const KindMesh& patched) {
		std::vector<std::size_t> changed;
		patched.outlines.eachChangedSince(base.outlines, kSame, [&](std::size_t ring) { changed.push_back(ring); });
		outlines.growTo(patched.outlines.size());
		for (const std::size_t ring : changed) {
			const SharedPage<Outline>& before = base.outlines.valueAt(ring);
			const SharedPage<Outline>& after = patched.outlines[ring];
			// The same drawing gone in once keeps its lines' ids.
			const bool isOnlyCut = before && after && before->lines == after->lines;
			if (outlines[ring] == before) {
				const auto id = static_cast<nav::RingId>(ring);
				if (!isOnlyCut && before && nav::isBlockerGroupTag(before->drawn.provenanceId)) {
					groupOutlines.erase(keyOfGroup(before->drawn.provenanceId), id);
				}
				outlines.write(ring).adopt(after, *writer);
				if (!isOnlyCut && after && nav::isBlockerGroupTag(after->drawn.provenanceId)) {
					groupOutlines.insert(keyOfGroup(after->drawn.provenanceId), id);
				}
				continue;
			}
			if (!isOnlyCut || !outlines[ring] || outlines[ring]->lines != before->lines) {
				return false;
			}
			const std::vector<Place>& corners = before->drawn.ring;
			for (std::size_t edge = 0; edge < corners.size(); ++edge) {
				const std::span<const Place> chainBefore = before->snapped.chain(corners, edge);
				const std::span<const Place> chainAfter = after->snapped.chain(after->drawn.ring, edge);
				if (std::ranges::equal(chainBefore, chainAfter)) {
					continue;
				}
				if (!std::ranges::equal(chainBefore, outlines[ring]->snapped.chain(outlines[ring]->drawn.ring, edge))) {
					return false;
				}
				writeOutline(static_cast<nav::RingId>(ring))
					.snapped.setChain(
						edge, chainAfter.size() == 2 ? std::vector<Place>{} : std::vector(chainAfter.begin(), chainAfter.end())
					);
			}
		}
		return outlineGrid.takeOver(base.outlineGrid, patched.outlineGrid);
	}

	bool KindMesh::takeOverLinks(const KindMesh& base, const KindMesh& patched) {
		std::vector<std::size_t> changed;
		patched.lines.eachChangedSince(base.lines, kSame, [&](std::size_t line) { changed.push_back(line); });
		lines.growTo(patched.lines.size());
		for (const std::size_t line : changed) {
			const Line& before = base.lines.valueAt(line);
			const Line& after = patched.lines[line];
			if (lines[line] == before) {
				lines.write(line) = after;
				continue;
			}
			const auto drawnAs = [](const Line& of) {
				return std::pair(of.ring, of.edge);
			};
			if (drawnAs(after) != drawnAs(before) || drawnAs(lines[line]) != drawnAs(before)) {
				return false;
			}
			Line& here = lines.write(line);
			here.openLinks += after.openLinks - before.openLinks;
			here.sparseLinks += after.sparseLinks - before.sparseLinks;
		}
		if (!lineGrid.takeOver(base.lineGrid, patched.lineGrid)) {
			return false;
		}

		changed.clear();
		patched.links.eachChangedSince(base.links, kSame, [&](std::size_t link) { changed.push_back(link); });
		links.growTo(patched.links.size());
		const auto isThere = [](const Link& link) {
			return !link.sources.empty();
		};
		for (const std::size_t link : changed) {
			const Link& before = base.links.valueAt(link);
			if (links[link] != before) {
				return false;
			}
			if (isThere(before)) {
				linkAt.erase(keyOfEnds({before.from, before.to}), static_cast<std::int32_t>(link));
			}
			links.write(link) = patched.links[link];
		}
		// Once all that went are out: a link can go and come back under another id.
		for (const std::size_t link : changed) {
			const Link& after = links[link];
			if (!isThere(after)) {
				continue;
			}
			if (linkWith({after.from, after.to}) >= 0) {
				return false;
			}
			linkAt.insert(keyOfEnds({after.from, after.to}), static_cast<std::int32_t>(link));
		}
		return true;
	}

	bool KindMesh::takeOverPlaces(const KindMesh& base, const KindMesh& patched) {
		std::vector<std::size_t> changed;
		const auto				 note = [&](std::size_t place) {
			  changed.push_back(place);
		};
		patched.places.eachChangedSince(base.places, kSame, note);
		patched.placeUses.eachChangedSince(base.placeUses, kSame, note);
		patched.fixedLinksAt.eachChangedSince(base.fixedLinksAt, kSame, note);
		sortUnique(changed);
		growPlaces(patched.places.size());

		struct Vertex {
			Place		 place;
			std::int32_t uses;
			std::int32_t fixedLinks;

			bool isThere() const { return uses > 0 || fixedLinks > 0; }
			bool operator==(const Vertex&) const = default;
		};
		const auto vertexOf = [](const KindMesh& mesh, std::size_t at) {
			return Vertex{mesh.places.valueAt(at), mesh.placeUses.valueAt(at), mesh.fixedLinksAt.valueAt(at)};
		};
		std::vector<std::size_t> come;
		for (const std::size_t at : changed) {
			const Vertex before = vertexOf(base, at);
			const Vertex here = vertexOf(*this, at);
			Vertex		 after = vertexOf(patched, at);
			if (here != before) {
				// Both have changed what meets there, and neither took it away. Nor may the two together.
				if (!before.isThere() || !here.isThere() || !after.isThere() || here.place != before.place || after.place != before.place) {
					return false;
				}
				after.uses += here.uses - before.uses;
				after.fixedLinks += here.fixedLinks - before.fixedLinks;
				if (after.uses <= 0 || after.fixedLinks <= 0) {
					return false;
				}
			}
			if (before.isThere() && (!after.isThere() || after.place != before.place)) {
				placeAt.erase(keyOf(before.place), static_cast<std::int32_t>(at));
			}
			if (after.isThere() && (!before.isThere() || after.place != before.place)) {
				come.push_back(at);
			}
			if (after.place != here.place) {
				places.write(at) = after.place;
			}
			if (after.uses != here.uses) {
				placeUses.write(at) = after.uses;
			}
			if (after.fixedLinks != here.fixedLinks) {
				fixedLinksAt.write(at) = after.fixedLinks;
			}
		}
		for (const std::size_t at : come) {
			if (vertexAt(places[at]) >= 0) {
				return false;
			}
			placeAt.insert(keyOf(places[at]), static_cast<std::int32_t>(at));
		}
		return true;
	}

	bool KindMesh::takeOverTriangles(const KindMesh& base, const KindMesh& patched) {
		std::vector<std::size_t> changed;
		const auto				 note = [&](std::size_t triangle) {
			  changed.push_back(triangle);
		};
		patched.tris.eachChangedSince(base.tris, isSameTriangle, note);
		patched.edgeLinks.eachChangedSince(base.edgeLinks, kSame, note);
		patched.coverIds.eachChangedSince(base.coverIds, kSame, note);
		patched.live.eachChangedSince(base.live, kSame, note);
		patched.detailedLive.eachChangedSince(base.detailedLive, kSame, note);
		sortUnique(changed);
		tris.growTo(patched.tris.size());
		edgeLinks.growTo(patched.tris.size());
		coverIds.growTo(patched.tris.size());
		live.growTo(patched.tris.size());
		detailedLive.growTo(patched.tris.size());
		for (const std::size_t at : changed) {
			// All of it together: one patch can take away a triangle beside which the other has only a new neighbour.
			if (!isSameTriangle(tris[at], base.tris.valueAt(at)) || edgeLinks[at] != base.edgeLinks.valueAt(at) ||
				coverIds[at] != base.coverIds.valueAt(at) || live[at] != base.live.valueAt(at) ||
				detailedLive[at] != base.detailedLive.valueAt(at)) {
				return false;
			}
			tris.write(at) = patched.tris[at];
			edgeLinks.write(at) = patched.edgeLinks[at];
			coverIds.write(at) = patched.coverIds[at];
			live.write(at) = patched.live[at];
			detailedLive.write(at) = patched.detailedLive[at];
		}
		return triangleGrid.takeOver(base.triangleGrid, patched.triangleGrid);
	}

	bool KindMesh::takeOverCovers(const KindMesh& base, const KindMesh& patched) {
		std::vector<std::size_t> changed;
		const auto				 note = [&](std::size_t cover) {
			  changed.push_back(cover);
		};
		const auto isSame = [](const Cover& one, const Cover& other) {
			return one.rings == other.rings && one.tags.blocker == other.tags.blocker && one.tags.opening == other.tags.opening;
		};
		patched.covers.eachChangedSince(base.covers, isSame, note);
		patched.coverUses.eachChangedSince(base.coverUses, kSame, note);
		sortUnique(changed);
		covers.growTo(patched.covers.size());
		coverUses.growTo(patched.covers.size());
		for (const std::size_t at : changed) {
			const auto		   id = static_cast<std::int32_t>(at);
			const Cover&	   before = base.covers.valueAt(at);
			const Cover&	   after = patched.covers[at];
			const std::int32_t usesBefore = base.coverUses.valueAt(at);
			const std::int32_t usesAfter = patched.coverUses[at];
			if (isSame(covers[at], before) && coverUses[at] == usesBefore) {
				if (usesBefore > 0) {
					coverAt.erase(keyOfRings(before.rings), id);
				}
				covers.write(at) = after;
				coverUses.write(at) = usesAfter;
				if (usesAfter > 0) {
					coverAt.insert(keyOfRings(after.rings), id);
				}
				continue;
			}
			if (usesBefore == 0 || usesAfter == 0 || coverUses[at] == 0 || !isSame(after, before) || !isSame(covers[at], before)) {
				return false;
			}
			coverUses.write(at) += usesAfter - usesBefore;
			if (coverUses[at] == 0) {
				coverAt.erase(keyOfRings(before.rings), id);
				giveBack(IdOf::Cover, id);
			}
		}
		return true;
	}

} // namespace geometry::globe
